#pragma once

#include <QCoreApplication>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QThread>

#if defined(HYREMOTE_HAS_QUICK_ADAPTER) && QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
#include <QtCore/private/qcoreapplication_p.h>
#endif

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>

namespace HyRemote::detail {

// One run's GUI-thread receiver plus the Qt quit hook that retires it.
//
// Qt 6.8.3 releases a QObject's pending metacalls (and their blocking
// waiters) inside ~QObject, and forbids deleting another thread's object, so
// a run receiver must always die on its own thread and never inside its own
// metacall. A foreign stop() cannot perform that deletion itself, so this
// class parks one blocking signal from a short-lived sender on a separate
// dispatch QObject owned by the run. QCoreApplication::exit() stops ordinary
// posted-event processing once exec() returns, and an already posted blocking
// metacall is not cancelled by destroying some other business receiver, so
// the aboutToQuit hook installed here retires that dispatch QObject too:
// deleting it cancels a stop that has not been delivered yet and wakes its
// caller in the terminal state instead of leaving an event for an application
// that no longer dispatches. Only DeferredDelete runs after exec() returns,
// which is why a plain blocking hop is not a valid quit protocol.
class GuiRunReceiver
{
public:
    GuiRunReceiver() = default;
    GuiRunReceiver(const GuiRunReceiver &) = delete;
    GuiRunReceiver &operator=(const GuiRunReceiver &) = delete;
    ~GuiRunReceiver() { request(); }

    // Starts one run: creates its receiver on the calling thread and moves it
    // to `receiverThread`. `retire` runs at most once, on that thread, before
    // the receiver is destroyed; it closes admission and may wait for
    // callbacks the owner already admitted. Only a receiver living on the
    // application thread can be retired by Qt's quit path; another thread
    // keeps the previous same-thread-only deletion.
    bool begin(QThread *receiverThread, std::function<void()> retire) noexcept
    {
        const auto state = m_state;
        std::lock_guard<std::mutex> lock(state->mutex);
        if (!state->retired || state->foreignStopInFlight)
            return false;

        QCoreApplication *app = QCoreApplication::instance();
        QThread *current = QThread::currentThread();
        QThread *thread = receiverThread ? receiverThread : current;
        const bool hooked = app && thread == app->thread();
#if defined(HYREMOTE_HAS_QUICK_ADAPTER) && QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        // The Quick runtime already uses the matching Qt private kit. Only
        // the application thread may read its non-atomic exec state. On that
        // thread, Qt 6.8 distinguishes pre-exec from a completed application
        // loop even when this module missed aboutToQuit.
        if (hooked && current == thread) {
            const auto *appState =
                static_cast<const QCoreApplicationPrivate *>(QObjectPrivate::get(app));
            if (appState->aboutToQuitEmitted && !appState->in_exec)
                return false;
        }
#endif
        auto &application = applicationQuitState();
        std::unique_lock<std::mutex> applicationLock(application.mutex, std::defer_lock);
        if (hooked) {
            applicationLock.lock();
            if (application.app != app) {
                application.app = app;
                application.quitObserved = false;
            }
            if (application.quitObserved)
                return false;
        }
        std::shared_ptr<const std::function<void()>> body;
        std::unique_ptr<QObject> dispatcher;
        std::unique_ptr<QObject> receiver;
        QMetaObject::Connection hook;
        try {
            body = std::make_shared<const std::function<void()>>(std::move(retire));
            receiver = std::make_unique<QObject>();
            if (hooked) {
                dispatcher.reset(QObject::staticMetaObject.newInstance());
                if (!dispatcher)
                    return false;
                hook = QObject::connect(
                    app, &QCoreApplication::aboutToQuit, app,
                    [state, app] {
                        auto &application = applicationQuitState();
                        {
                            std::lock_guard<std::mutex> quitLock(application.mutex);
                            if (application.app == app)
                                application.quitObserved = true;
                        }
                        retireOnGuiThread(state, false);
                    },
                    Qt::DirectConnection);
                if (!hook)
                    return false;
            }
        } catch (...) {
            return false;
        }

        // The quit callback takes the same mutex, so it cannot observe a
        // partially published run after the connection has been installed.
        if (dispatcher && current != thread)
            dispatcher->moveToThread(thread);
        if (current != thread)
            receiver->moveToThread(thread);
        state->retire = std::move(body);
        state->receiver = receiver.release();
        state->stopDispatcher = dispatcher.release();
        state->appQuit = hook;
        state->receiverThread = thread;
        state->hooked = hooked;
        state->retired = false;
        return true;
    }

    // The run receiver while the run is live; null once it was retired.
    QObject *receiver() const noexcept
    {
        std::lock_guard<std::mutex> lock(m_state->mutex);
        return m_state->receiver.data();
    }

    bool retired() const noexcept
    {
        std::lock_guard<std::mutex> lock(m_state->mutex);
        return m_state->retired;
    }

    // Queues `call` to the run receiver under the same lock that retires it,
    // so a worker can never park a closure on a receiver that is about to be
    // deleted. A retirement that already started refuses the call.
    bool post(std::function<void()> call) noexcept
    {
        const std::shared_ptr<State> state = m_state;
        std::lock_guard<std::mutex> lock(state->mutex);
        QObject *receiver = state->receiver.data();
        if (state->retired || state->stopInProgress || !receiver)
            return false;
        try {
            return QMetaObject::invokeMethod(receiver, std::move(call),
                                             Qt::QueuedConnection);
        } catch (...) {
            return false;
        }
    }

    // Retires the run receiver from any thread and returns only after it is
    // gone, or immediately when Qt's quit path already retired it.
    void request() noexcept
    {
        const std::shared_ptr<State> state = m_state;
        bool hooked = false;
        QThread *receiverThread = nullptr;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->retired)
                return;
            hooked = state->hooked;
            receiverThread = state->receiverThread;
        }

        if (!hooked) {
            // No quit hook exists for this receiver thread: only that thread
            // may delete it, exactly as the previous same-thread rule did.
            if (QThread::currentThread() == receiverThread)
                retireOnGuiThread(state, false);
            return;
        }
        if (QThread::currentThread() == receiverThread) {
            retireOnGuiThread(state, false);
            return;
        }
        if (!QCoreApplication::instance())
            return; // the application thread no longer dispatches anything

        for (;;) {
            bool admitted = false;
            {
                // A short-lived sender on this thread supplies the blocking
                // signal. Qt serializes posting against receiver deletion, so
                // a quit that retires the dispatcher first wins safely.
                QObject sender;
                std::unique_lock<std::mutex> lock(state->mutex);
                if (state->foreignStopInFlight || state->stopInProgress) {
                    state->drained.wait(lock, [&] {
                        return state->retired && !state->foreignStopInFlight;
                    });
                    return;
                }
                if (state->retired)
                    return;
                if (!state->stopDispatcher)
                    return; // the quit hook already retired this run
                try {
                    admitted = bool(QObject::connect(
                        &sender, &QObject::destroyed, state->stopDispatcher,
                        [state] { retireOnGuiThread(state, true); },
                        Qt::BlockingQueuedConnection));
                } catch (...) {
                    // Connection allocation failed; retry while the run lives.
                }
                if (!admitted) {
                    state->drained.wait_for(lock, std::chrono::milliseconds(20),
                                            [&] { return state->retired; });
                    continue;
                }
                state->foreignStopInFlight = true;
                lock.unlock();
                // ~sender emits destroyed() after the state lock is released.
            }

            {
                std::unique_lock<std::mutex> lock(state->mutex);
                state->drained.wait(lock, [&] { return state->retired; });
                state->foreignStopInFlight = false;
            }
            state->drained.notify_all();
            return;
        }
    }

private:
    struct ApplicationQuitState
    {
        std::mutex mutex;
        QPointer<QCoreApplication> app;
        bool quitObserved = false;
    };

    static ApplicationQuitState &applicationQuitState()
    {
        static ApplicationQuitState state;
        return state;
    }

    struct State
    {
        std::mutex mutex;
        std::condition_variable drained;
        std::shared_ptr<const std::function<void()>> retire;
        QPointer<QObject> receiver;
        QObject *stopDispatcher = nullptr;
        QMetaObject::Connection appQuit;
        QThread *receiverThread = nullptr;
        bool hooked = false;
        bool retired = true;
        bool stopInProgress = false;
        bool foreignStopInFlight = false;
    };

    static void retireOnGuiThread(const std::shared_ptr<State> &state,
                                  bool foreign) noexcept
    {
        std::shared_ptr<const std::function<void()>> retire;
        QObject *receiver = nullptr;
        QObject *dispatcher = nullptr;
        QMetaObject::Connection hook;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (state->retired || state->stopInProgress)
                return;
            state->stopInProgress = true;
            retire = state->retire;
            receiver = state->receiver.data();
            state->receiver.clear();
            dispatcher = std::exchange(state->stopDispatcher, nullptr);
            hook = std::exchange(state->appQuit, QMetaObject::Connection());
        }
        // Quitting the connection takes the sender's lock; never hold the
        // state lock across it.
        if (hook)
            QObject::disconnect(hook);
        if (retire && *retire)
            (*retire)();
        delete receiver; // cancels every queued metacall and owned timer
        if (dispatcher) {
            if (foreign) {
                // The stop receiver is constructed by Qt's own metaobject
                // (QObject's Q_INVOKABLE constructor), not by Runtime code.
                // Its deferred deletion contains only Qt code. The blocking
                // metacall and the short-lived sender retire every Runtime
                // closure before the foreign caller returns. A destroyed()
                // observer is not an after-destructor barrier.
                dispatcher->deleteLater();
            } else {
                delete dispatcher; // cancels a stop that has not arrived yet
            }
        }
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->retire.reset();
            state->retired = true;
            state->stopInProgress = false;
        }
        state->drained.notify_all();
    }

    std::shared_ptr<State> m_state = std::make_shared<State>();
};

}  // namespace HyRemote::detail
