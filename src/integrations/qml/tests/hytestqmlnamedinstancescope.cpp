// #106: public QML invocation, real shared Runtime scope, marker/store and LocalHost listener.
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QVariantMap>
#include <QWidget>
#include <iostream>
#include <memory>

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " #x "\n"; ++failures; } } while (false)
std::unique_ptr<QObject> make(QQmlEngine &engine, QWidget &target, const QString &descriptor = {})
{
    QQmlComponent c(&engine);
    c.setData(R"(
        import HyRemote 1.0
        RemoteAccess {
            enabled: false
            listenAddress: "127.0.0.1"
            remoteInputEnabled: false
            function selectScope(id, directory) { return setInstanceScope(id, directory) }
        }
    )", QUrl(QStringLiteral("inline:scope.qml")));
    QElapsedTimer timer; timer.start();
    while (c.isLoading() && timer.elapsed() < 4000) {
        QCoreApplication::processEvents();
        QThread::msleep(5);
    }
    std::unique_ptr<QObject> o(c.create());
    if (!o) {
        for (const auto &e : c.errors()) std::cerr << e.toString().toStdString() << "\n";
        return {};
    }
    CHECK(o->setProperty("target", QVariant::fromValue(static_cast<QObject *>(&target))));
    if (!descriptor.isEmpty()) CHECK(o->setProperty("securityConfigFile", descriptor));
    return o;
}
bool select(QObject &o, const QString &id, const QString &dir)
{
    QVariant result;
    const bool invoked = QMetaObject::invokeMethod(&o, "selectScope", Q_RETURN_ARG(QVariant, result),
        Q_ARG(QVariant, QVariant(id)), Q_ARG(QVariant, QVariant(dir)));
    CHECK(invoked);
    return invoked && result.toBool();
}
QVariantMap policy(QObject &o) { return o.property("resolvedWatermark").toMap(); }
QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
}
quint16 reservePort()
{
    QTcpServer server;
    return server.listen(QHostAddress::LocalHost, 0) ? server.serverPort() : 0;
}
bool start(QObject &o, quint16 port)
{
    CHECK(port != 0 && o.setProperty("port", port));
    CHECK(o.setProperty("enabled", true));
    QCoreApplication::processEvents();
    return o.property("enabled").toBool() && o.property("state").toInt() == 2
        && o.property("hasEffectiveEndpoint").toBool()
        && o.property("effectiveListenAddress").toString() == "127.0.0.1"
        && o.property("effectivePort").toInt() == port;
}
void stop(QObject &o)
{
    CHECK(o.setProperty("enabled", false));
    QCoreApplication::processEvents();
    CHECK(o.property("state").toInt() == 0 && !o.property("hasEffectiveEndpoint").toBool());
}
void refused(QObject &o, bool permanent = false)
{
    const auto p = reservePort();
    CHECK(!start(o, p));
    CHECK(!o.property("enabled").toBool() && !o.property("hasEffectiveEndpoint").toBool());
    CHECK(o.property("errorCode").toInt() == 1 && !o.property("errorString").toString().isEmpty());
    CHECK(o.property("recoverableError").toBool() == !permanent);
    CHECK(!policy(o).value("valid").toBool() && !policy(o).contains("effectiveEnabled"));
    QTcpServer probe;
    CHECK(probe.listen(QHostAddress::LocalHost, p)); // the refused start left no listener
}
bool greeting(quint16 port)
{
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, port);
    QElapsedTimer t; t.start();
    QByteArray bytes;
    while (bytes.size() < 12 && t.elapsed() < 4000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        bytes += socket.readAll();
        QThread::msleep(1);
    }
    socket.abort();
    return bytes == "RFB 003.008\n";
}
}

int main(int argc, char **argv)
{
#ifdef Q_OS_WIN
    qputenv("QT_QPA_PLATFORM", "windows");
#else
    qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    QApplication app(argc, argv);
    QTemporaryDir tmp;
    if (!tmp.isValid()) return 1;
    QDir root(tmp.path());
    CHECK(root.mkpath("a") && root.mkpath("b") && root.mkpath("c") && root.mkpath("late") && root.mkpath("legacy"));
    const auto aDir = root.filePath("a"), bDir = root.filePath("b"), cDir = root.filePath("c");
    const auto lateDir = root.filePath("late"), legacy = root.filePath("legacy");
    // An ambient legacy preference must not override an explicit named scope.
    qputenv("HYREMOTE_STATE_DIR", legacy.toUtf8());
    qunsetenv("HYREMOTE_CONFIG_FILE"); qunsetenv("HYREMOTE_SECRET_FILE");
    QQmlEngine engine; engine.addImportPath(QStringLiteral(HYREMOTE_QML_IMPORT_PATH));
    QWidget targetA, targetB; targetA.resize(120,64); targetB.resize(120,64);
    targetA.show(); targetB.show(); QCoreApplication::processEvents();
    auto a = make(engine,targetA), b = make(engine,targetB), conflict = make(engine,targetA), late = make(engine,targetA);
    if (!a || !b || !conflict || !late) return 1;
    CHECK(select(*a,"scope-a",aDir) && select(*b,"scope-b",bDir));
    CHECK(readFile(aDir+"/.hyremote-instance") == "scope-a");
    CHECK(readFile(bDir+"/.hyremote-instance") == "scope-b");
    CHECK(a->setProperty("watermarkText",QStringLiteral("A")));
    CHECK(b->setProperty("watermarkText",QStringLiteral("B")));
    CHECK(select(*a,"scope-a",aDir+"/.")); // canonical alias and idempotence after request
    CHECK(a->property("watermarkText").toString() == "A");
    CHECK(!select(*a,"scope-b",bDir));
    refused(*a);
    CHECK(select(*a,"scope-a",aDir));
    CHECK(!select(*conflict,"UPPER",cDir)); // invalid portable ID
    refused(*conflict);
    CHECK(!select(*conflict,"scope-c",root.filePath("missing")));
    refused(*conflict);
    CHECK(!QFile::exists(cDir+"/.hyremote-instance"));
    CHECK(!select(*conflict,"scope-a",cDir)); // duplicate ID, distinct directory
    refused(*conflict);
    CHECK(!select(*conflict,"scope-c",bDir)); // duplicate path, distinct ID
    refused(*conflict);
    CHECK(select(*conflict,"scope-c",cDir)); // recovery via valid initial scope
    CHECK(conflict->property("errorCode").toInt()==0);
    CHECK(late->setProperty("watermarkText",QStringLiteral("PRESERVE")));
    CHECK(!select(*late,"scope-late",lateDir));
    CHECK(late->property("watermarkText").toString()=="PRESERVE");
    CHECK(QMetaObject::invokeMethod(late.get(),"clearError"));
    CHECK(late->setProperty("port",5999)); // unrelated property cannot clear admission
    refused(*late,true);
    CHECK(!select(*late,"scope-late",lateDir));
    CHECK(!QFile::exists(lateDir+"/.hyremote-instance"));
    const auto ap=reservePort();
    CHECK(start(*a,ap));
    const auto bp=reservePort();
    CHECK(start(*b,bp));
    CHECK(policy(*a).value("text").toString()=="A" && policy(*b).value("text").toString()=="B");
    CHECK(greeting(ap) && greeting(bp));
    CHECK(!select(*a,"scope-b",bDir)); // live request does not change the active run
    CHECK(a->property("enabled").toBool() && policy(*a).value("text").toString()=="A");
    stop(*a); stop(*b);
    refused(*a);
    CHECK(select(*a,"scope-a",aDir));
    const auto pa=readFile(aDir+"/watermark.policy"), pb=readFile(bDir+"/watermark.policy");
    CHECK(!pa.isEmpty() && !pb.isEmpty() && pa!=pb);
    CHECK(!QFile::exists(legacy+"/watermark.policy"));
    a.reset(); b.reset();
    a=make(engine,targetA); b=make(engine,targetB);
    if (!a || !b) return 1;
    CHECK(select(*a,"scope-a",aDir) && select(*b,"scope-b",bDir));
    CHECK(policy(*a).value("text").toString()=="A" && policy(*b).value("text").toString()=="B");
    CHECK(a->property("watermarkText").toString().isEmpty() && b->property("watermarkText").toString().isEmpty());
    CHECK(readFile(aDir+"/watermark.policy")==pa && readFile(bDir+"/watermark.policy")==pb);
    auto old=make(engine,targetA);
    if (!old) return 1;
    CHECK(start(*old,reservePort())); // old QML with no scope selection remains usable
    stop(*old);
    CHECK(!select(*old,"scope-late",lateDir)); // first selection after start is rejected
    refused(*old,true);
    std::cout << "QML_NAMED_SCOPE " << (failures ? "FAIL" : "PASS")
              << " two named stores, canonical retry, ID/path conflict, late request, real LocalHost RFB, restore, legacy\n";
    return failures ? 1 : 0;
}
