#include "detail/hysecuritydescriptor_p.h"
#include "detail/hymanagedcredentialstore_p.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QTemporaryDir>

#include <cstdio>

#if defined(Q_OS_LINUX)
#include <csignal>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

bool writeFile(const QString &path, const QByteArray &content)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return file.write(content) == content.size();
}

bool check(bool condition, const char *message)
{
    if (!condition)
        std::fprintf(stderr, "FAIL: %s\n", message);
    return condition;
}

#if defined(Q_OS_LINUX)
bool managedStoreTests()
{
    using namespace HyRemote::detail;
    const QString id = QStringLiteral("managed-test");
    // Use this target's trusted build directory instead of assuming a
    // normal world-writable /tmp is approved credential ancestry.
    QTemporaryDir temp(QDir::currentPath() + QStringLiteral("/hy-managed-XXXXXX"));
    if (!check(temp.isValid(), "managed fixture directory available")
        || !check(writeFile(temp.filePath(QStringLiteral(".hyremote-instance")), id.toUtf8()),
                  "named scope marker created"))
        return false;
    const QString directory = QFileInfo(temp.path()).canonicalFilePath();
    QLockFile scopeLock(temp.filePath(QStringLiteral(".hyremote-instance.lock")));
    scopeLock.setStaleLockTime(0);
    if (!check(scopeLock.tryLock(0), "managed test owns actual scope lock"))
        return false;
    QString error;

    // First selection must never adopt an unowned reserved descriptor or an
    // inconsistent owner marker, even if their permissions look acceptable.
    QTemporaryDir foreign(QDir::currentPath() + QStringLiteral("/hy-managed-foreign-XXXXXX"));
    if (!check(foreign.isValid(), "unknown owner fixture directory available")
        || !check(writeFile(foreign.filePath(QStringLiteral(".hyremote-instance")), id.toUtf8()),
                  "unknown owner fixture scope marker"))
        return false;
    const auto foreignDirectory = QFileInfo(foreign.path()).canonicalFilePath();
    QLockFile foreignLock(foreign.filePath(QStringLiteral(".hyremote-instance.lock")));
    foreignLock.setStaleLockTime(0);
    const auto foreignDescriptor = foreign.filePath(QStringLiteral(".hyremote-managed-security-v1"));
    const auto foreignOwner = foreign.filePath(QStringLiteral(".hyremote-managed-owner-v1"));
    if (!check(foreignLock.tryLock(0), "unknown owner fixture owns scope lock")
        || !check(writeFile(foreignDescriptor, "unowned descriptor")
                  && ::chmod(QFile::encodeName(foreignDescriptor).constData(), 0600) == 0,
                  "pre-existing unknown descriptor fixture")
        || !check(selectManagedCredentialStore(foreignDirectory, id, error) == ManagedCredentialOutcome::Rejected,
                  "first selection rejects existing unknown descriptor")
        || !check(!QFileInfo::exists(foreignOwner), "no invented ownership on selection failure")
        || !check(writeFile(foreignOwner, "wrong owner")
                  && ::chmod(QFile::encodeName(foreignOwner).constData(), 0600) == 0,
                  "unknown owner marker fixture")
        || !check(selectManagedCredentialStore(foreignDirectory, id, error) == ManagedCredentialOutcome::Rejected,
                  "selection refuses inconsistent owner"))
        return false;
    QFile unknownDescriptor(foreignDescriptor), unknownOwner(foreignOwner);
    if (!check(unknownDescriptor.open(QIODevice::ReadOnly)
               && unknownDescriptor.readAll() == "unowned descriptor"
               && unknownOwner.open(QIODevice::ReadOnly) && unknownOwner.readAll() == "wrong owner",
               "unknown descriptor and owner contents unchanged"))
        return false;
    if (!check(managedCredentialState(directory, id, error) == ManagedCredentialState::NotSelected,
               "no managed marker before explicit selection")
        || !check(selectManagedCredentialStore(directory, id, error) == ManagedCredentialOutcome::Success, "explicit selection persists")
        || !check(managedCredentialState(directory, id, error) == ManagedCredentialState::Selected,
                  "persisted selection observed independently")
        || !check(!loadManagedCredential(directory, id, error),
                  "selected scope without password cannot load")
        || !check(replaceManagedCredential(directory, id, QByteArray("abc\n"), error) == ManagedCredentialOutcome::Rejected,
                  "raw API input never truncates a newline")
        || !check(replaceManagedCredential(directory, id, QByteArray("alpha7"), error) == ManagedCredentialOutcome::Success,
                  "first protected credential committed"))
        return false;
    const auto first = loadManagedCredential(directory, id, error);
    if (!check(first && first->password == QByteArray("alpha7"), "first credential independently loaded"))
        return false;
    const auto firstGen = first->credentialId.section(QLatin1Char('-'), -1);
    const QString firstFile = temp.filePath(QStringLiteral(".hyremote-managed-secret-") + firstGen);
    const QString stable = temp.filePath(QStringLiteral(".hyremote-managed-security-v1"));
    struct stat secretStat{}, descriptorStat{};
    if (!check(::stat(QFile::encodeName(firstFile).constData(), &secretStat) == 0
               && (secretStat.st_mode & 07777) == 0600 && secretStat.st_nlink == 1
               && secretStat.st_uid == ::geteuid(), "secret created owner-only")
        || !check(::stat(QFile::encodeName(stable).constData(), &descriptorStat) == 0
                  && (descriptorStat.st_mode & 07777) == 0600, "descriptor created owner-only")
        || !check(replaceManagedCredential(directory, id, QByteArray("123456789"), error) == ManagedCredentialOutcome::Rejected,
                  "invalid update rejected")
        || !check(!loadManagedCredential(directory, QStringLiteral("foreign"), error),
                  "different scope cannot read managed material")
        || !check(replaceManagedCredential(directory, id, QByteArray("beta8"), error) == ManagedCredentialOutcome::Success,
                  "atomic second generation committed"))
        return false;
    auto second = loadManagedCredential(directory, id, error);
    if (!check(second && second->password == QByteArray("beta8")
               && second->credentialId != first->credentialId, "only new generation loaded")
        || !check(!QFileInfo::exists(firstFile), "old proven generation removed"))
        return false;
    const QString secondGen = second->credentialId.section(QLatin1Char('-'), -1);
    const QString secondFile = temp.filePath(QStringLiteral(".hyremote-managed-secret-") + secondGen);
    const QString alias = temp.filePath(QStringLiteral("foreign-alias"));
    const auto nativeSecond = QFile::encodeName(secondFile);
    const auto nativeAlias = QFile::encodeName(alias);
    if (!check(::link(nativeSecond.constData(), nativeAlias.constData()) == 0, "hardlink fixture created")
        || !check(!loadManagedCredential(directory, id, error), "hardlinked secret rejected")
        || !check(replaceManagedCredential(directory, id, QByteArray("newpass"), error) != ManagedCredentialOutcome::Success,
                  "hardlinked old material cannot be replaced")
        || !check(QFileInfo::exists(alias) && QFileInfo::exists(secondFile), "hardlinks not deleted")
        || !check(::unlink(nativeAlias.constData()) == 0, "hardlink fixture removed")
        || !check(::chmod(nativeSecond.constData(), 0644) == 0, "wide permission fixture")
        || !check(!loadManagedCredential(directory, id, error), "wide permission secret rejected")
        || !check(::chmod(nativeSecond.constData(), 0600) == 0, "fixture permission restored"))
        return false;
    // A link at the actual secret name must be rejected, not just an
    // unrelated reserved name. Restore the fixture without altering its bytes.
    const auto displaced = temp.filePath(QStringLiteral("displaced-material"));
    const auto nativeDisplaced = QFile::encodeName(displaced);
    if (!check(::rename(nativeSecond.constData(), nativeDisplaced.constData()) == 0,
               "credential symlink fixture moves actual material")
        || !check(::symlink(nativeDisplaced.constData(), nativeSecond.constData()) == 0,
                  "actual secret symlink fixture")
        || !check(!loadManagedCredential(directory, id, error), "actual secret symlink rejected")
        || !check(replaceManagedCredential(directory, id, QByteArray("newpass"), error) != ManagedCredentialOutcome::Success,
                  "linked secret cannot enter a new transaction")
        || !check(QFileInfo(secondFile).isSymLink() && QFileInfo::exists(displaced),
                  "linked file and material not removed")
        || !check(::unlink(nativeSecond.constData()) == 0
                  && ::rename(nativeDisplaced.constData(), nativeSecond.constData()) == 0,
                  "secret fixture restored"))
        return false;
    const QString outside = temp.filePath(QStringLiteral("unowned.txt"));
    const QString symlink = temp.filePath(QStringLiteral(".hyremote-managed-foreign"));
    if (!check(writeFile(outside, "unowned payload"), "non-owned fixture")
        || !check(::symlink(QFile::encodeName(outside).constData(), QFile::encodeName(symlink).constData()) == 0,
                  "reserved symlink fixture")
        || !check(replaceManagedCredential(directory, id, QByteArray("newpass"), error) != ManagedCredentialOutcome::Success,
                  "unknown reserved symlink fails closed")
        || !check(QFileInfo(symlink).isSymLink() && QFileInfo::exists(outside),
                  "unknown symlink and target never removed")
        || !check(::unlink(QFile::encodeName(symlink).constData()) == 0, "symlink fixture removed"))
        return false;
    QFile untouched(outside);
    if (!check(untouched.open(QIODevice::ReadOnly) && untouched.readAll() == "unowned payload",
               "foreign payload unchanged"))
        return false;

    // A strictly self-owned pending record can be recovered only by
    // explicitly supplying a new password; a normal load never chooses a side.
    const QByteArray pendingGen("0123456789abcdef0123456789abcdef");
    const QString pending = temp.filePath(QStringLiteral(".hyremote-managed-pending-v1"));
    const QString staged = temp.filePath(QStringLiteral(".hyremote-managed-secret-")
                                        + QString::fromLatin1(pendingGen));
    const QByteArray pendingRecord = "version=1\ninstance=" + id.toUtf8()
        + "\nold=" + secondGen.toLatin1() + "\nnext=" + pendingGen + "\n";
    if (!check(writeFile(pending, pendingRecord) && writeFile(staged, "partial"),
               "interrupted self-owned fixture written")
        || !check(::chmod(QFile::encodeName(pending).constData(), 0600) == 0
                  && ::chmod(QFile::encodeName(staged).constData(), 0600) == 0,
                  "interrupted fixture owner-only")
        || !check(!loadManagedCredential(directory, id, error), "pending refuses old credential")
        || !check(managedCredentialState(directory, id, error) == ManagedCredentialState::RecoveryRequired,
                  "pending state observable")
        || !check(replaceManagedCredential(directory, id, QByteArray("gamma9"), error) == ManagedCredentialOutcome::Success,
                  "explicit new password recovers proven interrupted state")
        || !check(!QFileInfo::exists(pending) && !QFileInfo::exists(staged),
                  "only proven pending material removed"))
        return false;
    auto recovered = loadManagedCredential(directory, id, error);
    if (!check(recovered && recovered->password == QByteArray("gamma9"), "recovered current generation")
        || !check(::chmod(QFile::encodeName(directory).constData(), 0755) == 0, "wide directory fixture")
        || !check(!loadManagedCredential(directory, id, error), "wide directory rejected")
        || !check(::chmod(QFile::encodeName(directory).constData(), 0700) == 0, "directory permission restored"))
        return false;

    // Real process interruption during the actual pending-record write:
    // RLIMIT_FSIZE forces a short write followed by SIGXFSZ; the new process
    // must not accept any old or partial credential on the preserved tree.
    scopeLock.unlock();
    const pid_t child = ::fork();
    if (!check(child >= 0, "fork real interruption probe"))
        return false;
    if (child == 0) {
        QLockFile childLock(temp.filePath(QStringLiteral(".hyremote-instance.lock")));
        childLock.setStaleLockTime(0);
        if (!childLock.tryLock(0))
            _exit(89);
        std::signal(SIGXFSZ, SIG_DFL);
        const struct rlimit noCore{0, 0};
        const struct rlimit limit{32, 32};
        if (::setrlimit(RLIMIT_CORE, &noCore) != 0 || ::setrlimit(RLIMIT_FSIZE, &limit) != 0)
            _exit(90);
        const bool ok = replaceManagedCredential(directory, id, QByteArray("delta6"), error)
            == ManagedCredentialOutcome::Success;
        _exit(ok ? 91 : 92);
    }
    int status = 0;
    if (!check(::waitpid(child, &status, 0) == child
               && WIFSIGNALED(status) && WTERMSIG(status) == SIGXFSZ,
               "real transaction interrupted by file write failure")
        || !check(scopeLock.tryLock(0), "new process owner reacquires dead child's scope lock")
        || !check(QFileInfo::exists(pending), "interrupted pending marker preserved")
        || !check(!loadManagedCredential(directory, id, error), "interrupted write blocks normal load")
        || !check(replaceManagedCredential(directory, id, QByteArray("other"), error) == ManagedCredentialOutcome::Indeterminate,
                  "damaged pending marker not automatically adopted")
        || !check(QFileInfo::exists(pending), "unknown pending marker not deleted"))
        return false;
    // A separate real process is interrupted during the *handover* from an
    // already unresolved transaction to a new pending record. The old
    // pending must survive byte-for-byte; an unknown half-written staging
    // entry must remain untouched and block subsequent recovery.
    QTemporaryDir rollover(QDir::currentPath() + QStringLiteral("/hy-managed-rollover-XXXXXX"));
    if (!check(rollover.isValid(), "rollover fixture directory")
        || !check(writeFile(rollover.filePath(QStringLiteral(".hyremote-instance")), id.toUtf8()),
                  "rollover fixture scope marker"))
        return false;
    const auto rollDirectory = QFileInfo(rollover.path()).canonicalFilePath();
    const auto rollLockPath = rollover.filePath(QStringLiteral(".hyremote-instance.lock"));
    QLockFile rollLock(rollLockPath);
    rollLock.setStaleLockTime(0);
    if (!check(rollLock.tryLock(0), "rollover test owns scope lock")
        || !check(selectManagedCredentialStore(rollDirectory, id, error) == ManagedCredentialOutcome::Success,
                  "rollover scope selected")
        || !check(replaceManagedCredential(rollDirectory, id, QByteArray("seed7"), error)
                  == ManagedCredentialOutcome::Success, "rollover prior generation committed"))
        return false;
    const auto prior = loadManagedCredential(rollDirectory, id, error);
    if (!check(prior.has_value(), "rollover prior credential loaded"))
        return false;
    const auto priorGen = prior->credentialId.section(QLatin1Char('-'), -1);
    const auto rollPending = rollover.filePath(QStringLiteral(".hyremote-managed-pending-v1"));
    const auto oldStage = rollover.filePath(QStringLiteral(".hyremote-managed-secret-")
                                           + QString::fromLatin1(pendingGen));
    const QByteArray oldRecord = "version=1\ninstance=" + id.toUtf8()
        + "\nold=" + priorGen.toLatin1() + "\nnext=" + pendingGen + "\n";
    if (!check(writeFile(rollPending, oldRecord) && writeFile(oldStage, "partial"),
               "old owned interrupted record prepared")
        || !check(::chmod(QFile::encodeName(rollPending).constData(), 0600) == 0
                  && ::chmod(QFile::encodeName(oldStage).constData(), 0600) == 0,
                  "old interrupted material protected"))
        return false;
    rollLock.unlock();
    const pid_t rolloverChild = ::fork();
    if (!check(rolloverChild >= 0, "fork pending handover interruption"))
        return false;
    if (rolloverChild == 0) {
        QLockFile childLock(rollLockPath);
        childLock.setStaleLockTime(0);
        if (!childLock.tryLock(0))
            _exit(89);
        std::signal(SIGXFSZ, SIG_DFL);
        const struct rlimit noCore{0, 0};
        const struct rlimit limit{32, 32};
        if (::setrlimit(RLIMIT_CORE, &noCore) != 0 || ::setrlimit(RLIMIT_FSIZE, &limit) != 0)
            _exit(90);
        const auto outcome = replaceManagedCredential(rollDirectory, id, QByteArray("next8"), error);
        _exit(outcome == ManagedCredentialOutcome::Success ? 91 : 92);
    }
    status = 0;
    if (!check(::waitpid(rolloverChild, &status, 0) == rolloverChild
               && WIFSIGNALED(status) && WTERMSIG(status) == SIGXFSZ,
               "real pending rollover interrupted while writing new staging")
        || !check(rollLock.tryLock(0), "pending handover dead owner's lock reacquired")
        || !check(!QFileInfo::exists(oldStage), "old proven unreferenced material cleaned")
        || !check(!loadManagedCredential(rollDirectory, id, error),
                  "old pending prevents authentication load after interruption"))
        return false;
    QFile oldPendingFile(rollPending);
    if (!check(oldPendingFile.open(QIODevice::ReadOnly) && oldPendingFile.readAll() == oldRecord,
               "old pending marker retained byte-for-byte across interrupted handover"))
        return false;
    oldPendingFile.close();
    const auto unknown = QDir(rollDirectory).entryList(
        {QStringLiteral(".hyremote-managed-pending-stage-*")}, QDir::Files | QDir::Hidden);
    if (!check(unknown.size() == 1, "unpublished pending-stage retained")
        || !check(replaceManagedCredential(rollDirectory, id, QByteArray("retry9"), error)
                  == ManagedCredentialOutcome::Indeterminate,
                  "unknown pending-stage cannot be automatically taken or deleted")
        || !check(QDir(rollDirectory).entryList(
                      {QStringLiteral(".hyremote-managed-pending-stage-*")}, QDir::Files | QDir::Hidden) == unknown,
                  "unknown pending staging unchanged")
        || !check(!loadManagedCredential(rollDirectory, id, error), "unresolved handover remains fail-closed"))
        return false;
    return true;
}
#endif

}  // namespace

int main()
{
    using HyRemote::Runtime::SecurityProfile;
    using HyRemote::detail::loadSecurityDescriptor;

    QTemporaryDir temp;
    if (!check(temp.isValid(), "temporary directory is available"))
        return 1;

    const QString passwordPath = temp.filePath(QStringLiteral("password.txt"));
    if (!check(writeFile(passwordPath, QByteArray("secret7\n")), "password fixture created"))
        return 2;

    const QString authenticatedPath = temp.filePath(QStringLiteral("authenticated.conf"));
    const QByteArray authenticated =
        "version=1\n"
        "credentialId=maintenance-console\n"
        "passwordFile=password.txt\n";
    if (!check(writeFile(authenticatedPath, authenticated), "authenticated descriptor created"))
        return 3;

    QString error;
    auto descriptor = loadSecurityDescriptor(authenticatedPath,
                                             SecurityProfile::Authenticated,
                                             error);
    if (!check(descriptor.has_value(), "valid authenticated descriptor loads")
        || !check(error.isEmpty(), "valid descriptor has no error")
        || !check(descriptor->credentialId == QStringLiteral("maintenance-console"),
                  "credential id is preserved")
        || !check(descriptor->password == QByteArray("secret7"),
                  "one trailing newline is removed without truncating secret bytes")
        || !check(descriptor->certificateFile.isEmpty(),
                  "authenticated-only profile does not require TLS files")) {
        return 4;
    }
    descriptor.reset();

    const QString scopedDirectory = QFileInfo(temp.path()).canonicalFilePath();
    descriptor = loadSecurityDescriptor(authenticatedPath, SecurityProfile::Authenticated, error, scopedDirectory);
    if (!check(descriptor.has_value(), "local material in named scope loads"))
        return 14;
    descriptor.reset();
    QTemporaryDir foreign;
    const QString foreignPassword = foreign.filePath(QStringLiteral("other.txt"));
    const QString escapedDescriptor = temp.filePath(QStringLiteral("escaped.conf"));
    if (!check(foreign.isValid() && writeFile(foreignPassword, QByteArray("testpw")),
               "foreign material fixture exists")
        || !check(writeFile(escapedDescriptor, QByteArray("version=1\ncredentialId=other\npasswordFile=")
            + foreignPassword.toUtf8() + QByteArray("\n")), "cross-scope reference created"))
        return 15;
    if (!check(!loadSecurityDescriptor(escapedDescriptor, SecurityProfile::Authenticated, error, scopedDirectory)
               && error.contains(QStringLiteral("scope")) && !error.contains(QStringLiteral("testpw")),
               "named instance refuses a foreign secret before loading it"))
        return 16;

    const QString longPasswordPath = temp.filePath(QStringLiteral("long-password.txt"));
    if (!check(writeFile(longPasswordPath, QByteArray("123456789\n")), "long password fixture created"))
        return 5;
    const QString longDescriptorPath = temp.filePath(QStringLiteral("long.conf"));
    const QByteArray longDescriptor =
        "version=1\n"
        "credentialId=operator\n"
        "passwordFile=long-password.txt\n";
    if (!check(writeFile(longDescriptorPath, longDescriptor), "long descriptor created"))
        return 6;
    error.clear();
    if (!check(!loadSecurityDescriptor(longDescriptorPath,
                                       SecurityProfile::Authenticated,
                                       error),
               "VNC password longer than eight bytes is rejected")
        || !check(error.contains(QStringLiteral("8-byte")),
                  "password rejection is actionable without echoing the password")) {
        return 7;
    }

    // Real named-scope descriptor files exercise the same loader used by start().
    // Reuse one test descriptor; the original accepted password/config above is never changed.
    const QString textPath = temp.filePath(QStringLiteral("text-contract.conf"));
    const QString textPassword = temp.filePath(QStringLiteral("text-contract.txt"));
    const QByteArray textConfig = "version=1\ncredentialId=text-contract\npasswordFile=text-contract.txt\n";
    if (!check(writeFile(textPath, textConfig), "text contract descriptor created"))
        return 17;

    const QByteArray compatible = QByteArray::fromHex("c3a9") + QByteArray("7");
    if (!check(writeFile(textPassword, compatible + QByteArray("\r\n")),
               "compatible UTF-8 bytes with CRLF fixture created"))
        return 18;
    auto compatibleDescriptor = loadSecurityDescriptor(textPath, SecurityProfile::Authenticated, error, scopedDirectory);
    if (!check(compatibleDescriptor && compatibleDescriptor->password == compatible && error.isEmpty(),
               "legacy valid bytes and CRLF remain unchanged"))
        return 19;
    compatibleDescriptor.reset();

    const auto rejectsText = [&](const QByteArray &raw, const QString &reason, const QString &secretMarker) {
        if (!writeFile(textPassword, raw))
            return false;
        error.clear();
        const auto rejected = loadSecurityDescriptor(textPath, SecurityProfile::Authenticated, error, scopedDirectory);
        QFile retained(textPassword);
        QFile retainedConfig(textPath);
        return !rejected && error.contains(reason) && !error.contains(secretMarker)
            && retained.open(QIODevice::ReadOnly) && retained.readAll() == raw
            && retainedConfig.open(QIODevice::ReadOnly) && retainedConfig.readAll() == textConfig;
    };
    if (!check(rejectsText(QByteArray("secret7\0", 8), QStringLiteral("NUL"), QStringLiteral("secret7")),
               "trailing NUL is rejected without secret leakage or source-file modification")
        || !check(rejectsText(QByteArray("safe\0pw", 7), QStringLiteral("NUL"), QStringLiteral("safe")),
                  "embedded NUL is rejected without secret leakage or source-file modification")
        || !check(rejectsText(QByteArray::fromHex("efbbbf") + QByteArray("pw123"),
                             QStringLiteral("BOM"), QStringLiteral("pw123")),
                  "leading UTF-8 BOM is rejected without secret leakage or source-file modification")
        || !check(rejectsText(QByteArray("one\ntwo"), QStringLiteral("one password line"), QStringLiteral("two")),
                  "existing multiline refusal remains strict")) {
        return 20;
    }

    auto originalDescriptor = loadSecurityDescriptor(authenticatedPath, SecurityProfile::Authenticated, error,
                                                     scopedDirectory);
    if (!check(originalDescriptor && originalDescriptor->password == QByteArray("secret7") && error.isEmpty(),
               "the original valid named-instance material still loads after all failed inputs"))
        return 21;
    originalDescriptor.reset();

    const QString unknownPath = temp.filePath(QStringLiteral("unknown.conf"));
    const QByteArray unknown =
        "version=1\n"
        "credentialId=operator\n"
        "passwordFile=password.txt\n"
        "password=must-never-be-accepted-inline\n";
    if (!check(writeFile(unknownPath, unknown), "unknown-key descriptor created"))
        return 8;
    error.clear();
    if (!check(!loadSecurityDescriptor(unknownPath,
                                       SecurityProfile::Authenticated,
                                       error),
               "inline password/unknown keys are rejected")
        || !check(!error.contains(QStringLiteral("must-never-be-accepted-inline")),
                  "unknown-key failure never echoes secret-like values")) {
        return 9;
    }

    const QString encryptedPath = temp.filePath(QStringLiteral("encrypted.conf"));
    const QByteArray encrypted =
        "version=1\n"
        "credentialId=operator\n"
        "passwordFile=password.txt\n";
    if (!check(writeFile(encryptedPath, encrypted), "encrypted descriptor fixture created"))
        return 10;
    error.clear();
    if (!check(!loadSecurityDescriptor(encryptedPath,
                                       SecurityProfile::AuthenticatedEncrypted,
                                       error),
               "encrypted profile without certificate/private key fails closed")
        || !check(error.contains(QStringLiteral("certificateFile"))
                      && error.contains(QStringLiteral("privateKeyFile")),
                  "encrypted-profile failure names missing fields without secret values")) {
        return 11;
    }

    const QString duplicatePath = temp.filePath(QStringLiteral("duplicate.conf"));
    const QByteArray duplicate =
        "version=1\n"
        "credentialId=operator\n"
        "credentialId=other\n"
        "passwordFile=password.txt\n";
    if (!check(writeFile(duplicatePath, duplicate), "duplicate-key descriptor created"))
        return 12;
    error.clear();
    if (!check(!loadSecurityDescriptor(duplicatePath,
                                       SecurityProfile::Authenticated,
                                       error),
               "duplicate keys are rejected deterministically")) {
        return 13;
    }

#if defined(Q_OS_LINUX)
    if (!managedStoreTests())
        return 22;
    std::puts("MANAGED_CREDENTIAL_STORE=PASS");
#endif
    return 0;
}
