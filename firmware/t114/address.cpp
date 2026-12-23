#include "address.h"
#include <Curve25519.h>
#include <Ed25519.h>
#include <SHA256.h>
#include <Crypto.h>
#include <string.h>

void reticulumPrivateKey(const uint8_t privateKey[64], uint8_t out[64]) {
    memcpy(out, privateKey, 64);
    out[0] &= 248;
    out[31] = (out[31] & 127) | 64;
}

bool deriveAddress(const uint8_t privateKey[64], PublicAddress& address) {
    uint8_t scalar[32], pub[64];
    memcpy(scalar, privateKey, 32);
    scalar[0] &= 248;
    scalar[31] = (scalar[31] & 127) | 64;
    bool ok = Curve25519::eval(pub, scalar, nullptr);
    clean(scalar, sizeof(scalar));
    if (!ok) return false;
    Ed25519::derivePublicKey(pub + 32, privateKey + 32);
    SHA256 hash;
    hash.update(pub, sizeof(pub));
    hash.finalize(address.identity, 16);
    uint8_t nameHash[10];
    hash.reset();
    hash.update("lxmf.delivery", 13);
    hash.finalize(nameHash, sizeof(nameHash));
    hash.reset();
    hash.update(nameHash, sizeof(nameHash));
    hash.update(address.identity, sizeof(address.identity));
    hash.finalize(address.delivery, 16);
    return true;
}
