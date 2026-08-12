# LLDP parsing and neighbor state (Phase 3–6)

## Design goal

`components/lldp` is deliberately plain C99 with **no ESP-IDF
dependency**, so it can be unit tested on any host (see
`test/lldp_parser/`) independent of hardware or a working ESP-IDF
installation. Everything hardware/ESP-IDF-specific (capturing the frame,
printing to the console) lives in `components/ethernet` and
`components/probe` instead.

## TLV walking (`lldp_tlv.h` / `lldp_tlv.c`)

`pocketlan_lldp_tlv_next()` is the single place that touches raw buffer
offsets. Every access is preceded by an explicit bounds check against
`buf_len`:

- Reading the 2-byte TLV header requires at least 2 bytes remaining.
- The declared 9-bit length is checked against the actual remaining buffer
  size *before* the value pointer is handed out.
- An End-of-LLDPDU TLV (type 0) with nonzero length is rejected as
  malformed rather than silently accepted.

This function never reads outside `[buf, buf + buf_len)`, regardless of
what the attacker/switch-supplied length field claims. This is the
property the fuzz-style tests in `test/lldp_parser/test_lldp_parser.c`
exist to exercise.

## Higher-level parsing (`lldp.h` / `lldp_parse.c`)

`pocketlan_lldp_parse()` walks the whole LLDPDU once, extracting the TLV
types listed in the task brief (0, 1, 2, 3, 4, 5, 6, 7, 8, 127) into a
fixed-size `pocketlan_lldp_neighbor_t`. Design choices:

- **Unknown TLV types** are counted (`tlv_count`) but otherwise ignored —
  they never abort parsing of the rest of the frame.
- **Per-TLV length mismatches** (e.g. a TTL TLV that isn't exactly 2
  bytes) cause just that field to be skipped, not the whole frame. If a
  *mandatory* field (Chassis ID, Port ID, TTL) ends up missing because of
  this, the overall parse status is `POCKETLAN_LLDP_ERR_MISSING_MANDATORY`.
- **A missing End-of-LLDPDU TLV** is tolerated: if all TLVs up to the end
  of the buffer parsed cleanly and the mandatory ones were present, the
  parse still succeeds. Real captures may hand us the LLDPDU without
  trailing frame padding/End TLV depending on the capture path.
- **All string fields are bounded and NUL-terminated**, truncating rather
  than overflowing if a switch sends something longer than
  `POCKETLAN_LLDP_STR_MAX` (64 bytes) — chosen as "long enough for a
  console message, not a security boundary the firmware depends on."
- **Management Address (type 8)** parsing validates the full substructure
  (address-string length, interface-numbering fields, OID length) before
  trusting the extracted address, even though only the address itself is
  exposed — this catches structurally-inconsistent TLVs that would
  otherwise silently misparse.

## IEEE 802.1 organizationally-specific TLVs (Phase 4)

Only OUI `00:80:C2` (IEEE 802.1) is recognized, and only two subtypes:

- Subtype 1 — Port VLAN ID (PVID)
- Subtype 3 — VLAN Name

Every other subtype (Port-and-Protocol VLAN ID, EVB, etc.) and every other
OUI (e.g. TIA/LLDP-MED `00:12:BB`) is intentionally left unparsed — the
task brief only asks for PVID/VLAN name, and guessing at more would
violate the "no unverified assumptions" instruction for a part of the
spec (LLDP-MED) not required here. A switch that doesn't send these TLVs
at all is not an error; `vlan.pvid_present` / `vlan.vlan_name_present`
simply stay false.

## Neighbor state machine (Phase 6)

`lldp_neighbor_state.c` tracks exactly one "current" neighbor (this probe
has one upstream link, not a multi-port table). `pocketlan_neighbor_state_update()`
returns:

- `NEW` — first neighbor ever seen since boot/last expiry.
- `CHANGED` — any of chassis ID, port ID, port/system description, system
  name, management address, or VLAN info differs from the previous
  snapshot. TTL and `tlv_count` are deliberately excluded from the
  comparison so a switch that just refreshes the same LLDPDU every 30s
  does not spam the console.
- `NONE` — an unchanged refresh; the probe only re-prints on `NEW`,
  `CHANGED`, `EXPIRED`, or when RAW/DEBUG mode
  (`CONFIG_POCKETLAN_LLDP_DEBUG`) is enabled.

`pocketlan_neighbor_state_tick()`, called once per second from `main.c`,
detects TTL expiry independent of new frames arriving (a switch that goes
silent, or sends a shutdown TTL=0, still needs to be reported as
"neighbor expired"). TTL=0 is not special-cased for immediate expiry; it
converges within one tick period (≤ ~1 s in this build), which is
acceptable for a probe rather than a standards-conformant LLDP agent.

## What is explicitly out of scope

Per the task's Sicherheit section, this parser and the whole probe are
strictly passive: no LLDP transmission, no spoofing, no packet injection.
`components/lldp` has no code path that constructs or sends an LLDPDU.
