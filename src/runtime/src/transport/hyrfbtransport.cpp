#include "transport/hyrfbtransport_p.h"

#include <QAbstractSocket>
#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUuid>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "hyremote/core/storage.hpp"
#include "detail/hyperfprobe_p.h"
#include "hyrfbdeliverystate_p.h"
#include "hyrfbtrle_p.h"

#ifdef HYREMOTE_HAS_TRANSPORT_SECURITY
// The VNC challenge/response primitive is compiled only when the transport-security capability is available, so the
// handshake includes it under the same condition: without OpenSSL the transport simply has no authentication to
// offer, and RemoteAccess refuses a secure profile before a listener is opened.
#include "hyvncauth_p.h"
#endif

namespace HyRemote::detail {
namespace {

constexpr int kMaxClients = 8;
constexpr int kHandshakeTimeoutMs = 3000;
// #158/#603 physical acceptance: RealVNC Viewer 7.15.1 asks the user to dismiss an "Unencrypted Connection"
// notice before it sends ClientInit, and measured 29.2 s on the release candidate. The version/security
// exchange is still bounded by kHandshakeTimeoutMs (a silent peer keeps dropping out at 3 s, which is what
// the bounded-occupancy tests expect); only the wait for ClientInit after a completed security exchange gets
// this wider, still finite window.
constexpr int kClientInitTimeoutMs = 30000;
// #158: Normal-phase occupancy bounds. Neither value is a generic idle timeout:
//  - the partial-message deadline only runs while an incomplete message is buffered, and every further
//    byte of progress restarts it;
//  - the usefulness deadline only runs until the client has produced its first complete Normal message,
//    so an already useful viewer is never expired for being idle or static.
constexpr int kOccupancySweepIntervalMs = 250;
constexpr qint64 kPartialMessageDeadlineMs = 5000;
constexpr qint64 kPostInitUsefulnessDeadlineMs = 10000;
using OccupancyClock = std::chrono::steady_clock;
// How long a failing handshake waits for its final SecurityResult to reach the client before the socket is aborted.
constexpr int kHandshakeFlushMs = 1000;
// #567: after a large ContinuousUpdates paint, hold immediately following large
// damage for this bounded window so a page transition is delivered as a small
// number of coalesced FBUs rather than one narrow band per captured frame.
// Default 0 keeps existing interaction latency unchanged until field evidence
// proves the window helps; the env override is clamped to keep the delay bounded.
constexpr int kLargeDamageSettleDefaultMs = 0;
constexpr int kLargeDamageSettleMaxMs = 200;
constexpr std::uint64_t kLargeDamageSettlePercent = 25;
constexpr qsizetype kMaxClientInputBytes = 256 * 1024;

int largeDamageSettleMsFromEnv()
{
    const char *value = std::getenv("HYREMOTE_RFB_LARGE_DAMAGE_SETTLE_MS");
    if (!value || !*value)
        return kLargeDamageSettleDefaultMs;
    char *end = nullptr;
    const long parsed = std::strtol(value, &end, 10);
    if (end == value || parsed < 0)
        return kLargeDamageSettleDefaultMs;
    return static_cast<int>(std::min<long>(parsed, kLargeDamageSettleMaxMs));
}
constexpr std::uint16_t kMaxEncodings = 1024;
constexpr std::uint32_t kMaxCutTextBytes = 64 * 1024;
constexpr std::size_t kMaxHeldKeys = 64;
constexpr std::size_t kKeyCodeCount = static_cast<std::size_t>(hyremote::KeyCode::F12) + 1U;
constexpr std::int32_t kEncodingRaw = 0;
constexpr std::int32_t kEncodingDesktopSize = -223;
// RFB Fence is an optional per-viewer capability, not a general application API.
constexpr std::int32_t kEncodingFence = -312;
constexpr std::int32_t kEncodingContinuousUpdates = -313;
constexpr std::int32_t kEncodingCursor = -239;
constexpr std::uint8_t kEnableContinuousUpdates = 150;
constexpr std::uint8_t kClientFence = 248;
constexpr std::uint8_t kMaxFencePayload = 64;
constexpr std::uint32_t kFenceRequest = 0x80000000U;
// Qt socket writes are buffered and Runtime input can be dispatched asynchronously.
// No Fence ordering mode is advertised until we can prove it across those boundaries.
// An empty-flags response still provides a bounded interoperable Fence round trip.
constexpr std::uint32_t kSupportedFenceFlags = 0U;

std::uint8_t byteAt(const QByteArray &data, qsizetype offset)
{
    return static_cast<std::uint8_t>(static_cast<unsigned char>(data.at(offset)));
}

std::uint16_t readU16(const QByteArray &data, qsizetype offset)
{
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(byteAt(data, offset)) << 8U)
                                      | byteAt(data, offset + 1));
}

std::uint32_t readU32(const QByteArray &data, qsizetype offset)
{
    return (static_cast<std::uint32_t>(byteAt(data, offset)) << 24U)
           | (static_cast<std::uint32_t>(byteAt(data, offset + 1)) << 16U)
           | (static_cast<std::uint32_t>(byteAt(data, offset + 2)) << 8U)
           | static_cast<std::uint32_t>(byteAt(data, offset + 3));
}

std::int32_t readS32(const QByteArray &data, qsizetype offset)
{
    return static_cast<std::int32_t>(readU32(data, offset));
}

void appendU16(QByteArray &data, std::uint16_t value)
{
    data.append(static_cast<char>((value >> 8U) & 0xffU));
    data.append(static_cast<char>(value & 0xffU));
}

void appendU32(QByteArray &data, std::uint32_t value)
{
    data.append(static_cast<char>((value >> 24U) & 0xffU));
    data.append(static_cast<char>((value >> 16U) & 0xffU));
    data.append(static_cast<char>((value >> 8U) & 0xffU));
    data.append(static_cast<char>(value & 0xffU));
}

void appendS32(QByteArray &data, std::int32_t value)
{
    appendU32(data, static_cast<std::uint32_t>(value));
}

struct PixelSpec
{
    std::uint8_t bitsPerPixel = 32;
    std::uint8_t depth = 24;
    bool bigEndian = false;
    bool trueColor = true;
    std::uint16_t redMax = 255;
    std::uint16_t greenMax = 255;
    std::uint16_t blueMax = 255;
    std::uint8_t redShift = 0;
    std::uint8_t greenShift = 8;
    std::uint8_t blueShift = 16;
};

PixelSpec nativePixelSpec()
{
    return {};
}

bool pixelSpecSupported(const PixelSpec &spec)
{
    if (!spec.trueColor || (spec.bitsPerPixel != 8 && spec.bitsPerPixel != 16
                            && spec.bitsPerPixel != 32)) {
        return false;
    }
    if (spec.redMax == 0 || spec.greenMax == 0 || spec.blueMax == 0)
        return false;

    const std::uint64_t limit = spec.bitsPerPixel == 32
                                    ? std::numeric_limits<std::uint32_t>::max()
                                    : ((std::uint64_t{1} << spec.bitsPerPixel) - 1U);
    const auto fits = [limit](std::uint16_t max, std::uint8_t shift) {
        return shift < 32U && (static_cast<std::uint64_t>(max) << shift) <= limit;
    };
    return fits(spec.redMax, spec.redShift) && fits(spec.greenMax, spec.greenShift)
           && fits(spec.blueMax, spec.blueShift);
}

bool nativeTrlePixelSpec(const PixelSpec &spec)
{
    const PixelSpec native = nativePixelSpec();
    return spec.bitsPerPixel == native.bitsPerPixel && spec.depth == native.depth
           && spec.bigEndian == native.bigEndian && spec.trueColor == native.trueColor
           && spec.redMax == native.redMax && spec.greenMax == native.greenMax
           && spec.blueMax == native.blueMax && spec.redShift == native.redShift
           && spec.greenShift == native.greenShift && spec.blueShift == native.blueShift;
}

// RealVNC commonly negotiates 32bpp LE BGRX (shifts 16/8/0). Since the source
// is RGBA8888 and all channel maxima are 255, scaleChannel is the identity;
// the Raw payload is exactly B,G,R,0. This is a byte-order property, not a
// host-endian assumption. Straight-alpha still needs the black-matte blend.
bool bgrxRawPixelSpec(const PixelSpec &spec)
{
    return spec.bitsPerPixel == 32 && spec.depth == 24 && !spec.bigEndian
           && spec.trueColor && spec.redMax == 255 && spec.greenMax == 255
           && spec.blueMax == 255 && spec.redShift == 16
           && spec.greenShift == 8 && spec.blueShift == 0;
}

void appendPixelSpec(QByteArray &data, const PixelSpec &spec)
{
    data.append(static_cast<char>(spec.bitsPerPixel));
    data.append(static_cast<char>(spec.depth));
    data.append(static_cast<char>(spec.bigEndian ? 1 : 0));
    data.append(static_cast<char>(spec.trueColor ? 1 : 0));
    appendU16(data, spec.redMax);
    appendU16(data, spec.greenMax);
    appendU16(data, spec.blueMax);
    data.append(static_cast<char>(spec.redShift));
    data.append(static_cast<char>(spec.greenShift));
    data.append(static_cast<char>(spec.blueShift));
    data.append("\0\0\0", 3);
}

std::optional<PixelSpec> parsePixelSpec(const QByteArray &message)
{
    if (message.size() < 20)
        return std::nullopt;
    PixelSpec spec;
    spec.bitsPerPixel = byteAt(message, 4);
    spec.depth = byteAt(message, 5);
    spec.bigEndian = byteAt(message, 6) != 0;
    spec.trueColor = byteAt(message, 7) != 0;
    spec.redMax = readU16(message, 8);
    spec.greenMax = readU16(message, 10);
    spec.blueMax = readU16(message, 12);
    spec.redShift = byteAt(message, 14);
    spec.greenShift = byteAt(message, 15);
    spec.blueShift = byteAt(message, 16);
    if (!pixelSpecSupported(spec))
        return std::nullopt;
    return spec;
}

std::uint32_t scaleChannel(std::uint8_t value, std::uint16_t max)
{
    return (static_cast<std::uint32_t>(value) * static_cast<std::uint32_t>(max) + 127U) / 255U;
}

void packEncodedPixel(std::uint8_t *out,
                      std::uint8_t r,
                      std::uint8_t g,
                      std::uint8_t b,
                      const PixelSpec &spec)
{
    const std::uint32_t value = (scaleChannel(r, spec.redMax) << spec.redShift)
                                | (scaleChannel(g, spec.greenMax) << spec.greenShift)
                                | (scaleChannel(b, spec.blueMax) << spec.blueShift);
    const int bytesPerPixel = spec.bitsPerPixel / 8;
    if (spec.bigEndian) {
        for (int i = bytesPerPixel - 1; i >= 0; --i)
            *out++ = static_cast<std::uint8_t>((value >> (i * 8)) & 0xffU);
    } else {
        for (int i = 0; i < bytesPerPixel; ++i)
            *out++ = static_cast<std::uint8_t>((value >> (i * 8)) & 0xffU);
    }
}

// Cursor pixels use the same RFB channel scaling/byte order, but their
// payloads are tiny and retain the existing append-style framing.
void appendEncodedPixel(QByteArray &out,
                        std::uint8_t r,
                        std::uint8_t g,
                        std::uint8_t b,
                        const PixelSpec &spec)
{
    std::uint8_t bytes[4]{};
    packEncodedPixel(bytes, r, g, b, spec);
    out.append(reinterpret_cast<const char *>(bytes), spec.bitsPerPixel / 8);
}

hyremote::KeyCode keyCodeFromKeysym(std::uint32_t keysym)
{
    using hyremote::KeyCode;
    switch (keysym) {
    case 0xff0d:
    case 0xff8d:  // XK_KP_Enter
        return KeyCode::Enter;
    case 0xff1b:
        return KeyCode::Escape;
    case 0xff09:
    case 0xff89:  // XK_KP_Tab
        return KeyCode::Tab;
    case 0xff08:
        return KeyCode::Backspace;
    case 0xffff:
    case 0xff9f:  // XK_KP_Delete
        return KeyCode::DeleteForward;
    case 0xff63:
    case 0xff9e:  // XK_KP_Insert
        return KeyCode::Insert;
    case 0xff50:
    case 0xff95:  // XK_KP_Home
        return KeyCode::Home;
    case 0xff57:
    case 0xff9c:  // XK_KP_End
        return KeyCode::End;
    case 0xff55:
    case 0xff9a:  // XK_KP_Prior
        return KeyCode::PageUp;
    case 0xff56:
    case 0xff9b:  // XK_KP_Next
        return KeyCode::PageDown;
    case 0xff51:
    case 0xff96:  // XK_KP_Left
        return KeyCode::ArrowLeft;
    case 0xff52:
    case 0xff97:  // XK_KP_Up
        return KeyCode::ArrowUp;
    case 0xff53:
    case 0xff98:  // XK_KP_Right
        return KeyCode::ArrowRight;
    case 0xff54:
    case 0xff99:  // XK_KP_Down
        return KeyCode::ArrowDown;
    case 0x20:
    case 0xff80:  // XK_KP_Space
        return KeyCode::Space;
    case 0xffe1:
    case 0xffe2:
        return KeyCode::Shift;
    case 0xffe3:
    case 0xffe4:
        return KeyCode::Control;
    case 0xffe9:
    case 0xffea:
        return KeyCode::Alt;
    case 0xffe7:
    case 0xffe8:
        return KeyCode::Meta;
    case 0xffe5:
        return KeyCode::CapsLock;
    case 0xff7f:
        return KeyCode::NumLock;
    default:
        break;
    }

    if (keysym >= '0' && keysym <= '9')
        return static_cast<KeyCode>(static_cast<int>(KeyCode::Digit0) + keysym - '0');
    if (keysym >= 0xffb0 && keysym <= 0xffb9)  // XK_KP_0..XK_KP_9
        return static_cast<KeyCode>(static_cast<int>(KeyCode::Digit0) + keysym - 0xffb0);
    if (keysym >= 'A' && keysym <= 'Z')
        return static_cast<KeyCode>(static_cast<int>(KeyCode::A) + keysym - 'A');
    if (keysym >= 'a' && keysym <= 'z')
        return static_cast<KeyCode>(static_cast<int>(KeyCode::A) + keysym - 'a');
    if (keysym >= 0xffbe && keysym <= 0xffc9)
        return static_cast<KeyCode>(static_cast<int>(KeyCode::F1) + keysym - 0xffbe);
    return KeyCode::Unknown;
}

std::optional<hyremote::InputModifier> modifierForKey(hyremote::KeyCode key)
{
    using hyremote::InputModifier;
    using hyremote::KeyCode;
    switch (key) {
    case KeyCode::Shift:
        return InputModifier::Shift;
    case KeyCode::Control:
        return InputModifier::Control;
    case KeyCode::Alt:
        return InputModifier::Alt;
    case KeyCode::Meta:
        return InputModifier::Meta;
    case KeyCode::CapsLock:
        return InputModifier::CapsLock;
    case KeyCode::NumLock:
        return InputModifier::NumLock;
    default:
        return std::nullopt;
    }
}

hyremote::InputModifiers modifiersForHeldKeysyms(const std::vector<std::uint32_t> &heldKeysyms)
{
    hyremote::InputModifiers result = 0U;
    for (const std::uint32_t keysym : heldKeysyms) {
        if (const auto modifier = modifierForKey(keyCodeFromKeysym(keysym)))
            result |= hyremote::modifierMask(*modifier);
    }
    return result;
}

std::string utf8ForKeysym(std::uint32_t keysym)
{
    std::uint32_t cp = 0;
    if (keysym >= 0xffb0 && keysym <= 0xffb9)  // XK_KP_0..XK_KP_9
        cp = static_cast<std::uint32_t>('0') + (keysym - 0xffb0);
    else if (keysym == 0xffae)  // XK_KP_Decimal
        cp = '.';
    else if (keysym == 0xffab)  // XK_KP_Add
        cp = '+';
    else if (keysym == 0xffad)  // XK_KP_Subtract
        cp = '-';
    else if (keysym == 0xffaa)  // XK_KP_Multiply
        cp = '*';
    else if (keysym == 0xffaf)  // XK_KP_Divide
        cp = '/';
    else if (keysym == 0xffbd)  // XK_KP_Equal
        cp = '=';
    else if (keysym == 0xffac)  // XK_KP_Separator
        cp = ',';
    else if (keysym == 0xff80)  // XK_KP_Space
        cp = ' ';
    else if (keysym >= 0x20 && keysym <= 0x7e)
        cp = keysym;
    else if (keysym >= 0xa0 && keysym <= 0xff)
        cp = keysym;
    else if ((keysym & 0xff000000U) == 0x01000000U)
        cp = keysym & 0x00ffffffU;
    else
        return {};

    if (cp > 0x10ffffU || (cp >= 0xd800U && cp <= 0xdfffU))
        return {};

    std::string out;
    if (cp <= 0x7fU) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7ffU) {
        out.push_back(static_cast<char>(0xc0U | (cp >> 6U)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3fU)));
    } else if (cp <= 0xffffU) {
        out.push_back(static_cast<char>(0xe0U | (cp >> 12U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3fU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3fU)));
    } else {
        out.push_back(static_cast<char>(0xf0U | (cp >> 18U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 12U) & 0x3fU)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3fU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3fU)));
    }
    return out;
}

struct SharedFrameState
{
    std::mutex mutex;
    std::optional<hyremote::RemoteFrame> latest;
    bool notificationPending = false;
};

// Consume the one-shot notification and take the latest immutable snapshot in
// the SAME critical section. A producer that enqueues afterwards owns a new
// notification; one that enqueued before is already represented by `latest`.
std::optional<hyremote::RemoteFrame> takeNotifiedFrame(
    SharedFrameState &frames)
{
    std::lock_guard<std::mutex> lock(frames.mutex);
    // Copy the immutable snapshot first: damage.regions is a vector, so a
    // failed copy must leave the one-shot notification token untouched.
    auto frame = frames.latest;
    frames.notificationPending = false;
    return frame;
}

// The producer has already set notificationPending=true. Returning false
// from the Qt queued invoke without rolling it back leaves all subsequent
// frames unnotified, because only frameAvailable() normally clears the flag.
// On either rejection or allocation exception, release the one-shot token
// and let the caller escalate through Core's transport failure boundary.
template<typename Post>
bool postFrameNotification(SharedFrameState &frames, Post &&post) noexcept
{
    try {
        if (std::forward<Post>(post)())
            return true;
    } catch (...) {}
    std::lock_guard<std::mutex> lock(frames.mutex);
    frames.notificationPending = false;
    return false;
}

enum class ClientPhase {
    AwaitVersion,
    AwaitSecurityChoice,
    AwaitAuthResponse,
    AwaitClientInit,
    AwaitInitialFrame,
    Normal,
    Retiring,
};

enum class ClientEncoding {
    Raw,
    Trle,
};

// #967: one FramebufferUpdate can be shared by Viewers whose wire contract is
// byte-for-byte identical. Fixed-SHA CPU evidence (docs/internal/evidence/
// 962-realvnc-matrix-4eb45ec) shows 1 Viewer = 41 encodes / 15.1 MiB and
// 2 Viewers = 82 encodes / 30.2 MiB over the same 40 s window at essentially
// the same capture count: each extra Viewer repeats the whole-frame pixel
// conversion, TRLE palette work and the multi-MiB QByteArray allocation for
// the SAME served frame. The key below covers every input that can change a
// wire byte; the cache never crosses a served frame or a zero-viewer edge.
inline bool sameRfbPixelSpec(const PixelSpec &a, const PixelSpec &b) noexcept
{
    return a.bitsPerPixel == b.bitsPerPixel && a.depth == b.depth
           && a.bigEndian == b.bigEndian && a.trueColor == b.trueColor
           && a.redMax == b.redMax && a.greenMax == b.greenMax
           && a.blueMax == b.blueMax && a.redShift == b.redShift
           && a.greenShift == b.greenShift && a.blueShift == b.blueShift;
}

struct SharedFramebufferUpdate
{
    // Strong reference: a bare pointer can be recycled by a newer frame (ABA)
    // and make an old encoded FBU look valid for new pixels.
    std::shared_ptr<const hyremote::FrameStorage> storage;
    PixelSpec pixels{};
    ClientEncoding encoding = ClientEncoding::Raw;
    bool resized = false;
    std::uint16_t width = 0;
    std::uint16_t height = 0;
    hyremote::PixelFormat pixelFormat = hyremote::PixelFormat::Unknown;
    hyremote::AlphaMode alphaMode = hyremote::AlphaMode::Opaque;
    std::vector<RfbRect> rects;
    QByteArray bytes;

    bool matches(const std::shared_ptr<const hyremote::FrameStorage> &source,
                 const PixelSpec &spec, ClientEncoding preferred, bool isResized,
                 std::uint16_t frameWidth, std::uint16_t frameHeight,
                 hyremote::PixelFormat format, hyremote::AlphaMode alpha,
                 const std::vector<RfbRect> &damageRects) const noexcept
    {
        return storage == source && sameRfbPixelSpec(pixels, spec)
               && encoding == preferred && resized == isResized
               && width == frameWidth && height == frameHeight
               && pixelFormat == format && alphaMode == alpha
               && rects == damageRects && !bytes.isEmpty();
    }
};

struct ClientState
{
    QPointer<QTcpSocket> socket;
    std::uint64_t traceViewerId = 0; // local per-listener connection identity
    std::uint64_t traceUpdateSeq = 0; // local sequence, never transmitted
    std::chrono::steady_clock::time_point traceLastUpdate{};
    std::chrono::steady_clock::time_point traceWriteStarted{};
    std::uint64_t tracePendingFrameId = 0;
    std::uint64_t tracePendingSeq = 0;
    qint64 tracePendingBytes = 0;
    qint64 traceBytesWritten = 0;
    bool tracePendingDrain = false;

    // A synthetic ContinuousUpdates request may not bypass this Viewer's
    // large-damage settle deadline through bytesWritten/Enable wakeups.
    // Explicit full/incremental requests have continuousRequestArmed=false
    // and stay immediate; the shared timer owns the deferred wakeup.
    bool shouldHoldSettledContinuous() const noexcept
    {
        return settleDeferred
            && settleDeadline.time_since_epoch().count() != 0
            && std::chrono::steady_clock::now() < settleDeadline
            && continuousRequestArmed
            && delivery.hasOutstandingIncrementalRequest();
    }

    void noteFramebufferWrite(bool largeDamage,
                              std::chrono::steady_clock::time_point writtenAt) noexcept
    {
        if (largeDamage)
            lastLargeUpdateSentAt = writtenAt;
    }

    ClientPhase phase = ClientPhase::AwaitVersion;
    QByteArray input;
    // The fresh random challenge this connection was given, kept only until its response is verified.
    QByteArray authChallenge;
    PixelSpec pixels = nativePixelSpec();
    bool supportsDesktopSize = false;
    bool supportsFence = false;
    bool supportsContinuousUpdates = false;
    bool supportsCursor = false;
    QByteArray cursorSignature;
    qint64 lastCursorPollMs = -1;
    bool continuousEnabled = false;
    bool continuousRequestArmed = false;
    // After DesktopSize, only a fresh explicit full request can resume pixels.
    bool awaitingResizeRefresh = false;
    RfbRect continuousRegion;
    ClientEncoding preferredEncoding = ClientEncoding::Raw;
    RfbUpdateState delivery;
    std::chrono::steady_clock::time_point lastLargeUpdateSentAt{};
    std::chrono::steady_clock::time_point settleDeadline{};
    bool settleDeferred = false;
    std::uint16_t framebufferWidth = 0;
    std::uint16_t framebufferHeight = 0;
    std::uint8_t buttonMask = 0;
    hyremote::InputModifiers modifiers = 0U;
    std::vector<std::uint32_t> heldKeysyms;
    hyremote::InputViewport lastPointerViewport;
    std::uint16_t lastPointerX = 0;
    std::uint16_t lastPointerY = 0;
    bool pointerPositionKnown = false;
    bool connectedEventSent = false;
    bool controlRevoked = false;
    QString anonymousSessionId;
    // #158 occupancy bookkeeping. Timestamps are only read by the synchronous sweep, never retained by a
    // queued callback, so a client that disconnects in between cannot be observed through a raw pointer.
    bool partialMessagePending = false;
    OccupancyClock::time_point partialMessageSince{};
    OccupancyClock::time_point normalEnteredAt{};
    bool producedUsefulMessage = false;
    bool expiryScheduled = false;
};

struct ButtonBit
{
    std::uint8_t bit;
    hyremote::PointerButton button;
};

static constexpr std::array<ButtonBit, 3> kButtons{{
    {0x01, hyremote::PointerButton::Left},
    {0x02, hyremote::PointerButton::Middle},
    {0x04, hyremote::PointerButton::Right},
}};

class RfbWorker final : public QObject
{
public:
    RfbWorker(QHostAddress address,
              quint16 port,
              RfbSecurityConfig security,
              std::shared_ptr<SharedFrameState> frames,
              hyremote::InputHandler onInput,
              hyremote::TransportEventHandler onEvent)
        : m_address(std::move(address))
        , m_port(port)
        , m_security(std::move(security))
        , m_frames(std::move(frames))
        , m_onInput(std::move(onInput))
        , m_onEvent(std::move(onEvent))
    {
        m_largeDamageSettleMs = largeDamageSettleMsFromEnv();
    }

    ~RfbWorker() override
    {
        // QThread::quit() can overtake a queued shutdown (including the
        // worker-side stop path). Deferred deletion still runs on the worker
        // before thread join completes. Retire only actual admissions left
        // in this worker; normal disconnect/shutdown removed their entries.
        // Do not re-enter Core, input or transport callbacks during deletion.
        for (const auto &entry : m_clients) {
            if (entry.second->connectedEventSent)
                publishClientSession(entry.second->anonymousSessionId, false);
        }
    }

#if defined(HYREMOTE_ENABLE_PRIVATE_TEST_EXPORTS)
    // Seed deterministic membership to isolate actual Qt retirement from the
    // separate real authenticated wire test. No production caller/export.
    bool serverInitWriteFailureFixture()
    {
        auto *socket = new QTcpSocket(this);
        auto client = std::make_unique<ClientState>();
        client->socket = socket;
        client->phase = ClientPhase::AwaitClientInit;
        auto *state = client.get();
        m_clients.emplace(socket, std::move(client));
        sendServerInit(*state); // real unconnected QTcpSocket::write fails.
        return state->phase == ClientPhase::Retiring && !state->connectedEventSent
            && state->anonymousSessionId.isEmpty();
    }

    void seedRetirementFixture()
    {
        for (int i = 0; i < 4; ++i) {
            auto *socket = new QTcpSocket(this);
            auto client = std::make_unique<ClientState>();
            client->socket = socket;
            // Independently exclude an unannounced entry with a nonempty ID
            // and an announced entry without a valid ID.
            client->connectedEventSent = i != 2;
            client->anonymousSessionId = i != 3 ? QStringLiteral("retirement-%1").arg(i) : QString{};
            m_clients.emplace(socket, std::move(client));
        }
    }
#endif

    bool startServer()
    {
        if (m_server)
            return false;
        m_traceUpdates = std::getenv("HYREMOTE_RFB_TRACE_UPDATES") != nullptr;
        m_settleTimer = new QTimer(this);
        m_settleTimer->setSingleShot(true);
        connect(m_settleTimer, &QTimer::timeout, this, [this] { flushSettledUpdates(); });
        m_server = new QTcpServer(this);
        m_server->setMaxPendingConnections(kMaxClients);
        connect(m_server, &QTcpServer::newConnection, this, [this] { acceptPendingClients(); });
        if (!m_server->listen(m_address, m_port)) {
            m_server->deleteLater();
            m_server = nullptr;
            return false;
        }
        startOccupancySweep();
        return true;
    }

    void beginStopping() noexcept
    {
        // Suppress further callbacks during a worker-side stop without clearing
        // the installed handlers from inside one of those handlers.
        m_stopping = true;
        if (m_security.clientDisconnectRequests)
            m_security.clientDisconnectRequests->clear();
    }

    void shutdown()
    {
        beginStopping();
        if (m_settleTimer)
            m_settleTimer->stop();
        if (m_occupancySweep)
            m_occupancySweep->stop();
        if (m_server)
            m_server->close();

        for (auto &entry : m_clients) {
            if (entry.second->connectedEventSent)
                publishClientSession(entry.second->anonymousSessionId, false);
            QTcpSocket *socket = entry.first;
            QObject::disconnect(socket, nullptr, this, nullptr);
            socket->abort();
            socket->deleteLater();
        }
        m_clients.clear();
        publishCaptureBackpressure();
        m_observedFrame.reset();
        m_sharedUpdate.reset();
        m_lastComparedFrameUnchanged = false;
        m_decorationFailed = false;
        m_keyHolderCounts.fill(0);
        m_buttonHolderCounts.fill(0);
        m_onInput = {};
        m_onEvent = {};
    }

    void publishCaptureBackpressure()
    {
        if (!m_security.frameBackpressureObserver)
            return;
        bool haveNormalViewer = false;
        bool anyReadyForFreshFrame = false;
        bool allNoDemandAndDrained = true;
        for (const auto &entry : m_clients) {
            const ClientState &client = *entry.second;
            if (client.phase != ClientPhase::Normal || !client.socket)
                continue;
            haveNormalViewer = true;
            const bool readyToConsume =
                client.socket != m_encodingSocket && client.socket->bytesToWrite() == 0;
            const bool requested = client.delivery.hasOutstandingRequest();
            if (requested || !readyToConsume)
                allNoDemandAndDrained = false;
            // One fast requesting viewer keeps shared capture active even if
            // other viewers are still decoding/receiving their prior update.
            if (requested && readyToConsume)
                anyReadyForFreshFrame = true;
        }
        const bool blocked = haveNormalViewer && !anyReadyForFreshFrame;
        const bool noDemand = blocked && allNoDemandAndDrained;
        if (blocked == m_backpressureReported && noDemand == m_noDemandReported)
            return;
        m_backpressureReported = blocked;
        m_noDemandReported = noDemand;
        m_security.frameBackpressureObserver(blocked, noDemand);
    }

    std::size_t normalViewerCount() const
    {
        return static_cast<std::size_t>(std::count_if(
            m_clients.begin(), m_clients.end(), [](const auto &entry) {
                return entry.second->phase == ClientPhase::Normal;
            }));
    }

    void releaseIdleFrameCaches()
    {
        // Caller MUST hold the product opt-in: standalone transports must retain
        // their last observed/marked pixels for immediate first-FBU and exact
        // incremental damage, even when no Viewer is connected.
        m_observedFrame.reset();
        m_sharedUpdate.reset();
        m_lastComparedFrameUnchanged = false;
        std::lock_guard<std::mutex> lock(m_frames->mutex);
        m_frames->latest.reset();
        // Keep the mailbox locked until the scheduler has its release
        // acknowledgement. A concurrent enqueue then calls frameQueuedObserver
        // only after this ticket exists, invalidating it before any later trim.
        if (m_security.idleFrameBuffersReleased) {
            try {
                m_security.idleFrameBuffersReleased();
            } catch (...) {
                // A diagnostic/maintenance observer must never break RFB delivery.
            }
        }
    }

    void frameAvailable()
    {
        // A new served frame invalidates the shared encoded bytes. The cache
        // never outlives one frame, one disconnect or one stop.
        m_sharedUpdate.reset();
        auto frame = takeNotifiedFrame(*m_frames);
        if (!frame)
            return;
        HYREMOTE_P1_TRACE_FRAME(RfbObserved, *frame, 0);
        // Last valid frame geometry survives even if its raw pixel storage does not.
        if (frame->geometry.size.width > 0 && frame->geometry.size.height > 0
            && frame->geometry.size.width <= std::numeric_limits<std::uint16_t>::max()
            && frame->geometry.size.height <= std::numeric_limits<std::uint16_t>::max()) {
            m_security.initialFramebufferWidth
                = static_cast<std::uint16_t>(frame->geometry.size.width);
            m_security.initialFramebufferHeight
                = static_cast<std::uint16_t>(frame->geometry.size.height);
        }

        // #790/#609: producer-backed Runtime intentionally discards frame
        // pixels when no Viewer is connected. Do that BEFORE allocating
        // and painting the (possibly multi-MB) server-side watermark: the
        // old ordering generated a complete decorated frame and dropped it
        // immediately. Geometry above is retained for RFB ServerInit.
        //
        // Standalone transports are NOT opted in; they still retain a
        // decorated bootstrap for immediate reconnect. Once a Viewer joins,
        // the Runtime's capture-demand edge supplies a fresh frame and
        // normal fail-closed watermark validation applies before any pixels
        // reach RFB. Only the RFB worker thread owns m_clients.
        if (m_clients.empty() && m_security.releaseIdleFrameBuffers) {
            // Drop this local snapshot before clearing the shared mailbox and
            // acknowledging the release; otherwise malloc_trim could run while
            // this last shared_ptr still owns the captured pixels.
            frame.reset();
            releaseIdleFrameCaches();
            return;
        }

        // #589: compose once per captured frame, on the transport thread, and let every viewer share the same
        // decorated picture. Without a decorator this stays the capture frame itself, so the disabled path keeps
        // its current cost (no copy, no paint).
        std::optional<hyremote::RemoteFrame> served;
        if (m_security.frameDecorator) {
            hyremote::RemoteFrame decorated;
            QString decorationError;
            const auto result = m_security.frameDecorator(*frame, decorated, decorationError);
            if (result.status == RfbDecorationStatus::WouldBlock) {
                // No new protected picture: stop all NEW sends of any old
                // baseline, but keep clients and their actual update demand.
                // Bytes already submitted to Qt cannot be taken back here.
                m_observedFrame.reset();
                m_sharedUpdate.reset();
                m_lastComparedFrameUnchanged = false;
                for (auto &entry : m_clients) {
                    auto &client = *entry.second;
                    client.settleDeferred = false;
                    client.settleDeadline = {};
                    client.lastLargeUpdateSentAt = {};
                }
                armSettledUpdateTimer();
                publishCaptureBackpressure();
                return; // next successful protected frame forces full baseline
            }
            if (!result) {
                failDecoration(decorationError);
                return;
            }
            served = std::move(decorated);
            // The decorator is allowed to modify pixels OUTSIDE the source's
            // Damage::Regions hint (for instance a watermark at the opposite
            // corner or a DPR-driven overlay change). Adjacent FrameIds do
            // not make source regions authoritative for composed pixels.
            // Force a comparison of the actual served RGB without forcing a
            // full-screen RFB transmission: changedRfbTiles() will still
            // generate precise 64x64 visible-pixel damage.
            served->damage = hyremote::Damage::fullFrame();
        } else {
            served = frame;
        }

        const bool geometryChanged = !m_observedFrame
                                     || m_observedFrame->geometry.size.width
                                            != served->geometry.size.width
                                     || m_observedFrame->geometry.size.height
                                            != served->geometry.size.height;
        const bool hasNormalClient = std::any_of(
            m_clients.begin(), m_clients.end(), [](const auto &entry) {
                return entry.second->phase == ClientPhase::Normal;
            });
        std::optional<RfbDamageRegion> damage;
        if (hasNormalClient && !geometryChanged) {
            // Damage is measured on what viewers actually saw, including the watermark pixels, so a decorated
            // frame never reports "nothing changed" while the stream is missing an update.
            {
                HYREMOTE_P1_SCOPE(RfbCompare);
                damage = changedRfbTiles(m_observedFrame ? &*m_observedFrame : nullptr,
                                         *served, m_lastComparedFrameUnchanged);
            }
        }
        // Reset whenever there is no complete comparable frame (new client,
        // resize, unavailable capture, or all viewers disconnected). This is
        // a performance hint only, never a claim that Qt content is unchanged.
        m_lastComparedFrameUnchanged = hasNormalClient && !geometryChanged
                                      && damage && damage->empty();
        if (hasNormalClient)
            HYREMOTE_P1_TRACE_FRAME(RfbCompared, *served, 0);

        // Exact served-pixel equality is already computed for damage. Keep the
        // verdict until m_observedFrame is actually committed below: a
        // producer must not observe "changed" before the served identity it
        // refers to is the current mailbox baseline.
        const bool servedChanged =
            geometryChanged || !damage || !damage->empty();

        for (auto &entry : m_clients) {
            ClientState &client = *entry.second;
            if (client.phase == ClientPhase::AwaitInitialFrame)
                sendServerInit(client);
            if (client.phase != ClientPhase::Normal)
                continue;

            if (geometryChanged) {
                client.delivery.invalidateFull(served->geometry.size.width, served->geometry.size.height);
                client.settleDeferred = false;
                client.settleDeadline = {};
                client.lastLargeUpdateSentAt = {};
            } else if (damage) {
                client.delivery.accumulate(*damage);
            }
            // All automatic send paths share the actual selected-damage decision.
            // #567: encode the exact frame the damage was computed from.
            trySendUpdate(client, &*served);
        }
        armSettledUpdateTimer();
        m_observedFrame = *served;
        if (hasNormalClient && m_security.frameChangeObserver)
            m_security.frameChangeObserver(servedChanged);
    }

    // #589: a frame that cannot be decorated must never be replaced by the undecorated capture. Publish a fatal
    // transport failure and drop the viewers instead of quietly serving a watermark-free stream.
    void failDecoration(const QString &error)
    {
        if (m_decorationFailed)
            return;
        m_decorationFailed = true;
        m_observedFrame.reset();
        m_sharedUpdate.reset();
        m_lastComparedFrameUnchanged = false;

        // Drop the viewers with the same bookkeeping as an ordinary disconnect. Closing the sockets here without it
        // would skip releaseHeldInput() and the ClientDisconnected accounting, so a composition failure while a
        // viewer held a key or button could leave the host target holding that input until an explicit stop.
        std::vector<std::pair<QTcpSocket *, std::unique_ptr<ClientState>>> dropping;
        dropping.reserve(m_clients.size());
        for (auto &entry : m_clients)
            dropping.emplace_back(entry.first, std::move(entry.second));
        m_clients.clear();

        for (auto &entry : dropping) {
            QTcpSocket *socket = entry.first;
            ClientState &client = *entry.second;
            const bool announced = client.connectedEventSent;
            if (m_security.clientDisconnectRequests)
                m_security.clientDisconnectRequests->retire(client.anonymousSessionId);
            if (announced)
                releaseHeldInput(client);
            if (m_security.clientDisconnectRequests)
                m_security.clientDisconnectRequests->completeControlRetirement(client.anonymousSessionId);
            QObject::disconnect(socket, nullptr, this, nullptr);
            socket->abort();
            socket->deleteLater();
            if (announced) {
                publishClientSession(client.anonymousSessionId, false);
                publishEvent(hyremote::TransportEventCode::ClientDisconnected,
                             "RFB client disconnected");
            }
        }
        if (m_server)
            m_server->close();

        // Published last: a fatal transport event may synchronously stop this transport.
        publishEvent(hyremote::TransportEventCode::FatalFailure,
                     error.isEmpty() ? std::string("the server-side watermark could not be composed")
                                     : error.toUtf8().toStdString());
    }

private:
    void publishClientSession(const QString &id, bool connected) noexcept
    {
        if (id.isEmpty())
            return;
        try {
            if (!connected && m_security.clientDisconnectRequests)
                m_security.clientDisconnectRequests->retire(id);
            if (m_security.clientSessionObserver)
                m_security.clientSessionObserver(id, connected);
        }
        catch (...) { /* Diagnostics must not change transport admission. */ }
    }

    void publishEvent(hyremote::TransportEventCode code, const std::string &message)
    {
        if (m_stopping || !m_onEvent)
            return;
        try {
            m_onEvent(hyremote::TransportEvent{code, message});
        } catch (...) {
            // Transport callbacks are a boundary. Never unwind an application/Core exception into
            // the Qt network event loop.
        }
    }

    void publishInput(const hyremote::InputEvent &event)
    {
        if (m_stopping || !m_onInput)
            return;
        try {
            m_onInput(event);
        } catch (...) {
            publishEvent(hyremote::TransportEventCode::RecoverableFailure,
                         "remote input callback failed at the transport boundary");
        }
    }

    std::optional<hyremote::RemoteFrame> latestFrame() const
    {
        std::lock_guard<std::mutex> lock(m_frames->mutex);
        return m_frames->latest;
    }

    // The producer mailbox advances before frameAvailable() has necessarily
    // computed damage for the new frame. A Viewer request or socket drain must
    // only send pixels from the frame with committed damage. Using latestFrame
    // in this path could encode unprocessed pixels with older pending rects.
    std::optional<hyremote::RemoteFrame> servedFrame() const
    {
        return m_observedFrame;
    }

    hyremote::InputModifiers aggregateModifiers() const
    {
        hyremote::InputModifiers result = 0U;
        const auto include = [this, &result](hyremote::KeyCode key, hyremote::InputModifier modifier) {
            if (m_keyHolderCounts[static_cast<std::size_t>(key)] != 0U)
                result |= hyremote::modifierMask(modifier);
        };
        include(hyremote::KeyCode::Shift, hyremote::InputModifier::Shift);
        include(hyremote::KeyCode::Control, hyremote::InputModifier::Control);
        include(hyremote::KeyCode::Alt, hyremote::InputModifier::Alt);
        include(hyremote::KeyCode::Meta, hyremote::InputModifier::Meta);
        include(hyremote::KeyCode::CapsLock, hyremote::InputModifier::CapsLock);
        include(hyremote::KeyCode::NumLock, hyremote::InputModifier::NumLock);
        return result;
    }

    void acceptPendingClients()
    {
        while (m_server && m_server->hasPendingConnections()) {
            QTcpSocket *socket = m_server->nextPendingConnection();
            if (!socket)
                continue;
            if (static_cast<int>(m_clients.size()) >= kMaxClients) {
                publishEvent(hyremote::TransportEventCode::RecoverableFailure,
                             "RFB client rejected because the bounded client limit was reached");
                socket->abort();
                socket->deleteLater();
                continue;
            }

            socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
            // #158: the socket layer must not buffer more than the bounded protocol allowance either, so a
            // hostile peer cannot make Qt materialize a burst before the application-level check runs.
            socket->setReadBufferSize(kMaxClientInputBytes);
            auto client = std::make_unique<ClientState>();
            client->socket = socket;
            client->traceViewerId = ++m_nextTraceViewerId;
            ClientState *clientPtr = client.get();
            m_clients.emplace(socket, std::move(client));

            connect(socket, &QTcpSocket::readyRead, this, [this, socket] { readClient(socket); });
            connect(socket, &QTcpSocket::bytesWritten, this, [this, socket](qint64 written) {
                const auto it = m_clients.find(socket);
                if (it != m_clients.end()) {
                    ClientState &client = *it->second;
                    if (m_traceUpdates && client.tracePendingDrain) {
                        client.traceBytesWritten += written;
                        if (socket->bytesToWrite() == 0) {
                            const auto drainUs = std::chrono::duration_cast<std::chrono::microseconds>(
                                std::chrono::steady_clock::now() - client.traceWriteStarted).count();
                            std::fprintf(
                                stderr,
                                "HYREMOTE_RFB_DRAIN frame=%llu seq=%llu viewer=%llu bytes=%lld "
                                "bytes_written=%lld drain_us=%lld pending=0\n",
                                static_cast<unsigned long long>(client.tracePendingFrameId),
                                static_cast<unsigned long long>(client.tracePendingSeq),
                                static_cast<unsigned long long>(client.traceViewerId),
                                static_cast<long long>(client.tracePendingBytes),
                                static_cast<long long>(client.traceBytesWritten),
                                static_cast<long long>(drainUs));
                            client.tracePendingDrain = false;
                            client.tracePendingBytes = 0;
                            client.traceBytesWritten = 0;
                        }
                    }
                    // Notify the producer before a possible next FBU write:
                    // this drain is the chance to capture a fresher frame.
                    publishCaptureBackpressure();
                    trySendUpdate(client);
                    publishCaptureBackpressure();
                }
            });
            connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
                const auto it = m_clients.find(socket);
                if (it == m_clients.end())
                    return;
                ClientState &client = *it->second;
                if (m_traceUpdates && client.tracePendingDrain) {
                    std::fprintf(
                        stderr,
                        "HYREMOTE_RFB_DRAIN frame=%llu seq=%llu viewer=%llu bytes=%lld "
                        "bytes_written=%lld drain_us=-1 pending=%lld result=disconnected\n",
                        static_cast<unsigned long long>(client.tracePendingFrameId),
                        static_cast<unsigned long long>(client.tracePendingSeq),
                        static_cast<unsigned long long>(client.traceViewerId),
                        static_cast<long long>(client.tracePendingBytes),
                        static_cast<long long>(client.traceBytesWritten),
                        static_cast<long long>(socket->bytesToWrite()));
                    client.tracePendingDrain = false;
                }
                const bool announced = client.connectedEventSent;
                const QString sessionId = client.anonymousSessionId;
                if (m_security.clientDisconnectRequests)
                    m_security.clientDisconnectRequests->retire(sessionId);
                if (announced)
                    releaseHeldInput(*it->second);
                if (m_security.clientDisconnectRequests)
                    m_security.clientDisconnectRequests->completeControlRetirement(sessionId);
                m_clients.erase(it);
                socket->deleteLater();
                // #967 review P2: the shared encoded framebuffer is useful only
                // while at least two Normal Viewers can consume one frame.
                // Standalone transports deliberately KEEP raw bootstrap pixels
                // (releaseIdleFrameBuffers=false), so this cache must be dropped
                // independently of that raw-frame policy, including 2->1 and
                // 1->0 disconnects with no further published frames.
                if (normalViewerCount() < 2)
                    m_sharedUpdate.reset();
                publishCaptureBackpressure();
                if (m_clients.empty() && m_security.releaseIdleFrameBuffers) {
                    // 2→1 always retains, 1→0 releases true raw bytes only for
                    // a producer-backed Runtime which wakes on ClientConnected.
                    // The release callback latches the demand edge and trim ticket
                    // without invoking user observers; keep it before publishEvent,
                    // whose observers may synchronously stop this Runtime.
                    releaseIdleFrameCaches();
                }
                if (announced) {
                    publishClientSession(sessionId, false);
                    publishEvent(hyremote::TransportEventCode::ClientDisconnected,
                                 "RFB client disconnected");
                }
            });

            QPointer<QTcpSocket> guardedSocket(socket);
            QTimer::singleShot(kHandshakeTimeoutMs, this, [this, guardedSocket] {
                QTcpSocket *socket = guardedSocket.data();
                if (!socket)
                    return;
                const auto it = m_clients.find(socket);
                if (it == m_clients.end() || it->second->phase == ClientPhase::Normal
                    || it->second->phase == ClientPhase::AwaitClientInit
                    || it->second->phase == ClientPhase::AwaitInitialFrame
                    || it->second->phase == ClientPhase::Retiring)
                    return;
                protocolFailure(*it->second, "RFB client handshake timed out");
            });

            static constexpr char kVersion[] = "RFB 003.008\n";
            socket->write(kVersion, 12);
            clientPtr->phase = ClientPhase::AwaitVersion;
        }
    }

    // The worker is the authority for the retirement boundary. Fence
    // before any observer can enqueue more work, but defer socket abort:
    // disconnected() synchronously erases ClientState. Keep held state
    // until that actual disconnect balances input and membership once.
    void retireClient(ClientState &client,
                      std::optional<hyremote::TransportEventCode> error = {},
                      const char *message = "")
    {
        if (!client.socket || client.phase == ClientPhase::Retiring)
            return;
        client.phase = ClientPhase::Retiring;
        client.delivery.cancelRequest();
        client.continuousEnabled = false;
        client.continuousRequestArmed = false;
        client.settleDeferred = false;
        client.input.clear();
        client.authChallenge.clear();
        if (m_security.clientDisconnectRequests)
            m_security.clientDisconnectRequests->retire(client.anonymousSessionId);
        QPointer<QTcpSocket> guardedSocket(client.socket);
        if (error)
            publishEvent(*error, message);
        // Do not dereference client after publishing a possibly reentrant
        // event. Only the worker's guarded socket may be acted on later.
        QMetaObject::invokeMethod(
            this,
            [this, guardedSocket] {
                QTcpSocket *socket = guardedSocket.data();
                if (!socket || m_clients.find(socket) == m_clients.end())
                    return;
                socket->abort();
            }, Qt::QueuedConnection);
    }

    bool retirementPending(ClientState &client)
    {
        if (client.phase == ClientPhase::Normal && m_security.clientDisconnectRequests
            && m_security.clientDisconnectRequests->requested(client.anonymousSessionId))
            retireClient(client);
        return client.phase == ClientPhase::Retiring;
    }

    // Only the worker fences input and submits held releases. An owner
    // request never enters the input/transport callback while holding a lock.
    bool inputRevoked(ClientState &client)
    {
        if (m_stopping || retirementPending(client))
            return true;
        if (!client.controlRevoked && client.phase == ClientPhase::Normal
            && m_security.clientDisconnectRequests
            && m_security.clientDisconnectRequests->controlRevocationRequested(client.anonymousSessionId)) {
            client.controlRevoked = true; // fence before balancing the existing held state
            releaseHeldInput(client);
            if (!m_stopping)
                m_security.clientDisconnectRequests->controlRevoked(client.anonymousSessionId);
        }
        return client.controlRevoked || (m_security.clientDisconnectRequests
            && !m_security.clientDisconnectRequests->workerControlAllowed(client.anonymousSessionId));
    }

    void protocolFailure(ClientState &client, const char *message)
    {
        retireClient(client, hyremote::TransportEventCode::RecoverableFailure, message);
    }

    void authenticationRejected(ClientState &client, const char *message)
    {
        retireClient(client, hyremote::TransportEventCode::AuthenticationRejected, message);
    }

    void startOccupancySweep()
    {
        if (!m_occupancySweep) {
            m_occupancySweep = new QTimer(this);
            m_occupancySweep->setInterval(kOccupancySweepIntervalMs);
            connect(m_occupancySweep, &QTimer::timeout, this, [this] { sweepOccupancy(); });
        }
        m_occupancySweep->start();
    }

    // #158: one shared sweeper rather than one timer per client. It reads the live map synchronously and
    // never retains a client pointer across a queued callback; expiry goes through the same deferred abort
    // as every other protocol rejection, so slot and held-input release still happen exactly once in the
    // disconnected handler.
    void sweepOccupancy()
    {
        if (m_stopping || m_clients.empty())
            return;
        const auto now = OccupancyClock::now();
        const auto elapsedMs = [&now](const OccupancyClock::time_point &since) {
            return std::chrono::duration_cast<std::chrono::milliseconds>(now - since).count();
        };

        std::vector<std::pair<ClientState *, bool>> expired;
        for (auto &entry : m_clients) {
            ClientState &client = *entry.second;
            if (retirementPending(client) || client.phase != ClientPhase::Normal || client.expiryScheduled)
                continue;
            (void)inputRevoked(client);
            if (client.partialMessagePending
                && elapsedMs(client.partialMessageSince) >= kPartialMessageDeadlineMs) {
                client.expiryScheduled = true;
                expired.emplace_back(&client, true);
                continue;
            }
            if (!client.producedUsefulMessage
                && elapsedMs(client.normalEnteredAt) >= kPostInitUsefulnessDeadlineMs) {
                client.expiryScheduled = true;
                expired.emplace_back(&client, false);
                continue;
            }
            // Grant only at a clean worker receive boundary. Any already
            // buffered or incomplete message is consumed under the prior
            // view-only/pending policy; never discard arbitrary RFB bytes.
            // This is not a claim about packets still in flight on the wire.
            if (!m_stopping && client.phase == ClientPhase::Normal
                && !client.partialMessagePending && client.input.isEmpty() && client.socket
                && client.socket->bytesAvailable() == 0 && m_security.clientDisconnectRequests)
                m_security.clientDisconnectRequests->completeControlGrant(client.anonymousSessionId);
        }

        for (const auto &[client, partial] : expired) {
            protocolFailure(*client,
                            partial
                                ? "RFB client stopped mid-message past the bounded progress deadline"
                                : "RFB client produced no useful message within the bounded post-init deadline");
        }
    }

    // A stage that waits on the viewer or on capture still gets a finite window, so a connection that stalls
    // there cannot hold its slot forever.
    void armWaitingStageDeadline(ClientState &client, ClientPhase stage, const char *message)
    {
        QPointer<QTcpSocket> guarded(client.socket);
        QTimer::singleShot(kClientInitTimeoutMs, this, [this, guarded, stage, message] {
            QTcpSocket *socket = guarded.data();
            if (!socket)
                return;
            const auto it = m_clients.find(socket);
            if (it == m_clients.end() || it->second->phase != stage)
                return;
            protocolFailure(*it->second, message);
        });
    }

    void readClient(QTcpSocket *socket)
    {
        const auto it = m_clients.find(socket);
        if (it == m_clients.end())
            return;
        ClientState &client = *it->second;
        if (m_stopping || retirementPending(client))
            return;
        // #158: decide from the pending byte count before reading. Appending everything the socket holds and
        // checking the cap afterwards let a single burst be materialized above the documented allowance
        // first; the reject path must never be larger than the buffer it is protecting.
        const qsizetype pending = socket->bytesAvailable();
        if (pending <= 0)
            return;
        if (pending > kMaxClientInputBytes - client.input.size()) {
            protocolFailure(client, "RFB client input exceeded the bounded protocol buffer");
            return;
        }
        client.input += socket->readAll();
        processClient(client);

        // #158: only an incomplete Normal-phase message arms the progress deadline, and every byte of
        // progress restarts it. Completion (empty buffer) clears the condition.
        const bool partial = client.phase == ClientPhase::Normal && !client.input.isEmpty();
        client.partialMessagePending = partial;
        if (partial)
            client.partialMessageSince = OccupancyClock::now();
    }

    bool endContinuousUpdates(ClientState &client)
    {
        if (!client.socket)
            return false;
        // EndOfContinuousUpdates is a one-byte server-to-client message, not
        // a FramebufferUpdate pseudo-rectangle.
        if (client.socket->write(QByteArray(1, static_cast<char>(kEnableContinuousUpdates))) != 1) {
            protocolFailure(client, "RFB ContinuousUpdates acknowledgment write failed");
            return false;
        }
        return true;
    }

    void armContinuousRequest(ClientState &client)
    {
        if (!client.continuousEnabled || client.awaitingResizeRefresh
            || client.delivery.hasOutstandingRequest())
            return;
        client.delivery.request(true, client.continuousRegion);
        client.continuousRequestArmed = true;
    }

    bool sendFence(ClientState &client, std::uint32_t flags, const QByteArray &payload)
    {
        if (!client.socket)
            return false;
        QByteArray message;
        message.append(static_cast<char>(kClientFence));
        message.append("\0\0\0", 3);
        appendU32(message, flags & kSupportedFenceFlags);
        message.append(static_cast<char>(payload.size()));
        message += payload;
        if (client.socket->write(message) != message.size()) {
            protocolFailure(client, "RFB Fence response socket write failed");
            return false;
        }
        return true;
    }

    // #158: a Normal-phase message counts as useful only once it is fully consumed; partial progress never
    // satisfies the post-init usefulness deadline.
    static void consumeClientMessage(ClientState &client, qsizetype bytes)
    {
        client.input.remove(0, bytes);
        client.producedUsefulMessage = true;
    }

    void processClient(ClientState &client)
    {
        for (;;) {
            if (m_stopping || !client.socket || retirementPending(client))
                return;

            if (client.phase == ClientPhase::AwaitVersion) {
                if (client.input.size() < 12)
                    return;
                const QByteArray version = client.input.left(12);
                client.input.remove(0, 12);
                // #158: V1 speaks RFB 3.8 exactly. Accepting 3.7 as well would advertise a compatibility the
                // product does not qualify, and the rejection has to happen before a security-type list is
                // written so a 3.7 peer never sees a 3.8 negotiation.
                if (version != QByteArrayLiteral("RFB 003.008\n")) {
                    protocolFailure(client, "RFB client protocol version is unsupported; exact RFB 3.8 required");
                    return;
                }
#ifdef HYREMOTE_HAS_TRANSPORT_SECURITY
                const char security[] = {1, m_security.vncAuthenticationRequired ? char(2) : char(1)};
#else
                const char security[] = {1, 1};
#endif
                client.socket->write(security, 2);
                client.phase = ClientPhase::AwaitSecurityChoice;
                continue;
            }

            if (client.phase == ClientPhase::AwaitSecurityChoice) {
                if (client.input.size() < 1)
                    return;
                const std::uint8_t selected = byteAt(client.input, 0);
                client.input.remove(0, 1);
#ifdef HYREMOTE_HAS_TRANSPORT_SECURITY
                if (m_security.vncAuthenticationRequired) {
                    if (selected != 2) {
                        authenticationRejected(client,
                                               "RFB client did not select the configured authentication type");
                        return;
                    }
                    QString challengeError;
                    if (!generateVncAuthChallenge(client.authChallenge, challengeError)) {
                        protocolFailure(client, "the authentication challenge could not be generated");
                        return;
                    }
                    client.socket->write(client.authChallenge);
                    client.phase = ClientPhase::AwaitAuthResponse;
                    return;
                }
#endif
                if (selected != 1) {
                    protocolFailure(client, "RFB client rejected the supported security type");
                    return;
                }
                QByteArray result;
                appendU32(result, 0);
                client.socket->write(result);
                client.phase = ClientPhase::AwaitClientInit;
                armWaitingStageDeadline(client, ClientPhase::AwaitClientInit,
                                        "RFB client did not complete the handshake within the bounded ClientInit window");
                continue;
            }

#ifdef HYREMOTE_HAS_TRANSPORT_SECURITY
            if (client.phase == ClientPhase::AwaitAuthResponse) {
                if (client.input.size() < kVncAuthChallengeBytes)
                    return;
                const QByteArray response = client.input.left(kVncAuthChallengeBytes);
                client.input.remove(0, kVncAuthChallengeBytes);

                QString verifyError;
                if (!verifyVncAuthResponse(m_security.password, client.authChallenge, response, verifyError)) {
                    QByteArray failed;
                    appendU32(failed, 1);
                    if (client.socket) {
                        client.socket->write(failed);
                        client.socket->flush();
                        client.socket->waitForBytesWritten(kHandshakeFlushMs);
                    }
                    client.authChallenge.clear();
                    authenticationRejected(client,
                                           "RFB client failed the configured authentication");
                    return;
                }

                client.authChallenge.clear();
                QByteArray result;
                appendU32(result, 0);
                client.socket->write(result);
                client.phase = ClientPhase::AwaitClientInit;
                armWaitingStageDeadline(client, ClientPhase::AwaitClientInit,
                                        "RFB client did not complete the handshake within the bounded ClientInit window");
                continue;
            }
#endif

            if (client.phase == ClientPhase::AwaitClientInit) {
                if (client.input.size() < 1)
                    return;
                client.input.remove(0, 1);
                if (latestFrame() || (m_security.initialFramebufferWidth != 0
                                      && m_security.initialFramebufferHeight != 0))
                    sendServerInit(client);
                else {
                    client.phase = ClientPhase::AwaitInitialFrame;
                    armWaitingStageDeadline(client, ClientPhase::AwaitInitialFrame,
                                            "RFB client waited past the bounded initial-frame window");
                }
                continue;
            }

            if (client.phase == ClientPhase::AwaitInitialFrame)
                return;
            if (client.input.isEmpty())
                return;

            const std::uint8_t type = byteAt(client.input, 0);
            if (type == 0) {
                if (client.input.size() < 20)
                    return;
                const QByteArray message = client.input.left(20);
                consumeClientMessage(client, 20);
                const auto spec = parsePixelSpec(message);
                if (!spec) {
                    protocolFailure(client, "RFB client requested an unsupported pixel format");
                    return;
                }
                client.pixels = *spec;
                client.cursorSignature.clear();
                client.lastCursorPollMs = -1;
                // Wait for the current event batch to settle before writing the
                // cursor. This sends without an extra frame/input request, but
                // still lets a following SetPixelFormat choose the final format.
                scheduleCursor(client);
                continue;
            }

            if (type == 2) {
                if (client.input.size() < 4)
                    return;
                const std::uint16_t count = readU16(client.input, 2);
                if (count > kMaxEncodings) {
                    protocolFailure(client, "RFB client advertised too many encodings");
                    return;
                }
                const qsizetype size = 4 + static_cast<qsizetype>(count) * 4;
                if (client.input.size() < size)
                    return;
                client.supportsDesktopSize = false;
                const bool fenceWasSupported = client.supportsFence;
                const bool continuousWasSupported = client.supportsContinuousUpdates;
                client.supportsFence = false;
                client.supportsContinuousUpdates = false;
                client.supportsCursor = false;
                client.preferredEncoding = ClientEncoding::Raw;
                bool selectedEncoding = false;
                for (std::uint16_t i = 0; i < count; ++i) {
                    const std::int32_t encoding = readS32(
                        client.input, 4 + static_cast<qsizetype>(i) * 4);
                    if (encoding == kEncodingDesktopSize)
                        client.supportsDesktopSize = true;
                    if (encoding == kEncodingFence)
                        client.supportsFence = true;
                    if (encoding == kEncodingContinuousUpdates)
                        client.supportsContinuousUpdates = true;
                    if (encoding == kEncodingCursor)
                        client.supportsCursor = true;
                    // Raw is the universal fallback and some viewers list it
                    // before the compressed encoding they also support. Choose
                    // TRLE whenever it is advertised; otherwise fall back to
                    // Raw. The client's ordering must not force a multi-MB/s
                    // Raw stream when it can decode TRLE.
                    if (encoding == kRfbEncodingTrle) {
                        client.preferredEncoding = ClientEncoding::Trle;
                        selectedEncoding = true;
                    } else if (!selectedEncoding && encoding == kEncodingRaw) {
                        client.preferredEncoding = ClientEncoding::Raw;
                        selectedEncoding = true;
                    }
                }
                consumeClientMessage(client, size);
                client.cursorSignature.clear();
                // Wait for SetPixelFormat; the update path sends the cursor
                // for viewers that keep the native format.
                if (client.supportsFence && !fenceWasSupported
                    && !sendFence(client, 0U, {})) {
                    return;
                }
                if (client.supportsContinuousUpdates && !continuousWasSupported
                    && !endContinuousUpdates(client)) {
                    return;
                }
                if (!client.supportsContinuousUpdates && continuousWasSupported) {
                    client.continuousEnabled = false;
                    if (client.continuousRequestArmed)
                        client.delivery.cancelRequest();
                    client.continuousRequestArmed = false;
                }
                continue;
            }

            if (type == kEnableContinuousUpdates) {
                if (client.input.size() < 10)
                    return;
                if (!client.supportsContinuousUpdates) {
                    protocolFailure(client, "RFB client sent unnegotiated ContinuousUpdates");
                    return;
                }
                const bool enable = byteAt(client.input, 1) != 0;
                const RfbRect region{
                    static_cast<std::int32_t>(readU16(client.input, 2)),
                    static_cast<std::int32_t>(readU16(client.input, 4)),
                    static_cast<std::int32_t>(readU16(client.input, 6)),
                    static_cast<std::int32_t>(readU16(client.input, 8))};
                consumeClientMessage(client, 10);
                if (enable && region.empty()) {
                    protocolFailure(client, "RFB ContinuousUpdates requires a nonempty region");
                    return;
                }
                // The extension discards any older request-driven incremental
                // request even if the original region differs from the new area.
                // A pending explicit non-incremental refresh still has priority.
                if (client.continuousRequestArmed
                    || (enable && client.delivery.hasOutstandingIncrementalRequest())) {
                    client.delivery.cancelRequest();
                }
                client.continuousRequestArmed = false;
                client.continuousEnabled = enable;
                // Enable/disable replaces the old region and its settle window.
                client.settleDeferred = false;
                client.settleDeadline = {};
                armSettledUpdateTimer();
                if (enable) {
                    // The latest enable message replaces the active area.
                    client.continuousRegion = region;
                    armContinuousRequest(client);
                    publishCaptureBackpressure();
                    trySendUpdate(client);
                } else if (!endContinuousUpdates(client)) {
                    // A disable acknowledgment is mandatory even if already disabled.
                    return;
                }
                publishCaptureBackpressure();
                continue;
            }

            if (type == kClientFence) {
                if (client.input.size() < 9)
                    return;
                if (!client.supportsFence) {
                    protocolFailure(client, "RFB client sent an unnegotiated Fence message");
                    return;
                }
                const std::uint8_t length = byteAt(client.input, 8);
                if (length > kMaxFencePayload) {
                    protocolFailure(client, "RFB client Fence payload exceeded the bounded limit");
                    return;
                }
                const qsizetype size = 9 + static_cast<qsizetype>(length);
                if (client.input.size() < size)
                    return;
                const std::uint32_t flags = readU32(client.input, 4);
                const QByteArray payload = client.input.mid(9, length);
                consumeClientMessage(client, size);
                // Only the bounded request/response is supported. Do not echo
                // BlockBefore/BlockAfter/SyncNext: queued socket bytes do not prove
                // physical send order or downstream Qt input completion.
                // A later #371 slice must implement these modes before advertising them.
                if ((flags & kFenceRequest) != 0U && !sendFence(client, flags, payload))
                    return;
                continue;
            }

            if (type == 3) {
                if (client.input.size() < 10)
                    return;
                const bool incremental = byteAt(client.input, 1) != 0;
                if (client.continuousEnabled && incremental) {
                    // The extension suppresses request-driven incremental updates,
                    // but explicit full refreshes must still work.
                    consumeClientMessage(client, 10);
                    continue;
                }
                // The size notification consumed the previous request. Do not
                // send new-geometry pixels until the viewer explicitly refreshes.
                if (client.awaitingResizeRefresh && incremental) {
                    consumeClientMessage(client, 10);
                    continue;
                }
                client.awaitingResizeRefresh = false;
                client.continuousRequestArmed = false;
                if (!incremental) {
                    // An explicit full refresh is user-visible and never
                    // inherits a stale continuous-damage deferral.
                    client.settleDeferred = false;
                    client.settleDeadline = {};
                    armSettledUpdateTimer();
                }
                client.delivery.request(
                    incremental,
                    {static_cast<std::int32_t>(readU16(client.input, 2)),
                     static_cast<std::int32_t>(readU16(client.input, 4)),
                     static_cast<std::int32_t>(readU16(client.input, 6)),
                     static_cast<std::int32_t>(readU16(client.input, 8))});
                consumeClientMessage(client, 10);
                // This request is the transport's source-demand edge; wake a
                // producer that was correctly sleeping while no client asked
                // for a framebuffer update. A full request also gets a
                // one-shot capture even when the previous FBU is backlogged.
                publishCaptureBackpressure();
                if (!incremental && m_security.frameFullRefreshObserver)
                    m_security.frameFullRefreshObserver();
                trySendUpdate(client);
                continue;
            }

            if (type == 4) {
                if (client.input.size() < 8)
                    return;
                const bool pressed = byteAt(client.input, 1) != 0;
                const std::uint32_t keysym = readU32(client.input, 4);
                consumeClientMessage(client, 8);
                if (!inputRevoked(client) && !deliverKey(client, keysym, pressed))
                    return;
                continue;
            }

            if (type == 5) {
                if (client.input.size() < 6)
                    return;
                const std::uint8_t mask = byteAt(client.input, 1);
                const std::uint16_t x = readU16(client.input, 2);
                const std::uint16_t y = readU16(client.input, 4);
                consumeClientMessage(client, 6);
                if (!inputRevoked(client))
                    deliverPointer(client, mask, x, y);
                continue;
            }

            if (type == 6) {
                if (client.input.size() < 8)
                    return;
                const std::uint32_t length = readU32(client.input, 4);
                if (length > kMaxCutTextBytes) {
                    protocolFailure(client, "RFB client cut-text payload exceeded the bounded limit");
                    return;
                }
                const qsizetype size = 8 + static_cast<qsizetype>(length);
                if (client.input.size() < size)
                    return;
                consumeClientMessage(client, size);
                continue;
            }

            protocolFailure(client, "RFB client sent an unsupported protocol message");
            return;
        }
    }

    void sendServerInit(ClientState &client)
    {
        if (m_stopping || !client.socket)
            return;
        // Align ServerInit dimensions with the processed framebuffer whenever
        // one exists. The producer's newer queued resize is not yet a
        // deliverable picture. Initial startup still accepts latest as a
        // bootstrap geometry before the first frameAvailable() completes.
        const auto frame = m_observedFrame ? m_observedFrame : latestFrame();
        const auto width = frame ? frame->geometry.size.width : m_security.initialFramebufferWidth;
        const auto height = frame ? frame->geometry.size.height : m_security.initialFramebufferHeight;
        if (width == 0 || height == 0 || width > std::numeric_limits<std::uint16_t>::max()
            || height > std::numeric_limits<std::uint16_t>::max()) {
            protocolFailure(client, "RFB framebuffer geometry exceeds the protocol baseline");
            return;
        }

        QByteArray init;
        appendU16(init, static_cast<std::uint16_t>(width));
        appendU16(init, static_cast<std::uint16_t>(height));
        appendPixelSpec(init, nativePixelSpec());
        const QByteArray name = m_security.remoteInputEnabled
                                    ? QByteArray("HyRemote")
                                    : QByteArray("HyRemote (view-only)");
        appendU32(init, static_cast<std::uint32_t>(name.size()));
        init += name;
        if (client.socket->write(init) != init.size()) {
            protocolFailure(client, "RFB ServerInit socket write failed");
            return;
        }
        const auto anonymousSessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        if (m_security.clientDisconnectRequests) {
            bool registered = false;
            try { registered = m_security.clientDisconnectRequests->admit(anonymousSessionId, m_security.remoteInputEnabled); }
            catch (...) { /* Admission without a controllable ID is not allowed. */ }
            if (!registered) {
                protocolFailure(client, "RFB client admission registry unavailable");
                return;
            }
        }
        client.anonymousSessionId = anonymousSessionId;
        client.framebufferWidth = static_cast<std::uint16_t>(width);
        client.framebufferHeight = static_cast<std::uint16_t>(height);
        client.delivery.invalidateFull(width, height);
        client.phase = ClientPhase::Normal;
        client.normalEnteredAt = OccupancyClock::now();
        client.producedUsefulMessage = false;
        client.connectedEventSent = true;
        publishClientSession(client.anonymousSessionId, true);
        publishEvent(hyremote::TransportEventCode::ClientConnected, "RFB client connected");
        publishCaptureBackpressure();


    }

    RfbCursorSnapshot fallbackCursor() const
    {
        static constexpr const char *kCursorRows[16] = {
            "B...............",
            "BB..............",
            "BWB.............",
            "BWWB............",
            "BWWWB...........",
            "BWWWWB..........",
            "BWWWWWB.........",
            "BWWWWWWB........",
            "BWWWWWWWB.......",
            "BWWWWWWWWB......",
            "BWWWWWBBBB......",
            "BWWBWWB.........",
            "BWB.BWWB........",
            "BB..BWWB........",
            "B....BWWB.......",
            ".....BWWB.......",
        };

        RfbCursorSnapshot snapshot;
        snapshot.width = 16;
        snapshot.height = 16;
        snapshot.rgba8888.resize(16 * 16 * 4);
        snapshot.rgba8888.fill(char(0));
        for (int row = 0; row < 16; ++row) {
            for (int col = 0; col < 16; ++col) {
                const char cell = kCursorRows[row][col];
                if (cell == '.')
                    continue;
                const int offset = (row * 16 + col) * 4;
                const int channel = cell == 'W' ? 255 : 0;
                snapshot.rgba8888[offset] = static_cast<char>(channel);
                snapshot.rgba8888[offset + 1] = static_cast<char>(channel);
                snapshot.rgba8888[offset + 2] = static_cast<char>(channel);
                snapshot.rgba8888[offset + 3] = static_cast<char>(255);
            }
        }
        return snapshot;
    }

    void sendCursor(ClientState &client)
    {
        if (!client.socket || client.phase != ClientPhase::Normal || !client.supportsCursor)
            return;
        // RealVNC promotes its initial 8/16-bpp framebuffer to 32 bpp but
        // cannot parse the reduced CPIXEL cursor payload in between. Keep the
        // local cursor until the viewer is on the native 32-bpp format.
        if (client.pixels.bitsPerPixel != 32)
            return;

        RfbCursorSnapshot snapshot;
        if (m_security.cursorProvider) {
            snapshot = m_security.cursorProvider(
                client.pointerPositionKnown ? client.lastPointerX : -1,
                client.pointerPositionKnown ? client.lastPointerY : -1,
                client.framebufferWidth,
                client.framebufferHeight);
        }

        const qsizetype expectedBytes = static_cast<qsizetype>(snapshot.width) * snapshot.height * 4;
        if (snapshot.width <= 0 || snapshot.height <= 0 || snapshot.width > 256
            || snapshot.height > 256 || snapshot.rgba8888.size() != expectedBytes) {
            snapshot = fallbackCursor();
        }
        snapshot.hotspotX = std::clamp(snapshot.hotspotX, 0, snapshot.width - 1);
        snapshot.hotspotY = std::clamp(snapshot.hotspotY, 0, snapshot.height - 1);

        QByteArray signature;
        signature.append(reinterpret_cast<const char *>(&snapshot.hotspotX), sizeof(int));
        signature.append(reinterpret_cast<const char *>(&snapshot.hotspotY), sizeof(int));
        signature.append(snapshot.rgba8888);
        if (signature == client.cursorSignature)
            return;

        QByteArray update;
        update.append(char(0));  // FramebufferUpdate
        update.append(char(0));
        appendU16(update, 1);    // one cursor rectangle
        appendU16(update, static_cast<std::uint16_t>(snapshot.hotspotX));
        appendU16(update, static_cast<std::uint16_t>(snapshot.hotspotY));
        appendU16(update, static_cast<std::uint16_t>(snapshot.width));
        appendU16(update, static_cast<std::uint16_t>(snapshot.height));
        appendS32(update, kEncodingCursor);

        const auto *rgba = reinterpret_cast<const unsigned char *>(snapshot.rgba8888.constData());
        for (int row = 0; row < snapshot.height; ++row) {
            for (int col = 0; col < snapshot.width; ++col) {
                const int offset = (row * snapshot.width + col) * 4;
                appendEncodedPixel(update,
                                   rgba[offset],
                                   rgba[offset + 1],
                                   rgba[offset + 2],
                                   client.pixels);
            }
        }

        const int maskStride = (snapshot.width + 7) / 8;
        for (int row = 0; row < snapshot.height; ++row) {
            QByteArray rowMask(maskStride, char(0));
            for (int col = 0; col < snapshot.width; ++col) {
                const int offset = (row * snapshot.width + col) * 4;
                if (rgba[offset + 3] != 0) {
                    rowMask[col / 8] = static_cast<char>(
                        static_cast<unsigned char>(rowMask.at(col / 8))
                        | static_cast<unsigned char>(0x80U >> (col % 8)));
                }
            }
            update += rowMask;
        }

        if (m_stopping || retirementPending(client))
            return;
        if (client.socket->write(update) != update.size()) {
            protocolFailure(client, "RFB cursor update write failed");
            return;
        }
        client.cursorSignature = signature;
    }

    void scheduleCursor(ClientState &client)
    {
        if (!client.socket)
            return;
        const QPointer<QTcpSocket> socket(client.socket);
        QTimer::singleShot(0, this, [this, socket] {
            if (!socket)
                return;
            const auto it = m_clients.find(socket);
            if (it != m_clients.end())
                refreshCursor(*it->second);
        });
    }

    void refreshCursor(ClientState &client)
    {
        if (m_stopping || retirementPending(client) || client.phase != ClientPhase::Normal || !client.supportsCursor)
            return;
        // Do not consume the polling interval while the viewer is still on a
        // reduced-bpp format; a later 32-bpp format change must send promptly.
        if (client.pixels.bitsPerPixel != 32) {
            client.lastCursorPollMs = -1;
            return;
        }
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (client.lastCursorPollMs >= 0 && now - client.lastCursorPollMs < 250)
            return;
        client.lastCursorPollMs = now;
        sendCursor(client);
    }

    void releaseHeldInput(ClientState &client)
    {
        if (m_stopping || !client.connectedEventSent)
            return;

        if (client.pointerPositionKnown && client.buttonMask != 0
            && hyremote::isValidInputViewport(client.lastPointerViewport)) {
            for (std::size_t index = 0; index < kButtons.size(); ++index) {
                const ButtonBit &entry = kButtons[index];
                if ((client.buttonMask & entry.bit) == 0)
                    continue;
                if (m_buttonHolderCounts[index] == 0U)
                    continue;
                --m_buttonHolderCounts[index];
                if (m_buttonHolderCounts[index] != 0U)
                    continue;

                hyremote::InputEvent button;
                button.kind = hyremote::InputEventKind::PointerButton;
                button.sourceViewport = client.lastPointerViewport;
                button.x = static_cast<float>(client.lastPointerX);
                button.y = static_cast<float>(client.lastPointerY);
                button.button = entry.button;
                button.pressed = false;
                button.modifiers = aggregateModifiers();
                publishInput(button);
            }
        }
        client.buttonMask = 0;

        const std::vector<std::uint32_t> held = client.heldKeysyms;
        for (const std::uint32_t keysym : held) {
            if (!modifierForKey(keyCodeFromKeysym(keysym)))
                (void)deliverKey(client, keysym, false);
        }
        const std::vector<std::uint32_t> remaining = client.heldKeysyms;
        for (const std::uint32_t keysym : remaining)
            (void)deliverKey(client, keysym, false);

        client.heldKeysyms.clear();
        client.modifiers = 0U;
    }

    bool deliverKey(ClientState &client, std::uint32_t keysym, bool pressed)
    {
        const hyremote::KeyCode key = keyCodeFromKeysym(keysym);
        bool publishTransition = true;

        if (key != hyremote::KeyCode::Unknown) {
            const auto held = std::find(client.heldKeysyms.begin(), client.heldKeysyms.end(), keysym);
            std::size_t &holderCount = m_keyHolderCounts[static_cast<std::size_t>(key)];

            if (pressed) {
                if (held == client.heldKeysyms.end()) {
                    if (client.heldKeysyms.size() >= kMaxHeldKeys) {
                        protocolFailure(client, "RFB client exceeded the bounded held-key limit");
                        return false;
                    }
                    publishTransition = holderCount == 0U;
                    client.heldKeysyms.push_back(keysym);
                    ++holderCount;
                } else {
                    publishTransition = true;
                }
            } else if (held != client.heldKeysyms.end()) {
                client.heldKeysyms.erase(held);
                if (holderCount != 0U)
                    --holderCount;
                publishTransition = holderCount == 0U;
            } else {
                publishTransition = false;
            }
        }

        client.modifiers = modifiersForHeldKeysyms(client.heldKeysyms);
        const hyremote::InputModifiers modifiers = aggregateModifiers();
        const hyremote::InputModifiers clientModifiers = client.modifiers;

        if (publishTransition) {
            hyremote::InputEvent event;
            event.kind = hyremote::InputEventKind::Key;
            event.key = key;
            event.pressed = pressed;
            event.modifiers = modifiers;
            publishInput(event);
        }

        // Text belongs to this client's press. A second viewer pressing the
        // same key while another holds it must still receive its own text, and
        // another viewer's Ctrl/Alt/Meta must not suppress it. Keep the global
        // key transition above for cross-viewer shortcut arming, but evaluate
        // text against this client's own held modifiers.
        if (!pressed
            || hyremote::hasModifier(clientModifiers, hyremote::InputModifier::Control)
            || hyremote::hasModifier(clientModifiers, hyremote::InputModifier::Alt)
            || hyremote::hasModifier(clientModifiers, hyremote::InputModifier::Meta)) {
            return true;
        }

        std::string text = utf8ForKeysym(keysym);
        if (!text.empty()) {
            hyremote::InputEvent textEvent;
            textEvent.kind = hyremote::InputEventKind::Text;
            textEvent.modifiers = clientModifiers;
            textEvent.textUtf8 = std::move(text);
            publishInput(textEvent);
        }
        return true;
    }

    hyremote::InputViewport currentViewport(const ClientState &client) const
    {
        // RFB pointer coordinates are relative to the per-Viewer framebuffer
        // already advertised by ServerInit/DesktopSize, not a newer producer
        // frame that the Viewer has not requested/received.
        hyremote::InputViewport viewport;
        viewport.width = client.framebufferWidth;
        viewport.height = client.framebufferHeight;
        viewport.devicePixelRatio = 1.0F;
        return viewport;
    }

    void deliverPointer(ClientState &client,
                        std::uint8_t mask,
                        std::uint16_t x,
                        std::uint16_t y)
    {
        const hyremote::InputViewport viewport = currentViewport(client);
        if (!hyremote::isValidInputViewport(viewport))
            return;

        const auto previousViewport = client.lastPointerViewport;
        const auto previousX = client.lastPointerX;
        const auto previousY = client.lastPointerY;
        const auto previousKnown = client.pointerPositionKnown;
        client.lastPointerViewport = viewport;
        client.lastPointerX = x;
        client.lastPointerY = y;
        client.pointerPositionKnown = true;
        refreshCursor(client);
        // refreshCursor can observe a queued disconnect or fail a wire write.
        // Restore the last authorized pointer before any held release.
        if (m_stopping || client.phase == ClientPhase::Retiring
            || (m_security.clientDisconnectRequests
                && (m_security.clientDisconnectRequests->requested(client.anonymousSessionId)
                    || m_security.clientDisconnectRequests->controlRevocationRequested(client.anonymousSessionId)
                    || !m_security.clientDisconnectRequests->workerControlAllowed(client.anonymousSessionId)))) {
            client.lastPointerViewport = previousViewport;
            client.lastPointerX = previousX;
            client.lastPointerY = previousY;
            client.pointerPositionKnown = previousKnown;
            if (inputRevoked(client))
                return;
        }
        const hyremote::InputModifiers modifiers = aggregateModifiers();

        hyremote::InputEvent move;
        move.kind = hyremote::InputEventKind::PointerMove;
        move.sourceViewport = viewport;
        move.x = static_cast<float>(x);
        move.y = static_cast<float>(y);
        move.modifiers = modifiers;
        publishInput(move);

        for (std::size_t index = 0; index < kButtons.size(); ++index) {
            const ButtonBit &entry = kButtons[index];
            const bool before = (client.buttonMask & entry.bit) != 0;
            const bool after = (mask & entry.bit) != 0;
            if (before == after)
                continue;

            bool publishTransition = false;
            if (after) {
                publishTransition = m_buttonHolderCounts[index] == 0U;
                ++m_buttonHolderCounts[index];
            } else if (m_buttonHolderCounts[index] != 0U) {
                --m_buttonHolderCounts[index];
                publishTransition = m_buttonHolderCounts[index] == 0U;
            }
            if (!publishTransition)
                continue;

            hyremote::InputEvent button;
            button.kind = hyremote::InputEventKind::PointerButton;
            button.sourceViewport = viewport;
            button.x = static_cast<float>(x);
            button.y = static_cast<float>(y);
            button.button = entry.button;
            button.pressed = after;
            button.modifiers = modifiers;
            publishInput(button);
        }

        const std::uint8_t rising = static_cast<std::uint8_t>(mask & ~client.buttonMask);
        if ((rising & 0x78U) != 0) {
            hyremote::InputEvent scroll;
            scroll.kind = hyremote::InputEventKind::PointerScroll;
            scroll.sourceViewport = viewport;
            scroll.x = static_cast<float>(x);
            scroll.y = static_cast<float>(y);
            scroll.modifiers = modifiers;
            if (rising & 0x08U)
                scroll.scrollY += 1.0F;
            if (rising & 0x10U)
                scroll.scrollY -= 1.0F;
            if (rising & 0x20U)
                scroll.scrollX -= 1.0F;
            if (rising & 0x40U)
                scroll.scrollX += 1.0F;
            publishInput(scroll);
        }

        client.buttonMask = mask;
    }

    bool appendRawRectangle(QByteArray &message,
                            const hyremote::RemoteFrame &frame,
                            const PixelSpec &pixels,
                            std::uint16_t x,
                            std::uint16_t y,
                            std::uint16_t width,
                            std::uint16_t height)
    {
        if (frame.geometry.pixelFormat != hyremote::PixelFormat::Rgba8888 || !frame.storage)
            return false;
        const auto plane = frame.storage->mapRead(0);
        if (!plane || !plane->data)
            return false;
        const std::size_t frameWidth = frame.geometry.size.width;
        const std::size_t frameHeight = frame.geometry.size.height;
        if (plane->stride < frameWidth * 4U || plane->bytes < plane->stride * frameHeight)
            return false;

        appendU16(message, x);
        appendU16(message, y);
        appendU16(message, width);
        appendU16(message, height);
        appendS32(message, kEncodingRaw);

        const int bytesPerPixel = pixels.bitsPerPixel / 8;
        const std::uint64_t pixelBytes = static_cast<std::uint64_t>(width) * height * bytesPerPixel;
        if (pixelBytes > static_cast<std::uint64_t>(std::numeric_limits<int>::max()))
            return false;
        if (pixelBytes > static_cast<std::uint64_t>(
                             std::numeric_limits<qsizetype>::max() - message.size()))
            return false;
        message.reserve(message.size() + static_cast<qsizetype>(pixelBytes));

        const auto *base = reinterpret_cast<const std::uint8_t *>(plane->data);

        // #609/#789: the most common Raw viewer (native 32bpp RGBA, little-endian
        // R/G/B shifts 0/8/16) needs exactly R,G,B,0 on the wire. The existing
        // encoder appended four QByteArray bytes per source pixel, i.e. >8M
        // append calls for a single 1080p framebuffer. Copy each row once,
        // then clear the protocol's unused high byte. Premultiplied colours
        // already encode the project's black-matte policy; straight-alpha,
        // reduced-bpp, big-endian, and nonnative formats retain the exact old
        // conversion path. No Qt, OS, or CPU endian assumptions are required.
        if (nativeTrlePixelSpec(pixels)
            && frame.geometry.alphaMode != hyremote::AlphaMode::Straight) {
            const qsizetype offset = message.size();
            message.resize(offset + static_cast<qsizetype>(pixelBytes));
            auto *destination = reinterpret_cast<std::uint8_t *>(message.data() + offset);
            const std::size_t rowBytes = static_cast<std::size_t>(width) * 4U;
            for (std::uint32_t row = 0; row < height; ++row) {
                const std::uint8_t *source =
                    base + (static_cast<std::size_t>(y) + row) * plane->stride
                         + static_cast<std::size_t>(x) * 4U;
                std::uint8_t *target = destination + static_cast<std::size_t>(row) * rowBytes;
                std::memcpy(target, source, rowBytes);
                for (std::uint32_t col = 0; col < width; ++col)
                    target[static_cast<std::size_t>(col) * 4U + 3U] = 0U;
            }
            return true;
        }

        // RealVNC BGRX: source RGBA8888 bytes are exactly B,G,R,0 on the wire
        // when channel maxima are 255. Opaque and premultiplied frames already
        // carry the black-matte result; straight alpha keeps the generic path.
        if (bgrxRawPixelSpec(pixels)
            && frame.geometry.alphaMode != hyremote::AlphaMode::Straight) {
            const qsizetype offset = message.size();
            message.resize(offset + static_cast<qsizetype>(pixelBytes));
            auto *destination = reinterpret_cast<std::uint8_t *>(message.data() + offset);
            const std::size_t rowBytes = static_cast<std::size_t>(width) * 4U;
            for (std::uint32_t row = 0; row < height; ++row) {
                const std::uint8_t *source =
                    base + (static_cast<std::size_t>(y) + row) * plane->stride
                         + static_cast<std::size_t>(x) * 4U;
                std::uint8_t *target = destination + static_cast<std::size_t>(row) * rowBytes;
                for (std::uint32_t col = 0; col < width; ++col) {
                    target[static_cast<std::size_t>(col) * 4U] = source[col * 4U + 2U];
                    target[static_cast<std::size_t>(col) * 4U + 1U] = source[col * 4U + 1U];
                    target[static_cast<std::size_t>(col) * 4U + 2U] = source[col * 4U];
                    target[static_cast<std::size_t>(col) * 4U + 3U] = 0U;
                }
            }
            return true;
        }

        // Non-native 8/16/32bpp and straight-alpha Raw must not append one
        // QByteArray byte at a time. The pixel count and full payload size
        // were bounded above; allocate once and write the exact old channel
        // scaling/byte order into the reserved protocol rectangle payload.
        const qsizetype offset = message.size();
        message.resize(offset + static_cast<qsizetype>(pixelBytes));
        auto *packed = reinterpret_cast<std::uint8_t *>(message.data() + offset);
        const std::size_t outputStride = static_cast<std::size_t>(width) * bytesPerPixel;
        for (std::uint32_t row = 0; row < height; ++row) {
            const std::uint8_t *source = base + (static_cast<std::size_t>(y) + row) * plane->stride
                                         + static_cast<std::size_t>(x) * 4U;
            std::uint8_t *target = packed + static_cast<std::size_t>(row) * outputStride;
            for (std::uint32_t col = 0; col < width; ++col) {
                const std::uint8_t alpha = source[col * 4U + 3U];
                packEncodedPixel(target + static_cast<std::size_t>(col) * bytesPerPixel,
                                 rfbOpaqueChannel(source[col * 4U],
                                                  alpha,
                                                  frame.geometry.alphaMode),
                                 rfbOpaqueChannel(source[col * 4U + 1U],
                                                  alpha,
                                                  frame.geometry.alphaMode),
                                 rfbOpaqueChannel(source[col * 4U + 2U],
                                                  alpha,
                                                  frame.geometry.alphaMode),
                                 pixels);
            }
        }
        return true;
    }

    bool appendTrleRectangle(QByteArray &message,
                             const hyremote::RemoteFrame &frame,
                             std::uint16_t x,
                             std::uint16_t y,
                             std::uint16_t width,
                             std::uint16_t height,
                             RfbCpixelOrder order)
    {
        appendU16(message, x);
        appendU16(message, y);
        appendU16(message, width);
        appendU16(message, height);
        appendS32(message, kRfbEncodingTrle);
        return appendNativeTrlePayload(message, frame, x, y, width, height,
                                       order);
    }

    // One decision for the wire encoder and its trace. A viewer may advertise
    // TRLE while its pixel format still forces the Raw fallback; diagnostics
    // must report the bytes actually on the wire.
    bool usesTrleEncoding(const ClientState &client) noexcept
    {
        return client.preferredEncoding == ClientEncoding::Trle
            && (nativeTrlePixelSpec(client.pixels)
                || bgrxRawPixelSpec(client.pixels));
    }

    bool appendFramebufferRectangle(QByteArray &message,
                                    const hyremote::RemoteFrame &frame,
                                    const ClientState &client,
                                    const RfbRect &rect)
    {
        if (rect.empty() || rect.x < 0 || rect.y < 0
            || rect.right() > static_cast<std::int32_t>(frame.geometry.size.width)
            || rect.bottom() > static_cast<std::int32_t>(frame.geometry.size.height)) {
            return false;
        }

        const auto x = static_cast<std::uint16_t>(rect.x);
        const auto y = static_cast<std::uint16_t>(rect.y);
        const auto width = static_cast<std::uint16_t>(rect.width);
        const auto height = static_cast<std::uint16_t>(rect.height);
        if (usesTrleEncoding(client)) {
            const auto order = bgrxRawPixelSpec(client.pixels)
                ? RfbCpixelOrder::Bgr
                : RfbCpixelOrder::Rgb;
            return appendTrleRectangle(message, frame, x, y, width, height,
                                       order);
        }
        return appendRawRectangle(message, frame, client.pixels, x, y, width, height);
    }

    bool shouldDeferSettledUpdate(ClientState &client, bool largeDamage, bool resized)
    {
        if (!largeDamage || resized || client.awaitingResizeRefresh
            || !client.continuousEnabled || !client.continuousRequestArmed
            || !client.delivery.hasOutstandingIncrementalRequest()
            || client.lastLargeUpdateSentAt.time_since_epoch().count() == 0)
            return false;

        const auto deadline = client.lastLargeUpdateSentAt
            + std::chrono::milliseconds(m_largeDamageSettleMs);
        if (std::chrono::steady_clock::now() >= deadline)
            return false;

        // The shared timer only schedules the earliest per-Viewer deadline.
        client.settleDeadline = deadline;
        client.settleDeferred = true;
        if (!client.shouldHoldSettledContinuous())
            return false;
        armSettledUpdateTimer();
        return true;
    }

    void armSettledUpdateTimer()
    {
        if (!m_settleTimer)
            return;

        auto earliest = std::chrono::steady_clock::time_point::max();
        for (const auto &entry : m_clients) {
            const ClientState &client = *entry.second;
            if (client.settleDeferred
                && client.settleDeadline != std::chrono::steady_clock::time_point{})
                earliest = std::min(earliest, client.settleDeadline);
        }
        if (earliest == std::chrono::steady_clock::time_point::max()) {
            m_settleTimer->stop();
            return;
        }

        const auto now = std::chrono::steady_clock::now();
        const auto remaining = earliest > now
            ? earliest - now
            : std::chrono::steady_clock::duration::zero();
        const auto delay = std::chrono::ceil<std::chrono::milliseconds>(remaining);
        const auto boundedMs = std::clamp<qint64>(
            static_cast<qint64>(delay.count()), 0, kLargeDamageSettleMaxMs);
        m_settleTimer->start(static_cast<int>(boundedMs));
    }

    void flushSettledUpdates()
    {
        if (m_stopping)
            return;
        const auto now = std::chrono::steady_clock::now();
        for (auto &entry : m_clients) {
            ClientState &client = *entry.second;
            if (!client.settleDeferred || client.settleDeadline > now)
                continue;
            client.settleDeferred = false;
            client.settleDeadline = {};
            trySendUpdate(client);
        }
        armSettledUpdateTimer();
    }

    void trySendUpdate(ClientState &client,
                       const hyremote::RemoteFrame *frameSnapshot = nullptr)
    {
        if (m_stopping || !client.socket || retirementPending(client) || client.phase != ClientPhase::Normal)
            return;
        refreshCursor(client);
        if (m_stopping || retirementPending(client) || client.awaitingResizeRefresh)
            return;
        armContinuousRequest(client);
        if (!client.delivery.hasOutstandingRequest())
            return;
        if (client.socket->bytesToWrite() != 0)
            return;

        // #589: encode only what viewers may see; with a watermark installed the raw capture is never sent.
        // #567: use the caller's snapshot when provided so damage and pixels
        // come from the same frame version.
        std::optional<hyremote::RemoteFrame> frame =
            frameSnapshot ? std::optional<hyremote::RemoteFrame>(*frameSnapshot)
                          : servedFrame();
        if (!frame)
            return;
        if (frame->geometry.size.width == 0 || frame->geometry.size.height == 0
            || frame->geometry.size.width > std::numeric_limits<std::uint16_t>::max()
            || frame->geometry.size.height > std::numeric_limits<std::uint16_t>::max()) {
            protocolFailure(client, "RFB framebuffer geometry exceeds the protocol baseline");
            return;
        }

        const auto width = static_cast<std::uint16_t>(frame->geometry.size.width);
        const auto height = static_cast<std::uint16_t>(frame->geometry.size.height);
        const bool resized = width != client.framebufferWidth || height != client.framebufferHeight;
        if (resized && !client.supportsDesktopSize) {
            protocolFailure(client,
                            "RFB viewer does not advertise DesktopSize; reconnect after target resize");
            return;
        }
        if (resized)
            client.delivery.invalidateFull(width, height);

        const auto eligible = client.delivery.selectEligible();
        if (!eligible)
            return;

        const RfbRect frameBounds{0, 0, width, height};
        RfbDamageRegion selected = eligible->intersected(frameBounds);
        if (client.continuousEnabled && client.continuousRequestArmed) {
            // Forced full refreshes (notably ServerInit and resize) may request
            // a larger area internally, but ContinuousUpdates may send pixels
            // only inside the viewer-selected region. DesktopSize below is a
            // separate correctness notification and must still be emitted.
            selected = selected.intersected(client.continuousRegion);
        }
        if (selected.empty() && !resized) {
            client.delivery.cancelRequest();
            client.continuousRequestArmed = false;
            return;
        }
        if (!resized && selected.size() > std::numeric_limits<std::uint16_t>::max()) {
            protocolFailure(client, "RFB update rectangle count exceeds the protocol baseline");
            return;
        }

        const bool largeDamage = m_largeDamageSettleMs > 0 && !resized
            && rfbDamageCoversPercent(selected, static_cast<std::uint64_t>(width) * height,
                                      kLargeDamageSettlePercent);

        // Recheck the actual selected large update for every send path,
        // including a replacement Enable and a socket-drain wakeup.
        if (shouldDeferSettledUpdate(client, largeDamage, resized))
            return;

        // A viewer can request the same Core FrameId multiple times. Trace
        // each FBU separately; do not mispair one encode with another write.
        const std::uint64_t traceUpdateId = client.traceUpdateSeq + 1;
        // Keep the GUI/Core capture scheduler out of an already saturated
        // single-viewer encoding interval; the worker itself is non-reentrant.
        m_encodingSocket = client.socket;
        publishCaptureBackpressure();

        // #967: only a multi-Viewer frame can save a second whole-frame
        // encode. A single Viewer keeps the exact old path and never retains
        // an extra encoded framebuffer, so #790/#996 live-byte bounds hold.
        const bool canShare = !resized && frame->storage && normalViewerCount() >= 2;
        const bool reused = canShare && m_sharedUpdate
            && m_sharedUpdate->matches(
                frame->storage, client.pixels, client.preferredEncoding,
                resized, width, height, frame->geometry.pixelFormat,
                frame->geometry.alphaMode, selected.rects());

        const auto encodeStarted = m_traceUpdates
            ? std::chrono::steady_clock::now()
            : std::chrono::steady_clock::time_point{};
        QByteArray update;
        if (reused) {
            update = m_sharedUpdate->bytes; // Qt implicit sharing: no re-encode
        } else {
            update.append(char(0));
            update.append(char(0));
            appendU16(update, static_cast<std::uint16_t>(resized ? 1U : selected.size()));
            if (resized) {
                appendU16(update, 0);
                appendU16(update, 0);
                appendU16(update, width);
                appendU16(update, height);
                appendS32(update, kEncodingDesktopSize);
            } else {
                HYREMOTE_P1_SCOPE(RfbEncode);
                for (const RfbRect &rect : selected.rects()) {
                    if (!appendFramebufferRectangle(update, *frame, client, rect)) {
                        m_encodingSocket = nullptr;
                        publishCaptureBackpressure();
                        protocolFailure(client, "RFB transport could not map/encode the current RemoteFrame");
                        return;
                    }
                }
            }
            if (canShare) {
                SharedFramebufferUpdate cached;
                cached.storage = frame->storage;
                cached.pixels = client.pixels;
                cached.encoding = client.preferredEncoding;
                cached.resized = resized;
                cached.width = width;
                cached.height = height;
                cached.pixelFormat = frame->geometry.pixelFormat;
                cached.alphaMode = frame->geometry.alphaMode;
                cached.rects = selected.rects();
                cached.bytes = update;
                m_sharedUpdate = std::move(cached);
            }
        }
        HYREMOTE_P1_BYTES(RfbEncode, update.size());
        HYREMOTE_P1_TRACE_VIEWER_UPDATE(
            RfbEncoded, *frame, client.traceViewerId, traceUpdateId);

        const auto writeStarted = m_traceUpdates
            ? std::chrono::steady_clock::now()
            : std::chrono::steady_clock::time_point{};
        if (m_traceUpdates) {
            client.tracePendingDrain = true;
            client.traceWriteStarted = writeStarted;
            client.tracePendingFrameId = frame->id;
            client.tracePendingSeq = traceUpdateId;
            client.tracePendingBytes = update.size();
            client.traceBytesWritten = 0;
        }
        if (m_stopping || retirementPending(client)) {
            m_encodingSocket = nullptr;
            client.tracePendingDrain = false;
            publishCaptureBackpressure();
            return;
        }
        qint64 writeAccepted = 0;
        qint64 pendingAfterWrite = -1;
        {
            HYREMOTE_P1_SCOPE(RfbWrite);
            writeAccepted = client.socket->write(update);
            if (m_traceUpdates)
                pendingAfterWrite = client.socket->bytesToWrite();
        }
        HYREMOTE_P1_BYTES(RfbWrite, update.size());
        // From this point any remaining pressure belongs to Qt's outbound
        // queue, not to CPU encoding. Release the producer once both clear.
        m_encodingSocket = nullptr;
        publishCaptureBackpressure();
        if (writeAccepted != update.size()) {
            client.tracePendingDrain = false;
            protocolFailure(client, "RFB socket write failed");
            return;
        }
        const auto writeComplete = std::chrono::steady_clock::now();
        if (resized)
            client.lastLargeUpdateSentAt = {};
        else
            client.noteFramebufferWrite(largeDamage, writeComplete);
        if (m_security.frameUpdateWrittenObserver) {
            try {
                m_security.frameUpdateWrittenObserver(
                    client.traceViewerId, frame->id, traceUpdateId, writeComplete);
            } catch (...) {
                // Diagnostic-only observer must never alter wire delivery.
            }
        }
        const bool cancelledSettledUpdate = client.settleDeferred;
        client.settleDeferred = false;
        client.settleDeadline = {};
        if (cancelledSettledUpdate)
            armSettledUpdateTimer();
        // #567 field diagnostic: distinguish accepted payload bytes from the
        // actual local Qt write backlog and its later drain. None of these
        // values is a TCP ACK or a Viewer presentation timestamp.
        if (m_traceUpdates) {
            const auto sinceLastUs = client.traceLastUpdate.time_since_epoch().count() == 0
                ? -1
                : std::chrono::duration_cast<std::chrono::microseconds>(
                      writeStarted - client.traceLastUpdate).count();
            client.traceLastUpdate = writeStarted;
            std::uint64_t area = 0;
            for (const RfbRect &rect : selected.rects()) {
                area += static_cast<std::uint64_t>(rect.width)
                    * static_cast<std::uint64_t>(rect.height);
            }
            const std::size_t tracedRects = resized ? 1U : selected.size();
            const std::uint64_t tracedArea = resized ? 0U : area;
            const char *tracedEncoding = resized
                ? "desktop_size"
                : (usesTrleEncoding(client) ? "trle" : "raw");
            const char *preferred = client.preferredEncoding == ClientEncoding::Trle
                ? "trle" : "raw";
            const PixelSpec &pixel = client.pixels;
            std::fprintf(
                stderr,
                "HYREMOTE_RFB_UPDATE frame=%llu seq=%llu viewer=%llu rects=%zu "
                "area=%llu bytes=%lld encoding=%s preferred=%s native_trle=%d "
                "pixel=%u/%u/%d/%u/%u/%u/%u/%u/%u since_last_us=%lld "
                "write_accepted=%lld pending_after_write=%lld encode_us=%lld reused=%d\n",
                static_cast<unsigned long long>(frame->id),
                static_cast<unsigned long long>(traceUpdateId),
                static_cast<unsigned long long>(client.traceViewerId),
                tracedRects,
                static_cast<unsigned long long>(tracedArea),
                static_cast<long long>(update.size()),
                tracedEncoding,
                preferred,
                nativeTrlePixelSpec(pixel) ? 1 : 0,
                static_cast<unsigned>(pixel.bitsPerPixel),
                static_cast<unsigned>(pixel.depth),
                pixel.bigEndian ? 1 : 0,
                static_cast<unsigned>(pixel.redMax),
                static_cast<unsigned>(pixel.greenMax),
                static_cast<unsigned>(pixel.blueMax),
                static_cast<unsigned>(pixel.redShift),
                static_cast<unsigned>(pixel.greenShift),
                static_cast<unsigned>(pixel.blueShift),
                static_cast<long long>(sinceLastUs),
                static_cast<long long>(writeAccepted),
                static_cast<long long>(pendingAfterWrite),
                static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(
                    writeStarted - encodeStarted).count()),
                reused ? 1 : 0);
            if (pendingAfterWrite == 0) {
                client.tracePendingDrain = false;
                client.tracePendingBytes = 0;
                client.traceBytesWritten = 0;
            }
        }
        // socket->write only queues local Qt bytes. This is not a network
        // receipt, viewer decode or physical present timestamp.
        HYREMOTE_P1_TRACE_VIEWER_UPDATE(
            RfbSocketQueued, *frame, client.traceViewerId, traceUpdateId);
        client.traceUpdateSeq = traceUpdateId;
        if (resized) {
            // DesktopSize consumes the request but does not deliver any pixels.
            // Keep forced full damage for the viewer's next full request.
            client.delivery.cancelRequest();
            client.awaitingResizeRefresh = true;
        } else {
            client.delivery.commitDelivered(selected);
        }
        client.continuousRequestArmed = false;
        // A continuously enabled viewer keeps one outstanding incremental
        // demand, but only one framebuffer may queue per socket at a time.
        armContinuousRequest(client);
        client.framebufferWidth = width;
        client.framebufferHeight = height;
        publishCaptureBackpressure();
    }

    QHostAddress m_address;
    quint16 m_port = 0;
    RfbSecurityConfig m_security;
    std::shared_ptr<SharedFrameState> m_frames;
    hyremote::InputHandler m_onInput;
    hyremote::TransportEventHandler m_onEvent;
    QTcpServer *m_server = nullptr;
    QTimer *m_occupancySweep = nullptr;
    QTimer *m_settleTimer = nullptr;
    int m_largeDamageSettleMs = kLargeDamageSettleDefaultMs;
    std::unordered_map<QTcpSocket *, std::unique_ptr<ClientState>> m_clients;
    std::uint64_t m_nextTraceViewerId = 0;
    std::optional<hyremote::RemoteFrame> m_observedFrame;
    // Worker-thread-only. Valid for at most one served frame; cleared on every
    // frameAvailable(), zero-viewer edge, decoration failure and shutdown.
    std::optional<SharedFramebufferUpdate> m_sharedUpdate;
    bool m_lastComparedFrameUnchanged = false; // worker-thread-only static hint
    // #589: a decoration failure must remain fail-closed. The processed
    // m_observedFrame is also the sole immutable source for Viewer delivery.
    bool m_decorationFailed = false;
    std::array<std::size_t, kKeyCodeCount> m_keyHolderCounts{};
    std::array<std::size_t, kButtons.size()> m_buttonHolderCounts{};
    bool m_stopping = false;
    bool m_backpressureReported = false;
    bool m_noDemandReported = false;
    bool m_traceUpdates = false;
    QTcpSocket *m_encodingSocket = nullptr; // RFB worker-thread only, never retained
};

class RfbTransport final : public hyremote::Transport
{
public:
    RfbTransport(QHostAddress address, quint16 port, RfbSecurityConfig security)
        : m_address(std::move(address))
        , m_port(port)
        , m_security(std::move(security))
        , m_frames(std::make_shared<SharedFrameState>())
    {
    }

    ~RfbTransport() override { stop(); }

    hyremote::FrameConsumerCapabilities frameCapabilities() const override
    {
        hyremote::FrameConsumerCapabilities result;
        result.acceptsCpu = true;
        result.cpuFormats = {hyremote::PixelFormat::Rgba8888};
        return result;
    }

    bool start(hyremote::InputHandler onInput, hyremote::TransportEventHandler onEvent) override
    {
        std::lock_guard<std::mutex> lock(m_lifecycleMutex);
        if (m_thread || m_worker || m_port == 0 || m_address.isNull())
            return false;

        auto thread = std::make_shared<QThread>();
        auto *worker = new RfbWorker(m_address, m_port, m_security, m_frames, std::move(onInput), std::move(onEvent));
        worker->moveToThread(thread.get());
        QObject::connect(thread.get(), &QThread::finished, worker, &QObject::deleteLater);
        thread->start();

        bool listening = false;
        const bool invoked = QMetaObject::invokeMethod(
            worker, [&listening, worker] { listening = worker->startServer(); }, Qt::BlockingQueuedConnection);
        if (!invoked || !listening) {
            QMetaObject::invokeMethod(worker, [worker] { worker->shutdown(); }, Qt::BlockingQueuedConnection);
            thread->quit();
            thread->wait();
            return false;
        }

        m_worker = worker;
        m_thread = std::move(thread);
        return true;
    }

    void stop() noexcept override
    {
        try {
            {
                std::lock_guard<std::mutex> lock(m_lifecycleMutex);
                if (!m_thread)
                    return;
                if (QThread::currentThread() == m_thread.get()) {
                    // An event callback runs on the worker thread and may synchronously stop
                    // its owner. Decide this before touching the external reclaim lock: waiting
                    // for it here would wait for our own event loop to finish. Suppress further
                    // callbacks now, but never clear the std::function executing this call.
                    if (m_worker)
                        m_worker->beginStopping();
                    m_thread->quit();
                    return;
                }
            }
            // Serialize external reclaimers: a second stop() must not return before the first
            // has joined the worker, and start() must not observe a free transport before then.
            std::lock_guard<std::mutex> reclaimLock(m_reclaimMutex);
            std::shared_ptr<QThread> thread;
            {
                std::lock_guard<std::mutex> lock(m_lifecycleMutex);
                if (!m_thread)
                    return;
                thread = m_thread;
                // Publish shutdown while the worker pointer is still protected. A queued
                // MetaCall releases the callback stack before shutdown clears the callbacks.
                if (m_worker) {
                    QMetaObject::invokeMethod(m_worker, [worker = m_worker, q = thread.get()] {
                        worker->shutdown();
                        q->quit();
                    }, Qt::QueuedConnection);
                }
            }
            thread->quit();
            thread->wait();
            {
                std::lock_guard<std::mutex> lock(m_lifecycleMutex);
                m_worker = nullptr;
                m_thread.reset();
                std::lock_guard<std::mutex> frameLock(m_frames->mutex);
                m_frames->latest.reset();
                m_frames->notificationPending = false;
            }
        } catch (...) {
        }
    }

    void enqueueFrame(hyremote::RemoteFrame frame) override
    {
        std::lock_guard<std::mutex> lifecycleLock(m_lifecycleMutex);
        if (!m_worker || !m_thread)
            return;
        // Only trace a genuinely live transport submission, not the frame
        // discarded after stop(). Core assigned FrameId before this call.
        HYREMOTE_P1_TRACE_FRAME(CoreFrameQueued, frame, 0);

        const auto geometry = frame.geometry.size;
        const bool usableForServerInit =
            geometry.width > 0 && geometry.height > 0
            && geometry.width <= std::numeric_limits<std::uint16_t>::max()
            && geometry.height <= std::numeric_limits<std::uint16_t>::max();
        bool notify = false;
        {
            std::lock_guard<std::mutex> frameLock(m_frames->mutex);
            m_frames->latest = std::move(frame);
            if (!m_frames->notificationPending) {
                m_frames->notificationPending = true;
                notify = true;
            }
            // Publish demand only after the latest frame/geometry is visible
            // to ServerInit, but while the mailbox is still locked. An older
            // frameAvailable notification may already be queued; it must not
            // observe this frame or acknowledge its release before this edge.
            if (m_security.frameQueuedObserver) {
                try {
                    m_security.frameQueuedObserver(usableForServerInit);
                } catch (...) {
                    // Demand observation is advisory; it must not lose a valid frame.
                }
            }
        }
        if (notify) {
            RfbWorker *worker = m_worker;
            if (!postFrameNotification(*m_frames, [worker] {
                    return QMetaObject::invokeMethod(
                        worker, [worker] { worker->frameAvailable(); },
                        Qt::QueuedConnection);
                })) {
                // Core::runDispatcher catches transport enqueue exceptions,
                // records a visible ComponentFailure and stops scheduling.
                // Never pretend that an unqueued frame was served.
                throw std::runtime_error("failed to queue RFB frame notification");
            }
        }
    }

private:
    QHostAddress m_address;
    quint16 m_port = 0;
    RfbSecurityConfig m_security;
    std::shared_ptr<SharedFrameState> m_frames;
    std::mutex m_lifecycleMutex;
    std::mutex m_reclaimMutex;
    std::shared_ptr<QThread> m_thread;
    RfbWorker *m_worker = nullptr;
};

}  // namespace

bool runRfbNotificationPostFailureRegression()
{
    SharedFrameState frames;
    frames.notificationPending = true;
    const bool rejectsFalse = !postFrameNotification(frames, [] { return false; })
        && !frames.notificationPending;
    frames.notificationPending = true;
    const bool rejectsThrow = !postFrameNotification(frames, []() -> bool {
        throw std::bad_alloc{};
    }) && !frames.notificationPending;
    frames.notificationPending = true;
    const bool postsOnce = postFrameNotification(frames, [] { return true; })
        && frames.notificationPending;

    // Exercise Qt's ACTUAL queued-invoke return path, not just a synthetic
    // boolean functor. A destroyed QObject becomes null through QPointer;
    // invoking it must fail and free the notificationPending token.
    auto *doomed = new QObject;
    QPointer<QObject> deadTarget(doomed);
    delete doomed;
    frames.notificationPending = true;
    const bool actualQtRejectsDeadTarget = !postFrameNotification(
        frames, [deadTarget] {
            return QMetaObject::invokeMethod(
                deadTarget.data(), [] {}, Qt::QueuedConnection);
        }) && !frames.notificationPending;

    // Also prove Qt's real QUEUED success is not misclassified as failure.
    // The callback cannot run until this test explicitly pumps events.
    QObject live;
    bool invoked = false;
    frames.notificationPending = true;
    const bool realQtQueuedSuccess = postFrameNotification(frames, [&] {
        return QMetaObject::invokeMethod(
            &live, [&] { invoked = true; }, Qt::QueuedConnection);
    }) && frames.notificationPending && !invoked;
    QCoreApplication::processEvents();

    // A consumed A notification must not observe a later B notification's
    // identity, and a write that happened before consumption merges into B.
    SharedFrameState ordered;
    hyremote::RemoteFrame first;
    first.id = 11;
    hyremote::RemoteFrame second;
    second.id = 22;
    ordered.latest = first;
    ordered.notificationPending = true;
    auto seenFirst = takeNotifiedFrame(ordered);
    const bool firstConsumedOnce = seenFirst && seenFirst->id == 11
        && !ordered.notificationPending;
    ordered.latest = second;
    ordered.notificationPending = true;
    auto seenSecond = takeNotifiedFrame(ordered);
    const bool secondConsumedOnce = seenFirst && seenSecond
        && seenSecond->id == 22 && !ordered.notificationPending
        && seenFirst->id != seenSecond->id;

    SharedFrameState merged;
    merged.latest = first;
    merged.notificationPending = true;
    merged.latest = second; // producer overwrote before A consumed its token
    auto seenMerged = takeNotifiedFrame(merged);
    const bool mergedOnce = seenMerged && seenMerged->id == 22
        && !merged.notificationPending;
    const bool atomicMailbox = firstConsumedOnce && secondConsumedOnce && mergedOnce;

    return rejectsFalse && rejectsThrow && postsOnce
        && actualQtRejectsDeadTarget && realQtQueuedSuccess && invoked
        && atomicMailbox;
}

bool runRfbSettleBoundaryRegression()
{
    ClientState client;
    client.continuousEnabled = true;
    client.continuousRequestArmed = true;
    client.settleDeferred = true;
    client.settleDeadline = std::chrono::steady_clock::now()
        + std::chrono::milliseconds(200);
    client.delivery.request(true, RfbRect{0, 0, 64, 64});

    const bool syntheticHeld = client.shouldHoldSettledContinuous();
    client.continuousRequestArmed = false; // explicit request
    const bool explicitImmediate = !client.shouldHoldSettledContinuous();
    client.continuousRequestArmed = true;
    client.settleDeadline = std::chrono::steady_clock::now()
        - std::chrono::milliseconds(1);
    const bool expiredImmediate = !client.shouldHoldSettledContinuous();
    RfbDamageRegion smallDamage;
    smallDamage.add({0, 0, 16, 16});
    RfbDamageRegion largeDamage;
    largeDamage.add({0, 0, 64, 64});
    constexpr std::uint64_t frameArea = 128U * 128U;
    const auto first = std::chrono::steady_clock::now();
    client.noteFramebufferWrite(rfbDamageCoversPercent(smallDamage, frameArea, kLargeDamageSettlePercent), first);
    const bool smallDoesNotStart = client.lastLargeUpdateSentAt.time_since_epoch().count() == 0;
    client.noteFramebufferWrite(rfbDamageCoversPercent(largeDamage, frameArea, kLargeDamageSettlePercent),
                                first + std::chrono::milliseconds(1));
    const auto largeWrittenAt = client.lastLargeUpdateSentAt;
    client.noteFramebufferWrite(rfbDamageCoversPercent(smallDamage, frameArea, kLargeDamageSettlePercent),
                                first + std::chrono::milliseconds(2));
    const bool largeStartsAndSmallDoesNotExtend =
        largeWrittenAt == first + std::chrono::milliseconds(1)
        && client.lastLargeUpdateSentAt == largeWrittenAt;
    return syntheticHeld && explicitImmediate && expiredImmediate
        && smallDoesNotStart && largeStartsAndSmallDoesNotExtend;
}

#if defined(HYREMOTE_ENABLE_PRIVATE_TEST_EXPORTS)
bool runRfbWorkerRetirementRegression()
{
    // Real QThread and deferred deletion. Deliberately omit shutdown in the
    // first run to exercise the exact lost queued-shutdown boundary; contrast
    // with explicit shutdown, where destruction must not publish twice.
    const auto run = [](bool explicitShutdown) {
        QThread thread;
        std::vector<QString> retired;
        bool onlyRetireOnWorker = true;
        RfbSecurityConfig security;
        security.clientSessionObserver = [&](const QString &id, bool connected) {
            onlyRetireOnWorker = onlyRetireOnWorker && !connected
                && QThread::currentThread() == &thread;
            retired.push_back(id);
        };
        auto *worker = new RfbWorker(QHostAddress::LocalHost, 0, std::move(security),
                                     std::make_shared<SharedFrameState>(), {}, {});
        QPointer<RfbWorker> lifetime(worker);
        worker->moveToThread(&thread);
        QObject::connect(&thread, &QThread::finished, worker, &QObject::deleteLater);
        thread.start();
        const bool seeded = QMetaObject::invokeMethod(worker, [worker, explicitShutdown] {
            worker->seedRetirementFixture();
            if (explicitShutdown)
                worker->shutdown();
        }, Qt::BlockingQueuedConnection);
        thread.quit();
        thread.wait();
        std::sort(retired.begin(), retired.end());
        return seeded && lifetime.isNull() && onlyRetireOnWorker
            && retired == std::vector<QString>{QStringLiteral("retirement-0"), QStringLiteral("retirement-1")};
    };
    int failures = 0;
    int admissions = 0;
    RfbSecurityConfig security;
    security.initialFramebufferWidth = 16;
    security.initialFramebufferHeight = 16;
    security.clientSessionObserver = [&](const QString &, bool connected) {
        if (connected)
            ++admissions;
    };
    RfbWorker worker(QHostAddress::LocalHost, 0, std::move(security),
                     std::make_shared<SharedFrameState>(), {},
                     [&](const hyremote::TransportEvent &event) {
        if (event.code == hyremote::TransportEventCode::RecoverableFailure)
            ++failures;
        if (event.code == hyremote::TransportEventCode::ClientConnected)
            ++admissions;
    });
    const bool refused = worker.serverInitWriteFailureFixture();
    return run(false) && run(true) && refused && failures == 1 && admissions == 0;
}
#endif

std::unique_ptr<hyremote::Transport> createRfbTransport(const QHostAddress &listenAddress,
                                                        quint16 port,
                                                        const RfbSecurityConfig &security)
{
    if (listenAddress.isNull() || port == 0)
        return {};
    return std::make_unique<RfbTransport>(listenAddress, port, security);
}

}  // namespace HyRemote::detail
