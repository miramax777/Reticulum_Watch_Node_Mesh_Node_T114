#pragma once
#include <stdint.h>
#include "ring.h"

// The ring region of the internal flash (t114.ld: __ring_start, 13 sectors of 4 KB),
// written through the SoftDevice (30 Nov 2026). Arduino/SoftDevice only.
//
// Why not the BSP's flash_nrf5x_write: its page cache always erases the page and programs
// all of it again, so a power loss in between would take the records already in that
// sector with it. The ring only appends to erased words, so this driver calls
// sd_flash_write and sd_flash_page_erase itself.
// Completion: the SoftDevice reports every flash operation as a SoC event, which
// Bluefruit's SoC task hands to flash_nrf5x_event_cb, the InternalFS driver that gives its
// own counting semaphore. An event of ours landing there would leave a spare count, and a
// later bond or queue write would then return before its flash operation completed. The
// firmware is linked with -Wl,--wrap=flash_nrf5x_event_cb (build-t114.sh): our events come
// to this driver, all others go on to InternalFS. The InternalFS lock is held for the
// whole operation, so no BSP flash operation is in flight at the same time.
// Every write and erase is verified by reading back.
namespace reticulim {
class InternalRingFlash : public RingFlash {
public:
    InternalRingFlash(const uint8_t* base, unsigned sectors) : base_(base), sectors_(sectors) {}
    unsigned sectors() const override { return sectors_; }
    bool read(uint32_t offset, void* out, uint32_t size) override;
    bool program(uint32_t offset, const void* data, uint32_t size) override;
    bool erase(unsigned sector) override;
    uint32_t errors() const { return errors_; }
    uint32_t erases() const { return eraseCount_; }

private:
    bool inside(uint32_t offset, uint32_t size) const {
        return offset <= sectors_ * ring::SectorSize && size <= sectors_ * ring::SectorSize - offset;
    }
    const uint8_t* base_;
    unsigned sectors_;
    uint32_t errors_ = 0, eraseCount_ = 0;
};
}
