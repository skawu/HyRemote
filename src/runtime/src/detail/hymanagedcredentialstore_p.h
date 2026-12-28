#ifndef HYMANAGEDCREDENTIALSTORE_P_H
#define HYMANAGEDCREDENTIALSTORE_P_H

#include "detail/hysecuritydescriptor_p.h"

namespace HyRemote::detail {

// Private, stopped-state storage component for a named, exclusively locked
// instance. The caller must own the scope lock and lifecycle guard throughout
// every operation. No transport or public API activation is conferred here.
enum class ManagedCredentialState { NotSelected, Selected, RecoveryRequired, Unavailable };
// Success applies to the requested storage operation only. Indeterminate
// means the caller must fail closed and retain a failure latch; persistent
// recovery when the final marker removal's directory sync itself fails is
// not yet qualified. This component must not be wired to public start/setter
// success until that boundary has been independently resolved and approved.
enum class ManagedCredentialOutcome { Success, Rejected, Indeterminate };

ManagedCredentialState managedCredentialState(const QString &directory, const QString &instanceId,
                                               QString &error);
ManagedCredentialOutcome selectManagedCredentialStore(const QString &directory, const QString &instanceId,
                                  QString &error);
ManagedCredentialOutcome replaceManagedCredential(const QString &directory, const QString &instanceId,
                              const QByteArray &rawPassword, QString &error);
std::optional<SecurityDescriptor> loadManagedCredential(const QString &directory,
                                                       const QString &instanceId,
                                                       QString &error);

} // namespace HyRemote::detail

#endif // HYMANAGEDCREDENTIALSTORE_P_H
