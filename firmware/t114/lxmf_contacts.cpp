#include "lxmf_contacts.h"
#include <string.h>
#include <exception>
#include "lxmf_data.h"

namespace reticulim {
namespace {
bool deliveryOf(const RNS::Identity& identity, const uint8_t destination[16]) {
    const RNS::Bytes hash = RNS::Destination::hash(identity, "lxmf", "delivery");
    return hash.size() == 16 && !memcmp(hash.data(), destination, 16);
}
}

bool contactFromKnown(const uint8_t destination[16], uint32_t now, ContactInfo& out) {
    try {
        const RNS::Bytes hash(destination, 16);
        const RNS::Identity identity = RNS::Identity::recall(hash);
        if (!identity || !deliveryOf(identity, destination)) return false;
        const RNS::Bytes key = identity.get_public_key();
        if (key.size() != sizeof(out.key)) return false;
        out = ContactInfo();
        memcpy(out.hash, destination, 16);
        memcpy(out.key, key.data(), sizeof(out.key));
        out.last = now;
        const RNS::Bytes app = RNS::Identity::recall_app_data(hash);
        if (app && app.size()) {
            if (lxmfDisplayName(app.data(), app.size(), out.name, sizeof(out.name)))
                out.nameSize = static_cast<uint8_t>(strlen(out.name));
            // Without the stamp extension of RNS 1.6 announces: it may differ between an
            // announce and a path response, and the contact would be rewritten each time
            // (12 Dec 2026: "CONTACT saved" again right after it was stored).
            const size_t size = announceAppDataSize(app.data(), app.size());
            if (size <= ContactAppMax) {
                out.appSize = static_cast<uint8_t>(size);
                memcpy(out.app, app.data(), size);
            }
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool contactRemember(const ContactInfo& c) {
    try {
        RNS::Identity identity(false);
        identity.load_public_key(RNS::Bytes(c.key, sizeof(c.key))); // throws on a bad key
        if (!deliveryOf(identity, c.hash)) return false;
        // The packet hash of the announce is not kept; Reticulum only stores it.
        const uint8_t none[32] = {};
        RNS::Identity::remember(RNS::Bytes(none, sizeof(none)), RNS::Bytes(c.hash, 16),
                                RNS::Bytes(c.key, sizeof(c.key)),
                                c.appSize ? RNS::Bytes(c.app, c.appSize) : RNS::Bytes(RNS::Bytes::NONE));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}
}
