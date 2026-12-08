#include "QmlRemoteAccess.h"

#include "hyaccessinstance_p.h"
#include "detail/hyruntimediagnostics_p.h"

namespace HyRemote::Qml {

QString QmlRemoteAccess::diagnosticReport() const
{
    ::HyRemote::Runtime::DiagnosticSnapshot snapshot =
        m_access ? m_access->diagnosticSnapshot() : ::HyRemote::Runtime::DiagnosticSnapshot{};
    snapshot.integrationRoute = ::HyRemote::Runtime::IntegrationRoute::Qml;
    return ::HyRemote::Runtime::formatDiagnosticReport(snapshot);
}

}  // namespace HyRemote::Qml
