#ifndef HYRUNTIMEDIAGNOSTICS_P_H
#define HYRUNTIMEDIAGNOSTICS_P_H

#include "hyaccesstypes_p.h"
#include "detail/hyintegrationroute_p.h"
#include "hyhostpaths_p.h"
#include "hywatermarkpolicy_p.h"

#include <HyRemote/RemoteAccessExport.h>

#include <QHostAddress>
#include <QString>

#include <cstddef>
#include <optional>

namespace HyRemote::Runtime {

// #335 private one-Runtime diagnostic truth. This type is intentionally not installed and is not a
// public SDK/ABI promise. Frontends may project/format this snapshot, but must not maintain their own
// copies of the represented Runtime state.
//
// Configured facts describe user intent. Effective facts are observations of a successfully running
// listener only; they are absent while stopped/starting/unavailable or after a failed start. Frontends
// must never infer effective values from configured values on their own.
enum class UiFamily { Unknown, Widgets, Quick, Mixed };

// Classify only actual admitted target families, never the integration route.
constexpr UiFamily classifyUiFamily(bool widgets, bool quick) noexcept
{
    return widgets ? (quick ? UiFamily::Mixed : UiFamily::Widgets)
                   : (quick ? UiFamily::Quick : UiFamily::Unknown);
}

struct DiagnosticSnapshot
{
    IntegrationRoute integrationRoute = IntegrationRoute::Unknown;
    UiFamily uiFamily = UiFamily::Unknown;
    AccessState state = AccessState::Stopped;

    QHostAddress configuredListenAddress;
    QString configuredListenInterface;
    quint16 configuredPort = 0;
    std::optional<QHostAddress> effectiveListenAddress;
    std::optional<quint16> effectivePort;

    SecurityProfile configuredSecurityProfile = SecurityProfile::Insecure;
    std::optional<SecurityProfile> effectiveSecurityProfile;
    bool remoteInputEnabled = false;

    // #591: the shared host-path resolution every route consumes, reported with its provenance so one
    // deployment yields one answer for C++/QML/Generic/QPA instead of each frontend describing its own raw
    // selection. These are locations, never credential material; the secret file is a reference only.
    HyRemote::detail::HostPaths hostPaths;

    // #589: the resolved static text watermark policy. The text itself is deliberately not reported - only its
    // length - because operator text must not leak into a support report; the policy error is reported because
    // an explicitly enabled watermark that cannot be honoured has to be visible.
    HyRemote::detail::WatermarkPolicyResult watermark;
    std::size_t connectedClientCount = 0;
    std::optional<Error> lastError;
};

// One bounded formatter shared by every integration route. It renders only the snapshot truth and
// explicit unknown/none placeholders for fields whose authoritative owners have not been wired yet.
// The symbol is exported only so peer frontend modules can call the one Runtime implementation; this
// private header remains uninstalled and therefore does not create an application SDK/ABI promise.
HYREMOTE_REMOTEACCESS_EXPORT QString formatDiagnosticReport(const DiagnosticSnapshot &snapshot);

}  // namespace HyRemote::Runtime

#endif // HYRUNTIMEDIAGNOSTICS_P_H
