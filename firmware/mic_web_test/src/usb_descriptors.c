// USB descriptors: composite of a USB network (for the web page) and a USB microphone.
// Config 1: RNDIS + UAC2 mic (Windows). Config 2: CDC-ECM + UAC2 mic (macOS/Linux).
// Network is RNDIS/ECM because Windows 10's UsbNcm driver fails to start (Code 10, 0xC0000483).
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "pico/unique_id.h"
#include "tusb.h"

#define USB_VID 0xCafe
// v17 added a keyboard interface, so both PIDs moved on (Windows caches the interface layout per PID).
#define USB_PID 0x4A24      // setup mode: network + microphone + keyboard
#define USB_PID_MIC 0x4A25  // mic mode: microphone + keyboard

extern bool rgb_mic_mode_is_mic(void);

enum {
    STRID_LANGID = 0,
    STRID_MANUFACTURER,
    STRID_PRODUCT,
    STRID_SERIAL,
    STRID_NET_INTERFACE,
    STRID_MAC,
    STRID_AUDIO,
    STRID_KEYS,
    STRID_COUNT
};

enum {
    ITF_NUM_CDC = 0,
    ITF_NUM_CDC_DATA,
    ITF_NUM_AUDIO_CONTROL,
    ITF_NUM_AUDIO_STREAMING,
    ITF_NUM_HID,
    ITF_NUM_TOTAL
};

enum { CONFIG_ID_RNDIS = 0, CONFIG_ID_ECM = 1, CONFIG_ID_COUNT };

#define EPNUM_NET_NOTIF 0x81
#define EPNUM_NET_OUT 0x02
#define EPNUM_NET_IN 0x82
#define EPNUM_AUDIO_IN 0x83
#define EPNUM_HID 0x84

static const uint8_t desc_hid_report[] = {TUD_HID_REPORT_DESC_KEYBOARD()};

const uint8_t *tud_hid_descriptor_report_cb(uint8_t instance) {
    (void) instance;
    return desc_hid_report;
}

uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type,
                               uint8_t *buffer, uint16_t reqlen) {
    (void) instance; (void) report_id; (void) report_type; (void) buffer; (void) reqlen;
    return 0;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id, hid_report_type_t report_type,
                           uint8_t const *buffer, uint16_t bufsize) {
    (void) instance; (void) report_id; (void) report_type; (void) buffer; (void) bufsize;
}

#define HID_DESCRIPTOR(itf)                                                                     \
    TUD_HID_DESCRIPTOR(itf, STRID_KEYS, HID_ITF_PROTOCOL_NONE, sizeof(desc_hid_report), EPNUM_HID, \
                       CFG_TUD_HID_EP_BUFSIZE, 10)

static tusb_desc_device_t const desc_device_mic = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = USB_PID_MIC,
    .bcdDevice = 0x0100,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1
};

static tusb_desc_device_t const desc_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = USB_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = STRID_MANUFACTURER,
    .iProduct = STRID_PRODUCT,
    .iSerialNumber = STRID_SERIAL,
    .bNumConfigurations = CONFIG_ID_COUNT
};

uint8_t tud_network_mac_address[6] = {0x02, 0x52, 0x50, 0x32, 0x34, 0x00};

#define AUDIO_DESCRIPTOR                                                                       \
    TUD_AUDIO_MIC_ONE_CH_DESCRIPTOR(ITF_NUM_AUDIO_CONTROL, STRID_AUDIO,                        \
                                    CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_TX,                \
                                    CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_TX * 8,            \
                                    EPNUM_AUDIO_IN, CFG_TUD_AUDIO_EP_SZ_IN)

static const uint8_t rndis_configuration[] = {
    TUD_CONFIG_DESCRIPTOR(CONFIG_ID_RNDIS + 1, ITF_NUM_TOTAL, 0,
                          TUD_CONFIG_DESC_LEN + TUD_RNDIS_DESC_LEN + TUD_AUDIO_MIC_ONE_CH_DESC_LEN + TUD_HID_DESC_LEN, 0, 100),
    TUD_RNDIS_DESCRIPTOR(ITF_NUM_CDC, STRID_NET_INTERFACE, EPNUM_NET_NOTIF, 8,
                         EPNUM_NET_OUT, EPNUM_NET_IN, CFG_TUD_NET_ENDPOINT_SIZE),
    AUDIO_DESCRIPTOR,
    HID_DESCRIPTOR(ITF_NUM_HID),
};

static const uint8_t ecm_configuration[] = {
    TUD_CONFIG_DESCRIPTOR(CONFIG_ID_ECM + 1, ITF_NUM_TOTAL, 0,
                          TUD_CONFIG_DESC_LEN + TUD_CDC_ECM_DESC_LEN + TUD_AUDIO_MIC_ONE_CH_DESC_LEN + TUD_HID_DESC_LEN, 0, 100),
    TUD_CDC_ECM_DESCRIPTOR(ITF_NUM_CDC, STRID_NET_INTERFACE, STRID_MAC, EPNUM_NET_NOTIF, 64,
                           EPNUM_NET_OUT, EPNUM_NET_IN, CFG_TUD_NET_ENDPOINT_SIZE, CFG_TUD_NET_MTU),
    AUDIO_DESCRIPTOR,
    HID_DESCRIPTOR(ITF_NUM_HID),
};

// Mic mode: audio control = interface 0, audio streaming = interface 1 (EP 0x83), keyboard = 2.
static const uint8_t mic_configuration[] = {
    TUD_CONFIG_DESCRIPTOR(1, 3, 0, TUD_CONFIG_DESC_LEN + TUD_AUDIO_MIC_ONE_CH_DESC_LEN + TUD_HID_DESC_LEN, 0, 100),
    TUD_AUDIO_MIC_ONE_CH_DESCRIPTOR(0, STRID_AUDIO, CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_TX,
                                    CFG_TUD_AUDIO_FUNC_1_N_BYTES_PER_SAMPLE_TX * 8, EPNUM_AUDIO_IN,
                                    CFG_TUD_AUDIO_EP_SZ_IN),
    HID_DESCRIPTOR(2),
};

static const uint8_t *const configuration_arr[CONFIG_ID_COUNT] = {
    [CONFIG_ID_RNDIS] = rndis_configuration,
    [CONFIG_ID_ECM] = ecm_configuration,
};

static const char *string_desc_arr[STRID_COUNT] = {
    (const char[]) {0x09, 0x04},
    "LeafCutterLabs",
    "RGB MIC",
    NULL,
    "RGB MIC USB Network",
    NULL,
    "RGB MIC Voice",
    "RGB MIC Button"
};

static uint16_t desc_str[33];
static bool mac_initialized = false;

void webconfig_usb_descriptors_init(void) {
    if (mac_initialized) {
        return;
    }
    pico_unique_board_id_t id;
    pico_get_unique_board_id(&id);
    tud_network_mac_address[1] = id.id[2];
    tud_network_mac_address[2] = id.id[3];
    tud_network_mac_address[3] = id.id[4];
    tud_network_mac_address[4] = id.id[5];
    tud_network_mac_address[5] = id.id[6];
    mac_initialized = true;
}

const uint8_t *tud_descriptor_device_cb(void) {
    return rgb_mic_mode_is_mic() ? (const uint8_t *) &desc_device_mic : (const uint8_t *) &desc_device;
}

const uint8_t *tud_descriptor_configuration_cb(uint8_t index) {
    if (rgb_mic_mode_is_mic()) {
        return index == 0 ? mic_configuration : NULL;
    }
    return (index < CONFIG_ID_COUNT) ? configuration_arr[index] : NULL;
}

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void) langid;
    webconfig_usb_descriptors_init();

    unsigned chr_count = 0;
    switch (index) {
        case STRID_LANGID:
            memcpy(&desc_str[1], string_desc_arr[0], 2);
            chr_count = 1;
            break;
        case STRID_SERIAL: {
            char serial[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
            pico_get_unique_board_id_string(serial, sizeof(serial));
            chr_count = (unsigned) strlen(serial);
            for (unsigned i = 0; i < chr_count; ++i) {
                desc_str[1 + i] = serial[i];
            }
            break;
        }
        case STRID_MAC:
            for (unsigned i = 0; i < sizeof(tud_network_mac_address); ++i) {
                desc_str[1 + chr_count++] = "0123456789ABCDEF"[(tud_network_mac_address[i] >> 4) & 0xF];
                desc_str[1 + chr_count++] = "0123456789ABCDEF"[tud_network_mac_address[i] & 0xF];
            }
            break;
        default: {
            if (index >= STRID_COUNT) {
                return NULL;
            }
            const char *str = string_desc_arr[index];
            chr_count = (unsigned) strlen(str);
            if (chr_count > 32) {
                chr_count = 32;
            }
            for (unsigned i = 0; i < chr_count; ++i) {
                desc_str[1 + i] = str[i];
            }
            break;
        }
    }

    desc_str[0] = (uint16_t) ((TUSB_DESC_STRING << 8) | (2 * chr_count + 2));
    return desc_str;
}
