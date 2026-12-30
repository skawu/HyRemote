#include "detail/hymanagedcredentialstore_p.h"

#include <QFile>
#include <QCryptographicHash>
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
#include <limits>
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
constexpr auto kOwner = ".hyremote-managed-owner-v2";
constexpr auto kAuthority = ".hyremote-managed-authority-v2";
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

// No production caller may qualify an unverified persistent filesystem.
// The explicit private test target exercises process-level fault behavior only.
bool supportedFilesystem(int dir)
{
#if defined(HYREMOTE_MANAGED_V2_PRIVATE_TEST)
    struct statfs fs{};
    return ::fstatfs(dir, &fs) == 0
        && (fs.f_type == EXT4_SUPER_MAGIC || fs.f_type == TMPFS_MAGIC);
#else
    (void)dir;
    return false; // Cold-restart and supported ext4 qualification are separate gates.
#endif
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
    if (!supportedFilesystem(current.value)) {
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
                    bool scopeMarker = false, struct stat *identity = nullptr)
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
    if (identity) *identity = after;
    return ReadResult::Ok;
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


struct ProtectedBytes {
    QByteArray data;
    ~ProtectedBytes() { wipe(data); }
    ProtectedBytes() = default;
    ProtectedBytes(const ProtectedBytes &) = delete;
    ProtectedBytes &operator=(const ProtectedBytes &) = delete;
};

constexpr auto kStagePrefix = ".hyremote-managed-v2-stage-";
constexpr auto kOwnerMagic = "HYOWNER2";
constexpr auto kAuthorityMagic = "HYCREDB2";
constexpr auto kChecksumSize = 32;
constexpr auto kFixedEnvelope = 68;
constexpr auto kEnvelopeLimit = 300;

QByteArray uuidBytes() { return QUuid::createUuid().toRfc4122(); }
bool validUuid(const QByteArray &id)
{
    return id.size() == 16 && id != QByteArray(16, '\0');
}
void appendU64(QByteArray &b, quint64 value, int n)
{
    for (int i = n - 1; i >= 0; --i)
        b.append(char((value >> (8 * i)) & 0xff));
}
quint64 getU64(const QByteArray &b, int offset, int n)
{
    quint64 v = 0;
    for (int i = 0; i < n; ++i)
        v = (v << 8) | static_cast<unsigned char>(b.at(offset + i));
    return v;
}
void addChecksum(QByteArray &b)
{
    // Only inside this protected envelope; never export this checksum.
    b.append(QCryptographicHash::hash(b, QCryptographicHash::Sha256));
}
bool validChecksum(const QByteArray &b)
{
    if (b.size() < kChecksumSize) return false;
    ProtectedBytes prefix;
    prefix.data = b.left(b.size() - kChecksumSize);
    return QCryptographicHash::hash(prefix.data, QCryptographicHash::Sha256)
        == b.right(kChecksumSize);
}
QByteArray credentialId(const QByteArray &scope, const QByteArray &token)
{
    return "managed-v2-" + scope + "-" + token.toHex();
}
QByteArray ownerBytes(const QByteArray &scope, const QByteArray &epoch)
{
    QByteArray b(kOwnerMagic);
    appendU64(b, 2, 2);
    appendU64(b, 8 + 2 + 2 + 16 + 1 + scope.size() + kChecksumSize, 2);
    b.append(epoch);
    b.append(char(scope.size()));
    b.append(scope);
    addChecksum(b);
    return b;
}
bool parseOwner(const QByteArray &b, const QByteArray &scope, QByteArray &epoch)
{
    if (b.size() < 61 || b.size() > 125 || !b.startsWith(kOwnerMagic)
        || getU64(b, 8, 2) != 2 || getU64(b, 10, 2) != quint64(b.size())
        || !validChecksum(b))
        return false;
    epoch = b.mid(12, 16);
    return validUuid(epoch) && b == ownerBytes(scope, epoch);
}

enum class Phase : unsigned char { Prepared = 1, CommitIntent = 2 };
struct Envelope {
    Phase phase = Phase::Prepared;
    ManagedCredentialToken token;
    quint64 revision = 0;
    ProtectedBytes secret;
};
bool validToken(const ManagedCredentialToken &t, const QByteArray &epoch)
{
    return validUuid(t.epoch) && t.epoch == epoch && validUuid(t.transactionId)
        && t.expectedRevision < std::numeric_limits<quint64>::max();
}
bool sameToken(const ManagedCredentialToken &a, const ManagedCredentialToken &b)
{
    return a.epoch == b.epoch && a.transactionId == b.transactionId
        && a.expectedRevision == b.expectedRevision;
}
void serialize(const QByteArray &scope, const Envelope &e, ProtectedBytes &out)
{
    auto &b = out.data;
    wipe(b);
    b = QByteArray(kAuthorityMagic);
    appendU64(b, 2, 2);
    const auto id = credentialId(scope, e.token.transactionId);
    appendU64(b, kFixedEnvelope + scope.size() + id.size() + e.secret.data.size() + kChecksumSize, 2);
    b.append(char(e.phase)); b.append(char(1));
    appendU64(b, 0, 2);
    b.append(char(scope.size())); b.append(char(id.size()));
    b.append(char(e.secret.data.size())); b.append(char(0));
    b.append(e.token.epoch);
    appendU64(b, e.revision, 8);
    appendU64(b, e.token.expectedRevision, 8);
    b.append(e.token.transactionId);
    b.append(scope);
    b.append(id);
    b.append(e.secret.data);
    addChecksum(b);
}
bool parseEnvelope(const QByteArray &b, const QByteArray &scope, const QByteArray &epoch,
                   Envelope &e, QString &error)
{
    if (b.size() < kFixedEnvelope + kChecksumSize + 2 || b.size() > kEnvelopeLimit
        || !b.startsWith(kAuthorityMagic) || getU64(b, 8, 2) != 2
        || getU64(b, 10, 2) != quint64(b.size()) || !validChecksum(b)
        || getU64(b, 13, 1) != 1 || getU64(b, 14, 2) != 0 || getU64(b, 19, 1) != 0)
        return false;
    const auto phase = getU64(b, 12, 1);
    const auto nScope = int(getU64(b, 16, 1));
    const auto nId = int(getU64(b, 17, 1));
    const auto nSecret = int(getU64(b, 18, 1));
    if ((phase != 1 && phase != 2) || nScope < 1 || nScope > 64
        || nId < 1 || nId > 128 || nSecret > 8
        || kFixedEnvelope + nScope + nId + nSecret + kChecksumSize != b.size()
        || b.mid(kFixedEnvelope, nScope) != scope)
        return false;
    e.phase = static_cast<Phase>(phase);
    e.token.epoch = b.mid(20, 16);
    e.revision = getU64(b, 36, 8);
    e.token.expectedRevision = getU64(b, 44, 8);
    e.token.transactionId = b.mid(52, 16);
    if (!validToken(e.token, epoch) || e.revision != e.token.expectedRevision + 1
        || credentialId(scope, e.token.transactionId) != b.mid(kFixedEnvelope + nScope, nId)
        || (e.phase == Phase::Prepared && nSecret != 0)
        || (e.phase == Phase::CommitIntent && nSecret == 0))
        return false;
    wipe(e.secret.data);
    e.secret.data = b.mid(kFixedEnvelope + nScope + nId, nSecret);
    if (e.phase == Phase::CommitIntent && !validatePasswordBytes(e.secret.data, error))
        return false;
    ProtectedBytes canonical;
    serialize(scope, e, canonical);
    return b == canonical.data;
}

struct Current {
    bool present = false;
    struct stat identity{};
    ProtectedBytes blob;
    Envelope envelope;
};
bool readOwner(int dir, const QByteArray &scope, QByteArray &epoch, QString &error)
{
    QByteArray b;
    if (readFile(dir, kOwner, b, kMetadataLimit) != ReadResult::Ok
        || !parseOwner(b, scope, epoch))
        return fail(error, "managed credential owner unresolved");
    return true;
}
bool readCurrent(int dir, const QByteArray &scope, const QByteArray &epoch,
                 Current &c, QString &error)
{
    auto state = readFile(dir, kAuthority, c.blob.data, kEnvelopeLimit, false, &c.identity);
    c.present = state == ReadResult::Ok;
    if (state == ReadResult::Invalid
        || (c.present && !parseEnvelope(c.blob.data, scope, epoch, c.envelope, error))
        || !reservedNamesMatch(dir, c.present ? std::set<QByteArray>{kOwner, kAuthority}
                                            : std::set<QByteArray>{kOwner}))
        return fail(error, "managed credential authority unresolved");
    return true;
}
// Only new exclusive inode bytes are eligible for a proof. Existing-inode
// fsync/readback are not proofs after a prior writeback error. Unresolved
// staging is deliberately never adopted or removed by this private slice.
bool publishExact(int dir, const QByteArray &target, const QByteArray &oldBytes,
                  const struct stat *oldIdentity, const QByteArray &bytes,
                  const QByteArray &transactionId, std::set<QByteArray> allowed)
{
    const QByteArray stage = QByteArray(kStagePrefix) + transactionId.toHex() + "-" + uuidBytes().toHex();
    if (!reservedNamesMatch(dir, allowed))
        return false;
    Fd fd(::openat(dir, stage.constData(), O_WRONLY | O_CREAT | O_EXCL
                  | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0600));
    struct stat inode{}, named{};
    if (!fd || ::fstat(fd.value, &inode) != 0 || !protectedFile(inode))
        return false;
    // On a pre-publication write/sync error, clean only the exact inode
    // created by THIS call, provided the stable authority is still exact.
    // A failed cleanup sync confers no success; no cleanup after rename attempt.
    auto discardOwnStage = [&]() {
        struct stat stageNow{}, targetNow{};
        ProtectedBytes stable;
        const auto state=readFile(dir, target, stable.data, kMetadataLimit, false, &targetNow);
        if (!((oldIdentity && state==ReadResult::Ok && sameIdentity(*oldIdentity,targetNow)
               && stable.data==oldBytes) || (!oldIdentity && state==ReadResult::Missing)))
            return;
        if (::fstatat(dir, stage.constData(), &stageNow, AT_SYMLINK_NOFOLLOW)!=0
            || !sameIdentity(inode,stageNow) || !protectedFile(stageNow))
            return;
        auto names=allowed;
        names.insert(stage);
        if (!reservedNamesMatch(dir,names))
            return;
        if (::unlinkat(dir,stage.constData(),0)==0)
            (void)::fsync(dir); // failure remains Unknown; no assertion about cleanup durability
    };
    int used = 0;
    while (used < bytes.size()) {
        auto n = ::write(fd.value, bytes.constData()+used, size_t(bytes.size()-used));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { discardOwnStage(); return false; }
        used += int(n);
    }
    if (::fsync(fd.value) != 0) { discardOwnStage(); return false; }
    ProtectedBytes observed;
    if (readFile(dir, stage, observed.data, kMetadataLimit, false, &named) != ReadResult::Ok
        || !sameIdentity(inode, named) || observed.data != bytes || ::fsync(dir) != 0) {
        discardOwnStage();
        return false;
    }
    const auto current = readFile(dir, target, observed.data, kMetadataLimit, false, &named);
    allowed.insert(stage);
    if (!reservedNamesMatch(dir, allowed))
        return false;
    if (oldIdentity) {
        if (current != ReadResult::Ok || !sameIdentity(*oldIdentity, named)
            || observed.data != oldBytes || ::renameat(dir, stage.constData(), dir, target.constData()) != 0)
            return false;
    } else {
        if (current != ReadResult::Missing)
            return false;
#if defined(SYS_renameat2) && defined(RENAME_NOREPLACE)
        if (::syscall(SYS_renameat2, dir, stage.constData(), dir, target.constData(), RENAME_NOREPLACE) != 0)
            return false;
#else
        return false;
#endif
    }
    if (::fsync(dir) != 0)
        return false;
    allowed.erase(stage);
    allowed.insert(target);
    return readFile(dir, target, observed.data, kMetadataLimit, false, &named) == ReadResult::Ok
        && sameIdentity(inode, named) && observed.data == bytes
        && reservedNamesMatch(dir, allowed);
}
bool qualifyCurrent(int dir, const QByteArray &scope, const QByteArray &epoch, Current &c, QString &error)
{
    ProtectedBytes expected;
    expected.data = c.blob.data;
    if (!c.present || !publishExact(dir, kAuthority, expected.data, &c.identity, expected.data,
                                    c.envelope.token.transactionId, {kOwner, kAuthority}))
        return fail(error, "managed credential durability unresolved");
    // Keep handle identity fresh for subsequent publication within the same operation.
    QByteArray ownerEpoch;
    if (!validInstance(dir, QString::fromLatin1(scope), error)
        || !readOwner(dir, scope, ownerEpoch, error) || ownerEpoch != epoch
        || !readCurrent(dir, scope, epoch, c, error) || !c.present || c.blob.data != expected.data)
        return fail(error, "managed credential identity unresolved");
    return true;
}
ManagedCredentialOutcome unresolved(QString &error)
{
    fail(error, "managed credential outcome unknown");
    return ManagedCredentialOutcome::Indeterminate;
}
ManagedCredentialOutcome replaceImpl(const QString &directory, const QString &instanceId,
                                      const ManagedCredentialToken &token, const QByteArray &rawPassword,
                                      bool recovery, QString &error)
{
    error.clear();
    auto dir = openDirectory(directory, error);
    const auto scope = instanceId.toUtf8();
    QByteArray epoch;
    Current current;
    // All readonly preconditions, including tokens, precede any persistent write.
    if (!dir || !validInstance(dir.value, instanceId, error)
        || !readOwner(dir.value, scope, epoch, error) || !validToken(token, epoch)
        || !readCurrent(dir.value, scope, epoch, current, error))
        return ManagedCredentialOutcome::Rejected;
    if (current.present && sameToken(current.envelope.token, token))
        return unresolved(error); // Explicit query only, no repeated write.
    if (token.expectedRevision != (current.present ? current.envelope.revision : 0)
        || (current.present && token.transactionId == current.envelope.token.transactionId)
        || recovery != (current.present && current.envelope.phase == Phase::Prepared)
        || !validatePasswordBytes(rawPassword, error))
        return ManagedCredentialOutcome::Rejected;
    if (current.present && !qualifyCurrent(dir.value, scope, epoch, current, error))
        return unresolved(error); // qualification has attempted persistent mutation
    Envelope proposed;
    proposed.token = token;
    proposed.revision = token.expectedRevision + 1;
    ProtectedBytes pending;
    serialize(scope, proposed, pending);
    if (!publishExact(dir.value, kAuthority, current.blob.data,
                      current.present ? &current.identity : nullptr, pending.data,
                      token.transactionId, current.present ? std::set<QByteArray>{kOwner, kAuthority}
                                                           : std::set<QByteArray>{kOwner}))
        return unresolved(error);
    Current prepared;
    if (!readCurrent(dir.value, scope, epoch, prepared, error) || !prepared.present
        || prepared.blob.data != pending.data)
        return unresolved(error);
    proposed.phase = Phase::CommitIntent;
    proposed.secret.data = rawPassword;
    ProtectedBytes committed;
    serialize(scope, proposed, committed);
    if (!publishExact(dir.value, kAuthority, prepared.blob.data, &prepared.identity, committed.data,
                      token.transactionId, {kOwner, kAuthority}))
        return unresolved(error);
    QByteArray epochAfter;
    if (!validInstance(dir.value, instanceId, error)
        || !readOwner(dir.value, scope, epochAfter, error) || epochAfter != epoch)
        return unresolved(error);
    return ManagedCredentialOutcome::Success;
}
} // namespace

ManagedCredentialState managedCredentialState(const QString &directory, const QString &instanceId,
                                               QString &error)
{
    error.clear();
    auto dir = openDirectory(directory, error);
    if (!dir || !validInstance(dir.value, instanceId, error))
        return ManagedCredentialState::Unavailable;
    if (reservedNamesMatch(dir.value, {})) return ManagedCredentialState::NotSelected;
    QByteArray epoch;
    Current c;
    if (!readOwner(dir.value, instanceId.toUtf8(), epoch, error)
        || !readCurrent(dir.value, instanceId.toUtf8(), epoch, c, error)
        || (c.present && c.envelope.phase == Phase::Prepared))
        return ManagedCredentialState::RecoveryRequired;
    return ManagedCredentialState::Selected; // Observed state only, not qualification.
}

ManagedCredentialOutcome selectManagedCredentialStore(const QString &directory,
                                                       const QString &instanceId, QString &error)
{
    error.clear();
    auto dir = openDirectory(directory, error);
    const auto scope = instanceId.toUtf8();
    if (!dir || !validInstance(dir.value, instanceId, error))
        return ManagedCredentialOutcome::Rejected;
    QByteArray epoch, owner;
    struct stat identity{};
    const auto old = readFile(dir.value, kOwner, owner, kMetadataLimit, false, &identity);
    if (old == ReadResult::Ok) {
        Current c;
        if (!parseOwner(owner, scope, epoch) || !readCurrent(dir.value, scope, epoch, c, error))
            return ManagedCredentialOutcome::Rejected;
        // Selection requalifies only exact protected owner, never upgrades authority.
        if (!publishExact(dir.value, kOwner, owner, &identity, owner, epoch,
                          c.present ? std::set<QByteArray>{kOwner, kAuthority} : std::set<QByteArray>{kOwner}))
            return unresolved(error);
    } else {
        if (old != ReadResult::Missing || !reservedNamesMatch(dir.value, {}))
            return ManagedCredentialOutcome::Rejected;
        epoch = uuidBytes();
        if (!validUuid(epoch)) return ManagedCredentialOutcome::Rejected;
        if (!publishExact(dir.value, kOwner, {}, nullptr, ownerBytes(scope, epoch), epoch, {}))
            return unresolved(error);
    }
    return ManagedCredentialOutcome::Success;
}
std::optional<ManagedCredentialSnapshot> managedCredentialSnapshot(const QString &directory,
                                                       const QString &instanceId, QString &error)
{
    error.clear();
    auto dir = openDirectory(directory, error);
    const auto scope = instanceId.toUtf8();
    QByteArray epoch;
    Current c;
    if (!dir || !validInstance(dir.value, instanceId, error)
        || !readOwner(dir.value, scope, epoch, error)
        || !readCurrent(dir.value, scope, epoch, c, error))
        return std::nullopt;
    return ManagedCredentialSnapshot{epoch, c.present ? c.envelope.revision : 0};
}
ManagedCredentialOutcome replaceManagedCredential(const QString &directory, const QString &instanceId,
                                                 const ManagedCredentialToken &token,
                                                 const QByteArray &rawPassword, QString &error)
{
    return replaceImpl(directory, instanceId, token, rawPassword, false, error);
}
ManagedCredentialOutcome recoverManagedCredential(const QString &directory, const QString &instanceId,
                                                 const ManagedCredentialToken &token,
                                                 const QByteArray &rawPassword, QString &error)
{
    return replaceImpl(directory, instanceId, token, rawPassword, true, error);
}
ManagedCredentialQuery queryManagedCredential(const QString &directory, const QString &instanceId,
                                               const ManagedCredentialToken &token, QString &error)
{
    error.clear();
    auto dir = openDirectory(directory, error);
    const auto scope = instanceId.toUtf8();
    QByteArray epoch;
    Current c;
    if (!dir || !validInstance(dir.value, instanceId, error)
        || !readOwner(dir.value, scope, epoch, error) || !validToken(token, epoch)
        || !readCurrent(dir.value, scope, epoch, c, error) || !c.present
        || !sameToken(c.envelope.token, token)
        || !qualifyCurrent(dir.value, scope, epoch, c, error))
        return ManagedCredentialQuery::Unverifiable;
    return c.envelope.phase == Phase::Prepared ? ManagedCredentialQuery::Prepared
                                               : ManagedCredentialQuery::Committed;
}
std::optional<SecurityDescriptor> loadManagedCredential(const QString &directory,
                                                       const QString &instanceId, QString &error)
{
    error.clear();
    auto dir = openDirectory(directory, error);
    const auto scope = instanceId.toUtf8();
    QByteArray epoch;
    Current c;
    if (!dir || !validInstance(dir.value, instanceId, error)
        || !readOwner(dir.value, scope, epoch, error)
        || !readCurrent(dir.value, scope, epoch, c, error)
        || !c.present || c.envelope.phase != Phase::CommitIntent
        || !qualifyCurrent(dir.value, scope, epoch, c, error))
        return std::nullopt;
    SecurityDescriptor result;
    result.credentialId = QString::fromLatin1(credentialId(scope, c.envelope.token.transactionId));
    result.password = std::move(c.envelope.secret.data);
    return result;
}

#else

ManagedCredentialState managedCredentialState(const QString &, const QString &, QString &error)
{
    error = QStringLiteral("managed credential platform unavailable");
    return ManagedCredentialState::Unavailable;
}
ManagedCredentialOutcome selectManagedCredentialStore(const QString &, const QString &, QString &)
{ return ManagedCredentialOutcome::Rejected; }
std::optional<ManagedCredentialSnapshot> managedCredentialSnapshot(const QString &, const QString &, QString &)
{ return std::nullopt; }
ManagedCredentialOutcome replaceManagedCredential(const QString &, const QString &, const ManagedCredentialToken &,
                                                 const QByteArray &, QString &)
{ return ManagedCredentialOutcome::Rejected; }
ManagedCredentialOutcome recoverManagedCredential(const QString &, const QString &, const ManagedCredentialToken &,
                                                 const QByteArray &, QString &)
{ return ManagedCredentialOutcome::Rejected; }
ManagedCredentialQuery queryManagedCredential(const QString &, const QString &, const ManagedCredentialToken &, QString &)
{ return ManagedCredentialQuery::Unverifiable; }
std::optional<SecurityDescriptor> loadManagedCredential(const QString &, const QString &, QString &)
{ return std::nullopt; }
#endif
} // namespace HyRemote::detail
