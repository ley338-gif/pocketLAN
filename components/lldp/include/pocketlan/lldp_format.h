#ifndef POCKETLAN_LLDP_FORMAT_H
#define POCKETLAN_LLDP_FORMAT_H

#include <stddef.h>

#include "pocketlan/lldp.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Render a chassis/port ID as a human-readable string into out (always
 * NUL-terminated, never overruns out_cap). MAC-typed IDs of exactly 6 bytes
 * are formatted as hex-colon MAC notation; printable-ASCII IDs are shown
 * as text; anything else falls back to a bounded hex dump.
 */
void pocketlan_lldp_format_id(const pocketlan_lldp_id_t *id, char *out, size_t out_cap);

/* Formats a management address (IPv4/IPv6-aware; other families as hex). */
void pocketlan_lldp_format_mgmt_addr(const pocketlan_lldp_mgmt_addr_t *addr, char *out, size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif /* POCKETLAN_LLDP_FORMAT_H */
