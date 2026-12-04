#pragma once

#include <QCoreApplication>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QThread>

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
        {
            std::lock_guard<std::mutex> lock(m_state->mutex);
            if (!m_state->retired || !m_state->receiver.isNull())
                return false;
        }

        QCoreApplication *app = QCoreApplication::instance();
        QThread *current = QThread::currentThread();
        QThread *thread = receiverThread ? receiverThread : current;
        const bool hooked = app && thread == app->thread();
        std::shared_ptr<const std::function<void()>> body;
        QObject *dispatcher = nullptr;
        QObject *receiver = nullptr;
        QMetaObject::Connection hook;
        try {
            body = std::make_shared<const std::function<void()>>(std::move(retire));
            if (hooked)
                dispatcher = new QObject;
            receiver = new QObject;
            // Hook up before moving: a failure here must leave both objects on
            // the calling thread so they can be deleted safely below.
            if (hooked) {
                hook = QObject::connect(
                    app, &QCoreApplication::aboutToQuit, app,
                    [state = m_state] { retireOnGuiThread(state, false); },
                    Qt::DirectConnection);
            }
        } catch (...) {
            hook = {};
        }
        if (!receiver) {
            delete dispatcher;
            return false;
        }
        if (hooked && !hook) {
            delete receiver;
            delete dispatcher;
            return false;
        }
        // Every fallible allocation is done; a parentless object with no
        // posted events can still be moved, and moving is what makes the
        // deletion below legal.
        if (hooked && current != app->thread())
            dispatcher->moveToThread(app->thread());
        if (thread != current)
            receiver->moveToThread(thread);

        std::lock_guard<std::mutex> lock(m_state->mutex);
        m_state->retire = std::move(body);
        m_state->receiver = receiver;
        m_state->stopDispatcher = dispatcher;
        m_state->appQuit = hook;
        m_state->receiverThread = thread;
        m_state->hooked = hooked;
        m_state->retired = false;
        m_state->stopInProgress = false;
        m_state->foreignStopInFlight = false;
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
            if (foreign)
                dispatcher->deleteLater(); // never inside its own metacall
            else
                delete dispatcher; // cancels a stop that has not arrived yet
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
