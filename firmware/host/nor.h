#pragma once
// Two-page NOR flash model for host tests of the T114 queue.
#include "../t114/store.h"
#include <array>
#include <cassert>
#include <cstring>

struct Nor : reticulim::Flash {
    static constexpr unsigned PageSize = reticulim::PageSize;
    std::array<uint8_t, PageSize * 2> image;
    int budget = -1, writes = 0;
    Nor() { image.fill(0xff); }
    const uint8_t* page(unsigned b) const override { return image.data() + b * PageSize; }
    bool step() {
        if (budget == 0) return false;
        if (budget > 0) --budget;
        ++writes;
        return true;
    }
    // Same order as the BSP page-cache flush on the T114: erase, then program every
    // word in ascending address order. Power may fail at any step.
    bool program(unsigned b, const uint8_t* data) override {
        assert(b < 2);
        // Also interrupt a partially completed erase of the old snapshot.
        for (unsigned off = 0; off < PageSize; off += 64) {
            if (!step()) return false;
            memset(image.data() + b * PageSize + off, 0xff, 64);
        }
        for (unsigned off = 0; off < PageSize; off += 4) {
            if (!step()) return false;
            for (unsigned i = 0; i < 4; ++i) {
                uint8_t& cell = image[b * PageSize + off + i];
                assert((cell & data[off+i]) == data[off+i]); // NOR only clears bits
                cell &= data[off+i];
            }
        }
        return true;
    }
};
