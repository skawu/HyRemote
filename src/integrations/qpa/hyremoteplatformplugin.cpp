#include "hyqpaconfig_p.h"

#include "automatic/hyautomaticaccessconfig_p.h"
#include "automatic/hyautomaticaccesscontroller_p.h"
#include "detail/hywindowsunicodelaunch_p.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDebug>
#include <QtCore/QDir>
#include <QtCore/QLibraryInfo>
#include <QtCore/QStringList>
#include <qpa/qplatformintegrationfactory_p.h>
#include <qpa/qplatformintegration.h>
#include <qpa/qplatformintegrationplugin.h>

#ifdef HYREMOTE_QPA_A1_RUNTIME_IDENTITY
#include <QtCore/QCryptographicHash>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#endif

#include <memory>
#include <utility>

QT_BEGIN_NAMESPACE
namespace {

static_assert(QT_VERSION == QT_VERSION_CHECK(HYREMOTE_QPA_QT_VERSION_MAJOR,
                                              HYREMOTE_QPA_QT_VERSION_MINOR,
                                              HYREMOTE_QPA_QT_VERSION_PATCH),
              "HyRemote QPA must be rebuilt for the exact supported Qt private ABI");

using AutomaticController = ::HyRemote::Runtime::Automatic::AccessController;
using AutomaticConfig = ::HyRemote::Runtime::Automatic::AccessConfig;

std::unique_ptr<AutomaticController> g_remoteController;
bool g_cleanupRegistered = false;

void cleanupRemoteController()
{
    if (g_remoteController)
        g_remoteController->stop();
    g_remoteController.reset();
}

QString referenceNativeDelegate()
{
#ifdef Q_OS_WIN
    return QStringLiteral("windows");
#elif defined(Q_OS_LINUX)
    return QStringLiteral("xcb");
#else
    return {};
#endif
}

#ifdef HYREMOTE_QPA_A1_RUNTIME_IDENTITY
// A1 remains qualification only: verify actual loaded native Qt DLLs and
// candidate qwindows bytes, not merely their advertised patch version.
// This guards accidental mixed installations, not hostile code in-process.
bool a1FileIdentity(const QString &path, const QByteArray &expected)
{
    QFile source(path);
    if (!source.open(QIODevice::ReadOnly))
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return hash.addData(&source) && hash.result().toHex() == expected;
}

bool a1LoadedModuleIdentity(const wchar_t *name, const QByteArray &expected)
{
    // GetModuleHandleW(name) alone is ambiguous if more than one module
    // with the same basename is loaded. Reject an incomplete enumeration,
    // any ambiguity, or a missing module before hashing the precise path.
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32,
                                                    GetCurrentProcessId());
    if (snapshot == INVALID_HANDLE_VALUE)
        return false;
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    HMODULE module = nullptr;
    unsigned count = 0;
    if (!Module32FirstW(snapshot, &entry)) {
        CloseHandle(snapshot);
        return false;
    }
    do {
        if (QString::fromWCharArray(entry.szModule).compare(QString::fromWCharArray(name),
                                                           Qt::CaseInsensitive) == 0) {
            module = entry.hModule;
            ++count;
        }
    } while (Module32NextW(snapshot, &entry));
    const bool complete = GetLastError() == ERROR_NO_MORE_FILES;
    CloseHandle(snapshot);
    if (!complete || count != 1 || !module)
        return false;
    wchar_t path[32768];
    const DWORD size = GetModuleFileNameW(module, path, DWORD(sizeof(path) / sizeof(path[0])));
    if (!size || size >= DWORD(sizeof(path) / sizeof(path[0])))
        return false;
    return a1FileIdentity(QString::fromWCharArray(path, int(size)), expected);
}

bool a1CheckNativeCandidate(const QString &path, bool required, bool &found)
{
    const QFileInfo candidate(path);
    if (!candidate.exists())
        return !required;
    if (!candidate.isFile()
        || !a1FileIdentity(candidate.absoluteFilePath(), QByteArrayLiteral(HYREMOTE_QPA_A1_QWindowsIntegrationPlugin_SHA)))
        return false;
    found = true;
    return true;
}

bool a1NativeCandidatesIdentity()
{
    if (!a1LoadedModuleIdentity(L"Qt6Core.dll", QByteArrayLiteral(HYREMOTE_QPA_A1_Core_SHA))
        || !a1LoadedModuleIdentity(L"Qt6Gui.dll", QByteArrayLiteral(HYREMOTE_QPA_A1_Gui_SHA)))
        return false;
    QStringList roots = QCoreApplication::libraryPaths();
    roots.append(QLibraryInfo::path(QLibraryInfo::PluginsPath));
    // Qt's normal plugin roots and explicit extra paths are different
    // inputs. Check the raw environment too, rather than trusting when
    // QGuiApplication incorporated it into libraryPaths().
    const QString extraRoots = qEnvironmentVariable("QT_PLUGIN_PATH");
    if (!extraRoots.isEmpty())
        roots.append(extraRoots.split(QDir::listSeparator(), Qt::SkipEmptyParts));
    roots.removeDuplicates();
    bool found = false;
    for (const QString &root : roots) {
        if (!a1CheckNativeCandidate(QDir(root).filePath(QStringLiteral("platforms/qwindows.dll")),
                                    false, found))
            return false;
    }
    // QT_QPA_PLATFORM_PLUGIN_PATH names the platform-plugin directory
    // itself, not a normal plugin root. A1 refuses an explicit path
    // without the qualified native payload (even if fallback is possible).
    const QString platformPath = qEnvironmentVariable("QT_QPA_PLATFORM_PLUGIN_PATH");
    if (!platformPath.isEmpty()
        && !a1CheckNativeCandidate(QDir(platformPath).filePath(QStringLiteral("qwindows.dll")),
                                   true, found))
        return false;
    return found;
}
#endif

::HyRemote::Runtime::SecurityProfile runtimeSecurityProfile(::HyRemote::Qpa::SecurityProfile profile)
{
    switch (profile) {
    case ::HyRemote::Qpa::SecurityProfile::Insecure:
        return ::HyRemote::Runtime::SecurityProfile::Insecure;
    case ::HyRemote::Qpa::SecurityProfile::Authenticated:
        return ::HyRemote::Runtime::SecurityProfile::Authenticated;
    case ::HyRemote::Qpa::SecurityProfile::AuthenticatedEncrypted:
        return ::HyRemote::Runtime::SecurityProfile::AuthenticatedEncrypted;
    }
    return ::HyRemote::Runtime::SecurityProfile::Insecure;
}

AutomaticConfig automaticConfig(::HyRemote::Qpa::RemoteConfig config)
{
    AutomaticConfig result;
    result.integrationRoute = ::HyRemote::Runtime::IntegrationRoute::Qpa;
    result.listenAddress = std::move(config.listenAddress);
    result.port = config.port;
    result.remoteInputEnabled = config.remoteInputEnabled;
    result.securityProfile = runtimeSecurityProfile(config.securityProfile);
    result.securityConfigFile = std::move(config.securityConfigFile);
    // #589: pass the operator's watermark request through unchanged; the shared Runtime policy owns the rest.
    result.watermarkText = std::move(config.watermarkText);
    result.watermarkPosition = std::move(config.watermarkPosition);
    result.watermarkOpacity = config.watermarkOpacity;
    result.watermarkFontPointSize = config.watermarkFontPointSize;
    result.watermarkColor = std::move(config.watermarkColor);
    // #761: the off switch is an intent like any other, so it has to reach the runtime; dropping it here would let the
    // parser accept "off" and then leave the stored watermark active.
    result.watermarkOff = config.watermarkOff;
    return result;
}

bool armRemoteRuntime(::HyRemote::Qpa::RemoteConfig config)
{
    // QPA integration creation occurs before Qt allows a platform plugin to create the event
    // dispatcher. The shared controller therefore installs only passive application observation here;
    // it does not schedule its initial zero-timer. Real Show/geometry/focus events occur after the
    // native integration is established and drive the normal refresh path.
    auto controller = std::make_unique<AutomaticController>(automaticConfig(std::move(config)));
    if (!controller->start(false))
        return false;

    g_remoteController = std::move(controller);
    if (!g_cleanupRegistered) {
        qAddPostRoutine(&cleanupRemoteController);
        g_cleanupRegistered = true;
    }
    return true;
}

class HyRemotePlatformIntegrationPlugin final : public QPlatformIntegrationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QPlatformIntegrationFactoryInterface_iid FILE "hyremote.json")

public:
    QPlatformIntegration *create(const QString &key,
                                 const QStringList &paramList,
                                 int &argc,
                                 char **argv) override
    {
        if (key.compare(QStringLiteral("hyremote"), Qt::CaseInsensitive) != 0)
            return nullptr;

        const QString identityError =
            ::HyRemote::Qpa::runtimeIdentityError(QString::fromLatin1(qVersion()),
                                                 HYREMOTE_QPA_QT_VERSION_MAJOR,
                                                 HYREMOTE_QPA_QT_VERSION_MINOR,
                                                 HYREMOTE_QPA_QT_VERSION_PATCH);
        if (!identityError.isEmpty()) {
            qCritical().noquote() << identityError;
            return nullptr;
        }

        QStringList delegateParameters =
            ::HyRemote::detail::recoverActualWindowsQpaWatermark(paramList);
        ::HyRemote::Qpa::RemoteConfig remoteConfig;
        QString remoteConfigError;
        if (!::HyRemote::Qpa::parseRemoteConfig(delegateParameters, remoteConfig, remoteConfigError)) {
            qWarning() << "HyRemote QPA rejected remote configuration:" << remoteConfigError;
            return nullptr;
        }

        const QString delegateName = ::HyRemote::Qpa::requestedNativeDelegate(
            delegateParameters, referenceNativeDelegate());
        if (delegateName.isEmpty()) {
            qCritical().noquote()
                << QStringLiteral("HyRemote QPA rejected the requested platform delegate; this payload only "
                                  "decorates '%1' for the exact Qt %2.%3.%4 private ABI, and never falls back to "
                                  "another delegate.")
                       .arg(referenceNativeDelegate())
                       .arg(HYREMOTE_QPA_QT_VERSION_MAJOR)
                       .arg(HYREMOTE_QPA_QT_VERSION_MINOR)
                       .arg(HYREMOTE_QPA_QT_VERSION_PATCH);
            return nullptr;
        }

        // Factory Trampoline: create the real native Qt platform integration and return that exact
        // object to QGuiApplication. HyRemote does not wrap/reimplement QPlatformIntegration and
        // therefore does not have to mirror protected virtuals or backend-specific native interfaces.
#ifdef HYREMOTE_QPA_A1_RUNTIME_IDENTITY
        if (!a1NativeCandidatesIdentity()) {
            qCritical() << "HyRemote A1 rejected incompatible loaded Qt or qwindows candidate identity";
            return nullptr;
        }
#endif
        QPlatformIntegration *delegate =
            QPlatformIntegrationFactory::create(delegateName,
                                                delegateParameters,
                                                argc,
                                                argv);
        if (!delegate) {
            qCritical().noquote()
                << QStringLiteral("HyRemote QPA could not create the native delegate '%1' required for the "
                                  "exact Qt %2.%3.%4 private ABI; platform plugin path '%5'; library paths: %6.")
                       .arg(delegateName)
                       .arg(HYREMOTE_QPA_QT_VERSION_MAJOR)
                       .arg(HYREMOTE_QPA_QT_VERSION_MINOR)
                       .arg(HYREMOTE_QPA_QT_VERSION_PATCH)
                       .arg(QDir::toNativeSeparators(QLibraryInfo::path(QLibraryInfo::PluginsPath)),
                            QCoreApplication::libraryPaths().join(QStringLiteral(", ")));
            return nullptr;
        }

#ifdef HYREMOTE_QPA_A1_RUNTIME_IDENTITY
        if (!a1LoadedModuleIdentity(L"qwindows.dll", QByteArrayLiteral(HYREMOTE_QPA_A1_QWindowsIntegrationPlugin_SHA))) {
            qCritical() << "HyRemote A1 rejected actual loaded qwindows identity";
            delete delegate;
            return nullptr;
        }
#endif

        // Remote capability is sidecar behavior. A failure to arm HyRemote must never invalidate the
        // native QPA that Qt successfully created; the local application remains authoritative/live.
        cleanupRemoteController();
        if (!armRemoteRuntime(std::move(remoteConfig))) {
            qWarning() << "HyRemote QPA could not arm automatic remote access; native delegate remains active:"
                       << delegateName;
        }

        qInfo() << "HyRemote QPA Factory Trampoline active; native delegate:" << delegateName;
        return delegate;
    }
};

}  // namespace
QT_END_NAMESPACE

#include "hyremoteplatformplugin.moc"
