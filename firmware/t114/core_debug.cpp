// Replacements for the three helpers of the Heltec core's utility/debug.cpp that
// microReticulum calls (Memory::heap_size, heap_available, dump_heap_stats). That core
// file also defines a HardFault_Handler that only resets; pulling it into the link would
// clash with the handler in node.cpp, which records the fault first. Same semantics as
// the core: heap size from the linker symbols, use from newlib's mallinfo().
// Since 14 Dec 2026 the heap ends at the fault record (fault_record.h), not at __HeapLimit.
#include <errno.h>
#include <malloc.h>
#include "fault_record.h"

extern "C" {
extern unsigned char __HeapBase[];
extern unsigned char __HeapLimit[];

int dbgHeapTotal(void) {
    return static_cast<int>(reticulim::FaultRecordAddress - reinterpret_cast<uintptr_t>(__HeapBase));
}

// The core's _sbrk (new.cpp) lets the heap grow up to __HeapLimit (0x2003F800), over the
// fault record at 0x2003C000. Linked with -Wl,--wrap=_sbrk (build-t114.sh), newlib's
// malloc comes here first: no growth past the record.
void* __real__sbrk(int incr);
void* __wrap__sbrk(int incr) {
    const uintptr_t top = reinterpret_cast<uintptr_t>(__real__sbrk(0));
    if (incr > 0 && top + static_cast<uintptr_t>(incr) > reticulim::FaultRecordAddress) {
        errno = ENOMEM;
        return reinterpret_cast<void*>(-1);
    }
    return __real__sbrk(incr);
}

int dbgHeapUsed(void) {
    return static_cast<int>(mallinfo().uordblks);
}

// The core prints a memory map here; the firmware reports memory through its RNS command.
void dbgMemInfo(void) {}
}
