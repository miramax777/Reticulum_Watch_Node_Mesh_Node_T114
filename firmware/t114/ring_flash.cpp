#include <Arduino.h>
#include <InternalFileSystem.h>
#include <nrf_sdm.h>
#include <nrf_soc.h>
#include <string.h>
#include "ring_flash.h"

// See ring_flash.h: flash SoC events of our own operations are taken here.
extern "C" void __real_flash_nrf5x_event_cb(uint32_t event);

namespace {
volatile bool ownOperation;
volatile uint32_t ownResult;
SemaphoreHandle_t ownDone;

bool softDeviceEnabled() {
    uint8_t sd = 0;
    return sd_softdevice_is_enabled(&sd) == NRF_SUCCESS && sd;
}

// One SoftDevice flash operation, waited for. erase: page number in address.
bool flashOperation(bool erase, uint32_t address, const uint32_t* words, uint32_t count) {
    if (!softDeviceEnabled()) return false;
    InternalFS._lockFS();
    if (!ownDone) ownDone = xSemaphoreCreateBinary();
    if (!ownDone) {
        InternalFS._unlockFS();
        return false;
    }
    xSemaphoreTake(ownDone, 0); // no stale signal
    ownOperation = true;
    uint32_t err = NRF_ERROR_BUSY;
    for (unsigned tries = 0; tries < 2000; ++tries) {
        err = erase ? sd_flash_page_erase(address)
                    : sd_flash_write(reinterpret_cast<uint32_t*>(address), words, count);
        if (err != NRF_ERROR_BUSY) break;
        delay(1);
    }
    bool ok = err == NRF_SUCCESS;
    if (ok) {
        // A page erase takes up to 85 ms, a 64-word write under 3 ms, longer while a BLE
        // connection takes the radio time slots. The event always comes; the long
        // timeout only keeps a SoftDevice fault from hanging the task forever.
        ok = xSemaphoreTake(ownDone, pdMS_TO_TICKS(10000)) == pdTRUE &&
             ownResult == NRF_EVT_FLASH_OPERATION_SUCCESS;
    }
    ownOperation = false;
    InternalFS._unlockFS();
    return ok;
}
}

extern "C" void __wrap_flash_nrf5x_event_cb(uint32_t event) {
    if (ownOperation) {
        ownResult = event;
        ownOperation = false;
        xSemaphoreGive(ownDone);
        return;
    }
    __real_flash_nrf5x_event_cb(event);
}

namespace reticulim {
bool InternalRingFlash::read(uint32_t offset, void* out, uint32_t size) {
    if (!inside(offset, size)) return false;
    memcpy(out, base_ + offset, size);
    return true;
}

bool InternalRingFlash::program(uint32_t offset, const void* data, uint32_t size) {
    if (!inside(offset, size) || offset % 4 || size % 4 || reinterpret_cast<uintptr_t>(data) % 4) return false;
    // At most 256 bytes per call from the ring; S140 6.1.1 asserts on whole-page writes
    // (see fal_program in the BSP), so stay below that anyway.
    const uint8_t* src = static_cast<const uint8_t*>(data);
    for (uint32_t done = 0; done < size;) {
        const uint32_t n = size - done < 1024 ? size - done : 1024;
        const uint32_t address = reinterpret_cast<uintptr_t>(base_) + offset + done;
        if (!flashOperation(false, address, reinterpret_cast<const uint32_t*>(src + done), n / 4) ||
            memcmp(base_ + offset + done, src + done, n)) {
            ++errors_;
            return false;
        }
        done += n;
    }
    return true;
}

bool InternalRingFlash::erase(unsigned sector) {
    if (sector >= sectors_) return false;
    const uint32_t address = reinterpret_cast<uintptr_t>(base_) + sector * ring::SectorSize;
    bool ok = flashOperation(true, address / ring::SectorSize, nullptr, 0);
    for (uint32_t i = 0; ok && i < ring::SectorSize; ++i) ok = base_[sector * ring::SectorSize + i] == 0xff;
    if (!ok) ++errors_;
    else ++eraseCount_;
    return ok;
}
}
