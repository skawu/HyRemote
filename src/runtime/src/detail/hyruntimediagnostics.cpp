#include "detail/hyruntimediagnostics_p.h"

#include <QtGlobal>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStringList>

namespace HyRemote::Runtime {
namespace {

QString integrationRouteName(IntegrationRoute route)
{
    switch (route) {
    case IntegrationRoute::Unknown: return QStringLiteral("unknown");
    case IntegrationRoute::Cpp: return QStringLiteral("cpp");
    case IntegrationRoute::Qml: return QStringLiteral("qml");
    case IntegrationRoute::Generic: return QStringLiteral("generic");
    case IntegrationRoute::Qpa: return QStringLiteral("qpa");
    }
    return QStringLiteral("unknown");
}

QString uiFamilyName(UiFamily family)
{
    switch (family) {
    case UiFamily::Unknown: return QStringLiteral("unknown");
    case UiFamily::Widgets: return QStringLiteral("widgets");
    case UiFamily::Quick: return QStringLiteral("quick");
    case UiFamily::Mixed: return QStringLiteral("mixed");
    }
    return QStringLiteral("unknown");
}

QString stateName(AccessState state)
{
    switch (state) {
    case AccessState::Stopped: return QStringLiteral("Stopped");
    case AccessState::Starting: return QStringLiteral("Starting");
    case AccessState::Running: return QStringLiteral("Running");
    case AccessState::Stopping: return QStringLiteral("Stopping");
    case AccessState::Faulted: return QStringLiteral("Faulted");
    case AccessState::Unavailable: return QStringLiteral("Unavailable");
    }
    return QStringLiteral("unknown");
}

QString securityName(SecurityProfile profile)
{
    switch (profile) {
    case SecurityProfile::Insecure: return QStringLiteral("Insecure");
    case SecurityProfile::Authenticated: return QStringLiteral("Authenticated");
    case SecurityProfile::AuthenticatedEncrypted: return QStringLiteral("AuthenticatedEncrypted");
    }
    return QStringLiteral("unknown");
}

QString errorCodeName(ErrorCode code)
{
    switch (code) {
    case ErrorCode::InvalidConfiguration: return QStringLiteral("InvalidConfiguration");
    case ErrorCode::TargetAdapterUnavailable: return QStringLiteral("TargetAdapterUnavailable");
    case ErrorCode::TransportUnavailable: return QStringLiteral("TransportUnavailable");
    case ErrorCode::RemoteInputUnavailable: return QStringLiteral("RemoteInputUnavailable");
    case ErrorCode::SecurityUnavailable: return QStringLiteral("SecurityUnavailable");
    case ErrorCode::StartFailed: return QStringLiteral("StartFailed");
    case ErrorCode::RuntimeFailure: return QStringLiteral("RuntimeFailure");
    case ErrorCode::Cancelled: return QStringLiteral("Cancelled");
    }
    return QStringLiteral("unknown");
}

QString boundedOneLine(QString value)
{
    value.replace(QLatin1Char('\r'), QLatin1Char(' '));
    value.replace(QLatin1Char('\n'), QLatin1Char(' '));
    value.replace(QLatin1Char('\t'), QLatin1Char(' '));
    constexpr qsizetype maxLength = 512;
    if (value.size() > maxLength)
        value = value.left(maxLength - 3) + QStringLiteral("...");
    return value;
}

QString configuredListener(const DiagnosticSnapshot &snapshot)
{
    if (!snapshot.configuredListenInterface.isEmpty()) {
        return QStringLiteral("interface:%1:%2")
            .arg(snapshot.configuredListenInterface)
            .arg(snapshot.configuredPort);
    }
    return QStringLiteral("address:%1:%2")
        .arg(snapshot.configuredListenAddress.toString())
        .arg(snapshot.configuredPort);
}

QString effectiveListener(const DiagnosticSnapshot &snapshot)
{
    if (!snapshot.effectiveListenAddress || !snapshot.effectivePort)
        return QStringLiteral("none");
    return QStringLiteral("%1:%2")
        .arg(snapshot.effectiveListenAddress->toString())
        .arg(*snapshot.effectivePort);
}

// #591: a resolved host-path fact is either a bounded, single-line location or the explicit `none`
// placeholder. Provenance is reported separately so a support report can tell an explicit selection from
// an environment selector, a configuration-relative default and a platform default.
QString hostPathLocation(const HyRemote::detail::HostPathSelection &selection)
{
    return selection.isSet() ? boundedOneLine(selection.value) : QStringLiteral("none");
}

QString hostPathOrigin(const HyRemote::detail::HostPathSelection &selection)
{
    return QString::fromLatin1(HyRemote::detail::hostPathOriginName(selection.origin));
}

// #589: the watermark facts a support report may carry. The operator's text is never printed, only its
// length, so product text cannot leak into a bug report.
QString watermarkColor(quint32 rgb)
{
    return QStringLiteral("#%1").arg(rgb, 6, 16, QLatin1Char('0')).toUpper();
}

QString hyremoteVersion()
{
    const QString version = QString::fromLatin1(HYREMOTE_DIAGNOSTIC_VERSION);
    return version == QStringLiteral("0.0.0") || version.isEmpty() ? QStringLiteral("unknown") : version;
}

QString buildIdentity()
{
    // Make the provenance discoverable with read-only ELF/PE string inspection
    // even when Generic is injected into an application that does not capture
    // Qt info messages or carry HYREMOTE-MANIFEST.txt alongside its executable.
    // This string is compiled *into* the shared Runtime, not inferred from the
    // application directory; the actual ELF still needs an independent hash.
    // Static storage preserves a complete binary string across optimized
    // builds; a local automatic constexpr array may be lowered to stack
    // chunks that ELF/PE string inspection cannot find.
    static constexpr char marker[] = "HYREMOTE_BUILD_SOURCE_SHA=" HYREMOTE_DIAGNOSTIC_SOURCE_SHA;
    const QString sourceSha = QString::fromLatin1(marker)
                                  .mid(sizeof("HYREMOTE_BUILD_SOURCE_SHA=") - 1);
    const QString buildType = QString::fromLatin1(HYREMOTE_DIAGNOSTIC_BUILD_TYPE);
    if (sourceSha.isEmpty() || sourceSha == QStringLiteral("unknown"))
        return QStringLiteral("unknown");
    // Kept byte-for-byte comparable with DEPLOYMENT_IDENTITY. Installed
    // consumer checks require this frozen two-field schema; the optional
    // Git vs archive origin is reported as a *separate* diagnostic field.
    return QStringLiteral("source_sha=%1,build_type=%2")
        .arg(sourceSha, buildType.isEmpty() ? QStringLiteral("unknown") : buildType);
}

QString buildSourceOrigin()
{
    const QString origin = QString::fromLatin1(HYREMOTE_DIAGNOSTIC_SOURCE_ORIGIN);
    return origin == QStringLiteral("git") || origin == QStringLiteral("supplied")
        ? origin : QStringLiteral("unknown");
}

QString buildFact(const char *value)
{
    const QString fact = QString::fromLatin1(value);
    return fact.isEmpty() ? QStringLiteral("unknown") : fact;
}

bool isSafeIdentityToken(const QString &value)
{
    if (value.isEmpty() || value.size() > 128)
        return false;
    for (const QChar ch : value) {
        if (!ch.isLetterOrNumber() && ch != QLatin1Char('.') && ch != QLatin1Char('_')
            && ch != QLatin1Char('+') && ch != QLatin1Char('-'))
            return false;
    }
    return true;
}

QString deploymentIdentity()
{
    // An early C++ diagnostic call may precede QCoreApplication construction. Do not let that
    // provisional state permanently cache "unknown"; once an application exists, deployment
    // identity is immutable for the process and can be parsed exactly once.
    if (!QCoreApplication::instance())
        return QStringLiteral("unknown");

    // Deployment identity cannot change meaningfully while this process is running. Cache the
    // bounded manifest parse so event-driven diagnostic reports never turn into filesystem polling.
    static const QString identity = [] {
        const QString applicationDir = QCoreApplication::applicationDirPath();
        if (applicationDir.isEmpty())
            return QStringLiteral("unknown");

        QFile manifest(QDir(applicationDir).filePath(QStringLiteral("HYREMOTE-MANIFEST.txt")));
        if (!manifest.open(QIODevice::ReadOnly | QIODevice::Text) || manifest.size() <= 0
            || manifest.size() > 64 * 1024)
            return QStringLiteral("unknown");

        QString sourceSha;
        QString buildType;
        bool sawSourceSha = false;
        bool sawBuildType = false;
        const QStringList lines = QString::fromUtf8(manifest.readAll()).split(QLatin1Char('\n'));
        for (const QString &line : lines) {
            if (line.startsWith(QStringLiteral("SOURCE_SHA="))) {
                if (sawSourceSha)
                    return QStringLiteral("unknown");
                sawSourceSha = true;
                sourceSha = line.mid(QStringLiteral("SOURCE_SHA=").size()).trimmed();
            } else if (line.startsWith(QStringLiteral("BUILD_TYPE="))) {
                if (sawBuildType)
                    return QStringLiteral("unknown");
                sawBuildType = true;
                buildType = line.mid(QStringLiteral("BUILD_TYPE=").size()).trimmed();
            }
        }

        if (sourceSha == QStringLiteral("unknown") || !isSafeIdentityToken(sourceSha)
            || !isSafeIdentityToken(buildType))
            return QStringLiteral("unknown");

        return QStringLiteral("source_sha=%1,build_type=%2").arg(sourceSha, buildType);
    }();
    return identity;
}

}  // namespace

QString formatDiagnosticReport(const DiagnosticSnapshot &snapshot)
{
    QStringList lines;
    lines.reserve(32);

    lines << QStringLiteral("HYREMOTE_VERSION=%1").arg(hyremoteVersion())
          << QStringLiteral("BUILD_IDENTITY=%1").arg(buildIdentity())
          << QStringLiteral("BUILD_SOURCE_ORIGIN=%1").arg(buildSourceOrigin())
          << QStringLiteral("QT_VERSION=%1").arg(QString::fromLatin1(QT_VERSION_STR))
          << QStringLiteral("OS=%1").arg(buildFact(HYREMOTE_DIAGNOSTIC_OS))
          << QStringLiteral("ARCH=%1").arg(buildFact(HYREMOTE_DIAGNOSTIC_ARCH))
          << QStringLiteral("INTEGRATION_ROUTE=%1").arg(integrationRouteName(snapshot.integrationRoute))
          << QStringLiteral("UI_FAMILY=%1").arg(uiFamilyName(snapshot.uiFamily))
          << QStringLiteral("STATE=%1").arg(stateName(snapshot.state))
          << QStringLiteral("LISTENER_CONFIGURED=%1").arg(configuredListener(snapshot))
          << QStringLiteral("LISTENER_EFFECTIVE=%1").arg(effectiveListener(snapshot))
          << QStringLiteral("SECURITY_PROFILE=%1").arg(securityName(snapshot.configuredSecurityProfile))
          << QStringLiteral("SECURITY_ENABLED=%1")
                 .arg(snapshot.configuredSecurityProfile == SecurityProfile::Insecure
                          ? QStringLiteral("false")
                          : QStringLiteral("true"))
          << QStringLiteral("REMOTE_INPUT=%1")
                 .arg(snapshot.remoteInputEnabled ? QStringLiteral("true") : QStringLiteral("false"))
          << QStringLiteral("CONNECTED_CLIENTS=%1").arg(snapshot.connectedClientCount)
          << QStringLiteral("HOST_CONFIG_FILE=%1").arg(hostPathLocation(snapshot.hostPaths.configFile))
          << QStringLiteral("HOST_CONFIG_FILE_ORIGIN=%1").arg(hostPathOrigin(snapshot.hostPaths.configFile))
          << QStringLiteral("HOST_STATE_DIR=%1").arg(hostPathLocation(snapshot.hostPaths.stateDir))
          << QStringLiteral("HOST_STATE_DIR_ORIGIN=%1").arg(hostPathOrigin(snapshot.hostPaths.stateDir))
          << QStringLiteral("HOST_SECRET_FILE=%1").arg(hostPathLocation(snapshot.hostPaths.secretFile))
          << QStringLiteral("HOST_SECRET_FILE_ORIGIN=%1").arg(hostPathOrigin(snapshot.hostPaths.secretFile))
          << QStringLiteral("HOST_PATHS_ERROR=%1")
                 .arg(snapshot.hostPaths.ok() ? QStringLiteral("none")
                                              : boundedOneLine(snapshot.hostPaths.error()))
          << QStringLiteral("WATERMARK_ENABLED=%1")
                 .arg(snapshot.watermark.policy.enabled ? QStringLiteral("true") : QStringLiteral("false"))
          << QStringLiteral("WATERMARK_POSITION=%1")
                 .arg(HyRemote::detail::watermarkPositionName(snapshot.watermark.policy.position))
          << QStringLiteral("WATERMARK_OPACITY=%1")
                 .arg(QString::number(snapshot.watermark.policy.opacity, 'g', 4))
          << QStringLiteral("WATERMARK_FONT_SIZE=%1").arg(snapshot.watermark.policy.fontPointSize)
          << QStringLiteral("WATERMARK_COLOR=%1").arg(watermarkColor(snapshot.watermark.policy.colorRgb))
          << QStringLiteral("WATERMARK_TEXT_CODE_UNITS=%1").arg(snapshot.watermark.policy.text.size())
          << QStringLiteral("WATERMARK_POLICY_ERROR=%1")
                 .arg(snapshot.watermark.ok() ? QStringLiteral("none")
                                              : boundedOneLine(snapshot.watermark.error));

    if (snapshot.lastError) {
        lines << QStringLiteral("LAST_ERROR_CODE=%1").arg(errorCodeName(snapshot.lastError->code))
              << QStringLiteral("LAST_ERROR_MESSAGE=%1").arg(boundedOneLine(snapshot.lastError->message))
              << QStringLiteral("LAST_ERROR_RECOVERABLE=%1")
                     .arg(snapshot.lastError->recoverable ? QStringLiteral("true") : QStringLiteral("false"));
    } else {
        lines << QStringLiteral("LAST_ERROR_CODE=none")
              << QStringLiteral("LAST_ERROR_MESSAGE=none")
              << QStringLiteral("LAST_ERROR_RECOVERABLE=none");
    }

    lines << QStringLiteral("DEPLOYMENT_IDENTITY=%1").arg(deploymentIdentity());
    return lines.join(QLatin1Char('\n'));
}

}  // namespace HyRemote::Runtime
