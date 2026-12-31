#include <HyRemote/RemoteAccess.h>

#include "hyaccessinstance_p.h"
#if defined(HYREMOTE_ENABLE_LINKED_CONTROL_SDK_V1) && defined(HYREMOTE_LINKED_CONTROL_ABI)
#include <HyRemote/RemoteAccessControlV1.h>
#endif
#include "detail/hyruntimediagnostics_p.h"

#include <QAbstractEventDispatcher>
#include <QCoreApplication>
#include <QMetaObject>
#include <QObject>
#include <QThread>

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <utility>

namespace HyRemote {
namespace {

RemoteAccessState mapState(Runtime::AccessState state)
{
    switch (state) {
    case Runtime::AccessState::Stopped:
        return RemoteAccessState::Stopped;
    case Runtime::AccessState::Starting:
        return RemoteAccessState::Starting;
    case Runtime::AccessState::Running:
        return RemoteAccessState::Running;
    case Runtime::AccessState::Stopping:
        return RemoteAccessState::Stopping;
    case Runtime::AccessState::Faulted:
        return RemoteAccessState::Faulted;
    case Runtime::AccessState::Unavailable:
        return RemoteAccessState::Unavailable;
    }
    return RemoteAccessState::Faulted;
}

Runtime::SecurityProfile mapSecurityProfile(RemoteSecurityProfile profile)
{
    switch (profile) {
    case RemoteSecurityProfile::Insecure:
        return Runtime::SecurityProfile::Insecure;
    case RemoteSecurityProfile::Authenticated:
        return Runtime::SecurityProfile::Authenticated;
    case RemoteSecurityProfile::AuthenticatedEncrypted:
        return Runtime::SecurityProfile::AuthenticatedEncrypted;
    }
    return Runtime::SecurityProfile::Insecure;
}

RemoteSecurityProfile mapSecurityProfile(Runtime::SecurityProfile profile)
{
    switch (profile) {
    case Runtime::SecurityProfile::Insecure:
        return RemoteSecurityProfile::Insecure;
    case Runtime::SecurityProfile::Authenticated:
        return RemoteSecurityProfile::Authenticated;
    case Runtime::SecurityProfile::AuthenticatedEncrypted:
        return RemoteSecurityProfile::AuthenticatedEncrypted;
    }
    return RemoteSecurityProfile::Insecure;
}

detail::WatermarkPosition mapWatermarkPosition(RemoteWatermarkPosition position)
{
    switch (position) {
    case RemoteWatermarkPosition::BottomRight:
        return detail::WatermarkPosition::BottomRight;
    case RemoteWatermarkPosition::BottomLeft:
        return detail::WatermarkPosition::BottomLeft;
    case RemoteWatermarkPosition::TopRight:
        return detail::WatermarkPosition::TopRight;
    case RemoteWatermarkPosition::TopLeft:
        return detail::WatermarkPosition::TopLeft;
    case RemoteWatermarkPosition::Tiled:
        return detail::WatermarkPosition::Tiled;
    }
    return detail::WatermarkPosition::BottomRight;
}

RemoteWatermarkPosition mapWatermarkPosition(detail::WatermarkPosition position)
{
    switch (position) {
    case detail::WatermarkPosition::BottomRight:
        return RemoteWatermarkPosition::BottomRight;
    case detail::WatermarkPosition::BottomLeft:
        return RemoteWatermarkPosition::BottomLeft;
    case detail::WatermarkPosition::TopRight:
        return RemoteWatermarkPosition::TopRight;
    case detail::WatermarkPosition::TopLeft:
        return RemoteWatermarkPosition::TopLeft;
    case detail::WatermarkPosition::Tiled:
        return RemoteWatermarkPosition::Tiled;
    }
    return RemoteWatermarkPosition::BottomRight;
}

QString watermarkColorText(quint32 rgb)
{
    return QStringLiteral("#%1").arg(rgb & 0xFFFFFFU, 6, 16, QLatin1Char('0')).toUpper();
}

RemoteAccessErrorCode mapErrorCode(Runtime::ErrorCode code)
{
    switch (code) {
    case Runtime::ErrorCode::InvalidConfiguration:
        return RemoteAccessErrorCode::InvalidConfiguration;
    case Runtime::ErrorCode::TargetAdapterUnavailable:
        return RemoteAccessErrorCode::TargetAdapterUnavailable;
    case Runtime::ErrorCode::TransportUnavailable:
        return RemoteAccessErrorCode::TransportUnavailable;
    case Runtime::ErrorCode::RemoteInputUnavailable:
        return RemoteAccessErrorCode::RemoteInputUnavailable;
    case Runtime::ErrorCode::SecurityUnavailable:
        return RemoteAccessErrorCode::SecurityUnavailable;
    case Runtime::ErrorCode::StartFailed:
        return RemoteAccessErrorCode::StartFailed;
    case Runtime::ErrorCode::RuntimeFailure:
        return RemoteAccessErrorCode::RuntimeFailure;
    case Runtime::ErrorCode::Cancelled:
        return RemoteAccessErrorCode::Cancelled;
    }
    return RemoteAccessErrorCode::RuntimeFailure;
}

RemoteAccessError mapError(const Runtime::Error &error)
{
    return RemoteAccessError{mapErrorCode(error.code), error.message, error.recoverable};
}

RemoteAccessStatus mapStatus(const Runtime::RuntimeStatusSnapshot &snapshot)
{
    RemoteAccessStatus result;
    result.state = mapState(snapshot.state);
    result.effectiveListenAddress = snapshot.effectiveListenAddress;
    result.effectivePort = snapshot.effectivePort;
    result.connectedClientCount = snapshot.connectedClientCount;
    if (snapshot.lastError)
        result.lastError = mapError(*snapshot.lastError);
    return result;
}

// The facade owns this authority; handles may outlive it, but never the Runtime pointer.
struct StatusObserverOwner
{
    std::mutex mutex;
    std::atomic<bool> alive{true};
    Runtime::AccessInstance *access = nullptr;
};

}  // namespace

struct RemoteAccessStatusSubscription::Impl
    : std::enable_shared_from_this<RemoteAccessStatusSubscription::Impl>
{
    using Callback = std::function<void(const Runtime::RuntimeStatusSnapshot &)>;
    bool sessionOnly = false;

    Impl(const std::shared_ptr<StatusObserverOwner> &owner, Callback callback)
        : m_owner(owner), m_callback(std::make_shared<Callback>(std::move(callback))),
          m_receiver(new QObject, [](QObject *receiver) { receiver->deleteLater(); })
    {
    }

    bool isActive() const noexcept
    {
        const auto owner = m_owner.lock();
        return m_active.load(std::memory_order_acquire)
            && owner && owner->alive.load(std::memory_order_acquire);
    }

    void revoke() noexcept
    {
        m_active.store(false, std::memory_order_release);
        // No producer takes this mutex. A callback can revoke its own handle or stop the Runtime.
        {
            const std::lock_guard<std::recursive_mutex> lock(m_deliveryMutex);
            m_callback = {};
        }
        if (const auto owner = m_owner.lock()) {
            const std::lock_guard<std::mutex> lock(owner->mutex);
            if (owner->access)
                owner->access->unsubscribeNotifications(token);
        }
    }

    void enqueue(Runtime::RuntimeStatusSnapshot status, std::uint64_t revision)
    {
        const std::lock_guard<std::mutex> lock(m_queueMutex);
        if (!isActive() || (m_lastRevision && revision <= *m_lastRevision))
            return;
        m_lastRevision = revision;
        if (sessionOnly) {
            // A concurrent Runtime sample may have an older membership revision
            // even if its status publication won the race. Never replay it.
            if (m_lastQueued) {
                if (status.sessionGeneration < m_lastQueued->sessionGeneration
                    || (status.sessionGeneration == m_lastQueued->sessionGeneration
                        && status.sessionRevision <= m_lastQueued->sessionRevision))
                    return;
                if (status.sessionGeneration != m_lastQueued->sessionGeneration)
                    m_pending.clear();
            }
            // A connection membership observation must not be coalesced by unrelated status.
            status.state = Runtime::AccessState::Stopped;
            status.effectiveListenAddress.reset();
            status.effectivePort.reset();
            status.connectedClientCount = 0;
            status.lastError.reset();
        } else {
            // Preserve the historical callback semantics and binary value layout.
            status.anonymousSessionIds.clear();
            status.sessionRevision = 0;
            status.sessionGeneration = 0;
        }
        if (m_lastQueued && *m_lastQueued == status)
            return;
        m_lastQueued = status;

        // Bounded observation, not a per-client event ledger. One pending Qt invocation;
        // retain the latest states if a stalled application cannot service its event loop.
        if (m_pending.size() == 64)
            m_pending.pop_front();
        m_pending.push_back(std::move(status));
        if (!m_scheduled)
            scheduleLocked();
    }

    void scheduleLocked()
    {
        const auto weak = weak_from_this();
        m_scheduled = QMetaObject::invokeMethod(m_receiver.get(), [weak] {
            if (const auto state = weak.lock())
                state->drain();
        }, Qt::QueuedConnection);
    }

    void drain()
    {
        std::deque<Runtime::RuntimeStatusSnapshot> batch;
        {
            const std::lock_guard<std::mutex> lock(m_queueMutex);
            batch.swap(m_pending);
        }
        // Keep m_scheduled set until this whole batch is delivered, even if a consumer
        // pumps a nested event loop. Reentrant start/stop cannot overtake earlier snapshots.
        for (const auto &status : batch) {
            const std::lock_guard<std::recursive_mutex> lock(m_deliveryMutex);
            if (!isActive())
                break;
            if (sessionOnly) {
                const std::lock_guard<std::mutex> queueLock(m_queueMutex);
                // A callback can stop/restart the Runtime while this batch is
                // outside the queue lock. Never present the retired run again.
                if (m_lastQueued && status.sessionGeneration != m_lastQueued->sessionGeneration)
                    continue;
            }
            if (m_lastDelivered && *m_lastDelivered == status)
                continue;
            m_lastDelivered = status;
            try {
                // Retain the same callable during delivery, including its mutable capture state.
                // Self-revocation may clear the stored owner; the in-flight invocation alone keeps it alive.
                const auto callback = m_callback;
                if (callback)
                    (*callback)(status);
            } catch (...) {
                // Application exceptions must not enter the Runtime or Qt event dispatcher.
            }
        }
        const std::lock_guard<std::mutex> lock(m_queueMutex);
        m_scheduled = false;
        if (isActive() && !m_pending.empty())
            scheduleLocked();
    }

    Runtime::RuntimeNotificationToken token;

private:
    std::weak_ptr<StatusObserverOwner> m_owner;
    std::atomic<bool> m_active{true};
    std::recursive_mutex m_deliveryMutex;
    std::shared_ptr<Callback> m_callback;
    std::optional<Runtime::RuntimeStatusSnapshot> m_lastDelivered;
    // A captured shared state keeps the receiver alive across a concurrent producer enqueue;
    // the final release uses deleteLater so QObject deletion occurs on its own thread.
    std::shared_ptr<QObject> m_receiver;
    std::mutex m_queueMutex;
    std::optional<std::uint64_t> m_lastRevision;
    std::optional<Runtime::RuntimeStatusSnapshot> m_lastQueued;
    std::deque<Runtime::RuntimeStatusSnapshot> m_pending;
    bool m_scheduled = false;
};

RemoteAccessStatusSubscription::RemoteAccessStatusSubscription() noexcept = default;

RemoteAccessStatusSubscription::RemoteAccessStatusSubscription(std::shared_ptr<Impl> impl) noexcept
    : m_impl(std::move(impl))
{
}

RemoteAccessStatusSubscription::~RemoteAccessStatusSubscription()
{
    reset();
}

RemoteAccessStatusSubscription::RemoteAccessStatusSubscription(RemoteAccessStatusSubscription &&) noexcept = default;

RemoteAccessStatusSubscription &
RemoteAccessStatusSubscription::operator=(RemoteAccessStatusSubscription &&other) noexcept
{
    if (this != &other) {
        reset();
        m_impl = std::move(other.m_impl);
    }
    return *this;
}

bool RemoteAccessStatusSubscription::isValid() const noexcept
{
    return m_impl && m_impl->token.isValid() && m_impl->isActive();
}

void RemoteAccessStatusSubscription::reset() noexcept
{
    if (auto impl = std::move(m_impl))
        impl->revoke();
}

struct RemoteAccess::Impl
{
    explicit Impl(QObject *target)
        : access(target), observerOwner(std::make_shared<StatusObserverOwner>())
    {
        observerOwner->access = &access;
    }

    ~Impl() { invalidateObservers(); }

    void invalidateObservers() noexcept
    {
        const std::lock_guard<std::mutex> lock(observerOwner->mutex);
        observerOwner->alive.store(false, std::memory_order_release);
        observerOwner->access = nullptr;
    }

    Runtime::AccessInstance access;
    QThread *const ownerThread = QThread::currentThread();
    std::shared_ptr<StatusObserverOwner> observerOwner;
};

#if defined(HYREMOTE_ENABLE_LINKED_CONTROL_SDK_V1) && defined(HYREMOTE_LINKED_CONTROL_ABI)
HyResult RemoteAccessControlV1::registerLinkedProvider(RemoteAccess &access, HyQuery query,
                                                       std::size_t bytes,
                                                       std::uint64_t abi,
                                                       std::uint32_t consumerQtVersion,
                                                       std::uint64_t consumerCompilerAbi)
{
    if (!access.m_impl || access.m_impl->ownerThread != QThread::currentThread())
        return HY_RESULT_BAD_STATE;
    constexpr auto sdkCompilerAbi = RemoteAccessControlV1::compilerAbiTag();
    return access.m_impl->access.registerLinkedControl(query, bytes, abi,
                                                       consumerQtVersion == QT_VERSION && QT_VERSION >= QT_VERSION_CHECK(6, 8, 0) &&
                                                       consumerCompilerAbi == sdkCompilerAbi);
}
HyResult RemoteAccessControlV1::begin(RemoteAccess &access)
{
    if (!access.m_impl || access.m_impl->ownerThread != QThread::currentThread())
        return HY_RESULT_BAD_STATE;
    return access.m_impl->access.beginLinkedControl();
}
HyResult RemoteAccessControlV1::preflightSession(RemoteAccess &access)
{
    if (!access.m_impl || access.m_impl->ownerThread != QThread::currentThread())
        return HY_RESULT_BAD_STATE;
    return access.m_impl->access.preflightLinkedSession();
}
HyResult RemoteAccessControlV1::requestStop(RemoteAccess &access) noexcept
{
    if (!access.m_impl || access.m_impl->ownerThread != QThread::currentThread())
        return HY_RESULT_BAD_STATE;
    return access.m_impl->access.requestLinkedStop();
}
HyResult RemoteAccessControlV1::pollStop(RemoteAccess &access) noexcept
{
    if (!access.m_impl || access.m_impl->ownerThread != QThread::currentThread())
        return HY_RESULT_BAD_STATE;
    return access.m_impl->access.pollLinkedStop();
}
HyResult RemoteAccessControlV1::clear(RemoteAccess &access) noexcept
{
    if (!access.m_impl || access.m_impl->ownerThread != QThread::currentThread())
        return HY_RESULT_BAD_STATE;
    return access.m_impl->access.clearLinkedControl();
}
void RemoteAccessControlV1::collectRetired() noexcept
{
    Runtime::AccessInstance::collectRetiredStaticControls();
}
#endif

RemoteAccess::RemoteAccess(QObject *target)
    : m_impl(std::make_unique<Impl>(target))
{
}

RemoteAccess::~RemoteAccess()
{
    if (m_impl) {
        m_impl->invalidateObservers();
#if defined(HYREMOTE_LINKED_CONTROL_ABI)
        m_impl->access.detachLinkedControlForDestruction();
#endif
    }
    stop();
}

RemoteAccess::RemoteAccess(RemoteAccess &&) noexcept = default;
RemoteAccess &RemoteAccess::operator=(RemoteAccess &&) noexcept = default;

QObject *RemoteAccess::target() const noexcept
{
    return m_impl ? m_impl->access.target() : nullptr;
}

bool RemoteAccess::setTarget(QObject *target)
{
    return m_impl && m_impl->access.setTarget(target);
}

QHostAddress RemoteAccess::listenAddress() const
{
    return m_impl ? m_impl->access.listenAddress() : QHostAddress{};
}

bool RemoteAccess::setListenAddress(const QHostAddress &address)
{
    return m_impl && m_impl->access.setListenAddress(address);
}

QString RemoteAccess::listenInterface() const
{
    return m_impl ? m_impl->access.listenInterface() : QString{};
}

bool RemoteAccess::setListenInterface(const QString &identity)
{
    return m_impl && m_impl->access.setListenInterface(identity);
}

quint16 RemoteAccess::port() const noexcept
{
    return m_impl ? m_impl->access.port() : 0;
}

bool RemoteAccess::setPort(quint16 port)
{
    return m_impl && m_impl->access.setPort(port);
}

bool RemoteAccess::remoteInputEnabled() const noexcept
{
    return m_impl && m_impl->access.remoteInputEnabled();
}

bool RemoteAccess::exclusiveClientControlEnabled() const noexcept
{
    return m_impl && QThread::currentThread() == m_impl->ownerThread
        && m_impl->access.exclusiveClientControlEnabled();
}

bool RemoteAccess::setExclusiveClientControlEnabled(bool enabled)
{
    return m_impl && QThread::currentThread() == m_impl->ownerThread
        && m_impl->access.setExclusiveClientControlEnabled(enabled);
}

bool RemoteAccess::setRemoteInputEnabled(bool enabled)
{
    return m_impl && m_impl->access.setRemoteInputEnabled(enabled);
}

RemoteSecurityProfile RemoteAccess::securityProfile() const noexcept
{
    return m_impl ? mapSecurityProfile(m_impl->access.securityProfile()) : RemoteSecurityProfile::Insecure;
}

bool RemoteAccess::setSecurityProfile(RemoteSecurityProfile profile)
{
    return m_impl && m_impl->access.setSecurityProfile(mapSecurityProfile(profile));
}

QString RemoteAccess::securityConfigFile() const
{
    return m_impl ? m_impl->access.securityConfigFile() : QString{};
}

bool RemoteAccess::setSecurityConfigFile(const QString &path)
{
    return m_impl && m_impl->access.setSecurityConfigFile(path);
}

bool RemoteAccess::setInstanceScope(const QString &instanceId, const QString &stateDirectory)
{
    return m_impl && m_impl->access.setInstanceScope(instanceId, stateDirectory);
}

RemoteWatermark RemoteAccess::watermark() const
{
    RemoteWatermark result;
    if (!m_impl)
        return result;
    const detail::WatermarkPolicy policy = m_impl->access.watermarkPolicy().policy;
    result.text = policy.text;
    result.position = mapWatermarkPosition(policy.position);
    result.opacity = policy.opacity;
    result.fontPointSize = policy.fontPointSize;
    result.colorRgb = watermarkColorText(policy.colorRgb);
    return result;
}

bool RemoteAccess::setWatermark(const RemoteWatermark &watermark)
{
    if (!m_impl)
        return false;

    detail::WatermarkPolicyRequest request;
    // Only a genuinely empty text means "disabled". Whitespace-only text is an operator request that fails
    // validation: treating it as disabled here would silently drop a watermark the caller asked for, and start()
    // would then stream an unmarked picture.
    request.enabled = !watermark.text.isEmpty();
    request.text = watermark.text;
    request.position = mapWatermarkPosition(watermark.position);
    request.opacity = watermark.opacity;
    request.fontPointSize = watermark.fontPointSize;
    request.color = watermark.colorRgb;
    if (!m_impl->access.setWatermarkPolicy(request))
        return false;
    // The Runtime keeps the rejected policy visible in the diagnostic report; the product API still answers
    // truthfully that the requested watermark is not renderable.
    return m_impl->access.watermarkPolicy().ok();
}

void RemoteAccess::clearWatermark()
{
    if (m_impl)
        m_impl->access.setWatermarkPolicy(detail::WatermarkPolicyRequest{});
}

bool RemoteAccess::start()
{
    return m_impl && m_impl->access.start();
}

void RemoteAccess::stop() noexcept
{
    if (m_impl)
        m_impl->access.stop();
}

RemoteAccessState RemoteAccess::state() const
{
    return m_impl ? mapState(m_impl->access.state()) : RemoteAccessState::Stopped;
}

std::size_t RemoteAccess::connectedClientCount() const noexcept
{
    return m_impl ? m_impl->access.connectedClientCount() : 0;
}

std::optional<RemoteAccessError> RemoteAccess::lastError() const
{
    if (!m_impl)
        return std::nullopt;
    const std::optional<Runtime::Error> error = m_impl->access.lastError();
    return error ? std::optional<RemoteAccessError>{mapError(*error)} : std::nullopt;
}

RemoteAccessStatus RemoteAccess::status() const
{
    return m_impl ? mapStatus(m_impl->access.statusSnapshot()) : RemoteAccessStatus{};
}

RemoteAccessStatusSubscription RemoteAccess::subscribeStatusChanged(
    std::function<void(const RemoteAccessStatus &)> callback)
{
    if (!m_impl || !callback || QThread::currentThread() != m_impl->ownerThread
        || !QCoreApplication::instance() || !QAbstractEventDispatcher::instance())
        return {};

    auto observer = std::make_shared<RemoteAccessStatusSubscription::Impl>(
        m_impl->observerOwner, [callback = std::move(callback)](const auto &snapshot) { callback(mapStatus(snapshot)); });
    Runtime::RuntimeNotificationHandlers handlers;
    handlers.statusChanged = [weak = std::weak_ptr<RemoteAccessStatusSubscription::Impl>(observer)](
                                 const Runtime::RuntimeStatusNotification &notification) {
        if (const auto state = weak.lock())
            state->enqueue(notification.snapshot, notification.revision);
    };
    observer->token = m_impl->access.subscribeStatusNotifications(std::move(handlers));
    if (!observer->token.isValid())
        return {};
    return RemoteAccessStatusSubscription(std::move(observer));
}

RemoteAccess::ClientSessions RemoteAccess::clientSessions() const
{
    if (!m_impl)
        return {};
    const auto snapshot = m_impl->access.statusSnapshot();
    return {snapshot.anonymousSessionIds, snapshot.sessionRevision, true};
}

bool RemoteAccess::requestDisconnectClient(const QString &anonymousSessionId)
{
    return m_impl && QThread::currentThread() == m_impl->ownerThread
        && m_impl->access.requestDisconnectClient(anonymousSessionId);
}

bool RemoteAccess::requestRevokeClientControl(const QString &anonymousSessionId)
{
    return m_impl && QThread::currentThread() == m_impl->ownerThread
        && m_impl->access.requestRevokeClientControl(anonymousSessionId);
}

bool RemoteAccess::requestGrantClientControl(const QString &anonymousSessionId)
{
    return m_impl && QThread::currentThread() == m_impl->ownerThread
        && m_impl->access.requestGrantClientControl(anonymousSessionId);
}

QString RemoteAccess::clientControlState(const QString &anonymousSessionId) const
{
    if (!m_impl || QThread::currentThread() != m_impl->ownerThread)
        return QStringLiteral("unavailable");
    return m_impl->access.clientControlState(anonymousSessionId);
}

RemoteAccessStatusSubscription RemoteAccess::subscribeClientSessionsChanged(
    std::function<void(const ClientSessions &)> callback)
{
    if (!m_impl || !callback || QThread::currentThread() != m_impl->ownerThread
        || !QCoreApplication::instance() || !QAbstractEventDispatcher::instance())
        return {};
    auto observer = std::make_shared<RemoteAccessStatusSubscription::Impl>(
        m_impl->observerOwner,
        [callback = std::move(callback), last = std::optional<std::uint64_t>{},
         generation = std::optional<std::uint64_t>{}](const auto &snapshot) mutable {
            const bool resync = !last || !generation || *generation != snapshot.sessionGeneration
                || snapshot.sessionRevision != *last + 1;
            last = snapshot.sessionRevision;
            generation = snapshot.sessionGeneration;
            callback(ClientSessions{snapshot.anonymousSessionIds, snapshot.sessionRevision, resync});
        });
    observer->sessionOnly = true;
    Runtime::RuntimeNotificationHandlers handlers;
    handlers.statusChanged = [weak = std::weak_ptr<RemoteAccessStatusSubscription::Impl>(observer)](
                                 const Runtime::RuntimeStatusNotification &notification) {
        if (const auto state = weak.lock())
            state->enqueue(notification.snapshot, notification.revision);
    };
    observer->token = m_impl->access.subscribeStatusNotifications(std::move(handlers));
    if (!observer->token.isValid())
        return {};
    return RemoteAccessStatusSubscription(std::move(observer));
}

QString RemoteAccess::diagnosticReport() const
{
    Runtime::DiagnosticSnapshot snapshot = m_impl ? m_impl->access.diagnosticSnapshot()
                                                   : Runtime::DiagnosticSnapshot{};
    snapshot.integrationRoute = Runtime::IntegrationRoute::Cpp;
    return Runtime::formatDiagnosticReport(snapshot);
}

void RemoteAccess::clearError()
{
    if (m_impl)
        m_impl->access.clearError();
}

}  // namespace HyRemote
