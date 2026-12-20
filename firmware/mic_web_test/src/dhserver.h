/*
 * Adapted from TinyUSB's MIT-licensed networking helpers.
 */
#ifndef RWC_DHSERVER_H
#define RWC_DHSERVER_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "lwip/err.h"
#include "lwip/udp.h"
#include "netif/etharp.h"

typedef struct dhcp_entry {
    uint8_t mac[6];
    ip4_addr_t addr;
    uint32_t lease;
} dhcp_entry_t;

typedef struct dhcp_config {
    ip4_addr_t router;
    uint16_t port;
    ip4_addr_t dns;
    const char *domain;
    int num_entry;
    dhcp_entry_t *entries;
} dhcp_config_t;

#ifdef __cplusplus
extern "C" {
#endif
err_t dhserv_init(const dhcp_config_t *config);
void dhserv_free(void);
#ifdef __cplusplus
}
#endif

#endif
