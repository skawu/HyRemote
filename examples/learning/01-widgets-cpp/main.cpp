// HyRemote V0.1 learning example 01: the smallest real Embedded C++ path around a Widgets window.
//
// Read these four lines first - they are the whole integration:
//
//     HyRemote::RemoteAccess remote(&window);
//     remote.setPort(5921);
//     remote.start();
//     remote.stop();
//
// Everything else here exists so the example can be launched by a person (a visible window, a status line) and by
// CI (an explicit port, a bounded run, a clean shutdown), not to demonstrate HyRemote internals. The example never
// touches Core, Session, capture, input, transport or target-adapter types: those are runtime composition details,
// and application code is not supposed to know them.

#include <HyRemote/RemoteAccess.h>

#include <QApplication>
#include <QAbstractSocket>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QHostAddress>
#include <QHBoxLayout>
#include <QFont>
#include <QKeyEvent>
#include <QPixmap>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMouseEvent>
#include <QTimer>
#include <QVBoxLayout>
#include <QStringList>
#include <QWheelEvent>

#include <iostream>

namespace {

// The example is also the manual validation target. Echo accepted input so an
// external viewer run can prove that keyboard/pointer events reached Qt without
// relying only on a visual inspection of the text field.
class ValidationLineEdit final : public QLineEdit
{
public:
    using QLineEdit::QLineEdit;

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        std::cout << "INPUT_KEY press key=" << event->key()
                  << " text=" << event->text().toStdString() << std::endl;
        QLineEdit::keyPressEvent(event);
    }

    void keyReleaseEvent(QKeyEvent *event) override
    {
        std::cout << "INPUT_KEY release key=" << event->key() << std::endl;
        QLineEdit::keyReleaseEvent(event);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const QPointF position = event->position();
#else
        const QPointF position = event->localPos();
#endif
        std::cout << "INPUT_MOUSE press button=" << static_cast<int>(event->button())
                  << " x=" << position.x()
                  << " y=" << position.y() << std::endl;
        QLineEdit::mousePressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        std::cout << "INPUT_MOUSE release button=" << static_cast<int>(event->button()) << std::endl;
        QLineEdit::mouseReleaseEvent(event);
    }

    void wheelEvent(QWheelEvent *event) override
    {
        const QPoint angle = event->angleDelta();
        std::cout << "INPUT_WHEEL x=" << angle.x() << " y=" << angle.y() << std::endl;
        QLineEdit::wheelEvent(event);
    }
};

QString label(bool zh, const char *chinese, const char *english)
{
    return QString::fromUtf8(zh ? chinese : english);
}

QString stateLabel(HyRemote::RemoteAccessState state, bool zh)
{
    using State = HyRemote::RemoteAccessState;
    switch (state) {
    case State::Stopped:     return label(zh, "已停止", "Stopped");
    case State::Starting:    return label(zh, "正在启动", "Starting");
    case State::Running:     return label(zh, "运行中", "Running");
    case State::Stopping:    return label(zh, "正在停止", "Stopping");
    case State::Faulted:     return label(zh, "故障", "Faulted");
    case State::Unavailable: return label(zh, "暂不可用", "Unavailable");
    }
    return label(zh, "未知", "Unknown");
}

QString errorLabel(const std::optional<HyRemote::RemoteAccessError> &error, bool zh)
{
    // This visible panel may itself be shared with viewers. Do not copy the
    // diagnostic message, which can include local paths or environment details.
    using Code = HyRemote::RemoteAccessErrorCode;
    if (!error) return label(zh, "无", "None");
    switch (error->code) {
    case Code::InvalidConfiguration:       return label(zh, "配置无效", "Invalid configuration");
    case Code::TargetAdapterUnavailable:   return label(zh, "目标不可用", "Target unavailable");
    case Code::TransportUnavailable:       return label(zh, "传输不可用", "Transport unavailable");
    case Code::RemoteInputUnavailable:     return label(zh, "远程输入不可用", "Remote input unavailable");
    case Code::SecurityUnavailable:       return label(zh, "安全配置不可用", "Security unavailable");
    case Code::StartFailed:                return label(zh, "启动失败；请检查端口及配置", "Start failed; check port and configuration");
    case Code::RuntimeFailure:             return label(zh, "运行故障", "Runtime failure");
    case Code::Cancelled:                  return label(zh, "已取消", "Cancelled");
    }
    return label(zh, "未知错误", "Unknown error");
}

QString listenerLabel(const HyRemote::RemoteAccessStatus &status, bool zh)
{
    if (!status.effectiveListenAddress || !status.effectivePort)
        return label(zh, "未监听", "Not listening");
    const auto address = *status.effectiveListenAddress;
    QString host = address.toString();
    if (address.protocol() == QAbstractSocket::IPv6Protocol)
        host = QStringLiteral("[%1]").arg(host);
    const QString binding = QStringLiteral("%1:%2").arg(host).arg(*status.effectivePort);
    if (address == QHostAddress::AnyIPv4 || address == QHostAddress::AnyIPv6 || address == QHostAddress::Any)
        return binding + label(zh, "（仅绑定；连接使用宿主实际局域网地址）", " (bind only; use actual host LAN address)");
    if (address.isLoopback())
        return binding + label(zh, "（仅本机）", " (local only)");
    return binding + label(zh, "（绑定地址；网络可达性未确认）", " (bind; reachability not verified)");
}

int positiveInt(const QCommandLineParser &parser, const QCommandLineOption &option, int fallback)
{
    bool ok = false;
    const int value = parser.value(option).toInt(&ok);
    return ok && value > 0 ? value : fallback;
}

}  // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("HyRemote Learning 01 - Widgets + C++"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("HyRemote Embedded C++ API over a QMainWindow"));
    parser.addHelpOption();
    QCommandLineOption portOption(QStringList{QStringLiteral("p"), QStringLiteral("port")},
                                  QStringLiteral("Listener port the viewer connects to."),
                                  QStringLiteral("port"),
                                  QStringLiteral("5921"));
    QCommandLineOption inputOption(
        QStringLiteral("remote-input"),
        QStringLiteral("Enable remote keyboard/pointer input. Without it the application is view-only."));
    QCommandLineOption loopbackOption(
        QStringLiteral("loopback"),
        QStringLiteral("Restrict the listener to this machine (127.0.0.1)."));
    QCommandLineOption secondsOption(QStringLiteral("test-seconds"),
                                     QStringLiteral("Exit by itself after N seconds (used by the smoke test)."),
                                     QStringLiteral("seconds"),
                                     QStringLiteral("0"));
    QCommandLineOption languageOption(QStringLiteral("language"),
                                      QStringLiteral("Display language: en or zh-CN."),
                                      QStringLiteral("language"), QStringLiteral("en"));
    QCommandLineOption imageOption(QStringLiteral("test-status-image"),
                                   QStringLiteral("With a bounded test, save a local status-window PNG."),
                                   QStringLiteral("path"));
    parser.addOption(languageOption);
    parser.addOption(imageOption);
    parser.addOption(portOption);
    parser.addOption(inputOption);
    parser.addOption(loopbackOption);
    parser.addOption(secondsOption);
    parser.process(app);

    const int port = positiveInt(parser, portOption, 5921);
    if (port > 65535) {
        std::cerr << "invalid port: " << port << std::endl;
        return 64;
    }
    const int testSeconds = positiveInt(parser, secondsOption, 0);
    const bool remoteInput = parser.isSet(inputOption);
    const bool loopback = parser.isSet(loopbackOption);
    const QString language = parser.value(languageOption);
    if (language != QStringLiteral("en") && language != QStringLiteral("zh-CN")) {
        std::cerr << "invalid language: use en or zh-CN" << std::endl;
        return 64;
    }
    const bool zh = language == QStringLiteral("zh-CN");
    const QString statusImage = parser.value(imageOption);
    if (!statusImage.isEmpty() && testSeconds <= 0) {
        std::cerr << "--test-status-image requires --test-seconds" << std::endl;
        return 64;
    }

    QMainWindow window;
    window.setWindowTitle(QStringLiteral("HyRemote Learning 01 - Widgets + C++"));
    window.resize(560, 280);

    auto *central = new QWidget(&window);
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(10);
    auto *heading = new QHBoxLayout;
    auto *brand = new QLabel(central);
    const QPixmap brandImage(QStringLiteral(":/hyremote/branding/huayan-logo-single.png"));
    if (brandImage.isNull()) {
        std::cerr << "BRANDING_ASSET_MISSING" << std::endl;
        return 65;
    }
    brand->setPixmap(brandImage.scaled(30, 30, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    brand->setToolTip(QStringLiteral("HyRemote"));
    brand->setFixedSize(30, 30);
    heading->addWidget(brand);
    auto *title = new QLabel(label(zh, "宿主连接状态 · C++ / Widgets", "Host connection status · C++ / Widgets"), central);
    QFont titleFont = title->font();
    titleFont.setPointSize(titleFont.pointSize() > 0 ? titleFont.pointSize() + 2 : 12);
    titleFont.setBold(true);
    title->setFont(titleFont);
    heading->addWidget(title, 1);
    layout->addLayout(heading);
    auto *status = new QLabel(central);
    status->setWordWrap(true);
    status->setTextFormat(Qt::PlainText);
    status->setAccessibleName(label(zh, "远程服务实际状态", "Actual remote service status"));
    status->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    status->setMinimumHeight(125);
    auto *editor = new ValidationLineEdit(central);
    editor->setPlaceholderText(label(zh, "在此输入非敏感文本以验证远程键盘", "Type non-sensitive text to test remote keyboard input"));
    editor->setCursor(Qt::IBeamCursor);
    layout->addWidget(status);
    layout->addWidget(editor);
    layout->addStretch(1);
    window.setCentralWidget(central);
    window.show();
    editor->setFocus();

    HyRemote::RemoteAccess remote(&window);
    remote.setPort(static_cast<quint16>(port));
    if (loopback && !remote.setListenAddress(QHostAddress(QHostAddress::LocalHost))) {
        std::cerr << "LOOPBACK_CONFIG_FAILED" << std::endl;
        return 2;
    }
    // Remote input stays off unless explicitly requested.
    remote.setRemoteInputEnabled(remoteInput);
    const auto present = [status, zh, remoteInput](const HyRemote::RemoteAccessStatus &actual) {
        const QStringList lines{
            label(zh, "服务状态：", "Service state: ") + stateLabel(actual.state, zh),
            label(zh, "实际监听：", "Actual listener: ") + listenerLabel(actual, zh),
            label(zh, "已连接查看器：", "Connected viewers: ") + QString::number(static_cast<qulonglong>(actual.connectedClientCount))
                + label(zh, "（仅数量，非身份或授权）", " (count only, not identity or authorization)"),
            label(zh, "远程输入请求：", "Remote input request: ") + (remoteInput ? label(zh, "显式启用", "Enabled explicitly") : label(zh, "仅查看（默认）", "View-only (default)")),
            label(zh, "错误：", "Error: ") + errorLabel(actual.lastError, zh)
        };
        const QString visible = lines.join(QLatin1Char('\n'));
        if (status->text() == visible)
            return;
        status->setText(visible);
        status->setStyleSheet(actual.lastError
            ? QStringLiteral("QLabel { background: #fbeff0; color: #6e2633; border: 1px solid #d9a9b1; border-radius: 5px; padding: 10px; }")
            : QStringLiteral("QLabel { background: #edf2f6; color: #1d3348; border: 1px solid #c2d0dc; border-radius: 5px; padding: 10px; }"));
        // The test transcript reads the actual label, not a parallel requested-state model.
        QString emitted = status->text();
        emitted.replace(QLatin1Char('\n'), QStringLiteral(" | "));
        std::cout << "HOST_STATUS " << emitted.toStdString() << std::endl;
    };
    present(remote.status());
    auto statusSubscription = remote.subscribeStatusChanged(present);
    if (!statusSubscription.isValid()) {
        std::cerr << "STATUS_SUBSCRIPTION_UNAVAILABLE" << std::endl;
        return 2;
    }
    const auto captureForTest = [&window, statusImage] {
        if (!statusImage.isEmpty())
            QTimer::singleShot(300, &window, [&window, statusImage] {
                std::cout << "STATUS_IMAGE " << (window.grab().save(statusImage, "PNG") ? "PASS" : "FAIL") << std::endl;
            });
    };
    if (!remote.start()) {
        present(remote.status());
        std::cerr << "START_FAILED " << errorLabel(remote.status().lastError, false).toStdString() << std::endl;
        // Remain locally visible so a user can read the safe error. A bounded
        // test still exits with failure and never advertises readiness.
        captureForTest();
        if (testSeconds > 0)
            QTimer::singleShot(testSeconds * 1000, &app, &QCoreApplication::quit);
        app.exec();
        statusSubscription.reset();
        return 2;
    }
    present(remote.status());
    captureForTest();

    std::cout << "APP_READY" << std::endl;
    std::cout << "PLATFORM_NAME=" << QGuiApplication::platformName().toStdString() << std::endl;
    if (remote.state() != HyRemote::RemoteAccessState::Running) {
        std::cerr << "unexpected state after start()" << std::endl;
        remote.stop();
        return 3;
    }
    std::cout << "HYREMOTE_START=Running" << std::endl;
    std::cout << "LISTEN_ADDRESS=" << remote.listenAddress().toString().toStdString() << std::endl;

    if (testSeconds > 0)
        QTimer::singleShot(testSeconds * 1000, &app, &QCoreApplication::quit);

    const int result = app.exec();

    remote.stop();
    present(remote.status());
    statusSubscription.reset();
    if (remote.state() != HyRemote::RemoteAccessState::Stopped)
        std::cerr << "unexpected state after stop()" << std::endl;
    std::cout << "HYREMOTE_STOP=Stopped" << std::endl;
    return result;
}
