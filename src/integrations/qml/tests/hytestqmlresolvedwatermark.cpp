// #99: actual QML frontend, Qt Widgets capture, Runtime watermark and standard RFB over LocalHost.
// Offscreen Qt is a protocol/pixel qualification, not a Windows interactive desktop test.
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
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
class PlainWidget : public QWidget {
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(), QColor(23, 42, 65));
    }
};
class EnvGuard {
public:
    explicit EnvGuard(const char *n) : name(n), old(qgetenv(n)), existed(qEnvironmentVariableIsSet(n)) {
        qunsetenv(n);
    }
    ~EnvGuard() { if (existed) qputenv(name, old); else qunsetenv(name); }
private:
    const char *name; QByteArray old; bool existed;
};
QVariantMap snapshot(QObject *o) { return o->property("resolvedWatermark").toMap(); }
bool writeFile(const QString &name, const QByteArray &data) {
    QFile f(name);
    return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(data) == data.size();
}
std::unique_ptr<QObject> make(QQmlEngine &engine, QWidget &widget, const QString &descriptor) {
    QQmlComponent component(&engine);
    component.setData(R"(
        import HyRemote 1.0
        RemoteAccess {
            listenAddress: "127.0.0.1"
            remoteInputEnabled: false
            property int resolvedNotifications: 0
            property bool reenterNextNotification: false
            property int notificationDepth: 0
            property int maxNotificationDepth: 0
            onResolvedWatermarkChanged: {
                notificationDepth++
                maxNotificationDepth = Math.max(maxNotificationDepth, notificationDepth)
                resolvedNotifications++
                if (reenterNextNotification) {
                    reenterNextNotification = false
                    watermarkFontPointSize = 18
                }
                notificationDepth--
            }
        }
    )", QUrl(QStringLiteral("inline:watermark.qml")));
    QElapsedTimer timer; timer.start();
    while (component.isLoading() && timer.elapsed() < 4000) {
        QCoreApplication::processEvents();
        QThread::msleep(5);
    }
    std::unique_ptr<QObject> o(component.create());
    if (!o) {
        for (const auto &error : component.errors())
            std::cerr << error.toString().toStdString() << "\n";
        return {};
    }
    CHECK(o->setProperty("target", QVariant::fromValue(static_cast<QObject *>(&widget))));
    CHECK(o->setProperty("securityConfigFile", descriptor));
    return o;
}
quint16 reservePort() {
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost, 0))
        return 0;
    return server.serverPort();
}
QByteArray readExact(QTcpSocket &s, qsizetype n) {
    QByteArray a;
    QElapsedTimer t; t.start();
    while (a.size() < n && t.elapsed() < 4000) {
        QCoreApplication::processEvents();
        if (!s.bytesAvailable())
            s.waitForReadyRead(10);
        a += s.read(n - a.size());
    }
    return a;
}
bool send(QTcpSocket &s, const QByteArray &data) {
    if (s.write(data) != data.size()) return false;
    s.flush();
    return s.bytesToWrite() == 0 || s.waitForBytesWritten(500);
}
quint16 u16(const QByteArray &v, int p) {
    return (quint16(quint8(v[p])) << 8) | quint8(v[p + 1]);
}
quint32 u32(const QByteArray &v, int p) {
    return (quint32(u16(v,p)) << 16) | u16(v,p+2);
}
void append16(QByteArray &a, quint16 v) { a.append(char(v >> 8)); a.append(char(v)); }
QByteArray rawFrame(quint16 port) {
    QTcpSocket s;
    s.connectToHost(QHostAddress::LocalHost, port);
    if (!s.waitForConnected(1500)) return {};
    const QByteArray v("RFB 003.008\n");
    if (readExact(s, 12) != v || !send(s,v)) return {};
    const auto count = readExact(s,1);
    if (count.size() != 1 || quint8(count[0]) < 1 || quint8(count[0]) > 16) return {};
    const auto types = readExact(s,quint8(count[0]));
    if (!types.contains(char(1)) || !send(s,QByteArray(1,char(1)))
        || readExact(s,4)!=QByteArray(4,char(0)) || !send(s,QByteArray(1,char(1)))) return {};
    const auto init=readExact(s,24);
    if (init.size()!=24 || quint8(init[4])!=32 || u32(init,20)>1024) return {};
    const quint16 width=u16(init,0), height=u16(init,2);
    if (width==0 || height==0 || width>1024 || height>1024
        || readExact(s,u32(init,20)).size()!=qsizetype(u32(init,20))) return {};
    // Only Raw, and the advertised server pixel format. Nonincremental full frame.
    if (!send(s,QByteArray("\x02\x00\x00\x01\x00\x00\x00\x00",8))) return {};
    QByteArray request("\x03\x00\x00\x00\x00\x00",6);
    append16(request,width); append16(request,height);
    if (!send(s,request)) return {};
    const auto hdr=readExact(s,4);
    if (hdr.size()!=4 || hdr[0]!=0 || u16(hdr,2)!=1) return {};
    const auto rect=readExact(s,12);
    if (rect.size()!=12 || u16(rect,0)!=0 || u16(rect,2)!=0
        || u16(rect,4)!=width || u16(rect,6)!=height || u32(rect,8)!=0) return {};
    const auto bytes=readExact(s,qsizetype(width)*height*4);
    if (bytes.size()!=qsizetype(width)*height*4) return {};
    return init.left(20)+bytes;
}
bool start(QObject *o, quint16 port) {
    if (!port || !o->setProperty("port",port) || !o->setProperty("enabled",true)) return false;
    QCoreApplication::processEvents();
    const auto map=snapshot(o);
    if (!o->property("enabled").toBool() || !map.value("effectiveKnown").toBool()) {
        std::cerr << "actual start error: " << o->property("errorString").toString().toStdString() << "\n";
        return false;
    }
    return o->property("effectiveListenAddress").toString()=="127.0.0.1";
}
void stop(QObject *o) {
    CHECK(o->setProperty("enabled",false));
    QCoreApplication::processEvents();
    CHECK(!snapshot(o).value("effectiveKnown").toBool() && !snapshot(o).contains("effectiveEnabled"));
}
}

int main(int argc,char **argv) {
    // All actual listeners are explicitly LocalHost; no input or external targets. The fixture
    // uses an actual painted offscreen QWidget, rather than substituting a capture/transport.
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc,argv);
    QTemporaryDir dir;
    if (!dir.isValid()) return 1;
    EnvGuard a("HYREMOTE_CONFIG_FILE"), b("HYREMOTE_STATE_DIR"), c("HYREMOTE_SECRET_FILE");
    QDir root(dir.path());
    CHECK(root.mkpath("a/state") && root.mkpath("b/state"));
    const QString da=root.filePath("a/host.conf"), db=root.filePath("b/host.conf");
    const QString wa=root.filePath("a/state/watermark.policy"), wb=root.filePath("b/state/watermark.policy");
    CHECK(writeFile(da,"# isolated test descriptor\n") && writeFile(db,"# isolated test descriptor\n"));
    // Isolate platform default lookup too (the descriptor is selected after QML construction).
    QCoreApplication::setOrganizationName(QStringLiteral("HyRemote-test"));
    QCoreApplication::setApplicationName(dir.path().section('/',-1));
    QQmlEngine engine; engine.addImportPath(QStringLiteral(HYREMOTE_QML_IMPORT_PATH));
    PlainWidget w1,w2;
    w1.resize(320,180); w2.resize(320,180);
    w1.show(); w2.show(); QCoreApplication::processEvents();
    const QImage localA=w1.grab().toImage(), localB=w2.grab().toImage();
    auto a1=make(engine,w1,da), b1=make(engine,w2,db);
    if (!a1 || !b1) return 1;
    const auto initial=snapshot(a1.get());
    CHECK(initial.value("valid").toBool() && !initial.value("configuredEnabled").toBool());
    CHECK(!initial.value("effectiveKnown").toBool() && !initial.contains("effectiveEnabled"));
    CHECK(!a1->setProperty("resolvedWatermark",QVariantMap{}));
    CHECK(a1->setProperty("watermarkText",QStringLiteral("ALPHA")));
    CHECK(a1->setProperty("watermarkPosition",QStringLiteral("top-left")));
    CHECK(a1->setProperty("watermarkColor",QStringLiteral("#FF0000")));
    CHECK(a1->setProperty("watermarkOpacity",1.0));
    CHECK(b1->setProperty("watermarkText",QStringLiteral("BETA")));
    CHECK(b1->setProperty("watermarkPosition",QStringLiteral("bottom-right")));
    CHECK(b1->setProperty("watermarkColor",QStringLiteral("#00FF00")));
    CHECK(b1->setProperty("watermarkOpacity",1.0));
    CHECK(snapshot(a1.get()).value("text").toString()=="ALPHA");
    CHECK(snapshot(b1.get()).value("text").toString()=="BETA");
    QCoreApplication::processEvents();
    const int before=a1->property("resolvedNotifications").toInt();
    CHECK(a1->setProperty("watermarkText",QStringLiteral("ALPHA")));
    QCoreApplication::processEvents();
    CHECK(a1->property("resolvedNotifications").toInt()==before);
    CHECK(a1->setProperty("watermarkOpacity",1.5));
    const auto rejected=snapshot(a1.get());
    CHECK(!rejected.value("valid").toBool() && !rejected.contains("configuredEnabled"));
    CHECK(!rejected.value("effectiveKnown").toBool() && !rejected.contains("effectiveEnabled"));
    CHECK(a1->property("watermarkOpacity").toDouble()==1.5);
    CHECK(a1->setProperty("watermarkOpacity",1.0));
    CHECK(snapshot(a1.get()).value("valid").toBool());
    QCoreApplication::processEvents();
    CHECK(a1->setProperty("reenterNextNotification",true));
    CHECK(a1->setProperty("watermarkFontPointSize",20));
    CHECK(a1->property("reenterNextNotification").toBool()); // no synchronous notification
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
    CHECK(snapshot(a1.get()).value("fontPointSize").toInt()==18);
    CHECK(a1->property("maxNotificationDepth").toInt()==1); // queued even from a handler
    const auto p1=reservePort();
    if (!start(a1.get(),p1)) return 1;
    const auto p2=reservePort();
    if (!start(b1.get(),p2)) return 1;
    CHECK(snapshot(a1.get()).value("effectiveEnabled").toBool());
    CHECK(snapshot(b1.get()).value("effectiveEnabled").toBool());
    const auto frameA=rawFrame(p1), frameB=rawFrame(p2);
    CHECK(!frameA.isEmpty() && !frameB.isEmpty() && frameA.left(20)==frameB.left(20)
          && frameA.mid(20)!=frameB.mid(20));
    CHECK(w1.grab().toImage()==localA && w2.grab().toImage()==localB);
    CHECK(a1->setProperty("watermarkText",QStringLiteral("REJECTED")));
    CHECK(a1->property("watermarkText").toString()=="ALPHA");
    CHECK(snapshot(a1.get()).value("text").toString()=="ALPHA");
    CHECK(a1->property("errorCode").toInt()!=0);
    stop(a1.get()); stop(b1.get()); a1.reset(); b1.reset();
    CHECK(QFile::exists(wa) && QFile::exists(wb));
    a1=make(engine,w1,da); b1=make(engine,w2,db);
    if (!a1 || !b1) return 1;
    CHECK(a1->property("watermarkText").toString().isEmpty());
    CHECK(snapshot(a1.get()).value("text").toString()=="ALPHA");
    CHECK(snapshot(b1.get()).value("text").toString()=="BETA");
    CHECK(a1->setProperty("securityConfigFile",db));
    CHECK(snapshot(a1.get()).value("text").toString()=="BETA");
    CHECK(a1->setProperty("securityConfigFile",da));
    CHECK(snapshot(a1.get()).value("text").toString()=="ALPHA");
    const auto p3=reservePort();
    if (!start(a1.get(),p3)) return 1;
    const auto restored=rawFrame(p3);
    CHECK(restored==frameA && !restored.isEmpty()); stop(a1.get());
    CHECK(a1->setProperty("watermarkText",QStringLiteral("CHANGED")));
    const auto p4=reservePort();
    if (!start(a1.get(),p4)) return 1;
    const auto changed=rawFrame(p4);
    CHECK(!changed.isEmpty() && changed.left(20)==frameA.left(20) && changed.mid(20)!=frameA.mid(20)); stop(a1.get());
    CHECK(a1->setProperty("watermarkText",QString()));
    const auto p5=reservePort();
    if (!start(a1.get(),p5)) return 1;
    const auto unmarked=rawFrame(p5);
    CHECK(snapshot(a1.get()).contains("effectiveEnabled") && !snapshot(a1.get()).value("effectiveEnabled").toBool());
    CHECK(!unmarked.isEmpty() && unmarked.left(20)==frameA.left(20)
          && unmarked.left(20)==changed.left(20) && unmarked.left(20)==frameB.left(20));
    CHECK(unmarked.mid(20)!=frameA.mid(20) && unmarked.mid(20)!=changed.mid(20)
          && unmarked.mid(20)!=frameB.mid(20));
    CHECK(w1.grab().toImage()==localA && w2.grab().toImage()==localB);
    stop(a1.get()); a1.reset();
    CHECK(!QFile::exists(wa) && QFile::exists(wb));
    const auto p6=reservePort();
    if (!start(b1.get(),p6)) return 1;
    CHECK(rawFrame(p6)==frameB); stop(b1.get()); b1.reset();
    CHECK(writeFile(wb,"not a watermark policy\n"));
    b1=make(engine,w2,db);
    if (!b1) return 1;
    const auto invalid=snapshot(b1.get());
    CHECK(!invalid.value("valid").toBool() && !invalid.contains("configuredEnabled"));
    CHECK(!invalid.value("effectiveKnown").toBool() && !invalid.contains("effectiveEnabled"));
    CHECK(b1->setProperty("port",reservePort()) && b1->setProperty("enabled",true));
    QCoreApplication::processEvents();
    CHECK(!b1->property("enabled").toBool() && b1->property("errorCode").toInt()!=0);
    CHECK(!snapshot(b1.get()).value("valid").toBool());
    b1.reset();
    QCoreApplication::processEvents();
    if (failures==0) std::cout << "QML_RESOLVED_WATERMARK_REAL_RFB_PASS dual isolated stores, actual raw pixels, recovery, change/clear, invalid fail-closed\n";
    return failures==0?0:1;
}
