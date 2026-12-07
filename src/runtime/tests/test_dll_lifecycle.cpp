#include "../../integrations/qpa/tests/rfb_test_client.hpp"

#include <QGuiApplication>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QThread>
#include <QQuickWindow>
#include <QTcpServer>
#include <QTimer>

#include <windows.h>
#include <atomic>
#include <iostream>
#include <thread>

namespace {
using HyRemote::Qpa::Test::RfbTestClient;
using HyRemote::Qpa::Test::pumpEvents;

std::atomic<unsigned> nativeFrames{0};
std::atomic<unsigned> publicFrames{0};
QtMessageHandler previousMessageHandler = nullptr;

void countNativeFrames(QtMsgType type, const QMessageLogContext &context,
                       const QString &message)
{
    if (message == QStringLiteral("HYREMOTE_QUICK_ACCEPTED_FRAME=NATIVE"))
        ++nativeFrames;
    else if (message == QStringLiteral("HYREMOTE_QUICK_ACCEPTED_FRAME=PUBLIC"))
        ++publicFrames;
    if (previousMessageHandler)
        previousMessageHandler(type, context, message);
}

bool runCycle(const wchar_t *dllPath, QQuickWindow &window, const QColor &expected,
              bool d3d11, bool foreignStop)
{
    if (GetModuleHandleW(L"HyRemoteRemoteAccess.dll"))
        return false;
    std::cerr << "SDK_DLL_STAGE=LOAD" << std::endl;
    const HMODULE runtime = LoadLibraryExW(dllPath, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!runtime)
        return false;

    const auto start = reinterpret_cast<void *(*)(QObject *, quint16)>(
        GetProcAddress(runtime, "hyremote_test_start"));
    const auto stop = reinterpret_cast<bool (*)(void *)>(
        GetProcAddress(runtime, "hyremote_test_stop"));
    const auto resources = reinterpret_cast<int (*)()>(
        GetProcAddress(runtime, "hyremote_test_gl_resources"));
    if (!start || !stop || !resources || resources() != 0)
        return false;

    QTcpServer reservation;
    if (!reservation.listen(QHostAddress::LocalHost))
        return false;
    const quint16 port = reservation.serverPort();
    reservation.close();
    window.setColor(expected);
    window.update();
    std::cerr << "SDK_DLL_STAGE=START" << std::endl;
    void *instance = start(&window, port);
    if (!instance)
        return false;

    QTimer frames;
    QObject::connect(&frames, &QTimer::timeout, &window, [&window] { window.update(); });
    frames.start(16);
    RfbTestClient viewer(port);
    bool sampled = false;
    const auto initialNativeFrames = nativeFrames.load();
    const auto initialPublicFrames = publicFrames.load();
    std::cerr << "SDK_DLL_STAGE=SAMPLE" << std::endl;
    if (viewer.connectAndHandshake()) {
        for (int i = 0; i < 6 && viewer.requestFramebuffer(1500); ++i) {
            const auto &image = viewer.image();
            if (!image.isNull() && image.pixelColor(image.rect().center()) == expected
                && nativeFrames.load() > initialNativeFrames
                && (d3d11 || resources() == 1)) {
                sampled = true;
                break;
            }
        }
    }
    frames.stop();
    std::cerr << "SDK_DLL_STAGE=STOP sampled=" << sampled << std::endl;
    bool stopped = false;
    bool drained = false;
    bool unloaded = false;
    auto stopAndUnload = [&] {
        stopped = stop(instance);
        std::cerr << "SDK_DLL_STAGE=STOPPED result=" << stopped
                  << " foreign=" << foreignStop << std::endl;
        drained = d3d11 || resources() == 2;
        // No extra GUI drain between stop() and unload. In the foreign
        // cycle the host GUI remains active while the caller unloads.
        std::cerr << "SDK_DLL_STAGE=UNLOAD drained=" << drained << std::endl;
        unloaded = FreeLibrary(runtime) && !GetModuleHandleW(L"HyRemoteRemoteAccess.dll");
    };
    if (foreignStop) {
        std::atomic<bool> done{false};
        std::thread caller([&] {
            stopAndUnload();
            done.store(true, std::memory_order_release);
        });
        while (!done.load(std::memory_order_acquire))
            pumpEvents(5);
        caller.join();
    } else {
        stopAndUnload();
    }
    std::cerr << "SDK_DLL_STAGE=POST_UNLOAD_RENDER unmapped=" << unloaded << std::endl;
    window.update();
    pumpEvents(250);
    std::cerr << "SDK_DLL sampled=" << sampled << " stopped=" << stopped
              << " gl_resources_drained=" << (d3d11 ? -1 : int(drained))
              << " module_unmapped=" << unloaded
              << " viewer_disconnected=" << !viewer.connected() << '\n';
    return sampled && stopped && drained && unloaded && !viewer.connected()
        && publicFrames.load() == initialPublicFrames;
}
} // namespace

int main(int argc, char **argv)
{
    qputenv("QSG_INFO", "1");
    const bool d3d11 = qEnvironmentVariable("QSG_RHI_BACKEND") == QStringLiteral("d3d11");
    QGuiApplication app(argc, argv);
    if (argc != 2)
        return 1;
    const auto path = QString::fromLocal8Bit(argv[1]).toStdWString();
    previousMessageHandler = qInstallMessageHandler(countNativeFrames);
    qputenv("HYREMOTE_QUICK_ACCEPTED_FRAME_PROOF", "1");
    QQuickWindow::setGraphicsApi(d3d11 ? QSGRendererInterface::Direct3D11
                                       : QSGRendererInterface::OpenGL);
    {
        std::atomic<bool> contextObserved{false};
        std::atomic<bool> contextQualified{false};
        QQuickWindow window;
        window.resize(320, 200);
        const auto observation = QObject::connect(
            &window, &QQuickWindow::beforeRendering, &window, [&] {
                if (d3d11 || contextObserved.load())
                    return;
                auto *context = QOpenGLContext::currentContext();
                if (!context)
                    return;
                const auto format = context->format();
                const bool syncCore = context->isOpenGLES()
                    ? format.majorVersion() >= 3
                    : format.majorVersion() > 3
                        || (format.majorVersion() == 3 && format.minorVersion() >= 2);
                const bool syncExtension = !context->isOpenGLES()
                    && context->hasExtension(QByteArrayLiteral("GL_ARB_sync"));
                const bool entryPoints = context->getProcAddress("glMapBufferRange")
                    && context->getProcAddress("glUnmapBuffer")
                    && context->getProcAddress("glFenceSync")
                    && context->getProcAddress("glClientWaitSync")
                    && context->getProcAddress("glDeleteSync");
                const bool qualified = format.majorVersion() >= 3
                    && (syncCore || syncExtension) && entryPoints;
                std::cerr << "SDK_GL_CAPS sync_core=" << syncCore
                          << " arb_sync=" << syncExtension
                          << " entry_points=" << entryPoints << std::endl;
                auto *gl = context->functions();
                const auto *vendor = gl->glGetString(GL_VENDOR);
                const auto *renderer = gl->glGetString(GL_RENDERER);
                std::cerr << "SDK_GL_CONTEXT=" << format.majorVersion() << '.'
                          << format.minorVersion() << " GLES=" << context->isOpenGLES()
                          << " GUI_THREAD=" << (QThread::currentThread() == app.thread())
                          << " VENDOR=" << (vendor ? reinterpret_cast<const char *>(vendor) : "unknown")
                          << " RENDERER=" << (renderer ? reinterpret_cast<const char *>(renderer) : "unknown")
                          << std::endl;
                contextQualified.store(qualified);
                contextObserved.store(true);
            }, Qt::DirectConnection);
        window.show();
        pumpEvents(250);
        QObject::disconnect(observation);
        const auto actualApi = window.rendererInterface()->graphicsApi();
        const bool ready = window.isExposed() && window.isSceneGraphInitialized()
            && actualApi == (d3d11 ? QSGRendererInterface::Direct3D11
                                  : QSGRendererInterface::OpenGL)
            && (d3d11 || (contextObserved.load() && contextQualified.load()));
        std::cerr << "SDK_ENV exposed=" << window.isExposed()
                  << " scenegraph=" << window.isSceneGraphInitialized()
                  << " api=" << int(actualApi)
                  << " gl_context_observed=" << contextObserved.load()
                  << " gl_pbo_capability_qualified=" << contextQualified.load()
                  << " ready=" << ready << std::endl;
        if (!ready)
            return 3;
        if (!runCycle(path.c_str(), window, QColor(215, 36, 57), d3d11, false)
            || !runCycle(path.c_str(), window, QColor(37, 212, 66), d3d11, true))
            return 2;
    }
    pumpEvents(100);
    qInstallMessageHandler(previousMessageHandler);
    std::cerr << "SDK_DLL_TWO_CYCLES=PASS" << std::endl;
    return 0;
}
