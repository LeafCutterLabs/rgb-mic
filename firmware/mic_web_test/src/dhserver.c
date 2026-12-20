#include "dhserver.h"

#define DHCP_DISCOVER 1
#define DHCP_OFFER 2
#define DHCP_REQUEST 3
#define DHCP_ACK 5

enum dhcp_options {
    DHCP_SUBNETMASK = 1,
    DHCP_ROUTER = 3,
    DHCP_DNSSERVER = 6,
    DHCP_DNSDOMAIN = 15,
    DHCP_IPADDRESS = 50,
    DHCP_LEASETIME = 51,
    DHCP_MESSAGETYPE = 53,
    DHCP_SERVERID = 54,
    DHCP_END = 255
};

typedef struct {
    uint8_t dp_op;
    uint8_t dp_htype;
    uint8_t dp_hlen;
    uint8_t dp_hops;
    uint32_t dp_xid;
    uint16_t dp_secs;
    uint16_t dp_flags;
    uint8_t dp_ciaddr[4];
    uint8_t dp_yiaddr[4];
    uint8_t dp_siaddr[4];
    uint8_t dp_giaddr[4];
    uint8_t dp_chaddr[16];
    uint8_t dp_legacy[192];
    uint8_t dp_magic[4];
    uint8_t dp_options[275];
} dhcp_packet_t;

static dhcp_packet_t dhcp_data;
static struct udp_pcb *pcb = NULL;
static const dhcp_config_t *config = NULL;
static const char magic_cookie[] = {0x63, 0x82, 0x53, 0x63};

static ip4_addr_t get_ip(const uint8_t *bytes) {
    ip4_addr_t result;
    memcpy(&result, bytes, sizeof(result));
    return result;
}

static void set_ip(uint8_t *bytes, ip4_addr_t value) {
    memcpy(bytes, &value.addr, sizeof(value.addr));
}

static dhcp_entry_t *entry_by_ip(ip4_addr_t ip) {
    for (int i = 0; i < config->num_entry; ++i) {
        if (config->entries[i].addr.addr == ip.addr) {
            return &config->entries[i];
        }
    }
    return NULL;
}

static dhcp_entry_t *entry_by_mac(uint8_t *mac) {
    for (int i = 0; i < config->num_entry; ++i) {
        if (memcmp(config->entries[i].mac, mac, 6) == 0) {
            return &config->entries[i];
        }
    }
    return NULL;
}

static bool is_vacant(dhcp_entry_t *entry) {
    static const uint8_t zero_mac[6] = {0};
    return memcmp(zero_mac, entry->mac, 6) == 0;
}

static dhcp_entry_t *vacant_address(void) {
    for (int i = 0; i < config->num_entry; ++i) {
        if (is_vacant(&config->entries[i])) {
            return &config->entries[i];
        }
    }
    return NULL;
}

static void free_entry(dhcp_entry_t *entry) {
    memset(entry->mac, 0, 6);
}

static uint8_t *find_option(uint8_t *attrs, int size, uint8_t option) {
    int i = 0;
    while ((i + 1) < size) {
        const int next = i + attrs[i + 1] + 2;
        if (next > size) {
            return NULL;
        }
        if (attrs[i] == option) {
            return attrs + i;
        }
        i = next;
    }
    return NULL;
}

static int fill_options(void *dest, uint8_t message_type, const char *domain, ip4_addr_t dns, int lease_time,
                        ip4_addr_t server_id, ip4_addr_t router, ip4_addr_t subnet) {
    uint8_t *ptr = (uint8_t *) dest;
    *ptr++ = DHCP_MESSAGETYPE;
    *ptr++ = 1;
    *ptr++ = message_type;

    *ptr++ = DHCP_SERVERID;
    *ptr++ = 4;
    set_ip(ptr, server_id);
    ptr += 4;

    *ptr++ = DHCP_LEASETIME;
    *ptr++ = 4;
    *ptr++ = (lease_time >> 24) & 0xFF;
    *ptr++ = (lease_time >> 16) & 0xFF;
    *ptr++ = (lease_time >> 8) & 0xFF;
    *ptr++ = lease_time & 0xFF;

    *ptr++ = DHCP_SUBNETMASK;
    *ptr++ = 4;
    set_ip(ptr, subnet);
    ptr += 4;

    if (router.addr != 0) {
        *ptr++ = DHCP_ROUTER;
        *ptr++ = 4;
        set_ip(ptr, router);
        ptr += 4;
    }

    if (domain != NULL) {
        const int len = (int) strlen(domain);
        *ptr++ = DHCP_DNSDOMAIN;
        *ptr++ = len;
        memcpy(ptr, domain, len);
        ptr += len;
    }

    if (dns.addr != 0) {
        *ptr++ = DHCP_DNSSERVER;
        *ptr++ = 4;
        set_ip(ptr, dns);
        ptr += 4;
    }

    *ptr++ = DHCP_END;
    return (int) (ptr - (uint8_t *) dest);
}

static void udp_recv_proc(void *arg, struct udp_pcb *upcb, struct pbuf *p, const ip_addr_t *addr, u16_t port) {
    (void) arg;
    (void) addr;

    struct netif *netif = netif_get_by_index(p->if_idx);
    if (!netif) {
        pbuf_free(p);
        return;
    }

    unsigned packet_length = p->len;
    if (packet_length > sizeof(dhcp_data)) {
        packet_length = sizeof(dhcp_data);
    }
    memcpy(&dhcp_data, p->payload, packet_length);

    uint8_t *ptr = find_option(dhcp_data.dp_options, sizeof(dhcp_data.dp_options), DHCP_MESSAGETYPE);
    if (!ptr) {
        pbuf_free(p);
        return;
    }

    dhcp_entry_t *entry = NULL;
    struct pbuf *reply = NULL;

    switch (ptr[2]) {
        case DHCP_DISCOVER:
            entry = entry_by_mac(dhcp_data.dp_chaddr);
            if (!entry) {
                entry = vacant_address();
            }
            if (!entry) {
                break;
            }
            dhcp_data.dp_op = 2;
            dhcp_data.dp_secs = 0;
            dhcp_data.dp_flags = 0;
            set_ip(dhcp_data.dp_yiaddr, entry->addr);
            memcpy(dhcp_data.dp_magic, magic_cookie, sizeof(magic_cookie));
            memset(dhcp_data.dp_options, 0, sizeof(dhcp_data.dp_options));
            fill_options(dhcp_data.dp_options, DHCP_OFFER, config->domain, config->dns, entry->lease,
                         *netif_ip4_addr(netif), config->router, *netif_ip4_netmask(netif));
            reply = pbuf_alloc(PBUF_TRANSPORT, sizeof(dhcp_data), PBUF_POOL);
            if (!reply) {
                break;
            }
            memcpy(reply->payload, &dhcp_data, sizeof(dhcp_data));
            udp_sendto(upcb, reply, IP_ADDR_BROADCAST, port);
            pbuf_free(reply);
            break;

        case DHCP_REQUEST:
            ptr = find_option(dhcp_data.dp_options, sizeof(dhcp_data.dp_options), DHCP_IPADDRESS);
            if (!ptr || ptr[1] != 4) {
                break;
            }
            ptr += 2;
            entry = entry_by_mac(dhcp_data.dp_chaddr);
            if (entry) {
                free_entry(entry);
            }
            entry = entry_by_ip(get_ip(ptr));
            if (!entry || !is_vacant(entry)) {
                break;
            }
            memcpy(dhcp_data.dp_yiaddr, ptr, 4);
            dhcp_data.dp_op = 2;
            dhcp_data.dp_secs = 0;
            dhcp_data.dp_flags = 0;
            memcpy(dhcp_data.dp_magic, magic_cookie, sizeof(magic_cookie));
            memset(dhcp_data.dp_options, 0, sizeof(dhcp_data.dp_options));
            fill_options(dhcp_data.dp_options, DHCP_ACK, config->domain, config->dns, entry->lease,
                         *netif_ip4_addr(netif), config->router, *netif_ip4_netmask(netif));
            reply = pbuf_alloc(PBUF_TRANSPORT, sizeof(dhcp_data), PBUF_POOL);
            if (!reply) {
                break;
            }
            memcpy(entry->mac, dhcp_data.dp_chaddr, 6);
            memcpy(reply->payload, &dhcp_data, sizeof(dhcp_data));
            udp_sendto(upcb, reply, IP_ADDR_BROADCAST, port);
            pbuf_free(reply);
            break;

        default:
            break;
    }

    pbuf_free(p);
}

err_t dhserv_init(const dhcp_config_t *c) {
    udp_init();
    dhserv_free();
    pcb = udp_new();
    if (!pcb) {
        return ERR_MEM;
    }
    const err_t err = udp_bind(pcb, IP_ADDR_ANY, c->port);
    if (err != ERR_OK) {
        dhserv_free();
        return err;
    }
    udp_recv(pcb, udp_recv_proc, NULL);
    config = c;
    return ERR_OK;
}

void dhserv_free(void) {
    if (!pcb) {
        return;
    }
    udp_remove(pcb);
    pcb = NULL;
}
