#ifndef HYWIDGETTARGET_P_H
#define HYWIDGETTARGET_P_H

#include "detail/hycomponentfactories_p.h"

namespace HyRemote::detail {

TargetComponents createWidgetsTargetComponents(QObject *target, bool remoteInputEnabled);

}  // namespace HyRemote::detail

#endif // HYWIDGETTARGET_P_H
