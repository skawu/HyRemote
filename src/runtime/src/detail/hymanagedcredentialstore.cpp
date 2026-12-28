#include "detail/hymanagedcredentialstore_p.h"

#include <QFile>
#include <QRegularExpression>
#include <QUuid>
#include <QtGlobal>

#include <algorithm>
#include <utility>

#if defined(Q_OS_LINUX)
#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <linux/magic.h>
#include <set>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/vfs.h>
#include <unistd.h>
#endif

namespace HyRemote::detail {

#if defined(Q_OS_LINUX)
namespace {

constexpr auto kPrefix = ".hyremote-managed-";
constexpr auto kOwner = ".hyremote-managed-owner-v1";
constexpr auto kPending = ".hyremote-managed-pending-v1";
constexpr auto kDescriptor = ".hyremote-managed-security-v1";
constexpr auto kScope = ".hyremote-instance";
constexpr int kMetadataLimit = 1024;

struct Fd {
    int value = -1;
    explicit Fd(int fd = -1) : value(fd) {}
    ~Fd() { if (value >= 0) ::close(value); }
    Fd(Fd &&other) noexcept : value(std::exchange(other.value, -1)) {}
    Fd &operator=(Fd &&other) noexcept {
        if (this != &other) {
            if (value >= 0) ::close(value);
            value = std::exchange(other.value, -1);
        }
        return *this;
    }
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
    explicit operator bool() const { return value >= 0; }
};

void wipe(QByteArray &bytes) noexcept
{
    if (!bytes.isEmpty())
        std::fill(bytes.begin(), bytes.end(), '\0');
    bytes.clear();
}

bool fail(QString &error, const char *reason)
{
    error = QString::fromLatin1(reason);
    return false;
}

bool sameIdentity(const struct stat &a, const struct stat &b)
{
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

bool trustedDirectory(const struct stat &st, bool final)
{
    if (!S_ISDIR(st.st_mode))
        return false;
    const auto owner = ::geteuid();
    if (final)
        return st.st_uid == owner && (st.st_mode & 07777) == 0700;
    // Every traversed ancestor must belong to root or the current owner and
    // must not allow a different account to replace an entry. In particular
    // canonicalizing a path is not a substitute for no-follow traversal.
    return (st.st_uid == 0 || st.st_uid == owner) && (st.st_mode & 0022) == 0;
}

bool supportedFilesystem(int dir)
{
    struct statfs fs{};
    if (::fstatfs(dir, &fs) != 0)
        return false;
    switch (fs.f_type) {
    case EXT4_SUPER_MAGIC:
    case XFS_SUPER_MAGIC:
    case BTRFS_SUPER_MAGIC:
    // tmpfs only persists across processes, not reboot or power failure.
    case TMPFS_MAGIC:
        return true;
    default:
        return false;
    }
}

Fd openDirectory(const QString &directory, QString &error)
{
    const auto path = QFile::encodeName(directory);
    if (!path.startsWith('/') || path.contains('\0') || path.endsWith('/')) {
        fail(error, "managed credentials require an absolute protected instance directory");
        return Fd{};
    }
    const auto pieces = path.mid(1).split('/');
    Fd current(::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    struct stat state{};
    if (!current || ::fstat(current.value, &state) != 0 || !trustedDirectory(state, false)) {
        fail(error, "managed credential directory ancestry is unavailable");
        return Fd{};
    }
    for (int i = 0; i < pieces.size(); ++i) {
        const auto &part = pieces.at(i);
        if (part.isEmpty() || part == "." || part == "..") {
            fail(error, "managed credentials require canonical directory components");
            return Fd{};
        }
        Fd next(::openat(current.value, part.constData(),
                         O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
        struct stat check{}, named{};
        if (!next || ::fstat(next.value, &check) != 0
            || ::fstatat(current.value, part.constData(), &named, AT_SYMLINK_NOFOLLOW) != 0
            || !sameIdentity(check, named)
            || !trustedDirectory(check, i == pieces.size() - 1)) {
            fail(error, "managed credential directory is not protected");
            return Fd{};
        }
        current = std::move(next);
    }
    if (!supportedFilesystem(current.value) || ::fsync(current.value) != 0) {
        fail(error, "managed credential filesystem protection is unavailable");
        return Fd{};
    }
    return current;
}

bool protectedFile(const struct stat &st, bool scopeMarker = false)
{
    if (!S_ISREG(st.st_mode) || st.st_uid != ::geteuid() || st.st_nlink != 1)
        return false;
    // The pre-existing scope marker contains only the opaque instance ID.
    // Its enclosing directory is protected; no outside identity can write it.
    return scopeMarker ? (st.st_mode & 07022) == 0 : (st.st_mode & 07777) == 0600;
}

enum class ReadResult { Missing, Ok, Invalid };

ReadResult readFile(int dir, const QByteArray &name, QByteArray &bytes, int limit,
                    bool scopeMarker = false)
{
    wipe(bytes);
    Fd fd(::openat(dir, name.constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (!fd)
        return errno == ENOENT ? ReadResult::Missing : ReadResult::Invalid;
    struct stat initial{}, after{}, named{};
    if (::fstat(fd.value, &initial) != 0 || !protectedFile(initial, scopeMarker)
        || ::fstatat(dir, name.constData(), &named, AT_SYMLINK_NOFOLLOW) != 0
        || !sameIdentity(initial, named) || !protectedFile(named, scopeMarker)
        || initial.st_size < 0 || initial.st_size > limit)
        return ReadResult::Invalid;
    // Require exact complete EOF, actual I/O success and handle identity. A
    // short read that happens to look like a valid password is never accepted.
    bytes.resize(int(initial.st_size) + 1);
    int used = 0;
    while (used < bytes.size()) {
        const auto n = ::read(fd.value, bytes.data() + used, size_t(bytes.size() - used));
        if (n == 0)
            break;
        if (n < 0) {
            if (errno == EINTR)
                continue;
            wipe(bytes);
            return ReadResult::Invalid;
        }
        used += int(n);
    }
    if (used != initial.st_size || ::fstat(fd.value, &after) != 0
        || ::fstatat(dir, name.constData(), &named, AT_SYMLINK_NOFOLLOW) != 0
        || !sameIdentity(initial, after) || !sameIdentity(after, named)
        || !protectedFile(after, scopeMarker) || !protectedFile(named, scopeMarker)
        || after.st_size != initial.st_size || named.st_size != initial.st_size) {
        wipe(bytes);
        return ReadResult::Invalid;
    }
    bytes.resize(used);
    return ReadResult::Ok;
}

bool writeExclusive(int dir, const QByteArray &name, const QByteArray &bytes)
{
    Fd fd(::openat(dir, name.constData(), O_WRONLY | O_CREAT | O_EXCL
                  | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0600));
    struct stat opened{}, named{};
    if (!fd || ::fstat(fd.value, &opened) != 0 || !protectedFile(opened))
        return false;
    int used = 0;
    while (used < bytes.size()) {
        const auto n = ::write(fd.value, bytes.constData() + used, size_t(bytes.size() - used));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        used += int(n);
    }
    if (::fsync(fd.value) != 0 || ::fstatat(dir, name.constData(), &named, AT_SYMLINK_NOFOLLOW) != 0
        || !sameIdentity(opened, named) || !protectedFile(named) || named.st_size != bytes.size())
        return false;
    QByteArray readback;
    const bool exact = readFile(dir, name, readback, kMetadataLimit) == ReadResult::Ok
        && readback == bytes;
    wipe(readback);
    return exact && ::fsync(dir) == 0;
}

bool removeOwned(int dir, const QByteArray &name, bool missingAllowed = true)
{
    // Caller only supplies a name proven by the protected owner/pending
    // record. Never unlink a symlink, alias, wide-permission or foreign file.
    Fd fd(::openat(dir, name.constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (!fd)
        return missingAllowed && errno == ENOENT;
    struct stat opened{}, named{};
    return ::fstat(fd.value, &opened) == 0 && protectedFile(opened)
        && ::fstatat(dir, name.constData(), &named, AT_SYMLINK_NOFOLLOW) == 0
        && sameIdentity(opened, named) && protectedFile(named)
        && ::unlinkat(dir, name.constData(), 0) == 0 && ::fsync(dir) == 0;
}

bool generationValid(const QByteArray &gen)
{
    if (gen.size() != 32)
        return false;
    return std::all_of(gen.cbegin(), gen.cend(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

QByteArray newGeneration()
{
    auto value = QUuid::createUuid().toString(QUuid::WithoutBraces).toLatin1();
    return value.replace("-", "");
}

QByteArray secretName(const QByteArray &gen) { return QByteArray(kPrefix) + "secret-" + gen; }
QByteArray stagedName(const QByteArray &gen) { return QByteArray(kPrefix) + "descriptor-" + gen; }
QByteArray pendingStageName(const QByteArray &gen) { return QByteArray(kPrefix) + "pending-stage-" + gen; }
QByteArray credentialId(const QByteArray &id, const QByteArray &gen)
{
    return "managed-v1-" + id + "-" + gen;
}

QByteArray ownerText(const QByteArray &id) { return "version=1\ninstance=" + id + "\n"; }
QByteArray descriptorText(const QByteArray &id, const QByteArray &gen)
{
    return "version=1\ncredentialId=" + credentialId(id, gen)
        + "\npasswordFile=" + secretName(gen) + "\n";
}
QByteArray pendingText(const QByteArray &id, const QByteArray &oldGen, const QByteArray &nextGen)
{
    return ownerText(id) + "old=" + oldGen + "\nnext=" + nextGen + "\n";
}

bool validInstance(int dir, const QString &instanceId, QString &error)
{
    static const QRegularExpression allowed(QStringLiteral("^[a-z0-9][a-z0-9_-]{0,63}\\z"));
    QByteArray scope;
    if (!allowed.match(instanceId).hasMatch()
        || readFile(dir, kScope, scope, 64, true) != ReadResult::Ok
        || scope != instanceId.toUtf8())
        return fail(error, "managed credential instance ownership is unavailable");
    return true;
}

bool reservedNamesMatch(int dir, const std::set<QByteArray> &allowed)
{
    Fd scan(::openat(dir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    if (!scan)
        return false;
    DIR *stream = ::fdopendir(scan.value);
    if (!stream)
        return false;
    scan.value = -1; // stream owns the descriptor
    bool good = true;
    for (;;) {
        errno = 0;
        const auto *entry = ::readdir(stream);
        if (!entry) {
            if (errno != 0)
                good = false;
            break;
        }
        const QByteArray name(entry->d_name);
        if (name.startsWith(kPrefix) && allowed.count(name) == 0) {
            good = false;
            break;
        }
    }
    ::closedir(stream);
    return good;
}

bool readGeneration(int dir, const QByteArray &id, QByteArray &gen, QString &error)
{
    gen.clear();
    QByteArray descriptor;
    const auto result = readFile(dir, kDescriptor, descriptor, kMetadataLimit);
    if (result == ReadResult::Missing)
        return true;
    if (result != ReadResult::Ok)
        return fail(error, "managed credential descriptor is not protected");
    const auto lead = QByteArray("version=1\ncredentialId=managed-v1-") + id + "-";
    if (!descriptor.startsWith(lead))
        return fail(error, "managed credential descriptor ownership is invalid");
    gen = descriptor.mid(lead.size(), 32);
    if (!generationValid(gen) || descriptor != descriptorText(id, gen)
        || credentialId(id, gen).size() > 128)
        return fail(error, "managed credential descriptor identity is invalid");
    return true;
}

bool readSecret(int dir, const QByteArray &gen, QByteArray &secret, QString &error)
{
    if (readFile(dir, secretName(gen), secret, 8) != ReadResult::Ok
        || !validatePasswordBytes(secret, error)) {
        wipe(secret);
        return fail(error, "managed credential material is invalid or unreadable");
    }
    return true;
}

bool readPending(int dir, const QByteArray &id, QByteArray &oldGen,
                 QByteArray &nextGen, bool &exists, QString &error)
{
    QByteArray record;
    const auto result = readFile(dir, kPending, record, kMetadataLimit);
    exists = result != ReadResult::Missing;
    if (!exists)
        return true;
    if (result != ReadResult::Ok)
        return fail(error, "managed credential transaction record is unusable");
    const auto lines = record.split('\n');
    if (lines.size() != 5 || !lines.at(2).startsWith("old=")
        || !lines.at(3).startsWith("next="))
        return fail(error, "managed credential transaction record is invalid");
    oldGen = lines.at(2).mid(4);
    nextGen = lines.at(3).mid(5);
    if ((!oldGen.isEmpty() && !generationValid(oldGen)) || !generationValid(nextGen)
        || oldGen == nextGen || record != pendingText(id, oldGen, nextGen))
        return fail(error, "managed credential transaction identity is invalid");
    return true;
}

// If the unlink took effect but its final directory sync failed, restore
// the unresolved marker if possible rather than silently treating the
// failed transaction as complete. No claim about failed media or arbitrary
// power loss is made; the caller also retains a failed transaction latch.
bool finishPending(int dir, const QByteArray &record)
{
    QByteArray actual;
    const auto before = readFile(dir, kPending, actual, kMetadataLimit);
    // Unlike cleanup of optional transaction-owned temporaries, clearing the
    // final pending record is not idempotent: absence or a different record
    // cannot prove a successful commit of THIS transaction.
    if (before == ReadResult::Ok && actual == record
        && removeOwned(dir, kPending, false))
        return true;
    // Best effort only: even if restoration succeeds, this operation still
    // returns Indeterminate. A mismatching record is never overwritten.
    if (readFile(dir, kPending, actual, kMetadataLimit) == ReadResult::Missing)
        (void)writeExclusive(dir, kPending, record);
    return false;
}

bool selectedOwner(int dir, const QByteArray &id, QString &error)
{
    QByteArray owner;
    if (readFile(dir, kOwner, owner, kMetadataLimit) != ReadResult::Ok || owner != ownerText(id))
        return fail(error, "managed credential owner marker is invalid or missing");
    return true;
}

bool validCurrent(int dir, const QByteArray &id, QByteArray &current, QString &error)
{
    if (!readGeneration(dir, id, current, error))
        return false;
    if (!current.isEmpty()) {
        QByteArray secret;
        const bool valid = readSecret(dir, current, secret, error);
        wipe(secret);
        if (!valid)
            return false;
    }
    return true;
}

std::set<QByteArray> allowedNames(const QByteArray &current)
{
    std::set<QByteArray> names{kOwner};
    if (!current.isEmpty()) {
        names.insert(kDescriptor);
        names.insert(secretName(current));
    }
    return names;
}

// An explicit password resupply may clean only strictly self-owned
// non-referenced material of an interrupted transaction. Critically, keep
// the OLD pending marker present until the new pending record is atomically
// published. Otherwise a crash in the handover would silently admit the old
// unresolved descriptor before the user's new password has committed.
bool recoverOwnedPending(int dir, const QByteArray &id, QByteArray &current,
                         QByteArray &previousRecord, QString &error)
{
    previousRecord.clear();
    QByteArray oldGen, nextGen;
    bool exists = false;
    if (!readPending(dir, id, oldGen, nextGen, exists, error))
        return false;
    if (!validCurrent(dir, id, current, error))
        return false;
    auto names = allowedNames(current);
    if (!exists)
        return reservedNamesMatch(dir, names)
            || fail(error, "unknown managed credential material requires maintenance");
    if (current != oldGen && current != nextGen)
        return fail(error, "managed credential publication outcome requires maintenance");
    names.insert(kPending);
    names.insert(secretName(nextGen));
    names.insert(stagedName(nextGen));
    if (!oldGen.isEmpty())
        names.insert(secretName(oldGen));
    // A pending-stage-* file is never listed here: a crash before its atomic
    // publication may have left such a file, but the OLD record does not
    // prove its identity. Fail closed and do not take or delete it.
    if (!reservedNamesMatch(dir, names))
        return fail(error, "unknown managed credential material requires maintenance");
    if (!removeOwned(dir, stagedName(nextGen))
        || (current != nextGen && !removeOwned(dir, secretName(nextGen)))
        || (!oldGen.isEmpty() && current != oldGen && !removeOwned(dir, secretName(oldGen))))
        return fail(error, "managed credential recovery cleanup requires maintenance");
    auto retained = allowedNames(current);
    retained.insert(kPending);
    previousRecord = pendingText(id, oldGen, nextGen);
    QByteArray observed;
    if (!reservedNamesMatch(dir, retained)
        || readFile(dir, kPending, observed, kMetadataLimit) != ReadResult::Ok
        || observed != previousRecord)
        return fail(error, "managed credential recovery record is unresolved");
    return true;
}

bool recordPending(int dir, const QByteArray &gen, const QByteArray &previousRecord,
                   const QByteArray &record)
{
    if (previousRecord.isEmpty())
        return writeExclusive(dir, kPending, record);

    // The old marker is retained during exclusive staging and validation.
    // Same-dir rename changes the name atomically, so the marker never has
    // an absence window. Interrupted unknown staging remains unclaimed and
    // requires maintenance; no automatic removal or success is reported.
    const auto stage = pendingStageName(gen);
    QByteArray observed;
    if (!writeExclusive(dir, stage, record)
        || readFile(dir, kPending, observed, kMetadataLimit) != ReadResult::Ok
        || observed != previousRecord
        || ::renameat(dir, stage.constData(), dir, kPending) != 0
        || ::fsync(dir) != 0)
        return false;
    return readFile(dir, kPending, observed, kMetadataLimit) == ReadResult::Ok
        && observed == record;
}

bool publishDescriptor(int dir, const QByteArray &staged, bool initial)
{
    if (initial) {
#if defined(SYS_renameat2) && defined(RENAME_NOREPLACE)
        if (::syscall(SYS_renameat2, dir, staged.constData(), dir, kDescriptor, RENAME_NOREPLACE) != 0)
            return false;
#else
        return false;
#endif
    } else {
        // The existing descriptor was validated inside the exclusively locked
        // owner-only directory. The threat model excludes arbitrary same-UID
        // tampering; no unconditional replacement of unknown objects.
        if (::renameat(dir, staged.constData(), dir, kDescriptor) != 0)
            return false;
    }
    return ::fsync(dir) == 0;
}
} // namespace

ManagedCredentialState managedCredentialState(const QString &directory, const QString &instanceId,
                                               QString &error)
{
    error.clear();
    auto dir = openDirectory(directory, error);
    if (!dir || !validInstance(dir.value, instanceId, error))
        return ManagedCredentialState::Unavailable;
    QByteArray owner;
    const auto state = readFile(dir.value, kOwner, owner, kMetadataLimit);
    if (state == ReadResult::Missing && reservedNamesMatch(dir.value, {}))
        return ManagedCredentialState::NotSelected;
    if (state != ReadResult::Ok || owner != ownerText(instanceId.toUtf8())) {
        fail(error, "managed credential owner marker is unresolved");
        return ManagedCredentialState::RecoveryRequired;
    }
    QByteArray pending, current;
    if (readFile(dir.value, kPending, pending, kMetadataLimit) != ReadResult::Missing
        || !validCurrent(dir.value, instanceId.toUtf8(), current, error)
        || !reservedNamesMatch(dir.value, allowedNames(current))) {
        fail(error, "managed credential state requires maintenance");
        return ManagedCredentialState::RecoveryRequired;
    }
    return ManagedCredentialState::Selected;
}

ManagedCredentialOutcome selectManagedCredentialStore(const QString &directory,
                                                    const QString &instanceId, QString &error)
{
    error.clear();
    auto dir = openDirectory(directory, error);
    if (!dir || !validInstance(dir.value, instanceId, error))
        return ManagedCredentialOutcome::Rejected;
    const auto id = instanceId.toUtf8();
    QByteArray owner;
    const auto state = readFile(dir.value, kOwner, owner, kMetadataLimit);
    if (state == ReadResult::Ok && owner == ownerText(id))
        return ManagedCredentialOutcome::Success; // selection only, not valid credentials
    if (state != ReadResult::Missing || !reservedNamesMatch(dir.value, {})) {
        fail(error, "managed credential ownership is unresolved");
        return ManagedCredentialOutcome::Rejected;
    }
    if (!writeExclusive(dir.value, kOwner, ownerText(id))) {
        fail(error, "managed credential selection could not be persisted");
        return ManagedCredentialOutcome::Indeterminate;
    }
    return ManagedCredentialOutcome::Success;
}

ManagedCredentialOutcome replaceManagedCredential(const QString &directory, const QString &instanceId,
                                                 const QByteArray &rawPassword, QString &error)
{
    error.clear();
    if (!validatePasswordBytes(rawPassword, error))
        return ManagedCredentialOutcome::Rejected;
    auto dir = openDirectory(directory, error);
    if (!dir || !validInstance(dir.value, instanceId, error))
        return ManagedCredentialOutcome::Rejected;
    const auto id = instanceId.toUtf8();
    if (!selectedOwner(dir.value, id, error))
        return ManagedCredentialOutcome::Rejected;
    QByteArray current, previousRecord;
    if (!recoverOwnedPending(dir.value, id, current, previousRecord, error))
        return ManagedCredentialOutcome::Indeterminate;
    const auto gen = newGeneration();
    if (!generationValid(gen) || gen == current || previousRecord.contains(gen)
        || credentialId(id, gen).size() > 128) {
        fail(error, "managed credential generation is unavailable");
        return ManagedCredentialOutcome::Rejected;
    }
    // Every failure after creating pending is fail-closed. A later explicit
    // password resupply may resolve a proven self-owned pending transaction.
    const auto record = pendingText(id, current, gen);
    if (!recordPending(dir.value, gen, previousRecord, record)
        || !writeExclusive(dir.value, secretName(gen), rawPassword)
        || !writeExclusive(dir.value, stagedName(gen), descriptorText(id, gen))) {
        fail(error, "managed credential staging is unresolved");
        return ManagedCredentialOutcome::Indeterminate;
    }
    QByteArray observed;
    if (!validCurrent(dir.value, id, observed, error) || observed != current
        || !publishDescriptor(dir.value, stagedName(gen), current.isEmpty())) {
        fail(error, "managed credential publication is unresolved");
        return ManagedCredentialOutcome::Indeterminate;
    }
    QByteArray verified, secret;
    const bool exact = readGeneration(dir.value, id, verified, error) && verified == gen
        && readSecret(dir.value, gen, secret, error) && secret == rawPassword;
    wipe(secret);
    auto expectedNames = allowedNames(gen);
    expectedNames.insert(kPending);
    if (!exact || (!current.isEmpty() && !removeOwned(dir.value, secretName(current)))
        || !reservedNamesMatch(dir.value, expectedNames)
        || !finishPending(dir.value, record)) {
        fail(error, "managed credential transaction is unresolved");
        return ManagedCredentialOutcome::Indeterminate;
    }
    return ManagedCredentialOutcome::Success;
}

std::optional<SecurityDescriptor> loadManagedCredential(const QString &directory,
                                                       const QString &instanceId,
                                                       QString &error)
{
    error.clear();
    auto dir = openDirectory(directory, error);
    if (!dir || !validInstance(dir.value, instanceId, error))
        return std::nullopt;
    const auto id = instanceId.toUtf8();
    QByteArray pending, gen;
    if (!selectedOwner(dir.value, id, error)
        || readFile(dir.value, kPending, pending, kMetadataLimit) != ReadResult::Missing
        || !readGeneration(dir.value, id, gen, error) || gen.isEmpty()
        || !reservedNamesMatch(dir.value, allowedNames(gen))) {
        fail(error, "managed credential configuration is unresolved");
        return std::nullopt;
    }
    SecurityDescriptor descriptor;
    descriptor.credentialId = QString::fromLatin1(credentialId(id, gen));
    if (!readSecret(dir.value, gen, descriptor.password, error))
        return std::nullopt;
    return descriptor;
}

#else

ManagedCredentialState managedCredentialState(const QString &, const QString &, QString &error)
{
    error = QStringLiteral("managed credential platform protection unavailable");
    return ManagedCredentialState::Unavailable;
}
ManagedCredentialOutcome selectManagedCredentialStore(const QString &, const QString &, QString &error)
{
    error = QStringLiteral("managed credential platform protection unavailable");
    return ManagedCredentialOutcome::Rejected;
}
ManagedCredentialOutcome replaceManagedCredential(const QString &, const QString &, const QByteArray &,
                                                 QString &error)
{
    error = QStringLiteral("managed credential platform protection unavailable");
    return ManagedCredentialOutcome::Rejected;
}
std::optional<SecurityDescriptor> loadManagedCredential(const QString &, const QString &, QString &error)
{
    error = QStringLiteral("managed credential platform protection unavailable");
    return std::nullopt;
}

#endif
} // namespace HyRemote::detail
