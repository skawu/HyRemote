#include "QmlRemoteAccess.h"

#include "hyaccessinstance_p.h"

#include <QHostAddress>
#include <QMetaObject>
#include <QPointer>
#include <QThread>

#include <optional>
#include <atomic>
#include <mutex>
#include <deque>
#include <utility>

namespace HyRemote::Qml {
namespace {

QmlRemoteAccess::State mapState(::HyRemote::Runtime::AccessState state)
{
    switch (state) {
    case ::HyRemote::Runtime::AccessState::Stopped:
        return QmlRemoteAccess::Stopped;
    case ::HyRemote::Runtime::AccessState::Starting:
        return QmlRemoteAccess::Starting;
    case ::HyRemote::Runtime::AccessState::Running:
        return QmlRemoteAccess::Running;
    case ::HyRemote::Runtime::AccessState::Stopping:
        return QmlRemoteAccess::Stopping;
    case ::HyRemote::Runtime::AccessState::Faulted:
        return QmlRemoteAccess::Faulted;
    case ::HyRemote::Runtime::AccessState::Unavailable:
        return QmlRemoteAccess::Unavailable;
    }
    return QmlRemoteAccess::Faulted;
}

::HyRemote::Runtime::SecurityProfile mapSecurityProfile(QmlRemoteAccess::SecurityProfile profile)
{
    switch (profile) {
    case QmlRemoteAccess::Insecure:
        return ::HyRemote::Runtime::SecurityProfile::Insecure;
    case QmlRemoteAccess::Authenticated:
        return ::HyRemote::Runtime::SecurityProfile::Authenticated;
    case QmlRemoteAccess::AuthenticatedEncrypted:
        return ::HyRemote::Runtime::SecurityProfile::AuthenticatedEncrypted;
    }
    return ::HyRemote::Runtime::SecurityProfile::Insecure;
}

QmlRemoteAccess::SecurityProfile mapSecurityProfile(::HyRemote::Runtime::SecurityProfile profile)
{
    switch (profile) {
    case ::HyRemote::Runtime::SecurityProfile::Insecure:
        return QmlRemoteAccess::Insecure;
    case ::HyRemote::Runtime::SecurityProfile::Authenticated:
        return QmlRemoteAccess::Authenticated;
    case ::HyRemote::Runtime::SecurityProfile::AuthenticatedEncrypted:
        return QmlRemoteAccess::AuthenticatedEncrypted;
    }
    return QmlRemoteAccess::Insecure;
}

QmlRemoteAccess::ErrorCode mapErrorCode(::HyRemote::Runtime::ErrorCode code)
{
    switch (code) {
    case ::HyRemote::Runtime::ErrorCode::InvalidConfiguration:
        return QmlRemoteAccess::InvalidConfiguration;
    case ::HyRemote::Runtime::ErrorCode::TargetAdapterUnavailable:
        return QmlRemoteAccess::TargetAdapterUnavailable;
    case ::HyRemote::Runtime::ErrorCode::TransportUnavailable:
        return QmlRemoteAccess::TransportUnavailable;
    case ::HyRemote::Runtime::ErrorCode::RemoteInputUnavailable:
        return QmlRemoteAccess::RemoteInputUnavailable;
    case ::HyRemote::Runtime::ErrorCode::SecurityUnavailable:
        return QmlRemoteAccess::SecurityUnavailable;
    case ::HyRemote::Runtime::ErrorCode::StartFailed:
        return QmlRemoteAccess::StartFailed;
    case ::HyRemote::Runtime::ErrorCode::RuntimeFailure:
        return QmlRemoteAccess::RuntimeFailure;
    case ::HyRemote::Runtime::ErrorCode::Cancelled:
        return QmlRemoteAccess::Cancelled;
    }
    return QmlRemoteAccess::RuntimeFailure;
}

}  // namespace

struct QmlRemoteAccess::ClientSessionMailbox
{
    std::mutex mutex;
    struct Sample { quint64 generation; quint64 revision; QStringList ids; };
    std::deque<Sample> queued;
    quint64 lastQueued = 0;
    quint64 generation = 0;
    bool scheduled = false;
    bool active = true;
};

QmlRemoteAccess::QmlRemoteAccess(QObject *parent)
    : QObject(parent)
    , m_access(std::make_unique<::HyRemote::Runtime::AccessInstance>())
{
    // Runtime construction is deliberately inert. QML may request enabled=true during object
    // creation, but the wrapper defers the actual start until componentComplete() so initial target
    // and policy bindings can settle first.
    subscribeToRuntimeNotifications();
    syncRuntimeSnapshot();
}

QmlRemoteAccess::~QmlRemoteAccess()
{
    // Unsubscribe first, quiesce the shared runtime second: once AccessInstance::stop() has returned,
    // the transport and capture wrappers can no longer publish, so no notification can arrive while
    // this object is being destroyed - not even from a worker thread.
    unsubscribeFromRuntimeNotifications();
    if (m_access)
        m_access->stop();
}

void QmlRemoteAccess::classBegin()
{
    // Intentionally inert. Initial QML property setters may run after this callback.
}

void QmlRemoteAccess::componentComplete()
{
    if (m_componentComplete)
        return;

    m_componentComplete = true;
    if (!m_enabled)
        return;

    // m_enabled represents the declarative request while QML is being constructed. Once complete,
    // convert it transactionally into real runtime state. A failed start rolls the property back.
    if (!startRuntime()) {
        m_enabled = false;
        emit enabledChanged();
    }
}

QObject *QmlRemoteAccess::target() const noexcept
{
    return m_access ? m_access->target() : nullptr;
}

void QmlRemoteAccess::setTarget(QObject *targetObject)
{
    if (!m_access || targetObject == target())
        return;
    if (!m_access->setTarget(targetObject)) {
        setLocalError(InvalidConfiguration,
                      QStringLiteral("target can only be changed while remote access is stopped"));
        return;
    }

    if (m_targetDestroyedConnection)
        QObject::disconnect(m_targetDestroyedConnection);
    m_targetDestroyedConnection = {};
    if (targetObject) {
        m_targetDestroyedConnection =
            connect(targetObject, &QObject::destroyed, this, [this](QObject *) {
                m_targetDestroyedConnection = {};
                emit targetChanged();
            });
    }

    clearLocalError();
    emit targetChanged();
}

bool QmlRemoteAccess::enabled() const noexcept
{
    return m_enabled;
}

bool QmlRemoteAccess::startRuntime()
{
    if (!m_access)
        return false;

    if (!m_scopeError.isEmpty()) {
        applyRuntimeError();
        return false;
    }
    m_runtimeStartAttempted = true;
    clearLocalError();
    if (!m_access->start()) {
        // The runtime has already published the failure (its error, then Stopped). This read is the
        // one-shot local synchronization, not a poll: it exists so the wrapper is correct even if a
        // notification arrived before it had subscribed.
        syncRuntimeSnapshot();
        return false;
    }

    syncRuntimeSnapshot();
    return true;
}

void QmlRemoteAccess::setEnabled(bool enabledValue)
{
    if (!m_access || enabledValue == m_enabled)
        return;

    if (!m_componentComplete) {
        m_enabled = enabledValue;
        emit enabledChanged();
        return;
    }

    if (enabledValue) {
        if (!startRuntime()) {
            emit enabledChanged();
            return;
        }
        m_enabled = true;
        emit enabledChanged();
        return;
    }

    m_access->stop();
    m_enabled = false;
    emit enabledChanged();
    syncRuntimeSnapshot();
}

QString QmlRemoteAccess::listenAddress() const
{
    return m_access ? m_access->listenAddress().toString() : QString{};
}

void QmlRemoteAccess::setListenAddress(const QString &addressText)
{
    if (!m_access)
        return;

    const QHostAddress address(addressText.trimmed());
    if (address.isNull()) {
        setLocalError(InvalidConfiguration,
                      QStringLiteral("listenAddress must be a valid IP address"));
        return;
    }
    if (address == m_access->listenAddress())
        return;
    if (!m_access->setListenAddress(address)) {
        setLocalError(InvalidConfiguration,
                      QStringLiteral("listenAddress can only be changed while remote access is stopped"));
        return;
    }
    clearLocalError();
    emit listenAddressChanged();
    // Assigning an address clears any interface selection in the shared runtime, so the property that reported the
    // interface has to report that it is gone - otherwise a QML binding would keep showing a binding that no longer
    // applies.
    if (m_access->listenInterface().isEmpty())
        emit listenInterfaceChanged();
}

QString QmlRemoteAccess::listenInterface() const
{
    return m_access ? m_access->listenInterface() : QString{};
}

void QmlRemoteAccess::setListenInterface(const QString &identity)
{
    if (!m_access)
        return;

    const QString trimmed = identity.trimmed();
    if (trimmed.isEmpty()) {
        setLocalError(InvalidConfiguration,
                      QStringLiteral("listenInterface must name a network interface; assign listenAddress to use an "
                                     "address instead"));
        return;
    }
    if (trimmed == m_access->listenInterface())
        return;
    if (!m_access->setListenInterface(trimmed)) {
        setLocalError(InvalidConfiguration,
                      QStringLiteral("listenInterface can only be changed while remote access is stopped"));
        return;
    }
    clearLocalError();
    emit listenInterfaceChanged();
}

int QmlRemoteAccess::port() const noexcept
{
    return m_access ? static_cast<int>(m_access->port()) : 0;
}

void QmlRemoteAccess::setPort(int portValue)
{
    if (!m_access)
        return;
    if (portValue < 1 || portValue > 65535) {
        setLocalError(InvalidConfiguration,
                      QStringLiteral("port must be between 1 and 65535"));
        return;
    }
    if (portValue == port())
        return;
    if (!m_access->setPort(static_cast<quint16>(portValue))) {
        setLocalError(InvalidConfiguration,
                      QStringLiteral("port can only be changed while remote access is stopped"));
        return;
    }
    clearLocalError();
    emit portChanged();
}

bool QmlRemoteAccess::remoteInputEnabled() const noexcept
{
    return m_access && m_access->remoteInputEnabled();
}

bool QmlRemoteAccess::exclusiveClientControlEnabled() const noexcept
{
    return m_access && QThread::currentThread() == thread()
        && m_access->exclusiveClientControlEnabled();
}

void QmlRemoteAccess::setExclusiveClientControlEnabled(bool enabled)
{
    if (!m_access || QThread::currentThread() != thread() || enabled == exclusiveClientControlEnabled())
        return;
    if (!m_access->setExclusiveClientControlEnabled(enabled)) {
        setLocalError(InvalidConfiguration, QStringLiteral("exclusiveClientControlEnabled can only be changed while remote access is stopped"));
        return;
    }
    clearLocalError();
    emit exclusiveClientControlEnabledChanged();
}

void QmlRemoteAccess::setRemoteInputEnabled(bool enabledValue)
{
    if (!m_access || enabledValue == remoteInputEnabled())
        return;
    if (!m_access->setRemoteInputEnabled(enabledValue)) {
        setLocalError(
            InvalidConfiguration,
            QStringLiteral("remoteInputEnabled can only be changed while remote access is stopped"));
        return;
    }
    clearLocalError();
    emit remoteInputEnabledChanged();
}

QmlRemoteAccess::SecurityProfile QmlRemoteAccess::securityProfile() const noexcept
{
    return m_access ? mapSecurityProfile(m_access->securityProfile()) : Insecure;
}

void QmlRemoteAccess::setSecurityProfile(SecurityProfile profile)
{
    if (!m_access || profile == securityProfile())
        return;
    if (!m_access->setSecurityProfile(mapSecurityProfile(profile))) {
        setLocalError(InvalidConfiguration,
                      QStringLiteral("securityProfile can only be changed while remote access is stopped"));
        return;
    }
    clearLocalError();
    emit securityProfileChanged();
}

QString QmlRemoteAccess::securityConfigFile() const
{
    return m_access ? m_access->securityConfigFile() : QString{};
}

void QmlRemoteAccess::setSecurityConfigFile(const QString &path)
{
    if (!m_access || path == securityConfigFile())
        return;
    if (!m_access->setSecurityConfigFile(path)) {
        setLocalError(InvalidConfiguration,
                      QStringLiteral("securityConfigFile can only be changed while remote access is stopped"));
        return;
    }
    refreshResolvedWatermark();
    clearLocalError();
    emit securityConfigFileChanged();
}

bool QmlRemoteAccess::setInstanceScope(const QString &instanceId, const QString &stateDirectory)
{
    if (!m_access)
        return false;
    // Runtime first selection clears its cached policy. Never allow a late QML first
    // selection to erase a request or relocate the state of a previously started object.
    if (!m_scopeSelected && (m_watermarkRequestSelected || m_runtimeStartAttempted))
        m_scopeRequiresNewObject = true;

    if (m_scopeRequiresNewObject) {
        m_scopeError = QStringLiteral("instance scope must be selected before the first start or watermark request; create a new RemoteAccess object");
    } else if (m_enabled || m_access->statusSnapshot().state != ::HyRemote::Runtime::AccessState::Stopped) {
        m_scopeError = QStringLiteral("instance scope can only be selected while remote access is disabled and stopped; stop and select again");
    } else if (!m_access->setInstanceScope(instanceId, stateDirectory)) {
        m_scopeError = QStringLiteral("instance scope rejected; check the instance ID, dedicated state directory, or an existing scope conflict, then select the intended scope again");
    } else {
        m_scopeSelected = true;
        m_scopeError.clear();
    }

    const bool accepted = m_scopeError.isEmpty();
    refreshResolvedWatermark();
    // A scope admission error survives unrelated property writes and clearError().
    applyRuntimeError();
    return accepted;
}

// The declarative route keeps the operator's *request* (including a value the policy refuses and a position token it
// does not recognise) and hands that whole request to the shared policy on every change. Rebuilding the request from
// the resolved policy would lose a rejected colour or an unknown position, and a later start() would then quietly
// succeed with a policy the operator never asked for.
QString QmlRemoteAccess::watermarkText() const
{
    return m_watermarkRequest.text;
}

void QmlRemoteAccess::setWatermarkText(const QString &text)
{
    // A fresh QML instance starts with empty text, but an explicit empty assignment must still override a
    // persisted mark; omission of the property must retain the restore-from-store behavior.
    if (text == m_watermarkRequest.text && m_watermarkRequestSelected)
        return;
    auto request = m_watermarkRequest;
    request.enabled = !text.isEmpty();
    request.text = text;
    applyWatermark(std::move(request));
}

QString QmlRemoteAccess::watermarkPosition() const
{
    return m_watermarkRequest.positionToken.value_or(QStringLiteral("bottom-right"));
}

void QmlRemoteAccess::setWatermarkPosition(const QString &position)
{
    if (position == watermarkPosition())
        return;
    auto request = m_watermarkRequest;
    request.positionToken = position;
    applyWatermark(std::move(request));
}

double QmlRemoteAccess::watermarkOpacity() const
{
    return m_watermarkRequest.opacity.value_or(HyRemote::detail::kWatermarkDefaultOpacity);
}

void QmlRemoteAccess::setWatermarkOpacity(double opacity)
{
    if (qFuzzyCompare(opacity, watermarkOpacity()))
        return;
    auto request = m_watermarkRequest;
    request.opacity = opacity;
    applyWatermark(std::move(request));
}

int QmlRemoteAccess::watermarkFontPointSize() const
{
    return m_watermarkRequest.fontPointSize.value_or(HyRemote::detail::kWatermarkDefaultFontPointSize);
}

void QmlRemoteAccess::setWatermarkFontPointSize(int points)
{
    if (points == watermarkFontPointSize())
        return;
    auto request = m_watermarkRequest;
    request.fontPointSize = points;
    applyWatermark(std::move(request));
}

QString QmlRemoteAccess::watermarkColor() const
{
    return m_watermarkRequest.color.value_or(QStringLiteral("#FFFFFF"));
}

void QmlRemoteAccess::setWatermarkColor(const QString &colorRgb)
{
    if (colorRgb == watermarkColor())
        return;
    auto request = m_watermarkRequest;
    request.color = colorRgb;
    applyWatermark(std::move(request));
}

void QmlRemoteAccess::applyWatermark(HyRemote::detail::WatermarkPolicyRequest request)
{
    if (!m_access)
        return;
    // Do not publish rejected (Running-phase) edits through the QML getters or equality guards. Invalid
    // but accepted policy requests remain verbatim, so the shared resolver can still refuse start.
    if (!m_access->setWatermarkPolicy(request)) {
        setLocalError(InvalidConfiguration,
                      QStringLiteral("watermark properties can only be changed while remote access is stopped"));
        return;
    }
    m_watermarkRequest = std::move(request);
    m_watermarkRequestSelected = true;
    const HyRemote::detail::WatermarkPolicyResult resolved = m_access->watermarkPolicy();
    refreshResolvedWatermark();
    if (!resolved.ok())
        setLocalError(InvalidConfiguration, resolved.error);
    else
        clearLocalError();
    emit watermarkChanged();
}

void QmlRemoteAccess::refreshResolvedWatermark()
{
    if (!m_access)
        return;

    // The Runtime owns restoration, validation and the running policy. Reading it here is an
    // owner-thread snapshot at configuration/lifecycle boundaries, not a file watcher or timer.
    const bool running = m_access->statusSnapshot().state == ::HyRemote::Runtime::AccessState::Running;
    // Do not read or display a previous scope's policy after rejected admission.
    // If a running object received a rejected request, its existing run is unchanged.
    const bool scopeReadable = m_scopeError.isEmpty() || running;
    const auto resolved = scopeReadable ? m_access->watermarkPolicy() : HyRemote::detail::WatermarkPolicyResult{};
    const bool valid = scopeReadable && resolved.ok();
    const bool effectiveKnown = valid && running;
    QVariantMap next;
    next.insert(QStringLiteral("valid"), valid);
    next.insert(QStringLiteral("effectiveKnown"), effectiveKnown);
    if (valid) {
        const auto &policy = resolved.policy;
        next.insert(QStringLiteral("configuredEnabled"), policy.enabled);
        next.insert(QStringLiteral("text"), policy.text);
        next.insert(QStringLiteral("position"), HyRemote::detail::watermarkPositionName(policy.position));
        next.insert(QStringLiteral("opacity"), policy.opacity);
        next.insert(QStringLiteral("fontPointSize"), policy.fontPointSize);
        next.insert(QStringLiteral("color"), QStringLiteral("#%1")
                    .arg(policy.colorRgb, 6, 16, QLatin1Char('0')).toUpper());
        if (effectiveKnown)
            next.insert(QStringLiteral("effectiveEnabled"), policy.enabled);
    }
    // Omit any apparent on/off value when invalid, and effectiveEnabled when not running.
    // No raw descriptor, path, secret or unsupported per-frame assertion is exposed.
    if (m_resolvedWatermark == next)
        return;
    m_resolvedWatermark = std::move(next);
    if (m_resolvedWatermarkNotificationQueued)
        return;
    m_resolvedWatermarkNotificationQueued = true;
    const QPointer<QmlRemoteAccess> guard(this);
    // Synchronous getters are coherent, but never enter application code from a Runtime callback.
    QMetaObject::invokeMethod(this, [guard] {
        if (guard)
            guard->publishResolvedWatermark();
    }, Qt::QueuedConnection);
}

void QmlRemoteAccess::publishResolvedWatermark()
{
    m_resolvedWatermarkNotificationQueued = false;
    if (m_notifiedResolvedWatermark == m_resolvedWatermark)
        return;
    m_notifiedResolvedWatermark = m_resolvedWatermark;
    // A handler may change configuration or destroy the QObject. Do not access it after emission.
    emit resolvedWatermarkChanged();
}

bool QmlRemoteAccess::hasEffectiveEndpoint() const noexcept
{
    return m_hasEffectiveEndpoint;
}

QString QmlRemoteAccess::effectiveListenAddress() const
{
    return m_effectiveListenAddress;
}

int QmlRemoteAccess::effectivePort() const noexcept
{
    return m_effectivePort;
}

QmlRemoteAccess::State QmlRemoteAccess::state() const noexcept
{
    return m_state;
}

quint64 QmlRemoteAccess::connectedClientCount() const noexcept
{
    return m_connectedClientCount;
}

QString QmlRemoteAccess::errorString() const
{
    return m_errorString;
}

QmlRemoteAccess::ErrorCode QmlRemoteAccess::errorCode() const noexcept
{
    return m_errorCode;
}

bool QmlRemoteAccess::recoverableError() const noexcept
{
    return m_recoverableError;
}

bool QmlRemoteAccess::requestDisconnectClient(const QString &anonymousSessionId)
{
    return m_access && QThread::currentThread() == thread()
        && m_access->requestDisconnectClient(anonymousSessionId);
}

bool QmlRemoteAccess::requestRevokeClientControl(const QString &anonymousSessionId)
{
    return m_access && QThread::currentThread() == thread()
        && m_access->requestRevokeClientControl(anonymousSessionId);
}

bool QmlRemoteAccess::requestGrantClientControl(const QString &anonymousSessionId)
{
    return m_access && QThread::currentThread() == thread()
        && m_access->requestGrantClientControl(anonymousSessionId);
}

QString QmlRemoteAccess::clientControlState(const QString &anonymousSessionId) const
{
    if (!m_access || QThread::currentThread() != thread())
        return QStringLiteral("unavailable");
    return m_access->clientControlState(anonymousSessionId);
}

void QmlRemoteAccess::clearError()
{
    if (m_access)
        m_access->clearError();
    m_localError = FrontendError{};
    applyRuntimeError();
}

void QmlRemoteAccess::subscribeToRuntimeNotifications()
{
    if (!m_access || m_notificationToken.isValid())
        return;

    // The runtime calls a handler on whatever thread produced the fact. These handlers only marshal,
    // and they hold a QPointer so a notification that is already in flight cannot touch a destroyed
    // wrapper even before the queued invocation is cancelled.
    const QPointer<QmlRemoteAccess> guard(this);
    const auto marshal = [guard](void (QmlRemoteAccess::*apply)()) {
        if (!guard)
            return;
        guard->dispatchRuntimeNotification(apply);
    };

    ::HyRemote::Runtime::RuntimeNotificationHandlers handlers;
    // Status notifications include actual bind/rebind facts even when the public state does not
    // change. Always marshal to the owner thread and re-read the latest Runtime truth; never
    // enter application QML from a Runtime callback or replay a queued older endpoint.
    const auto pending = std::make_shared<std::atomic<bool>>(false);
    m_clientSessionMailbox = std::make_shared<ClientSessionMailbox>();
    handlers.statusChanged = [guard, pending, mailbox = m_clientSessionMailbox](
                                 const ::HyRemote::Runtime::RuntimeStatusNotification &notification) {
        if (!guard)
            return;
        // Retain ordered membership samples within a fixed bound. Endpoint status
        // still re-reads latest Runtime truth and does not expose historical events.
        {
            const std::lock_guard<std::mutex> lock(mailbox->mutex);
            const auto revision = notification.snapshot.sessionRevision;
            const auto generation = notification.snapshot.sessionGeneration;
            if (mailbox->active && (generation > mailbox->generation
                || (generation == mailbox->generation && revision > mailbox->lastQueued))) {
                if (generation != mailbox->generation) {
                    mailbox->queued.clear();
                    mailbox->generation = generation;
                }
                mailbox->lastQueued = revision;
                if (mailbox->queued.size() == 64)
                    mailbox->queued.pop_front();
                mailbox->queued.push_back({generation, revision, notification.snapshot.anonymousSessionIds});
                if (!mailbox->scheduled) {
                    mailbox->scheduled = QMetaObject::invokeMethod(guard.data(), [guard, mailbox] {
                        if (guard)
                            guard->drainClientSessions(mailbox);
                    }, Qt::QueuedConnection);
                }
            }
        }
        if (pending->exchange(true))
            return;
        if (!QMetaObject::invokeMethod(guard.data(), [guard, pending] {
            pending->store(false);
            if (guard)
                guard->refreshRuntimeEndpoint();
        }, Qt::QueuedConnection))
            pending->store(false);
    };
    handlers.stateChanged = [marshal](::HyRemote::Runtime::AccessState) {
        marshal(&QmlRemoteAccess::applyRuntimeState);
    };
    handlers.connectedClientCountChanged = [marshal](std::size_t) {
        marshal(&QmlRemoteAccess::applyRuntimeClientCount);
    };
    handlers.errorChanged = [marshal](std::optional<::HyRemote::Runtime::Error>) {
        marshal(&QmlRemoteAccess::applyRuntimeError);
    };

    // Adapter callbacks must not synchronously enter application QML handlers even on the GUI
    // thread (a basic render loop can deliver capture events there). Keep explicit start/stop and
    // clearError notifications synchronous; the queued callbacks read the current Runtime truth.
    handlers.deferAdapterNotification = [guard](std::function<void()> callback) {
        if (!guard)
            return;
        QMetaObject::invokeMethod(guard.data(), [guard, callback = std::move(callback)] {
            if (guard)
                callback();
        }, Qt::QueuedConnection);
    };

    m_notificationToken = m_access->subscribeNotifications(std::move(handlers));
}

void QmlRemoteAccess::unsubscribeFromRuntimeNotifications()
{
    if (!m_access || !m_notificationToken.isValid())
        return;

    if (m_clientSessionMailbox) {
        const std::lock_guard<std::mutex> lock(m_clientSessionMailbox->mutex);
        m_clientSessionMailbox->active = false;
        m_clientSessionMailbox->queued.clear();
    }
    m_access->unsubscribeNotifications(m_notificationToken);
    m_notificationToken = ::HyRemote::Runtime::RuntimeNotificationToken{};
}

void QmlRemoteAccess::dispatchRuntimeNotification(void (QmlRemoteAccess::*apply)())
{
    if (QThread::currentThread() == thread()) {
        // Already on the owner thread: apply directly, so a notification caused by this thread's own
        // lifecycle call is observable before that call returns.
        (this->*apply)();
        return;
    }

    // A transport or capture worker thread: marshal onto this object's thread. Qt cancels a queued
    // invocation whose context object is destroyed, and the QPointer check covers the remainder.
    const QPointer<QmlRemoteAccess> guard(this);
    QMetaObject::invokeMethod(
        this,
        [guard, apply] {
            if (guard)
                (guard.data()->*apply)();
        },
        Qt::QueuedConnection);
}

void QmlRemoteAccess::refreshRuntimeEndpoint()
{
    if (!m_access)
        return;

    const auto snapshot = m_access->statusSnapshot();
    // A state transition has its existing ordered notification path (count/error before state).
    // Let that path update the current endpoint and state together before queued user delivery.
    if (mapState(snapshot.state) == m_state)
        applyRuntimeEndpoint(snapshot);
}

void QmlRemoteAccess::drainClientSessions(const std::shared_ptr<ClientSessionMailbox> &mailbox)
{
    std::deque<ClientSessionMailbox::Sample> batch;
    {
        const std::lock_guard<std::mutex> lock(mailbox->mutex);
        if (!mailbox->active)
            return;
        batch.swap(mailbox->queued);
    }
    const QPointer<QmlRemoteAccess> guard(this);
    // Keep scheduled set until the whole batch is drained (nested event loops
    // must not overtake earlier changes). Application callbacks run unlocked.
    for (const auto &sample : batch) {
        if (!guard)
            return;
        {
            const std::lock_guard<std::mutex> lock(mailbox->mutex);
            if (!mailbox->active || sample.generation != mailbox->generation)
                continue;
        }
        if (sample.generation < m_clientSessionGeneration
            || (sample.generation == m_clientSessionGeneration && sample.revision <= m_clientSessionRevision))
            continue;
        m_clientSessionsResync = sample.generation != m_clientSessionGeneration
            || sample.revision != m_clientSessionRevision + 1;
        m_clientSessionGeneration = sample.generation;
        m_clientSessionRevision = sample.revision;
        m_clientSessionIds = sample.ids;
        emit clientSessionsChanged();
    }
    if (!guard)
        return;
    const std::lock_guard<std::mutex> lock(mailbox->mutex);
    mailbox->scheduled = false;
    if (mailbox->active && !mailbox->queued.empty())
        mailbox->scheduled = QMetaObject::invokeMethod(this, [guard, mailbox] {
            if (guard)
                guard->drainClientSessions(mailbox);
        }, Qt::QueuedConnection);
}

void QmlRemoteAccess::applyRuntimeEndpoint(const ::HyRemote::Runtime::RuntimeStatusSnapshot &snapshot)
{
    const bool valid = snapshot.state == ::HyRemote::Runtime::AccessState::Running
        && snapshot.effectiveListenAddress.has_value() && snapshot.effectivePort.has_value();
    const QString address = valid ? snapshot.effectiveListenAddress->toString() : QString{};
    const int port = valid ? static_cast<int>(*snapshot.effectivePort) : 0;
    if (valid == m_hasEffectiveEndpoint && address == m_effectiveListenAddress && port == m_effectivePort)
        return;

    m_hasEffectiveEndpoint = valid;
    m_effectiveListenAddress = address;
    m_effectivePort = port;
    // A QML property can synchronously call enabled=false from its NOTIFY handler. Do not
    // introduce that re-entry while AccessInstance is still inside start/stop or publishing a
    // lifecycle notification. Getters are already coherent; the new signal is delivered once
    // the owner event loop can safely run application code, using the latest tuple.
    if (m_endpointNotificationQueued)
        return;

    m_endpointNotificationQueued = true;
    const QPointer<QmlRemoteAccess> guard(this);
    QMetaObject::invokeMethod(this, [guard] {
        if (guard)
            guard->publishEffectiveEndpoint();
    }, Qt::QueuedConnection);
}

void QmlRemoteAccess::publishEffectiveEndpoint()
{
    m_endpointNotificationQueued = false;
    if (m_notifiedHasEffectiveEndpoint == m_hasEffectiveEndpoint
        && m_notifiedEffectiveListenAddress == m_effectiveListenAddress
        && m_notifiedEffectivePort == m_effectivePort)
        return;

    m_notifiedHasEffectiveEndpoint = m_hasEffectiveEndpoint;
    m_notifiedEffectiveListenAddress = m_effectiveListenAddress;
    m_notifiedEffectivePort = m_effectivePort;
    // No access to this object after a user handler can destroy it.
    emit effectiveEndpointChanged();
}

void QmlRemoteAccess::applyRuntimeState()
{
    if (!m_access)
        return;

    const auto snapshot = m_access->statusSnapshot();
    const State nextState = mapState(snapshot.state);
    const bool changed = nextState != m_state;
    m_state = nextState;
    applyRuntimeEndpoint(snapshot);
    refreshResolvedWatermark();
    if (changed)
        emit stateChanged();
}

void QmlRemoteAccess::applyRuntimeClientCount()
{
    if (!m_access)
        return;

    const quint64 nextConnectedClientCount = static_cast<quint64>(m_access->connectedClientCount());
    if (nextConnectedClientCount == m_connectedClientCount)
        return;

    m_connectedClientCount = nextConnectedClientCount;
    emit connectedClientCountChanged();
}

void QmlRemoteAccess::applyRuntimeError()
{
    if (!m_access)
        return;

    // Effective error: this frontend's own validation error when it has one, otherwise the runtime's
    // effective error. A runtime "no error" notification therefore cannot silently erase a local
    // validation error, and the rule is deterministic in both directions: clearing the local error
    // falls back to whatever the runtime currently reports, and clearError() clears both.
    const std::optional<::HyRemote::Runtime::Error> runtimeError = m_access->lastError();
    const bool localIsSet = m_localError.code != NoError || !m_localError.message.isEmpty();

    const bool scopeRejected = !m_scopeError.isEmpty();
    const ErrorCode nextCode = scopeRejected ? InvalidConfiguration : localIsSet ? m_localError.code
                                          : (runtimeError ? mapErrorCode(runtimeError->code) : NoError);
    const QString nextMessage = scopeRejected ? m_scopeError : localIsSet ? m_localError.message
                                           : (runtimeError ? runtimeError->message : QString{});
    const bool nextRecoverable = scopeRejected ? !m_scopeRequiresNewObject : localIsSet ? m_localError.recoverable
                                            : (runtimeError ? runtimeError->recoverable : false);

    if (nextCode == m_errorCode && nextMessage == m_errorString && nextRecoverable == m_recoverableError)
        return;

    m_errorCode = nextCode;
    m_errorString = nextMessage;
    m_recoverableError = nextRecoverable;
    emit errorChanged();
}

void QmlRemoteAccess::syncRuntimeSnapshot()
{
    // Explicit, one-shot local synchronization - never a poll. It runs only when this wrapper is
    // constructed, when a lifecycle call it made has just returned, and when a local error changes.
    // Every product state that changes while the runtime runs arrives as a typed notification.
    applyRuntimeState();
    applyRuntimeClientCount();
    applyRuntimeError();
}

void QmlRemoteAccess::setLocalError(ErrorCode code, QString message, bool recoverable)
{
    m_localError.code = code;
    m_localError.message = std::move(message);
    m_localError.recoverable = recoverable;
    applyRuntimeError();
}

void QmlRemoteAccess::clearLocalError()
{
    if (m_localError.code == NoError && m_localError.message.isEmpty() && !m_localError.recoverable)
        return;

    m_localError = FrontendError{};
    applyRuntimeError();
}

}  // namespace HyRemote::Qml
