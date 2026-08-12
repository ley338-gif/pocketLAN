/*
 * PocketLAN probe orchestration: wires captured Ethernet frames into the
 * LLDP parser, tracks neighbor state, and formats human-readable output.
 * See Phase 5/6 of the task brief and docs/LLDP.md.
 */
#ifndef POCKETLAN_PROBE_H
#define POCKETLAN_PROBE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pocketlan/lldp.h"

#ifdef __cplusplus
extern "C" {
#endif

void pocketlan_probe_init(void);

/* Matches pocketlan_eth_lldp_frame_cb_t - register directly with
 * pocketlan_eth_init(). `frame` includes the 14-byte Ethernet header. */
void pocketlan_probe_on_lldp_frame(const uint8_t *frame, size_t len, void *user_ctx);

/* Call once per second (or thereabouts) from app_main()'s loop for TTL
 * expiry detection and periodic RX-statistics printing. */
void pocketlan_probe_tick(uint32_t now_s);

/* RAW/DEBUG mode (Phase 5): when enabled, every accepted LLDP frame also
 * dumps its raw TLV type/length sequence, and neighbor info reprints even
 * without a NEW/CHANGED event. */
void pocketlan_probe_set_debug(bool enabled);

/* Minimal read-only snapshot for the UART transport spike (see
 * docs/UART_TRANSPORT.md, GET_LLDP_NEIGHBOR). Copies the current neighbor
 * state (if any) into *out and returns true, or returns false (leaving
 * *out untouched) if no neighbor is currently active - does not change
 * pocketlan_neighbor_state_t or the LLDP parser in any way. */
bool pocketlan_probe_get_neighbor(pocketlan_lldp_neighbor_t *out);

#ifdef __cplusplus
}
#endif

#endif /* POCKETLAN_PROBE_H */
