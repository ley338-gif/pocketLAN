#include "pocketlan/lldp.h"

#include <string.h>

static const uint8_t IEEE_8021_OUI[3] = {0x00, 0x80, 0xC2};

static void copy_bounded_string(const uint8_t *value, uint16_t length, char *dst, size_t dst_cap)
{
    if (dst_cap == 0) {
        return;
    }
    size_t n = length;
    if (n > dst_cap - 1) {
        n = dst_cap - 1;
    }
    if (n > 0) {
        memcpy(dst, value, n);
    }
    dst[n] = '\0';
}

static void parse_id(const pocketlan_lldp_tlv_t *tlv, pocketlan_lldp_id_t *out)
{
    memset(out, 0, sizeof(*out));
    out->subtype = tlv->value[0];

    size_t raw_len = (size_t)tlv->length - 1;
    const uint8_t *raw = tlv->value + 1;

    size_t cap = sizeof(out->value);
    size_t n = raw_len;
    if (n > cap) {
        n = cap;
        out->truncated = true;
    }
    if (n > 0) {
        memcpy(out->value, raw, n);
    }
    out->value_len = (uint8_t)n;
}

static void parse_capabilities(const pocketlan_lldp_tlv_t *tlv, pocketlan_lldp_caps_t *out)
{
    if (tlv->length < 4) {
        return; /* malformed for this TLV type only; skip, don't abort the PDU */
    }
    out->capabilities = ((uint16_t)tlv->value[0] << 8) | tlv->value[1];
    out->enabled = ((uint16_t)tlv->value[2] << 8) | tlv->value[3];
    out->present = true;
}

static void parse_mgmt_addr(const pocketlan_lldp_tlv_t *tlv, pocketlan_lldp_mgmt_addr_t *out)
{
    size_t len = tlv->length;
    const uint8_t *v = tlv->value;

    if (len < 1) {
        return;
    }
    uint8_t addr_str_len = v[0]; /* includes the subtype byte + address bytes */
    if (addr_str_len < 1) {
        return;
    }
    size_t need = (size_t)1 + addr_str_len;
    if (len < need) {
        return; /* declared address string longer than the TLV itself */
    }

    uint8_t subtype = v[1];
    size_t addr_bytes = (size_t)addr_str_len - 1;
    const uint8_t *addr_ptr = v + 2;

    /* Validate the fixed-size fields that follow the address so we only
     * trust structurally-consistent Management Address TLVs, even though
     * we don't expose the interface-numbering / OID fields ourselves. */
    size_t rest_off = (size_t)1 + addr_str_len; /* interface numbering subtype */
    if (len < rest_off + 1 /* if numbering subtype */ + 4 /* if number */ + 1 /* oid len */) {
        return;
    }
    uint8_t oid_len = v[rest_off + 1 + 4];
    if (len < rest_off + 1 + 4 + 1 + (size_t)oid_len) {
        return;
    }

    size_t cap = sizeof(out->addr);
    size_t n = addr_bytes;
    if (n > cap) {
        n = cap;
    }
    if (n > 0) {
        memcpy(out->addr, addr_ptr, n);
    }
    out->addr_len = (uint8_t)n;
    out->subtype = subtype;
    out->present = true;
}

static void parse_org_specific(const pocketlan_lldp_tlv_t *tlv, pocketlan_lldp_vlan_info_t *out)
{
    size_t len = tlv->length;
    const uint8_t *v = tlv->value;

    if (len < 4) {
        return; /* need OUI(3) + subtype(1) at minimum */
    }
    if (memcmp(v, IEEE_8021_OUI, 3) != 0) {
        return; /* not an IEEE 802.1 organizationally-specific TLV; ignore */
    }

    uint8_t subtype = v[3];
    const uint8_t *payload = v + 4;
    size_t payload_len = len - 4;

    if (subtype == 1) { /* Port VLAN ID */
        if (payload_len < 2) {
            return;
        }
        out->pvid = ((uint16_t)payload[0] << 8) | payload[1];
        out->pvid_present = true;
    } else if (subtype == 3) { /* VLAN Name */
        if (payload_len < 3) {
            return;
        }
        uint16_t vlan_id = ((uint16_t)payload[0] << 8) | payload[1];
        uint8_t name_len = payload[2];
        if (payload_len < (size_t)3 + name_len) {
            return;
        }
        copy_bounded_string(payload + 3, name_len, out->vlan_name, sizeof(out->vlan_name));
        out->vlan_name_vlan_id = vlan_id;
        out->vlan_name_present = true;
    }
    /* Other IEEE 802.1 subtypes (protocol VLAN ID, EVB, etc.) are out of
     * scope for this probe (see docs/LLDP.md) and are intentionally
     * ignored rather than guessed at. */
}

pocketlan_lldp_parse_status_t pocketlan_lldp_parse(const uint8_t *lldpdu,
                                                    size_t len,
                                                    pocketlan_lldp_neighbor_t *out)
{
    if (out == NULL) {
        return POCKETLAN_LLDP_ERR_INVALID_ARGS;
    }
    memset(out, 0, sizeof(*out));

    if (lldpdu == NULL || len == 0) {
        return POCKETLAN_LLDP_ERR_INVALID_ARGS;
    }

    bool have_chassis = false;
    bool have_port = false;
    bool have_ttl = false;

    size_t offset = 0;
    pocketlan_lldp_tlv_t tlv;

    for (;;) {
        pocketlan_tlv_iter_result_t r = pocketlan_lldp_tlv_next(lldpdu, len, &offset, &tlv);

        if (r == POCKETLAN_TLV_ITER_ERROR) {
            return POCKETLAN_LLDP_ERR_MALFORMED_TLV;
        }
        if (r == POCKETLAN_TLV_ITER_END || r == POCKETLAN_TLV_ITER_DONE) {
            /* A missing End-of-LLDPDU TLV is tolerated deliberately: some
             * capture paths may hand us the LLDPDU without trailing frame
             * padding/End TLV. We only require the mandatory TLVs below. */
            break;
        }

        if (out->tlv_count < UINT16_MAX) {
            out->tlv_count++;
        }

        switch (tlv.type) {
        case POCKETLAN_LLDP_TLV_TYPE_CHASSIS_ID:
            if (tlv.length >= 1) {
                parse_id(&tlv, &out->chassis_id);
                have_chassis = true;
            }
            break;
        case POCKETLAN_LLDP_TLV_TYPE_PORT_ID:
            if (tlv.length >= 1) {
                parse_id(&tlv, &out->port_id);
                have_port = true;
            }
            break;
        case POCKETLAN_LLDP_TLV_TYPE_TTL:
            if (tlv.length == 2) {
                out->ttl = ((uint16_t)tlv.value[0] << 8) | tlv.value[1];
                out->has_ttl = true;
                have_ttl = true;
            }
            break;
        case POCKETLAN_LLDP_TLV_TYPE_PORT_DESC:
            copy_bounded_string(tlv.value, tlv.length, out->port_desc, sizeof(out->port_desc));
            out->has_port_desc = true;
            break;
        case POCKETLAN_LLDP_TLV_TYPE_SYSTEM_NAME:
            copy_bounded_string(tlv.value, tlv.length, out->system_name, sizeof(out->system_name));
            out->has_system_name = true;
            break;
        case POCKETLAN_LLDP_TLV_TYPE_SYSTEM_DESC:
            copy_bounded_string(tlv.value, tlv.length, out->system_desc, sizeof(out->system_desc));
            out->has_system_desc = true;
            break;
        case POCKETLAN_LLDP_TLV_TYPE_SYSTEM_CAPS:
            parse_capabilities(&tlv, &out->capabilities);
            break;
        case POCKETLAN_LLDP_TLV_TYPE_MGMT_ADDR:
            parse_mgmt_addr(&tlv, &out->mgmt_addr);
            break;
        case POCKETLAN_LLDP_TLV_TYPE_ORG_SPECIFIC:
            parse_org_specific(&tlv, &out->vlan);
            break;
        default:
            /* Unknown TLV type: skip it. pocketlan_lldp_tlv_next() already
             * advanced past it safely; nothing to extract. */
            break;
        }
    }

    if (!have_chassis || !have_port || !have_ttl) {
        return POCKETLAN_LLDP_ERR_MISSING_MANDATORY;
    }

    out->valid = true;
    return POCKETLAN_LLDP_OK;
}
