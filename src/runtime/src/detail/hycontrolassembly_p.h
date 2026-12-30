#ifndef HYREMOTE_CONTROL_ASSEMBLY_P_H
#define HYREMOTE_CONTROL_ASSEMBLY_P_H

#include <cstdint>
#include <memory>

namespace HyRemote::detail {

struct HyControlAssemblySnapshot
{
    std::uint64_t instance = 0;
    std::uint32_t state = 0;
    std::uint32_t callbacks = 0;
    std::uint32_t queued = 0;
    bool workerStarted = false;
    bool workerJoined = false;
};

// Runtime-internal trusted static candidate only. No installed header,
// arbitrary provider pointer, user configuration, listener or data route.
// Each object is serialized by its owning Runtime thread.
class HyControlAssembly
{
public:
    HyControlAssembly();
    ~HyControlAssembly();
    HyControlAssembly(const HyControlAssembly &) = delete;
    HyControlAssembly &operator=(const HyControlAssembly &) = delete;
    static bool supported() noexcept;
    bool active() const noexcept;
    int start();
    int stop() noexcept;
    static void collectRetired() noexcept;
    HyControlAssemblySnapshot snapshot() const noexcept;
#if defined(HYREMOTE_ENABLE_PRIVATE_TEST_EXPORTS)
    static bool retainedForTest(std::uint64_t instance) noexcept;
    void holdStopCallbackForTest() noexcept;
    void releaseStopCallbackForTest() noexcept;
    int pressureForTest() noexcept;
    int lateEventForTest(std::uint64_t instance, std::uint64_t epoch) const noexcept;
#endif

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
} // namespace HyRemote::detail
#endif
