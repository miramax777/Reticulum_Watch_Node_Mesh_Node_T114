#pragma once
// arduino-cli finds a library by a header at its top level: microReticulum.h first.
#include <microReticulum.h>
#include <microReticulum/Bytes.h>
#include <microReticulum/Interface.h>
#include <stdint.h>
#include "rnode_frame.h"

// Reticulum interface over the radio task (radio.h), with the RNode framing
// (rnode_frame.h): one Reticulum packet of up to 508 bytes per one or two LoRa frames.
// Runs in the RNS task (Reticulum::loop() calls loop(), Transport calls send_outgoing()).
namespace reticulim {
struct LoraCounters {
    uint32_t packetsIn = 0;
    uint32_t packetsOut = 0;
    uint32_t notSent = 0;      // packets the radio refused (duty cycle, errors)
    uint32_t splitDropped = 0; // incomplete split packets
};

class LoraInterface : public RNS::InterfaceImpl {
public:
    LoraInterface();

protected:
    bool start() override;
    void loop() override;
    bool send_outgoing(const RNS::Bytes& data) override;

private:
    rnode::Reassembler reassembler_;
};

// Snapshot for other tasks; every field is written by the RNS task only.
LoraCounters loraCounters();
}
