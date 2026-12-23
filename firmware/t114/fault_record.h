#pragma once
#include <stdint.h>

// RAM that survives a reset for the record of the last fault (HardFault or an exception
// nobody caught; node.cpp). The address has survived NVIC_SystemReset and the bootloader
// on the board since the diagnostics of 24 Nov 2026. It lies inside the linker's heap
// region (0x2000FCE4..0x2003F800), so since 14 Dec 2026 the heap ends here instead
// (__wrap__sbrk in core_debug.cpp): about 14 KB of heap less, nothing allocated can sit
// under the record any more.
namespace reticulim {
constexpr uintptr_t FaultRecordAddress = 0x2003C000;
constexpr uintptr_t FaultRecordSize = 128; // bytes reserved; FaultRecord must fit
}
