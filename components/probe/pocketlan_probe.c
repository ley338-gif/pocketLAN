#include "pocketlan/probe.h"

#include "pocketlan/ethernet.h"
#include "pocketlan/lldp.h"
#include "pocketlan/lldp_format.h"
#include "pocketlan/lldp_neighbor_state.h"
#include "pocketlan/lldp_tlv.h"
#include "pocketlan/transport.h"

#define POCKETLAN_ETH_HEADER_LEN 14
#define POCKETLAN_STATS_PERIOD_S 30

static pocketlan_neighbor_state_t s_state;
static bool s_debug_enabled;
static uint32_t s_last_stats_print_s;
/* Updated by pocketlan_probe_tick(), read by pocketlan_probe_on_lldp_frame()
 * so LLDP-arrival events can time-stamp themselves without this module
 * pulling in an ESP-IDF timer header directly (see docs/LLDP.md). */
static uint32_t s_now_s;

static void print_id_block(const char *label, const pocketlan_lldp_id_t *id)
{
    char formatted[96];
    pocketlan_lldp_format_id(id, formatted, sizeof(formatted));
    pocketlan_transport_printf("%s:\n  %s\n\n", label, formatted);
}

static void print_neighbor(const pocketlan_lldp_neighbor_t *n)
{
    pocketlan_transport_printf("================================\n");
    pocketlan_transport_printf("PocketLAN LLDP Neighbor\n");
    pocketlan_transport_printf("================================\n\n");

    print_id_block("Chassis ID", &n->chassis_id);

    if (n->has_system_name) {
        pocketlan_transport_printf("System Name:\n  %s\n\n", n->system_name);
    }
    if (n->has_system_desc) {
        pocketlan_transport_printf("System Description:\n  %s\n\n", n->system_desc);
    }

    print_id_block("Port ID", &n->port_id);

    if (n->has_port_desc) {
        pocketlan_transport_printf("Port Description:\n  %s\n\n", n->port_desc);
    }

    if (n->mgmt_addr.present) {
        char addr[48];
        pocketlan_lldp_format_mgmt_addr(&n->mgmt_addr, addr, sizeof(addr));
        pocketlan_transport_printf("Management Address:\n  %s\n\n", addr);
    }

    if (n->has_ttl) {
        pocketlan_transport_printf("TTL:\n  %u seconds\n\n", (unsigned)n->ttl);
    }

    if (n->vlan.pvid_present || n->vlan.vlan_name_present) {
        pocketlan_transport_printf("VLAN:\n");
        if (n->vlan.pvid_present) {
            pocketlan_transport_printf("  PVID: %u\n", (unsigned)n->vlan.pvid);
        }
        if (n->vlan.vlan_name_present) {
            pocketlan_transport_printf("  Name (VLAN %u): %s\n",
                                        (unsigned)n->vlan.vlan_name_vlan_id, n->vlan.vlan_name);
        }
        pocketlan_transport_printf("\n");
    }

    pocketlan_transport_printf("================================\n");
}

static void print_raw_tlvs(const uint8_t *lldpdu, size_t len)
{
    pocketlan_transport_printf("LLDP TLVs:\n");
    size_t offset = 0;
    pocketlan_lldp_tlv_t tlv;
    for (;;) {
        pocketlan_tlv_iter_result_t r = pocketlan_lldp_tlv_next(lldpdu, len, &offset, &tlv);
        if (r != POCKETLAN_TLV_ITER_TLV) {
            break;
        }
        pocketlan_transport_printf("Type=%u Length=%u\n", tlv.type, tlv.length);
    }
}

void pocketlan_probe_init(void)
{
    pocketlan_neighbor_state_init(&s_state);
    s_debug_enabled = false;
    s_last_stats_print_s = 0;
}

void pocketlan_probe_set_debug(bool enabled)
{
    s_debug_enabled = enabled;
}

bool pocketlan_probe_get_neighbor(pocketlan_lldp_neighbor_t *out)
{
    if (!s_state.active) {
        return false;
    }
    *out = s_state.neighbor;
    return true;
}

void pocketlan_probe_on_lldp_frame(const uint8_t *frame, size_t len, void *user_ctx)
{
    (void)user_ctx;

    if (frame == NULL || len <= POCKETLAN_ETH_HEADER_LEN) {
        return; /* not even a full Ethernet header + 1 byte payload */
    }

    const uint8_t *lldpdu = frame + POCKETLAN_ETH_HEADER_LEN;
    size_t lldpdu_len = len - POCKETLAN_ETH_HEADER_LEN;

    pocketlan_lldp_neighbor_t neighbor;
    pocketlan_lldp_parse_status_t status = pocketlan_lldp_parse(lldpdu, lldpdu_len, &neighbor);

    if (s_debug_enabled) {
        pocketlan_transport_printf("[debug] LLDP frame: %u bytes, parse status=%d\n",
                                    (unsigned)len, (int)status);
        print_raw_tlvs(lldpdu, lldpdu_len);
    }

    if (status != POCKETLAN_LLDP_OK) {
        /* Malformed/incomplete LLDPDU: discard silently in normal mode,
         * already logged above in debug mode. Never crash on bad input. */
        return;
    }

    pocketlan_neighbor_event_t event = pocketlan_neighbor_state_update(&s_state, &neighbor, s_now_s);

    if (event == POCKETLAN_NEIGHBOR_EVENT_NEW || event == POCKETLAN_NEIGHBOR_EVENT_CHANGED || s_debug_enabled) {
        print_neighbor(&neighbor);
    }
}

void pocketlan_probe_tick(uint32_t now_s)
{
    s_now_s = now_s;

    pocketlan_neighbor_event_t event = pocketlan_neighbor_state_tick(&s_state, now_s);
    if (event == POCKETLAN_NEIGHBOR_EVENT_EXPIRED) {
        pocketlan_transport_printf("LLDP neighbor expired\n");
    }

    if (now_s - s_last_stats_print_s >= POCKETLAN_STATS_PERIOD_S) {
        s_last_stats_print_s = now_s;
        pocketlan_eth_stats_t stats;
        pocketlan_eth_get_stats(&stats);
        pocketlan_transport_printf("\nRX statistics:\n");
        pocketlan_transport_printf("ARP: %u\n", (unsigned)stats.rx_arp);
        pocketlan_transport_printf("IPv4: %u\n", (unsigned)stats.rx_ipv4);
        pocketlan_transport_printf("IPv6: %u\n", (unsigned)stats.rx_ipv6);
        pocketlan_transport_printf("LLDP: %u\n", (unsigned)stats.rx_lldp);
        pocketlan_transport_printf("(total RX frame count and \"Other\" EtherTypes are not measured "
                                    "by this build - see docs/ETHERNET.md)\n\n");
    }
}
