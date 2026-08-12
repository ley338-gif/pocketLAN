/*
 * Generic, bounds-checked LLDP TLV walker.
 *
 * This header has NO ESP-IDF dependency on purpose: it must be buildable
 * and unit-testable with a plain host C compiler (see test/lldp_parser).
 */
#ifndef POCKETLAN_LLDP_TLV_H
#define POCKETLAN_LLDP_TLV_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define POCKETLAN_LLDP_TLV_TYPE_END            0
#define POCKETLAN_LLDP_TLV_TYPE_CHASSIS_ID     1
#define POCKETLAN_LLDP_TLV_TYPE_PORT_ID        2
#define POCKETLAN_LLDP_TLV_TYPE_TTL            3
#define POCKETLAN_LLDP_TLV_TYPE_PORT_DESC      4
#define POCKETLAN_LLDP_TLV_TYPE_SYSTEM_NAME    5
#define POCKETLAN_LLDP_TLV_TYPE_SYSTEM_DESC    6
#define POCKETLAN_LLDP_TLV_TYPE_SYSTEM_CAPS    7
#define POCKETLAN_LLDP_TLV_TYPE_MGMT_ADDR      8
#define POCKETLAN_LLDP_TLV_TYPE_ORG_SPECIFIC   127

typedef struct {
    uint8_t type;          /* 7-bit TLV type */
    uint16_t length;       /* 9-bit TLV length (0..511) */
    const uint8_t *value;  /* points into the caller-owned buffer, not copied */
} pocketlan_lldp_tlv_t;

typedef enum {
    /* A regular TLV was decoded into *out; caller should keep iterating. */
    POCKETLAN_TLV_ITER_TLV = 0,
    /* End-of-LLDPDU TLV (type 0, length 0) was consumed. Clean stop. */
    POCKETLAN_TLV_ITER_END,
    /* Buffer exhausted exactly at a TLV boundary without an End TLV.
     * Tolerated by the higher-level parser (see docs/LLDP.md). */
    POCKETLAN_TLV_ITER_DONE,
    /* Malformed input: truncated header, length overruns the buffer, or
     * an End-of-LLDPDU TLV with nonzero length. Caller must stop. */
    POCKETLAN_TLV_ITER_ERROR,
} pocketlan_tlv_iter_result_t;

/*
 * Decode the next TLV starting at *offset. On success (_TLV or _END),
 * *offset is advanced past the consumed TLV. On _DONE / _ERROR, *offset is
 * left unspecified for further iteration (caller must stop).
 *
 * Every byte access is bounds-checked against buf_len before it happens;
 * this function never reads outside [buf, buf + buf_len).
 */
pocketlan_tlv_iter_result_t pocketlan_lldp_tlv_next(const uint8_t *buf,
                                                     size_t buf_len,
                                                     size_t *offset,
                                                     pocketlan_lldp_tlv_t *out);

#ifdef __cplusplus
}
#endif

#endif /* POCKETLAN_LLDP_TLV_H */
