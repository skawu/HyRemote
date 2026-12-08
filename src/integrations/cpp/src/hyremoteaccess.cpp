#include <HyRemote/RemoteAccess.h>

#include "hyaccessinstance_p.h"
#include "detail/hyruntimediagnostics_p.h"

#include <utility>

namespace HyRemote {
namespace {

RemoteAccessState mapState(Runtime::AccessState state)
{
    switch (state) {
    case Runtime::AccessState::Stopped:
        return RemoteAccessState::Stopped;
    case Runtime::AccessState::Starting:
        return RemoteAccessState::Starting;
    case Runtime::AccessState::Running:
        return RemoteAccessState::Running;
    case Runtime::AccessState::Stopping:
        return RemoteAccessState::Stopping;
    case Runtime::AccessState::Faulted:
        return RemoteAccessState::Faulted;
    case Runtime::AccessState::Unavailable:
        return RemoteAccessState::Unavailable;
    }
    return RemoteAccessState::Faulted;
}

Runtime::SecurityProfile mapSecurityProfile(RemoteSecurityProfile profile)
{
    switch (profile) {
    case RemoteSecurityProfile::Insecure:
        return Runtime::SecurityProfile::Insecure;
    case RemoteSecurityProfile::Authenticated:
        return Runtime::SecurityProfile::Authenticated;
    case RemoteSecurityProfile::AuthenticatedEncrypted:
        return Runtime::SecurityProfile::AuthenticatedEncrypted;
    }
    return Runtime::SecurityProfile::Insecure;
}

RemoteSecurityProfile mapSecurityProfile(Runtime::SecurityProfile profile)
{
    switch (profile) {
    case Runtime::SecurityProfile::Insecure:
        return RemoteSecurityProfile::Insecure;
    case Runtime::SecurityProfile::Authenticated:
        return RemoteSecurityProfile::Authenticated;
    case Runtime::SecurityProfile::AuthenticatedEncrypted:
        return RemoteSecurityProfile::AuthenticatedEncrypted;
    }
    return RemoteSecurityProfile::Insecure;
}

detail::WatermarkPosition mapWatermarkPosition(RemoteWatermarkPosition position)
{
    switch (position) {
    case RemoteWatermarkPosition::BottomRight:
        return detail::WatermarkPosition::BottomRight;
    case RemoteWatermarkPosition::BottomLeft:
        return detail::WatermarkPosition::BottomLeft;
    case RemoteWatermarkPosition::TopRight:
        return detail::WatermarkPosition::TopRight;
    case RemoteWatermarkPosition::TopLeft:
        return detail::WatermarkPosition::TopLeft;
    case RemoteWatermarkPosition::Tiled:
        return detail::WatermarkPosition::Tiled;
    }
    return detail::WatermarkPosition::BottomRight;
}

RemoteWatermarkPosition mapWatermarkPosition(detail::WatermarkPosition position)
{
    switch (position) {
    case detail::WatermarkPosition::BottomRight:
        return RemoteWatermarkPosition::BottomRight;
    case detail::WatermarkPosition::BottomLeft:
        return RemoteWatermarkPosition::BottomLeft;
    case detail::WatermarkPosition::TopRight:
        return RemoteWatermarkPosition::TopRight;
    case detail::WatermarkPosition::TopLeft:
        return RemoteWatermarkPosition::TopLeft;
    case detail::WatermarkPosition::Tiled:
        return RemoteWatermarkPosition::Tiled;
    }
    return RemoteWatermarkPosition::BottomRight;
}

QString watermarkColorText(quint32 rgb)
{
    return QStringLiteral("#%1").arg(rgb & 0xFFFFFFU, 6, 16, QLatin1Char('0')).toUpper();
}

RemoteAccessErrorCode mapErrorCode(Runtime::ErrorCode code)
{
    switch (code) {
    case Runtime::ErrorCode::InvalidConfiguration:
        return RemoteAccessErrorCode::InvalidConfiguration;
    case Runtime::ErrorCode::TargetAdapterUnavailable:
        return RemoteAccessErrorCode::TargetAdapterUnavailable;
    case Runtime::ErrorCode::TransportUnavailable:
        return RemoteAccessErrorCode::TransportUnavailable;
    case Runtime::ErrorCode::RemoteInputUnavailable:
        return RemoteAccessErrorCode::RemoteInputUnavailable;
    case Runtime::ErrorCode::SecurityUnavailable:
        return RemoteAccessErrorCode::SecurityUnavailable;
    case Runtime::ErrorCode::StartFailed:
        return RemoteAccessErrorCode::StartFailed;
    case Runtime::ErrorCode::RuntimeFailure:
        return RemoteAccessErrorCode::RuntimeFailure;
    case Runtime::ErrorCode::Cancelled:
        return RemoteAccessErrorCode::Cancelled;
    }
    return RemoteAccessErrorCode::RuntimeFailure;
}

RemoteAccessError mapError(const Runtime::Error &error)
{
    return RemoteAccessError{mapErrorCode(error.code), error.message, error.recoverable};
}

}  // namespace

struct RemoteAccess::Impl
{
    explicit Impl(QObject *target)
        : access(target)
    {
    }

    Runtime::AccessInstance access;
};

RemoteAccess::RemoteAccess(QObject *target)
    : m_impl(std::make_unique<Impl>(target))
{
}

RemoteAccess::~RemoteAccess()
{
    stop();
}

RemoteAccess::RemoteAccess(RemoteAccess &&) noexcept = default;
RemoteAccess &RemoteAccess::operator=(RemoteAccess &&) noexcept = default;

QObject *RemoteAccess::target() const noexcept
{
    return m_impl ? m_impl->access.target() : nullptr;
}

bool RemoteAccess::setTarget(QObject *target)
{
    return m_impl && m_impl->access.setTarget(target);
}

QHostAddress RemoteAccess::listenAddress() const
{
    return m_impl ? m_impl->access.listenAddress() : QHostAddress{};
}

bool RemoteAccess::setListenAddress(const QHostAddress &address)
{
    return m_impl && m_impl->access.setListenAddress(address);
}

QString RemoteAccess::listenInterface() const
{
    return m_impl ? m_impl->access.listenInterface() : QString{};
}

bool RemoteAccess::setListenInterface(const QString &identity)
{
    return m_impl && m_impl->access.setListenInterface(identity);
}

quint16 RemoteAccess::port() const noexcept
{
    return m_impl ? m_impl->access.port() : 0;
}

bool RemoteAccess::setPort(quint16 port)
{
    return m_impl && m_impl->access.setPort(port);
}

bool RemoteAccess::remoteInputEnabled() const noexcept
{
    return m_impl && m_impl->access.remoteInputEnabled();
}

bool RemoteAccess::setRemoteInputEnabled(bool enabled)
{
    return m_impl && m_impl->access.setRemoteInputEnabled(enabled);
}

RemoteSecurityProfile RemoteAccess::securityProfile() const noexcept
{
    return m_impl ? mapSecurityProfile(m_impl->access.securityProfile()) : RemoteSecurityProfile::Insecure;
}

bool RemoteAccess::setSecurityProfile(RemoteSecurityProfile profile)
{
    return m_impl && m_impl->access.setSecurityProfile(mapSecurityProfile(profile));
}

QString RemoteAccess::securityConfigFile() const
{
    return m_impl ? m_impl->access.securityConfigFile() : QString{};
}

bool RemoteAccess::setSecurityConfigFile(const QString &path)
{
    return m_impl && m_impl->access.setSecurityConfigFile(path);
}

RemoteWatermark RemoteAccess::watermark() const
{
    RemoteWatermark result;
    if (!m_impl)
        return result;
    const detail::WatermarkPolicy policy = m_impl->access.watermarkPolicy().policy;
    result.text = policy.text;
    result.position = mapWatermarkPosition(policy.position);
    result.opacity = policy.opacity;
    result.fontPointSize = policy.fontPointSize;
    result.colorRgb = watermarkColorText(policy.colorRgb);
    return result;
}

bool RemoteAccess::setWatermark(const RemoteWatermark &watermark)
{
    if (!m_impl)
        return false;

    detail::WatermarkPolicyRequest request;
    // Only a genuinely empty text means "disabled". Whitespace-only text is an operator request that fails
    // validation: treating it as disabled here would silently drop a watermark the caller asked for, and start()
    // would then stream an unmarked picture.
    request.enabled = !watermark.text.isEmpty();
    request.text = watermark.text;
    request.position = mapWatermarkPosition(watermark.position);
    request.opacity = watermark.opacity;
    request.fontPointSize = watermark.fontPointSize;
    request.color = watermark.colorRgb;
    if (!m_impl->access.setWatermarkPolicy(request))
        return false;
    // The Runtime keeps the rejected policy visible in the diagnostic report; the product API still answers
    // truthfully that the requested watermark is not renderable.
    return m_impl->access.watermarkPolicy().ok();
}

void RemoteAccess::clearWatermark()
{
    if (m_impl)
        m_impl->access.setWatermarkPolicy(detail::WatermarkPolicyRequest{});
}

bool RemoteAccess::start()
{
    return m_impl && m_impl->access.start();
}

void RemoteAccess::stop() noexcept
{
    if (m_impl)
        m_impl->access.stop();
}

RemoteAccessState RemoteAccess::state() const
{
    return m_impl ? mapState(m_impl->access.state()) : RemoteAccessState::Stopped;
}

std::size_t RemoteAccess::connectedClientCount() const noexcept
{
    return m_impl ? m_impl->access.connectedClientCount() : 0;
}

std::optional<RemoteAccessError> RemoteAccess::lastError() const
{
    if (!m_impl)
        return std::nullopt;
    const std::optional<Runtime::Error> error = m_impl->access.lastError();
    return error ? std::optional<RemoteAccessError>{mapError(*error)} : std::nullopt;
}

QString RemoteAccess::diagnosticReport() const
{
    Runtime::DiagnosticSnapshot snapshot = m_impl ? m_impl->access.diagnosticSnapshot()
                                                   : Runtime::DiagnosticSnapshot{};
    snapshot.integrationRoute = Runtime::IntegrationRoute::Cpp;
    return Runtime::formatDiagnosticReport(snapshot);
}

void RemoteAccess::clearError()
{
    if (m_impl)
        m_impl->access.clearError();
}

}  // namespace HyRemote
