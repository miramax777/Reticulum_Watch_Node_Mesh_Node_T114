#include "../t114/address.h"
#include <cstdio>
// A public, deterministic test fixture. Never reads a device.
int main() {
    uint8_t fixture[64];
    for (unsigned i = 0; i < 64; ++i) fixture[i] = i;
    PublicAddress a;
    if (!deriveAddress(fixture, a)) return 1;
    for (uint8_t b : a.identity) printf("%02x", b);
    putchar(' ');
    for (uint8_t b : a.delivery) printf("%02x", b);
    putchar('\n');
}
