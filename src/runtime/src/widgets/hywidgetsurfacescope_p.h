#ifndef HYWIDGETSURFACESCOPE_P_H
#define HYWIDGETSURFACESCOPE_P_H

#include "detail/hycomponentfactories_p.h"

namespace HyRemote::detail {

// Builds one explicit QWidget target as a bounded application-surface scope: the configured
// widget plus only visible top-level surfaces that Qt can prove are owned/transient descendants.
// This is Runtime-private and does not change the public target API.
TargetComponents createScopedWidgetsTargetComponents(QObject *target, bool remoteInputEnabled);

}  // namespace HyRemote::detail

#endif // HYWIDGETSURFACESCOPE_P_H
