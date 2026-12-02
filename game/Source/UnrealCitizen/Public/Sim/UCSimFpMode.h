// The floating-point mode around every ucsim call (docs/04-persistent-universe.md section 3, "The floating-point mode").
// The library requires the default x86-64 SSE mode at every call (MXCSR control bits at UC_MXCSR_DEFAULT, 0x1F80: every
// exception masked, round to nearest, FTZ and DAZ off), the caller's obligation under the Windows x64 calling convention,
// and never writes MXCSR itself; it detects a call made in another mode and refuses it with UC_BAD_FP_MODE, best effort.
// Something in this process (a plugin, a driver, a codec) may have left another mode on this thread, so every call into
// ucsim.dll goes through UCSim::Call, which meets the obligation: it holds an FScopedCanonicalFpMode for the call, and
// the call is opaque to the compiler, so no floating-point code moves across it.
// Never call a function of the table (or uc_get_api) directly; grep for "->" on an UcApi pointer finds a missed one.
#pragma once
#include "CoreMinimal.h"

THIRD_PARTY_INCLUDES_START
#include "ucsim.h"
THIRD_PARTY_INCLUDES_END

#if PLATFORM_CPU_X86_FAMILY
#include <xmmintrin.h>
#endif

namespace UCSim
{
/** Saves this thread's MXCSR, sets the default mode (UC_MXCSR_DEFAULT, no exception flag raised) and restores the saved
 *  value exactly, its exception flags included, when it goes out of scope. A no-op off x86. */
class FScopedCanonicalFpMode
{
public:
#if PLATFORM_CPU_X86_FAMILY
    FScopedCanonicalFpMode() : Saved(_mm_getcsr()) { _mm_setcsr(UC_MXCSR_DEFAULT); }
    ~FScopedCanonicalFpMode() { _mm_setcsr(Saved); }
#else
    FScopedCanonicalFpMode() = default;
#endif
    FScopedCanonicalFpMode(const FScopedCanonicalFpMode&) = delete;
    FScopedCanonicalFpMode& operator=(const FScopedCanonicalFpMode&) = delete;

private:
#if PLATFORM_CPU_X86_FAMILY
    unsigned int Saved;
#endif
};

/** Call a ucsim function (a slot of the negotiated table, or uc_get_api) in the default floating-point mode. The
 *  arguments are evaluated before the mode is set. */
template <typename TResult, typename... TParams, typename... TArgs>
TResult Call(TResult (*Function)(TParams...), TArgs&&... Args)
{
    FScopedCanonicalFpMode Scope;
    return Function(Forward<TArgs>(Args)...);
}
} // namespace UCSim
