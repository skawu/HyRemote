// #99: actual QML frontend, Qt Widgets capture, Runtime watermark and standard RFB over LocalHost.
// Native Qt on Windows provides the actual system font backend; Linux uses offscreen.
// This qualifies real protocol/pixels, not human interactive desktop use.
#include <QApplication>
#include <QBitArray>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontInfo>
#include <QFontMetricsF>
#include <QLibraryInfo>
#include <QtMath>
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

#include <algorithm>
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
bool fontPreflight(const QString &expectedPlatform) {
    const auto actual=QGuiApplication::platformName();
    const QStringList families=QFontDatabase::families();
    QFont font;
    // Same preference order as the Runtime's watermark policy. This test-only
    // preflight never changes the font database, installs fonts, or masks a missing glyph.
    font.setFamilies({QStringLiteral("Microsoft YaHei UI"), QStringLiteral("Microsoft YaHei"),
                      QStringLiteral("Segoe UI"), QStringLiteral("Noto Sans CJK SC"),
                      QStringLiteral("Noto Sans SC"), QStringLiteral("DejaVu Sans"),
                      QStringLiteral("sans-serif")});
    font.setPixelSize(24); font.setBold(true);
    const QFontMetricsF metrics(font);
    bool glyphs=!families.isEmpty();
    for (const QChar ch : QStringLiteral("ALPHBETCNGD"))
        glyphs = glyphs && metrics.inFontUcs4(ch.unicode());
    const auto bundledFonts=QLibraryInfo::path(QLibraryInfo::LibrariesPath)+QStringLiteral("/fonts");
    std::cout << "WATERMARK_FONT_QUALIFICATION platform=" << actual.toStdString()
              << " qt=" << qVersion() << " families=" << families.size()
              << " selected=" << QFontInfo(font).family().toStdString()
              << " qt_fontdir_exists=" << QFileInfo(bundledFonts).isDir()
              << " fontdir_env_set=" << qEnvironmentVariableIsSet("QT_QPA_FONTDIR")
              << " fixture_glyphs_available=" << glyphs << "\n";
    if (actual!=expectedPlatform || !glyphs) {
        std::cerr << "WATERMARK_FONT_NOT_QUALIFIED: actual platform or fixture glyph precondition failed\n";
        return false;
    }
    return true;
}
void reportRuntime(QObject *o, const char *phase, bool awaitDisconnectNotification) {
    if (awaitDisconnectNotification) {
        QElapsedTimer elapsed; elapsed.start();
        while (elapsed.elapsed()<200 && o->property("state").toInt()!=4) {
            QCoreApplication::processEvents(QEventLoop::AllEvents,5);
            QThread::msleep(1);
        }
    }
    const auto m=snapshot(o);
    // This fixture uses only synthetic policies and LocalHost. Report the precise
    // bounded Runtime error, not diagnosticReport() paths or a watermark's text.
    QString error=o->property("errorString").toString().left(320);
    error.replace(QDir::tempPath(),QStringLiteral("<temp>"));
    error.replace(QLatin1Char('\n'),QLatin1Char(' '));
    error.replace(QLatin1Char('\r'),QLatin1Char(' '));
    std::cerr << "WATERMARK_RUNTIME phase=" << phase
              << " state=" << o->property("state").toInt()
              << " clients=" << o->property("connectedClientCount").toULongLong()
              << " errorCode=" << o->property("errorCode").toInt()
              << " recoverable=" << o->property("recoverableError").toBool()
              << " valid=" << m.value("valid").toBool()
              << " effectiveKnown=" << m.value("effectiveKnown").toBool()
              << " effectiveEnabledPresent=" << m.contains("effectiveEnabled")
              << " effectiveEnabled=" << (m.contains("effectiveEnabled")
                    ? (m.value("effectiveEnabled").toBool() ? "true" : "false") : "unknown")
              << " error=" << error.toStdString() << "\n";
}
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
// A real Qt socket and the QWidget capture are both event-driven. Do not use
// waitForReadyRead/waitForBytesWritten on this GUI thread (especially on Windows),
// and do not mistake one TCP segment for a complete RFB message.
QByteArray readExact(QTcpSocket &s, qsizetype n) {
    QByteArray a;
    QElapsedTimer t; t.start();
    while (a.size() < n && t.elapsed() < 4000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        if (s.bytesAvailable())
            a += s.read(n - a.size());
        else if (s.state() == QAbstractSocket::UnconnectedState)
            break;
        else
            QThread::msleep(1);
    }
    return a;
}
bool send(QTcpSocket &s, const QByteArray &data) {
    if (s.write(data) != data.size()) return false;
    s.flush();
    QElapsedTimer t; t.start();
    while (s.bytesToWrite() && s.state() == QAbstractSocket::ConnectedState && t.elapsed() < 500) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QThread::msleep(1);
    }
    return s.state() == QAbstractSocket::ConnectedState && s.bytesToWrite() == 0;
}
quint16 u16(const QByteArray &v, int p) {
    return (quint16(quint8(v[p])) << 8) | quint8(v[p + 1]);
}
quint32 u32(const QByteArray &v, int p) {
    return (quint32(u16(v,p)) << 16) | u16(v,p+2);
}
void append16(QByteArray &a, quint16 v) { a.append(char(v >> 8)); a.append(char(v)); }
QByteArray rawFrame(quint16 port, QObject *access, const QWidget &widget, const char *phase) {
    QTcpSocket s;
    const auto fail=[&](const char *stage, qsizetype received=0, qsizetype expected=0) {
        std::cerr << "RFB Raw phase=" << phase << " stage=" << stage << " bytes=" << received << "/" << expected
                  << " socketState=" << int(s.state()) << " socketError=" << int(s.error()) << "\n";
        reportRuntime(access,phase,true);
        return QByteArray{};
    };
    s.connectToHost(QHostAddress::LocalHost, port);
    QElapsedTimer connectTimer; connectTimer.start();
    while (s.state()!=QAbstractSocket::ConnectedState
           && s.state()!=QAbstractSocket::UnconnectedState && connectTimer.elapsed()<1500) {
        QCoreApplication::processEvents(QEventLoop::AllEvents,5);
        QThread::msleep(1);
    }
    if (s.state()!=QAbstractSocket::ConnectedState) return fail("connect");
    const QByteArray v("RFB 003.008\n");
    const auto protocol=readExact(s,12);
    if (protocol!=v || !send(s,v)) return fail("protocol",protocol.size(),12);
    const auto count=readExact(s,1);
    if (count.size()!=1 || quint8(count[0])<1 || quint8(count[0])>16)
        return fail("security-count",count.size(),1);
    const auto types=readExact(s,quint8(count[0]));
    if (types.size()!=quint8(count[0]) || !types.contains(char(1)) || !send(s,QByteArray(1,char(1))))
        return fail("security-type",types.size(),quint8(count[0]));
    const auto auth=readExact(s,4);
    if (auth!=QByteArray(4,char(0)) || !send(s,QByteArray(1,char(1))))
        return fail("security-result/client-init",auth.size(),4);
    const auto init=readExact(s,24);
    if (init.size()!=24 || quint8(init[4])!=32 || u32(init,20)>1024)
        return fail("server-init",init.size(),24);
    const quint16 width=u16(init,0), height=u16(init,2);
    const qreal dpr=widget.devicePixelRatioF();
    std::cout << "RFB_SERVER_INIT phase=" << phase << " geometry=" << width << "x" << height
              << " widget_logical=" << widget.width() << "x" << widget.height()
              << " dpr=" << dpr << " qRound=" << qRound(widget.width()*dpr) << "x" << qRound(widget.height()*dpr)
              << " qCeil=" << qCeil(widget.width()*dpr) << "x" << qCeil(widget.height()*dpr)
              << " pixel_format=" << init.mid(4,16).toHex().constData() << "\n";
    if (!width || !height || width>1024 || height>1024) return fail("geometry");
    const auto name=readExact(s,u32(init,20));
    if (name.size()!=qsizetype(u32(init,20))) return fail("server-name",name.size(),u32(init,20));
    // Only Raw, and the advertised server pixel format. Nonincremental full frame.
    if (!send(s,QByteArray("\x02\x00\x00\x01\x00\x00\x00\x00",8))) return fail("encodings");
    QByteArray request("\x03\x00\x00\x00\x00\x00",6);
    append16(request,width); append16(request,height);
    if (!send(s,request)) return fail("full-request");
    const auto hdr=readExact(s,4);
    if (hdr.size()!=4 || hdr[0]!=0) return fail("frame-header",hdr.size(),4);
    const quint16 rectCount=u16(hdr,2);
    if (!rectCount || rectCount>4096) return fail("rectangle-count");
    // RFB allows one update to comprise multiple Raw rectangles. Reassemble
    // every pixel and insist on complete coverage; reject bad bounds/encoding
    // or truncated input, not just a different transport packetisation.
    const qsizetype pixelCount=qsizetype(width)*height;
    QByteArray pixels(pixelCount*4,char(0));
    QBitArray covered(pixelCount,false);
    qsizetype missing=pixelCount;
    for (quint16 index=0; index<rectCount; ++index) {
        const auto rect=readExact(s,12);
        if (rect.size()!=12) return fail("rectangle-header",rect.size(),12);
        const quint16 x=u16(rect,0), y=u16(rect,2), w=u16(rect,4), h=u16(rect,6);
        if (!w || !h || quint32(x)+w>width || quint32(y)+h>height || u32(rect,8)!=0)
            return fail("rectangle-geometry-or-encoding");
        const qsizetype expected=qsizetype(w)*h*4;
        const auto bytes=readExact(s,expected);
        if (bytes.size()!=expected) return fail("rectangle-pixels",bytes.size(),expected);
        for (quint16 row=0;row<h;++row) {
            const qsizetype at=qsizetype(y+row)*width+x;
            const auto *incoming=bytes.constData()+qsizetype(row)*w*4;
            std::copy_n(incoming,qsizetype(w)*4,pixels.data()+at*4);
            for (quint16 column=0;column<w;++column) {
                if (covered.testBit(at+column))
                    return fail("overlapping-full-rectangle");
                covered.setBit(at+column);
                --missing;
            }
        }
    }
    if (missing) return fail("incomplete-full-coverage",pixelCount-missing,pixelCount);
    return init.left(20)+pixels;
}
bool start(QObject *o, quint16 port) {
    if (!port || !o->setProperty("port",port) || !o->setProperty("enabled",true)) return false;
    QCoreApplication::processEvents();
    const auto map=snapshot(o);
    if (!o->property("enabled").toBool() || !map.value("effectiveKnown").toBool()) {
        reportRuntime(o,"start",false);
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
    // All actual listeners are explicitly LocalHost; no input or external targets.
    // Windows uses the native font backend, like the existing watermark compositor
    // tests. The offscreen probe is diagnostics only and is NOT a registered test.
    const bool offscreenProbe=argc==2 && QByteArray(argv[1])=="--font-preflight-offscreen";
#ifdef Q_OS_WIN
    const QByteArray platform=offscreenProbe ? "offscreen" : "windows";
#else
    const QByteArray platform="offscreen";
#endif
    qputenv("QT_QPA_PLATFORM",platform);
    QApplication app(argc,argv);
    const bool fontQualified=fontPreflight(QString::fromLatin1(platform));
    if (offscreenProbe) return fontQualified ? 0 : 3;
    if (!fontQualified) return 3;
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
    const auto frameA=rawFrame(p1,a1.get(),w1,"A-marked"), frameB=rawFrame(p2,b1.get(),w2,"B-marked");
    CHECK(!frameA.isEmpty() && !frameB.isEmpty() && frameA.left(20)==frameB.left(20)
          && frameA.mid(20)!=frameB.mid(20));
    if (frameA.isEmpty() || frameB.isEmpty()) return 1;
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
    const auto restored=rawFrame(p3,a1.get(),w1,"A-restored");
    CHECK(restored==frameA && !restored.isEmpty()); stop(a1.get());
    CHECK(a1->setProperty("watermarkText",QStringLiteral("CHANGED")));
    const auto p4=reservePort();
    if (!start(a1.get(),p4)) return 1;
    const auto changed=rawFrame(p4,a1.get(),w1,"A-changed");
    CHECK(!changed.isEmpty() && changed.left(20)==frameA.left(20) && changed.mid(20)!=frameA.mid(20)); stop(a1.get());
    CHECK(a1->setProperty("watermarkText",QString()));
    const auto p5=reservePort();
    if (!start(a1.get(),p5)) return 1;
    const auto unmarked=rawFrame(p5,a1.get(),w1,"A-disabled");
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
    CHECK(rawFrame(p6,b1.get(),w2,"B-restored")==frameB); stop(b1.get()); b1.reset();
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
