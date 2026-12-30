#pragma once

// Optional, platform-restricted extension. RemoteAccess.h intentionally
// does not include this header or the control ABI.
#include <HyRemote/RemoteAccess.h>
#if QT_VERSION < QT_VERSION_CHECK(6, 8, 0) || defined(__clang__) || \
    !((defined(_WIN32) && defined(_M_X64) && defined(_MSC_VER)) || \
      (defined(__linux__) && defined(__x86_64__) && defined(__GNUC__)))
#error "RemoteAccessControlV1 candidate requires Qt6 >= 6.8, Linux GCC x64 or Windows MSVC x64"
#endif
#include <HyRemote/hycontrolabi_v1.h>

namespace HyRemote {

// Trusted application code explicitly linking a C provider into its main
// executable is the authorization boundary, NOT a sandbox for hostile
// process code. Nothing is loaded, looked up by name, or read from config.
// The provider's build-derived tag and actual table object length must come
// from the linked C unit/build contract, never the table's self-reported size.
class HYREMOTE_REMOTEACCESS_EXPORT RemoteAccessControlV1
{
public:
    static constexpr std::uint64_t compilerAbiTag() noexcept
    {
#if defined(_WIN32) && defined(_M_X64) && defined(_MSC_VER) && !defined(__clang__)
        return UINT64_C(0x0101010000000000) | std::uint64_t(_MSC_FULL_VER);
#elif defined(__linux__) && defined(__x86_64__) && defined(__GNUC__) && !defined(__clang__)
        return UINT64_C(0x0201020000000000) | (std::uint64_t(__GNUC__) << 24) |
               (std::uint64_t(__GNUC_MINOR__) << 12) | std::uint64_t(__GNUC_PATCHLEVEL__);
#else
        return 0; // no approved compiler ABI
#endif
    }

    // Only the constructing RemoteAccess owner thread may call these.
    // Providers must not synchronously reenter their own instance's
    // lifecycle or destroy the facade from a provider call. Accidental
    // same-instance operation reentry is refused; this does not sandbox
    // malicious in-process code or arbitrary C++ object destruction.
    // OK from registerLinkedProvider means only accepted explicit static
    // registration / caller ABI, not a queried provider, supported feature
    // or running service. begin() interrogates the actual table/caps.
    // An invalid explicit registration retains a rejected selection until
    // clear(); ordinary RemoteAccess::start() cannot silently fall back.
    static HyResult registerLinkedProvider(RemoteAccess &, HyQuery,
                                           std::size_t actualTableBytes,
                                           std::uint64_t providerCompilerAbi,
                                           std::uint32_t consumerQtVersion = QT_VERSION,
                                           std::uint64_t consumerCompilerAbi = compilerAbiTag());
    // CONTROL-only; never allocates a SESSION probe.
    static HyResult begin(RemoteAccess &);
    // P03a explicit development qualification ONLY, not a service request.
    // Interrogates the actual linked Session table for an existing local
    // target but always refuses before prepare/start. No Ref, Grant, frame,
    // input or listener. A nonzero Run without a delivered epoch cannot
    // safely destroy: it remains quarantined, with four independent probe
    // slots per process (no CONTROL capacity consumed). Do not retry in a
    // production app; use a dedicated process for this qualification.
    static HyResult preflightSession(RemoteAccess &);
    static HyResult requestStop(RemoteAccess &) noexcept;
    static HyResult pollStop(RemoteAccess &) noexcept;
    // Clear succeeds only after actual settlement, or if no Run was created.
    // A broken create returning a nonzero Run before prepare cannot prove
    // an issued epoch: it remains quarantined, even on a zero-epoch report.
    static HyResult clear(RemoteAccess &) noexcept;
    // Destruction of the facade detaches an unresolved linked Run without
    // invoking its provider. Explicit original-owner-thread opportunity
    // to settle independently
    // retired runs. A vanished owner never transfers provider control to a
    // thread merely because its OS thread ID was reused.
    // Not an unload permission; unresolved runs remain bounded/quarantined.
    static void collectRetired() noexcept;
};

} // namespace HyRemote
