#ifndef HYRFBTRANSPORT_P_H
#define HYRFBTRANSPORT_P_H

#include <QByteArray>
#include <QHostAddress>
#include <QString>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <map>
#include <mutex>

#include <HyRemote/RemoteAccessExport.h>

#include "hyremote/core/transport.hpp"

namespace HyRemote::detail {

// What the RFB handshake must enforce. `password` is the credential read from the security descriptor: it is never
// logged, never copied into a diagnostic, and read only by the challenge/response verification. A build without the
// transport-security capability never reaches this path, because RemoteAccess refuses a secure profile there before
// any listener is opened.
// Transport-private cursor snapshot. Keeping this QtGui-free lets the
// QtCore-only wire tests include this header; the Runtime converts a QCursor
// into RGBA8888 before handing it to the worker thread.
struct RfbCursorSnapshot
{
    int width = 0;
    int height = 0;
    int hotspotX = 0;
    int hotspotY = 0;
    QByteArray rgba8888;
};

// x/y are the last remote pointer position in target framebuffer coordinates,
// or -1 when the viewer has not sent a pointer event yet. sourceWidth/sourceHeight
// are the remembered framebuffer dimensions, so callers can map physical RFB
// pixels to logical target coordinates. This lets the target resolve the cursor
// shape under the remote pointer instead of the local one.
using RfbCursorProvider =
    std::function<RfbCursorSnapshot(int x, int y, std::uint32_t sourceWidth, std::uint32_t sourceHeight)>;

// #589: optional server-side frame decorator. The Runtime installs it when an enabled watermark policy must be
// composited onto the outgoing picture; the transport calls it once per captured frame and reuses the result for
// every viewer, so the capture buffer stays untouched and a second viewer never sees a different picture.
//
// Invalid means fail-closed decoration failure, as before. WouldBlock is
// temporary actual protection allocation pressure: no old or raw picture
// may be sent as a new frame, but the requesting peers remain connected.
enum class RfbDecorationStatus { Completed, WouldBlock, Invalid };
struct RfbDecorationResult {
    RfbDecorationStatus status;
    // Preserve the meaning of existing private bool decorators and tests.
    RfbDecorationResult(bool ok) noexcept
        : status(ok ? RfbDecorationStatus::Completed : RfbDecorationStatus::Invalid) {}
    RfbDecorationResult(RfbDecorationStatus value) noexcept : status(value) {}
    operator bool() const noexcept { return status == RfbDecorationStatus::Completed; }
};
using RfbFrameDecorator =
    std::function<RfbDecorationResult(const hyremote::RemoteFrame &source,
                                      hyremote::RemoteFrame &decorated, QString &error)>;

// Private test observer for the actual server-side FBU write identity/time.
// It is not a presentation timestamp and not installed as public API.
using RfbUpdateWrittenObserver = std::function<void(
    std::uint64_t viewerId, std::uint64_t frameId, std::uint64_t seq,
    std::chrono::steady_clock::time_point)>;

// One mailbox per Runtime run, fed exclusively by actual worker admissions.
// At most one pending request per live client; no unbounded command queue. The
// RFB worker's existing client occupancy limit bounds entries.
class RfbClientDisconnectRequests
{
public:
    enum class ControlState { ViewOnly, GrantPending, Allowed, Pending, Revoked };
    explicit RfbClientDisconnectRequests(bool exclusive = false) : m_exclusive(exclusive) {}
    bool admit(const QString &id, bool controlEnabled)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_clients.emplace(id, Entry{false, controlEnabled && !m_exclusive ? ControlState::Allowed : ControlState::ViewOnly, controlEnabled}).second;
    }
    bool request(const QString &id)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_clients.find(id);
        if (it == m_clients.end() || it->second.disconnect)
            return false;
        it->second.disconnect = true;
        return true;
    }
    bool requested(const QString &id)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_clients.find(id);
        return it != m_clients.end() && it->second.disconnect;
    }
    bool requestControlGrant(const QString &id)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_clients.find(id);
        if (!m_exclusive || !m_owner.isEmpty() || it == m_clients.end()
            || it->second.disconnect || !it->second.controlEnabled
            || it->second.control != ControlState::ViewOnly)
            return false;
        m_owner = id;
        it->second.control = ControlState::GrantPending;
        return true;
    }
    // Only the actual worker may complete a queued grant.
    void completeControlGrant(const QString &id)
    {
        if (!m_exclusive)
            return;
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_clients.find(id);
        if (m_exclusive && m_owner == id && it != m_clients.end()
            && !it->second.disconnect && it->second.control == ControlState::GrantPending)
            it->second.control = ControlState::Allowed;
    }
    bool workerControlAllowed(const QString &id)
    {
        if (!m_exclusive)
            return true;
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_clients.find(id);
        return m_owner == id && it != m_clients.end()
            && !it->second.disconnect && it->second.control == ControlState::Allowed;
    }
    bool requestControlRevocation(const QString &id)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_clients.find(id);
        if (it == m_clients.end() || it->second.disconnect || (it->second.control != ControlState::Allowed
                && it->second.control != ControlState::GrantPending))
            return false;
        it->second.control = ControlState::Pending;
        return true;
    }
    bool controlRevocationRequested(const QString &id)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_clients.find(id);
        return it != m_clients.end() && it->second.control == ControlState::Pending;
    }
    void controlRevoked(const QString &id)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_clients.find(id);
        if (it != m_clients.end() && it->second.control == ControlState::Pending) {
            it->second.control = ControlState::Revoked;
            if (m_owner == id)
                m_owner.clear();
        }
    }
    QString controlState(const QString &id)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_clients.find(id);
        if (it == m_clients.end() || it->second.disconnect)
            return QStringLiteral("unavailable");
        switch (it->second.control) {
        case ControlState::ViewOnly: return QStringLiteral("view-only");
        case ControlState::GrantPending: return QStringLiteral("grant-pending");
        case ControlState::Allowed: return QStringLiteral("allowed");
        case ControlState::Pending: return QStringLiteral("pending");
        case ControlState::Revoked: return QStringLiteral("revoked");
        }
        return QStringLiteral("unavailable");
    }
    void retire(const QString &id)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_clients.erase(id);
    }
    // Admission retirement may precede actual socket disconnect and held
    // release. Preserve the exclusive owner's tombstone until the worker
    // completes that release, including any reentrant observers.
    void completeControlRetirement(const QString &id)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_owner == id)
            m_owner.clear();
    }
    void clear()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_clients.clear();
        m_owner.clear();
    }
private:
    std::mutex m_mutex;
    struct Entry { bool disconnect; ControlState control; bool controlEnabled; };
    const bool m_exclusive;
    QString m_owner;
    std::map<QString, Entry> m_clients;
};

struct RfbSecurityConfig
{
    bool vncAuthenticationRequired = false;
    bool remoteInputEnabled = false;
    // The target's physical framebuffer size, when known before the first
    // capture. RFB ServerInit must not deadlock waiting for a frame: a real
    // Viewer otherwise authenticates and then times out while the host waits
    // for capture demand that only a connected Viewer would create.
    std::uint16_t initialFramebufferWidth = 0;
    std::uint16_t initialFramebufferHeight = 0;
    // #790: only Shared Runtime with known target geometry and a producer that wakes
    // after ClientConnected may release the raw bootstrap pixels at zero clients.
    // Standalone RFB transports retain the old instant-reconnect semantics by default.
    bool releaseIdleFrameBuffers = false;
    // Shared Runtime demand edge, called after the raw frame is installed in
    // the shared mailbox while its mutex is still held. An already-queued worker
    // notification cannot observe the new frame before this edge invalidates
    // any older idle-trim ticket; ServerInit geometry is already available.
    std::function<void(bool usableForServerInit)> frameQueuedObserver;
    // Called after the RFB worker has dropped its local and shared raw-frame
    // references at zero viewers. The callback is issued under the frame-mailbox
    // mutex so a concurrent enqueue cannot overtake the release acknowledgement.
    std::function<void()> idleFrameBuffersReleased;
    QByteArray password;
    // Optional product hook for the current target cursor. Tests and custom
    // compositions may leave it empty and receive the portable arrow fallback.
    RfbCursorProvider cursorProvider;
    // Empty means "pixels exactly as captured". Non-empty installs the #589 server-side watermark.
    RfbFrameDecorator frameDecorator;
    // Private #789 feedback: whether the pixels actually served to an authenticated/normal
    // viewer changed since the previous observed frame, after watermark compositing.
    std::function<void(bool changed)> frameChangeObserver;
    // Private feedback from the RFB worker to the producer-backed Runtime:
    // true when no Normal viewer can consume another source frame: either
    // every viewer has no outstanding FBU/ContinuousUpdates demand, or all
    // viewers with demand are currently encoding / draining queued bytes.
    // Qt queued bytes are NOT a kernel ACK, network rate or Viewer paint.
    // Standalone/custom transports leave this unset and retain their pacing.
    std::function<void(bool blocked, bool noViewerUpdateDemand)> frameBackpressureObserver;
    // A Normal viewer's explicit non-incremental FBU request may warrant a
    // fresh source capture even if its previous network output is still queued.
    // This remains Runtime-private; standalone transports need no callback.
    std::function<void()> frameFullRefreshObserver;
    RfbUpdateWrittenObserver frameUpdateWrittenObserver;
    // Anonymous per-admission token, never the socket, credentials or trace identity.
    // Worker-only observation, immediately before the matching Core lifecycle event.
    // No user code or transport re-entry may run here.
    std::function<void(const QString &sessionId, bool connected)> clientSessionObserver;
    std::shared_ptr<RfbClientDisconnectRequests> clientDisconnectRequests;
};

// Creates the product's bounded, dependency-light RFB correctness transport. The concrete type is
// deliberately private to RemoteAccess: applications and hyremote-core only see hyremote::Transport.
// The private source-tree declaration is exported only so repository tests can link against the
// shared RemoteAccess DLL on Windows; it is not installed as part of the public SDK surface.
// Private repository test: queued-notification rejection and exception must
// release the single-flight token; not installed as product API.
HYREMOTE_REMOTEACCESS_EXPORT bool runRfbNotificationPostFailureRegression();
HYREMOTE_REMOTEACCESS_EXPORT bool runRfbSettleBoundaryRegression();
#if defined(HYREMOTE_ENABLE_PRIVATE_TEST_EXPORTS)
HYREMOTE_REMOTEACCESS_EXPORT bool runRfbWorkerRetirementRegression();
#endif

HYREMOTE_REMOTEACCESS_EXPORT std::unique_ptr<hyremote::Transport> createRfbTransport(
    const QHostAddress &listenAddress,
    quint16 port,
    const RfbSecurityConfig &security);

}  // namespace HyRemote::detail

#endif // HYRFBTRANSPORT_P_H
