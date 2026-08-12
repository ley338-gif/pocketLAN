/*
 * Single-neighbor LLDP state tracking (Phase 6).
 *
 * PocketLAN's Ethernet probe is normally connected to exactly one upstream
 * switch port, so we track exactly one "current" neighbor rather than a
 * table. This module decides when the neighbor is worth re-printing: on
 * first sight, on a meaningful change, or on TTL expiry - not on every
 * repeated LLDPDU (switches typically retransmit every 30s unchanged).
 */
#ifndef POCKETLAN_LLDP_NEIGHBOR_STATE_H
#define POCKETLAN_LLDP_NEIGHBOR_STATE_H

#include <stdint.h>

#include "pocketlan/lldp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    POCKETLAN_NEIGHBOR_EVENT_NONE = 0,    /* refreshed, nothing new to report */
    POCKETLAN_NEIGHBOR_EVENT_NEW,         /* first neighbor ever seen */
    POCKETLAN_NEIGHBOR_EVENT_CHANGED,     /* identity/content differs from before */
    POCKETLAN_NEIGHBOR_EVENT_EXPIRED,     /* previous neighbor's TTL ran out */
} pocketlan_neighbor_event_t;

typedef struct {
    bool active;
    pocketlan_lldp_neighbor_t neighbor;
    uint32_t received_at_s; /* monotonic seconds timestamp of last (re)receipt */
} pocketlan_neighbor_state_t;

void pocketlan_neighbor_state_init(pocketlan_neighbor_state_t *state);

/*
 * Feed a freshly parsed, valid LLDPDU (caller must have checked
 * pocketlan_lldp_parse() returned POCKETLAN_LLDP_OK) into the state
 * machine. now_s is a monotonically increasing seconds counter (e.g.
 * esp_timer_get_time() / 1000000 or a plain uptime counter).
 */
pocketlan_neighbor_event_t pocketlan_neighbor_state_update(pocketlan_neighbor_state_t *state,
                                                             const pocketlan_lldp_neighbor_t *new_neighbor,
                                                             uint32_t now_s);

/*
 * Call periodically (e.g. once per second) so TTL expiry is detected even
 * when no new LLDPDU ever arrives again. Returns EXPIRED exactly once per
 * expiry event.
 */
pocketlan_neighbor_event_t pocketlan_neighbor_state_tick(pocketlan_neighbor_state_t *state, uint32_t now_s);

#ifdef __cplusplus
}
#endif

#endif /* POCKETLAN_LLDP_NEIGHBOR_STATE_H */
