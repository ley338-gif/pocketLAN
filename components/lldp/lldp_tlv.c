#include "pocketlan/lldp_tlv.h"

pocketlan_tlv_iter_result_t pocketlan_lldp_tlv_next(const uint8_t *buf,
                                                     size_t buf_len,
                                                     size_t *offset,
                                                     pocketlan_lldp_tlv_t *out)
{
    if (buf == NULL || offset == NULL || out == NULL) {
        return POCKETLAN_TLV_ITER_ERROR;
    }

    size_t off = *offset;
    if (off > buf_len) {
        return POCKETLAN_TLV_ITER_ERROR;
    }
    if (off == buf_len) {
        return POCKETLAN_TLV_ITER_DONE;
    }
    if (buf_len - off < 2) {
        /* Not enough bytes left for a TLV header. */
        return POCKETLAN_TLV_ITER_ERROR;
    }

    uint16_t header = ((uint16_t)buf[off] << 8) | (uint16_t)buf[off + 1];
    uint8_t type = (uint8_t)(header >> 9);
    uint16_t length = (uint16_t)(header & 0x01FFu);

    size_t remaining_after_header = buf_len - off - 2;
    if (remaining_after_header < (size_t)length) {
        /* Declared length would read past the end of the buffer. */
        return POCKETLAN_TLV_ITER_ERROR;
    }

    if (type == POCKETLAN_LLDP_TLV_TYPE_END) {
        if (length != 0) {
            return POCKETLAN_TLV_ITER_ERROR;
        }
        *offset = off + 2;
        return POCKETLAN_TLV_ITER_END;
    }

    out->type = type;
    out->length = length;
    out->value = buf + off + 2;
    *offset = off + 2 + length;
    return POCKETLAN_TLV_ITER_TLV;
}
