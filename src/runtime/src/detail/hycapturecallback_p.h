#ifndef HYCAPTURECALLBACK_P_H
#define HYCAPTURECALLBACK_P_H

#include <mutex>
#include <utility>

namespace HyRemote::detail {

// Publishes one target-adapter callback under the quiescence contract both the
// Widgets and Quick adapters need. The adapters keep their own private State,
// event/frame payload types and callback members; only this algorithm is shared:
//
//  - the caller decides, under the adapter mutex, whether the target is still
//    active (Quick additionally requires an unchanged generation),
//  - the callback shared_ptr is copied under the lock and invoked outside it,
//  - exceptions never cross the adapter boundary,
//  - the in-flight count is decremented under the lock and a stop() waiting on
//    the drain condition is notified when the last callback returns.
//
// The state must expose `callbacksInFlight` (std::size_t) and
// `callbacksDrained` (std::condition_variable); the mutex is passed explicitly
// because each adapter owns it.
template <typename State, typename Handler, typename Payload, typename Allowed>
inline void publishCaptureCallback(State &state,
                                   std::mutex &mutex,
                                   Allowed &&allowed,
                                   Handler State::*member,
                                   Payload payload)
{
    Handler callback;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!allowed(state))
            return;
        callback = state.*member; // shared_ptr copy is noexcept
        if (!callback || !*callback)
            return;
        ++state.callbacksInFlight;
    }

    try {
        (*callback)(std::move(payload));
    } catch (...) {
        // Core callbacks are specified not to leak exceptions through adapter boundaries.
        // Treat an unexpected violation as a dropped callback while preserving stop quiescence.
    }

    {
        std::lock_guard<std::mutex> lock(mutex);
        --state.callbacksInFlight;
        if (state.callbacksInFlight == 0)
            state.callbacksDrained.notify_all();
    }
}

} // namespace HyRemote::detail

#endif // HYCAPTURECALLBACK_P_H
