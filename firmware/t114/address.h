#pragma once
#include <stdint.h>
struct PublicAddress {
    uint8_t identity[16], delivery[16];
};
bool deriveAddress(const uint8_t privateKey[64], PublicAddress& address);
// The private key as microReticulum must receive it: the X25519 scalar clamped per
// RFC 7748. microReticulum uses the bytes as they are, Python RNS and deriveAddress()
// clamp internally; with this copy all three give the same identity.
void reticulumPrivateKey(const uint8_t privateKey[64], uint8_t out[64]);
