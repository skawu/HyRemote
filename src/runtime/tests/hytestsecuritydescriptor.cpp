#include "detail/hysecuritydescriptor_p.h"
#include "detail/hymanagedcredentialstore_p.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QTemporaryDir>
#include <QUuid>

#include <cstdio>

#if defined(Q_OS_LINUX)
#include <csignal>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#if defined(Q_OS_LINUX) && defined(HYREMOTE_MANAGED_V2_PRIVATE_TEST)
namespace {
int faultOrdinal=0, authorityRenames=0;
bool faultArmed=false, faultSeen=false, failNewFileSync=false;
QByteArray mutateScopeAfterBarrier;
ino_t writeInode=0;
size_t writeCount=0;
bool fileSyncSeen=false, stageDirSyncSeen=false, authorityRenameSeen=false, finalDirAttemptSeen=false;
bool authoritySequenceObserved() { return authorityRenameSeen && finalDirAttemptSeen; }
void resetAuthorityFault(int ordinal) {
    faultOrdinal=ordinal; authorityRenames=0; faultArmed=false; faultSeen=false; failNewFileSync=false; mutateScopeAfterBarrier.clear();
    writeInode=0; writeCount=0; fileSyncSeen=false; stageDirSyncSeen=false; authorityRenameSeen=false; finalDirAttemptSeen=false;
}
bool authorityFaultObserved() { return faultSeen; }
}
extern "C" int __real_renameat(int,const char*,int,const char*);
extern "C" int __real_fsync(int);
extern "C" ssize_t __real_write(int,const void *,size_t);
extern "C" ssize_t __wrap_write(int fd,const void *data,size_t count)
{
    auto result=__real_write(fd,data,count);
    struct stat st{};
    if (result>0 && ::fstat(fd,&st)==0 && S_ISREG(st.st_mode)) {
        if (writeInode!=st.st_ino || fileSyncSeen) {
            writeInode=st.st_ino; writeCount=0;
            fileSyncSeen=false; stageDirSyncSeen=false;
        }
        writeCount+=size_t(result);
    }
    return result;
}
extern "C" int __wrap_renameat(int a,const char *src,int b,const char *dst)
{
    struct stat staged{};
    const bool exactTrace = ::fstatat(a,src,&staged,AT_SYMLINK_NOFOLLOW)==0
        && staged.st_ino==writeInode && writeCount==size_t(staged.st_size)
        && fileSyncSeen && stageDirSyncSeen;
    int result=__real_renameat(a,src,b,dst);
    if (result==0 && std::strcmp(dst,".hyremote-managed-authority-v2")==0) {
        faultArmed=(++authorityRenames==faultOrdinal);
        authorityRenameSeen=exactTrace;
        finalDirAttemptSeen=false;
        fileSyncSeen=false; stageDirSyncSeen=false;
    }
    return result;
}
extern "C" int __wrap_fsync(int fd)
{
    struct stat st{};
    const bool statOk=::fstat(fd,&st)==0;
    if (failNewFileSync && statOk && S_ISREG(st.st_mode)) {
        failNewFileSync=false; faultSeen=true; errno=EIO; return -1;
    }
    if (authorityRenameSeen && statOk && S_ISDIR(st.st_mode)) finalDirAttemptSeen=true;
    if (faultArmed && statOk && S_ISDIR(st.st_mode)) {
        faultArmed=false; faultSeen=true; errno=EIO; return -1;
    }
    const auto result=__real_fsync(fd);
    if (result==0 && statOk && S_ISREG(st.st_mode) && st.st_ino==writeInode)
        fileSyncSeen=true;
    if (result==0 && statOk && S_ISDIR(st.st_mode) && fileSyncSeen)
        stageDirSyncSeen=true;
    if (result==0 && statOk && S_ISDIR(st.st_mode) && authorityRenames>0
        && !mutateScopeAfterBarrier.isEmpty()) {
        // Mutates only the test-owned scope marker after authority publication.
        const int scope=::open(mutateScopeAfterBarrier.constData(),O_WRONLY|O_TRUNC|O_NOFOLLOW);
        if (scope>=0) { (void)::write(scope,"other",5); ::close(scope); }
        mutateScopeAfterBarrier.clear();
    }
    return result;
}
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

#if defined(Q_OS_LINUX) && defined(HYREMOTE_MANAGED_V2_PRIVATE_TEST)
bool managedStoreTests()
{
    using namespace HyRemote::detail;
    const QString id = QStringLiteral("managed-test");
    // Run under a caller-owned local directory, never world-writable ancestry.
    QTemporaryDir temp(QDir::currentPath() + QStringLiteral("/hy-v2-XXXXXX"));
    if (!check(temp.isValid(), "v2 fixture") ||
        !check(writeFile(temp.filePath(QStringLiteral(".hyremote-instance")), id.toUtf8()), "scope marker"))
        return false;
    const auto directory = QFileInfo(temp.path()).canonicalFilePath();
    const auto stable = temp.filePath(QStringLiteral(".hyremote-managed-authority-v2"));
    const auto stableName = QFile::encodeName(stable);
    QLockFile scopeLock(temp.filePath(QStringLiteral(".hyremote-instance.lock")));
    scopeLock.setStaleLockTime(0);
    if (!check(scopeLock.tryLock(0), "v2 actual scope lock")) return false;
    QString error;
    auto nextToken = [&]() {
        const auto snap = managedCredentialSnapshot(directory, id, error);
        return snap ? ManagedCredentialToken{snap->epoch,snap->revision,QUuid::createUuid().toRfc4122()}
                    : ManagedCredentialToken{};
    };
    auto inode = [&]() {
        struct stat st{};
        return ::stat(stableName.constData(),&st)==0 ? st.st_ino : ino_t(0);
    };
    auto raw = [&]() {
        QFile f(stable);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
    };
    if (!check(managedCredentialState(directory,id,error)==ManagedCredentialState::NotSelected,"unselected") ||
        !check(selectManagedCredentialStore(directory,id,error)==ManagedCredentialOutcome::Success,"select v2") ||
        !check(!loadManagedCredential(directory,id,error),"owner only rejects startup"))
        return false;
    auto first = nextToken();
    if (!check(replaceManagedCredential(directory,id,first,QByteArray("abc\n"),error)==ManagedCredentialOutcome::Rejected,
               "invalid input precondition") ||
        !check(replaceManagedCredential(directory,id,first,QByteArray("alpha7"),error)==ManagedCredentialOutcome::Success,
               "initial authority publication"))
        return false;
    const auto firstInode = inode();
    auto initial = loadManagedCredential(directory,id,error);
    if (!check(initial && initial->password=="alpha7" && inode()!=firstInode,
               "load requires fresh full publication") ||
        !check(queryManagedCredential(directory,id,first,error)==ManagedCredentialQuery::Committed,
               "explicit current qualified query"))
        return false;
    const auto observedInode = inode();
    const auto observedBytes = raw();
    if (!check(replaceManagedCredential(directory,id,first,QByteArray("other"),error)==ManagedCredentialOutcome::Indeterminate,
               "duplicate txn cannot execute") ||
        !check(inode()==observedInode && raw()==observedBytes,"duplicate no persistent mutation"))
        return false;
    auto wrong = nextToken(); wrong.epoch = QUuid::createUuid().toRfc4122();
    if (!check(queryManagedCredential(directory,id,wrong,error)==ManagedCredentialQuery::Unverifiable &&
                inode()==observedInode,"wrong scope query before qualification") ||
        !check(replaceManagedCredential(directory,id,wrong,QByteArray("other"),error)==ManagedCredentialOutcome::Rejected &&
                inode()==observedInode,"wrong epoch no mutation"))
        return false;

#if defined(HYREMOTE_MANAGED_V2_PRIVATE_TEST)
    // Real same-directory rename succeeds, then the test-only wrapped next
    // directory fsync returns EIO. The stable name may already be visible.
    // A mutation attempted solely to requalify the old record is not a
    // pre-mutation rejection, even when PREPARED was never published.
    resetAuthorityFault(0);
    failNewFileSync=true;
    if (!check(queryManagedCredential(directory,id,first,error)==ManagedCredentialQuery::Unverifiable
                && authorityFaultObserved() && inode()==observedInode && raw()==observedBytes,
               "new-file sync fault: old authority unchanged and no false success") ||
        !check(QDir(directory).entryList({QStringLiteral(".hyremote-managed-v2-stage-*")},
                                        QDir::Files|QDir::Hidden).isEmpty(),
               "only known own failed prepublication stage cleaned"))
        return false;
    const auto preflightToken = nextToken();
    resetAuthorityFault(1);
    if (!check(replaceManagedCredential(directory,id,preflightToken,QByteArray("beta8"),error)
                ==ManagedCredentialOutcome::Indeterminate && authorityFaultObserved(),
               "old authority requalification fault is Unknown, not rejected-before-mutation"))
        return false;
    resetAuthorityFault(0);
    if (!check(queryManagedCredential(directory,id,preflightToken,error)==ManagedCredentialQuery::Unverifiable,
               "unpublished token not qualified or guessed"))
        return false;
    auto second = nextToken();
    resetAuthorityFault(3); // old requalification, PREPARED, COMMIT_INTENT
    if (!check(replaceManagedCredential(directory,id,second,QByteArray("beta8"),error)==ManagedCredentialOutcome::Indeterminate &&
                authorityFaultObserved(),"actual final rename + test-only EIO returns Unknown"))
        return false;
    resetAuthorityFault(0);
    scopeLock.unlock();
    const auto child = ::fork();
    if (!check(child>=0,"fork independent qualifier")) return false;
    if (child==0) {
        QLockFile lock(temp.filePath(QStringLiteral(".hyremote-instance.lock")));
        lock.setStaleLockTime(0);
        if (!lock.tryLock(0)) _exit(2);
        const auto beforeQuery=inode();
        resetAuthorityFault(1);
        const bool queryRefuses = queryManagedCredential(directory,id,second,error)==ManagedCredentialQuery::Unverifiable
            && authorityFaultObserved() && authoritySequenceObserved() && inode()!=beforeQuery;
        const auto beforeLoad=inode();
        resetAuthorityFault(1);
        const bool loadRefuses = !loadManagedCredential(directory,id,error) && authorityFaultObserved()
            && authoritySequenceObserved() && inode()!=beforeLoad;
        lock.unlock();
        _exit(queryRefuses && loadRefuses ? 0 : 3);
    }
    int status=0;
    if (!check(::waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==0,
               "fresh process re-publication fails again: query/start refuse") ||
        !check(scopeLock.tryLock(0),"regain scope lock"))
        return false;
    std::puts("V2_SECOND_EIO_FRESH_PROCESS=REFUSED; fresh complete write + file sync + dir sync + rename + final dir attempt traced");
    resetAuthorityFault(0);
    scopeLock.unlock();
    const auto recoveryChild = ::fork();
    if (recoveryChild<0) return false;
    if (recoveryChild==0) {
        QLockFile lock(temp.filePath(QStringLiteral(".hyremote-instance.lock")));
        lock.setStaleLockTime(0);
        if (!lock.tryLock(0)) _exit(2);
        const auto before=inode();
        const bool q=queryManagedCredential(directory,id,second,error)==ManagedCredentialQuery::Committed
            && authoritySequenceObserved() && inode()!=before;
        auto current=loadManagedCredential(directory,id,error);
        lock.unlock();
        _exit(q && current && current->password=="beta8" && authoritySequenceObserved() ? 0 : 4);
    }
    if (!check(::waitpid(recoveryChild,&status,0)==recoveryChild && WIFEXITED(status) && WEXITSTATUS(status)==0,
               "fresh complete re-persistence qualifies only exact authorized new intent") ||
        !check(scopeLock.tryLock(0),"regain scope after success"))
        return false;
    std::puts("V2_NEW_DURABLE_BARRIERS_FRESH_PROCESS=QUALIFIED_EXACT_INTENT; fresh write/barriers traced; original Unknown unchanged");
    const auto after = inode();
    if (!check(queryManagedCredential(directory,id,first,error)==ManagedCredentialQuery::Unverifiable && inode()==after,
               "superseded token query cannot mutate") ||
        !check(replaceManagedCredential(directory,id,first,QByteArray("alpha7"),error)==ManagedCredentialOutcome::Rejected
               && inode()==after, "superseded token replay rejected"))
        return false;
    auto third=nextToken();
    resetAuthorityFault(2); // old requalification then stable PREPARED
    if (!check(replaceManagedCredential(directory,id,third,QByteArray("gamma7"),error)==ManagedCredentialOutcome::Indeterminate
                && authorityFaultObserved(),"published prepared final sync Unknown"))
        return false;
    resetAuthorityFault(0);
    if (!check(!loadManagedCredential(directory,id,error),"PREPARED rejects load") ||
        !check(queryManagedCredential(directory,id,third,error)==ManagedCredentialQuery::Prepared,"qualified Prepared only") ||
        !check(replaceManagedCredential(directory,id,nextToken(),QByteArray("gamma7"),error)==ManagedCredentialOutcome::Rejected,
               "normal setter cannot take over PREPARED") ||
        !check(recoverManagedCredential(directory,id,nextToken(),QByteArray("gamma7"),error)==ManagedCredentialOutcome::Success,
               "explicit recovery fresh token"))
        return false;
#else
    if (!check(false,"private test macro required for managed V2 tests")) return false;
#endif
    resetAuthorityFault(0);
    mutateScopeAfterBarrier=QFile::encodeName(temp.filePath(QStringLiteral(".hyremote-instance")));
    if (!check(!loadManagedCredential(directory,id,error),"final scope recheck rejects changed marker") ||
        !check(writeFile(temp.filePath(QStringLiteral(".hyremote-instance")),id.toUtf8()),"restore test scope fixture"))
        return false;
    resetAuthorityFault(0);
    const auto alias = QFile::encodeName(temp.filePath(QStringLiteral("alias")));
    if (!check(::link(stableName.constData(),alias.constData())==0,"hardlink fixture") ||
        !check(!loadManagedCredential(directory,id,error),"hardlinked authority rejected") ||
        !check(::unlink(alias.constData())==0,"remove test-owned alias"))
        return false;
    if (!check(::chmod(stableName.constData(),0644)==0,"wide permission fixture") ||
        !check(!loadManagedCredential(directory,id,error),"wide authority rejected") ||
        !check(::chmod(stableName.constData(),0600)==0,"restore test-owned protection"))
        return false;
    auto badStage=temp.filePath(QStringLiteral(".hyremote-managed-v2-stage-unknown"));
    if (!check(writeFile(badStage,"unknown"),"unknown staging fixture") ||
        !check(!loadManagedCredential(directory,id,error),"unknown staging blocks load") ||
        !check(QFileInfo::exists(badStage),"unknown staging not deleted") ||
        !check(QFile::remove(badStage),"remove test-owned fixture"))
        return false;
    auto tampered = raw(); tampered[tampered.size()-1] = char(tampered.at(tampered.size()-1)^1);
    if (!check(writeFile(stable,tampered),"corrupt checksum fixture") ||
        !check(!loadManagedCredential(directory,id,error),"corrupt envelope refuses"))
        return false;

    QTemporaryDir old(QDir::currentPath()+QStringLiteral("/hy-v1-XXXXXX"));
    if (!check(old.isValid() && writeFile(old.filePath(QStringLiteral(".hyremote-instance")),id.toUtf8()) &&
                writeFile(old.filePath(QStringLiteral(".hyremote-managed-owner-v1")),"unknown"),"legacy malformed scope fixture") ||
        !check(selectManagedCredentialStore(old.path(),id,error)==ManagedCredentialOutcome::Rejected &&
                !loadManagedCredential(old.path(),id,error),"old managed v1 not adopted"))
        return false;
    std::puts("MANAGED_V2_PRIVATE_TEST=PASS process-level fault injection only; physical cold restart NOT VERIFIED");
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

#if defined(Q_OS_LINUX) && defined(HYREMOTE_MANAGED_V2_PRIVATE_TEST)
    if (!managedStoreTests())
        return 22;
    std::puts("MANAGED_CREDENTIAL_STORE=PASS");
#elif defined(Q_OS_LINUX)
    // The same source compiled with no test macro must not offer storage
    // on any filesystem or let an input opt into prototype qualification.
    using namespace HyRemote::detail;
    const QString id=QStringLiteral("production-gate");
    QTemporaryDir gated(QDir::currentPath()+QStringLiteral("/hy-prod-gate-XXXXXX"));
    if (!check(gated.isValid() && writeFile(gated.filePath(QStringLiteral(".hyremote-instance")),id.toUtf8()),
               "production gate scope fixture") ||
        !check(managedCredentialState(gated.path(),id,error)==ManagedCredentialState::Unavailable &&
              selectManagedCredentialStore(gated.path(),id,error)==ManagedCredentialOutcome::Rejected &&
              !loadManagedCredential(gated.path(),id,error) &&
              !QFileInfo::exists(gated.filePath(QStringLiteral(".hyremote-managed-owner-v2"))),
              "production filesystem gate rejects without mutation"))
        return 23;
    std::puts("MANAGED_V2_PRODUCTION_GATE=PASS");
#endif
    return 0;
}
