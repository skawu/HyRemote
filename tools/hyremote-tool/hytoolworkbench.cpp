#include "hytoolworkbench.h"

#include "hybasicdiagnostics.h"

#include <QBuffer>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMessageBox>
#include <QSaveFile>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QStringList>

#include <array>
#include <cstdio>

namespace {

QString localized(bool chinese, const char *english, const char *zh)
{
    return chinese ? QString::fromUtf8(zh) : QString::fromUtf8(english);
}

QString stateText(RfbClient::State state, bool chinese)
{
    switch (state) {
    case RfbClient::State::Disconnected: return localized(chinese, "Disconnected", "未连接");
    case RfbClient::State::Connecting: return localized(chinese, "Connecting", "连接中");
    case RfbClient::State::Handshaking: return localized(chinese, "Handshaking", "握手中");
    case RfbClient::State::Connected: return localized(chinese, "Connected", "已连接");
    case RfbClient::State::Failed: return localized(chinese, "Failed", "失败");
    }
    return {};
}

QString diagnosticStageText(ToolDiagStage stage, bool chinese)
{
    switch (stage) {
    case ToolDiagStage::Disconnected: return localized(chinese, "Disconnected", "未连接");
    case ToolDiagStage::Connecting: return localized(chinese, "Connecting", "连接中");
    case ToolDiagStage::Handshaking: return localized(chinese, "Handshaking", "握手中");
    case ToolDiagStage::Connected: return localized(chinese, "Connected", "已连接");
    case ToolDiagStage::Failed: return localized(chinese, "Failed", "失败");
    }
    return {};
}

QString diagnosticFailureText(ToolDiagFailure failure, bool chinese)
{
    switch (failure) {
    case ToolDiagFailure::None: return localized(chinese, "None", "无");
    case ToolDiagFailure::ConnectionRefused: return localized(chinese, "Connection refused", "连接被拒绝");
    case ToolDiagFailure::DnsFailure: return localized(chinese, "DNS failure", "名称解析失败");
    case ToolDiagFailure::Timeout: return localized(chinese, "Timeout", "超时");
    case ToolDiagFailure::SecurityMismatch: return localized(chinese, "Security mismatch", "安全类型不匹配");
    case ToolDiagFailure::MalformedWire: return localized(chinese, "Malformed wire", "协议数据异常");
    case ToolDiagFailure::RemoteClosed: return localized(chinese, "Remote closed", "远端关闭连接");
    case ToolDiagFailure::Other: return localized(chinese, "Other local failure", "其他本机失败");
    }
    return {};
}

QString nextStepText(ToolDiagFailure failure, bool chinese)
{
    const char *token = ToolBasicDiagnostics::nextStepToken(failure);
    if (!chinese) {
        if (qstrcmp(token, "verify-listener-and-port") == 0)
            return QStringLiteral("Verify that the endpoint listens on the selected port.");
        if (qstrcmp(token, "check-dns-or-address") == 0)
            return QStringLiteral("Check the address or local name resolution.");
        if (qstrcmp(token, "check-network-or-firewall") == 0)
            return QStringLiteral("Check network reachability and the local firewall.");
        if (qstrcmp(token, "check-security-policy") == 0)
            return QStringLiteral("Check the endpoint security policy; do not weaken it implicitly.");
        if (qstrcmp(token, "capture-wire-evidence") == 0)
            return QStringLiteral("Capture bounded wire evidence for diagnosis.");
        if (qstrcmp(token, "check-remote-application") == 0)
            return QStringLiteral("Check that the remote application is still running.");
        if (qstrcmp(token, "review-local-diagnostics") == 0)
            return QStringLiteral("Review the redacted local diagnostics preview.");
        return QStringLiteral("No specific next step from current evidence.");
    }
    if (qstrcmp(token, "verify-listener-and-port") == 0)
        return QStringLiteral("确认端点在所选端口监听。");
    if (qstrcmp(token, "check-dns-or-address") == 0)
        return QStringLiteral("检查地址或本机名称解析。");
    if (qstrcmp(token, "check-network-or-firewall") == 0)
        return QStringLiteral("检查网络可达性与本机防火墙。");
    if (qstrcmp(token, "check-security-policy") == 0)
        return QStringLiteral("检查端点安全策略，不要隐式降低安全设置。");
    if (qstrcmp(token, "capture-wire-evidence") == 0)
        return QStringLiteral("采集有界协议证据用于诊断。");
    if (qstrcmp(token, "check-remote-application") == 0)
        return QStringLiteral("检查远端应用是否仍在运行。");
    if (qstrcmp(token, "review-local-diagnostics") == 0)
        return QStringLiteral("查看默认脱敏的本机诊断预览。");
    return QStringLiteral("目前没有可采信的具体排查步骤。");
}

bool saveRedactedReport(const QString &path, const QByteArray &bytes)
{
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size()) {
        output.cancelWriting();
        return false;
    }
    return output.commit();
}

QQuickItem *findItem(QObject *root, const QString &objectName)
{
    if (!root)
        return nullptr;
    if (root->objectName() == objectName) {
        if (auto *item = qobject_cast<QQuickItem *>(root))
            return item;
    }
    return root->findChild<QQuickItem *>(objectName, Qt::FindChildrenRecursively);
}

// Qt Quick layouts may defer geometry updates until polish. In this
// offscreen verifier, measure the actual settled ancestor layouts rather
// than relying on processEvents alone or accepting stale geometry.
void polishAncestors(QQuickItem *item)
{
    if (!item)
        return;
    polishAncestors(item->parentItem());
    item->ensurePolished();
}

bool itemTextComplete(QQuickItem *item)
{
    polishAncestors(item);
    if (!item || !item->isVisible())
        return false;
    const QVariant width = item->property("implicitWidth");
    const QVariant actual = item->property("width");
    if (!width.isValid() || !actual.isValid())
        return false;
    return width.toReal() <= actual.toReal() + 2.0;
}

} // namespace

HyToolWorkbench::HyToolWorkbench(QSettings &settings,
                                 std::optional<ToolLanguage> cliLanguage,
                                 bool cliOverride, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_cliOverride(cliOverride)
    , m_preference(loadToolLanguagePreference(settings))
    , m_language(resolveToolLanguage(m_preference, QLocale::system(), cliLanguage))
{
    m_client.setRemoteControlEnabled(false);
    connect(&m_client, &RfbClient::stateChanged, this, [this](RfbClient::State state) {
        m_diagnostics.observeState(state);
        if (state == RfbClient::State::Disconnected || state == RfbClient::State::Failed
            || state == RfbClient::State::Connecting) {
            m_stats = RfbClient::Stats{};
            clearFrame();
        }
        refreshConnectionText();
    });
    connect(&m_client, &RfbClient::socketErrorObserved, this,
            [this](QAbstractSocket::SocketError error) { m_diagnostics.observeSocketError(error); });
    connect(&m_client, &RfbClient::errorOccurred, this, [this](const QString &message) {
        m_diagnostics.observeError(message);
        refreshConnectionText();
    });
    connect(&m_client, &RfbClient::statsUpdated, this, [this](const RfbClient::Stats &stats) {
        m_stats = stats;
        m_diagnostics.observeStats(stats);
        refreshConnectionText();
    });
    connect(&m_client, &RfbClient::frameUpdated, this, [this](const QImage &frame) {
        m_lastFrame = frame;
        m_diagnostics.observeFrame(frame.size());
        refreshConnectionText();
    });
    refreshConnectionText();
}

#ifndef HYREMOTE_TOOL_VERSION
#define HYREMOTE_TOOL_VERSION "0.0.0"
#endif

QString HyToolWorkbench::languageSource() const
{
    if (m_cliOverride)
        return QStringLiteral("cli");
    return m_preference == ToolLanguagePreference::Auto
        ? QStringLiteral("auto") : QStringLiteral("explicit");
}

QString HyToolWorkbench::version() const
{
    return QString::fromLatin1(HYREMOTE_TOOL_VERSION);
}

QVariantMap HyToolWorkbench::inspectionSummary() const
{
    QVariantMap result;
    const bool chinese = m_language == ToolLanguage::Chinese;
    result.insert(QStringLiteral("status"), QStringLiteral("NOT_INSPECTED"));
    result.insert(QStringLiteral("label"), chinese ? QStringLiteral("未检查") : QStringLiteral("Not inspected"));
    result.insert(QStringLiteral("reason"), chinese
        ? QStringLiteral("尚未选择 SDK/Qt Kit 根并执行静态核对。")
        : QStringLiteral("No SDK/Qt Kit root has been statically inspected yet."));
    result.insert(QStringLiteral("nextStep"), chinese
        ? QStringLiteral("选择 SDK 安装根与 Qt Kit 根，然后点击“静态核对”。")
        : QStringLiteral("Select an SDK install root and Qt Kit root, then click Inspect."));
    if (m_report.checks.isEmpty())
        return result;

    const HySdkInspector::Check *mismatch = nullptr;
    const HySdkInspector::Check *missing = nullptr;
    const HySdkInspector::Check *unknown = nullptr;
    const HySdkInspector::Check *pass = nullptr;
    for (const HySdkInspector::Check &check : m_report.checks) {
        if (check.id == QStringLiteral("sdk-version"))
            continue;
        switch (check.result) {
        case HySdkInspector::Result::FailObserved:
            if (check.id == QStringLiteral("version-match")
                || check.id == QStringLiteral("arch-match")) {
                if (!mismatch)
                    mismatch = &check;
            } else if (!missing) {
                missing = &check;
            }
            break;
        case HySdkInspector::Result::UnknownSource:
            if (!unknown)
                unknown = &check;
            break;
        case HySdkInspector::Result::PassObserved:
            if (!pass || check.id == QStringLiteral("manifest"))
                pass = &check;
            break;
        default:
            break;
        }
    }
    const HySdkInspector::Check *driver = nullptr;
    if (mismatch) {
        driver = mismatch;
        result.insert(QStringLiteral("status"), QStringLiteral("MISMATCH"));
        result.insert(QStringLiteral("label"), chinese ? QStringLiteral("不匹配") : QStringLiteral("Mismatch"));
    } else if (missing) {
        driver = missing;
        result.insert(QStringLiteral("status"), QStringLiteral("STATIC_MISSING"));
        result.insert(QStringLiteral("label"), chinese ? QStringLiteral("静态缺项") : QStringLiteral("Static files missing"));
    } else if (unknown) {
        driver = unknown;
        result.insert(QStringLiteral("status"), QStringLiteral("UNKNOWN_SOURCE"));
        result.insert(QStringLiteral("label"), chinese ? QStringLiteral("未知来源") : QStringLiteral("Unknown source"));
    } else if (pass) {
        driver = pass;
        result.insert(QStringLiteral("status"), QStringLiteral("STATIC_PASS"));
        result.insert(QStringLiteral("label"), chinese ? QStringLiteral("静态通过") : QStringLiteral("Static pass"));
    }
    if (driver) {
        result.insert(QStringLiteral("reason"), HySdkInspector::localizedText(driver->reason, chinese));
        result.insert(QStringLiteral("nextStep"), HySdkInspector::localizedText(driver->nextStep, chinese));
    }
    return result;
}

QString HyToolWorkbench::mismatchWarningText() const
{
    const bool mismatch = [this]() {
        for (const HySdkInspector::Check &check : m_report.checks) {
            if ((check.id == QStringLiteral("version-match")
                 || check.id == QStringLiteral("arch-match"))
                && check.result != HySdkInspector::Result::PassObserved)
                return true;
        }
        return false;
    }();
    if (!mismatch)
        return QString();
    return m_language == ToolLanguage::Chinese
        ? QStringLiteral("警告：当前 SDK/Kit 根不匹配或来源未知；文件存在不代表可运行。\n\n")
        : QStringLiteral("WARNING: selected SDK/Kit roots do not match or are unknown; file presence is not runtime eligibility.\n\n");
}

QVariantList HyToolWorkbench::routes() const
{
    const bool chinese = m_language == ToolLanguage::Chinese;
    const QString warning = mismatchWarningText();
    QVariantList list;
    const auto decision = integrationDecision();
    const auto candidates = decision.value(QStringLiteral("candidates")).toStringList();
    for (const RouteInfo &info : std::array<RouteInfo, 4>{
             HyToolWorkbench::routeInfo(QStringLiteral("cpp")),
             HyToolWorkbench::routeInfo(QStringLiteral("qml")),
             HyToolWorkbench::routeInfo(QStringLiteral("generic")),
             HyToolWorkbench::routeInfo(QStringLiteral("qpa"))}) {
        QVariantMap item;
        item.insert(QStringLiteral("id"), QString::fromLatin1(info.id));
        item.insert(QStringLiteral("title"), QString::fromUtf8(chinese ? info.zhTitle : info.title));
        item.insert(QStringLiteral("prerequisites"),
                    warning + QString::fromUtf8(chinese ? info.zhPrerequisites : info.prerequisites));
        item.insert(QStringLiteral("call"), QString::fromUtf8(chinese ? info.zhCall : info.call));
        QString deploy = QString::fromUtf8(chinese ? info.zhDeploy : info.deploy);
        const auto build = m_applicationConditions.value(QStringLiteral("build")).toString();
        const auto acquisition = m_applicationConditions.value(QStringLiteral("acquisition")).toString();
        const bool cpp = item.value(QStringLiteral("id")).toString() == QStringLiteral("cpp");
        const auto routeId = item.value(QStringLiteral("id")).toString();
        const bool applicable = candidates.contains(routeId);
        if (applicable) {
            if (cpp && build == QStringLiteral("qmake")) {
                item.insert(QStringLiteral("prerequisites"), warning + localized(chinese,
                    "Qt 5.15.2 MSVC2019 x64 Widgets; qmake installed SDK, Limited. ABI and loaded library still require a real consumer.",
                    "Qt 5.15.2 MSVC2019 x64 Widgets；qmake 安装 SDK，Limited。ABI 和实际加载库仍须通过真实应用确认。"));
                item.insert(QStringLiteral("call"), localized(chinese,
                    "#include <HyRemote/RemoteAccess.h>\n// Keep remote alive for the lifetime of the application window.\nHyRemote::RemoteAccess remote(&window);\nremote.setPort(5921);\nremote.start();",
                    "#include <HyRemote/RemoteAccess.h>\n// remote 的生命周期须覆盖应用窗口使用期间。\nHyRemote::RemoteAccess remote(&window);\nremote.setPort(5921);\nremote.start();"));
                deploy = localized(chinese,
                    "Set HYREMOTE_PREFIX in the application build environment to the actual installed prefix. In the existing application .pro:\n",
                    "在应用构建环境中将 HYREMOTE_PREFIX 设置为实际安装前缀。在现有应用 .pro 中：\n")
                    + QStringLiteral("QT += widgets\nHYREMOTE_PREFIX = $$(HYREMOTE_PREFIX)\nisEmpty(HYREMOTE_PREFIX): error(\"HYREMOTE_PREFIX must point at the installed HyRemote prefix\")\ninclude($$HYREMOTE_PREFIX/lib/cmake/HyRemote/hyremote.pri)\n")
                    + localized(chinese,
                        "\nBuild with the same Kit. Deploy lib/HyRemoteRemoteAccess.dll beside the executable and the matching Qt runtime/plugins. Start from the deployment directory.",
                        "\n使用同一 Kit 构建。将 lib/HyRemoteRemoteAccess.dll 放在可执行文件旁，按应用原流程部署匹配的 Qt 运行库和插件，从部署目录启动。");
                if (acquisition == QStringLiteral("build-sdk")) {
                    deploy.prepend(localized(chinese,
                        "Use the application's x64 MSVC/Qt command prompt with Qt Gui private development headers; the consuming app does not need private headers. Create the SDK build directory and substitute actual paths:\n",
                        "使用应用 Kit 对应的 x64 MSVC/Qt 命令提示符，构建 SDK 需要 Qt Gui private 开发头，消费应用不需要。先创建 SDK 构建目录并替换实际路径：\n")
                        + QStringLiteral("set \"HYREMOTE_PREFIX=<SDK_INSTALL_PREFIX>\"\ncd /d \"<SDK_BUILD_DIR>\"\nqmake \"<HYREMOTE_SOURCE>\\hyremote.pro\" CONFIG+=release CONFIG-=debug\nnmake\nnmake install\n\n"));
                }
            } else if (build == QStringLiteral("cmake")) {
                if (cpp) {
                    const auto qmakeStart = deploy.indexOf(QStringLiteral("Qt 5.15 / qmake"));
                    if (qmakeStart >= 0)
                        deploy = deploy.left(qmakeStart).trimmed();
                    item.insert(QStringLiteral("prerequisites"), warning + localized(chinese,
                        "Qt 6.8.3 MSVC2022 x64 CMake; keep the actual application Kit.",
                        "Qt 6.8.3 MSVC2022 x64 CMake；沿用应用实际 Kit。"));
                    if (m_applicationConditions.value(QStringLiteral("application")).toString() == QStringLiteral("quick")) {
                        item.insert(QStringLiteral("call"), localized(chinese,
                            "#include <HyRemote/RemoteAccess.h>\n// window is the application's QQuickWindow*; keep remote alive.\nHyRemote::RemoteAccess remote(window);\nremote.setPort(5921);\nremote.start();",
                            "#include <HyRemote/RemoteAccess.h>\n// window 是应用的 QQuickWindow*；保持 remote 生命周期。\nHyRemote::RemoteAccess remote(window);\nremote.setPort(5921);\nremote.start();"));
                    }
                }
                QString payloadOption = QStringLiteral("-DHYREMOTE_BUILD_CPP_API=ON");
                if (routeId == QStringLiteral("qml"))
                    payloadOption += QStringLiteral(" -DHYREMOTE_BUILD_QML_API=ON");
                else if (routeId == QStringLiteral("generic"))
                    payloadOption += QStringLiteral(" -DHYREMOTE_WITH_GENERIC_PLUGIN=ON");
                else if (routeId == QStringLiteral("qpa"))
                    payloadOption += QStringLiteral(" -DHYREMOTE_WITH_QPA_PROXY=ON");
                // The helper deploys payloads; it is not a replacement for
                // installing the application target itself.
                if (!deploy.contains(QStringLiteral("install(TARGETS MyApp")))
                    deploy.replace(QStringLiteral("hyremote_deploy(TARGET MyApp"),
                        QStringLiteral("install(TARGETS MyApp RUNTIME DESTINATION bin)\nhyremote_deploy(TARGET MyApp"));
                if (acquisition == QStringLiteral("source")) {
                    deploy.replace(QStringLiteral("find_package(HyRemote CONFIG REQUIRED)"),
                                   QStringLiteral("add_subdirectory(third_party/HyRemote EXCLUDE_FROM_ALL)"));
                    deploy.prepend(localized(chinese,
                        "Place the HyRemote source at the chosen path. Do not also find an installed HyRemote instance.\n",
                        "将 HyRemote 源码置于所选目录；不要同时查找另一份安装 SDK。\n")
                        + localized(chinese, "Configure the application with these CMake options:\n",
                                             "配置应用时启用以下 CMake 选项：\n")
                        + payloadOption + QStringLiteral("\n\n"));
                } else {
                    deploy.prepend(localized(chinese,
                        "Set CMAKE_PREFIX_PATH to the matching installed SDK prefix. MyApp is your existing CMake target.\n",
                        "将 CMAKE_PREFIX_PATH 指向对应安装 SDK 前缀；MyApp 为现有 CMake target。\n"));
                    if (acquisition == QStringLiteral("build-sdk")) {
                        deploy.prepend(localized(chinese,
                            "In the configured application MSVC x64 environment, replace the paths with the actual source, SDK build, Kit and install prefix:\n",
                            "在应用已配置的 MSVC x64 环境中执行，将占位符替换为实际源码、SDK 构建目录、Kit 和安装前缀：\n")
                            + QStringLiteral("cmake -S \"<HYREMOTE_SOURCE>\" -B \"<SDK_BUILD_DIR>\" -G Ninja -DCMAKE_BUILD_TYPE=Release \"-DCMAKE_PREFIX_PATH=<APP_QT_KIT>\" \"-DCMAKE_INSTALL_PREFIX=<SDK_INSTALL_PREFIX>\" ")
                            + payloadOption + QStringLiteral("\ncmake --build \"<SDK_BUILD_DIR>\" --parallel\ncmake --install \"<SDK_BUILD_DIR>\"\n\n"));
                    }
                }
                deploy += localized(chinese,
                    "\nBuild the application using its existing Kit; retain its existing install rule if present rather than adding a duplicate. Install the configured application into the deployment directory, then launch it there.\n",
                    "\n使用应用现有 Kit 构建；若已有 install 规则，请保留而非重复添加。将配置后的应用安装至部署目录，再从该目录启动。\n")
                    + QStringLiteral("cmake --build \"<APP_BUILD_DIR>\" --config Release\ncmake --install \"<APP_BUILD_DIR>\" --config Release --prefix \"<APP_DEPLOY_DIR>\"");
            }
        } else if (!m_applicationConditions.isEmpty()) {
            item.insert(QStringLiteral("prerequisites"), localized(chinese,
                "REFERENCE ONLY — this route has not been matched to the current application.\n",
                "仅供参考——当前应用尚未确认适用此路线。\n")
                + item.value(QStringLiteral("prerequisites")).toString());
        }
        item.insert(QStringLiteral("deploy"), deploy);
        item.insert(QStringLiteral("launch"), QString::fromUtf8(chinese ? info.zhLaunch : info.launch));
        item.insert(QStringLiteral("verify"), QString::fromUtf8(chinese ? info.zhVerify : info.verify));
        list.append(item);
    }
    return list;
}

QVariantMap HyToolWorkbench::routeStatuses() const
{
    QVariantMap statuses;
    for (const char *route : {"cpp", "qml", "generic", "qpa"})
        statuses.insert(QString::fromLatin1(route), routeStatus(QString::fromLatin1(route)));
    return statuses;
}

// Only explicit declarations and observations from the selected Kit enter
// this decision. In particular, the Tool's own Qt and compiler are irrelevant.
void HyToolWorkbench::setApplicationConditions(const QVariantMap &conditions)
{
    QVariantMap next;
    const auto field = [&](const char *key, const QStringList &allowed) {
        const auto name = QString::fromLatin1(key);
        const auto value = conditions.value(name).toString();
        next.insert(name, allowed.contains(value) ? value : QStringLiteral("unknown"));
    };
    field("platform", {QStringLiteral("windows-x64"), QStringLiteral("other")});
    field("application", {QStringLiteral("widgets"), QStringLiteral("quick")});
    field("compiler", {QStringLiteral("msvc2019"), QStringLiteral("msvc2022"), QStringLiteral("other")});
    field("build", {QStringLiteral("qmake"), QStringLiteral("cmake")});
    field("source", {QStringLiteral("editable"), QStringLiteral("unchanged")});
    field("quickStyle", {QStringLiteral("cpp"), QStringLiteral("qml")});
    field("platformEntry", {QStringLiteral("required"), QStringLiteral("not-required")});
    field("acquisition", {QStringLiteral("installed"), QStringLiteral("build-sdk"), QStringLiteral("source")});
    if (next == m_applicationConditions)
        return;
    m_applicationConditions = next;
    m_selectedIntegrationRoute.clear();
    // A report is evidence for the previous task, not an implicit inspection
    // of the new conditions or acquisition method.
    m_report = HySdkInspector::Report{};
    emit inspectionChanged();
    emit connectionChanged();
}

QVariantMap HyToolWorkbench::integrationDecision() const
{
    const bool chinese = m_language == ToolLanguage::Chinese;
    const auto condition = [this](const char *key) {
        return m_applicationConditions.value(QString::fromLatin1(key), QStringLiteral("unknown")).toString();
    };
    const auto check = [this](const QString &id) {
        for (const auto &item : m_report.checks)
            if (item.id == id)
                return item.result;
        return HySdkInspector::Result::NotRun;
    };
    using Result = HySdkInspector::Result;
    QStringList candidates, recommended;
    QString reason;
    QString state = QStringLiteral("NEEDS_CONDITIONS");
    const auto build = condition("build");
    const auto app = condition("application");
    const auto source = condition("source");
    const auto platformEntry = condition("platformEntry");
    const auto acquisition = condition("acquisition");
    const auto version = m_report.kitVersion;
    const auto arch = m_report.kitArch.toLower().remove(QLatin1Char('_')).remove(QLatin1Char('-'));
    const bool qt5 = version == QStringLiteral("5.15.2");
    const bool qt6 = version == QStringLiteral("6.8.3");
    if (condition("platform") == QStringLiteral("other")
        || condition("compiler") == QStringLiteral("other")) {
        state = QStringLiteral("REFERENCE_ONLY");
        reason = localized(chinese, "This target is outside the verified reference combinations.",
                           "此目标不属于现有已验证参考组合。");
    } else if (condition("platform") != QStringLiteral("windows-x64")
        || app == QStringLiteral("unknown") || build == QStringLiteral("unknown")
        || source == QStringLiteral("unknown") || condition("compiler") == QStringLiteral("unknown")) {
        reason = localized(chinese, "Confirm the target platform, application, compiler, build system and source access.",
                           "请确认目标平台、应用类型、编译器、构建方式及业务源码修改条件。");
    } else if (check(QStringLiteral("kit")) != Result::PassObserved) {
        reason = localized(chinese, "Select the actual Qt Kit and inspect its metadata before choosing a route.",
                           "请先选择应用实际使用的 Qt Kit 并核对其元数据。");
    } else if (!qt5 && !qt6) {
        state = QStringLiteral("REFERENCE_ONLY");
        reason = localized(chinese, "This Qt version has no verified reference route in this workbench.",
                           "当前工作台没有此 Qt 版本的已验证参考路线。");
    } else if ((arch != QStringLiteral("x8664") && arch != QStringLiteral("amd64") && arch != QStringLiteral("x64"))
        || (qt5 && (build != QStringLiteral("qmake") || condition("compiler") != QStringLiteral("msvc2019")))
        || (qt6 && (build != QStringLiteral("cmake") || condition("compiler") != QStringLiteral("msvc2022")))) {
        state = QStringLiteral("CONFLICT");
        reason = localized(chinese, "The declared build system, compiler or architecture does not match the reference Kit.",
                           "声明的构建方式、编译器或架构与参考 Kit 不一致。");
    } else if (qt5 && (app != QStringLiteral("widgets") || source != QStringLiteral("editable")
                     || acquisition == QStringLiteral("source"))) {
        state = QStringLiteral("REFERENCE_ONLY");
        reason = localized(chinese, "Qt 5.15.2 uses the installed qmake C++ Widgets route; the other routes are not qualified.",
                           "Qt 5.15.2 采用 qmake 安装 SDK 的 C++ Widgets 路线，其余路线未取得资格。");
    } else if (qt6 && source == QStringLiteral("unchanged") && platformEntry == QStringLiteral("unknown")) {
        reason = localized(chinese, "Confirm whether the application needs a platform entry before choosing a route.",
                           "请先确认应用是否需要平台入口，再选择接入路线。");
    } else {
        state = QStringLiteral("ROUTES_AVAILABLE");
        if (qt5) {
            candidates << QStringLiteral("cpp");
            recommended = candidates;
        } else if (source == QStringLiteral("editable")) {
            candidates << QStringLiteral("cpp") << QStringLiteral("generic");
            if (app == QStringLiteral("quick")) {
                candidates << QStringLiteral("qml");
                const auto style = condition("quickStyle");
                if (style != QStringLiteral("qml")) recommended << QStringLiteral("cpp");
                if (style != QStringLiteral("cpp")) recommended << QStringLiteral("qml");
            } else {
                recommended << QStringLiteral("cpp");
            }
        } else {
            candidates << QStringLiteral("generic");
            if (platformEntry == QStringLiteral("required")) {
                candidates << QStringLiteral("qpa");
                recommended << QStringLiteral("qpa");
            } else {
                recommended << QStringLiteral("generic");
            }
        }
        reason = localized(chinese, "These routes fit the declared application and observed Kit metadata; build and ABI are not verified.",
                           "这些路线符合声明的应用条件与已观察的 Kit 元数据；尚未验证实际构建及 ABI。");
    }

    const auto selected = candidates.contains(m_selectedIntegrationRoute)
        ? m_selectedIntegrationRoute : QString{};
    QString preparation = QStringLiteral("NOT_SELECTED");
    QString preparationReason;
    if (!selected.isEmpty()) {
        if (acquisition == QStringLiteral("unknown")) {
            preparation = QStringLiteral("NEEDS_ACQUISITION");
        } else if (acquisition != QStringLiteral("installed")) {
            preparation = QStringLiteral("GUIDANCE_ONLY");
            preparationReason = localized(chinese, "Prepare the SDK and complete a real consumer build; no install check is claimed.",
                                           "请准备 SDK 并完成真实应用构建；当前不声明安装核对通过。");
        } else {
            const bool qmakeLayout = check(QStringLiteral("cmake-package")) == Result::NotApplicable;
            const QStringList required = qt5
                ? QStringList{QStringLiteral("kit-binaries"), selected}
                : QStringList{QStringLiteral("kit-binaries"), QStringLiteral("manifest"),
                              QStringLiteral("version-match"), QStringLiteral("arch-match"),
                              QStringLiteral("cmake-package"), selected};
            auto requiredChecks = required;
            if (selected == QStringLiteral("qpa")) requiredChecks << QStringLiteral("qpa-exact");
            bool missing = false, unknown = false;
            QString missingReason, unknownReason;
            for (const auto &id : requiredChecks) {
                const auto result = check(id);
                const bool failed = result == Result::FailObserved || result == Result::NotApplicable;
                const bool uncertain = result == Result::UnknownSource || result == Result::NotRun;
                missing |= failed;
                unknown |= uncertain;
                if (!failed && !uncertain)
                    continue;
                for (const auto &item : m_report.checks) {
                    if (item.id != id)
                        continue;
                    auto &message = failed ? missingReason : unknownReason;
                    if (message.isEmpty())
                        message = HySdkInspector::localizedText(item.reason, chinese)
                            + QStringLiteral(" ") + HySdkInspector::localizedText(item.nextStep, chinese);
                    break;
                }
            }
            if (m_sdkRoot.isEmpty() || m_report.checks.isEmpty()) {
                preparation = QStringLiteral("NOT_INSPECTED");
            } else if ((qt5 && !qmakeLayout) || (qt6 && qmakeLayout)
                       || check(QStringLiteral("version-match")) == Result::FailObserved
                       || check(QStringLiteral("arch-match")) == Result::FailObserved) {
                preparation = QStringLiteral("CONFLICT");
            } else if (missing) {
                preparation = QStringLiteral("STATIC_MISSING");
                preparationReason = missingReason;
            } else if (unknown) {
                preparation = QStringLiteral("UNKNOWN_SOURCE");
                preparationReason = unknownReason;
            } else {
                preparation = QStringLiteral("FILES_OBSERVED");
                preparationReason = qt5
                    ? localized(chinese, "Required qmake files are present. SDK build identity and ABI remain unknown.",
                                "已观察到必要 qmake 文件；SDK 构建来源及 ABI 仍未知。")
                    : localized(chinese, "Required files for the selected route are present. Build, deployment and runtime are not verified.",
                                "已观察到所选路线必要文件；尚未验证实际构建、部署及运行。");
            }
        }
    }
    if (preparationReason.isEmpty()) {
        if (preparation == QStringLiteral("CONFLICT"))
            preparationReason = localized(chinese, "Selected SDK layout, version or architecture conflicts with the route. Select the matching installation and inspect again.",
                                                   "所选 SDK 布局、版本或架构与路线冲突。请更换匹配的安装目录并重新检查。");
        else if (preparation == QStringLiteral("STATIC_MISSING"))
            preparationReason = localized(chinese, "Required payload is missing or disabled. Prepare an SDK with the selected route enabled.",
                                                   "必要载荷缺失或未启用。请准备包含所选路线的 SDK。");
        else if (preparation == QStringLiteral("UNKNOWN_SOURCE"))
            preparationReason = localized(chinese, "Required evidence is unavailable. Verify the SDK source and Kit before continuing.",
                                                   "缺少必要证据。继续前请核对 SDK 来源与 Kit。");
        else if (preparation == QStringLiteral("NOT_INSPECTED"))
            preparationReason = localized(chinese, "Select the installed SDK and inspect it in Prepare SDK.",
                                                   "请在准备 SDK 步骤中选择安装目录并检查。");
        else if (preparation == QStringLiteral("NEEDS_ACQUISITION"))
            preparationReason = localized(chinese, "Choose how to obtain the SDK in Prepare SDK.",
                                                   "请在准备 SDK 步骤中选择获取方式。");
        else
            preparationReason = localized(chinese, "Select an applicable route to see the preparation result.",
                                                   "选择适用路线后查看其准备状态。");
    }
    return {{QStringLiteral("state"), state}, {QStringLiteral("reason"), reason},
            {QStringLiteral("candidates"), candidates}, {QStringLiteral("recommended"), recommended},
            {QStringLiteral("selected"), selected}, {QStringLiteral("preparation"), preparation},
            {QStringLiteral("preparationReason"), preparationReason}};
}

void HyToolWorkbench::selectIntegrationRoute(const QString &route)
{
    const auto candidates = integrationDecision().value(QStringLiteral("candidates")).toStringList();
    const auto selected = candidates.contains(route) ? route : QString{};
    if (selected == m_selectedIntegrationRoute)
        return;
    m_selectedIntegrationRoute = selected;
    emit inspectionChanged();
}

QString HyToolWorkbench::sdkSummary() const
{
    return QString::fromUtf8(QJsonDocument(m_report.summaryObject()).toJson(QJsonDocument::Compact));
}

QString HyToolWorkbench::connectionState() const
{
    return stateText(m_client.state(), m_language == ToolLanguage::Chinese);
}

QString HyToolWorkbench::stageText() const
{
    return diagnosticStageText(m_diagnostics.report().snapshot().stage, m_language == ToolLanguage::Chinese);
}

QString HyToolWorkbench::failureText() const
{
    return diagnosticFailureText(m_diagnostics.report().snapshot().lastFailure,
                                 m_language == ToolLanguage::Chinese);
}

QString HyToolWorkbench::nextStep() const
{
    return nextStepText(m_diagnostics.report().snapshot().lastFailure,
                        m_language == ToolLanguage::Chinese);
}

QString HyToolWorkbench::eventsText() const
{
    return m_eventsText;
}

QString HyToolWorkbench::diagnosticsJson() const
{
    return QString::fromUtf8(m_diagnostics.previewJson(false));
}

void HyToolWorkbench::setSdkRoot(const QString &root)
{
    if (m_sdkRoot == root)
        return;
    m_sdkRoot = root;
    m_selectedIntegrationRoute.clear();
    m_report = HySdkInspector::Report{};
    emit inspectionChanged();
    emit connectionChanged();
}

void HyToolWorkbench::setKitRoot(const QString &root)
{
    if (m_kitRoot == root)
        return;
    m_kitRoot = root;
    m_selectedIntegrationRoute.clear();
    m_report = HySdkInspector::Report{};
    emit inspectionChanged();
    emit connectionChanged();
}

void HyToolWorkbench::selectDirectory(const QUrl &folder, bool sdk)
{
    if (!folder.isLocalFile())
        return;
    const QString path = folder.toLocalFile();
    if (!QFileInfo(path).isDir())
        return;
    if (sdk)
        setSdkRoot(path);
    else
        setKitRoot(path);
}

void HyToolWorkbench::inspectSelectedPaths()
{
    const auto acquisition = m_applicationConditions.value(QStringLiteral("acquisition")).toString();
    m_report = HySdkInspector::inspect(
        acquisition == QStringLiteral("build-sdk") || acquisition == QStringLiteral("source")
            ? QString{} : m_sdkRoot, m_kitRoot);
    if (!integrationDecision().value(QStringLiteral("candidates")).toStringList().contains(m_selectedIntegrationRoute))
        m_selectedIntegrationRoute.clear();
    emit inspectionChanged();
    emit connectionChanged();
}

void HyToolWorkbench::setLanguagePreference(const QString &token)
{
    const auto preference = toolLanguagePreferenceFromToken(token);
    const bool saved = saveToolLanguagePreference(m_settings, preference);
    if (!saved) {
        m_languageNotice = m_language == ToolLanguage::Chinese
            ? QStringLiteral("语言偏好保存失败；已恢复当前生效语言。")
            : QStringLiteral("Could not save language preference; restored the active language.");
        emit languageChanged();
        return;
    }
    m_languageNotice.clear();
    m_preference = preference;
    m_cliOverride = false;
    m_language = resolveToolLanguage(m_preference, QLocale::system(), std::nullopt);
    emit languageChanged();
    emit inspectionChanged();
    refreshConnectionText();
}

const HyToolWorkbench::RouteInfo &HyToolWorkbench::routeInfo(const QString &route)
{
    static const RouteInfo cpp{
        "cpp",
        "C++ / Widgets / Quick SDK route",
        "C++17: Qt 6.8.3 CMake Widgets/Quick; Qt 5.15.2 Windows x64 MSVC qmake Widgets only. Keep the existing application Kit.",
        "HyRemote::RemoteAccess remote(&window); remote.setPort(5921); remote.start();",
        "Qt 6 / CMake:\nfind_package(HyRemote CONFIG REQUIRED)\ntarget_link_libraries(MyApp PRIVATE HyRemote::RemoteAccess)\nhyremote_deploy(TARGET MyApp)\n\nQt 5.15 / qmake (Windows MSVC):\nBuild hyremote.pro with the application Kit; set HYREMOTE_PREFIX to the install prefix, then qmake, nmake, nmake install.\nIn the application .pro:\nQT += widgets\nHYREMOTE_PREFIX = $$(HYREMOTE_PREFIX)\ninclude($$HYREMOTE_PREFIX/lib/cmake/HyRemote/hyremote.pri)\nDeploy lib/HyRemoteRemoteAccess.dll and the matching Qt runtime. Building the HyRemote Runtime requires Qt Gui private development headers; the consuming app does not. The qmake prefix has no CMake manifest; this static manifest inspection cannot qualify it.",
        "Launch the installed consumer; connect a trusted viewer explicitly. Default deployment is read-only: remote input stays off unless explicitly enabled.",
        "Use a real consumer to verify startup, frame delivery and explicit control.",
        "C++ / Widgets / Quick SDK 路线",
        "C++17：Qt 6.8.3 CMake Widgets/Quick；Qt 5.15.2 Windows x64 MSVC qmake 仅 Widgets。沿用应用现有 Kit。",
        "HyRemote::RemoteAccess remote(&window); remote.setPort(5921); remote.start();",
        "Qt 6 / CMake：\nfind_package(HyRemote CONFIG REQUIRED)\ntarget_link_libraries(MyApp PRIVATE HyRemote::RemoteAccess)\nhyremote_deploy(TARGET MyApp)\n\nQt 5.15 / qmake（Windows MSVC）：\n用应用 Kit 构建 hyremote.pro；设置 HYREMOTE_PREFIX 为安装前缀，执行 qmake、nmake、nmake install。\n在应用 .pro 中：\nQT += widgets\nHYREMOTE_PREFIX = $$(HYREMOTE_PREFIX)\ninclude($$HYREMOTE_PREFIX/lib/cmake/HyRemote/hyremote.pri)\n部署 lib/HyRemoteRemoteAccess.dll 和同 Kit 的 Qt 运行库。构建 HyRemote Runtime 需要 Qt Gui private 开发头，消费应用不需要。qmake 前缀无 CMake manifest，本静态 manifest 核对不能证明其运行资格。",
        "启动已安装消费者，并显式连接可信查看端。默认部署为只读：未显式启用时远程输入保持关闭。",
        "用真实消费者验证启动、帧投递与显式控制。",
    };
    static const RouteInfo qml{
        "qml",
        "QML SDK route",
        "Qt 6.8.3; installed HyRemote QML module; public import HyRemote.",
        "import HyRemote\nRemoteAccess {\n    target: window\n    enabled: true\n}",
        "find_package(HyRemote CONFIG REQUIRED)\nhyremote_deploy(TARGET MyApp QML)",
        "Launch the installed QML consumer; verify imports resolve inside the deployed tree.",
        "Use a real QML consumer to verify frame and input behavior.",
        "QML SDK 路线",
        "Qt 6.8.3；已安装 HyRemote QML 模块；公共 import HyRemote。",
        "import HyRemote\nRemoteAccess {\n    target: window\n    enabled: true\n}",
        "find_package(HyRemote CONFIG REQUIRED)\nhyremote_deploy(TARGET MyApp QML)",
        "启动已安装 QML 消费者，验证导入在部署树内解析。",
        "用真实 QML 消费者验证帧与输入行为。",
    };
    static const RouteInfo generic{
        "generic",
        "Generic zero-code route",
        "Applicable Qt 6.8.3 CMake SDK; no HyRemote source include or link; generic deploy payload.",
        "Run the unchanged binary with -plugin hyremote (or -plugin hyremote:port=5921).",
        "find_package(HyRemote CONFIG REQUIRED)\nhyremote_deploy(TARGET MyApp GENERIC)",
        "Keep the native Qt platform; no implicit connection and remote input stays off unless explicitly enabled.",
        "Verify the unchanged app remains locally interactive and a viewer can connect explicitly.",
        "Generic 零代码路线",
        "适用的 Qt 6.8.3 CMake SDK；不包含 HyRemote 头、不链接 HyRemote；使用 Generic 部署载荷。",
        "原样启动二进制并追加 -plugin hyremote（或 -plugin hyremote:port=5921）。",
        "find_package(HyRemote CONFIG REQUIRED)\nhyremote_deploy(TARGET MyApp GENERIC)",
        "保留原生 Qt platform；不隐式连接，未显式启用时远程输入保持关闭。",
        "验证未修改的应用仍可本地交互，且查看端可显式连接。",
    };
    static const RouteInfo qpa{
        "qpa",
        "QPA transparent proxy route",
        "Exact Qt 6.8.3 private ABI; ordinary Qt app; native platform delegate remains authoritative.",
        "Run the installed example with -platform hyremote; hyremote-address=<ip>, hyremote-port=<1..65535> are explicit launch options.",
        "find_package(HyRemote CONFIG REQUIRED)\n# QPA requires exact Qt 6.8.3; verify the selected Kit separately.\nhyremote_deploy(TARGET MyApp QPA)",
        "Use the installed example launch form; default deployment is read-only unless explicitly enabled.",
        "Verify exact-version deployment and native/local coexistence with a real consumer.",
        "QPA 透明代理路线",
        "精确 Qt 6.8.3 私有 ABI；普通 Qt 应用；原生 platform delegate 仍是权威。",
        "用 -platform hyremote 启动已安装示例；hyremote-address=<ip>、hyremote-port=<1..65535> 为显式启动参数。",
        "find_package(HyRemote CONFIG REQUIRED)\n# QPA 要求精确 Qt 6.8.3；所选 Kit 必须另行核对。\nhyremote_deploy(TARGET MyApp QPA)",
        "使用已安装示例的启动形式；默认部署只读，除非显式启用。",
        "用真实消费者验证精确版本部署与原生/本地共存。",
    };
    if (route == QStringLiteral("qml"))
        return qml;
    if (route == QStringLiteral("generic"))
        return generic;
    if (route == QStringLiteral("qpa"))
        return qpa;
    return cpp;
}

QString HyToolWorkbench::guidance(const QString &route) const
{
    for (const auto &entry : routes()) {
        const auto item = entry.toMap();
        if (item.value(QStringLiteral("id")).toString() == route)
            return QStringLiteral("%1\n\n%2\n\n%3\n\n%4\n\n%5\n\n%6")
                .arg(item.value(QStringLiteral("title")).toString(),
                     item.value(QStringLiteral("prerequisites")).toString(),
                     item.value(QStringLiteral("call")).toString(),
                     item.value(QStringLiteral("deploy")).toString(),
                     item.value(QStringLiteral("launch")).toString(),
                     item.value(QStringLiteral("verify")).toString());
    }
    return {};
}

QString HyToolWorkbench::routeStatus(const QString &route) const
{
    for (const HySdkInspector::Check &check : m_report.checks) {
        if (check.id == route)
            return HySdkInspector::localizedResult(check.result,
                                                   m_language == ToolLanguage::Chinese);
    }
    return HySdkInspector::localizedResult(HySdkInspector::Result::UnknownSource,
                                           m_language == ToolLanguage::Chinese);
}

void HyToolWorkbench::copyGuidance(const QString &route)
{
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(guidance(route));
}

void HyToolWorkbench::copyRouteCode(const QString &route)
{
    for (const auto &entry : routes()) {
        const auto item = entry.toMap();
        if (item.value(QStringLiteral("id")).toString() != route)
            continue;
        if (auto *clipboard = QGuiApplication::clipboard())
            clipboard->setText(QStringLiteral("%1\n\n%2").arg(
                item.value(QStringLiteral("call")).toString(),
                item.value(QStringLiteral("deploy")).toString()));
        return;
    }
}

void HyToolWorkbench::connectHost(const QString &host, int port)
{
    if (host.trimmed().isEmpty() || port <= 0 || port > 65535)
        return;
    if (m_client.state() != RfbClient::State::Disconnected
        && m_client.state() != RfbClient::State::Failed)
        return;
    m_client.setRemoteControlEnabled(false);
    m_diagnostics.beginAttempt(host.trimmed(), static_cast<quint16>(port));
    m_client.connectToHost(host.trimmed(), static_cast<quint16>(port));
    refreshConnectionText();
}

void HyToolWorkbench::cancelConnection()
{
    if (m_client.state() == RfbClient::State::Disconnected)
        return;
    m_client.disconnectFromHost();
    clearFrame();
    refreshConnectionText();
}

void HyToolWorkbench::endSession()
{
    m_client.setRemoteControlEnabled(false);
    m_client.disconnectFromHost();
    clearFrame();
    refreshConnectionText();
}

void HyToolWorkbench::sampleFrame()
{
    if (m_client.state() != RfbClient::State::Connected || m_lastFrame.isNull()) {
        m_sampleImage.clear();
        emit sampleChanged();
        return;
    }
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    m_lastFrame.save(&buffer, "PNG");
    m_sampleImage = QStringLiteral("data:image/png;base64,")
        + QString::fromLatin1(bytes.toBase64());
    emit sampleChanged();
}

void HyToolWorkbench::copyDiagnostics()
{
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(diagnosticsJson());
}

void HyToolWorkbench::saveDiagnostics()
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString path = QFileDialog::getSaveFileName(nullptr,
        m_language == ToolLanguage::Chinese ? QStringLiteral("保存脱敏诊断报告")
                                            : QStringLiteral("Save redacted diagnostics"),
        base.isEmpty() ? QStringLiteral("hyremote-diagnostics.json")
                       : base + QStringLiteral("/hyremote-diagnostics.json"),
        QStringLiteral("JSON (*.json)"));
    if (path.isEmpty())
        return;
    if (!saveRedactedReport(path, m_diagnostics.previewJson(false))) {
        const bool chinese = m_language == ToolLanguage::Chinese;
        QMessageBox::warning(nullptr, localized(chinese, "Save failed", "保存失败"),
            localized(chinese, "Could not save the report. Check local file permissions.",
                      "无法保存报告；请检查本机文件权限。"));
    } else {
        const bool chinese = m_language == ToolLanguage::Chinese;
        QMessageBox::information(nullptr, localized(chinese, "Report saved", "报告已保存"),
            localized(chinese, "The redacted connection report was saved.", "已保存脱敏连接报告。"));
    }
}

void HyToolWorkbench::requestLegacySwitch()
{
    endSession();
    emit legacySwitchRequested();
}

void HyToolWorkbench::refreshConnectionText()
{
    const bool chinese = m_language == ToolLanguage::Chinese;
    QStringList eventLines;
    for (const ToolDiagEvent &event : m_diagnostics.report().recentEvents()) {
        const QString stamp = QDateTime::fromMSecsSinceEpoch(event.observedUtcMs, Qt::UTC)
                                  .toString(QStringLiteral("yyyy-MM-ddTHH:mm:ssZ"));
        eventLines << QStringLiteral("%1 | %2 | %3").arg(stamp,
            diagnosticStageText(event.stage, chinese), diagnosticFailureText(event.reason, chinese));
    }
    m_eventsText = eventLines.join(QLatin1Char('\n'));
    emit connectionChanged();
}

void HyToolWorkbench::clearFrame()
{
    m_lastFrame = QImage();
    m_sampleImage.clear();
    emit sampleChanged();
}

bool HyToolWorkbench::verifyWorkbench(QObject *root, const QString &sdkRoot,
                                      const QString &kitRoot, const QString &languageToken)
{
    bool ok = root != nullptr && root->objectName() == QStringLiteral("hyWorkbenchRoot")
        && !QGuiApplication::windowIcon().isNull();
    // The native window owns the brand; the working area must not repeat it.
    if (root) {
        for (QQuickItem *item : root->findChildren<QQuickItem *>()) {
            if (item->property("source").toString().contains(
                    QStringLiteral("/hyremote/branding/"))) {
                ok = false;
                std::fprintf(stdout, "TOOL_WORKBENCH_DUPLICATE_BRAND\n");
            }
        }
    }
    const char *pages[] = {"hyEnvironmentPage", "hyIntegrationPage",
                           "hyConnectionPage", "hyDiagnosticsPage"};
    const char *nav[] = {"hyNavEnvironment", "hyNavIntegration",
                         "hyNavConnection", "hyNavDiagnostics"};

    ok = ok && root && root->findChild<QObject *>(QStringLiteral("hyLegacyButton"));
    bool layoutOk = true;
    int navClipped = 0;
    int pageUnreachable = 0;
    int switchFailed = 0;
    int tabFailed = 0;
    int keyButtonFailed = 0;
    int languageFailed = 0;
    int dialogFailed = 0;
    const auto textFits = [root](const QString &name) {
        QQuickItem *area = findItem(root, name);
        polishAncestors(area);
        const qreal contentHeight = area ? area->property("contentHeight").toReal() : 0;
        const qreal padding = area ? area->property("topPadding").toReal()
                                     + area->property("bottomPadding").toReal() : 0;
        const bool fits = area && area->isVisible() && area->width() > 0 && area->height() > 0
            && contentHeight + padding <= area->height() + 1;
        if (!fits) {
            std::fprintf(stdout, "TOOL_WORKBENCH_TEXT name=%s visible=%d width=%.1f height=%.1f required=%.1f\n",
                         qPrintable(name), area && area->isVisible(), area ? area->width() : 0.0,
                         area ? area->height() : 0.0, contentHeight + padding);
        }
        return fits;
    };
    const auto checkLayout = [&](int width, int height, const QString &lang) {
        setLanguagePreference(lang);
        auto *window = qobject_cast<QQuickWindow *>(root);
        QQuickItem *navLanguage = findItem(root, QStringLiteral("hyNavEnvironment"));
        const QString expectedNav = lang == QStringLiteral("zh")
            ? QStringLiteral("开始") : QStringLiteral("Start");
        const QString expectedTitle = lang == QStringLiteral("zh")
            ? QStringLiteral("HyRemoteTool · 华颜远程开发工具")
            : QStringLiteral("HyRemoteTool · Developer Workbench");
        if (!navLanguage || navLanguage->property("text").toString() != expectedNav
            || !window || window->title() != expectedTitle) {
            layoutOk = false;
            ++languageFailed;
        }
        QQuickItem *item = window ? window->contentItem() : qobject_cast<QQuickItem *>(root);
        if (!item) {
            layoutOk = false;
            return;
        }
        if (window) {
            window->setWidth(width);
            window->setHeight(height);
        } else {
            item->setWidth(width);
            item->setHeight(height);
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        for (const char *name : nav) {
            if (!itemTextComplete(findItem(root, QString::fromLatin1(name)))) {
                layoutOk = false;
                ++navClipped;
            }
        }
        QQuickItem *desktopNavigation = findItem(root, QStringLiteral("hyDesktopNavigation"));
        const auto selectionMatches = [&](int current) {
            for (int j = 0; j < 4; ++j) {
                const QString name = QString::fromLatin1(nav[j]);
                QQuickItem *button = findItem(root, name);
                QQuickItem *marker = findItem(root, name + QStringLiteral("Selection"));
                QQuickItem *page = findItem(root, QString::fromLatin1(pages[j]));
                const bool selected = j == current;
                if (!button || !marker || !page
                    || button->property("checked").toBool() != selected
                    || marker->isVisible() != selected || page->isVisible() != selected) {
                    std::fprintf(stdout, "TOOL_WORKBENCH_SELECTION current=%d item=%d width=%d height=%d lang=%s checked=%d marker=%d page=%d\n",
                                 current, j, width, height, qPrintable(lang),
                                 button && button->property("checked").toBool(),
                                 marker && marker->isVisible(), page && page->isVisible());
                    return false;
                }
            }
            return true;
        };
        for (int i = 0; i < 4; ++i) {
            root->setProperty("currentPage", i);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            QQuickItem *page = findItem(root, QString::fromLatin1(pages[i]));
            if (!page || !page->isVisible() || page->width() < 100 || page->height() < 100
                || !desktopNavigation || desktopNavigation->property("currentIndex").toInt() != i
                || !selectionMatches(i)) {
                layoutOk = false;
                ++pageUnreachable;
            }
        }
        // Exercise the navigation-originated transition as well as the
        // controller-originated property changes above.
        if (!desktopNavigation || !QMetaObject::invokeMethod(desktopNavigation, "setCurrentIndex", Q_ARG(int, 2))) {
            layoutOk = false;
            ++switchFailed;
        } else {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            auto *connectionPage = findItem(root, QStringLiteral("hyConnectionPage"));
            if (root->property("currentPage").toInt() != 2 || !connectionPage || !connectionPage->isVisible()
                || !selectionMatches(2)) {
                layoutOk = false;
                ++switchFailed;
            }
        }
        struct ButtonCheck { const char *name; int page; int step = 0; };
        const ButtonCheck buttonChecks[] = {
            {"hyBrowseSdk", 1, 1}, {"hyBrowseKit", 1, 0}, {"hyInspectButton", 1, 1},
            {"hyConnectButton", 2}, {"hySampleButton", 2},
            {"hyCopyCode_cpp", 1, 2}, {"hyCopyGuide_cpp", 1, 2}, {"hyCopyDiagnostics", 3}
        };
        for (const ButtonCheck &spec : buttonChecks) {
            root->setProperty("currentPage", spec.page);
            root->setProperty("integrationStep", spec.step);
            root->setProperty("currentRoute", 0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            auto *button = findItem(root, QString::fromLatin1(spec.name));
            if (!itemTextComplete(button)) {
                std::fprintf(stdout, "TOOL_WORKBENCH_BUTTON name=%s width=%d height=%d lang=%s actual=%.1f implicit=%.1f visible=%d\n",
                         spec.name, width, height, qPrintable(lang), button ? button->width() : -1.0,
                         button ? button->implicitWidth() : -1.0, button && button->isVisible());
                layoutOk = false;
                ++keyButtonFailed;
            }
        }
        root->setProperty("currentPage", 2);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        layoutOk = textFits(QStringLiteral("hyEventsText")) && layoutOk;
        auto *port = findItem(root, QStringLiteral("hyPortField"));
        auto *host = findItem(root, QStringLiteral("hyHostField"));
        auto *connectButton = findItem(root, QStringLiteral("hyConnectButton"));
        auto *cancelButton = findItem(root, QStringLiteral("hyCancelButton"));
        auto *endButton = findItem(root, QStringLiteral("hyEndButton"));
        auto *sampleButton = findItem(root, QStringLiteral("hySampleButton"));
        const auto horizontallyVisible = [width](QQuickItem *control) {
            polishAncestors(control);
            if (!control || !control->isVisible() || control->width() <= 0)
                return false;
            const qreal left = control->mapToScene(QPointF(0, 0)).x();
            return left >= -1 && left + control->width() <= width + 1;
        };
        if (!horizontallyVisible(host) || !horizontallyVisible(port)
            || !horizontallyVisible(connectButton) || !horizontallyVisible(cancelButton)
            || !horizontallyVisible(endButton) || !horizontallyVisible(sampleButton)
            || !port || port->property("text").toString() != QStringLiteral("5921")
            || !port->property("validPort").toBool()
            || !host || !host->property("text").toString().isEmpty()
            || connectButton->isEnabled() || cancelButton->isEnabled()
            || endButton->isEnabled() || sampleButton->isEnabled()) {
            std::fprintf(stdout, "TOOL_WORKBENCH_CONNECTION width=%d height=%d lang=%s host=%d port=%d connect=%d cancel=%d end=%d sample=%d validPort=%d enabled=%d/%d/%d/%d\n",
                     width, height, qPrintable(lang), horizontallyVisible(host), horizontallyVisible(port),
                     horizontallyVisible(connectButton), horizontallyVisible(cancelButton),
                     horizontallyVisible(endButton), horizontallyVisible(sampleButton),
                     port && port->property("validPort").toBool(), connectButton && connectButton->isEnabled(),
                     cancelButton && cancelButton->isEnabled(), endButton && endButton->isEnabled(),
                     sampleButton && sampleButton->isEnabled());
            layoutOk = false;
            ++keyButtonFailed;
        }
        if (port && connectButton && host) {
            host->setProperty("text", QStringLiteral("127.0.0.1"));
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            layoutOk = connectButton->isEnabled() && layoutOk;
            for (const QString &invalid : {QStringLiteral("5,921"), QStringLiteral("0"),
                                            QStringLiteral("65536"), QStringLiteral("abc")}) {
                port->setProperty("text", invalid);
                QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                auto *hint = findItem(root, QStringLiteral("hyPortHint"));
                if (port->property("validPort").toBool() || connectButton->isEnabled()
                    || !hint || !hint->isVisible()) {
                    std::fprintf(stdout, "TOOL_WORKBENCH_INVALID_PORT width=%d height=%d lang=%s input=%s actual=%s\n",
                             width, height, qPrintable(lang), qPrintable(invalid),
                                 qPrintable(port->property("text").toString()));
                    layoutOk = false;
                    ++keyButtonFailed;
                }
            }
            port->setProperty("text", QStringLiteral("5921"));
            host->setProperty("text", QString{});
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            auto *hint = findItem(root, QStringLiteral("hyPortHint"));
            if (!hint || hint->isVisible()) {
                layoutOk = false;
                ++keyButtonFailed;
            }
        }
        root->setProperty("currentPage", 3);
        root->setProperty("diagnosticsDetails", true);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        layoutOk = textFits(QStringLiteral("hyDiagnosticsText"))
                && textFits(QStringLiteral("hySdkSummaryText")) && layoutOk;
        root->setProperty("currentPage", 1);
        root->setProperty("integrationStep", 2);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        const char *routeIds[] = {"cpp", "qml", "generic", "qpa"};
        for (int route = 0; route < 4; ++route) {
            root->setProperty("currentRoute", route);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            const QString routeId = QString::fromLatin1(routeIds[route]);
            layoutOk = textFits(QStringLiteral("hyRouteCode_") + routeId)
                    && textFits(QStringLiteral("hyRouteDeploy_") + routeId) && layoutOk;
            bool routeMatches = root->property("currentRoute").toInt() == route;
            for (int j = 0; j < 4; ++j) {
                const QString id = QString::fromLatin1(routeIds[j]);
                const QString name = QStringLiteral("hyRouteTab_") + id;
                auto *tab = findItem(root, name);
                auto *marker = findItem(root, name + QStringLiteral("Selection"));
                auto *panel = findItem(root, QStringLiteral("hyRoutePanel_") + id);
                const bool selected = j == route;
                routeMatches = routeMatches && tab && marker && panel
                    && tab->property("checked").toBool() == selected
                    && marker->isVisible() == selected
                    && panel->isVisible() == selected;
            }
            if (!routeMatches) {
                layoutOk = false;
                ++tabFailed;
            }
        }
        root->setProperty("currentRoute", 0);
        root->setProperty("currentPage", 1);
        root->setProperty("integrationStep", 1);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        auto *empty = findItem(root, QStringLiteral("hyEnvironmentEmpty"));
        if (!empty || !empty->isVisible() || empty->property("text").toString().isEmpty()
            || !root->findChild<QObject *>(QStringLiteral("hyFolderDialog"))) {
            layoutOk = false;
            ++keyButtonFailed;
        }
        const char *dialogs[] = {"hyHelpDialog", "hyLegacyDialog"};
        for (const char *name : dialogs) {
            QObject *dialog = root->findChild<QObject *>(QString::fromLatin1(name));
            if (!dialog || !QMetaObject::invokeMethod(dialog, "open")) {
                layoutOk = false;
                ++dialogFailed;
                continue;
            }
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            auto *scroll = dialog->property("contentItem").value<QQuickItem *>();
            auto *footer = dialog->property("footer").value<QQuickItem *>();
            auto *label = scroll ? findItem(scroll, QStringLiteral("hyDialogText")) : nullptr;
            const qreal dialogHeight = dialog->property("height").toReal();
            const bool accessible = dialog->property("visible").toBool()
                && dialogHeight > 0 && dialogHeight <= height - 40 + 1
                && scroll && scroll->height() > 0 && label && label->width() > 0
                && label->height() + 1 >= label->implicitHeight()
                && scroll->property("contentHeight").toReal() + 1 >= label->height()
                && footer && footer->height() > 0
                && footer->y() + footer->height() <= dialogHeight + 1;
            QMetaObject::invokeMethod(dialog, "close"); // never accept the legacy switch
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            if (!accessible) {
                layoutOk = false;
                ++dialogFailed;
            }
        }
    };

    checkLayout(800, 600, QStringLiteral("en"));
    checkLayout(1366, 768, QStringLiteral("zh"));
    checkLayout(800, 600, QStringLiteral("zh"));
    checkLayout(1366, 768, QStringLiteral("en"));
    QFont scaled = QGuiApplication::font();
    scaled.setPointSizeF(scaled.pointSizeF() * 1.15);
    QGuiApplication::setFont(scaled);
    checkLayout(800, 600, QStringLiteral("en"));
    QFont restored = QGuiApplication::font();
    restored.setPointSizeF(restored.pointSizeF() / 1.15);
    QGuiApplication::setFont(restored);
    ok = ok && layoutOk;

    selectDirectory(QUrl::fromLocalFile(sdkRoot), true);
    selectDirectory(QUrl::fromLocalFile(kitRoot), false);
    const QString selectedSdk = m_sdkRoot;
    const QString selectedKit = m_kitRoot;
    selectDirectory(QUrl(QStringLiteral("https://invalid.example/")), true);
    selectDirectory(QUrl::fromLocalFile(kitRoot + QStringLiteral("/missing-directory")), false);
    ok = ok && selectedSdk == sdkRoot && selectedKit == kitRoot
        && m_sdkRoot == selectedSdk && m_kitRoot == selectedKit;
    inspectSelectedPaths();
    const auto hasResult = [this](const QString &id, HySdkInspector::Result result) {
        for (const HySdkInspector::Check &check : m_report.checks) {
            if (check.id == id && check.result == result)
                return true;
        }
        return false;
    };
    const auto checkResult = [](const HySdkInspector::Report &report, const QString &id,
                                HySdkInspector::Result result) {
        for (const HySdkInspector::Check &check : report.checks) {
            if (check.id == id)
                return check.result == result;
        }
        return false;
    };
    ok = ok && checkResult(m_report, QStringLiteral("manifest"), HySdkInspector::Result::PassObserved)
             && checkResult(m_report, QStringLiteral("kit"), HySdkInspector::Result::PassObserved)
             && checkResult(m_report, QStringLiteral("kit-binaries"), HySdkInspector::Result::PassObserved)
             && checkResult(m_report, QStringLiteral("version-match"), HySdkInspector::Result::PassObserved)
             && checkResult(m_report, QStringLiteral("qpa-exact"), HySdkInspector::Result::PassObserved)
             && checkResult(m_report, QStringLiteral("sdk-version"), HySdkInspector::Result::UnknownSource)
             && m_report.sdkVersion == QStringLiteral("0.0.0")
             && m_report.sdkQtVersion == QStringLiteral("6.8.3");
    const char *routes[] = {"cpp", "qml", "generic", "qpa"};
    for (const char *route : routes) {
        ok = ok && checkResult(m_report, QString::fromLatin1(route), HySdkInspector::Result::PassObserved)
                 && routeStatus(QString::fromLatin1(route))
                    == HySdkInspector::localizedResult(HySdkInspector::Result::PassObserved, false);
    }
    const QString cppGuide = guidance(QStringLiteral("cpp"));
    const QString qmlGuide = guidance(QStringLiteral("qml"));
    const QString genericGuide = guidance(QStringLiteral("generic"));
    const QString qpaGuide = guidance(QStringLiteral("qpa"));
    ok = ok && cppGuide.contains(QStringLiteral("HyRemote::RemoteAccess"))
             && cppGuide.contains(QStringLiteral("find_package(HyRemote CONFIG REQUIRED)"))
             && cppGuide.contains(QStringLiteral("read-only"))
             && cppGuide.contains(QStringLiteral("qmake Widgets only"))
             && cppGuide.contains(QStringLiteral("hyremote.pro"))
             && cppGuide.contains(QStringLiteral("HYREMOTE_PREFIX = $$(HYREMOTE_PREFIX)"))
             && cppGuide.contains(QStringLiteral("include($$HYREMOTE_PREFIX/lib/cmake/HyRemote/hyremote.pri)"))
             && cppGuide.contains(QStringLiteral("no CMake manifest"))
             && qmlGuide.contains(QStringLiteral("target: window"))
             && qmlGuide.contains(QStringLiteral("enabled: true"))
             && genericGuide.contains(QStringLiteral("-plugin hyremote"))
             && qpaGuide.contains(QStringLiteral("-platform hyremote"))
             && qpaGuide.contains(QStringLiteral("hyremote-port="))
             && qpaGuide.contains(QStringLiteral("find_package(HyRemote CONFIG REQUIRED)"))
             && !qpaGuide.contains(QStringLiteral("6.8.3 EXACT"));
    copyGuidance(QStringLiteral("qml"));
    const QClipboard *clipboard = QGuiApplication::clipboard();
    ok = ok && clipboard && clipboard->text().contains(QStringLiteral("target: window"))
             && clipboard->text().contains(QStringLiteral("enabled: true"));

    const auto verifyMissingCpp = [&](const QString &suffix, const QString &file) {
        setSdkRoot(sdkRoot + suffix);
        setKitRoot(kitRoot);
        inspectSelectedPaths();
        const QVariantMap summary = inspectionSummary();
        return checkResult(m_report, QStringLiteral("cpp"), HySdkInspector::Result::FailObserved)
            && summary.value(QStringLiteral("status")).toString() == QStringLiteral("STATIC_MISSING")
            && summary.value(QStringLiteral("reason")).toString().contains(file);
    };
    const bool missingExport = verifyMissingCpp(QStringLiteral("/missing-cpp-export"),
                                                QStringLiteral("RemoteAccessExport.h"));
    const bool missingImport = verifyMissingCpp(QStringLiteral("/missing-cpp-import"),
                                                QStringLiteral("HyRemoteRemoteAccess.lib"));
    ok = ok && missingExport && missingImport;

    setSdkRoot(sdkRoot + QStringLiteral("/missing-shared-runtime"));
    setKitRoot(kitRoot);
    inspectSelectedPaths();
    for (const char *route : routes) {
        const QString id = QString::fromLatin1(route);
        bool missingRuntime = false;
        for (const HySdkInspector::Check &check : m_report.checks) {
            if (check.id == id && check.result == HySdkInspector::Result::FailObserved
                && check.reason.contains(QStringLiteral("HyRemoteRemoteAccess.dll"))) {
                missingRuntime = true;
                break;
            }
        }
        ok = ok && missingRuntime;
    }
    ok = ok && inspectionSummary().value(QStringLiteral("status")).toString()
                   == QStringLiteral("STATIC_MISSING");

    const HySdkInspector::Report missingPayload = HySdkInspector::inspect(
        sdkRoot + QStringLiteral("/missing-qml-payload"), kitRoot);
    ok = ok && checkResult(missingPayload, QStringLiteral("qml"), HySdkInspector::Result::FailObserved);

    const HySdkInspector::Report missingBacking = HySdkInspector::inspect(
        sdkRoot + QStringLiteral("/missing-qml-backing"), kitRoot);
    ok = ok && checkResult(missingBacking, QStringLiteral("qml"), HySdkInspector::Result::FailObserved);
    setSdkRoot(sdkRoot + QStringLiteral("/missing-qml-backing"));
    setKitRoot(kitRoot);
    inspectSelectedPaths();
    ok = ok && inspectionSummary().value(QStringLiteral("status")).toString()
                   != QStringLiteral("STATIC_PASS");

    const HySdkInspector::Report mismatch = HySdkInspector::inspect(
        sdkRoot, QFileInfo(kitRoot).absolutePath() + QStringLiteral("/kit-mismatch"));
    ok = ok && checkResult(mismatch, QStringLiteral("version-match"), HySdkInspector::Result::FailObserved)
             && checkResult(mismatch, QStringLiteral("kit-binaries"), HySdkInspector::Result::PassObserved);

    const HySdkInspector::Report belowMinimum = HySdkInspector::inspect(
        sdkRoot, QFileInfo(kitRoot).absolutePath() + QStringLiteral("/kit-below-minimum"));
    ok = ok && checkResult(belowMinimum, QStringLiteral("version-match"), HySdkInspector::Result::FailObserved);

    setSdkRoot(sdkRoot);
    setKitRoot(QFileInfo(kitRoot).absolutePath() + QStringLiteral("/kit-arch-mismatch"));
    inspectSelectedPaths();
    const QVariantMap archMismatch = inspectionSummary();
    const QString mismatchWarning = mismatchWarningText();
    const auto cppRoute = HyToolWorkbench::routeInfo(QStringLiteral("cpp"));
    const QString cppRouteTitle = QString::fromUtf8(
        m_language == ToolLanguage::Chinese ? cppRoute.zhTitle : cppRoute.title);
    ok = ok && checkResult(m_report, QStringLiteral("version-match"), HySdkInspector::Result::PassObserved)
             && checkResult(m_report, QStringLiteral("kit-binaries"), HySdkInspector::Result::PassObserved)
             && checkResult(m_report, QStringLiteral("arch-match"), HySdkInspector::Result::FailObserved)
             && archMismatch.value(QStringLiteral("status")).toString() == QStringLiteral("MISMATCH")
             && archMismatch.value(QStringLiteral("reason")).toString() == HySdkInspector::localizedText(
                    QStringLiteral("Declared architectures differ."), m_language == ToolLanguage::Chinese)
             && !mismatchWarning.isEmpty()
             && guidance(QStringLiteral("cpp")).startsWith(
                    cppRouteTitle + QStringLiteral("\n\n") + mismatchWarning);

    const HySdkInspector::Report noArch = HySdkInspector::inspect(
        sdkRoot, QFileInfo(kitRoot).absolutePath() + QStringLiteral("/kit-no-arch"));
    ok = ok && checkResult(noArch, QStringLiteral("arch-match"), HySdkInspector::Result::UnknownSource)
             && checkResult(noArch, QStringLiteral("kit"), HySdkInspector::Result::UnknownSource);

    const HySdkInspector::Report qt6QmakeOnly = HySdkInspector::inspect(
        sdkRoot, QFileInfo(kitRoot).absolutePath() + QStringLiteral("/kit-qt6-qmake-only"));
    ok = ok && checkResult(qt6QmakeOnly, QStringLiteral("kit-binaries"), HySdkInspector::Result::FailObserved);

    const HySdkInspector::Report missingDeploy = HySdkInspector::inspect(
        sdkRoot + QStringLiteral("/missing-deploy"), kitRoot);
    ok = ok && checkResult(missingDeploy, QStringLiteral("cmake-package"),
                           HySdkInspector::Result::FailObserved);
    setSdkRoot(sdkRoot + QStringLiteral("/missing-deploy"));
    setKitRoot(kitRoot);
    inspectSelectedPaths();
    ok = ok && inspectionSummary().value(QStringLiteral("status")).toString()
                   != QStringLiteral("STATIC_PASS");

    const QString qmakeKit = QFileInfo(kitRoot).absolutePath() + QStringLiteral("/kit-mismatch");
    const QString qmakeRoot = sdkRoot + QStringLiteral("/qmake-prefix");
    setSdkRoot(qmakeRoot);
    setKitRoot(qmakeKit);
    inspectSelectedPaths();
    ok = ok && checkResult(m_report, QStringLiteral("cpp"), HySdkInspector::Result::PassObserved)
             && checkResult(m_report, QStringLiteral("manifest"), HySdkInspector::Result::UnknownSource)
             && checkResult(m_report, QStringLiteral("version-match"), HySdkInspector::Result::UnknownSource)
             && checkResult(m_report, QStringLiteral("cmake-package"), HySdkInspector::Result::NotApplicable)
             && m_report.sdkVersion.isEmpty() && m_report.sdkQtVersion.isEmpty()
             && m_report.sdkSourceSha.isEmpty()
             && inspectionSummary().value(QStringLiteral("status")).toString() == QStringLiteral("UNKNOWN_SOURCE");
    setSdkRoot(sdkRoot + QStringLiteral("/qmake-missing-dll"));
    inspectSelectedPaths();
    const QVariantMap missingQmakeSummary = inspectionSummary();
    ok = ok && checkResult(m_report, QStringLiteral("cpp"), HySdkInspector::Result::FailObserved)
             && missingQmakeSummary.value(QStringLiteral("status")).toString() == QStringLiteral("STATIC_MISSING")
             && missingQmakeSummary.value(QStringLiteral("reason")).toString().contains(
                    QStringLiteral("HyRemoteRemoteAccess.dll"));
    const HySdkInspector::Report mixedQmake = HySdkInspector::inspect(
        sdkRoot + QStringLiteral("/qmake-mixed"), qmakeKit);
    ok = ok && checkResult(mixedQmake, QStringLiteral("cmake-package"), HySdkInspector::Result::FailObserved)
             && !checkResult(mixedQmake, QStringLiteral("cpp"), HySdkInspector::Result::PassObserved);
    const HySdkInspector::Report qpaOff = HySdkInspector::inspect(
        sdkRoot + QStringLiteral("/qpa-off"), kitRoot);
    ok = ok && checkResult(qpaOff, QStringLiteral("qpa-exact"), HySdkInspector::Result::NotApplicable)
             && checkResult(qpaOff, QStringLiteral("qpa"), HySdkInspector::Result::NotApplicable);
    setSdkRoot(sdkRoot + QStringLiteral("/qpa-off"));
    setKitRoot(kitRoot);
    inspectSelectedPaths();
    ok = ok && inspectionSummary().value(QStringLiteral("status")).toString()
                   == QStringLiteral("STATIC_PASS");

    const QString staleRoot = sdkRoot + QStringLiteral("/missing-fixture");
    setSdkRoot(staleRoot);
    ok = ok && checks().isEmpty();
    setSdkRoot(sdkRoot);
    setKitRoot(kitRoot);
    inspectSelectedPaths();

    setLanguagePreference(QStringLiteral("zh"));
    ok = ok && guidance(QStringLiteral("cpp")).contains(QStringLiteral("只读"))
             && guidance(QStringLiteral("cpp")).contains(QStringLiteral("qmake 仅 Widgets"))
             && guidance(QStringLiteral("cpp")).contains(QStringLiteral("hyremote.pri"))
             && guidance(QStringLiteral("cpp")).contains(QStringLiteral("无 CMake manifest"))
             && !checks().isEmpty()
             && checks().first().toMap().value(QStringLiteral("reason")).toString().contains(QStringLiteral("manifest"));
    copyRouteCode(QStringLiteral("cpp"));
    ok = ok && clipboard && clipboard->text().contains(QStringLiteral("qmake（Windows MSVC）"))
             && clipboard->text().contains(QStringLiteral("消费应用不需要"));
    setLanguagePreference(languageToken);
    inspectSelectedPaths();

    root->setProperty("currentPage", 3);
        root->setProperty("diagnosticsDetails", true);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    ok = ok && textFits(QStringLiteral("hyDiagnosticsText"))
            && textFits(QStringLiteral("hySdkSummaryText"));

    // 复用离线显示缓存夹具检查真实 QML 绑定，不将其视作协议取证。
    root->setProperty("currentPage", 2);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    QQuickItem *frameSizeItem = findItem(root, QStringLiteral("hyFrameSizeText"));
    const QString frameSizeLabel = languageToken == QStringLiteral("zh")
        ? QStringLiteral("接收帧尺寸: ") : QStringLiteral("Received frame size: ");
    ok = ok && frameSizeItem && frameSizeItem->isVisible()
             && frameSizeItem->property("text").toString() == frameSizeLabel + QStringLiteral("—");

    m_lastFrame = QImage(2, 3, QImage::Format_RGB32);
    m_sampleImage = QStringLiteral("previous-session-fixture");
    m_stats.frames = 7;
    refreshConnectionText();
    ok = ok && frameSizeItem
             && frameSizeItem->property("text").toString() == frameSizeLabel + QStringLiteral("2 × 3");
    connectHost(QStringLiteral("does-not-exist.invalid"), 5921);
    ok = ok && m_lastFrame.isNull() && m_sampleImage.isEmpty() && m_stats.frames == 0
             && frameSizeItem
             && frameSizeItem->property("text").toString() == frameSizeLabel + QStringLiteral("—");
    // Model-only cache fixture: test the terminal notification separately
    // from the new-attempt reset; no claim of an actual received frame.
    if (m_client.state() == RfbClient::State::Connecting) {
        m_lastFrame = QImage(2, 2, QImage::Format_RGB32);
        m_sampleImage = QStringLiteral("terminal-session-fixture");
        m_stats.frames = 7;
    }
    QElapsedTimer retryTimer;
    retryTimer.start();
    while (m_client.state() != RfbClient::State::Failed && retryTimer.elapsed() < 2000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    const bool failedStateReached = m_client.state() == RfbClient::State::Failed;
    ok = ok && m_lastFrame.isNull() && m_sampleImage.isEmpty() && m_stats.frames == 0;
    if (failedStateReached)
        connectHost(QStringLiteral("does-not-exist.invalid"), 5921);
    ok = ok && failedStateReached && m_client.state() == RfbClient::State::Connecting;
    m_client.disconnectFromHost();
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);

    ToolDiagnosticSession fixture;
    fixture.beginAttempt(QStringLiteral("198.51.100.7"), 5921);
    fixture.observeSocketError(QAbstractSocket::ConnectionRefusedError);
    const QByteArray preview = fixture.previewJson(false);
    ok = ok && preview.contains("[redacted]")
             && !preview.contains("198.51.100.7")
             && fixture.report().snapshot().lastFailure == ToolDiagFailure::ConnectionRefused;
    const QString reportPath = QDir(sdkRoot).filePath(QStringLiteral("redacted-report.json"));
    const bool reportSaved = saveRedactedReport(reportPath, preview);
    QFile savedReport(reportPath);
    ok = ok && reportSaved && savedReport.open(QIODevice::ReadOnly)
             && savedReport.readAll() == preview
             && !saveRedactedReport(QDir(sdkRoot).filePath(
                    QStringLiteral("absent-directory/report.json")), preview);

    ok = ok && m_client.state() == RfbClient::State::Disconnected
             && !m_client.remoteControlEnabled()
             && languageToken == language()
             && !guidance(QStringLiteral("cpp")).isEmpty();

    // Reuse the actual inspector fixture; no additional test executable or
    // simulated Kit selection. A decision never upgrades static evidence.
    {
        const auto savedReport = m_report;
        const auto savedConditions = m_applicationConditions;
        const auto savedSelection = m_selectedIntegrationRoute;
        QVariantMap conditions{
            {QStringLiteral("platform"), QStringLiteral("windows-x64")},
            {QStringLiteral("application"), QStringLiteral("quick")},
            {QStringLiteral("compiler"), QStringLiteral("msvc2022")},
            {QStringLiteral("build"), QStringLiteral("cmake")},
            {QStringLiteral("source"), QStringLiteral("editable")},
            {QStringLiteral("quickStyle"), QStringLiteral("qml")},
            {QStringLiteral("acquisition"), QStringLiteral("installed")}};
        setApplicationConditions(conditions);
        ok = ok && integrationDecision().value(QStringLiteral("recommended")).toStringList().isEmpty();
        inspectSelectedPaths();
        ok = ok && integrationDecision().value(QStringLiteral("recommended")).toStringList()
                       == QStringList{QStringLiteral("qml")};
        selectIntegrationRoute(QStringLiteral("qml"));
        ok = ok && integrationDecision().value(QStringLiteral("preparation")).toString()
                       == QStringLiteral("FILES_OBSERVED")
                && guidance(QStringLiteral("cpp")).contains(QStringLiteral("remote(window)"))
                && guidance(QStringLiteral("cpp")).contains(QStringLiteral("find_package(HyRemote CONFIG REQUIRED)"))
                && !guidance(QStringLiteral("cpp")).contains(QStringLiteral("hyremote.pri"));
        // An unrelated missing QML payload does not invalidate a C++ route.
        m_report = missingPayload;
        selectIntegrationRoute(QStringLiteral("cpp"));
        ok = ok && integrationDecision().value(QStringLiteral("preparation")).toString()
                       == QStringLiteral("FILES_OBSERVED");
        selectIntegrationRoute(QStringLiteral("qml"));
        ok = ok && integrationDecision().value(QStringLiteral("preparation")).toString()
                       == QStringLiteral("STATIC_MISSING")
                && !integrationDecision().value(QStringLiteral("preparationReason")).toString().isEmpty();
        conditions.insert(QStringLiteral("acquisition"), QStringLiteral("source"));
        setApplicationConditions(conditions);
        inspectSelectedPaths();
        selectIntegrationRoute(QStringLiteral("qml"));
        ok = ok && integrationDecision().value(QStringLiteral("preparation")).toString()
                       == QStringLiteral("GUIDANCE_ONLY")
                && guidance(QStringLiteral("qml")).contains(QStringLiteral("add_subdirectory("))
                && guidance(QStringLiteral("qml")).contains(QStringLiteral("-DHYREMOTE_BUILD_QML_API=ON"))
                && !guidance(QStringLiteral("qml")).contains(QStringLiteral("find_package(HyRemote"));
        conditions.insert(QStringLiteral("acquisition"), QStringLiteral("build-sdk"));
        setApplicationConditions(conditions);
        inspectSelectedPaths();
        ok = ok && guidance(QStringLiteral("qml")).contains(QStringLiteral("cmake --install"))
                && guidance(QStringLiteral("qml")).contains(QStringLiteral("-DHYREMOTE_BUILD_QML_API=ON"));
        conditions.insert(QStringLiteral("acquisition"), QStringLiteral("installed"));
        conditions.insert(QStringLiteral("source"), QStringLiteral("unchanged"));
        setApplicationConditions(conditions);
        inspectSelectedPaths();
        selectIntegrationRoute(QStringLiteral("generic"));
        const auto unknownEntry = integrationDecision();
        ok = ok && unknownEntry.value(QStringLiteral("state")).toString() == QStringLiteral("NEEDS_CONDITIONS")
                && unknownEntry.value(QStringLiteral("candidates")).toStringList().isEmpty()
                && unknownEntry.value(QStringLiteral("recommended")).toStringList().isEmpty()
                && unknownEntry.value(QStringLiteral("selected")).toString().isEmpty();
        conditions.insert(QStringLiteral("platformEntry"), QStringLiteral("not-required"));
        setApplicationConditions(conditions);
        inspectSelectedPaths();
        selectIntegrationRoute(QStringLiteral("generic"));
        const auto noEntry = integrationDecision();
        ok = ok && noEntry.value(QStringLiteral("recommended")).toStringList()
                       == QStringList{QStringLiteral("generic")}
                && noEntry.value(QStringLiteral("selected")).toString() == QStringLiteral("generic");
        conditions.insert(QStringLiteral("platformEntry"), QStringLiteral("required"));
        setApplicationConditions(conditions);
        ok = ok && integrationDecision().value(QStringLiteral("selected")).toString().isEmpty()
                && m_report.checks.isEmpty();
        inspectSelectedPaths();
        ok = ok && integrationDecision().value(QStringLiteral("recommended")).toStringList()
                       == QStringList{QStringLiteral("qpa")};
        selectIntegrationRoute(QStringLiteral("qml"));
        ok = ok && integrationDecision().value(QStringLiteral("selected")).toString().isEmpty();
        conditions.insert(QStringLiteral("build"), QStringLiteral("qmake"));
        setApplicationConditions(conditions);
        inspectSelectedPaths();
        ok = ok && integrationDecision().value(QStringLiteral("state")).toString()
                       == QStringLiteral("CONFLICT");
        // Real qmake-layout fixture, with no CMake manifest or inferred ABI.
        const auto savedSdk = m_sdkRoot;
        const auto savedKit = m_kitRoot;
        conditions.insert(QStringLiteral("application"), QStringLiteral("widgets"));
        conditions.insert(QStringLiteral("compiler"), QStringLiteral("msvc2019"));
        conditions.insert(QStringLiteral("source"), QStringLiteral("editable"));
        setApplicationConditions(conditions);
        setSdkRoot(qmakeRoot);
        setKitRoot(qmakeKit);
        inspectSelectedPaths();
        selectIntegrationRoute(QStringLiteral("cpp"));
        const auto qmakeGuidance = guidance(QStringLiteral("cpp"));
        ok = ok && integrationDecision().value(QStringLiteral("recommended")).toStringList()
                       == QStringList{QStringLiteral("cpp")}
                && integrationDecision().value(QStringLiteral("preparation")).toString()
                       == QStringLiteral("FILES_OBSERVED")
                && qmakeGuidance.contains(QStringLiteral("HYREMOTE_PREFIX = $$(HYREMOTE_PREFIX)"))
                && qmakeGuidance.contains(QStringLiteral("include($$HYREMOTE_PREFIX/lib/cmake/HyRemote/hyremote.pri)"))
                && !qmakeGuidance.contains(QStringLiteral("find_package(HyRemote"))
                && !qmakeGuidance.contains(QStringLiteral("nmake install"));
        conditions.insert(QStringLiteral("acquisition"), QStringLiteral("build-sdk"));
        setApplicationConditions(conditions);
        inspectSelectedPaths();
        ok = ok && guidance(QStringLiteral("cpp")).contains(QStringLiteral("nmake install"))
                && !guidance(QStringLiteral("cpp")).contains(QStringLiteral("find_package(HyRemote"));
        m_sdkRoot = savedSdk;
        m_kitRoot = savedKit;
        m_report = savedReport;
        m_applicationConditions = savedConditions;
        m_selectedIntegrationRoute = savedSelection;
        emit inspectionChanged();
    }

    const int sdkOk = checkResult(m_report, QStringLiteral("manifest"), HySdkInspector::Result::PassObserved)
        && checkResult(m_report, QStringLiteral("kit"), HySdkInspector::Result::PassObserved)
        && checkResult(m_report, QStringLiteral("version-match"), HySdkInspector::Result::PassObserved)
        && checkResult(m_report, QStringLiteral("qpa-exact"), HySdkInspector::Result::PassObserved)
        && checkResult(m_report, QStringLiteral("sdk-version"), HySdkInspector::Result::UnknownSource) ? 1 : 0;
    bool allRoutesPass = true;
    for (const char *route : routes) {
        allRoutesPass = allRoutesPass
            && checkResult(m_report, QString::fromLatin1(route), HySdkInspector::Result::PassObserved);
    }
    const int routesOk = allRoutesPass ? 1 : 0;
    const int fixturesOk = checkResult(missingPayload, QStringLiteral("qml"), HySdkInspector::Result::FailObserved)
        && checkResult(mismatch, QStringLiteral("version-match"), HySdkInspector::Result::FailObserved)
        && checkResult(qpaOff, QStringLiteral("qpa"), HySdkInspector::Result::NotApplicable) ? 1 : 0;
    const int previewOk = preview.contains("[redacted]") ? 1 : 0;
    const int stateOk = m_client.state() == RfbClient::State::Disconnected
        && !m_client.remoteControlEnabled() ? 1 : 0;
    if (ok) {
        std::fprintf(stdout, "TOOL_DEVELOPER_WORKBENCH_PASS root=1 pages=4 layouts=5 sdk=positive,missing,mismatch,sentinel routes=4 offline=%d masked=%d cli=%s legacy=available detail=layout1,nav0,page0,switch0\n",
                     stateOk, previewOk, languageToken.toUtf8().constData());
    } else {
        std::fprintf(stdout, "TOOL_DEVELOPER_WORKBENCH_FAIL layout=%d nav=%d page=%d switch=%d tab=%d key=%d lang=%d dialog=%d sdk=%d routes=%d fixtures=%d preview=%d state=%d\n",
                     layoutOk ? 1 : 0, navClipped, pageUnreachable, switchFailed,
                     tabFailed, keyButtonFailed, languageFailed, dialogFailed,
                     sdkOk, routesOk, fixturesOk, previewOk, stateOk);
    }
    return ok;
}
