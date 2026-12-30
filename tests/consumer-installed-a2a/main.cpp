// Public-header consumer of the actual installed A2a SDK. A real software
// Quick window deliberately exercises the public fallback, NOT native GL.
#include <HyRemote/RemoteAccess.h>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QQuickPaintedItem>
#include <QPainter>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QtEndian>
#include <cstdio>
class SolidItem : public QQuickPaintedItem {
public:
    using QQuickPaintedItem::QQuickPaintedItem;
    void paint(QPainter *p) override { p->fillRect(boundingRect(), QColor(32, 96, 160)); }
};
static QByteArray readExactly(QTcpSocket &s, qsizetype n)
{
    QByteArray b;
    QElapsedTimer t; t.start();
    while (b.size() < n && t.elapsed() < 5000) {
        QCoreApplication::processEvents();
        b += s.read(n - b.size());
        if (s.state() == QAbstractSocket::UnconnectedState && b.size() != n) break;
        QThread::msleep(1);
    }
    return b;
}
static void be16(QByteArray &b, quint16 n)
{
    char bytes[2]; qToBigEndian(n, bytes); b.append(bytes, 2);
}
int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    QQuickWindow window; window.resize(64, 48);
    SolidItem solid(window.contentItem()); solid.setSize(QSizeF(64, 48));
    window.show();
    QTcpServer lease; if (!lease.listen(QHostAddress::LocalHost, 0)) return 2;
    auto port = lease.serverPort(); lease.close();
    HyRemote::RemoteAccess remote(&window);
    if (!remote.setListenAddress(QHostAddress::LocalHost) || !remote.setPort(port) ||
        !remote.setRemoteInputEnabled(false) || !remote.start() ||
        remote.state() != HyRemote::RemoteAccessState::Running) return 3;
    QTcpSocket socket; socket.connectToHost(QHostAddress::LocalHost, port);
    if (readExactly(socket, 12) != "RFB 003.008\n") return 4;
    socket.write("RFB 003.008\n", 12);
    const QByteArray count = readExactly(socket, 1);
    if (count.size() != 1 || count[0] <= 0) return 5;
    const QByteArray types = readExactly(socket, static_cast<unsigned char>(count[0]));
    if (!types.contains(char(1))) return 6;
    socket.write("\1", 1);
    if (readExactly(socket, 4) != QByteArray(4, '\0')) return 7;
    socket.write("\1", 1);
    const auto hdr = readExactly(socket, 24);
    if (hdr.size() != 24) return 8;
    const auto w = qFromBigEndian<quint16>(hdr.constData());
    const auto h = qFromBigEndian<quint16>(hdr.constData()+2);
    const auto nameLen = qFromBigEndian<quint32>(hdr.constData()+20);
    if (w != 64 || h != 48 || nameLen > 4096 ||
        readExactly(socket, nameLen).size() != nameLen) return 9;
    // Request the protocol's canonical little-endian true-colour 32bpp raw encoding.
    QByteArray format(20, '\0');
    format[4]=32; format[5]=24; format[7]=1;
    format[9]=format[11]=format[13]=char(255); format[14]=16; format[15]=8;
    socket.write(format);
    QByteArray enc(8,'\0'); enc[0]=2; enc[3]=1; socket.write(enc);
    QByteArray req; req.append(char(3)); req.append(char(0)); be16(req, 0); be16(req, 0); be16(req,w); be16(req,h);
    socket.write(req);
    const auto frame = readExactly(socket, 4);
    if (frame.size()!=4 || frame[0]!=0) return 10;
    const auto rc = qFromBigEndian<quint16>(frame.constData()+2);
    int pixels=0;
    QByteArray seen(int(w)*int(h), '\0');
    for (quint16 i=0; i<rc; ++i) {
        const auto r = readExactly(socket,12);
        if (r.size()!=12 || qFromBigEndian<qint32>(r.constData()+8)!=0) return 11;
        const auto x=qFromBigEndian<quint16>(r.constData()), y=qFromBigEndian<quint16>(r.constData()+2);
        const auto rw=qFromBigEndian<quint16>(r.constData()+4), rh=qFromBigEndian<quint16>(r.constData()+6);
        if (!rw || !rh || x+rw>w || y+rh>h) return 12;
        const auto raw=readExactly(socket, qsizetype(rw)*rh*4);
        if (raw.size()!=qsizetype(rw)*rh*4) return 13;
        for(int yy=0; yy<rh; ++yy) for(int xx=0; xx<rw; ++xx) {
            int out=(y+yy)*w+x+xx, in=(yy*rw+xx)*4;
            if(seen.at(out) || static_cast<unsigned char>(raw[in])!=160 ||
               static_cast<unsigned char>(raw[in+1])!=96 ||
               static_cast<unsigned char>(raw[in+2])!=32) return 14;
            seen[out]=1; ++pixels;
        }
    }
    socket.abort(); remote.stop();
    if (pixels!=w*h || remote.state()!=HyRemote::RemoteAccessState::Stopped) return 15;
    std::printf("A2A_INSTALLED_PUBLIC_FALLBACK_PASS Qt=%s platform=%s pixels=%d LocalHost-only RFB; Stopped\n",
                qVersion(),qPrintable(QGuiApplication::platformName()),pixels);
    return 0;
}
