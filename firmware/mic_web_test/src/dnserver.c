#include "dnserver.h"

#define DNS_MAX_HOST_NAME_LEN 128

static struct udp_pcb *pcb = NULL;
static dns_query_proc_t query_proc = NULL;

#pragma pack(push, 1)
typedef struct {
#if BYTE_ORDER == LITTLE_ENDIAN
    uint8_t rd : 1;
    uint8_t tc : 1;
    uint8_t aa : 1;
    uint8_t opcode : 4;
    uint8_t qr : 1;
    uint8_t rcode : 4;
    uint8_t z : 3;
    uint8_t ra : 1;
#else
    uint8_t qr : 1;
    uint8_t opcode : 4;
    uint8_t aa : 1;
    uint8_t tc : 1;
    uint8_t rd : 1;
    uint8_t ra : 1;
    uint8_t z : 3;
    uint8_t rcode : 4;
#endif
} dns_header_flags_t;

typedef struct {
    uint16_t id;
    dns_header_flags_t flags;
    uint16_t n_record[4];
} dns_header_t;

typedef struct {
    uint16_t name;
    uint16_t type;
    uint16_t klass;
    uint32_t ttl;
    uint16_t len;
    uint32_t addr;
} dns_answer_t;
#pragma pack(pop)

typedef struct {
    char name[DNS_MAX_HOST_NAME_LEN];
    uint16_t type;
    uint16_t klass;
} dns_query_t;

static uint16_t get_uint16(const uint8_t *bytes) {
    uint16_t result;
    memcpy(&result, bytes, sizeof(result));
    return result;
}

static int parse_query(void *data, int size, dns_query_t *query) {
    int len = 0;
    int labels = 0;
    uint8_t *ptr = (uint8_t *) data;

    while (true) {
        if (size <= 0) {
            return -1;
        }
        const uint8_t label_len = *ptr++;
        size--;
        if (label_len == 0) {
            break;
        }
        if (labels > 0) {
            if (len == DNS_MAX_HOST_NAME_LEN) {
                return -2;
            }
            query->name[len++] = '.';
        }
        if (label_len > size || len + label_len >= DNS_MAX_HOST_NAME_LEN) {
            return -1;
        }
        memcpy(&query->name[len], ptr, label_len);
        len += label_len;
        ptr += label_len;
        size -= label_len;
        labels++;
    }

    if (size < 4) {
        return -1;
    }
    query->name[len] = 0;
    query->type = get_uint16(ptr);
    ptr += 2;
    query->klass = get_uint16(ptr);
    ptr += 2;
    return (int) (ptr - (uint8_t *) data);
}

static void udp_recv_proc(void *arg, struct udp_pcb *upcb, struct pbuf *p, const ip_addr_t *addr, u16_t port) {
    (void) arg;

    if (p->len <= sizeof(dns_header_t)) {
        pbuf_free(p);
        return;
    }

    dns_header_t *header = (dns_header_t *) p->payload;
    if (header->flags.qr != 0 || ntohs(header->n_record[0]) != 1) {
        pbuf_free(p);
        return;
    }

    dns_query_t query;
    int len = parse_query(header + 1, p->len - (int) sizeof(dns_header_t), &query);
    if (len < 0) {
        pbuf_free(p);
        return;
    }

    ip4_addr_t host_addr;
    if (!query_proc || !query_proc(query.name, &host_addr)) {
        pbuf_free(p);
        return;
    }

    len += sizeof(dns_header_t);
    struct pbuf *reply = pbuf_alloc(PBUF_TRANSPORT, len + (int) sizeof(dns_answer_t), PBUF_POOL);
    if (!reply) {
        pbuf_free(p);
        return;
    }

    memcpy(reply->payload, p->payload, len);
    header = (dns_header_t *) reply->payload;
    header->flags.qr = 1;
    header->n_record[1] = htons(1);

    dns_answer_t *answer = (dns_answer_t *) ((uint8_t *) reply->payload + len);
    answer->name = htons(0xC00C);
    answer->type = htons(1);
    answer->klass = htons(1);
    answer->ttl = htonl(32);
    answer->len = htons(4);
    answer->addr = host_addr.addr;

    udp_sendto(upcb, reply, addr, port);
    pbuf_free(reply);
    pbuf_free(p);
}

err_t dnserv_init(const ip_addr_t *bind, uint16_t port, dns_query_proc_t qp) {
    udp_init();
    dnserv_free();
    pcb = udp_new();
    if (!pcb) {
        return ERR_MEM;
    }
    const err_t err = udp_bind(pcb, bind, port);
    if (err != ERR_OK) {
        dnserv_free();
        return err;
    }
    udp_recv(pcb, udp_recv_proc, NULL);
    query_proc = qp;
    return ERR_OK;
}

void dnserv_free(void) {
    if (!pcb) {
        return;
    }
    udp_remove(pcb);
    pcb = NULL;
}
