#ifndef HYQUICKTARGET_P_H
#define HYQUICKTARGET_P_H

#include "detail/hycomponentfactories_p.h"

class QQuickWindow;

namespace HyRemote::detail {

// Internal: only the ordinary Qt render loops have the verified release barrier.
bool quickNativeWindowEligible(QQuickWindow *window);

// Composite captures one pixel per logical canvas unit (#806); direct Quick
// uses the physical Qt render grid. Internal only, never installed SDK.
TargetComponents createQuickTargetComponents(
    QObject *target, bool remoteInputEnabled,
    bool logicalPixelsForComposite = false);

}  // namespace HyRemote::detail

#endif // HYQUICKTARGET_P_H
