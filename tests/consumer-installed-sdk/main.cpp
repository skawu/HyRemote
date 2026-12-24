#include <HyRemote/RemoteAccess.h>

#include <QObject>
#include <QCoreApplication>
#include <QEvent>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QObject target;
    HyRemote::RemoteAccess remote(&target);

    if (remote.target() != &target)
        return 1;
    if (remote.state() != HyRemote::RemoteAccessState::Stopped)
        return 2;
    if (remote.listenAddress() != QHostAddress(QHostAddress::AnyIPv4))
        return 3;
    if (remote.port() != 5921)
        return 4;
    if (remote.remoteInputEnabled())
        return 5;

    int observed = 0;
    auto subscription = remote.subscribeStatusChanged([&](const HyRemote::RemoteAccessStatus &status) {
        if (status.state == HyRemote::RemoteAccessState::Stopped
            && !status.effectiveListenAddress && !status.effectivePort
            && status.connectedClientCount == 0 && !status.lastError)
            ++observed;
    });
    if (!subscription.isValid() || remote.status().effectivePort)
        return 6;
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    if (observed != 1)
        return 7;
    subscription.reset();
    if (subscription.isValid())
        return 8;

    // Deliberately do not call start(): this fixture verifies that a completely external project
    // can discover/link/run the installed public facade and that construction remains side-effect
    // free. End-to-end network operation belongs to #6/#28/#27/#30.
    return 0;
}
