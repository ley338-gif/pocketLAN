/*
 * PocketLAN Ethernet bring-up for the Waveshare ESP32-P4-ETH
 * board (internal EMAC + IP101 PHY over RMII). See docs/HARDWARE.md for
 * the pin/PHY facts this component is built on, and docs/ETHERNET.md for
 * the raw-frame-capture design (L2TAP for LLDP, lwIP stats for the other
 * EtherType counters).
 *
 * This header is ESP-IDF specific (esp_err_t) on purpose - unlike
 * pocketlan/lldp.h, there is no requirement for this layer to be
 * host-testable.
 */
#ifndef POCKETLAN_ETHERNET_H
#define POCKETLAN_ETHERNET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_netif_ip_addr.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Debug counters, Phase 2 of the task brief. ARP/IPv4/IPv6 are sourced
 * from lwIP's own stats counters (frames actually delivered to the IP
 * stack); LLDP is an exact count from the dedicated L2TAP capture path.
 * There is intentionally no "Other"/raw-total counter - see
 * docs/ETHERNET.md "Known limitations" for why. */
typedef struct {
    uint32_t rx_arp;
    uint32_t rx_ipv4;
    uint32_t rx_ipv6;
    uint32_t rx_lldp;
} pocketlan_eth_stats_t;

/*
 * Called from the L2TAP reader task whenever a complete Ethernet frame
 * with EtherType 0x88CC (LLDP) is captured. `frame` points to the full
 * frame including the 14-byte Ethernet header (dst MAC, src MAC,
 * EtherType) - the callback is responsible for stripping it before
 * handing the rest to pocketlan_lldp_parse(). The buffer is only valid
 * for the duration of the callback.
 */
typedef void (*pocketlan_eth_lldp_frame_cb_t)(const uint8_t *frame, size_t len, void *user_ctx);

/*
 * Bring up Ethernet: install the MAC/PHY driver, attach esp_netif for
 * DHCP, register event handlers that log link/IP state (Phase 1), and
 * start the L2TAP-based LLDP capture task (Phase 2/3). Safe to call once
 * from app_main().
 */
esp_err_t pocketlan_eth_init(pocketlan_eth_lldp_frame_cb_t lldp_cb, void *user_ctx);

/*
 * Call periodically (e.g. once per second) from the main task loop.
 * ETH/IP event handlers only record that an event happened (see
 * docs/ETHERNET.md "sys_evt stack overflow" for why); this function does
 * the actual esp_eth_ioctl() calls and logging for whatever happened since
 * the last call, on the caller's (much larger) stack instead of sys_evt's.
 */
void pocketlan_eth_service(void);

/* True once ETHERNET_EVENT_CONNECTED has fired and no DISCONNECTED/STOP
 * has followed it. */
bool pocketlan_eth_link_is_up(void);

/* Station MAC address, valid after pocketlan_eth_init() returns ESP_OK. */
void pocketlan_eth_get_mac(uint8_t mac_out[6]);

void pocketlan_eth_get_stats(pocketlan_eth_stats_t *out);

/* Minimal read-only snapshot for the UART transport spike (see
 * docs/UART_TRANSPORT.md, GET_STATUS). Sourced from the same state
 * pocketlan_eth_service() already logs - no new ioctl/DHCP/event-handler
 * logic added, this only exposes what's already tracked internally. */
typedef struct {
    bool link_up;
    uint32_t speed_mbps; /* 0 if unknown (link down or not yet measured) */
    bool duplex_full;    /* only meaningful when link_up is true */
    bool has_ip;          /* false until IP_EVENT_ETH_GOT_IP has fired since the last link-up */
    esp_ip4_addr_t ip;
    esp_ip4_addr_t gateway;
} pocketlan_eth_link_info_t;

void pocketlan_eth_get_link_info(pocketlan_eth_link_info_t *out);

#ifdef __cplusplus
}
#endif

#endif /* POCKETLAN_ETHERNET_H */
