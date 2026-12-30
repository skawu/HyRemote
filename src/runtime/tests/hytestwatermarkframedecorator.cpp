// #589 W2b: the transport hook must hand every viewer a composed frame while leaving the captured frame untouched,
// and must expose the exact frame identity the transport's damage bookkeeping depends on.

#include "../src/detail/hywatermarkframedecorator_p.h"
#include "../src/transport/hyrfbpixelpolicy_p.h"

#include "hyremote/core/storage.hpp"

#include <QGuiApplication>
#include <QString>
#include <QTextStream>

#include <cstring>
#include <limits>
#include <memory>

namespace {

int failures = 0;

void check(bool condition, const QString &message)
{
    QTextStream out(stdout);
    if (condition) {
        out << "ok: " << message << '\n';
        return;
    }
    out << "FAIL: " << message << '\n';
    ++failures;
}

using HyRemote::detail::WatermarkPolicy;
using HyRemote::detail::makeWatermarkFrameDecorator;

constexpr int kWidth = 320;
constexpr int kHeight = 200;

hyremote::RemoteFrame makeFrame(hyremote::FrameId id = 7)
{
    auto storage = hyremote::CpuFrameStorage::createSinglePlane(kWidth * 4, kHeight);
    std::byte *plane = storage->mutablePlane(0);
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            uchar *pixel = reinterpret_cast<uchar *>(plane) + (y * kWidth + x) * 4;
            pixel[0] = 30;
            pixel[1] = 32;
            pixel[2] = 34;
            pixel[3] = 255;
        }
    }

    hyremote::RemoteFrame frame;
    frame.id = id;
    frame.geometry.size = {kWidth, kHeight};
    frame.geometry.pixelFormat = hyremote::PixelFormat::Rgba8888;
    frame.geometry.alphaMode = hyremote::AlphaMode::Opaque;
    frame.geometry.planeCount = 1;
    frame.storage = storage;
    frame.timing.pts = hyremote::Clock::now();
    frame.damage = hyremote::Damage::fullFrame();
    return frame;
}

QByteArray readPixels(const hyremote::RemoteFrame &frame)
{
    const auto plane = frame.storage->mapRead(0);
    if (!plane || !plane->data)
        return {};
    return QByteArray(reinterpret_cast<const char *>(plane->data), static_cast<qsizetype>(plane->bytes));
}

WatermarkPolicy enabledPolicy()
{
    WatermarkPolicy policy;
    policy.enabled = true;
    policy.text = QStringLiteral("MARK");
    return policy;
}

void checkDisabledProducesNoDecorator()
{
    const auto decorator = makeWatermarkFrameDecorator(WatermarkPolicy{});
    check(!decorator, QStringLiteral("a disabled policy installs no decorator, so the capture frame is encoded as is"));
}

void checkCompositionPreservesIdentityAndSource()
{
    const auto decorator = makeWatermarkFrameDecorator(enabledPolicy());
    check(static_cast<bool>(decorator), QStringLiteral("an enabled policy installs a decorator"));

    const hyremote::RemoteFrame source = makeFrame(11);
    const QByteArray sourcePixels = readPixels(source);

    hyremote::RemoteFrame decorated;
    QString error;
    check(decorator(source, decorated, error), QStringLiteral("the decorator produces a frame"));
    check(error.isEmpty(), QStringLiteral("a valid decoration reports no error"));

    check(decorated.id == source.id, QStringLiteral("the frame id is preserved for damage bookkeeping"));
    check(decorated.geometry.size.width == source.geometry.size.width
              && decorated.geometry.size.height == source.geometry.size.height,
          QStringLiteral("the geometry is preserved"));
    check(decorated.damage.kind == source.damage.kind,
          QStringLiteral("the capture damage declaration is preserved"));
    check(decorated.storage != source.storage, QStringLiteral("the decorated frame owns a separate buffer"));
    check(readPixels(source) == sourcePixels, QStringLiteral("the captured frame is never modified"));

    const QByteArray decoratedPixels = readPixels(decorated);
    check(decoratedPixels.size() == sourcePixels.size(), QStringLiteral("the decorated frame keeps its size"));
    check(decoratedPixels != sourcePixels, QStringLiteral("the decorated frame carries the watermark"));
}

void checkDevicePixelRatioComesFromTheFrame()
{
    const auto decorator = makeWatermarkFrameDecorator(enabledPolicy());

    hyremote::RemoteFrame atOneX = makeFrame();
    atOneX.geometry.devicePixelRatio = 1.0F;
    hyremote::RemoteFrame atTwoX = makeFrame();
    atTwoX.geometry.devicePixelRatio = 2.0F;

    hyremote::RemoteFrame one;
    hyremote::RemoteFrame two;
    QString error;
    check(decorator(atOneX, one, error), QStringLiteral("the 1x frame decorates"));
    check(decorator(atTwoX, two, error), QStringLiteral("the 2x frame decorates"));
    check(readPixels(one) != readPixels(two),
          QStringLiteral("the frame's own device pixel ratio changes the composed pixels, not a startup value"));
    check(two.geometry.devicePixelRatio == 2.0F,
          QStringLiteral("the decorated frame keeps the capture's device pixel ratio"));
}

// The compositor's QImage and temporary QByteArray have already gone out
// of scope when transport reads this FrameStorage. Check the moved pixels
// survive independently of the source and are never exposed as mutable data.
void checkOwnedComposedStorageOutlivesSourceAndDropsPaddedRows()
{
    const auto decorator = makeWatermarkFrameDecorator(enabledPolicy());
    hyremote::RemoteFrame composed;
    std::weak_ptr<const hyremote::FrameStorage> oldSource;
    QByteArray referencePixels;
    constexpr std::size_t paddedStride = static_cast<std::size_t>(kWidth) * 4U + 16U;
    {
        auto original = makeFrame(43);
        auto padded = hyremote::CpuFrameStorage::createSinglePlane(paddedStride, kHeight);
        check(padded && padded->mutablePlane(0),
              QStringLiteral("padded source storage allocates"));
        if (!padded || !padded->mutablePlane(0))
            return;
        const auto src = original.storage->mapRead(0);
        auto *dst = padded->mutablePlane(0);
        if (!src || !src->data)
            return;
        for (int y = 0; y < kHeight; ++y) {
            std::memcpy(dst + static_cast<std::size_t>(y) * paddedStride,
                        src->data + static_cast<std::size_t>(y) * src->stride,
                        static_cast<std::size_t>(kWidth) * 4U);
            std::memset(dst + static_cast<std::size_t>(y) * paddedStride
                              + static_cast<std::size_t>(kWidth) * 4U,
                        0xA5, 16);
        }
        original.storage = std::move(padded);
        const auto originalBytes = readPixels(original);
        oldSource = original.storage;
        QString error;
        check(decorator(original, composed, error),
              QStringLiteral("padded watermark composes into owned storage"));
        check(error.isEmpty(), QStringLiteral("padded watermark has no error"));
        if (!composed.storage)
            return;
        const auto plane = composed.storage->mapRead(0);
        check(plane.has_value(), QStringLiteral("owned composited plane can be read"));
        if (!plane)
            return;
        check(plane->stride == static_cast<std::size_t>(kWidth) * 4U
                  && plane->bytes == static_cast<std::size_t>(kWidth) * 4U * kHeight,
              QStringLiteral("owned protected output contains only tight visible RGBA, never padding"));
        referencePixels = readPixels(composed);
        check(readPixels(original) == originalBytes,
              QStringLiteral("all source visible bytes and 200 padded-row sentinels remain unchanged"));
        auto unpadded = makeFrame(44);
        hyremote::RemoteFrame reference;
        check(decorator(unpadded, reference, error) && readPixels(reference) == referencePixels,
              QStringLiteral("padded and tight source produce exactly equal protected pixels"));
    }
    check(oldSource.expired(),
          QStringLiteral("composed frame retains no source frame allocation"));
    check(composed.storage->kind() == hyremote::StorageKind::Cpu,
          QStringLiteral("composed storage presents a plain CPU plane"));
    check(!composed.storage->mapRead(1).has_value(),
          QStringLiteral("composed storage refuses a nonexistent second plane"));
    check(readPixels(composed) == referencePixels,
          QStringLiteral("final watermarked bytes survive source and compositor destruction"));

    hyremote::RemoteFrame shared = composed;
    composed.storage.reset();
    check(readPixels(shared) == referencePixels,
          QStringLiteral("Core frame copies preserve the immutable composed pixel owner"));
}

// #609/#910: two independent Core requests can share ONE already captured
// immutable Qt Quick frame. That is not permission to duplicate an 8 MiB
// watermark copy/paint, nor permission to replay its older frame metadata.
void checkIdenticalSourceStorageReusesOnlyComposedPixels()
{
    auto decorator = makeWatermarkFrameDecorator(enabledPolicy());
    auto original = makeFrame(70);
    original.timing.requestTime = hyremote::Clock::now();
    original.requestId = 700U;
    hyremote::RemoteFrame first;
    QString error;
    check(decorator(original, first, error),
          QStringLiteral("first shared-grab frame composes successfully"));

    auto secondSource = original; // SAME immutable pixel owner, NEW Core identity
    secondSource.id = 71;
    secondSource.requestId = 701U;
    secondSource.timing.requestTime = hyremote::Clock::now();
    secondSource.timing.completionTime = hyremote::Clock::now();
    secondSource.timing.pts = *secondSource.timing.completionTime;
    secondSource.damage = hyremote::Damage::unknown();
    hyremote::RemoteFrame second;
    check(decorator(secondSource, second, error),
          QStringLiteral("second shared-grab frame reuses composition"));
    check(first.storage && first.storage == second.storage,
          QStringLiteral("duplicate immutable input does not allocate a second watermarked framebuffer"));
    check(second.storage != secondSource.storage,
          QStringLiteral("cached output remains marked instead of exposing the source"));
    check(second.id == secondSource.id && second.requestId == secondSource.requestId
              && second.timing.requestTime == secondSource.timing.requestTime
              && second.timing.completionTime == secondSource.timing.completionTime
              && second.timing.pts == secondSource.timing.pts
              && second.damage.kind == secondSource.damage.kind,
          QStringLiteral("reuse copies fresh ID, times and damage rather than the old frame"));
    check(!secondSource.storage || readPixels(secondSource) == readPixels(original),
          QStringLiteral("watermark cache does not modify source pixels"));

    // Equal visual bytes in a DISTINCT allocation must be composed again:
    // there is no hash/dirty-signal shortcut that can hide page changes.
    auto independent = makeFrame(72);
    hyremote::RemoteFrame third;
    check(decorator(independent, third, error),
          QStringLiteral("new source allocation composes independently"));
    check(third.storage && third.storage != second.storage,
          QStringLiteral("equal-looking but independently owned frames are not reused"));
}

void checkReuseInvalidatesOnGeometryAndFailsClosed()
{
    auto decorator = makeWatermarkFrameDecorator(enabledPolicy());
    auto source = makeFrame(80);
    hyremote::RemoteFrame first;
    QString error;
    check(decorator(source, first, error),
          QStringLiteral("source with first DPR is watermarked"));

    auto newDpr = source;
    newDpr.id = 81;
    newDpr.geometry.devicePixelRatio = 2.0F;
    hyremote::RemoteFrame second;
    check(decorator(newDpr, second, error),
          QStringLiteral("same pixels at different DPR are recomposed"));
    check(first.storage && second.storage && first.storage != second.storage,
          QStringLiteral("DPR change invalidates cached watermarked storage"));
    if (first.storage && second.storage)
        check(readPixels(first) != readPixels(second),
              QStringLiteral("new DPR changes actual watermark pixels"));

    auto invalid = newDpr;
    invalid.id = 82;
    invalid.geometry.pixelFormat = hyremote::PixelFormat::Bgra8888;
    hyremote::RemoteFrame badOutput;
    check(!decorator(invalid, badOutput, error),
          QStringLiteral("unsupported source cannot reuse a previously marked image"));
    check(!error.isEmpty(),
          QStringLiteral("invalid same-storage frame retains a failure diagnostic"));
    auto recovered = newDpr;
    recovered.id = 83;
    hyremote::RemoteFrame recoveredOutput;
    check(decorator(recovered, recoveredOutput, error),
          QStringLiteral("valid source still recovers after rejected frame"));
    check(error.isEmpty(), QStringLiteral("successful recovery clears stale error"));
    check(recoveredOutput.storage && recoveredOutput.storage != second.storage,
          QStringLiteral("recovery composes new pixels after fail-closed invalidation"));

    auto differentPolicy = enabledPolicy();
    differentPolicy.colorRgb = 0x00FF00U;
    auto independentDecorator = makeWatermarkFrameDecorator(differentPolicy);
    hyremote::RemoteFrame otherPolicyOutput;
    check(independentDecorator(recovered, otherPolicyOutput, error),
          QStringLiteral("independent watermark policy composes"));
    check(otherPolicyOutput.storage && otherPolicyOutput.storage != recoveredOutput.storage,
          QStringLiteral("two separate policy instances do not share cache identity"));
    if (otherPolicyOutput.storage && recoveredOutput.storage)
        check(readPixels(otherPolicyOutput) != readPixels(recoveredOutput),
              QStringLiteral("watermark colour policy changes the actual served pixels"));
}

// No retained strong ownership: an idle/closed RFB worker must not keep the
// extra captured 1080p source or decorated frame pinned solely for caching.
void checkReuseCacheDoesNotPinFrameMemory()
{
    auto decorator = makeWatermarkFrameDecorator(enabledPolicy());
    std::weak_ptr<const hyremote::FrameStorage> captured;
    std::weak_ptr<const hyremote::FrameStorage> decorated;
    {
        auto source = makeFrame(90);
        hyremote::RemoteFrame painted;
        QString error;
        check(decorator(source, painted, error),
              QStringLiteral("weak ownership test composes frame"));
        captured = source.storage;
        decorated = painted.storage;
        check(!captured.expired() && !decorated.expired(),
              QStringLiteral("sources are alive while a consumer holds them"));
    }
    check(captured.expired() && decorated.expired(),
          QStringLiteral("per-run decorator cache pins neither full-frame allocation"));

    auto replacement = makeFrame(91);
    hyremote::RemoteFrame second;
    QString error;
    check(decorator(replacement, second, error),
          QStringLiteral("a new source composes after weak cache anchors expired"));
    check(second.id == replacement.id && second.storage != replacement.storage,
          QStringLiteral("expired caches never publish an unmarked or stale frame"));
}

void checkUnusableFrameIsRefused()
{
    const auto decorator = makeWatermarkFrameDecorator(enabledPolicy());

    hyremote::RemoteFrame unsupported = makeFrame();
    unsupported.geometry.pixelFormat = hyremote::PixelFormat::Bgra8888;
    hyremote::RemoteFrame decorated;
    QString error;
    check(!decorator(unsupported, decorated, error),
          QStringLiteral("a non-RGBA8888 capture is refused instead of streamed unwatermarked"));
    check(!error.isEmpty(), QStringLiteral("the refusal explains itself"));

    hyremote::RemoteFrame noStorage = makeFrame();
    noStorage.storage.reset();
    QString missingError;
    check(!decorator(noStorage, decorated, missingError), QStringLiteral("a frame without storage is refused"));
    check(!missingError.isEmpty(), QStringLiteral("the missing-storage refusal explains itself"));
}

// A mapped external frame is allowed to expose a CPU plane. Its bounds
// must be checked by the decorator rather than inferred from storage kind.
class MappedPlaneStorage final : public hyremote::FrameStorage
{
public:
    MappedPlaneStorage(std::shared_ptr<const hyremote::FrameStorage> storage,
                       std::size_t stride, std::size_t bytes)
        : m_storage(std::move(storage)), m_stride(stride), m_bytes(bytes) {}
    hyremote::StorageKind kind() const noexcept override { return hyremote::StorageKind::External; }
    std::size_t planeCount() const noexcept override { return 1; }
    std::optional<hyremote::PlaneView> mapRead(std::size_t plane) const override
    {
        if (plane != 0)
            return std::nullopt;
        auto view = m_storage->mapRead(plane);
        if (view) {
            view->stride = m_stride;
            view->bytes = m_bytes;
        }
        return view;
    }
    std::string_view externalDomain() const noexcept override { return "watermark-test"; }
    std::shared_ptr<const hyremote::StorageExtension> extension(std::string_view) const override
    { return {}; }
private:
    std::shared_ptr<const hyremote::FrameStorage> m_storage;
    std::size_t m_stride;
    std::size_t m_bytes;
};

void checkMappedPlaneBounds()
{
    const auto decorator = makeWatermarkFrameDecorator(enabledPolicy());
    const auto valid = makeFrame();
    constexpr std::size_t stride = kWidth * 4U;
    constexpr std::size_t bytes = stride * kHeight;
    auto invalid = valid;
    hyremote::RemoteFrame decorated;
    QString error;
    invalid.storage = std::make_shared<MappedPlaneStorage>(valid.storage, stride, bytes - 1);
    check(!decorator(invalid, decorated, error) && !error.isEmpty() && !decorated.storage,
          QStringLiteral("truncated mapped external plane is rejected before reading rows"));
    invalid.storage = std::make_shared<MappedPlaneStorage>(
        valid.storage, std::numeric_limits<std::size_t>::max(), bytes);
    check(!decorator(invalid, decorated, error) && !decorated.storage,
          QStringLiteral("unrepresentable mapped stride is refused"));
    invalid = valid;
    invalid.geometry.size.width = std::numeric_limits<std::uint32_t>::max();
    check(!decorator(invalid, decorated, error) && !decorated.storage,
          QStringLiteral("unrepresentable image width is refused"));
    invalid = valid;
    invalid.geometry.size.height = 0;
    check(!decorator(invalid, decorated, error) && !decorated.storage,
          QStringLiteral("zero-height mapped plane is refused"));
    check(decorator(valid, decorated, error) && decorated.storage && error.isEmpty(),
          QStringLiteral("normal watermark composition recovers after invalid mappings"));
}

void checkProtectedAlphaAndMask()
{
    using namespace HyRemote::detail;
    using namespace hyremote;
    const auto blank = WatermarkPolicy{};
    const auto exactNoMask = ProtectedMask{ProtectedMaskAuthority::NoMask, {}};
    const auto redactAll = ProtectedMask{ProtectedMaskAuthority::HostRectangles,
                                         {{0, 0, kWidth, kHeight}}};
    auto original = makeFrame();
    auto pixels = CpuFrameStorage::createSinglePlane(kWidth * 4, kHeight);
    auto *bytes = reinterpret_cast<uchar *>(pixels->mutablePlane(0));
    for (int i = 0; i < kWidth * kHeight; ++i) {
        bytes[4*i] = 200; bytes[4*i+1] = 80; bytes[4*i+2] = 50; bytes[4*i+3] = 128;
    }
    // Fully transparent hidden RGB must disappear, even outside the mark.
    bytes[7] = 0;
    original.storage = pixels;
    original.geometry.alphaMode = AlphaMode::Straight;
    const auto sourceBytes = readPixels(original);
    QString error;
    RemoteFrame output;
    const auto watermarked = makeProtectedFrameDecorator(enabledPolicy(), exactNoMask);
    check(watermarked(original, output, error), QStringLiteral("actual watermark accepts straight alpha"));
    if (output.storage) {
        const auto out = reinterpret_cast<const uchar *>(output.storage->mapRead(0)->data);
        check(output.geometry.alphaMode == AlphaMode::Opaque
                  && out[0] == rfbOpaqueChannel(200, 128, AlphaMode::Straight)
                  && out[1] == rfbOpaqueChannel(80, 128, AlphaMode::Straight)
                  && out[2] == rfbOpaqueChannel(50, 128, AlphaMode::Straight) && out[3] == 255,
              QStringLiteral("straight RGBA is black-composited exactly like RFB before marking"));
        check(out[4]==0 && out[5]==0 && out[6]==0 && out[7]==255,
              QStringLiteral("fully transparent source cannot leak any hidden RGB"));
        bool opaque = true;
        for (int i = 0; i < kWidth*kHeight; ++i)
            opaque &= out[4*i+3] == 255;
        check(opaque, QStringLiteral("every output pixel is opaque including watermark glyphs"));
    }
    const auto masked = makeProtectedFrameDecorator(enabledPolicy(), redactAll);
    RemoteFrame protectedFrame;
    check(masked(original, protectedFrame, error), QStringLiteral("explicit private source-grid mask is applied"));
    auto black = makeFrame();
    auto blackOwner = CpuFrameStorage::createSinglePlane(kWidth*4, kHeight);
    auto *blackBytes = reinterpret_cast<uchar *>(blackOwner->mutablePlane(0));
    for (int i=0; i<kWidth*kHeight; ++i) {
        blackBytes[4*i]=blackBytes[4*i+1]=blackBytes[4*i+2]=0; blackBytes[4*i+3]=255;
    }
    black.storage=blackOwner;
    RemoteFrame expected;
    check(watermarked(black, expected, error) && protectedFrame.storage && expected.storage
              && readPixels(protectedFrame)==readPixels(expected),
          QStringLiteral("mask-before-watermark equals actual black-frame watermark, no protected content survives"));
    check(readPixels(original)==sourceBytes, QStringLiteral("source transparent RGB remains untouched"));
    auto unknown=makeProtectedFrameDecorator(blank, {ProtectedMaskAuthority::Unknown, {}});
    check(unknown && !unknown(original, output,error) && !output.storage && !error.isEmpty(),
          QStringLiteral("unknown mask authority refuses rather than disabling protection"));
    auto badRect=makeProtectedFrameDecorator(enabledPolicy(),
                {ProtectedMaskAuthority::HostRectangles, {{-1,0,10,10}}});
    check(!badRect(original,output,error) && !output.storage,
          QStringLiteral("out-of-bounds source mask fails closed rather than clips"));
    auto overflow=makeProtectedFrameDecorator(enabledPolicy(),
                {ProtectedMaskAuthority::HostRectangles, {{0,0,UINT32_MAX,1}}});
    check(!overflow(original,output,error) && !output.storage,
          QStringLiteral("overflow-size mask fails closed"));
    auto maskOnly=makeProtectedFrameDecorator(blank,
                {ProtectedMaskAuthority::HostRectangles, {{0,0,1,1}}});
    check(maskOnly(original,output,error) && output.storage,
          QStringLiteral("private explicit mask-only preparation produces an owned frame"));
    if (output.storage) {
        const auto out = reinterpret_cast<const uchar *>(output.storage->mapRead(0)->data);
        check(out[0]==0 && out[1]==0 && out[2]==0 && out[3]==255
                  && out[4]==0 && out[7]==255
                  && out[8]==rfbOpaqueChannel(200,128,AlphaMode::Straight),
              QStringLiteral("private mask replaces exact rectangle and preserves adjacent visible RGB"));
    }
    auto malformed=original;
    malformed.geometry.alphaMode=AlphaMode::Premultiplied;
    check(!watermarked(malformed,output,error) && !output.storage,
          QStringLiteral("malformed premultiplied RGB exceeding alpha is refused"));
}

void checkMetadataCannotReplayCache()
{
    using namespace hyremote;
    const auto decorator = makeWatermarkFrameDecorator(enabledPolicy());
    auto source = makeFrame();
    RemoteFrame first, output;
    QString error;
    check(decorator(source, first,error),QStringLiteral("valid source establishes reuse anchor"));
    auto trial=source;
    trial.timing.pts={};
    check(!decorator(trial,output,error) && !output.storage,
          QStringLiteral("same-storage missing content PTS cannot replay protected cache"));
    trial=source; trial.timing.ptsSource=static_cast<PtsSource>(-1);
    check(!decorator(trial,output,error) && !output.storage,
          QStringLiteral("unknown PTS source fails closed"));
    trial=source; trial.geometry.transform.rotation=static_cast<Rotation>(-1);
    check(!decorator(trial,output,error) && !output.storage,
          QStringLiteral("unknown transform fails closed"));
    trial=source; trial.geometry.alphaMode=static_cast<AlphaMode>(-1);
    check(!decorator(trial,output,error) && !output.storage,
          QStringLiteral("unknown alpha mode fails closed"));
    trial=source; trial.geometry.devicePixelRatio=std::numeric_limits<float>::infinity();
    check(!decorator(trial,output,error) && !output.storage,
          QStringLiteral("non-finite DPR fails closed"));
    trial=source; trial.damage=Damage::fromRegions({{0,0,0,1}});
    check(!decorator(trial,output,error) && !output.storage,
          QStringLiteral("zero damage extent fails closed"));
    trial=source; trial.damage.kind=static_cast<DamageKind>(-1);
    check(!decorator(trial,output,error) && !output.storage,
          QStringLiteral("unknown damage kind fails closed"));
    trial=source; trial.damage=Damage::fromRegions({{-3,7,10,4}});
    check(decorator(trial,output,error) && output.storage && output.damage.regions[0].x==-3,
          QStringLiteral("valid root-coordinate damage remains intact rather than clipped"));
}

void checkTextThatCannotFitIsRefused()
{
    auto policy = enabledPolicy();
    policy.text = QString(128, QLatin1Char('W'));
    const auto decorator = makeWatermarkFrameDecorator(policy);

    const hyremote::RemoteFrame source = makeFrame();
    hyremote::RemoteFrame decorated;
    QString error;
    check(!decorator(source, decorated, error),
          QStringLiteral("text that cannot fit the frame refuses composition"));
    check(error.contains(QStringLiteral("does not fit")), QStringLiteral("the refusal names the reason"));
}

}  // namespace

int main(int argc, char **argv)
{
    QGuiApplication application(argc, argv);

    checkDisabledProducesNoDecorator();
    checkCompositionPreservesIdentityAndSource();
    checkOwnedComposedStorageOutlivesSourceAndDropsPaddedRows();
    checkDevicePixelRatioComesFromTheFrame();
    checkIdenticalSourceStorageReusesOnlyComposedPixels();
    checkReuseInvalidatesOnGeometryAndFailsClosed();
    checkReuseCacheDoesNotPinFrameMemory();
    checkUnusableFrameIsRefused();
    checkMappedPlaneBounds();
    checkProtectedAlphaAndMask();
    checkMetadataCannotReplayCache();
    checkTextThatCannotFitIsRefused();

    QTextStream out(stdout);
    out << (failures == 0 ? "watermark frame decorator checks passed\n"
                          : "watermark frame decorator checks failed\n");
    return failures == 0 ? 0 : 2;
}
