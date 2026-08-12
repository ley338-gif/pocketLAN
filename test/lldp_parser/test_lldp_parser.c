/*
 * Standalone, hardware-independent unit tests for the PocketLAN LLDP
 * parser. No test framework dependency on purpose (the target machine
 * that built this project has neither ESP-IDF nor a host C toolchain
 * installed - see docs/TEST_PLAN.md) - this file needs nothing but a
 * C99 compiler and the parser sources themselves. See README.md in this
 * directory for the exact build command.
 *
 * Covers the 12 required cases from the task brief, plus a few extra
 * fuzz-style malformed-input cases.
 */
#include <stdio.h>
#include <string.h>

#include "pocketlan/lldp.h"
#include "pocketlan/lldp_format.h"

static int g_total = 0;
static int g_failed = 0;

#define CHECK(cond) do { \
        g_total++; \
        if (!(cond)) { \
            g_failed++; \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        } \
    } while (0)

#define RUN(test_fn) do { \
        printf("-- %s\n", #test_fn); \
        test_fn(); \
    } while (0)

/* ---- small TLV-buffer builder used only by the tests ------------------ */

static size_t put_tlv(uint8_t *buf, size_t pos, uint8_t type, const uint8_t *value, uint16_t len)
{
    uint16_t header = (uint16_t)((uint16_t)(type & 0x7Fu) << 9) | (len & 0x01FFu);
    buf[pos++] = (uint8_t)(header >> 8);
    buf[pos++] = (uint8_t)(header & 0xFF);
    if (len > 0 && value != NULL) {
        memcpy(buf + pos, value, len);
    }
    pos += len;
    return pos;
}

static size_t put_end(uint8_t *buf, size_t pos)
{
    buf[pos++] = 0x00;
    buf[pos++] = 0x00;
    return pos;
}

/* Chassis ID subtype 7 (locally assigned) with a short ASCII value. */
static size_t put_chassis_local(uint8_t *buf, size_t pos, const char *id)
{
    uint8_t val[1 + 32];
    size_t n = strlen(id);
    val[0] = 7; /* local */
    memcpy(val + 1, id, n);
    return put_tlv(buf, pos, POCKETLAN_LLDP_TLV_TYPE_CHASSIS_ID, val, (uint16_t)(n + 1));
}

static size_t put_port_local(uint8_t *buf, size_t pos, const char *id)
{
    uint8_t val[1 + 32];
    size_t n = strlen(id);
    val[0] = 7; /* local */
    memcpy(val + 1, id, n);
    return put_tlv(buf, pos, POCKETLAN_LLDP_TLV_TYPE_PORT_ID, val, (uint16_t)(n + 1));
}

static size_t put_ttl(uint8_t *buf, size_t pos, uint16_t ttl)
{
    uint8_t val[2] = { (uint8_t)(ttl >> 8), (uint8_t)(ttl & 0xFF) };
    return put_tlv(buf, pos, POCKETLAN_LLDP_TLV_TYPE_TTL, val, 2);
}

/* Builds Chassis ID + Port ID + TTL, the three mandatory TLVs, using
 * simple "local" subtype string IDs. Returns the new buffer position. */
static size_t put_mandatory(uint8_t *buf, size_t pos)
{
    pos = put_chassis_local(buf, pos, "A");
    pos = put_port_local(buf, pos, "1");
    pos = put_ttl(buf, pos, 120);
    return pos;
}

/* ---- test cases --------------------------------------------------------*/

/* 1. valid minimal LLDP packet */
static void test_minimal_valid_packet(void)
{
    uint8_t buf[64];
    size_t pos = put_mandatory(buf, 0);
    pos = put_end(buf, pos);

    pocketlan_lldp_neighbor_t n;
    pocketlan_lldp_parse_status_t st = pocketlan_lldp_parse(buf, pos, &n);

    CHECK(st == POCKETLAN_LLDP_OK);
    CHECK(n.valid);
    CHECK(n.has_ttl && n.ttl == 120);
}

/* 2. Chassis ID (MAC-typed) */
static void test_chassis_id(void)
{
    uint8_t buf[64];
    size_t pos = 0;
    uint8_t chassis_val[7] = { 4, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 }; /* subtype 4 = MAC */
    pos = put_tlv(buf, pos, POCKETLAN_LLDP_TLV_TYPE_CHASSIS_ID, chassis_val, sizeof(chassis_val));
    pos = put_port_local(buf, pos, "1");
    pos = put_ttl(buf, pos, 120);
    pos = put_end(buf, pos);

    pocketlan_lldp_neighbor_t n;
    pocketlan_lldp_parse_status_t st = pocketlan_lldp_parse(buf, pos, &n);

    CHECK(st == POCKETLAN_LLDP_OK);
    CHECK(n.chassis_id.subtype == 4);
    CHECK(n.chassis_id.value_len == 6);
    CHECK(memcmp(n.chassis_id.value, chassis_val + 1, 6) == 0);

    char formatted[32];
    pocketlan_lldp_format_id(&n.chassis_id, formatted, sizeof(formatted));
    CHECK(strcmp(formatted, "00:11:22:33:44:55") == 0);
}

/* 3. Port ID */
static void test_port_id(void)
{
    uint8_t buf[64];
    size_t pos = put_chassis_local(buf, 0, "A");
    pos = put_port_local(buf, pos, "eth0");
    pos = put_ttl(buf, pos, 120);
    pos = put_end(buf, pos);

    pocketlan_lldp_neighbor_t n;
    pocketlan_lldp_parse_status_t st = pocketlan_lldp_parse(buf, pos, &n);

    CHECK(st == POCKETLAN_LLDP_OK);
    CHECK(n.port_id.subtype == 7);
    CHECK(n.port_id.value_len == 4);

    char formatted[32];
    pocketlan_lldp_format_id(&n.port_id, formatted, sizeof(formatted));
    CHECK(strcmp(formatted, "eth0") == 0);
}

/* 4. System Name */
static void test_system_name(void)
{
    uint8_t buf[128];
    size_t pos = put_mandatory(buf, 0);
    pos = put_tlv(buf, pos, POCKETLAN_LLDP_TLV_TYPE_SYSTEM_NAME, (const uint8_t *)"PL-SW01", 7);
    pos = put_end(buf, pos);

    pocketlan_lldp_neighbor_t n;
    pocketlan_lldp_parse_status_t st = pocketlan_lldp_parse(buf, pos, &n);

    CHECK(st == POCKETLAN_LLDP_OK);
    CHECK(n.has_system_name);
    CHECK(strcmp(n.system_name, "PL-SW01") == 0);
}

/* 5. Port Description */
static void test_port_description(void)
{
    uint8_t buf[128];
    size_t pos = put_mandatory(buf, 0);
    pos = put_tlv(buf, pos, POCKETLAN_LLDP_TLV_TYPE_PORT_DESC, (const uint8_t *)"PocketLAN Test Port", 20);
    pos = put_end(buf, pos);

    pocketlan_lldp_neighbor_t n;
    pocketlan_lldp_parse_status_t st = pocketlan_lldp_parse(buf, pos, &n);

    CHECK(st == POCKETLAN_LLDP_OK);
    CHECK(n.has_port_desc);
    CHECK(strcmp(n.port_desc, "PocketLAN Test Port") == 0);
}

/* 6. Management Address */
static void test_management_address(void)
{
    uint8_t buf[128];
    size_t pos = put_mandatory(buf, 0);

    /* addr_str_len(1) + subtype(1=IPv4) + 4 addr bytes
     * + if_subtype(1) + if_number(4) + oid_len(1)=0 */
    uint8_t mgmt[] = {
        5,                   /* address string length: subtype + 4 addr bytes */
        1,                   /* IANA AFN 1 = IPv4 */
        192, 168, 2, 220,
        2,                   /* interface numbering subtype: ifIndex */
        0, 0, 0, 1,          /* interface number */
        0                    /* OID length = 0 */
    };
    pos = put_tlv(buf, pos, POCKETLAN_LLDP_TLV_TYPE_MGMT_ADDR, mgmt, (uint16_t)sizeof(mgmt));
    pos = put_end(buf, pos);

    pocketlan_lldp_neighbor_t n;
    pocketlan_lldp_parse_status_t st = pocketlan_lldp_parse(buf, pos, &n);

    CHECK(st == POCKETLAN_LLDP_OK);
    CHECK(n.mgmt_addr.present);
    CHECK(n.mgmt_addr.subtype == 1);
    CHECK(n.mgmt_addr.addr_len == 4);
    CHECK(memcmp(n.mgmt_addr.addr, (uint8_t[]){192, 168, 2, 220}, 4) == 0);

    char formatted[32];
    pocketlan_lldp_format_mgmt_addr(&n.mgmt_addr, formatted, sizeof(formatted));
    CHECK(strcmp(formatted, "192.168.2.220") == 0);
}

/* 7. PVID (IEEE 802.1 organizationally specific, subtype 1) */
static void test_pvid(void)
{
    uint8_t buf[128];
    size_t pos = put_mandatory(buf, 0);

    uint8_t org[] = { 0x00, 0x80, 0xC2, 0x01, 0x00, 0x0A }; /* OUI, subtype 1, PVID=10 */
    pos = put_tlv(buf, pos, POCKETLAN_LLDP_TLV_TYPE_ORG_SPECIFIC, org, (uint16_t)sizeof(org));
    pos = put_end(buf, pos);

    pocketlan_lldp_neighbor_t n;
    pocketlan_lldp_parse_status_t st = pocketlan_lldp_parse(buf, pos, &n);

    CHECK(st == POCKETLAN_LLDP_OK);
    CHECK(n.vlan.pvid_present);
    CHECK(n.vlan.pvid == 10);
}

/* 8. Unknown TLV must not abort parsing of the rest of the frame */
static void test_unknown_tlv_is_skipped(void)
{
    uint8_t buf[128];
    size_t pos = put_mandatory(buf, 0);

    uint8_t junk[] = { 0xDE, 0xAD, 0xBE, 0xEF };
    pos = put_tlv(buf, pos, 50 /* not defined by 802.1AB or this parser */, junk, (uint16_t)sizeof(junk));

    pos = put_tlv(buf, pos, POCKETLAN_LLDP_TLV_TYPE_SYSTEM_NAME, (const uint8_t *)"AfterUnknown", 12);
    pos = put_end(buf, pos);

    pocketlan_lldp_neighbor_t n;
    pocketlan_lldp_parse_status_t st = pocketlan_lldp_parse(buf, pos, &n);

    CHECK(st == POCKETLAN_LLDP_OK);
    CHECK(n.valid);
    CHECK(n.tlv_count == 5); /* chassis, port, ttl, unknown(50), system name */
    CHECK(n.has_system_name);
    CHECK(strcmp(n.system_name, "AfterUnknown") == 0);
}

/* 9. Truncated TLV: header declares more bytes than the buffer actually has */
static void test_truncated_tlv(void)
{
    uint8_t buf[16];
    size_t pos = 0;
    /* Chassis ID TLV header claims length=10, but we only supply 3 bytes
     * total for the whole rest of the buffer. */
    uint16_t header = (uint16_t)(POCKETLAN_LLDP_TLV_TYPE_CHASSIS_ID << 9) | 10;
    buf[pos++] = (uint8_t)(header >> 8);
    buf[pos++] = (uint8_t)(header & 0xFF);
    buf[pos++] = 7;    /* subtype */
    buf[pos++] = 'A';
    buf[pos++] = 'B';  /* only 2 of the declared 10 value bytes are present */

    pocketlan_lldp_neighbor_t n;
    pocketlan_lldp_parse_status_t st = pocketlan_lldp_parse(buf, pos, &n);

    CHECK(st == POCKETLAN_LLDP_ERR_MALFORMED_TLV);
    CHECK(!n.valid);

    /* Also: a TLV header itself cut off after only 1 byte. */
    uint8_t buf2[1] = { 0x02 };
    pocketlan_lldp_neighbor_t n2;
    pocketlan_lldp_parse_status_t st2 = pocketlan_lldp_parse(buf2, sizeof(buf2), &n2);
    CHECK(st2 == POCKETLAN_LLDP_ERR_MALFORMED_TLV);
    CHECK(!n2.valid);
}

/* 10. Wrong length on a well-known TLV (TTL declared with 3 bytes instead
 * of the mandatory 2) must be rejected for that field specifically, without
 * crashing the rest of the parse. */
static void test_wrong_length(void)
{
    uint8_t buf[64];
    size_t pos = put_chassis_local(buf, 0, "A");
    pos = put_port_local(buf, pos, "1");

    uint8_t bad_ttl[3] = { 0x00, 0x78, 0xFF }; /* length=3, spec requires exactly 2 */
    pos = put_tlv(buf, pos, POCKETLAN_LLDP_TLV_TYPE_TTL, bad_ttl, 3);
    pos = put_end(buf, pos);

    pocketlan_lldp_neighbor_t n;
    pocketlan_lldp_parse_status_t st = pocketlan_lldp_parse(buf, pos, &n);

    /* Structurally well-formed TLV stream (length fits the buffer), but the
     * TTL value itself is semantically invalid, so it must not be
     * populated -> mandatory-field check fails. */
    CHECK(st == POCKETLAN_LLDP_ERR_MISSING_MANDATORY);
    CHECK(!n.has_ttl);
    CHECK(!n.valid);
}

/* 11. Missing End-of-LLDPDU TLV is tolerated as long as the mandatory
 * TLVs were all present and everything else parsed cleanly. */
static void test_missing_end_tlv(void)
{
    uint8_t buf[64];
    size_t pos = put_mandatory(buf, 0); /* deliberately: no put_end() */

    pocketlan_lldp_neighbor_t n;
    pocketlan_lldp_parse_status_t st = pocketlan_lldp_parse(buf, pos, &n);

    CHECK(st == POCKETLAN_LLDP_OK);
    CHECK(n.valid);
}

/* 12. Multiple organizationally-specific TLVs must both be captured,
 * not overwrite/clobber each other. */
static void test_multiple_org_specific_tlvs(void)
{
    uint8_t buf[128];
    size_t pos = put_mandatory(buf, 0);

    uint8_t pvid_tlv[] = { 0x00, 0x80, 0xC2, 0x01, 0x00, 0x0A }; /* PVID=10 */
    pos = put_tlv(buf, pos, POCKETLAN_LLDP_TLV_TYPE_ORG_SPECIFIC, pvid_tlv, (uint16_t)sizeof(pvid_tlv));

    uint8_t vlan_name_tlv[] = {
        0x00, 0x80, 0xC2, 0x03, /* OUI + subtype 3 = VLAN Name */
        0x00, 0x0A,             /* VLAN ID = 10 */
        4, 'T', 'E', 'S', 'T'   /* name length + name */
    };
    pos = put_tlv(buf, pos, POCKETLAN_LLDP_TLV_TYPE_ORG_SPECIFIC, vlan_name_tlv, (uint16_t)sizeof(vlan_name_tlv));
    pos = put_end(buf, pos);

    pocketlan_lldp_neighbor_t n;
    pocketlan_lldp_parse_status_t st = pocketlan_lldp_parse(buf, pos, &n);

    CHECK(st == POCKETLAN_LLDP_OK);
    CHECK(n.vlan.pvid_present && n.vlan.pvid == 10);
    CHECK(n.vlan.vlan_name_present);
    CHECK(n.vlan.vlan_name_vlan_id == 10);
    CHECK(strcmp(n.vlan.vlan_name, "TEST") == 0);
}

/* ---- bonus fuzz-style malformed-input cases (not part of the numbered 12,
 * kept to satisfy the "fuzz-/malformed-input safety" requirement) --------*/

static void test_fuzz_null_and_empty(void)
{
    pocketlan_lldp_neighbor_t n;
    CHECK(pocketlan_lldp_parse(NULL, 10, &n) == POCKETLAN_LLDP_ERR_INVALID_ARGS);

    uint8_t one_byte = 0;
    CHECK(pocketlan_lldp_parse(&one_byte, 0, &n) == POCKETLAN_LLDP_ERR_INVALID_ARGS);
}

static void test_fuzz_all_zero_and_all_ff(void)
{
    uint8_t zeros[32];
    memset(zeros, 0x00, sizeof(zeros));
    pocketlan_lldp_neighbor_t n;
    /* All-zero bytes decode as an immediate End-of-LLDPDU TLV (type=0,
     * len=0) at offset 0 -> loop stops instantly -> no mandatory TLVs. */
    CHECK(pocketlan_lldp_parse(zeros, sizeof(zeros), &n) == POCKETLAN_LLDP_ERR_MISSING_MANDATORY);
    CHECK(!n.valid);

    uint8_t ones[16];
    memset(ones, 0xFF, sizeof(ones));
    /* 0xFFFF header -> type=127, length=511, far exceeds the 14 remaining
     * buffer bytes -> must be rejected as malformed, not read out of bounds. */
    CHECK(pocketlan_lldp_parse(ones, sizeof(ones), &n) == POCKETLAN_LLDP_ERR_MALFORMED_TLV);
    CHECK(!n.valid);
}

static void test_fuzz_deterministic_random_buffers(void)
{
    /* Simple xorshift PRNG, fixed seed for reproducibility. No external
     * fuzzing engine available in this environment (see docs/TEST_PLAN.md);
     * this loop exists purely to exercise many structurally-varied inputs
     * against the bounds-checked parser and confirm it always returns a
     * defined status rather than relying on external tooling. */
    uint32_t state = 0x1234ABCDu;
    for (int iter = 0; iter < 500; iter++) {
        uint8_t buf[64];
        size_t len = (size_t)(iter % (int)sizeof(buf));
        for (size_t i = 0; i < len; i++) {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            buf[i] = (uint8_t)(state & 0xFF);
        }
        pocketlan_lldp_neighbor_t n;
        pocketlan_lldp_parse_status_t st = pocketlan_lldp_parse(len ? buf : NULL, len, &n);
        /* The only requirement here: a defined, in-range status code and a
         * fully-initialized output struct. Reaching this line without a
         * crash (run under a memory sanitizer, ideally) is the actual test. */
        CHECK(st == POCKETLAN_LLDP_OK || st == POCKETLAN_LLDP_ERR_INVALID_ARGS ||
              st == POCKETLAN_LLDP_ERR_MALFORMED_TLV || st == POCKETLAN_LLDP_ERR_MISSING_MANDATORY);
        if (st != POCKETLAN_LLDP_OK) {
            CHECK(!n.valid);
        }
    }
}

int main(void)
{
    RUN(test_minimal_valid_packet);
    RUN(test_chassis_id);
    RUN(test_port_id);
    RUN(test_system_name);
    RUN(test_port_description);
    RUN(test_management_address);
    RUN(test_pvid);
    RUN(test_unknown_tlv_is_skipped);
    RUN(test_truncated_tlv);
    RUN(test_wrong_length);
    RUN(test_missing_end_tlv);
    RUN(test_multiple_org_specific_tlvs);
    RUN(test_fuzz_null_and_empty);
    RUN(test_fuzz_all_zero_and_all_ff);
    RUN(test_fuzz_deterministic_random_buffers);

    printf("\n%d/%d checks passed\n", g_total - g_failed, g_total);
    return g_failed == 0 ? 0 : 1;
}
