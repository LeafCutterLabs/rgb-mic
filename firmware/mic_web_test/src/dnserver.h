/*
 * Adapted from TinyUSB's MIT-licensed networking helpers.
 */
#ifndef RWC_DNSERVER_H
#define RWC_DNSERVER_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "lwip/def.h"
#include "lwip/err.h"
#include "lwip/udp.h"
#include "netif/etharp.h"

typedef bool (*dns_query_proc_t)(const char *name, ip4_addr_t *addr);

#ifdef __cplusplus
extern "C" {
#endif
err_t dnserv_init(const ip_addr_t *bind, uint16_t port, dns_query_proc_t query_proc);
void dnserv_free(void);
#ifdef __cplusplus
}
#endif

#endif
