#pragma once
#include <stddef.h>
#include <stdint.h>
#include "radio_settings.h"
#include "rnode_frame.h"

// SX1262 of the T114 through RadioLib 7.8.1 (step 3b). The radio belongs to its own
// FreeRTOS task: it receives continuously, queues every frame for the RNS task and sends
// the frames the RNS task hands over, so a long Reticulum step (signature checks, a
// transmission) never makes it miss a frame. Frames use the RNode framing (rnode_frame.h).
namespace reticulim {
// Radio settings (radio_settings.h): the defaults are those of the stock RNode A7BB
// (HANDOFF.md): 868.3 MHz, BW 125 kHz, SF7, CR 4/5, 14 dBm, 1 % airtime per hour. Since
// 11 Dec 2026 they come from the ring log and can be changed while running (radioApply).
// Preamble as RNode_Firmware updateBitrate() (radioPreamble): 24 symbols at SF7/125 kHz.

struct RadioStatus {
    enum State : uint8_t { Off, Starting, Ready, Failed };
    State state = Off;
    int16_t error = 0;          // last RadioLib error code (Failed: the failed setup step)
    uint32_t rxFrames = 0;
    uint32_t rxCrc = 0;         // frames with a CRC error
    uint32_t rxErrors = 0;      // other read errors
    uint32_t rxDropped = 0;     // frames lost because the RNS task did not keep up
    uint32_t txFrames = 0;
    uint32_t txFailed = 0;
    uint32_t txDutyBlocked = 0; // packets not sent because of the airtime budget
    uint32_t airtimeMs = 0;     // transmit airtime in the last hour
    uint32_t airtimeLimitMs = 0;
    bool heard = false;         // rssi/snr below are valid
    int16_t rssiTenths = 0;     // last received frame, dBm * 10
    int16_t snrTenths = 0;      // dB * 10
    uint32_t stackFree = 0;     // bytes never used by the radio task so far
    // Last transmitted frame: measured (start to TX done) and computed time on air, the
    // chip's IRQ flags at the end (0x0001 TX done, 0x0200 timeout) and its packet type
    // (1 = LoRa), plus RadioLib's own time-on-air estimate. A measured time far below the
    // computed one would mean other modulation settings than RadioConfig.
    uint32_t lastTxMs = 0;
    uint32_t lastTxExpectedMs = 0;
    uint16_t lastTxIrq = 0;
    uint8_t packetType = 0xff;
    int32_t radiolibToaUs = 0;
    uint32_t txShort = 0;       // frames done in less than 3/4 of the computed time
    RadioSettings settings;     // in use
    uint32_t applied = 0;       // settings changes since boot
};

struct RadioFrame {
    uint8_t data[rnode::FrameMax];
    uint8_t length = 0;
    int16_t rssiTenths = 0;
    int16_t snrTenths = 0;
};

enum RadioResult : int8_t {
    RadioOk = 0,
    RadioNotReady = -1,
    RadioDutyCycle = -2, // the airtime budget would be exceeded: nothing sent
    RadioTxError = -3,
    RadioTimeout = -4,
};

// Settings for the start of the radio task (call before radioStart, e.g. from the ring).
void radioSetInitial(const RadioSettings& settings);
// Creates the radio task (once). The outcome shows in radioStatus().state.
bool radioStart();
// Applies new settings at once (loop task; waits up to 2 s for the radio task). On a chip
// error the previous settings stay and *error gets RadioLib's code. Before the radio task
// runs, the settings are only taken for its start.
bool radioApply(const RadioSettings& settings, int16_t* error = nullptr);
// Settings in use and their bit rate (for Reticulum's interface timing).
RadioSettings radioSettings();
uint32_t radioBitrateNow();
RadioStatus radioStatus();
bool radioReady();
// Next received frame, without waiting. Called by the RNS task only.
bool radioReceive(RadioFrame& out);
// Sends the frames of one packet back to back and waits until they are on air (or not).
// Called by the RNS task only; the frames must stay valid until it returns.
RadioResult radioTransmit(const rnode::Frame* frames, size_t count);
}
