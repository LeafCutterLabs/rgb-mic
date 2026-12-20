#include "webapp.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "board.hpp"
#include "class/net/net_device.h"
#include "dhserver.h"
#include "dnserver.h"
#include "lwip/apps/fs.h"
#include "lwip/apps/httpd.h"
#include "lwip/etharp.h"
#include "lwip/init.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "lwip/timeouts.h"
#include "mic.hpp"
#include "usb_audio.hpp"
#include "pico/stdlib.h"
#include "led_status.hpp"
#include "mode.hpp"
#include "ptt.hpp"
#include "tusb.h"
#include "ws2812.hpp"

namespace webapp {
namespace {

constexpr size_t kJsonBufferSize = 4096;
char gJsonBuffer[kJsonBufferSize]{};

struct netif gNetif;
extern "C" uint8_t tud_network_mac_address[6];
extern "C" void webconfig_usb_descriptors_init(void);

#define INIT_IP4(a, b, c, d) \
    { PP_HTONL(LWIP_MAKEU32(a, b, c, d)) }

const ip4_addr_t kDeviceIp = INIT_IP4(192, 168, 7, 1);
const ip4_addr_t kNetmask = INIT_IP4(255, 255, 255, 0);
const ip4_addr_t kGateway = INIT_IP4(0, 0, 0, 0);

dhcp_entry_t gDhcpEntries[] = {
    {{0}, INIT_IP4(192, 168, 7, 2), 24 * 60 * 60},
    {{0}, INIT_IP4(192, 168, 7, 3), 24 * 60 * 60},
    {{0}, INIT_IP4(192, 168, 7, 4), 24 * 60 * 60},
};

const dhcp_config_t gDhcpConfig = {
    INIT_IP4(0, 0, 0, 0),
    67,
    INIT_IP4(192, 168, 7, 1),
    "rgbmic.usb",
    TU_ARRAY_SIZE(gDhcpEntries),
    gDhcpEntries,
};

const char *status_text(const mic::Stats &s) {
    if (s.blocks == 0) {
        return "no_samples";       // PIO not delivering data
    }
    if (s.distinctBits == 0) {
        if (s.maxSample == 0) return "stuck_low";   // DOUT always 0: no mic data
        if (s.minSample == -1) return "stuck_high"; // DOUT always 1
        return "stuck";
    }
    return "ok";
}

// The USB mic's next packet is queued from tud_task(), so it must run at least once per 1 ms
// USB frame. Building this JSON (float printf on a Cortex-M0+) takes several ms, which caused
// ~1 ms audio dropouts on every page poll in v11. Keep USB serviced between the pieces.
static void usb_keepalive() {
    tud_task();
    usb_audio::task();
}

void build_mic_json(char *buffer, size_t size, bool includeWave) {
    static mic::Stats s;
    mic::latest(s);
    const mic::Settings cfg = mic::settings();
    int used = 0;
    auto add = [&](int n) {
        if (n > 0) used += n;
        if (static_cast<size_t>(used) >= size) used = static_cast<int>(size) - 1;
        usb_keepalive();
    };
    add(std::snprintf(buffer + used, size - used,
        "{\"status\":\"%s\",\"blocks\":%lu,\"rms\":%.1f,\"peak\":%.1f,\"voiceRms\":%.1f,\"voicePeak\":%.1f,",
        status_text(s), static_cast<unsigned long>(s.blocks),
        static_cast<double>(s.rmsDbfs), static_cast<double>(s.peakDbfs),
        static_cast<double>(s.voiceRmsDbfs), static_cast<double>(s.voicePeakDbfs)));
    add(std::snprintf(buffer + used, size - used,
        "\"speechBand\":%.1f,\"hum\":%.1f,\"outRms\":%.1f,\"outPeak\":%.1f,\"gain\":%.1f,\"speech\":%.1f,\"gateOpen\":%s,",
        static_cast<double>(s.speechBandDbfs), static_cast<double>(s.humDbfs),
        static_cast<double>(s.outRmsDbfs), static_cast<double>(s.outPeakDbfs),
        static_cast<double>(s.gainDb), static_cast<double>(s.speechDbfs), s.gateOpen ? "true" : "false"));
    add(std::snprintf(buffer + used, size - used,
        "\"fw\":\"%s\",\"wdReset\":%s,\"mode\":\"setup\",\"saved\":%s,\"floor\":%.1f,\"openAt\":%.1f,\"usb\":%s,\"live\":%s,\"wispr\":%s,\"dropped\":%lu,",
        RGB_MIC_FW_VERSION, mode::rebooted_after_freeze() ? "true" : "false",
        mode::settings_were_saved() ? "true" : "false",
        static_cast<double>(s.noiseFloorDbfs), static_cast<double>(s.gateOpenAtDbfs),
        usb_audio::streaming() ? "true" : "false", ptt::live() ? "true" : "false", ptt::dictating() ? "true" : "false", static_cast<unsigned long>(s.dropped)));
    add(std::snprintf(buffer + used, size - used,
        "\"dc\":%ld,\"min\":%ld,\"max\":%ld,\"rate\":%u,\"uptime\":%lu,"
        "\"pins\":{\"clk\":%u,\"data\":%u},\"led\":%s,\"preview\":%s,",
        static_cast<long>(s.dc), static_cast<long>(s.minSample), static_cast<long>(s.maxSample),
        board::MIC_SAMPLE_RATE, static_cast<unsigned long>(to_ms_since_boot(get_absolute_time()) / 1000),
        board::MIC_CLK_PIN, board::MIC_DATA_PIN,
        led_status::enabled() ? "true" : "false",
        led_status::preview() ? "true" : "false"));
    add(std::snprintf(buffer + used, size - used,
        "\"cfg\":{\"agc\":%s,\"gate\":%s,\"target\":%.0f,\"maxGain\":%.0f,\"gateDb\":%.0f,\"gateFloor\":%.0f,\"hum\":%s,\"hold\":%.0f,\"startGain\":%.1f,\"margin\":%.0f},\"dspLoad\":%.0f,",
        cfg.agc ? "true" : "false", cfg.gate ? "true" : "false", static_cast<double>(cfg.targetDb),
        static_cast<double>(cfg.maxGainDb), static_cast<double>(cfg.gateDb), static_cast<double>(cfg.gateFloorDb),
        cfg.humFilter ? "true" : "false", static_cast<double>(cfg.gateHoldMs), static_cast<double>(cfg.startGainDb), static_cast<double>(cfg.floorMarginDb),
        static_cast<double>(s.dspLoadPct)));
    const ptt::KeyConfig kc = ptt::keys();
    add(std::snprintf(buffer + used, size - used,
        "\"brightness\":%u,\"micLed\":{\"trig\":%u,\"eff\":%u,\"r\":%u,\"g\":%u,\"b\":%u,\"r2\":%u,\"g2\":%u,\"b2\":%u},\"keys\":[",
        kc.brightness, kc.micTrigger, kc.micEffect, kc.micR, kc.micG, kc.micB, kc.micR2, kc.micG2, kc.micB2));
    for (int i = 0; i < 4; ++i) {
        const ptt::KeySlot &k = kc.sw[i];
        char esc[ptt::kMacroLen * 2 + 1];
        size_t ei = 0;
        for (size_t j = 0; k.macro[j] && ei + 2 < sizeof(esc); ++j) {
            const char ch = k.macro[j];
            if (ch == '\"' || ch == '\\') {
                esc[ei++] = '\\';
                esc[ei++] = ch;
            } else if (static_cast<unsigned char>(ch) >= 0x20) {
                esc[ei++] = ch;
            }
        }
        esc[ei] = '\0';
        add(std::snprintf(buffer + used, size - used,
            "%s{\"act\":%u,\"trig\":%u,\"eff\":%u,\"r\":%u,\"g\":%u,\"b\":%u,\"r2\":%u,\"g2\":%u,\"b2\":%u,\"p\":%s,\"m\":\"%s\"}",
            i ? "," : "", k.action, k.ledTrigger, k.ledEffect, k.r, k.g, k.b, k.r2, k.g2, k.b2,
            ptt::pressed(i) ? "true" : "false", esc));
    }
    add(std::snprintf(buffer + used, size - used, "],\"wave\":["));
    if (includeWave) {
        // Fast integer formatting for the 128 waveform samples (avoids 128 snprintf calls on M0+).
        auto append_i16 = [&](int16_t val) {
            if (static_cast<size_t>(used) + 8 >= size) return;
            int v = val;
            if (v < 0) {
                buffer[used++] = '-';
                v = -v;
            }
            char tmp[6];
            int len = 0;
            do {
                tmp[len++] = static_cast<char>('0' + (v % 10));
                v /= 10;
            } while (v > 0);
            while (len > 0) buffer[used++] = tmp[--len];
        };
        for (int i = 0; i < mic::kWaveSamples && static_cast<size_t>(used) < size - 10; ++i) {
            if (i) buffer[used++] = ',';
            append_i16(s.wave[i]);
        }
        usb_keepalive();
    }
    if (static_cast<size_t>(used) < size - 3) {
        buffer[used++] = ']';
        buffer[used++] = '}';
        buffer[used] = '\0';
    }
}

err_t linkoutput_fn(struct netif *netif, struct pbuf *p) {
    (void)netif;
    const uint32_t startMs = to_ms_since_boot(get_absolute_time());
    for (;;) {
        if (!tud_ready()) {
            return ERR_USE;
        }
        if (tud_network_can_xmit(p->tot_len)) {
            tud_network_xmit(p, 0);
            return ERR_OK;
        }
        if (to_ms_since_boot(get_absolute_time()) - startMs >= 200) {
            return ERR_TIMEOUT;
        }
        mode::service();
        tud_task();
        usb_audio::task();
    }
}

err_t ip4_output_fn(struct netif *netif, struct pbuf *p, const ip4_addr_t *addr) {
    return etharp_output(netif, p, addr);
}

err_t netif_init_cb(struct netif *netif) {
    netif->mtu = CFG_TUD_NET_MTU;
    netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_LINK_UP | NETIF_FLAG_UP;
    netif->state = nullptr;
    netif->name[0] = 'R';
    netif->name[1] = 'M';
    netif->linkoutput = linkoutput_fn;
    netif->output = ip4_output_fn;
    return ERR_OK;
}

bool dns_query_proc(const char *name, ip4_addr_t *addr) {
    if (!addr || !name) {
        return false;
    }
    *addr = kDeviceIp;
    return true;
}

void init_usb_network() {
    webconfig_usb_descriptors_init();

    tusb_rhport_init_t dev_init{};
    dev_init.role = TUSB_ROLE_DEVICE;
    dev_init.speed = TUSB_SPEED_AUTO;
    tusb_init(BOARD_TUD_RHPORT, &dev_init);

    lwip_init();
    std::memset(&gNetif, 0, sizeof(gNetif));
    std::memcpy(gNetif.hwaddr, tud_network_mac_address, sizeof(tud_network_mac_address));
    gNetif.hwaddr_len = sizeof(tud_network_mac_address);
    gNetif.hwaddr[5] ^= 0x01;
    netif_add(&gNetif, &kDeviceIp, &kNetmask, &kGateway, nullptr, netif_init_cb, ethernet_input);
    netif_set_default(&gNetif);
    netif_set_link_up(&gNetif);
    netif_set_up(&gNetif);

    while (!netif_is_up(&gNetif)) {
        tud_task();
        sys_check_timeouts();
    }
    while (dhserv_init(&gDhcpConfig) != ERR_OK) {
        sleep_ms(10);
    }
    while (dnserv_init(IP_ADDR_ANY, 53, dns_query_proc) != ERR_OK) {
        sleep_ms(10);
    }
}

}  // namespace

static void service_traffic();

void run() {
    ws2812::init();
    ws2812::set_rgb(0, 0, 0);
    init_usb_network();
    httpd_init();

    while (true) {
        mode::service();
        tud_task();
        service_traffic();
        sys_check_timeouts();
        usb_audio::task();
        led_status::update(true);
    }
}

// Received frames are queued here and handed to lwIP from the main loop (not from inside
// tud_task), so lwIP replies never re-enter TinyUSB. Same pattern as TinyUSB's own example.
// Received frames are copied into a small queue and handed to lwIP from the main loop (never
// from inside tud_task). v13 held a single frame and made TinyUSB drop everything else until it
// was processed; right after plug-in Windows bursts setup traffic (DHCP, ARP, mDNS, LLMNR,
// NetBIOS, SSDP...), so the page's TCP packets were dropped and the browser stalled on
// retransmit timeouts for ~30 s.
constexpr int kRxQueue = 16;
static struct pbuf *gRxQueue[kRxQueue];
static volatile uint32_t gRxHead = 0;  // pushed by tud_network_recv_cb
static volatile uint32_t gRxTail = 0;  // popped by service_traffic

extern "C" bool tud_network_recv_cb(const uint8_t *src, uint16_t size) {
    if (size && gRxHead - gRxTail < kRxQueue) {
        struct pbuf *p = pbuf_alloc(PBUF_RAW, size, PBUF_POOL);
        if (p) {
            pbuf_take(p, src, size);
            gRxQueue[gRxHead % kRxQueue] = p;
            gRxHead = gRxHead + 1;
        }
    }
    // The frame is copied (or dropped when the queue is full): returning false makes TinyUSB
    // re-arm the endpoint at once for the next frame.
    return false;
}

static void service_traffic() {
    for (int n = 0; n < kRxQueue && gRxTail != gRxHead; ++n) {
        struct pbuf *p = gRxQueue[gRxTail % kRxQueue];
        gRxTail = gRxTail + 1;
        if (gNetif.input(p, &gNetif) != ERR_OK) {
            pbuf_free(p);
        }
    }
}

extern "C" uint16_t tud_network_xmit_cb(uint8_t *dst, void *ref, uint16_t arg) {
    // 'arg' is whatever we passed to tud_network_xmit (0), not a length: copy the whole frame.
    (void)arg;
    struct pbuf *p = static_cast<struct pbuf *>(ref);
    return static_cast<uint16_t>(pbuf_copy_partial(p, dst, p->tot_len, 0));
}

extern "C" void tud_network_init_cb(void) {
    while (gRxTail != gRxHead) {
        pbuf_free(gRxQueue[gRxTail % kRxQueue]);
        gRxTail = gRxTail + 1;
    }
}

// POST /led.cgi   body "on=1" | "on=0"
// POST /voice.cgi body "agc=1&gate=1&target=-20&maxGain=40&gateDb=-64&gateFloor=-20" (any subset)
static char gPostBody[512];
static size_t gPostLen = 0;
static int gPostKind = 0;  // 1 = led, 2 = voice, 3 = micmode, 4 = keys

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static bool post_str_field(const char *name, char *out, size_t outSize) {
    char key[24];
    std::snprintf(key, sizeof(key), "%s=", name);
    const char *p = gPostBody;
    const size_t klen = std::strlen(key);
    while ((p = std::strstr(p, key)) != nullptr) {
        if (p == gPostBody || p[-1] == '&') {
            p += klen;
            size_t oi = 0;
            while (*p && *p != '&' && oi + 1 < outSize) {
                if (*p == '+') {
                    out[oi++] = ' ';
                    ++p;
                } else if (*p == '%' && p[1] && p[2]) {
                    const int hi = hex_val(p[1]);
                    const int lo = hex_val(p[2]);
                    if (hi >= 0 && lo >= 0) {
                        out[oi++] = static_cast<char>((hi << 4) | lo);
                        p += 3;
                        continue;
                    }
                    out[oi++] = *p++;
                } else {
                    out[oi++] = *p++;
                }
            }
            out[oi] = '\0';
            return true;
        }
        p += klen;
    }
    return false;
}

static bool post_field(const char *name, float &out) {
    char key[24];
    std::snprintf(key, sizeof(key), "%s=", name);
    const char *p = gPostBody;
    const size_t klen = std::strlen(key);
    while ((p = std::strstr(p, key)) != nullptr) {
        if (p == gPostBody || p[-1] == '&') {
            out = std::strtof(p + klen, nullptr);
            return true;
        }
        p += klen;
    }
    return false;
}

extern "C" err_t httpd_post_begin(void *connection, const char *uri, const char *http_request,
                                  u16_t http_request_len, int content_len, char *response_uri,
                                  u16_t response_uri_len, u8_t *post_auto_wnd) {
    (void)connection;
    (void)http_request;
    (void)http_request_len;
    (void)content_len;
    (void)post_auto_wnd;
    gPostLen = 0;
    gPostKind = std::strcmp(uri, "/led.cgi") == 0 ? 1
              : std::strcmp(uri, "/voice.cgi") == 0 ? 2
              : std::strcmp(uri, "/micmode.cgi") == 0 ? 3
              : std::strcmp(uri, "/keys.cgi") == 0 ? 4
              : std::strcmp(uri, "/save.cgi") == 0 ? 5
              : std::strcmp(uri, "/bootsel.cgi") == 0 ? 6 : 0;
    std::snprintf(response_uri, response_uri_len, "/mic.json");
    return gPostKind ? ERR_OK : ERR_VAL;
}

extern "C" err_t httpd_post_receive_data(void *connection, struct pbuf *p) {
    (void)connection;
    if (!p) {
        return ERR_OK;
    }
    const size_t room = sizeof(gPostBody) - 1 - gPostLen;
    const size_t n = p->tot_len < room ? p->tot_len : room;
    pbuf_copy_partial(p, gPostBody + gPostLen, static_cast<u16_t>(n), 0);
    gPostLen += n;
    pbuf_free(p);
    return ERR_OK;
}

extern "C" void httpd_post_finished(void *connection, char *response_uri, u16_t response_uri_len) {
    (void)connection;
    gPostBody[gPostLen] = '\0';
    if (gPostKind == 1) {
        led_status::set_enabled(std::strstr(gPostBody, "on=1") != nullptr);
    } else if (gPostKind == 2) {
        mic::Settings cfg = mic::settings();
        float v;
        if (post_field("agc", v)) cfg.agc = v != 0.0f;
        if (post_field("gate", v)) cfg.gate = v != 0.0f;
        if (post_field("target", v)) cfg.targetDb = v;
        if (post_field("maxGain", v)) cfg.maxGainDb = v;
        if (post_field("gateDb", v)) cfg.gateDb = v;
        if (post_field("gateFloor", v)) cfg.gateFloorDb = v;
        if (post_field("hum", v)) cfg.humFilter = v != 0.0f;
        if (post_field("hold", v)) cfg.gateHoldMs = v;
        if (post_field("startGain", v)) cfg.startGainDb = v;
        if (post_field("margin", v)) cfg.floorMarginDb = v;
        if (post_field("src", v)) cfg.source = v;
        mic::set_settings(cfg);
    } else if (gPostKind == 3) {
        mode::request_switch(mode::Mode::Mic);  // saves settings, reboots into mic mode
    } else if (gPostKind == 4) {
        float v;
        auto clamp255 = [](float x) -> uint8_t {
            return x < 0.0f ? 0 : (x > 255.0f ? 255 : static_cast<uint8_t>(x + 0.5f));
        };
        if (post_field("reset", v) && v != 0.0f) {
            ptt::set_keys(ptt::default_keys());
        } else if (post_field("preview", v)) {
            led_status::set_preview(v != 0.0f);
        } else if (post_field("bright", v)) {
            ptt::KeyConfig kc = ptt::keys();
            kc.brightness = v < 0.0f ? 0 : (v > 100.0f ? 100 : static_cast<uint8_t>(v + 0.5f));
            ptt::set_keys(kc);
        } else if (post_field("mic", v) && v != 0.0f) {
            ptt::KeyConfig kc = ptt::keys();
            if (post_field("trig", v)) kc.micTrigger = clamp255(v);
            if (post_field("eff", v)) kc.micEffect = clamp255(v);
            if (post_field("r", v)) kc.micR = clamp255(v);
            if (post_field("g", v)) kc.micG = clamp255(v);
            if (post_field("b", v)) kc.micB = clamp255(v);
            if (post_field("r2", v)) kc.micR2 = clamp255(v);
            if (post_field("g2", v)) kc.micG2 = clamp255(v);
            if (post_field("b2", v)) kc.micB2 = clamp255(v);
            ptt::set_keys(kc);
        } else if (post_field("sw", v)) {
            const int idx = static_cast<int>(v);
            if (idx >= 0 && idx < 4) {
                ptt::KeyConfig kc = ptt::keys();
                ptt::KeySlot &slot = kc.sw[idx];
                if (post_field("act", v)) slot.action = clamp255(v);
                if (post_field("trig", v)) slot.ledTrigger = clamp255(v);
                if (post_field("eff", v)) slot.ledEffect = clamp255(v);
                if (post_field("r", v)) slot.r = clamp255(v);
                if (post_field("g", v)) slot.g = clamp255(v);
                if (post_field("b", v)) slot.b = clamp255(v);
                if (post_field("r2", v)) slot.r2 = clamp255(v);
                if (post_field("g2", v)) slot.g2 = clamp255(v);
                if (post_field("b2", v)) slot.b2 = clamp255(v);
                char macroBuf[ptt::kMacroLen];
                if (post_str_field("macro", macroBuf, sizeof(macroBuf))) {
                    std::strncpy(slot.macro, macroBuf, ptt::kMacroLen - 1);
                    slot.macro[ptt::kMacroLen - 1] = '\0';
                }
                ptt::set_keys(kc);
            }
        }
    } else if (gPostKind == 5) {
        mode::save_now();  // saves settings to flash without leaving setup mode
    } else if (gPostKind == 6) {
        mode::request_bootsel();  // reboot into RPI-RP2 USB flash drive for UF2 updates
    }
    std::snprintf(response_uri, response_uri_len, "/mic.json");
}

extern "C" int fs_open_custom(struct fs_file *file, const char *name) {
    if (!file || !name) {
        return 0;
    }
    std::memset(file, 0, sizeof(*file));
    const bool wantWave = std::strcmp(name, "/micw.json") == 0;
    if (!wantWave && std::strcmp(name, "/mic.json") != 0) {
        return 0;
    }
    build_mic_json(gJsonBuffer, sizeof(gJsonBuffer), wantWave);
    file->data = gJsonBuffer;
    file->len = static_cast<int>(std::strlen(gJsonBuffer));
    file->index = file->len;
    file->flags = 0;
    return 1;
}

extern "C" void fs_close_custom(struct fs_file *file) {
    (void)file;
}

}  // namespace webapp
