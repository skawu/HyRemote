#include "hyaccessinstance_p.h"

#include "detail/hytargetcomponentprovider_p.h"

#include <QAbstractSocket>  // QHostAddress::protocol() answers in this enum, used by the IPv4-only contract
#include <QBitmap>
#include <QColor>
#include <QCoreApplication>
#include <QCursor>
#include <QGuiApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QPolygon>
#ifdef HYREMOTE_HAS_QUICK_ADAPTER
#  include <QQuickItem>
#  include <QQuickWindow>
#endif
#include <QThread>
#include <QTimer>
#include <QtGlobal>
#include <QObject>
#include <QPointer>
#ifdef HYREMOTE_HAS_WIDGETS_ADAPTER
#  include <QApplication>
#  include <QWidget>
#endif

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include "detail/hycomponentfactories_p.h"
#include "detail/hycursormapping_p.h"
#include "detail/hyguirunreceiver_p.h"
#include "detail/hyhostpaths_p.h"
#include "detail/hylistenerbinding_p.h"
#include "detail/hysecuritydescriptor_p.h"
#include "detail/hywatermarkframedecorator_p.h"
#include "detail/hywatermarkstore_p.h"
#include "detail/hyviewercapturedemand_p.h"
#include "detail/hyperfprobe_p.h"
#include "hyremote/core/session.hpp"

namespace HyRemote::Runtime {
namespace {

// Named scopes are opt-in and lifetime-bound. The marker prevents a directory once
// assigned to an instance from silently becoming another instance's state after restart.
const auto kScopeMarker = QStringLiteral(".hyremote-instance");
QMutex &instanceScopeMutex() { static QMutex mutex; return mutex; }
QSet<QString> &instanceIds() { static QSet<QString> ids; return ids; }
QHash<QString, int> &legacyStateUsers() { static QHash<QString, int> users; return users; }

QString stateIdentity(const QString &path)
{
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    QString identity = canonical.isEmpty() ? QDir::cleanPath(info.absoluteFilePath()) : canonical;
#ifdef Q_OS_WIN
    identity = identity.toCaseFolded();
#endif
    return identity;
}

bool namedStateMarkerExists(const QString &directory)
{
    const QFileInfo marker(QDir(directory).filePath(kScopeMarker));
    return marker.exists() || marker.isSymLink();
}

struct LegacyStateUse
{
    QString identity;
    ~LegacyStateUse()
    {
        if (identity.isEmpty())
            return;
        QMutexLocker guard(&instanceScopeMutex());
        if (--legacyStateUsers()[identity] == 0)
            legacyStateUsers().remove(identity);
    }

    bool acquire(const QString &directory)
    {
        if (directory.isEmpty())
            return true;
        QMutexLocker guard(&instanceScopeMutex());
        if (namedStateMarkerExists(directory))
            return false;
        identity = stateIdentity(directory);
        ++legacyStateUsers()[identity];
        return true;
    }
};

// Legacy state-file operations use the same filesystem lock as named scopes but
// only for the read/write itself: old applications can still run concurrent
// unnamed instances. No directory is created by a read.
std::unique_ptr<QLockFile> lockLegacyStore(const QString &directory)
{
    auto lock = std::make_unique<QLockFile>(
        QDir(directory).filePath(QStringLiteral(".hyremote-instance.lock")));
    lock->setStaleLockTime(0);
    if (!lock->tryLock(0) || namedStateMarkerExists(directory))
        return {};
    return lock;
}

struct InstanceScope
{
    QString id;
    QString directory;
    std::unique_ptr<QLockFile> lock;

    ~InstanceScope()
    {
        if (!id.isEmpty()) {
            QMutexLocker guard(&instanceScopeMutex());
            instanceIds().remove(id);
        }
    }

    bool markerMatches() const
    {
        if (directory.isEmpty())
            return false;
        const QString path = QDir(directory).filePath(kScopeMarker);
        if (QFileInfo(path).isSymLink())
            return false;
        QFile marker(path);
        return marker.open(QIODevice::ReadOnly)
            && marker.read(65) == id.toUtf8() && marker.atEnd();
    }

    bool acquire(const QString &requestedId, const QString &stateDirectory)
    {
        // A portable case-insensitive identity prevents divergent Windows/POSIX
        // instance namespaces. Do not accept paths or unbounded operator input as IDs.
        static const QRegularExpression valid(QStringLiteral("^[a-z0-9][a-z0-9_-]{0,63}\\z"));
        if (!valid.match(requestedId).hasMatch() || stateDirectory.isEmpty()
            || !QDir::isAbsolutePath(stateDirectory))
            return false;
        const QFileInfo info(stateDirectory);
        if (!info.isDir() || !info.isWritable())
            return false;
        const QString canonical = info.canonicalFilePath();
        if (canonical.isEmpty())
            return false;
        QMutexLocker guard(&instanceScopeMutex());
        if (instanceIds().contains(requestedId) || legacyStateUsers().contains(stateIdentity(canonical)))
            return false;
        auto candidate = std::make_unique<QLockFile>(
            QDir(canonical).filePath(QStringLiteral(".hyremote-instance.lock")));
        candidate->setStaleLockTime(0);
        if (!candidate->tryLock(0))
            return false;
        const QString markerPath = QDir(canonical).filePath(kScopeMarker);
        const QFileInfo markerInfo(markerPath);
        if (markerInfo.isSymLink())
            return false;
        directory = canonical;
        // Store only an opaque caller-chosen ID. Existing unowned state must not be
        // implicitly adopted from a legacy instance.
        if (markerInfo.exists()) {
            QFile marker(markerPath);
            if (!marker.open(QIODevice::ReadOnly) || marker.read(65) != requestedId.toUtf8()
                || !marker.atEnd())
                return false;
        } else {
            const QFileInfo watermark(QDir(canonical).filePath(QStringLiteral("watermark.policy")));
            if (watermark.exists() || watermark.isSymLink())
                return false;
            QSaveFile marker(markerPath);
            const QByteArray encoded = requestedId.toUtf8();
            if (!marker.open(QIODevice::WriteOnly) || marker.write(encoded) != encoded.size()
                || !marker.commit())
                return false;
        }
        instanceIds().insert(requestedId);
        id = requestedId;
        lock = std::move(candidate);
        return true;
    }
};

QPolygon polygonFrom(std::initializer_list<QPoint> points)
{
    QPolygon polygon;
    for (const QPoint &point : points)
        polygon << point;
    return polygon;
}

#ifdef HYREMOTE_HAS_QUICK_ADAPTER
QCursor quickCursorUnderPointer(QQuickWindow *window, const QPoint &globalPoint = QPoint())
{
    if (!window)
        return QCursor(Qt::ArrowCursor);
    QQuickItem *item = window->contentItem();
    if (!item)
        return window->cursor();

    const QPoint pointer = globalPoint.isNull() ? QCursor::pos() : globalPoint;
    QPointF point = window->mapFromGlobal(pointer);
    while (QQuickItem *child = item->childAt(point.x(), point.y())) {
        point = child->mapFromItem(item, point);
        item = child;
    }
    return item == window->contentItem() ? window->cursor() : item->cursor();
}
#endif

QPoint cursorShapeHotspot(Qt::CursorShape shape)
{
    switch (shape) {
    case Qt::IBeamCursor:
    case Qt::CrossCursor:
    case Qt::SizeVerCursor:
    case Qt::SizeHorCursor:
    case Qt::SizeBDiagCursor:
    case Qt::SizeFDiagCursor:
    case Qt::SizeAllCursor:
    case Qt::ForbiddenCursor:
    case Qt::WaitCursor:
    case Qt::BusyCursor:
        return QPoint(8, 8);
    case Qt::PointingHandCursor:
    case Qt::OpenHandCursor:
    case Qt::ClosedHandCursor:
        return QPoint(7, 1);
    case Qt::UpArrowCursor:
        return QPoint(8, 1);
    default:
        return QPoint(0, 0);
    }
}

QImage cursorShapeImage(Qt::CursorShape shape)
{
    QImage image(16, 16, QImage::Format_ARGB32);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, false);

    const auto line = [&painter](int x1, int y1, int x2, int y2) {
        painter.setPen(QPen(Qt::black, 3));
        painter.drawLine(x1, y1, x2, y2);
        painter.setPen(QPen(Qt::white, 1));
        painter.drawLine(x1, y1, x2, y2);
    };
    const auto polygon = [&painter](const QPolygon &points) {
        painter.setPen(QPen(Qt::black, 1));
        painter.setBrush(Qt::white);
        painter.drawPolygon(points);
    };

    switch (shape) {
    case Qt::IBeamCursor:
        line(8, 2, 8, 13);
        line(5, 3, 11, 3);
        line(5, 12, 11, 12);
        break;
    case Qt::CrossCursor:
        line(8, 2, 8, 13);
        line(2, 8, 13, 8);
        break;
    case Qt::SizeHorCursor:
        line(2, 8, 13, 8);
        line(2, 8, 5, 5);
        line(2, 8, 5, 11);
        line(13, 8, 10, 5);
        line(13, 8, 10, 11);
        break;
    case Qt::SizeVerCursor:
        line(8, 2, 8, 13);
        line(8, 2, 5, 5);
        line(8, 2, 11, 5);
        line(8, 13, 5, 10);
        line(8, 13, 11, 10);
        break;
    case Qt::SizeFDiagCursor:
        line(3, 12, 12, 3);
        line(3, 12, 3, 8);
        line(3, 12, 7, 12);
        line(12, 3, 8, 3);
        line(12, 3, 12, 7);
        break;
    case Qt::SizeBDiagCursor:
        line(3, 3, 12, 12);
        line(3, 3, 7, 3);
        line(3, 3, 3, 7);
        line(12, 12, 8, 12);
        line(12, 12, 12, 8);
        break;
    case Qt::SizeAllCursor:
        line(8, 2, 8, 13);
        line(2, 8, 13, 8);
        line(8, 2, 5, 5);
        line(8, 2, 11, 5);
        line(8, 13, 5, 10);
        line(8, 13, 11, 10);
        line(2, 8, 5, 5);
        line(2, 8, 5, 11);
        line(13, 8, 10, 5);
        line(13, 8, 10, 11);
        break;
    case Qt::PointingHandCursor:
        polygon(polygonFrom({{7, 1}, {9, 1}, {9, 7}, {12, 7}, {12, 14}, {4, 14}, {4, 7}, {6, 7}}));
        break;
    case Qt::OpenHandCursor:
        polygon(polygonFrom({{4, 7}, {5, 2}, {6, 1}, {7, 2}, {7, 6}, {8, 1}, {9, 1},
                              {9, 6}, {10, 2}, {11, 3}, {11, 7}, {12, 9}, {12, 14}, {4, 14}}));
        break;
    case Qt::ClosedHandCursor:
        polygon(polygonFrom({{5, 5}, {12, 5}, {13, 8}, {13, 13}, {4, 13}, {4, 8}}));
        break;
    case Qt::ForbiddenCursor:
        painter.setPen(QPen(Qt::black, 3));
        painter.drawEllipse(QRect(2, 2, 12, 12));
        painter.setPen(QPen(Qt::white, 1));
        painter.drawEllipse(QRect(2, 2, 12, 12));
        line(4, 12, 12, 4);
        break;
    case Qt::WaitCursor:
    case Qt::BusyCursor:
        polygon(polygonFrom({{4, 2}, {12, 2}, {9, 8}, {12, 14}, {4, 14}, {7, 8}}));
        break;
    case Qt::UpArrowCursor:
        polygon(polygonFrom({{8, 1}, {3, 7}, {6, 7}, {6, 14}, {10, 14}, {10, 7}, {13, 7}}));
        break;
    case Qt::WhatsThisCursor:
        painter.setPen(QPen(Qt::black, 3));
        painter.drawArc(QRect(5, 2, 7, 7), 20 * 16, 250 * 16);
        painter.drawLine(9, 8, 9, 11);
        painter.drawPoint(9, 14);
        painter.setPen(QPen(Qt::white, 1));
        painter.drawArc(QRect(5, 2, 7, 7), 20 * 16, 250 * 16);
        painter.drawLine(9, 8, 9, 11);
        painter.drawPoint(9, 14);
        break;
    case Qt::BlankCursor:
        break;
    default:
        return {};
    }
    return image;
}

AccessState mapState(hyremote::SessionState state)
{
    switch (state) {
    case hyremote::SessionState::Stopped:
        return AccessState::Stopped;
    case hyremote::SessionState::Starting:
        return AccessState::Starting;
    case hyremote::SessionState::Running:
        return AccessState::Running;
    case hyremote::SessionState::Stopping:
        return AccessState::Stopping;
    case hyremote::SessionState::Faulted:
        return AccessState::Faulted;
    }
    return AccessState::Faulted;
}

Error mapError(const hyremote::SessionError &error)
{
    Error result;
    result.message = QString::fromStdString(error.message);
    result.recoverable = error.recoverable;

    switch (error.code) {
    case hyremote::SessionErrorCode::InvalidConfiguration:
    case hyremote::SessionErrorCode::IncompatibleFrameCapabilities:
        result.code = ErrorCode::InvalidConfiguration;
        break;
    case hyremote::SessionErrorCode::CaptureStartFailed:
    case hyremote::SessionErrorCode::TransportStartFailed:
        result.code = ErrorCode::StartFailed;
        break;
    case hyremote::SessionErrorCode::StartCancelled:
        result.code = ErrorCode::Cancelled;
        break;
    case hyremote::SessionErrorCode::TargetLost:
    case hyremote::SessionErrorCode::ComponentFailure:
        result.code = ErrorCode::RuntimeFailure;
        break;
    }

    return result;
}

void decrementConnectedClients(const std::shared_ptr<std::atomic<std::size_t>> &count) noexcept
{
    if (!count)
        return;

    std::size_t current = count->load(std::memory_order_relaxed);
    while (current != 0
           && !count->compare_exchange_weak(current,
                                            current - 1,
                                            std::memory_order_relaxed,
                                            std::memory_order_relaxed)) {
    }
}

// One Shared Runtime demand gate for both no-viewer sleep and exact-RFB idle feedback.
using ViewerCaptureDemand = HyRemote::detail::ViewerCaptureDemand;

// Drains QObject::destroyed notifications independently of Core's callback
// gate. The Core gate stops callbacks into Session; this gate also protects
// the subsequent Runtime observation closure, which captures Impl.
class TargetLossCallbackGate final
{
public:
    void notify(const hyremote::CaptureEventHandler &report)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_closed)
                return;
            ++m_inFlight;
            m_callbackThread = std::this_thread::get_id();
        }

        try {
            const hyremote::CaptureEvent event{
                hyremote::CaptureEventCode::TargetLost,
                "the attached Qt target was destroyed",
                false};
            report(event);
        } catch (...) {
            // Never propagate a Runtime notification exception through a
            // QObject destructor; the completion must always be accounted.
        }

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            --m_inFlight;
            if (m_inFlight == 0) {
                m_callbackThread = {};
                m_drained.notify_all();
            }
        }
    }

    void closeAndDrain() noexcept
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_closed = true;
        // QObject::destroyed is emitted once per target. A notification
        // handler may synchronously call AccessInstance::stop() on this
        // SAME callback stack; waiting for ourselves would deadlock.
        // That callback holds only shared run state after its observer
        // returns. A different thread must still await complete drain.
        if (m_callbackThread == std::this_thread::get_id())
            return;
        m_drained.wait(lock, [this] { return m_inFlight == 0; });
    }

private:
    std::mutex m_mutex;
    std::condition_variable m_drained;
    std::size_t m_inFlight = 0;
    std::thread::id m_callbackThread;
    bool m_closed = false;
};

// Wraps the transport so the shared Runtime keeps the one authoritative client count and observes the
// *result* of every transport event rather than racing the Core for it: the Core handler runs first,
// and only then does the Runtime read and publish what the Session made of the event.
//
// A run-scoped activity token makes a callback that belongs to a run that has already stopped inert:
// once stop() has entered, a late event can neither change the count nor publish a notification into
// the next run. That is what keeps a queued notification from a previous run from ever overwriting a
// newer run's values - the property #259 freezes instead of a per-notification run generation.
class ClientCountingTransport final : public hyremote::Transport
{
public:
    ClientCountingTransport(std::unique_ptr<hyremote::Transport> transport,
                            std::shared_ptr<std::atomic<std::size_t>> connectedClients,
                            std::shared_ptr<std::atomic<bool>> runActive,
                            std::shared_ptr<ViewerCaptureDemand> demand,
                            bool frameQueueObserverOwnsDemand,
                            std::function<void()> onRuntimeObservation)
        : m_transport(std::move(transport))
        , m_connectedClients(std::move(connectedClients))
        , m_runActive(std::move(runActive))
        , m_demand(std::move(demand))
        , m_frameQueueObserverOwnsDemand(frameQueueObserverOwnsDemand)
        , m_onRuntimeObservation(std::move(onRuntimeObservation))
    {
    }

    hyremote::FrameConsumerCapabilities frameCapabilities() const override
    {
        return m_transport->frameCapabilities();
    }

    bool start(hyremote::InputHandler onInput, hyremote::TransportEventHandler onEvent) override
    {
        m_connectedClients->store(0, std::memory_order_relaxed);
        const auto connectedClients = m_connectedClients;
        const auto runActive = m_runActive;
        const auto demand = m_demand;
        const auto observe = m_onRuntimeObservation;
        const bool started = m_transport->start(
            // The input path is observed here rather than on the sink because the Core owns the outcome:
            // an InputSink that throws is caught by Core, counted and reported as a recoverable error
            // inside this call, so once it returns the Runtime can read the truth the Core produced
            // instead of asserting one first. That is what makes a repeated recoverable failure
            // observable again after it was acknowledged.
            [runActive, observe, demand, onInput = std::move(onInput)](const hyremote::InputEvent &event) {
                demand->noteRemoteInput();
                if (onInput)
                    onInput(event);

                if (!runActive->load(std::memory_order_acquire))
                    return;
                if (observe)
                    observe();
            },
            [connectedClients, runActive, demand, observe, onEvent = std::move(onEvent)](
                const hyremote::TransportEvent &event) mutable {
                if (onEvent)
                    onEvent(event);

                if (!runActive->load(std::memory_order_acquire)) {
                    return;
                }

                switch (event.code) {
                case hyremote::TransportEventCode::ClientConnected:
                    connectedClients->fetch_add(1, std::memory_order_relaxed);
                    break;
                case hyremote::TransportEventCode::ClientDisconnected:
                    decrementConnectedClients(connectedClients);
                    break;
                case hyremote::TransportEventCode::AuthenticationRejected:
                case hyremote::TransportEventCode::RecoverableFailure:
                case hyremote::TransportEventCode::FatalFailure:
                    break;
                }

                // Publish the post-Core count into the capture gate; one
                // connected client wakes an otherwise sleeping scheduler.
                demand->setViewerCount(connectedClients->load(std::memory_order_relaxed));
                if (observe)
                    observe();
            });
        if (!started)
            m_connectedClients->store(0, std::memory_order_relaxed);
        return started;
    }

    void stop() noexcept override
    {
        m_transport->stop();
        m_connectedClients->store(0, std::memory_order_relaxed);
        m_demand->setViewerCount(0);
    }

    void enqueueFrame(hyremote::RemoteFrame frame) override
    {
        if (m_frameQueueObserverOwnsDemand) {
            // Built-in RFB publishes the demand edge after the shared frame
            // mailbox accepts this frame but before frameAvailable is posted.
            // Its later idle-release acknowledgement therefore follows the
            // worker's actual raw-pixel drop.
            m_transport->enqueueFrame(std::move(frame));
            return;
        }

        // Custom composition/test transports do not necessarily implement the
        // RFB mailbox callbacks. Preserve their historical wrapper observation.
        const auto geometry = frame.geometry.size;
        const bool usableForServerInit =
            geometry.width > 0 && geometry.height > 0
            && geometry.width <= std::numeric_limits<std::uint16_t>::max()
            && geometry.height <= std::numeric_limits<std::uint16_t>::max();
        m_transport->enqueueFrame(std::move(frame));
        m_demand->frameQueued(usableForServerInit);
    }

private:
    std::unique_ptr<hyremote::Transport> m_transport;
    std::shared_ptr<std::atomic<std::size_t>> m_connectedClients;
    std::shared_ptr<std::atomic<bool>> m_runActive;
    std::shared_ptr<ViewerCaptureDemand> m_demand;
    bool m_frameQueueObserverOwnsDemand = false;
    std::function<void()> m_onRuntimeObservation;
};

// Wraps the capture source for the same reason: target loss and backend failure reach the Core first
// and the Runtime then publishes what the Core made of them. Without this seam the Runtime would have
// to guess the outcome (and could claim Faulted before the Core decided) or poll for it.
class ObservedCaptureSource final : public hyremote::CaptureSource
{
public:
    ObservedCaptureSource(std::unique_ptr<hyremote::CaptureSource> source,
                          QObject *target,
                          std::shared_ptr<std::atomic<bool>> runActive,
                          std::shared_ptr<ViewerCaptureDemand> demand,
                          std::function<void()> onRuntimeObservation)
        : m_source(std::move(source))
        , m_target(target)
        , m_runActive(std::move(runActive))
        , m_demand(std::move(demand))
        , m_onRuntimeObservation(std::move(onRuntimeObservation))
    {
    }

    hyremote::CaptureCapabilities capabilities() const override
    {
        return m_source->capabilities();
    }

    bool start(hyremote::FrameReadyHandler onFrame, hyremote::CaptureEventHandler onEvent) override
    {
        {
            std::lock_guard<std::mutex> lock(m_idleReleaseMutex);
            m_idleReleaseStopping = false;
        }
        const auto runActive = m_runActive;
        const auto observe = m_onRuntimeObservation;
        // Both QObject::destroyed and a previously queued widget/Quick capture
        // request may discover the same target loss. Count the first fatal
        // TargetLost event once per Runtime run, regardless of which producer
        // wins. Other backend failures are independent occurrences.
        const auto targetLossReported = std::make_shared<std::atomic<bool>>(false);
        const auto reportEvent =
            [runActive, observe, targetLossReported,
             onEvent = std::move(onEvent)](const hyremote::CaptureEvent &event) {
                if (event.code == hyremote::CaptureEventCode::TargetLost
                    && targetLossReported->exchange(true, std::memory_order_acq_rel)) {
                    return;
                }
                if (onEvent)
                    onEvent(event);

                if (!runActive->load(std::memory_order_acquire))
                    return;
                if (observe)
                    observe();
            };
        // Wrap the actual source completion so Qt's own grab-induced
        // QQuickWindow::afterAnimating signals cannot create an endless
        // feedback loop in a static scene. One logical request is retired
        // exactly once by the source's existing lifetime contract.
        auto captureCompleted = [demand = m_demand,
                                 onFrame = std::move(onFrame)](
                                    hyremote::RemoteFrame frame) mutable {
            HYREMOTE_P1_TRACE_FRAME(SourceCompleted, frame, 0);
#if defined(HYREMOTE_EXPERIMENTAL_QUICK_ACTIVITY_WAKE)
            demand->noteCaptureCompleted();
#else
            Q_UNUSED(demand);
#endif
            if (onFrame)
                onFrame(std::move(frame));
        };
        const bool started = m_source->start(std::move(captureCompleted), reportEvent);
        if (!started)
            return false;
        m_demand->start();
#if defined(HYREMOTE_EXPERIMENTAL_QUICK_ACTIVITY_WAKE)
        // Public, cross-Qt5/Qt6 signal: emitted on the GUI thread before
        // scenegraph sync. NOT damage or proof of visual pixel change.
        // Own grabs also cause this signal, hence noteCaptureStarted /
        // noteCaptureCompleted suppress self-induced capture loops.
        if (auto *quick = qobject_cast<QQuickWindow *>(m_target.data())) {
            // One binary can run A1/B/A2 without recompiling Runtime, Qt,
            // or the fixture. Compilation only grants experimental capability;
            // the public-Qt product behavior remains OFF unless opt-in=1.
            const bool enableActivityWake =
                qEnvironmentVariableIntValue("HYREMOTE_QUICK_ACTIVITY_WAKE") == 1;
            qInfo().noquote() << (enableActivityWake
                ? "HYREMOTE_QUICK_ACTIVITY_WAKE=ON"
                : "HYREMOTE_QUICK_ACTIVITY_WAKE=OFF");
            if (enableActivityWake) {
                const std::weak_ptr<ViewerCaptureDemand> weak(m_demand);
                m_quickActivityConnection = QObject::connect(
                    quick, &QQuickWindow::afterAnimating, &m_targetEventReceiver,
                    [weak] {
                        if (auto demand = weak.lock()) {
                            // The scenegraph signal is not true content
                            // damage. Label each ignored event so performance
                            // reports can distinguish idle wakeups from render
                            // activity generated by our own grabToImage().
                            switch (demand->noteQtRenderActivity()) {
                            case ViewerCaptureDemand::ActivityResult::ReleasedStaticWait:
                                HYREMOTE_P1_TRACE_HINT(QtActivityHint);
                                break;
                            case ViewerCaptureDemand::ActivityResult::CaptureInFlight:
                                HYREMOTE_P1_TRACE_HINT(QtActivityIgnoredInFlight);
                                break;
                            case ViewerCaptureDemand::ActivityResult::DeliveryBackpressure:
                                HYREMOTE_P1_TRACE_HINT(QtActivityIgnoredBackpressure);
                                break;
                            case ViewerCaptureDemand::ActivityResult::AlreadyActive:
                                HYREMOTE_P1_TRACE_HINT(QtActivityIgnoredAlreadyActive);
                                break;
                            case ViewerCaptureDemand::ActivityResult::NoViewer:
                                HYREMOTE_P1_TRACE_HINT(QtActivityIgnoredNoViewer);
                                break;
                            case ViewerCaptureDemand::ActivityResult::Stopped:
                                HYREMOTE_P1_TRACE_HINT(QtActivityIgnoredStopped);
                                break;
                            }
                        }
                    }, Qt::DirectConnection);
            }
        }
#endif

        // Target adapters normally detect TargetLost while requestFrame runs.
        // The zero-viewer demand gate intentionally stops those requests, so
        // preserve fault/lifecycle notifications independently via QObject.
        // The QObject context was created on AccessInstance's composition
        // thread. A destroyed signal originating on another thread is queued
        // to this context instead of invoking the raw Impl observer from the
        // foreign QObject destructor. Normal same-thread target loss remains
        // synchronous, including the reentrant stop() path.
        //
        // A queued delivery left behind after stop is rejected by the gate;
        // destruction of the context also drops any undelivered Qt events.
        if (QObject *target = m_target.data()) {
            const auto gate = std::make_shared<TargetLossCallbackGate>();
            m_targetLossGate = gate;
            m_targetDestroyedConnection = QObject::connect(
                target, &QObject::destroyed, &m_targetEventReceiver,
                [gate, reportEvent](QObject *) { gate->notify(reportEvent); },
                Qt::AutoConnection);
        }
        return true;
    }

    void stop() noexcept override
    {
        // Core calls CaptureSource::stop() before joining its scheduler. Wake
        // the scheduler here even if no viewer ever connected.
        // QObject::disconnect cannot wait for a signal already running on
        // another thread. Drain the entire event + Runtime notification before
        // releasing the per-run Impl captured by its reportEvent closure.
        if (m_targetLossGate)
            m_targetLossGate->closeAndDrain();
        QObject::disconnect(m_targetDestroyedConnection);
#if defined(HYREMOTE_EXPERIMENTAL_QUICK_ACTIVITY_WAKE)
        QObject::disconnect(m_quickActivityConnection);
        m_quickActivityConnection = {};
#endif
        m_demand->stop();
        // Core stops the source before joining the scheduler. An already
        // admitted zero-viewer IdleRelease may therefore still be running on
        // that thread. Close this admission before stopping a backend whose
        // idle buffer/GPU storage is being released; never hold the mutex
        // while invoking the backend, its callbacks or its stop().
        {
            std::unique_lock<std::mutex> lock(m_idleReleaseMutex);
            m_idleReleaseStopping = true;
            m_idleReleaseDrained.wait(lock, [this] { return m_idleReleasesInFlight == 0; });
        }
        m_source->stop();
    }

    bool requestFrame(const hyremote::CaptureRequest &request) override
    {
        // #790: the Shared Runtime owns the one zero-viewer signal and delivers
        // it on this capture-scheduler thread before asking for pixels. Every
        // technology behind CaptureSource shares this contract, so a backend
        // never needs its own idle timer, platform check or viewer counter.
        for (;;) {
            const auto wait = m_demand->waitForCapture();
            if (wait == ViewerCaptureDemand::WaitResult::Stopped)
                return false;
            if (wait == ViewerCaptureDemand::WaitResult::Capture)
                break;
            // Preserve the ordered acknowledgement, but do not invoke an
            // unqualified process-wide allocator trim in the release build.
            if (wait == ViewerCaptureDemand::WaitResult::IdleTrim)
                continue;
            {
                std::lock_guard<std::mutex> lock(m_idleReleaseMutex);
                if (m_idleReleaseStopping)
                    return false;
                ++m_idleReleasesInFlight;
            }
            // CaptureSource's idle hook is noexcept and must not wait on a
            // GPU fence, Qt render or worker join. Stop may wait only for
            // this already-entered hook to return, not for any capture frame.
            m_source->releaseIdleResources();
            {
                std::lock_guard<std::mutex> lock(m_idleReleaseMutex);
                --m_idleReleasesInFlight;
            }
            m_idleReleaseDrained.notify_all();
        }
        HYREMOTE_P1_TRACE_REQUEST(CaptureRequest, request);
#if defined(HYREMOTE_EXPERIMENTAL_QUICK_ACTIVITY_WAKE)
        m_demand->noteCaptureStarted();
        bool accepted = false;
        try {
            accepted = m_source->requestFrame(request);
        } catch (...) {
            m_demand->noteCaptureCompleted();
            throw;
        }
        if (!accepted)
            m_demand->noteCaptureCompleted();
        return accepted;
#else
        return m_source->requestFrame(request);
#endif
    }

private:
    std::mutex m_idleReleaseMutex;
    std::condition_variable m_idleReleaseDrained;
    std::size_t m_idleReleasesInFlight = 0;
    bool m_idleReleaseStopping = false;
    std::unique_ptr<hyremote::CaptureSource> m_source;
    QPointer<QObject> m_target;
    // Owned by the capture wrapper, created on the AccessInstance lifecycle
    // thread and never moved to the source/transport worker threads.
    QObject m_targetEventReceiver;
    QMetaObject::Connection m_targetDestroyedConnection;
#if defined(HYREMOTE_EXPERIMENTAL_QUICK_ACTIVITY_WAKE)
    QMetaObject::Connection m_quickActivityConnection;
#endif
    std::shared_ptr<TargetLossCallbackGate> m_targetLossGate;
    std::shared_ptr<std::atomic<bool>> m_runActive;
    std::shared_ptr<ViewerCaptureDemand> m_demand;
    std::function<void()> m_onRuntimeObservation;
};

}  // namespace

// #174: the interface watcher. Qt has no portable per-interface address-change signal, so a low-frequency poll is
// the reliable mechanism available - it is not a network manager, it does no discovery, and it is never a public API.
// It exists only while an interface binding is active, and the function it calls is the same one the tests call
// directly.
class InterfaceWatcher : public QObject
{
public:
    explicit InterfaceWatcher(std::function<void()> onTick)
        : m_onTick(std::move(onTick))
    {
        m_timer.setInterval(2000);
        QObject::connect(&m_timer, &QTimer::timeout, this, [this] { m_onTick(); });
    }

    void start() { m_timer.start(); }
    void stop() { m_timer.stop(); }

private:
    QTimer m_timer;
    std::function<void()> m_onTick;
};

struct HyControlOwnerOperation
{
    explicit HyControlOwnerOperation(bool &active) noexcept : flag(active) { flag = true; }
    ~HyControlOwnerOperation() { flag = false; }
    bool &flag;
};

struct AccessInstance::Impl
{
    struct SessionErrorRevision
    {
        std::uint64_t inputPostFailures = 0;
    };

    QPointer<QObject> target;
    // 0.0.0.0 is the product default: a first run is reachable on the host's IPv4 interfaces without the user
    // having to find an address first. This is deliberate product behaviour, not accidental widening (#174), and
    // the shipped security state is what tells the user how much to trust that reachability.
    QHostAddress listenAddress = QHostAddress::AnyIPv4;
    quint16 port = static_cast<quint16>(HYREMOTE_DEFAULT_PORT);
    bool remoteInputEnabled = false;
    bool exclusiveClientControlEnabled = false;
    SecurityProfile securityProfile = SecurityProfile::Insecure;
    QString securityConfigFile;
    std::unique_ptr<InstanceScope> instanceScope;
    std::unique_ptr<LegacyStateUse> legacyStateUse;
    bool scopeSelectionRejected = false;

    detail::HostPaths hostPaths() const
    {
        auto paths = detail::resolveHostPaths(securityConfigFile,
            instanceScope ? instanceScope->directory : QString(), QString(), !instanceScope && !scopeSelectionRejected);
        if (scopeSelectionRejected || (instanceScope && (!instanceScope->markerMatches() || !paths.stateDir.isSet() || !paths.configFile.ok()))) {
            paths.stateDir = {};
            paths.stateDir.error = QStringLiteral("the named instance state scope is unavailable");
        } else if (instanceScope && paths.configFile.isSet()
                   && (QFileInfo(paths.configFile.value).isSymLink() || QFileInfo(paths.configFile.value).canonicalPath() != instanceScope->directory)) {
            paths.configFile = {};
            paths.configFile.error = QStringLiteral("the named instance requires its own configuration descriptor");
            paths.stateDir = {};
            paths.stateDir.error = QStringLiteral("the named instance configuration scope is unavailable");
        } else if (paths.stateDir.isSet()) {
            const QFileInfo marker(QDir(paths.stateDir.value).filePath(kScopeMarker));
            const QFileInfo watermark(QDir(paths.stateDir.value).filePath(QStringLiteral("watermark.policy")));
            if ((!instanceScope && (marker.exists() || marker.isSymLink()))
                || (instanceScope && watermark.isSymLink())) {
                paths.stateDir = {};
                paths.stateDir.error = QStringLiteral("the selected state belongs to an isolated instance or uses an unsafe policy link");
            }
        }
        return paths;
    }

    // #589: resolved once per accepted configuration, so start() and the diagnostic report cannot disagree about
    // what the operator asked for.
    detail::WatermarkPolicyResult watermark;
    // #591: whether this process selected the policy itself. A persisted policy from an earlier run is applied only
    // when the answer here is still "no".
    bool watermarkExplicit = false;
    // #591/#793: a restored policy belongs to the resolved watermark store, not permanently to this
    // AccessInstance. Changing a config descriptor may select a different config-relative state directory.
    bool watermarkRestored = false;
    QString watermarkRestoredStorePath;
    // #174 interface identity. Empty means the address decides the mode.
    QString listenInterface;
    std::unique_ptr<hyremote::Session> session;
    bool staticControlSelected = false;
    bool linkedControlSelected = false;
    bool staticControlRejecting = false;
    bool staticControlOperation = false;
    std::unique_ptr<detail::HyControlAssembly> staticControl;
    std::shared_ptr<hyremote::InputSink> inputSink;
    // Retires the run's cursor receiver on its own thread at stop() and at Qt
    // quit; the cursor provider only keeps a weak guard to it.
    detail::GuiRunReceiver cursorReceiverStop;
    std::optional<Error> error;
    std::optional<hyremote::SessionError> acknowledgedRecoverableError;
    SessionErrorRevision acknowledgedRecoverableRevision;
    std::shared_ptr<std::atomic<std::size_t>> connectedClients =
        std::make_shared<std::atomic<std::size_t>>(0);

    // #259 private notification seam. `transitionState` is the only state this class projects on its
    // own, and only while a lifecycle call is in flight: Core performs its own Starting/Stopping window
    // synchronously inside start()/stop(), so an observer would otherwise never see those two states.
    // Every other state is read from the Core Session, so no second state machine exists here.
    RuntimeNotificationSink notifications;
    mutable std::mutex clientSessionsMutex;
    QStringList clientSessions;
    std::shared_ptr<detail::RfbClientDisconnectRequests> clientDisconnectRequests;
    std::uint64_t clientSessionRevision = 0;
    std::uint64_t clientSessionGeneration = 0;
    void clearClientSessions()
    {
        const std::lock_guard<std::mutex> lock(clientSessionsMutex);
        // A teardown/recomposition retires the previous run even when its last
        // membership happened to be empty. Its queued observations are obsolete.
        ++clientSessionGeneration;
        if (!clientSessions.isEmpty()) {
            clientSessionRevision += static_cast<std::uint64_t>(clientSessions.size());
            clientSessions.clear();
        }
    }
    std::optional<AccessState> transitionState;
    std::shared_ptr<std::atomic<bool>> runActive;
    std::uint64_t lastFailureRevision = 0;

    // ---------------------------------------------------------------- #174 binding lifecycle
    //
    // `desiredActive` is the user's intent to be reachable, and it outlives any single listener: when the selected
    // interface loses its address the Session is gone but the intent is not, and only stop() clears it. That is what
    // keeps the configuration immutable while an interface listener is waiting to come back, so a recovery can never
    // race an edit the user made in the meantime. `effectiveAddress` is where the current Session actually listens -
    // an observation, never a setting; the configured identity stays `listenInterface`.
    bool desiredActive = false;
    // The status notification seam also observes the bound address on adapter threads.
    mutable std::mutex effectiveAddressMutex;
    std::optional<QHostAddress> effectiveAddress;

    std::optional<QHostAddress> boundAddress() const
    {
        const std::lock_guard<std::mutex> lock(effectiveAddressMutex);
        return effectiveAddress;
    }

    void setBoundAddress(std::optional<QHostAddress> address)
    {
        const std::lock_guard<std::mutex> lock(effectiveAddressMutex);
        effectiveAddress = std::move(address);
    }
    // The transport security derived from configuration. It is kept only so the rebind path composes exactly what
    // the current run composed: while desiredActive is true the configuration cannot change, so it cannot go stale.
    std::optional<detail::RfbSecurityConfig> activeTransportSecurity;
    std::unique_ptr<InterfaceWatcher> watcher;
#if defined(HYREMOTE_ENABLE_CPU_PROBE) && HYREMOTE_ENABLE_CPU_PROBE
    // Diagnostic-only reporter joins before this AccessInstance's DLL code
    // can unload, including when a host runs without any connected Viewer.
    detail::p1perf::Reporter p1CpuReporter;
#endif

    // The single composition path (#174). The initial start, a rebind after the interface moved and a recovery all
    // come through here, so there is exactly one place that builds a Session and one that tears the previous one
    // down - never two ways to build a listener, and never a weaker one for the recovery path.
    bool composeAndStart(const QHostAddress &address, const detail::RfbSecurityConfig &security);
    // A -> B for the same configured identity.
    bool rebindTo(const QHostAddress &address);
    // The reconciliation the watcher and the tests share.
    void reconcileBinding();
    void startInterfaceWatcher();
    void stopInterfaceWatcher();

    ~Impl() { shutdownRuntime(); }

    bool isConfigurable() const
    {
        // #174: the Session is no longer the whole truth. After an interface loses its address the Session is gone,
        // yet the user has still not stopped and a watcher is waiting to bring the listener back - so accepting a
        // configuration change here would race the recovery that is about to happen. Only stop() ends the intent.
        if (desiredActive || staticControlRejecting || staticControlOperation ||
            (staticControl && staticControl->active()))
            return false;
        return !session || session->state() == hyremote::SessionState::Stopped;
    }

    // #793: Resolve again only if an *implicitly restored* store selection changed while configurable.
    // This is intentionally the same resolved path used by persistence. An explicit operator request always
    // wins; a Running session never swaps its effective watermark because the ambient environment changed.
    void restoreWatermarkForSelectedStore()
    {
        if (watermarkExplicit)
            return;
        const detail::HostPaths paths = hostPaths();
        const QString storePath = detail::watermarkStorePath(paths);
        // #812: empty storePath can mean either an unusable selected state directory
        // (must fail closed) or no selected state path after an unrelated rejected
        // security descriptor (no implicit watermark to restore). Do not cache those
        // distinct states under the same empty path while configuration is editable.
        if (watermarkRestored && (!isConfigurable()
                                  || (!storePath.isEmpty() && watermarkRestoredStorePath == storePath)))
            return;

        watermarkRestored = true;
        watermarkRestoredStorePath = storePath;
        watermark = detail::WatermarkPolicyResult{}; // old directory's mark/error may not leak to the new one
        // #812: an unusable *selected state directory* may conceal a previously saved
        // watermark and must fail closed. An unrelated invalid security descriptor leaves
        // no selected state directory at all, so do not turn default-OFF into an invented
        // corrupt watermark; that security capability validates its own descriptor.
        if (storePath.isEmpty()) {
            if (!paths.stateDir.ok()) {
                watermark.error = QStringLiteral("the selected state directory cannot restore a stored watermark "
                                                 "policy; check its path and permissions");
            }
            return;
        }
        QString storeError;
        std::unique_ptr<QLockFile> legacyLock;
        if (!instanceScope) {
            // Do not open a path observed absent: a named claimant could create
            // a marker and policy between the existence check and an unlocked read.
            if (!QFileInfo(storePath).exists())
                return;
            legacyLock = lockLegacyStore(paths.stateDir.value);
            if (!legacyLock) {
                watermarkRestored = false; // a transient external lock must be retryable while stopped
                watermark.error = QStringLiteral("the selected state directory is reserved or unavailable");
                return;
            }
        }
        const auto stored = detail::loadWatermarkRequest(paths, &storeError);
        if (stored) {
            watermark = detail::resolveWatermarkPolicy(*stored);
        } else if (!storeError.isEmpty()) {
            // Keep diagnostics redacted: never report the operator's watermark text.
            watermark.error
                = QStringLiteral("the stored watermark policy was not applied: %1").arg(storeError);
        }
    }

    void setError(ErrorCode code, QString message, bool recoverable = false)
    {
        error = Error{code, std::move(message), recoverable};
    }

    SessionErrorRevision currentSessionErrorRevision() const
    {
        if (!session)
            return {};
        const hyremote::SessionStats stats = session->stats();
        return SessionErrorRevision{stats.inputPostFailures};
    }

    bool isAcknowledgedRecoverableError(const hyremote::SessionError &candidate) const
    {
        if (!candidate.recoverable || !acknowledgedRecoverableError || !session)
            return false;

        const hyremote::SessionError &acknowledged = *acknowledgedRecoverableError;
        if (acknowledged.code != candidate.code || acknowledged.message != candidate.message
            || acknowledged.recoverable != candidate.recoverable) {
            return false;
        }

        const SessionErrorRevision current = currentSessionErrorRevision();
        return current.inputPostFailures == acknowledgedRecoverableRevision.inputPostFailures;
    }

    void resetErrorAcknowledgement() noexcept
    {
        acknowledgedRecoverableError.reset();
        acknowledgedRecoverableRevision = {};
    }

    void acknowledgeCurrentRecoverableError()
    {
        resetErrorAcknowledgement();
        if (!session)
            return;

        const std::optional<hyremote::SessionError> coreError = session->lastError();
        if (!coreError || !coreError->recoverable)
            return;

        acknowledgedRecoverableError = *coreError;
        acknowledgedRecoverableRevision = currentSessionErrorRevision();
    }

    void shutdownRuntime() noexcept
    {
        // The run stops being active before anything is torn down, so a callback that belongs to this
        // run can no longer change the client count or publish a notification - including the last
        // one, which the caller publishes itself after the teardown.
        if (runActive)
            runActive->store(false, std::memory_order_release);

        clientDisconnectRequests.reset();
        clearClientSessions();
        if (!session) {
            inputSink.reset();
            cursorReceiverStop.request();
            return;
        }

        // Session becomes quiescent before the target input sink discards pending work and balances
        // already-delivered held state. This lifecycle ordering is shared by every integration frontend.
        session->stop();
        if (inputSink)
            inputSink->shutdown();
        // The run-owned GUI receiver exists only for the run; its queued cursor
        // refresh is cancelled on the target thread before the Session is
        // released. Qt's quit hook already did this when the application quit
        // directly, so this cannot post to a stopped dispatcher.
        cursorReceiverStop.request();
        session.reset();
        inputSink.reset();
        resetErrorAcknowledgement();
    }

    // ---------------------------------------------------------------- #259 publication of the truth
    //
    // Every notification is a snapshot of the Runtime truth, taken after the Core has already handled
    // whatever caused it. That is what makes a stale event harmless: a callback belonging to a previous
    // run either is inert (its activity token was cleared) or publishes the *current* truth, and the
    // sink drops a value the consumers already hold. A queued notification can therefore never
    // overwrite a newer run's values, which is the property the preflight froze as "stale generation
    // rejected".

    AccessState projectedState() const
    {
        if (transitionState)
            return *transitionState;
        if (!session) {
            // No Session, but the user still asked to be reachable: there is simply no usable address for the
            // interface right now. Anything non-recoverable still arrives as Faulted from the Session itself, so
            // that state keeps meaning what it always meant.
            return desiredActive ? AccessState::Unavailable : AccessState::Stopped;
        }
        return mapState(session->state());
    }

    std::optional<Error> effectiveError() const
    {
        if (session) {
            if (const std::optional<hyremote::SessionError> coreError = session->lastError()) {
                if (!isAcknowledgedRecoverableError(*coreError))
                    return mapError(*coreError);
            }
        }
        return error;
    }

    // Moves only when the Session actually produced a failure, so a second real occurrence of the same
    // recoverable error is still delivered after the first one was acknowledged (see publishSnapshot).
    std::uint64_t failureRevision() const
    {
        if (!session)
            return 0;
        const hyremote::SessionStats stats = session->stats();
        return stats.inputPostFailures + stats.captureEventsNonRecoverable + stats.transportEventsFatal;
    }

    RuntimeStatusSnapshot statusSnapshot() const
    {
        RuntimeStatusSnapshot result;
        result.state = projectedState();
        result.connectedClientCount = connectedClients->load(std::memory_order_relaxed);
        {
            const std::lock_guard<std::mutex> lock(clientSessionsMutex);
            result.anonymousSessionIds = clientSessions;
            result.sessionRevision = clientSessionRevision;
            result.sessionGeneration = clientSessionGeneration;
        }
        result.lastError = effectiveError();
        if (result.state == AccessState::Running) {
            result.effectiveListenAddress = boundAddress();
            if (result.effectiveListenAddress)
                result.effectivePort = port;
        }
        return result;
    }

    void publishSnapshot(bool fromAdapter = false)
    {
        const std::uint64_t revision = failureRevision();
        const bool newErrorOccurrence = revision != lastFailureRevision;
        lastFailureRevision = revision;

        if (const auto revision = notifications.reserveStatusRevision())
            notifications.publishStatus(RuntimeStatusNotification{statusSnapshot(), revision});
        // Order: client count, error, state. An observer that receives a state already holds the value
        // that explains it, which is the ordering #259 freezes (a Faulted/Stopped notification arrives
        // with a meaningful lastError).
        notifications.publishConnectedClientCount(connectedClients->load(std::memory_order_relaxed), fromAdapter);
        notifications.publishError(effectiveError(), newErrorOccurrence, fromAdapter);
        notifications.publishState(projectedState(), fromAdapter);
    }

    void publishSnapshotNoexcept(bool fromAdapter = false) noexcept
    {
        try {
            publishSnapshot(fromAdapter);
        } catch (...) {
            // Publishing is diagnostics; it must never break a lifecycle transition or a teardown.
        }
    }
};

AccessInstance::AccessInstance(QObject *target)
    : m_impl(std::make_unique<Impl>())
{
    m_impl->target = target;
}

AccessInstance::~AccessInstance()
{
#if defined(HYREMOTE_LINKED_CONTROL_ABI)
    detachLinkedControlForDestruction();
#endif
    stop();
}

AccessInstance::AccessInstance(AccessInstance &&) noexcept = default;
AccessInstance &AccessInstance::operator=(AccessInstance &&) noexcept = default;

QObject *AccessInstance::target() const noexcept
{
    return m_impl ? m_impl->target.data() : nullptr;
}

bool AccessInstance::setTarget(QObject *target)
{
    if (!m_impl || !m_impl->isConfigurable())
        return false;
    m_impl->target = target;
    return true;
}

QHostAddress AccessInstance::listenAddress() const
{
    return m_impl ? m_impl->listenAddress : QHostAddress{};
}

bool AccessInstance::setListenAddress(const QHostAddress &address)
{
    if (!m_impl || !m_impl->isConfigurable())
        return false;
    // The listener contract is IPv4 (#174): the wildcard, one explicit local IPv4, or an interface. Anything else
    // is refused here, at the one place every frontend goes through, rather than being rediscovered per frontend.
    if (address.isNull() || address.protocol() != QAbstractSocket::IPv4Protocol) {
        m_impl->setError(ErrorCode::InvalidConfiguration,
                         address.isNull()
                             ? QStringLiteral("listen address must not be null")
                             : QStringLiteral("listen address must be an IPv4 address"));
        m_impl->publishSnapshotNoexcept();
        return false;
    }

    m_impl->listenAddress = address;
    // Setting an address is a statement about the address, so it replaces any interface selection: the two
    // outrank each other in no other way, and silently keeping both would make the mode ambiguous.
    m_impl->listenInterface.clear();
    return true;
}

QString AccessInstance::listenInterface() const
{
    return m_impl ? m_impl->listenInterface : QString{};
}

bool AccessInstance::setListenInterface(const QString &identity)
{
    if (!m_impl || !m_impl->isConfigurable())
        return false;
    if (identity.isEmpty()) {
        m_impl->setError(ErrorCode::InvalidConfiguration,
                         QStringLiteral("listen interface must not be empty; set an address to use the address modes"));
        m_impl->publishSnapshotNoexcept();
        return false;
    }

    // The identity is recorded as configuration. It is deliberately not resolved here: the current address is an
    // observation, not a setting, and the whole point of interface mode is that it may change while the
    // configuration does not (#174).
    m_impl->listenInterface = identity;
    return true;
}

quint16 AccessInstance::port() const noexcept
{
    return m_impl ? m_impl->port : 0;
}

bool AccessInstance::setPort(quint16 port)
{
    if (!m_impl || !m_impl->isConfigurable())
        return false;
    if (port == 0) {
        // A version-neutral, factual statement: the rejected value, the accepted range and nothing about a release
        // label. A retired planning label has no place in a user-visible product error.
        m_impl->setError(ErrorCode::InvalidConfiguration,
                         QStringLiteral("port 0 is invalid: a configured listener port must be between 1 and 65535"));
        m_impl->publishSnapshotNoexcept();
        return false;
    }

    m_impl->port = port;
    return true;
}

bool AccessInstance::remoteInputEnabled() const noexcept
{
    return m_impl && m_impl->remoteInputEnabled;
}

bool AccessInstance::setRemoteInputEnabled(bool enabled)
{
    if (!m_impl || !m_impl->isConfigurable())
        return false;
    m_impl->remoteInputEnabled = enabled;
    return true;
}

bool AccessInstance::exclusiveClientControlEnabled() const noexcept
{
    return m_impl && m_impl->exclusiveClientControlEnabled;
}

bool AccessInstance::setExclusiveClientControlEnabled(bool enabled)
{
    if (!m_impl || !m_impl->isConfigurable())
        return false;
    m_impl->exclusiveClientControlEnabled = enabled;
    return true;
}

SecurityProfile AccessInstance::securityProfile() const noexcept
{
    return m_impl ? m_impl->securityProfile : SecurityProfile::Insecure;
}

bool AccessInstance::setSecurityProfile(SecurityProfile profile)
{
    if (!m_impl || !m_impl->isConfigurable())
        return false;
    m_impl->securityProfile = profile;
    return true;
}

QString AccessInstance::securityConfigFile() const
{
    return m_impl ? m_impl->securityConfigFile : QString{};
}

bool AccessInstance::setSecurityConfigFile(const QString &path)
{
    if (!m_impl || !m_impl->isConfigurable())
        return false;
    m_impl->securityConfigFile = path;
    return true;
}

bool AccessInstance::setInstanceScope(const QString &instanceId, const QString &stateDirectory)
{
    if (!m_impl || !m_impl->isConfigurable())
        return false;
    if (m_impl->instanceScope) {
        // Never replace a scope in place (configuration and cached policies belong to it).
        const bool same = m_impl->instanceScope->id == instanceId
            && m_impl->instanceScope->directory == QFileInfo(stateDirectory).canonicalFilePath();
        m_impl->scopeSelectionRejected = !same;
        return same;
    }
    auto scope = std::make_unique<InstanceScope>();
    m_impl->scopeSelectionRejected = !scope->acquire(instanceId, stateDirectory);
    if (m_impl->scopeSelectionRejected)
        return false;
    m_impl->instanceScope = std::move(scope);
    m_impl->watermark = {};
    m_impl->watermarkExplicit = false;
    m_impl->watermarkRestored = false;
    m_impl->watermarkRestoredStorePath.clear();
    return true;
}

detail::WatermarkPolicyResult AccessInstance::watermarkPolicy() const
{
    if (!m_impl)
        return detail::WatermarkPolicyResult{};

    // A pre-start read must reflect the currently selected state store, even after the caller
    // changes its security descriptor. Explicit requests and an active run are never overridden.
    m_impl->restoreWatermarkForSelectedStore();
    return m_impl->watermark;
}

bool AccessInstance::setWatermarkPolicy(const detail::WatermarkPolicyRequest &request)
{
    if (!m_impl || !m_impl->isConfigurable())
        return false;
    m_impl->watermark = detail::resolveWatermarkPolicy(request);
    m_impl->watermarkExplicit = true;

    // #591: persistence happens at start(), not here. The state directory is derived from the configuration selection,
    // and a caller may set the descriptor path after selecting a policy; writing now would store into the platform
    // default and never restore. Nothing is written for a request the resolver refused either - a partially resolved
    // policy would come back on the next launch as a watermark the operator never asked for.
    return true;
}

bool AccessInstance::watermarkRenderingAvailable() noexcept
{
#if HYREMOTE_HAS_WATERMARK_RENDERING
    return true;
#else
    return false;
#endif
}

#if defined(HYREMOTE_LINKED_CONTROL_ABI)
int AccessInstance::registerLinkedControl(HyQuery query, std::size_t bytes,
                                          std::uint64_t abi, bool exactConsumerKit)
{
    if (!m_impl || m_impl->transitionState || !m_impl->isConfigurable() ||
        m_impl->session || m_impl->staticControlSelected)
        return HY_RESULT_BAD_STATE;
    // Retain even a rejected explicit selection: ordinary start must not
    // interpret failed registration as permission to open default RFB.
    HyControlOwnerOperation operation(m_impl->staticControlOperation);
    m_impl->staticControlSelected = true;
    m_impl->linkedControlSelected = true;
    // A previously settled private candidate is not the new linked
    // descriptor. In particular a rejected Kit cannot reuse it.
    m_impl->staticControl.reset();
    if (!exactConsumerKit)
        return HY_RESULT_ABI_MISMATCH;
    try {
        m_impl->staticControl = std::make_unique<detail::HyControlAssembly>();
    } catch (const std::bad_alloc &) {
        return HY_RESULT_RESOURCE_LIMIT;
    }
    return m_impl->staticControl->registerLinked(query, bytes, abi);
}
int AccessInstance::beginLinkedControl()
{
    if (!m_impl || !m_impl->linkedControlSelected || !m_impl->staticControl)
        return HY_RESULT_BAD_STATE;
    return startStaticControl();
}
int AccessInstance::preflightLinkedSession()
{
    if (!m_impl || !m_impl->linkedControlSelected || !m_impl->staticControl)
        return HY_RESULT_BAD_STATE;
    const auto *target = m_impl->target.data();
    if (!target || !(target->inherits("QWidget") || target->inherits("QQuickWindow")))
        return HY_RESULT_POLICY_DENIED; // no external create when Host target absent
    return startStaticControl(true);
}
int AccessInstance::requestLinkedStop() noexcept
{
    if (!m_impl || m_impl->staticControlOperation || !m_impl->linkedControlSelected || !m_impl->staticControl)
        return HY_RESULT_BAD_STATE;
    HyControlOwnerOperation operation(m_impl->staticControlOperation);
    return m_impl->staticControl->requestStop();
}
int AccessInstance::pollLinkedStop() noexcept
{
    if (!m_impl || m_impl->staticControlOperation || !m_impl->linkedControlSelected || !m_impl->staticControl)
        return HY_RESULT_BAD_STATE;
    HyControlOwnerOperation operation(m_impl->staticControlOperation);
    return m_impl->staticControl->pollStop();
}
void AccessInstance::detachLinkedControlForDestruction() noexcept
{
    if (m_impl && m_impl->linkedControlSelected) {
        // The registry already owns the route. The assembly destructor
        // only marks it detached; no external provider call occurs here.
        // Ordinary default-RFB stop remains a separate, unchanged path.
        m_impl->staticControl.reset();
        m_impl->linkedControlSelected = false;
        m_impl->staticControlSelected = false;
    }
}
int AccessInstance::clearLinkedControl() noexcept
{
    if (!m_impl || !m_impl->linkedControlSelected || m_impl->transitionState ||
        !m_impl->isConfigurable() || m_impl->session)
        return HY_RESULT_BAD_STATE;
    HyControlOwnerOperation operation(m_impl->staticControlOperation);
    m_impl->staticControl.reset();
    m_impl->linkedControlSelected = false;
    m_impl->staticControlSelected = false;
    return HY_RESULT_OK;
}
#endif

bool AccessInstance::selectStaticControlCandidate(bool enabled)
{
    if (!m_impl || m_impl->linkedControlSelected || m_impl->transitionState || !m_impl->isConfigurable() || m_impl->session)
        return false;
    m_impl->staticControlSelected = enabled;
    return !enabled || detail::HyControlAssembly::supported();
}

int AccessInstance::startStaticControl(bool sessionPreflight)
{
    if (!m_impl || !m_impl->staticControlSelected || m_impl->transitionState ||
        !m_impl->isConfigurable() || m_impl->session)
        return -5; // HY_RESULT_BAD_STATE; supported on the private ABI platforms only
    HyControlOwnerOperation operation(m_impl->staticControlOperation);
    if (!detail::HyControlAssembly::supported())
        return -3; // HY_RESULT_CAPABILITY_UNAVAILABLE
    if (m_impl->linkedControlSelected && !m_impl->staticControl)
        return -5;
    if (!m_impl->staticControl) {
        try { m_impl->staticControl = std::make_unique<detail::HyControlAssembly>(); }
        catch (const std::bad_alloc &) { return -7; } // HY_RESULT_RESOURCE_LIMIT
    }
    // Only the explicit developer preflight may interrogate SESSION.
    // Ordinary begin remains CONTROL-only and allocates no Session probe.
    return m_impl->staticControl->start(sessionPreflight);
}

int AccessInstance::stopStaticControl() noexcept
{
    if (!m_impl)
        return 0;
    if (m_impl->staticControlOperation)
        return -5;
    HyControlOwnerOperation operation(m_impl->staticControlOperation);
    return m_impl->staticControl ? m_impl->staticControl->stop() : 0;
}

void AccessInstance::collectRetiredStaticControls() noexcept
{
    detail::HyControlAssembly::collectRetired();
}

detail::HyControlAssemblySnapshot AccessInstance::staticControlSnapshot() const noexcept
{
    return m_impl && m_impl->staticControl ? m_impl->staticControl->snapshot()
                                          : detail::HyControlAssemblySnapshot{};
}

#if defined(HYREMOTE_ENABLE_PRIVATE_TEST_EXPORTS)
bool AccessInstance::staticControlRetainedForTest(std::uint64_t instance) noexcept
{
    return detail::HyControlAssembly::retainedForTest(instance);
}
void AccessInstance::holdStaticStopCallbackForTest() noexcept
{
    if (m_impl && m_impl->staticControl)
        m_impl->staticControl->holdStopCallbackForTest();
}
void AccessInstance::releaseStaticStopCallbackForTest() noexcept
{
    if (m_impl && m_impl->staticControl)
        m_impl->staticControl->releaseStopCallbackForTest();
}
int AccessInstance::staticPressureForTest() noexcept
{
    return m_impl && m_impl->staticControl ? m_impl->staticControl->pressureForTest() : -5;
}
int AccessInstance::staticLateEventForTest(std::uint64_t instance, std::uint64_t epoch) const noexcept
{
    return m_impl && m_impl->staticControl
        ? m_impl->staticControl->lateEventForTest(instance, epoch) : -5;
}
#endif

bool AccessInstance::start()
{
    if (!m_impl || m_impl->staticControlOperation)
        return false;
    if (m_impl->staticControlSelected) {
        // A selected CONTROL-only candidate cannot satisfy the product
        // remote-access contract. Reject before persistence/target/factory
        // or session work, not via an implicit RFB fallback.
        if (m_impl->staticControlRejecting)
            return false;
        m_impl->staticControlRejecting = true;
        struct HyControlRejectionGuard {
            bool &rejecting;
            ~HyControlRejectionGuard() { rejecting = false; }
        } rejection{m_impl->staticControlRejecting};
        m_impl->setError(ErrorCode::TransportUnavailable,
                         QStringLiteral("CONTROL-only selection cannot start remote access"));
        m_impl->publishSnapshotNoexcept();
        return false;
    }


    // Restore the selected state's policy before validation and before the Qt5/Qt6 target gates.
    // This shares the getter's store-path identity check: an earlier read cannot pin a stale
    // watermark after the configuration file changes while Stopped.
    m_impl->restoreWatermarkForSelectedStore();

    // #259: every exit from this call publishes the resulting truth exactly once. The guard clears the
    // projected Starting state and publishes whatever the call produced, so no early return has to
    // remember to notify, and the frozen failure order (ErrorChanged, then StateChanged(Stopped))
    // falls out of the snapshot itself instead of being repeated in every branch.
    struct ExitPublication
    {
        Impl *impl;

        ~ExitPublication()
        {
            impl->transitionState.reset();
            impl->publishSnapshotNoexcept();
        }
    } exitPublication{m_impl.get()};

    if (!m_impl->isConfigurable()) {
        m_impl->setError(ErrorCode::InvalidConfiguration,
                         QStringLiteral("runtime start requires the Stopped state"));
        return false;
    }

    m_impl->transitionState = AccessState::Starting;
    m_impl->lastFailureRevision = 0;
    m_impl->error.reset();
    m_impl->resetErrorAcknowledgement();
    m_impl->publishSnapshotNoexcept();  // StateChanged(Starting)

    if ((m_impl->instanceScope || m_impl->scopeSelectionRejected) && !m_impl->hostPaths().stateDir.ok()) {
        m_impl->setError(ErrorCode::InvalidConfiguration,
                         QStringLiteral("the named instance state scope is unavailable; remote output is refused"));
        return false;
    }

    std::unique_ptr<LegacyStateUse> legacyUse;
    if (!m_impl->instanceScope) {
        const auto paths = m_impl->hostPaths();
        if (paths.stateDir.ok()) {
            legacyUse = std::make_unique<LegacyStateUse>();
            if (!legacyUse->acquire(paths.stateDir.value)) {
                m_impl->setError(ErrorCode::InvalidConfiguration,
                                 QStringLiteral("the selected state directory belongs to a named instance"));
                return false;
            }
        } else if (!m_impl->watermarkExplicit && m_impl->watermark.ok()) {
            // The selection may have become unusable after the restore probe.
            // Preserve the existing fail-closed restore/persistence contracts;
            // do not misdiagnose every invalid legacy path as a named collision.
            m_impl->watermark.error = QStringLiteral("the selected state directory cannot restore a stored watermark "
                                                    "policy; check its path and permissions");
        }
    }

    // Persist only after the configuration is frozen and the state transition has been established.
    // A failed explicit save OR clear must not be reported as successful: otherwise the next process
    // can silently restore a stale watermark (or forget the current one). Refuse this Runtime's remote
    // output and report a redacted, actionable error; the host application remains local and running.
    if (m_impl->watermarkExplicit && m_impl->watermark.ok()) {
        const detail::HostPaths paths = m_impl->hostPaths();
        std::unique_ptr<QLockFile> legacyLock;
        bool allowed = paths.stateDir.isSet() && paths.stateDir.ok();
        bool noPolicyToClear = false;
        if (allowed && !m_impl->instanceScope) {
            const QString directory = paths.stateDir.value;
            if (m_impl->watermark.policy.enabled && !QDir().mkpath(directory))
                allowed = false;
            if (allowed) {
                // An absent legacy policy is already cleared. Do not call remove
                // without the shared lock if a named instance creates it afterward.
                noPolicyToClear = !m_impl->watermark.policy.enabled
                    && !QFileInfo(detail::watermarkStorePath(paths)).exists();
                if (!noPolicyToClear) {
                    legacyLock = lockLegacyStore(directory);
                    allowed = bool(legacyLock);
                }
            }
        }
        const bool persisted = allowed && (noPolicyToClear || (m_impl->watermark.policy.enabled
                                   ? detail::saveWatermarkPolicy(paths, m_impl->watermark.policy)
                                   : detail::clearWatermarkPolicy(paths)));
        if (!persisted) {
            m_impl->setError(ErrorCode::InvalidConfiguration,
                             QStringLiteral("the selected state directory could not persist the explicit watermark "
                                            "policy; check its path and write permissions; remote output is refused"));
            return false;
        }
    }

    // #812: a failed *implicit restore* leaves enabled=false but carries an error. Refuse remote
    // output on any invalid policy, not only an explicitly enabled one: otherwise a broken saved
    // watermark could silently start an unmarked stream. The local host UI keeps running.
    if (!m_impl->watermark.ok()) {
        m_impl->setError(ErrorCode::InvalidConfiguration,
                         QStringLiteral("%1; the watermark policy could not be applied, so remote output "
                                        "is refused instead of streaming unwatermarked frames")
                             .arg(m_impl->watermark.error));
        return false;
    }
#if !HYREMOTE_HAS_WATERMARK_RENDERING
    if (m_impl->watermark.policy.enabled) {
        // #589 W2 adds the server-side compositor together with this capability. Until then an enabled policy is
        // refused here rather than silently producing a watermark-free stream. This is a missing build capability,
        // not an invalid configuration, so editing the configuration cannot fix it.
        m_impl->setError(ErrorCode::StartFailed,
                         QStringLiteral("the watermark is enabled, but this build has no server-side watermark "
                                        "compositor; remote output is refused instead of streaming frames "
                                        "without the watermark"));
        return false;
    }
#endif

    // #174 listener contract. The mode is decided from configuration, and the effective IPv4 is settled here -
    // before any transport exists - so an address that does not belong to this host, an unknown interface, an
    // interface without a usable IPv4 or an ambiguous one all fail without leaving a half-composed listener. None
    // of these paths fall back: not to the wildcard, not to loopback, not to another interface.
    QHostAddress effectiveAddress = m_impl->listenAddress;
    const detail::ListenerMode bindingMode =
        detail::listenerModeFor(m_impl->listenAddress, m_impl->listenInterface);
    if (bindingMode == detail::ListenerMode::Address
        && !detail::isLocalIpv4Address(m_impl->listenAddress)) {
        m_impl->setError(ErrorCode::InvalidConfiguration,
                         QStringLiteral("listen address %1 does not belong to this host")
                             .arg(m_impl->listenAddress.toString()));
        return false;
    }
    if (bindingMode == detail::ListenerMode::Interface) {
        const detail::InterfaceResolutionResult resolution =
            detail::resolveInterfaceAddress(m_impl->listenInterface);
        if (resolution.status != detail::InterfaceResolution::Found) {
            m_impl->setError(ErrorCode::TransportUnavailable, resolution.error);
            return false;
        }
        effectiveAddress = resolution.address;
    }

    detail::RfbSecurityConfig transportSecurity;
    bool authenticationEnabled = false;
    if (m_impl->securityProfile != SecurityProfile::Insecure) {
        // AuthenticatedEncrypted is a declared product API, but its wire contract (VeNCrypt 0.2 + X509Vnc +
        // TLS >= 1.2) does not exist yet. It therefore has to fail closed deterministically and
        // *independently of the transport-security capability*: a build that can perform VNC Authentication
        // must not accept the encrypted profile and then serve the weaker mechanism, and a readable
        // certificate/private-key descriptor must not make the profile look implemented. Descriptor validity
        // and backend capability are separate facts; this one is about the backend. The refusal happens here,
        // before any listener or transport is composed, and it never falls back to Authenticated or Insecure.
        if (m_impl->securityProfile == SecurityProfile::AuthenticatedEncrypted) {
            m_impl->setError(
                ErrorCode::SecurityUnavailable,
                QStringLiteral("AuthenticatedEncrypted requires the final VeNCrypt/TLS transport, which this "
                               "release does not provide; refusing to start instead of falling back to a weaker "
                               "listener"));
            return false;
        }

        // #591: resolve the contract first, so an empty explicit value can still be satisfied by
        // HYREMOTE_CONFIG_FILE instead of being rejected before the environment selector is consulted.
        const detail::HostPaths hostPaths = m_impl->hostPaths();

        // Nothing was selected anywhere: the profile still needs a descriptor. A selection that exists but is
        // unusable is reported below, after the build-capability check, so a build without the mechanism keeps
        // its capability answer instead of blaming the path.
        if (hostPaths.configFile.ok() && !hostPaths.configFile.isSet()) {
            m_impl->setError(ErrorCode::SecurityUnavailable,
                             QStringLiteral("the selected security profile requires a security descriptor"));
            return false;
        }

#ifndef HYREMOTE_HAS_TRANSPORT_SECURITY
        m_impl->setError(ErrorCode::SecurityUnavailable,
                         QStringLiteral("the selected security profile needs the transport-security capability, "
                                        "which is not compiled into this build"));
        return false;
#else
        // Only the configuration selection can block this feature. A broken state directory or secret
        // reference belongs to the feature that depends on it; refusing to serve a valid descriptor because
        // an unrelated writable directory is missing would be exactly the over-reach #591 forbids.
        if (!hostPaths.configFile.ok()) {
            m_impl->setError(ErrorCode::InvalidConfiguration,
                             QStringLiteral("%1; the security descriptor could not be resolved")
                                 .arg(hostPaths.configFile.error));
            return false;
        }
        if (!hostPaths.configFile.isSet()) {
            m_impl->setError(ErrorCode::SecurityUnavailable,
                             QStringLiteral("the selected security profile requires a security descriptor"));
            return false;
        }

        QString descriptorError;
        std::optional<detail::SecurityDescriptor> descriptor =
            detail::loadSecurityDescriptor(hostPaths.configFile.value, m_impl->securityProfile, descriptorError,
                m_impl->instanceScope ? m_impl->instanceScope->directory : QString());
        if (!descriptor) {
            m_impl->setError(ErrorCode::InvalidConfiguration,
                             descriptorError.isEmpty()
                                 ? QStringLiteral("the security descriptor could not be loaded")
                                 : descriptorError);
            return false;
        }

        authenticationEnabled = true;
        transportSecurity.vncAuthenticationRequired = true;
        transportSecurity.password = descriptor->password;
#endif
    }

    // There is deliberately no "unauthenticated implies loopback" rule here any more. It was a product
    // restriction that no longer matches the decision in #143/#174: a BASIC_TRUSTED_LAN build is allowed to listen
    // on the LAN, and what keeps that honest is the reported security state and the documentation, not a silently
    // narrowed bind. Encrypting or authenticating the stream is a separate question and stays where it is.

    m_impl->activeTransportSecurity = transportSecurity;

    if (!m_impl->composeAndStart(effectiveAddress, transportSecurity))
        return false;

    // Only now is the user's intent to be reachable recorded, so a start that failed anywhere above leaves no
    // desired-active state behind - and therefore no watcher that could quietly start a listener seconds later.
    // From here the configuration is fixed until stop(): the listener is either running, or waiting for the
    // interface it was told to use.
    m_impl->legacyStateUse = std::move(legacyUse);
    m_impl->desiredActive = true;
    m_impl->setBoundAddress(effectiveAddress);
    if (bindingMode == detail::ListenerMode::Interface)
        m_impl->startInterfaceWatcher();
    return true;
}

void AccessInstance::reconcileInterfaceBinding()
{
    if (m_impl)
        m_impl->reconcileBinding();
}

void AccessInstance::stop() noexcept
{
    if (!m_impl || m_impl->staticControlOperation)
        return;

    // #174: stop() is the absolute cancellation boundary. The desired-active intent and the watcher are cleared
    // first, so a tick that is already queued - or a reconciliation a timer ran moments earlier - finds an instance
    // that no longer wants to be reachable and cannot restart anything. After this returns, only a new start() can
    // compose a Session again.
    if (m_impl->staticControl)
        (void)stopStaticControl();
    m_impl->desiredActive = false;
    m_impl->stopInterfaceWatcher();
    m_impl->activeTransportSecurity.reset();

    if (!m_impl->session) {
        // Nothing is running. The state still has to be published: leaving Unavailable behind would tell the user
        // they are still waiting for an interface to come back when they have explicitly stopped.
        m_impl->legacyStateUse.reset();
        m_impl->setBoundAddress(std::nullopt);
        m_impl->transitionState.reset();
        m_impl->publishSnapshotNoexcept();
        return;
    }

    // #259 frozen stop order: Stopping, then a client count of 0 if it was not already 0, then Stopped.
    m_impl->transitionState = AccessState::Stopping;
    m_impl->setBoundAddress(std::nullopt);
    m_impl->publishSnapshotNoexcept();

    try {
        if (const std::optional<hyremote::SessionError> coreError = m_impl->session->lastError()) {
            if (!m_impl->isAcknowledgedRecoverableError(*coreError))
                m_impl->error = mapError(*coreError);
        }
    } catch (...) {
        // Diagnostics are best effort during noexcept teardown; quiescence is unconditional.
    }

    m_impl->shutdownRuntime();
    m_impl->legacyStateUse.reset();

    m_impl->transitionState.reset();
    m_impl->publishSnapshotNoexcept();
}

AccessState AccessInstance::state() const
{
    if (!m_impl)
        return AccessState::Stopped;
    // Same truth as before, except while a lifecycle call is in flight, where the projected
    // Starting/Stopping state is the one an observer was just notified about.
    return m_impl->projectedState();
}

std::size_t AccessInstance::connectedClientCount() const noexcept
{
    if (!m_impl || !m_impl->connectedClients)
        return 0;
    return m_impl->connectedClients->load(std::memory_order_relaxed);
}

std::optional<Error> AccessInstance::lastError() const
{
    if (!m_impl)
        return std::nullopt;

    return m_impl->effectiveError();
}

DiagnosticSnapshot AccessInstance::diagnosticSnapshot() const
{
    DiagnosticSnapshot result;
    if (!m_impl)
        return result;

    // Direct API targets reveal their UI family; an Automatic composite is classified from
    // its admitted surfaces by AccessController, not guessed from the frontend route.
    const QObject *targetObject = m_impl->target.data();
    // QObject's metaobject ancestry remains available even when a capture adapter is not
    // compiled/linked. This identifies unsupported real targets in failure diagnostics too.
    if (targetObject && targetObject->inherits("QWidget"))
        result.uiFamily = UiFamily::Widgets;
    else if (targetObject && targetObject->inherits("QQuickWindow"))
        result.uiFamily = UiFamily::Quick;
    const auto status = m_impl->statusSnapshot();
    result.state = status.state;
    result.configuredListenAddress = m_impl->listenAddress;
    result.configuredListenInterface = m_impl->listenInterface;
    result.configuredPort = m_impl->port;
    result.configuredSecurityProfile = m_impl->securityProfile;
    result.remoteInputEnabled = m_impl->remoteInputEnabled;
    result.connectedClientCount = status.connectedClientCount;
    result.lastError = status.lastError;

    // #591: the same resolution start() consumes, so a support report answers "which configuration, state
    // and secret locations were selected, and by what" for every integration route from one implementation.
    // Resolution is a read-only probe of the current selection; it neither creates nor migrates anything.
    result.hostPaths = m_impl->hostPaths();

    // #589: report the already-resolved policy instead of recomputing it, so the report cannot claim a different
    // default than the one start() enforced.
    result.watermark = m_impl->watermark;

    // #335: effective values are observations of a live successful run, never configuration guesses.
    // Runtime start is fail-closed for security, so Running proves the configured profile is the one
    // actually satisfied; Starting/Unavailable/failure/stop intentionally expose no effective facts.
    if (status.effectiveListenAddress) {
        result.effectiveListenAddress = status.effectiveListenAddress;
        result.effectivePort = status.effectivePort;
        result.effectiveSecurityProfile = m_impl->securityProfile;
    }

    return result;
}

RuntimeStatusSnapshot AccessInstance::statusSnapshot() const
{
    return m_impl ? m_impl->statusSnapshot() : RuntimeStatusSnapshot{};
}

bool AccessInstance::requestDisconnectClient(const QString &id)
{
    return m_impl && m_impl->clientDisconnectRequests && m_impl->runActive
        && m_impl->runActive->load(std::memory_order_acquire)
        && state() == AccessState::Running
        && m_impl->clientDisconnectRequests->request(id);
}

bool AccessInstance::requestRevokeClientControl(const QString &id)
{
    return m_impl && m_impl->clientDisconnectRequests && m_impl->runActive
        && m_impl->runActive->load(std::memory_order_acquire)
        && state() == AccessState::Running
        && m_impl->clientDisconnectRequests->requestControlRevocation(id);
}

bool AccessInstance::requestGrantClientControl(const QString &id)
{
    return m_impl && m_impl->clientDisconnectRequests && m_impl->runActive
        && m_impl->runActive->load(std::memory_order_acquire)
        && state() == AccessState::Running && m_impl->remoteInputEnabled
        && m_impl->clientDisconnectRequests->requestControlGrant(id);
}

QString AccessInstance::clientControlState(const QString &id) const
{
    if (!m_impl || !m_impl->clientDisconnectRequests || !m_impl->runActive
        || !m_impl->runActive->load(std::memory_order_acquire) || state() != AccessState::Running)
        return QStringLiteral("unavailable");
    return m_impl->clientDisconnectRequests->controlState(id);
}

void AccessInstance::clearError()
{
    if (!m_impl)
        return;

    m_impl->error.reset();
    m_impl->acknowledgeCurrentRecoverableError();
    m_impl->publishSnapshotNoexcept();  // ErrorChanged(std::nullopt)
}

RuntimeNotificationToken AccessInstance::subscribeNotifications(RuntimeNotificationHandlers handlers)
{
    if (!m_impl)
        return RuntimeNotificationToken{};
    return m_impl->notifications.subscribe(std::move(handlers));
}

RuntimeNotificationToken AccessInstance::subscribeStatusNotifications(RuntimeNotificationHandlers handlers)
{
    if (!m_impl)
        return {};
    return m_impl->notifications.subscribeStatus(std::move(handlers), [this] {
        return m_impl->statusSnapshot();
    });
}

void AccessInstance::unsubscribeNotifications(RuntimeNotificationToken token) noexcept
{
    if (!m_impl)
        return;
    m_impl->notifications.unsubscribe(token);
}

// The single composition path (#174): the initial start, an interface rebind and a recovery all arrive here. Every
// call tears the previous run down first and then builds a fresh activity token and a fresh Session, so the old token
// is never revived and a late callback from the previous listener or capture cannot change the new run's client count
// or publish on its behalf. At most one Session is alive at any moment.
bool AccessInstance::Impl::composeAndStart(const QHostAddress &address, const detail::RfbSecurityConfig &security)
{
    shutdownRuntime();

    QObject *targetObject = target.data();
    if (targetObject == nullptr) {
        setError(ErrorCode::InvalidConfiguration, QStringLiteral("no live Qt target is attached"));
        return false;
    }

    detail::TargetComponents targetComponents = detail::createTargetComponents(targetObject, remoteInputEnabled);
    if (!targetComponents.supported || !targetComponents.capture) {
        const QString message = targetComponents.error.isEmpty()
                                    ? QStringLiteral("no HyRemote adapter supports the attached Qt target")
                                    : targetComponents.error;
        setError(ErrorCode::TargetAdapterUnavailable, message);
        return false;
    }

    if (remoteInputEnabled && !targetComponents.input) {
        setError(ErrorCode::RemoteInputUnavailable,
                 targetComponents.error.isEmpty()
                     ? QStringLiteral("remote input was enabled but this target adapter has no input sink")
                     : targetComponents.error);
        return false;
    }

    detail::RfbSecurityConfig effectiveSecurity = security;
    effectiveSecurity.remoteInputEnabled = remoteInputEnabled;
    // RFB ServerInit needs geometry even when the capture scheduler has not
    // produced its first frame yet. The target's physical size is known here;
    // without it a real Viewer authenticates, waits for ServerInit and closes.
    const auto recordInitialFramebuffer = [&effectiveSecurity](const QSize &logical, qreal dpr) {
        if (logical.width() <= 0 || logical.height() <= 0 || dpr <= 0.0)
            return;
        const int width = qRound(logical.width() * dpr);
        const int height = qRound(logical.height() * dpr);
        if (width > 0 && height > 0 && width <= 65535 && height <= 65535) {
            effectiveSecurity.initialFramebufferWidth = static_cast<std::uint16_t>(width);
            effectiveSecurity.initialFramebufferHeight = static_cast<std::uint16_t>(height);
        }
    };
#ifdef HYREMOTE_HAS_WIDGETS_ADAPTER
    if (auto *widget = qobject_cast<QWidget *>(targetObject))
        recordInitialFramebuffer(widget->size(), widget->devicePixelRatioF());
#endif
#ifdef HYREMOTE_HAS_QUICK_ADAPTER
    if (auto *quickWindow = qobject_cast<QQuickWindow *>(targetObject)) {
        // Match the actual Qt Quick scenegraph pixel grid used by both the
        // public grabToImage adapter and native RHI readbacks. QWindow's
        // nominal DPR can differ from QQuickWindow's effective DPR.
#  if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        recordInitialFramebuffer(quickWindow->size(), quickWindow->effectiveDevicePixelRatio());
#  else
        recordInitialFramebuffer(quickWindow->size(), quickWindow->devicePixelRatio());
#  endif
    }
#endif
    // Zero-code Generic/QPA uses a private per-object TargetComponentProvider
    // rather than passing a QWidget/QQuickWindow to AccessInstance. The
    // provider reports the actual output pixel grid (CompositeTarget = 1x
    // logical union) without making this common Runtime depend on a hidden
    // concrete adapter symbol or an SoC/render-backend-specific condition.
    // Missing/empty dimensions retain the existing fail-closed opt-out.
    if (auto *provider = dynamic_cast<detail::TargetComponentProvider *>(targetObject))
        recordInitialFramebuffer(provider->initialFramebufferPixelSize(), 1.0);
    // #790: release raw idle pixels only for a known-size Qt target with an active
    // Shared Runtime producer. A ClientConnected event wakes the capture scheduler
    // to send a fresh first frame; no SDK API or standalone RFB behavior changes.
    effectiveSecurity.releaseIdleFrameBuffers
        = effectiveSecurity.initialFramebufferWidth > 0
          && effectiveSecurity.initialFramebufferHeight > 0;
#if HYREMOTE_HAS_WATERMARK_RENDERING
    // #589: install the one shared compositor on the frame hook. If it cannot be installed, refuse the start
    // instead of serving an unwatermarked picture the operator explicitly asked to be marked.
    if (watermark.policy.enabled) {
        effectiveSecurity.frameDecorator = detail::makeWatermarkFrameDecorator(watermark.policy);
        if (!effectiveSecurity.frameDecorator) {
            setError(ErrorCode::StartFailed,
                     QStringLiteral("the watermark is enabled but no server-side compositor could be installed"));
            return false;
        }
    }
#endif
    // Cursor reads happen on the RFB worker. A BlockingQueuedConnection here can deadlock when the
    // GUI calls stop() while the worker is waiting for readSnapshot() and transport shutdown is
    // waiting for that worker. Keep a shared snapshot and refresh it asynchronously instead.
    struct CursorCacheState
    {
        QMutex mutex;
        detail::RfbCursorSnapshot snapshot;
        std::atomic<bool> refreshPending{false};
    };
    const auto cursorState = std::make_shared<CursorCacheState>();
    // A cursor read from the RFB worker refreshes through this run-owned
    // receiver. It is created per run and retired on the target thread, so a
    // queued refresh never outlives stop() or Qt's quit hook. The enqueue goes
    // through the same lock domain as that retirement, so a lookup cannot
    // survive into a receiver that is already being deleted.
    cursorReceiverStop.request();
    if (!cursorReceiverStop.begin(targetObject->thread(), {})) {
        setError(ErrorCode::StartFailed,
                 QStringLiteral("could not initialize the Qt cursor receiver"));
        return false;
    }
    detail::GuiRunReceiver *const cursorRunStop = &cursorReceiverStop;
    effectiveSecurity.cursorProvider =
        [guard = QPointer<QObject>(targetObject),
         cursorRunStop, cursorState](
                                            int remoteX,
                                            int remoteY,
                                            std::uint32_t sourceWidth,
                                            std::uint32_t sourceHeight) -> detail::RfbCursorSnapshot {
        QObject *object = guard.data();
        if (!object)
            return {};

        const auto readSnapshot = [object, remoteX, remoteY, sourceWidth, sourceHeight]() -> detail::RfbCursorSnapshot {
            QCursor cursor(Qt::ArrowCursor);
            if (const QCursor *overrideCursor = QGuiApplication::overrideCursor()) {
                cursor = *overrideCursor;
            }
#ifdef HYREMOTE_HAS_WIDGETS_ADAPTER
            else if (auto *widget = qobject_cast<QWidget *>(object)) {
                const QPointF logical = remoteX >= 0 && remoteY >= 0
                                            ? detail::mapFramebufferCursorPoint(remoteX,
                                                                                remoteY,
                                                                                sourceWidth,
                                                                                sourceHeight,
                                                                                widget->width(),
                                                                                widget->height())
                                            : QPointF(-1.0, -1.0);
                const QPoint pointer = logical.x() >= 0.0 && logical.y() >= 0.0
                                           ? widget->mapToGlobal(logical.toPoint())
                                           : QCursor::pos();
                if (auto *underPointer = QApplication::widgetAt(pointer))
                    cursor = underPointer->cursor();
                else
                    cursor = widget->cursor();
            }
#endif
#ifdef HYREMOTE_HAS_QUICK_ADAPTER
            else if (auto *window = qobject_cast<QQuickWindow *>(object)) {
                const QPointF logical = remoteX >= 0 && remoteY >= 0
                                            ? detail::mapFramebufferCursorPoint(remoteX,
                                                                                remoteY,
                                                                                sourceWidth,
                                                                                sourceHeight,
                                                                                window->width(),
                                                                                window->height())
                                            : QPointF(-1.0, -1.0);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                const QPoint pointer = logical.x() >= 0.0 && logical.y() >= 0.0
                                           ? window->mapToGlobal(logical).toPoint()
                                           : QPoint();
#else
                const QPoint pointer = logical.x() >= 0.0 && logical.y() >= 0.0
                                           ? window->mapToGlobal(logical.toPoint())
                                           : QPoint();
#endif
                cursor = quickCursorUnderPointer(window, pointer);
            } else if (auto *item = qobject_cast<QQuickItem *>(object); item && item->window()) {
                const QPointF logical = remoteX >= 0 && remoteY >= 0
                                            ? detail::mapFramebufferCursorPoint(remoteX,
                                                                                remoteY,
                                                                                sourceWidth,
                                                                                sourceHeight,
                                                                                item->width(),
                                                                                item->height())
                                            : QPointF(-1.0, -1.0);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                const QPoint pointer = logical.x() >= 0.0 && logical.y() >= 0.0
                                           ? item->mapToGlobal(logical).toPoint()
                                           : QPoint();
#else
                const QPoint pointer = logical.x() >= 0.0 && logical.y() >= 0.0
                                           ? item->mapToGlobal(logical.toPoint()).toPoint()
                                           : QPoint();
#endif
                cursor = quickCursorUnderPointer(item->window(), pointer);
            }
#endif

            QImage image = cursor.pixmap().toImage().convertToFormat(QImage::Format_ARGB32);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
            const QBitmap bitmap = cursor.bitmap();
            const QBitmap bitmapMask = cursor.mask();
            const bool hasBitmap = !bitmap.isNull() && !bitmapMask.isNull();
#else
            const QBitmap *bitmapPtr = cursor.bitmap();
            const QBitmap *maskPtr = cursor.mask();
            const bool hasBitmap = bitmapPtr && maskPtr && !bitmapPtr->isNull() && !maskPtr->isNull();
#endif
            if (image.isNull() && hasBitmap) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                const QImage source = bitmap.toImage();
                const QImage maskImage = bitmapMask.toImage();
#else
                const QImage source = bitmapPtr->toImage();
                const QImage maskImage = maskPtr->toImage();
#endif
                if (source.size() == maskImage.size()) {
                    image = QImage(source.size(), QImage::Format_ARGB32);
                    for (int y = 0; y < source.height(); ++y) {
                        for (int x = 0; x < source.width(); ++x) {
                            const bool opaque = qGray(maskImage.pixelColor(x, y).rgb()) != 0;
                            image.setPixelColor(x,
                                                y,
                                                opaque ? source.pixelColor(x, y)
                                                       : QColor(0, 0, 0, 0));
                        }
                    }
                }
            }

            const bool usedShapeGlyph = image.isNull();
            if (usedShapeGlyph)
                image = cursorShapeImage(cursor.shape());
            if (image.isNull() || image.width() <= 0 || image.height() <= 0
                || image.width() > 256 || image.height() > 256) {
                return {};
            }

            const QImage rgba = image.convertToFormat(QImage::Format_RGBA8888);
            const QPoint hotspot = usedShapeGlyph ? cursorShapeHotspot(cursor.shape()) : cursor.hotSpot();
            detail::RfbCursorSnapshot snapshot;
            snapshot.width = rgba.width();
            snapshot.height = rgba.height();
            snapshot.hotspotX = std::clamp(hotspot.x(), 0, rgba.width() - 1);
            snapshot.hotspotY = std::clamp(hotspot.y(), 0, rgba.height() - 1);
            snapshot.rgba8888 = QByteArray(reinterpret_cast<const char *>(rgba.constBits()),
                                           rgba.sizeInBytes());
            return snapshot;
        };

        if (QThread::currentThread() == object->thread()) {
            auto snapshot = readSnapshot();
            QMutexLocker locker(&cursorState->mutex);
            cursorState->snapshot = snapshot;
            return snapshot;
        }

        detail::RfbCursorSnapshot cached;
        {
            QMutexLocker locker(&cursorState->mutex);
            cached = cursorState->snapshot;
        }
        if (!cursorState->refreshPending.exchange(true)) {
            const bool queued = cursorRunStop->post([guard, readSnapshot, cursorState] {
                if (guard) {
                    auto fresh = readSnapshot();
                    QMutexLocker locker(&cursorState->mutex);
                    cursorState->snapshot = fresh;
                }
                cursorState->refreshPending.store(false);
            });
            if (!queued)
                cursorState->refreshPending.store(false);
        }
        return cached;
    };

    // #789: reuse transport's exact changed-pixel calculation to avoid repeatedly grabbing a
    // static Qt Quick scene at the active 60fps cap. Only a weak pointer crosses the worker seam.
    auto viewerDemand = std::make_shared<ViewerCaptureDemand>();
    effectiveSecurity.frameQueuedObserver =
        [weak = std::weak_ptr<ViewerCaptureDemand>(viewerDemand)](bool usableForServerInit) {
            if (const auto demand = weak.lock())
                demand->frameQueued(usableForServerInit);
        };
    effectiveSecurity.idleFrameBuffersReleased =
        [weak = std::weak_ptr<ViewerCaptureDemand>(viewerDemand)] {
            if (const auto demand = weak.lock()) {
                // RFB invokes this only after dropping its raw frame caches.
                // Latch the zero-viewer source release before the ordered
                // cache-release acknowledgement; no allocator trim is performed.
                demand->setViewerCount(0);
                demand->noteIdleFrameBuffersReleased();
            }
        };
    effectiveSecurity.frameBackpressureObserver =
        [weak = std::weak_ptr<ViewerCaptureDemand>(viewerDemand)](
            bool blocked, bool noViewerUpdateDemand) {
            if (const auto demand = weak.lock())
                demand->noteDeliveryBackpressure(blocked, noViewerUpdateDemand);
        };
    effectiveSecurity.frameFullRefreshObserver =
        [weak = std::weak_ptr<ViewerCaptureDemand>(viewerDemand)] {
            if (const auto demand = weak.lock())
                demand->noteForcedViewerRefresh();
        };
    effectiveSecurity.frameChangeObserver = [weak = std::weak_ptr<ViewerCaptureDemand>(viewerDemand)](
                                                bool changed) {
        if (auto gate = weak.lock())
            gate->noteFrameChange(changed);
    };
    // Create the run guard before the private transport factory receives its callback.
    runActive = std::make_shared<std::atomic<bool>>(false);
    auto disconnectRequests = std::make_shared<detail::RfbClientDisconnectRequests>(exclusiveClientControlEnabled);
    effectiveSecurity.clientDisconnectRequests = disconnectRequests;
    effectiveSecurity.clientSessionObserver = [this, activity = runActive](const QString &id, bool connected) {
        const std::lock_guard<std::mutex> lock(clientSessionsMutex);
        if (!activity->load(std::memory_order_acquire))
            return;
        const bool present = clientSessions.contains(id);
        if (connected == present)
            return;
        if (connected)
            clientSessions.append(id);
        else
            clientSessions.removeAll(id);
        ++clientSessionRevision;
    };
    detail::TransportComponent transport = detail::createDefaultTransport(address, port, effectiveSecurity);
    if (!transport.transport) {
        const QString message = transport.error.isEmpty()
                                    ? QStringLiteral("no default HyRemote transport is available")
                                    : transport.error;
        setError(ErrorCode::TransportUnavailable, message);
        return false;
    }

    // The run's activity token is created before the components are composed so both wrappers can hold it. It is
    // activated immediately before the Session starts and cleared by every teardown.
    const auto observeRuntime = [impl = this] { impl->publishSnapshotNoexcept(true); };

    transport.transport = std::make_unique<ClientCountingTransport>(std::move(transport.transport),
                                                                    connectedClients,
                                                                    runActive,
                                                                    viewerDemand,
                                                                    transport.frameQueueObserverOwnsDemand,
                                                                    observeRuntime);

    // The Core scheduler is demand-gated at zero viewers, but an unpaced scheduler is free to issue
    // capture requests as fast as the GUI event loop can render while a viewer is attached. A static
    // 480x240 Widgets window was measured at ~135% of one core in that state. Pace the shared
    // runtime at a normal desktop cadence; this still leaves headroom for input-to-visible updates
    // while preventing an idle connected viewer from spinning the capture path.
    hyremote::SessionConfig sessionConfig;
    sessionConfig.capture.targetFramesPerSecond = 60.0;
    auto freshSession = std::make_unique<hyremote::Session>(sessionConfig);
    auto observedCapture =
        std::make_unique<ObservedCaptureSource>(std::move(targetComponents.capture),
                                                targetObject,
                                                runActive,
                                                viewerDemand,
                                                observeRuntime);
    if (!freshSession->setCaptureSource(std::move(observedCapture))
        || !freshSession->setTransport(std::move(transport.transport))) {
        setError(ErrorCode::RuntimeFailure, QStringLiteral("failed to compose the internal HyRemote session"));
        return false;
    }

    std::shared_ptr<hyremote::InputSink> freshInputSink = targetComponents.input;
    if (freshInputSink)
        freshSession->setInputSink(freshInputSink);

    runActive->store(true, std::memory_order_release);
    if (!freshSession->start()) {
        runActive->store(false, std::memory_order_release);
        if (const std::optional<hyremote::SessionError> coreError = freshSession->lastError())
            error = mapError(*coreError);
        else
            setError(ErrorCode::StartFailed, QStringLiteral("HyRemote runtime failed to start"));

        freshSession->stop();
        clearClientSessions();
        return false;
    }

    inputSink = std::move(freshInputSink);
    session = std::move(freshSession);
    clientDisconnectRequests = std::move(disconnectRequests);
    return true;
}

bool AccessInstance::Impl::rebindTo(const QHostAddress &address)
{
    // A real composition, not a patch: the configured identity is untouched and only the effective endpoint moves,
    // with the security the current run was composed with.
    transitionState = AccessState::Starting;
    lastFailureRevision = 0;
    error.reset();
    resetErrorAcknowledgement();
    publishSnapshotNoexcept();  // StateChanged(Starting)

    const detail::RfbSecurityConfig security =
        activeTransportSecurity ? *activeTransportSecurity : detail::RfbSecurityConfig{};

    if (composeAndStart(address, security)) {
        setBoundAddress(address);
        error.reset();
    } else {
        // The interface answered but a listener for it could not be composed. That is reported as unavailable
        // rather than guessed at, and the watcher keeps the same identity so the next tick retries the same
        // endpoint. Nothing here moves to another address.
        setBoundAddress(std::nullopt);
    }

    transitionState.reset();
    publishSnapshotNoexcept();
    return boundAddress() == std::optional<QHostAddress>{address};
}

void AccessInstance::Impl::reconcileBinding()
{
    // Everything below is a no-op unless an interface listener is actually wanted, which is what makes a tick that
    // arrives after stop() harmless.
    if (!desiredActive)
        return;
    if (detail::listenerModeFor(listenAddress, listenInterface) != detail::ListenerMode::Interface)
        return;

    const detail::InterfaceResolutionResult resolution = detail::resolveInterfaceAddress(listenInterface);

    if (resolution.status == detail::InterfaceResolution::Found) {
        if (boundAddress() == std::optional<QHostAddress>{resolution.address})
            return;  // A -> A: nothing changed, so nothing is torn down
        rebindTo(resolution.address);
        return;
    }

    // The interface is gone, or no longer answers with exactly one address. The listener stops - it does not keep
    // serving the address it used to have, and it does not move to the wildcard, to loopback or to another
    // interface - but the user has not stopped, so the intent stays and the watcher keeps following this identity.
    shutdownRuntime();
    setBoundAddress(std::nullopt);
    setError(ErrorCode::TransportUnavailable, resolution.error);
    publishSnapshotNoexcept();  // StateChanged(Unavailable), with the reason visible
}

void AccessInstance::Impl::startInterfaceWatcher()
{
    if (!watcher)
        watcher = std::make_unique<InterfaceWatcher>([this] { reconcileBinding(); });
    watcher->start();
}

void AccessInstance::Impl::stopInterfaceWatcher()
{
    if (watcher)
        watcher->stop();
}

}  // namespace HyRemote::Runtime
