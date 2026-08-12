#include "pocketlan/lldp_neighbor_state.h"

#include <string.h>

static bool id_equal(const pocketlan_lldp_id_t *a, const pocketlan_lldp_id_t *b)
{
    return a->subtype == b->subtype &&
           a->value_len == b->value_len &&
           memcmp(a->value, b->value, a->value_len) == 0;
}

static bool identity_equal(const pocketlan_lldp_neighbor_t *a, const pocketlan_lldp_neighbor_t *b)
{
    if (!id_equal(&a->chassis_id, &b->chassis_id)) {
        return false;
    }
    if (!id_equal(&a->port_id, &b->port_id)) {
        return false;
    }
    if (a->has_port_desc != b->has_port_desc ||
        (a->has_port_desc && strcmp(a->port_desc, b->port_desc) != 0)) {
        return false;
    }
    if (a->has_system_name != b->has_system_name ||
        (a->has_system_name && strcmp(a->system_name, b->system_name) != 0)) {
        return false;
    }
    if (a->has_system_desc != b->has_system_desc ||
        (a->has_system_desc && strcmp(a->system_desc, b->system_desc) != 0)) {
        return false;
    }
    if (a->mgmt_addr.present != b->mgmt_addr.present) {
        return false;
    }
    if (a->mgmt_addr.present &&
        (a->mgmt_addr.subtype != b->mgmt_addr.subtype ||
         a->mgmt_addr.addr_len != b->mgmt_addr.addr_len ||
         memcmp(a->mgmt_addr.addr, b->mgmt_addr.addr, a->mgmt_addr.addr_len) != 0)) {
        return false;
    }
    if (a->vlan.pvid_present != b->vlan.pvid_present ||
        (a->vlan.pvid_present && a->vlan.pvid != b->vlan.pvid)) {
        return false;
    }
    if (a->vlan.vlan_name_present != b->vlan.vlan_name_present ||
        (a->vlan.vlan_name_present &&
         (a->vlan.vlan_name_vlan_id != b->vlan.vlan_name_vlan_id ||
          strcmp(a->vlan.vlan_name, b->vlan.vlan_name) != 0))) {
        return false;
    }
    return true;
}

void pocketlan_neighbor_state_init(pocketlan_neighbor_state_t *state)
{
    memset(state, 0, sizeof(*state));
}

pocketlan_neighbor_event_t pocketlan_neighbor_state_update(pocketlan_neighbor_state_t *state,
                                                             const pocketlan_lldp_neighbor_t *new_neighbor,
                                                             uint32_t now_s)
{
    if (!state->active) {
        state->neighbor = *new_neighbor;
        state->active = true;
        state->received_at_s = now_s;
        return POCKETLAN_NEIGHBOR_EVENT_NEW;
    }

    bool changed = !identity_equal(&state->neighbor, new_neighbor);
    state->neighbor = *new_neighbor;
    state->received_at_s = now_s;

    return changed ? POCKETLAN_NEIGHBOR_EVENT_CHANGED : POCKETLAN_NEIGHBOR_EVENT_NONE;
}

pocketlan_neighbor_event_t pocketlan_neighbor_state_tick(pocketlan_neighbor_state_t *state, uint32_t now_s)
{
    if (!state->active) {
        return POCKETLAN_NEIGHBOR_EVENT_NONE;
    }
    if (!state->neighbor.has_ttl) {
        return POCKETLAN_NEIGHBOR_EVENT_NONE;
    }

    uint32_t age_s = now_s - state->received_at_s; /* wraps safely for uint32_t monotonic counters */
    if (age_s >= state->neighbor.ttl) {
        state->active = false;
        return POCKETLAN_NEIGHBOR_EVENT_EXPIRED;
    }
    return POCKETLAN_NEIGHBOR_EVENT_NONE;
}
