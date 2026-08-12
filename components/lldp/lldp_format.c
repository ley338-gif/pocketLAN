#include "pocketlan/lldp_format.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define IANA_AFN_IPV4 1
#define IANA_AFN_IPV6 2

static bool is_printable(const uint8_t *b, size_t n)
{
    if (n == 0) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        if (b[i] < 0x20 || b[i] > 0x7E) {
            return false;
        }
    }
    return true;
}

static void format_hex(const uint8_t *b, size_t n, char *out, size_t out_cap)
{
    if (out_cap == 0) {
        return;
    }
    out[0] = '\0';
    size_t pos = 0;
    for (size_t i = 0; i < n; i++) {
        int written = snprintf(out + pos, out_cap - pos, i == 0 ? "%02x" : ":%02x", b[i]);
        if (written < 0 || (size_t)written >= out_cap - pos) {
            break;
        }
        pos += (size_t)written;
    }
}

void pocketlan_lldp_format_id(const pocketlan_lldp_id_t *id, char *out, size_t out_cap)
{
    if (out == NULL || out_cap == 0) {
        return;
    }
    if (id == NULL) {
        out[0] = '\0';
        return;
    }

    /* Chassis ID subtype 4 = macAddress, Port ID subtype 3 = macAddress. */
    bool looks_like_mac = (id->value_len == 6) && (id->subtype == 4 || id->subtype == 3);
    if (looks_like_mac) {
        snprintf(out, out_cap, "%02x:%02x:%02x:%02x:%02x:%02x",
                 id->value[0], id->value[1], id->value[2],
                 id->value[3], id->value[4], id->value[5]);
        return;
    }

    if (is_printable(id->value, id->value_len)) {
        size_t n = id->value_len;
        if (n > out_cap - 1) {
            n = out_cap - 1;
        }
        memcpy(out, id->value, n);
        out[n] = '\0';
        return;
    }

    format_hex(id->value, id->value_len, out, out_cap);
}

void pocketlan_lldp_format_mgmt_addr(const pocketlan_lldp_mgmt_addr_t *addr, char *out, size_t out_cap)
{
    if (out == NULL || out_cap == 0) {
        return;
    }
    if (addr == NULL || !addr->present) {
        out[0] = '\0';
        return;
    }

    if (addr->subtype == IANA_AFN_IPV4 && addr->addr_len == 4) {
        snprintf(out, out_cap, "%u.%u.%u.%u",
                 addr->addr[0], addr->addr[1], addr->addr[2], addr->addr[3]);
        return;
    }

    if (addr->subtype == IANA_AFN_IPV6 && addr->addr_len == 16) {
        snprintf(out, out_cap,
                 "%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x:%02x%02x",
                 addr->addr[0], addr->addr[1], addr->addr[2], addr->addr[3],
                 addr->addr[4], addr->addr[5], addr->addr[6], addr->addr[7],
                 addr->addr[8], addr->addr[9], addr->addr[10], addr->addr[11],
                 addr->addr[12], addr->addr[13], addr->addr[14], addr->addr[15]);
        return;
    }

    format_hex(addr->addr, addr->addr_len, out, out_cap);
}
