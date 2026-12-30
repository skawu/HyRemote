#ifndef HYMANAGEDCREDENTIALSTORE_P_H
#define HYMANAGEDCREDENTIALSTORE_P_H

#include "detail/hysecuritydescriptor_p.h"

namespace HyRemote::detail {
// Private qualification only: caller must own lifecycle guard, authenticated
// selection, real stopped state, and exclusive instance scope lock throughout.
// No public success path exists; production filesystem qualification is disabled.
enum class ManagedCredentialState { NotSelected, Selected, RecoveryRequired, Unavailable };
enum class ManagedCredentialOutcome { Success, Rejected, Indeterminate };
enum class ManagedCredentialQuery { Committed, Prepared, Unverifiable };
struct ManagedCredentialToken {
    QByteArray epoch; // 16-byte UUID
    quint64 expectedRevision = 0;
    QByteArray transactionId; // 16-byte UUID
};
struct ManagedCredentialSnapshot {
    QByteArray epoch;
    quint64 revision = 0; // observed, not a durable-commit proof
};
ManagedCredentialState managedCredentialState(const QString &, const QString &, QString &);
ManagedCredentialOutcome selectManagedCredentialStore(const QString &, const QString &, QString &);
std::optional<ManagedCredentialSnapshot> managedCredentialSnapshot(const QString &, const QString &, QString &);
ManagedCredentialOutcome replaceManagedCredential(const QString &, const QString &,
        const ManagedCredentialToken &, const QByteArray &, QString &);
ManagedCredentialOutcome recoverManagedCredential(const QString &, const QString &,
        const ManagedCredentialToken &, const QByteArray &, QString &);
ManagedCredentialQuery queryManagedCredential(const QString &, const QString &, const ManagedCredentialToken &, QString &);
std::optional<SecurityDescriptor> loadManagedCredential(const QString &, const QString &, QString &);
}
#endif
