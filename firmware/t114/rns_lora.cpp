#include <Arduino.h>
#include <microReticulum/Cryptography/Random.h>
#include <microReticulum/Log.h>
#include "radio.h"
#include "rns_lora.h"

namespace reticulim {
namespace {
LoraCounters counters;

const char* resultName(RadioResult result) {
    switch (result) {
    case RadioNotReady: return "radio not ready";
    case RadioDutyCycle: return "airtime budget used up";
    case RadioTxError: return "transmit error";
    case RadioTimeout: return "transmit timeout";
    default: return "ok";
    }
}
}

LoraInterface::LoraInterface() : RNS::InterfaceImpl("LoRa") {
    _IN = true;
    _OUT = true;
    _bitrate = radioBitrateNow(); // follows the settings (loop())
    _HW_MTU = rnode::PacketMax;
}

bool LoraInterface::start() {
    _online = radioReady();
    return _online;
}

void LoraInterface::loop() {
    _online = radioReady(); // the radio task may finish its setup after Reticulum started
    _bitrate = radioBitrateNow(); // Reticulum scales its timeouts with it
    RadioFrame frame;
    while (radioReceive(frame)) {
        const uint32_t droppedBefore = reassembler_.dropped();
        const bool complete = reassembler_.feed(frame.data, frame.length);
        counters.splitDropped += reassembler_.dropped() - droppedBefore;
        if (!complete) continue;
        ++counters.packetsIn;
        // Signal of the (last) frame, picked up by the Packet that Transport creates.
        std::shared_ptr<RNS::InterfaceImpl> self = shared_from_this();
        RNS::Interface wrapper(self);
        wrapper.r_stat_rssi(frame.rssiTenths / 10.0f);
        wrapper.r_stat_snr(frame.snrTenths / 10.0f);
        handle_incoming(RNS::Bytes(reassembler_.packet(), reassembler_.size()));
    }
}

bool LoraInterface::send_outgoing(const RNS::Bytes& data) {
    rnode::Frame frames[2];
    const uint8_t random = static_cast<uint8_t>(RNS::Cryptography::randomnum(256));
    const size_t count = rnode::split(data.data(), data.size(), random, frames);
    if (!count) {
        WARNINGF("LoRa: packet of %u bytes does not fit two frames", (unsigned) data.size());
        ++counters.notSent;
        return false;
    }
    const RadioResult result = radioTransmit(frames, count);
    if (result != RadioOk) {
        WARNINGF("LoRa: packet of %u bytes not sent: %s", (unsigned) data.size(), resultName(result));
        ++counters.notSent;
        return false;
    }
    ++counters.packetsOut;
    handle_outgoing(data);
    return true;
}

LoraCounters loraCounters() {
    taskENTER_CRITICAL();
    LoraCounters copy = counters;
    taskEXIT_CRITICAL();
    return copy;
}
}
