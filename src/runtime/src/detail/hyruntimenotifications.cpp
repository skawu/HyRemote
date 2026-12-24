#include "hyruntimenotifications_p.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <utility>
#include <vector>

namespace HyRemote::Runtime {

struct RuntimeNotificationSink::Impl
{
    struct Subscriber
    {
        std::uint64_t identity = 0;
        RuntimeNotificationHandlers handlers;
        std::uint64_t initialStatusRevision = 0;
        std::optional<RuntimeStatusSnapshot> lastStatus;
    };

    mutable std::mutex mutex;
    std::vector<Subscriber> subscribers;
    std::uint64_t nextIdentity = 1;

    // Last delivered value of each fact. `errorPublished` distinguishes "never delivered anything"
    // from "delivered the value that is still current", which is what makes the first snapshot of a
    // session reach a subscriber while a repeated one does not.
    std::optional<AccessState> lastState;
    std::optional<std::size_t> lastConnectedClientCount;
    std::optional<Error> lastError;
    bool errorPublished = false;

    std::uint64_t lastStatusRevision = 0;
    std::uint64_t statusRevision = 0;
    std::atomic<bool> hasStatusObservers{false};
    std::atomic<std::size_t> containedExceptions{0};
};

namespace {

// Handlers are copied under the lock and invoked after it is released, so a consumer may subscribe or
// unsubscribe from inside its own callback without deadlocking the seam.
template <typename Member, typename Argument>
void deliver(const std::vector<RuntimeNotificationHandlers> &handlers,
             Member RuntimeNotificationHandlers::*member,
             const Argument &argument,
             bool fromAdapter,
             std::atomic<std::size_t> &containedExceptions)
{
    for (const RuntimeNotificationHandlers &bundle : handlers) {
        const Member &handler = bundle.*member;
        if (!handler) {
            continue;
        }

        try {
            if (fromAdapter && bundle.deferAdapterNotification) {
                bundle.deferAdapterNotification([handler, argument] { handler(argument); });
            } else {
                handler(argument);
            }
        } catch (...) {
            // A consumer callback never escapes the seam: it must not abort a transport worker
            // thread, change a Session state or terminate the process.
            containedExceptions.fetch_add(1, std::memory_order_relaxed);
        }
    }
}

}  // namespace

RuntimeNotificationSink::RuntimeNotificationSink()
    : m_impl(std::make_unique<Impl>())
{
}

RuntimeNotificationSink::~RuntimeNotificationSink() = default;

RuntimeNotificationToken RuntimeNotificationSink::subscribe(RuntimeNotificationHandlers handlers)
{
    const std::lock_guard<std::mutex> lock(m_impl->mutex);
    if (m_impl->subscribers.size() >= maxSubscribers) {
        return RuntimeNotificationToken{};
    }

    const std::uint64_t identity = m_impl->nextIdentity++;
    const bool observesStatus = bool(handlers.statusChanged);
    m_impl->subscribers.push_back(Impl::Subscriber{identity, std::move(handlers)});
    if (observesStatus)
        m_impl->hasStatusObservers.store(true, std::memory_order_release);
    return RuntimeNotificationToken(identity);
}

RuntimeNotificationToken RuntimeNotificationSink::subscribeStatus(
    RuntimeNotificationHandlers handlers, const std::function<RuntimeStatusSnapshot()> &sample)
{
    const std::lock_guard<std::mutex> lock(m_impl->mutex);
    if (m_impl->subscribers.size() >= maxSubscribers || !handlers.statusChanged || !sample)
        return {};

    // Enable producers before sampling; any publication which started before this boundary
    // belongs to an older revision, and any newer publication waits for registration.
    const bool hadObservers = m_impl->hasStatusObservers.exchange(true, std::memory_order_acq_rel);
    const std::uint64_t revision = ++m_impl->statusRevision;
    const std::uint64_t identity = m_impl->nextIdentity++;
    try {
        const auto initial = sample();
        // This private receiver only queues a value. Application code remains outside all sink locks.
        handlers.statusChanged(RuntimeStatusNotification{initial, revision});
        m_impl->subscribers.push_back(Impl::Subscriber{identity, std::move(handlers), revision, initial});
    } catch (...) {
        m_impl->hasStatusObservers.store(hadObservers, std::memory_order_release);
        throw;
    }
    return RuntimeNotificationToken(identity);
}

void RuntimeNotificationSink::unsubscribe(RuntimeNotificationToken token) noexcept
{
    if (!token.isValid()) {
        return;
    }

    try {
        const std::lock_guard<std::mutex> lock(m_impl->mutex);
        const auto removed = std::remove_if(m_impl->subscribers.begin(),
                                            m_impl->subscribers.end(),
                                            [token](const Impl::Subscriber &subscriber) {
                                                return subscriber.identity == token.identity();
                                            });
        m_impl->subscribers.erase(removed, m_impl->subscribers.end());
        const bool observesStatus = std::any_of(m_impl->subscribers.begin(), m_impl->subscribers.end(),
            [](const auto &subscriber) { return bool(subscriber.handlers.statusChanged); });
        m_impl->hasStatusObservers.store(observesStatus, std::memory_order_release);
    } catch (...) {
        // Unsubscribing is a best-effort cleanup on a path that must not throw.
    }
}

std::size_t RuntimeNotificationSink::subscriberCount() const noexcept
{
    const std::lock_guard<std::mutex> lock(m_impl->mutex);
    return m_impl->subscribers.size();
}

std::size_t RuntimeNotificationSink::containedCallbackExceptions() const noexcept
{
    return m_impl->containedExceptions.load(std::memory_order_relaxed);
}

std::uint64_t RuntimeNotificationSink::reserveStatusRevision() noexcept
{
    if (!m_impl->hasStatusObservers.load(std::memory_order_acquire))
        return 0;
    // Reservation cannot race through the initial sample: a producer either reserved before
    // registration (and is filtered for that observer), or samples after the seed boundary.
    const std::lock_guard<std::mutex> lock(m_impl->mutex);
    if (!m_impl->hasStatusObservers.load(std::memory_order_relaxed))
        return 0;
    return ++m_impl->statusRevision;
}

void RuntimeNotificationSink::publishStatus(const RuntimeStatusNotification &notification)
{
    std::vector<RuntimeNotificationHandlers> targets;
    {
        const std::lock_guard<std::mutex> lock(m_impl->mutex);
        if (notification.revision <= m_impl->lastStatusRevision)
            return;
        m_impl->lastStatusRevision = notification.revision;
        const auto &snapshot = notification.snapshot;
        targets.reserve(m_impl->subscribers.size());
        for (auto &subscriber : m_impl->subscribers) {
            if (!subscriber.handlers.statusChanged || notification.revision <= subscriber.initialStatusRevision
                || (subscriber.lastStatus && *subscriber.lastStatus == snapshot))
                continue;
            // The initial snapshot may differ for a newly registered observer; dedup per observer.
            subscriber.lastStatus = snapshot;
            targets.push_back(subscriber.handlers);
        }
    }
    deliver(targets, &RuntimeNotificationHandlers::statusChanged, notification, false,
            m_impl->containedExceptions);
}

void RuntimeNotificationSink::publishState(AccessState state, bool fromAdapter)
{
    std::vector<RuntimeNotificationHandlers> targets;
    {
        const std::lock_guard<std::mutex> lock(m_impl->mutex);
        if (m_impl->lastState && *m_impl->lastState == state) {
            return;  // the same state published twice delivers once
        }
        m_impl->lastState = state;
        targets.reserve(m_impl->subscribers.size());
        for (const Impl::Subscriber &subscriber : m_impl->subscribers) {
            targets.push_back(subscriber.handlers);
        }
    }

    deliver(targets, &RuntimeNotificationHandlers::stateChanged, state, fromAdapter, m_impl->containedExceptions);
}

void RuntimeNotificationSink::publishConnectedClientCount(std::size_t count, bool fromAdapter)
{
    std::vector<RuntimeNotificationHandlers> targets;
    {
        const std::lock_guard<std::mutex> lock(m_impl->mutex);
        if (m_impl->lastConnectedClientCount && *m_impl->lastConnectedClientCount == count) {
            return;
        }
        m_impl->lastConnectedClientCount = count;
        targets.reserve(m_impl->subscribers.size());
        for (const Impl::Subscriber &subscriber : m_impl->subscribers) {
            targets.push_back(subscriber.handlers);
        }
    }

    deliver(targets,
            &RuntimeNotificationHandlers::connectedClientCountChanged,
            count,
            fromAdapter,
            m_impl->containedExceptions);
}

void RuntimeNotificationSink::publishError(const std::optional<Error> &error, bool newOccurrence, bool fromAdapter)
{
    std::vector<RuntimeNotificationHandlers> targets;
    {
        const std::lock_guard<std::mutex> lock(m_impl->mutex);
        if (error) {
            const bool unchanged = m_impl->errorPublished && m_impl->lastError
                && m_impl->lastError->code == error->code
                && m_impl->lastError->message == error->message
                && m_impl->lastError->recoverable == error->recoverable;
            if (unchanged && !newOccurrence) {
                return;
            }
            m_impl->lastError = *error;
        } else {
            // "No error" is only news while the consumers still hold an error. Publishing it to a
            // subscriber that has never been told about an error, or publishing it twice, would be a
            // notification that carries no change.
            if (!m_impl->errorPublished || !m_impl->lastError) {
                return;
            }
            m_impl->lastError.reset();
        }

        m_impl->errorPublished = true;
        targets.reserve(m_impl->subscribers.size());
        for (const Impl::Subscriber &subscriber : m_impl->subscribers) {
            targets.push_back(subscriber.handlers);
        }
    }

    deliver(targets, &RuntimeNotificationHandlers::errorChanged, error, fromAdapter, m_impl->containedExceptions);
}

}  // namespace HyRemote::Runtime
