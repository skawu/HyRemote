#ifndef HYWATERMARKFRAMEDECORATOR_P_H
#define HYWATERMARKFRAMEDECORATOR_P_H

// #589 W2b: adapts the pixel compositor to the transport's frame hook. The transport stays free of Qt Gui; the
// Runtime builds this decorator once per started session from the resolved policy. The device pixel ratio comes
// from each frame's own geometry (FrameGeometry::devicePixelRatio), so the watermark keeps its physical size when
// the captured target moves to a differently scaled screen instead of freezing the ratio seen at startup.

#include "transport/hyrfbtransport_p.h"
#include "hywatermarkpolicy_p.h"

#include <vector>

namespace HyRemote::detail {

// Returns an empty decorator when the policy is disabled, which is what keeps the disabled path copy-free: the
// transport then encodes the captured frame itself.
RfbFrameDecorator makeWatermarkFrameDecorator(const WatermarkPolicy &policy);

// Private trusted-host boundary only. Rectangles are in the *source pixel
// grid*, not desktop/root or transformed display coordinates. No application
// API, config or provider can submit them in this product slice; production
// has no mask authority configured and explicitly selects NoMask.
enum class ProtectedMaskAuthority { Unknown, NoMask, HostRectangles };
struct ProtectedMask {
    ProtectedMaskAuthority authority = ProtectedMaskAuthority::Unknown;
    std::vector<hyremote::Rect> rectangles;
};
// The optional-extension qualification budget is not the legacy RFB
// compatibility profile. Both share the real immutable storage ledger.
enum class ProtectedBudgetProfile { LegacyRfb, Qualification64MiB };
RfbFrameDecorator makeProtectedFrameDecorator(const WatermarkPolicy &policy,
                                               ProtectedMask mask,
                                               ProtectedBudgetProfile profile = ProtectedBudgetProfile::LegacyRfb);

}  // namespace HyRemote::detail

#endif // HYWATERMARKFRAMEDECORATOR_P_H
