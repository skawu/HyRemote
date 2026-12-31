#ifndef HYACCESSINSTANCE_P_H
#define HYACCESSINSTANCE_P_H

#include "hyaccesstypes_p.h"
#include "detail/hyruntimediagnostics_p.h"
#include "detail/hyruntimenotifications_p.h"
#include "detail/hycontrolassembly_p.h"

#include <HyRemote/RemoteAccessExport.h>

#include <QHostAddress>
#include <QString>

#include <cstddef>
#include <memory>
#include <optional>

class QObject;

namespace HyRemote::Runtime {

// Private cross-frontend runtime service. The class is exported from the one shared
// HyRemoteRemoteAccess binary because QML/Generic/QPA payloads are separate modules, but this header
// is never installed and therefore is not an application SDK/ABI promise.
class HYREMOTE_REMOTEACCESS_EXPORT AccessInstance
{
public:
    explicit AccessInstance(QObject *target = nullptr);
    ~AccessInstance();

    AccessInstance(const AccessInstance &) = delete;
    AccessInstance &operator=(const AccessInstance &) = delete;
    AccessInstance(AccessInstance &&) noexcept;
    AccessInstance &operator=(AccessInstance &&) noexcept;

    QObject *target() const noexcept;
    bool setTarget(QObject *target);

    QHostAddress listenAddress() const;
    bool setListenAddress(const QHostAddress &address);

    // #174: the interface identity of the listener, by QNetworkInterface::name(). Non-empty selects interface
    // mode and outranks the address; setting an address clears it again. The identity is configuration, never a
    // resolved address, so an interface that changes IPv4 keeps reporting the same identity here.
    QString listenInterface() const;
    bool setListenInterface(const QString &identity);

    // The single reconciliation entry point for an interface binding (#174). The runtime's own watcher calls it,
    // and repository tests call it directly so that no test ever has to sleep waiting for a timer. It is a no-op
    // unless an interface listener is actually desired, which is what makes a late tick harmless.
    void reconcileInterfaceBinding();

    quint16 port() const noexcept;
    bool setPort(quint16 port);

    bool remoteInputEnabled() const noexcept;
    bool exclusiveClientControlEnabled() const noexcept;
    bool setExclusiveClientControlEnabled(bool enabled);
    bool setRemoteInputEnabled(bool enabled);

    SecurityProfile securityProfile() const noexcept;
    bool setSecurityProfile(SecurityProfile profile);

    QString securityConfigFile() const;
    bool setSecurityConfigFile(const QString &path);

    // Optional named instance, selected once while stopped, before configuring its watermark.
    // stateDirectory must be a dedicated existing writable directory. No ambient host-path fallback.
    // A rejected selection refuses start; retry with a valid scope or construct a new legacy instance.
    bool setInstanceScope(const QString &instanceId, const QString &stateDirectory);

    // #589: the one static text watermark policy of the shared Runtime. A route supplies only what the operator
    // asked for; defaults, bounds and wording live in detail::resolveWatermarkPolicy, so the four routes cannot
    // drift into four different default appearances. Mutable only while Stopped.
    detail::WatermarkPolicyResult watermarkPolicy() const;
    bool setWatermarkPolicy(const detail::WatermarkPolicyRequest &request);

    // #589: whether this build actually contains the server-side compositor. Routes pre-check this instead of each
    // discovering the same missing capability through a failed start().
    static bool watermarkRenderingAvailable() noexcept;

    // Internal trusted static CONTROL-only candidate, never an installed SDK
    // selection API. The only selectable provider is compiled into Runtime.
    // Same owning Runtime thread as ordinary instance configuration/lifecycle;
    // no concurrent calls to this private composition API are authorized.
    // Ordinary start() rejects this selection before touching product state.
    // An unsupported explicit selection is retained (false return) so a
    // subsequent ordinary start cannot silently fall back; explicit clear
    // while settled is the only route back to the default.
#if defined(HYREMOTE_LINKED_CONTROL_ABI)
    int registerLinkedControl(HyQuery query, std::size_t bytes, std::uint64_t abi,
                              bool exactConsumerKit);
    int beginLinkedControl();
    int preflightLinkedSession();
    int requestLinkedStop() noexcept;
    int pollLinkedStop() noexcept;
    int clearLinkedControl() noexcept;
    void detachLinkedControlForDestruction() noexcept;
#endif
    bool selectStaticControlCandidate(bool enabled);
    int startStaticControl(bool sessionPreflight = false);
    int stopStaticControl() noexcept;
    static void collectRetiredStaticControls() noexcept;
    detail::HyControlAssemblySnapshot staticControlSnapshot() const noexcept;
#if defined(HYREMOTE_ENABLE_PRIVATE_TEST_EXPORTS)
    static bool staticControlRetainedForTest(std::uint64_t instance) noexcept;
    void holdStaticStopCallbackForTest() noexcept;
    void releaseStaticStopCallbackForTest() noexcept;
    int staticPressureForTest() noexcept;
    int staticLateEventForTest(std::uint64_t instance, std::uint64_t epoch) const noexcept;
#endif

    bool start();
    void stop() noexcept;

    AccessState state() const;
    std::size_t connectedClientCount() const noexcept;
    bool requestDisconnectClient(const QString &anonymousSessionId);
    bool requestRevokeClientControl(const QString &anonymousSessionId);
    bool requestGrantClientControl(const QString &anonymousSessionId);
    QString clientControlState(const QString &anonymousSessionId) const;
    std::optional<Error> lastError() const;
    void clearError();

    // #335 private projection of the one Runtime truth. The implementation lives next to Impl so it
    // can expose effective listener facts without adding frontend-facing getters or duplicating state.
    DiagnosticSnapshot diagnosticSnapshot() const;

    // Same status facts used by diagnosticSnapshot(), without resolving host paths or formatting.
    RuntimeStatusSnapshot statusSnapshot() const;

    // Private Runtime notification seam (#259). A frontend subscribes instead of polling: the handlers
    // are typed (see detail/hyruntimenotifications_p.h), the returned token unregisters them, and the
    // values are published from the event boundaries that already exist in this class - the start/stop
    // lifecycle, the transport wrapper and the capture wrapper - never from a timer.
    //
    // Frontends consume these notifications and read the snapshot they already read today; there is no
    // second state machine and no second copy of the client count. Like the rest of AccessInstance this
    // is not an application SDK promise: the header is never installed and no Core or public facade
    // type appears here.
    RuntimeNotificationToken subscribeNotifications(RuntimeNotificationHandlers handlers);
    RuntimeNotificationToken subscribeStatusNotifications(RuntimeNotificationHandlers handlers);
    void unsubscribeNotifications(RuntimeNotificationToken token) noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

}  // namespace HyRemote::Runtime

#endif // HYACCESSINSTANCE_P_H
