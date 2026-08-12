/*
 * PocketLAN LLDP data model + parser.
 *
 * Pure C99, no ESP-IDF dependency, so it is unit-testable on a host
 * compiler (see test/lldp_parser). Every field-extraction path is bounds
 * checked; malformed or unknown TLVs never cause an out-of-bounds access
 * and never abort the parse of the rest of the frame.
 */
#ifndef POCKETLAN_LLDP_H
#define POCKETLAN_LLDP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pocketlan/lldp_tlv.h"

#ifdef __cplusplus
extern "C" {
#endif

#define POCKETLAN_LLDP_ETHERTYPE 0x88CCu

/* Destination MAC of the standard "nearest bridge" LLDP multicast group. */
#define POCKETLAN_LLDP_DEST_MAC {0x01, 0x80, 0xC2, 0x00, 0x00, 0x0E}

#define POCKETLAN_LLDP_ID_MAX        32  /* raw chassis/port ID bytes kept */
#define POCKETLAN_LLDP_STR_MAX       64  /* system name / descriptions, bounded+truncated */
#define POCKETLAN_LLDP_MGMT_ADDR_MAX 16  /* fits IPv6; IPv4 uses 4 of it */
#define POCKETLAN_LLDP_VLAN_NAME_MAX 33  /* IEEE 802.1Q VLAN name <= 32 octets + NUL */

typedef struct {
    uint8_t subtype;
    uint8_t value[POCKETLAN_LLDP_ID_MAX];
    uint8_t value_len;   /* bytes actually stored (<= POCKETLAN_LLDP_ID_MAX) */
    bool truncated;       /* true if the real TLV carried more than value_len bytes */
} pocketlan_lldp_id_t;

typedef struct {
    bool present;
    uint16_t capabilities; /* bitmap, IEEE 802.1AB Table 8-4 */
    uint16_t enabled;
} pocketlan_lldp_caps_t;

typedef struct {
    bool present;
    uint8_t subtype;      /* IANA Address Family Number, e.g. 1=IPv4, 2=IPv6 */
    uint8_t addr[POCKETLAN_LLDP_MGMT_ADDR_MAX];
    uint8_t addr_len;
} pocketlan_lldp_mgmt_addr_t;

typedef struct {
    bool pvid_present;
    uint16_t pvid;

    bool vlan_name_present;
    uint16_t vlan_name_vlan_id;
    char vlan_name[POCKETLAN_LLDP_VLAN_NAME_MAX];
} pocketlan_lldp_vlan_info_t;

typedef struct {
    bool valid; /* true only if all mandatory TLVs (chassis/port/ttl) parsed */

    pocketlan_lldp_id_t chassis_id;
    pocketlan_lldp_id_t port_id;

    bool has_ttl;
    uint16_t ttl;

    bool has_port_desc;
    char port_desc[POCKETLAN_LLDP_STR_MAX];

    bool has_system_name;
    char system_name[POCKETLAN_LLDP_STR_MAX];

    bool has_system_desc;
    char system_desc[POCKETLAN_LLDP_STR_MAX];

    pocketlan_lldp_caps_t capabilities;
    pocketlan_lldp_mgmt_addr_t mgmt_addr;
    pocketlan_lldp_vlan_info_t vlan;

    uint16_t tlv_count; /* number of non-End TLVs seen, for RAW/DEBUG dump */
} pocketlan_lldp_neighbor_t;

typedef enum {
    POCKETLAN_LLDP_OK = 0,
    /* NULL args or a zero-length buffer. */
    POCKETLAN_LLDP_ERR_INVALID_ARGS,
    /* A TLV header/length was inconsistent with the buffer bounds, or an
     * End-of-LLDPDU TLV had nonzero length. The frame must be discarded. */
    POCKETLAN_LLDP_ERR_MALFORMED_TLV,
    /* All TLVs parsed cleanly but Chassis ID / Port ID / TTL were not all
     * present, so this is not a usable LLDPDU. */
    POCKETLAN_LLDP_ERR_MISSING_MANDATORY,
} pocketlan_lldp_parse_status_t;

/*
 * Parse an LLDPDU (the Ethernet payload after the 0x88CC EtherType, i.e.
 * NOT including the Ethernet header) into *out.
 *
 * On any return value other than POCKETLAN_LLDP_OK, *out is still fully
 * initialized (zeroed) and safe to read, but out->valid is false and the
 * frame should be treated as malformed/discarded by the caller.
 */
pocketlan_lldp_parse_status_t pocketlan_lldp_parse(const uint8_t *lldpdu,
                                                    size_t len,
                                                    pocketlan_lldp_neighbor_t *out);

#ifdef __cplusplus
}
#endif

#endif /* POCKETLAN_LLDP_H */
