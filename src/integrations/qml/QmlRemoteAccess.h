#pragma once

#include <QObject>
#include <QVariantMap>
#include <QQmlParserStatus>
#include <QtQmlIntegration/qqmlintegration.h>

#include "detail/hyruntimenotifications_p.h"
#include "detail/hywatermarkpolicy_p.h"

#include <memory>
#include <optional>

namespace HyRemote::Runtime {
class AccessInstance;
}

namespace HyRemote::Qml {

// Thin declarative frontend over the shared HyRemote runtime. It owns no capture, transport, input
// or Session implementation of its own and does not depend on the Embedded C++ frontend.
//
// QQmlParserStatus lets `enabled: true` remain a simple declarative request without racing QML's
// initial target/property construction order. The shared runtime is started only after componentComplete().
//
// The three product-visible properties (state, connectedClientCount, errorString/errorCode/
// recoverableError) are updated from the shared runtime's typed notifications, not from a timer: the
// runtime publishes when its own event boundaries produce a change, and this wrapper reads the snapshot
// those notifications point at. A notification may arrive on a transport worker thread, so delivery is
// marshalled onto this object's thread before any member here is touched.
//
// Do not mark this QObject final: Qt's generated QML registration layer derives an internal
// QQmlElement<T> wrapper from creatable QML element types.
class QmlRemoteAccess : public QObject, public QQmlParserStatus
{
    Q_OBJECT
    QML_NAMED_ELEMENT(RemoteAccess)
    Q_INTERFACES(QQmlParserStatus)

    Q_PROPERTY(QObject *target READ target WRITE setTarget NOTIFY targetChanged)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(QString listenAddress READ listenAddress WRITE setListenAddress NOTIFY listenAddressChanged)
    // #174: the interface identity (QNetworkInterface::name()). Non-empty selects interface mode; assigning
    // listenAddress clears it. The frontend maps the property and never resolves an adapter itself.
    Q_PROPERTY(QString listenInterface READ listenInterface WRITE setListenInterface NOTIFY listenInterfaceChanged)
    Q_PROPERTY(int port READ port WRITE setPort NOTIFY portChanged)
    Q_PROPERTY(bool exclusiveClientControlEnabled READ exclusiveClientControlEnabled WRITE setExclusiveClientControlEnabled NOTIFY exclusiveClientControlEnabledChanged)
    Q_PROPERTY(bool remoteInputEnabled READ remoteInputEnabled WRITE setRemoteInputEnabled NOTIFY remoteInputEnabledChanged)
    Q_PROPERTY(SecurityProfile securityProfile READ securityProfile WRITE setSecurityProfile NOTIFY securityProfileChanged)
    Q_PROPERTY(QString securityConfigFile READ securityConfigFile WRITE setSecurityConfigFile NOTIFY securityConfigFileChanged)
    // #589: server-side static text watermark. Empty watermarkText means disabled; the rest default to the shared
    // Runtime policy (bottom-right, 0.35 opacity, 16 points, white). A value the policy refuses is reported through
    // errorCode/errorString and refuses the start instead of streaming an unmarked picture.
    Q_PROPERTY(QString watermarkText READ watermarkText WRITE setWatermarkText NOTIFY watermarkChanged)
    Q_PROPERTY(QString watermarkPosition READ watermarkPosition WRITE setWatermarkPosition NOTIFY watermarkChanged)
    Q_PROPERTY(double watermarkOpacity READ watermarkOpacity WRITE setWatermarkOpacity NOTIFY watermarkChanged)
    Q_PROPERTY(int watermarkFontPointSize READ watermarkFontPointSize WRITE setWatermarkFontPointSize NOTIFY watermarkChanged)
    Q_PROPERTY(QString watermarkColor READ watermarkColor WRITE setWatermarkColor NOTIFY watermarkChanged)
    // Resolved selected policy, distinct from the five writable requests above.
    Q_PROPERTY(QVariantMap resolvedWatermark READ resolvedWatermark NOTIFY resolvedWatermarkChanged)
    // Actual shared Runtime bind endpoint, distinct from requested listenAddress/port.
    // Absent while not listening; a wildcard bind is not a reachable client destination.
    Q_PROPERTY(bool hasEffectiveEndpoint READ hasEffectiveEndpoint NOTIFY effectiveEndpointChanged)
    Q_PROPERTY(QString effectiveListenAddress READ effectiveListenAddress NOTIFY effectiveEndpointChanged)
    Q_PROPERTY(int effectivePort READ effectivePort NOTIFY effectiveEndpointChanged)
    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    Q_PROPERTY(quint64 connectedClientCount READ connectedClientCount NOTIFY connectedClientCountChanged)
    // Current anonymous RFB membership; revision gaps require replacing the set.
    Q_PROPERTY(QStringList clientSessionIds READ clientSessionIds NOTIFY clientSessionsChanged)
    Q_PROPERTY(quint64 clientSessionRevision READ clientSessionRevision NOTIFY clientSessionsChanged)
    Q_PROPERTY(bool clientSessionsResync READ clientSessionsResync NOTIFY clientSessionsChanged)
    Q_PROPERTY(QString errorString READ errorString NOTIFY errorChanged)
    Q_PROPERTY(ErrorCode errorCode READ errorCode NOTIFY errorChanged)
    Q_PROPERTY(bool recoverableError READ recoverableError NOTIFY errorChanged)

public:
    enum State {
        Stopped,
        Starting,
        Running,
        Stopping,
        Faulted,
        // #174: no listener right now because the configured interface has no usable IPv4 address; the runtime
        // keeps following that same interface and returns to Running by itself.
        Unavailable,
    };
    Q_ENUM(State)

    enum SecurityProfile {
        Insecure,
        Authenticated,
        AuthenticatedEncrypted,
    };
    Q_ENUM(SecurityProfile)

    enum ErrorCode {
        NoError,
        InvalidConfiguration,
        TargetAdapterUnavailable,
        TransportUnavailable,
        RemoteInputUnavailable,
        SecurityUnavailable,
        StartFailed,
        RuntimeFailure,
        Cancelled,
    };
    Q_ENUM(ErrorCode)

    explicit QmlRemoteAccess(QObject *parent = nullptr);
    ~QmlRemoteAccess() override;

    void classBegin() override;
    void componentComplete() override;

    QObject *target() const noexcept;
    void setTarget(QObject *target);

    bool enabled() const noexcept;
    void setEnabled(bool enabled);

    QString listenAddress() const;
    void setListenAddress(const QString &address);

    QString listenInterface() const;
    void setListenInterface(const QString &identity);

    int port() const noexcept;
    void setPort(int port);

    bool remoteInputEnabled() const noexcept;
    bool exclusiveClientControlEnabled() const noexcept;
    void setExclusiveClientControlEnabled(bool enabled);
    void setRemoteInputEnabled(bool enabled);

    SecurityProfile securityProfile() const noexcept;
    void setSecurityProfile(SecurityProfile profile);

    QString securityConfigFile() const;
    void setSecurityConfigFile(const QString &path);

    QString watermarkText() const;
    void setWatermarkText(const QString &text);
    // Stable token: bottom-right (default), bottom-left, top-right, top-left or tiled.
    QString watermarkPosition() const;
    void setWatermarkPosition(const QString &position);
    double watermarkOpacity() const;
    void setWatermarkOpacity(double opacity);
    int watermarkFontPointSize() const;
    void setWatermarkFontPointSize(int points);
    QString watermarkColor() const;
    void setWatermarkColor(const QString &colorRgb);

    QVariantMap resolvedWatermark() const { return m_resolvedWatermark; }

    bool hasEffectiveEndpoint() const noexcept;
    QString effectiveListenAddress() const;
    int effectivePort() const noexcept;
    State state() const noexcept;
    quint64 connectedClientCount() const noexcept;
    QStringList clientSessionIds() const { return m_clientSessionIds; }
    quint64 clientSessionRevision() const noexcept { return m_clientSessionRevision; }
    bool clientSessionsResync() const noexcept { return m_clientSessionsResync; }
    QString errorString() const;
    ErrorCode errorCode() const noexcept;
    bool recoverableError() const noexcept;

    // Same owner-thread, queued-only semantics as the C++ SDK.
    Q_INVOKABLE bool requestDisconnectClient(const QString &anonymousSessionId);
    Q_INVOKABLE bool requestGrantClientControl(const QString &anonymousSessionId);
    Q_INVOKABLE bool requestRevokeClientControl(const QString &anonymousSessionId);
    Q_INVOKABLE QString clientControlState(const QString &anonymousSessionId) const;

    // Select one named Runtime scope atomically before the first start and watermark request.
    // The same accepted scope may be selected again while stopped; it is never replaced in place.
    Q_INVOKABLE bool setInstanceScope(const QString &instanceId, const QString &stateDirectory);

    // #335: same bounded Shared Runtime support report as the C++ facade.
    Q_INVOKABLE QString diagnosticReport() const;
    Q_INVOKABLE void clearError();

signals:
    void targetChanged();
    void enabledChanged();
    void listenAddressChanged();
    void listenInterfaceChanged();
    void portChanged();
    void remoteInputEnabledChanged();
    void exclusiveClientControlEnabledChanged();
    void securityProfileChanged();
    void securityConfigFileChanged();
    // One notification for the five watermark properties: the policy is resolved as a whole, so a change to any
    // field can change the effective policy, its error state and the report.
    void watermarkChanged();
    void resolvedWatermarkChanged();
    void effectiveEndpointChanged();
    void stateChanged();
    void connectedClientCountChanged();
    void clientSessionsChanged();
    void errorChanged();

private:
    void applyWatermark(HyRemote::detail::WatermarkPolicyRequest request);
    void refreshResolvedWatermark();
    void publishResolvedWatermark();

    // A frontend-local validation error (a rejected listenAddress, a property changed while running).
    // It is kept apart from the runtime's effective error so a runtime "no error" notification cannot
    // silently erase what this frontend itself refused.
    struct FrontendError
    {
        ErrorCode code = NoError;
        QString message;
        bool recoverable = false;
    };

    bool startRuntime();
    void subscribeToRuntimeNotifications();
    void unsubscribeFromRuntimeNotifications();
    void dispatchRuntimeNotification(void (QmlRemoteAccess::*apply)());
    void refreshRuntimeEndpoint();
    struct ClientSessionMailbox;
    void drainClientSessions(const std::shared_ptr<ClientSessionMailbox> &mailbox);
    void applyRuntimeEndpoint(const ::HyRemote::Runtime::RuntimeStatusSnapshot &snapshot);
    void publishEffectiveEndpoint();
    void applyRuntimeState();
    void applyRuntimeClientCount();
    void applyRuntimeError();
    void syncRuntimeSnapshot();
    void setLocalError(ErrorCode code, QString message, bool recoverable = false);
    void clearLocalError();

    std::unique_ptr<::HyRemote::Runtime::AccessInstance> m_access;
    // #589: the operator's requested watermark, kept verbatim so a rejected value is not silently replaced by the
    // last resolved policy and a later start() cannot quietly succeed with a different watermark.
    HyRemote::detail::WatermarkPolicyRequest m_watermarkRequest;
    bool m_watermarkRequestSelected = false;  // distinguishes an explicit empty OFF from no selection
    bool m_scopeSelected = false;
    bool m_runtimeStartAttempted = false;
    bool m_scopeRequiresNewObject = false;
    QString m_scopeError; // persistent admission error: ordinary property edits cannot erase it
    QVariantMap m_resolvedWatermark;
    QVariantMap m_notifiedResolvedWatermark;
    bool m_resolvedWatermarkNotificationQueued = false;
    ::HyRemote::Runtime::RuntimeNotificationToken m_notificationToken;
    QMetaObject::Connection m_targetDestroyedConnection;
    bool m_componentComplete = false;
    bool m_enabled = false;
    State m_state = Stopped;
    bool m_hasEffectiveEndpoint = false;
    QString m_effectiveListenAddress;
    int m_effectivePort = 0;
    // Delivery is coalesced outside Runtime start/stop and adapter callbacks. Track the last
    // notified tuple separately from the current immediately readable endpoint.
    bool m_endpointNotificationQueued = false;
    bool m_notifiedHasEffectiveEndpoint = false;
    QString m_notifiedEffectiveListenAddress;
    int m_notifiedEffectivePort = 0;
    quint64 m_connectedClientCount = 0;
    std::shared_ptr<ClientSessionMailbox> m_clientSessionMailbox;
    QStringList m_clientSessionIds;
    quint64 m_clientSessionRevision = 0;
    quint64 m_clientSessionGeneration = 0;
    bool m_clientSessionsResync = true;
    ErrorCode m_errorCode = NoError;
    QString m_errorString;
    bool m_recoverableError = false;
    FrontendError m_localError;
};

}  // namespace HyRemote::Qml
