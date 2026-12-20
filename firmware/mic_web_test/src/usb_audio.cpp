// UAC2 microphone callbacks and the pump that feeds processed samples to TinyUSB.
#include "usb_audio.hpp"

#include <cstring>

#include "mic.hpp"
#include "tusb.h"
#include "hardware/structs/usb.h"
#include "hardware/sync.h"

namespace usb_audio {
namespace {

// Entity IDs from TUD_AUDIO_MIC_ONE_CH_DESCRIPTOR
constexpr uint8_t kEntityInputTerminal = 0x01;
constexpr uint8_t kEntityFeatureUnit = 0x02;
constexpr uint8_t kEntityClock = 0x04;

uint32_t gSampleRate = CFG_TUD_AUDIO_FUNC_1_SAMPLE_RATE;
uint8_t gClockValid = 1;
int8_t gMute[CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX + 1] = {0};
int16_t gVolume[CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX + 1] = {0};  // 1/256 dB units
volatile bool gStreaming = false;
constexpr uint8_t kAudioInEpNum = 3;  // EP 0x83, see usb_descriptors.c

// Host volume range: -40 dB .. +20 dB in 1 dB steps (UAC2 units are 1/256 dB).
constexpr int16_t kVolMin = -40 * 256;
constexpr int16_t kVolMax = 20 * 256;
constexpr int16_t kVolRes = 256;

void apply_host_controls() {
    mic::set_host_mute(gMute[0] || gMute[1]);
    mic::set_host_volume_db((gVolume[0] + gVolume[1]) / 256.0f);
}

}  // namespace

bool streaming() { return gStreaming; }
bool host_muted() { return gMute[0] || gMute[1]; }

void task() {
    if (!gStreaming || !tud_audio_mounted()) {
        mic::output_discard_all();
        return;
    }
    // Move whatever core 1 produced into TinyUSB's FIFO; it paces the actual sending.
    int16_t buf[96];
    while (true) {
        const int n = mic::output_peek(buf, 96);
        if (n <= 0) break;
        const uint16_t written = tud_audio_write(buf, static_cast<uint16_t>(n * 2));
        mic::output_consume(written / 2);
        if (written < n * 2) break;  // FIFO full
    }
}

}  // namespace usb_audio

extern "C" {

bool tud_audio_set_itf_cb(uint8_t rhport, tusb_control_request_t const *p_request) {
    (void)rhport;
    const uint8_t itf = tu_u16_low(p_request->wIndex);
    const uint8_t alt = tu_u16_low(p_request->wValue);
    (void)itf;
    usb_audio::gStreaming = alt != 0;
    return true;
}

bool tud_audio_set_itf_close_EP_cb(uint8_t rhport, tusb_control_request_t const *p_request) {
    (void)rhport;
    (void)p_request;
    usb_audio::gStreaming = false;
    // RP2040 workaround: TinyUSB keeps ISO endpoints allocated across alt-setting changes and does
    // not cancel the packet that is already queued. When the host selects alt 1 again, TinyUSB
    // queues a new packet, the driver sees the buffer still marked AVAILABLE and calls panic(),
    // which froze the whole board (USB network included). Cancel the queued packet here.
    const uint32_t irq = save_and_disable_interrupts();
    usb_dpram->ep_buf_ctrl[usb_audio::kAudioInEpNum].in = 0;
    usb_hw->buf_status = 1u << (usb_audio::kAudioInEpNum * 2);  // write 1 clears the IN buffer status bit
    restore_interrupts(irq);
    return true;
}

bool tud_audio_set_req_entity_cb(uint8_t rhport, tusb_control_request_t const *p_request, uint8_t *pBuff) {
    (void)rhport;
    const uint8_t channel = TU_U16_LOW(p_request->wValue);
    const uint8_t ctrlSel = TU_U16_HIGH(p_request->wValue);
    const uint8_t entity = TU_U16_HIGH(p_request->wIndex);
    TU_VERIFY(p_request->bRequest == AUDIO_CS_REQ_CUR);
    TU_VERIFY(channel <= CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX);

    if (entity == usb_audio::kEntityFeatureUnit) {
        if (ctrlSel == AUDIO_FU_CTRL_MUTE) {
            TU_VERIFY(p_request->wLength == sizeof(audio_control_cur_1_t));
            usb_audio::gMute[channel] = ((audio_control_cur_1_t *)pBuff)->bCur;
            usb_audio::apply_host_controls();
            return true;
        }
        if (ctrlSel == AUDIO_FU_CTRL_VOLUME) {
            TU_VERIFY(p_request->wLength == sizeof(audio_control_cur_2_t));
            int16_t v = static_cast<int16_t>(((audio_control_cur_2_t *)pBuff)->bCur);
            if (v < usb_audio::kVolMin) v = usb_audio::kVolMin;
            if (v > usb_audio::kVolMax) v = usb_audio::kVolMax;
            usb_audio::gVolume[channel] = v;
            usb_audio::apply_host_controls();
            return true;
        }
    }
    if (entity == usb_audio::kEntityClock && ctrlSel == AUDIO_CS_CTRL_SAM_FREQ) {
        // Fixed 48 kHz clock: accept only that.
        TU_VERIFY(p_request->wLength == sizeof(audio_control_cur_4_t));
        return ((audio_control_cur_4_t *)pBuff)->bCur == static_cast<int32_t>(usb_audio::gSampleRate);
    }
    return false;
}

bool tud_audio_get_req_entity_cb(uint8_t rhport, tusb_control_request_t const *p_request) {
    const uint8_t channel = TU_U16_LOW(p_request->wValue);
    const uint8_t ctrlSel = TU_U16_HIGH(p_request->wValue);
    const uint8_t entity = TU_U16_HIGH(p_request->wIndex);
    TU_VERIFY(channel <= CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_TX);

    if (entity == usb_audio::kEntityInputTerminal && ctrlSel == AUDIO_TE_CTRL_CONNECTOR) {
        audio_desc_channel_cluster_t ret;
        ret.bNrChannels = 1;
        ret.bmChannelConfig = (audio_channel_config_t)0;
        ret.iChannelNames = 0;
        return tud_audio_buffer_and_schedule_control_xfer(rhport, p_request, &ret, sizeof(ret));
    }

    if (entity == usb_audio::kEntityFeatureUnit) {
        if (ctrlSel == AUDIO_FU_CTRL_MUTE) {
            return tud_control_xfer(rhport, p_request, &usb_audio::gMute[channel], 1);
        }
        if (ctrlSel == AUDIO_FU_CTRL_VOLUME) {
            if (p_request->bRequest == AUDIO_CS_REQ_CUR) {
                return tud_control_xfer(rhport, p_request, &usb_audio::gVolume[channel], sizeof(int16_t));
            }
            if (p_request->bRequest == AUDIO_CS_REQ_RANGE) {
                audio_control_range_2_n_t(1) ret;
                ret.wNumSubRanges = 1;
                ret.subrange[0].bMin = usb_audio::kVolMin;
                ret.subrange[0].bMax = usb_audio::kVolMax;
                ret.subrange[0].bRes = usb_audio::kVolRes;
                return tud_audio_buffer_and_schedule_control_xfer(rhport, p_request, &ret, sizeof(ret));
            }
        }
        return false;
    }

    if (entity == usb_audio::kEntityClock) {
        if (ctrlSel == AUDIO_CS_CTRL_SAM_FREQ) {
            if (p_request->bRequest == AUDIO_CS_REQ_CUR) {
                // Must go through this helper so TinyUSB learns the rate for its flow control.
                audio_control_cur_4_t cur = {static_cast<int32_t>(usb_audio::gSampleRate)};
                return tud_audio_buffer_and_schedule_control_xfer(rhport, p_request, &cur, sizeof(cur));
            }
            if (p_request->bRequest == AUDIO_CS_REQ_RANGE) {
                audio_control_range_4_n_t(1) range;
                range.wNumSubRanges = 1;
                range.subrange[0].bMin = static_cast<int32_t>(usb_audio::gSampleRate);
                range.subrange[0].bMax = static_cast<int32_t>(usb_audio::gSampleRate);
                range.subrange[0].bRes = 0;
                return tud_audio_buffer_and_schedule_control_xfer(rhport, p_request, &range, sizeof(range));
            }
        }
        if (ctrlSel == AUDIO_CS_CTRL_CLK_VALID) {
            return tud_control_xfer(rhport, p_request, &usb_audio::gClockValid, sizeof(usb_audio::gClockValid));
        }
    }
    return false;
}

}  // extern "C"
