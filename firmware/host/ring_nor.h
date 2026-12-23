#pragma once
// NOR flash model of the ring region (t114/ring.h) for host tests: 4 KB sectors, programs
// only clear bits, at most two writes per 32-bit word between erases (nRF52840 n_WRITE),
// and a power loss after a given number of steps (one step = one word programmed or one
// sector erase). The cut word is programmed partially, a cut erase leaves part of the
// sector as it was. After the cut every access fails until power() is called.
#include "../t114/ring.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

struct RingNor : reticulim::RingFlash {
    static constexpr uint32_t SectorSize = reticulim::ring::SectorSize;
    unsigned count;
    std::vector<uint8_t> image;
    std::vector<uint8_t> writes;  // per word since its last erase
    std::vector<uint32_t> erases; // per sector
    long budget = -1;             // steps until the power fails, -1: never
    bool off = false;
    uint64_t steps = 0;
    std::vector<uint64_t> eraseSteps; // step number of every erase (for targeted cuts)
    uint32_t seed = 12345;

    explicit RingNor(unsigned sectors)
        : count(sectors), image(sectors * SectorSize, 0xff), writes(sectors * SectorSize / 4, 0),
          erases(sectors, 0) {}
    unsigned sectors() const override { return count; }
    void power() { off = false; budget = -1; }
    uint32_t random() {
        seed = seed * 1103515245u + 12345u;
        return seed >> 8;
    }
    bool step() {
        if (off) return false;
        if (budget == 0) {
            off = true;
            return false;
        }
        if (budget > 0) --budget;
        ++steps;
        return true;
    }
    bool read(uint32_t offset, void* out, uint32_t size) override {
        if (off) return false;
        assert(offset + size <= image.size());
        memcpy(out, image.data() + offset, size);
        return true;
    }
    bool program(uint32_t offset, const void* data, uint32_t size) override {
        if (off) return false;
        assert(offset % 4 == 0 && size % 4 == 0 && offset + size <= image.size());
        assert(reinterpret_cast<uintptr_t>(data) % 4 == 0); // sd_flash_write needs it
        const uint8_t* d = static_cast<const uint8_t*>(data);
        for (uint32_t w = 0; w < size; w += 4) {
            uint8_t* cell = image.data() + offset + w;
            const bool cut = !step();
            assert(++writes[(offset + w) / 4] <= 2); // nRF52840: twice per word at most
            for (unsigned i = 0; i < 4; ++i) {
                assert((cell[i] & d[w + i]) == d[w + i]); // never asks for a 0 -> 1 change
                // A cut word: only some of its new zero bits land.
                cell[i] &= cut ? static_cast<uint8_t>(d[w + i] | random()) : d[w + i];
            }
            if (cut) return false;
        }
        persist();
        return true;
    }
    // Optional image file (host/rns_pipe_node.cpp: the ring outlives the process, as the
    // flash outlives a reboot): loaded by attach(), written after every change.
    std::string file;
    bool attach(const std::string& path) {
        file = path;
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) return true; // a new file: blank flash
        const size_t n = fread(image.data(), 1, image.size(), f);
        fclose(f);
        return n == image.size();
    }
    void persist() {
        if (file.empty()) return;
        FILE* f = fopen(file.c_str(), "wb");
        if (!f) return;
        fwrite(image.data(), 1, image.size(), f);
        fclose(f);
    }
    bool erase(unsigned sector) override {
        if (off) return false;
        assert(sector < count);
        uint8_t* s = image.data() + sector * SectorSize;
        eraseSteps.push_back(steps);
        if (!step()) {
            const uint32_t split = (random() % (SectorSize / 4 + 1)) * 4; // erased so far
            memset(s, 0xff, split);
            memset(writes.data() + sector * SectorSize / 4, 0, split / 4);
            return false;
        }
        memset(s, 0xff, SectorSize);
        memset(writes.data() + sector * SectorSize / 4, 0, SectorSize / 4);
        ++erases[sector];
        persist();
        return true;
    }
};
