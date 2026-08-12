# PocketLAN Web Appliance ("WHERE AM I?")

## Status

**SPIKE/SOURCE HARDWARE VERIFIED, CLEAN MVP NOT YET REGRESSION VERIFIED.**

The web appliance flow described in this document — Ethernet Link UP,
DHCP, real LLDP neighbor reception, `http://pocketlan.local` resolving
via mDNS, and the web UI showing live switch/port/VLAN data, including
a live update when the cable is moved to a different switch port with
no page reload — was fully confirmed on real hardware (Waveshare
ESP32-P4-ETH, Zyxel GS1900-8) in the source project this MVP was cleaned
up from: `C:\Projekte\pocketLAN-Layer2_SPIKE1` (kept unmodified as the
project's hardware-verified reference; see its `docs/TEST_PLAN.md` for
the full, itemized evidence).

This repository (`pocketLAN-WEBAPP-MVP`) removes the no-longer-needed
BLE/UART/USB spike code and replaces the web UI's HTML/CSS with a new
design (see "Web UI" below). **The underlying Ethernet/LLDP/HTTP/mDNS
logic that made the above work is unchanged** (see "What changed vs.
the hardware-verified spike" below) — but the cleaned-up firmware as a
whole has **not yet been reflashed and re-tested on real hardware**.
Until that regression pass happens, treat every claim in this document
as "this is what the *unchanged* logic already proved, and what the
*current* code is designed to keep doing" — not as a fresh hardware
confirmation. See `docs/TEST_PLAN.md` for the itemized regression
checklist.

## Purpose

A minimal, read-only Ethernet web appliance: plug PocketLAN into a
network jack, and any phone/laptop on the same reachable LAN can open
`http://pocketlan.local` (or the DHCP IP directly) to see **which
switch and port it's connected to** — sourced from LLDP — plus basic
link/IP info. This is the entire product for this MVP: no network
toolbox, no ping/DNS/TCP tools, no Android app, no BLE, no Wi-Fi. See
`docs/FUTURE.md` for ideas explicitly deferred, not built.

```
Phone/Laptop  <--HTTP (same LAN)-->  PocketLAN (ESP32-P4-ETH)  <--Ethernet-->  Switch
```

## What changed vs. the hardware-verified spike

- **Removed** (not part of this MVP, see `README.md`): `components/uart_transport`,
  `components/usb_transport`, their test tools, and their dedicated docs.
  Neither was ever wired into the web-appliance flow's request path, so
  removing them does not touch Ethernet/LLDP/HTTP/mDNS logic.
- **Replaced**: `components/web_appliance/web/index.html` — new terminal-
  style design (see "Web UI" below), wired to the same, unchanged REST
  API. No demo/hardcoded values.
- **Added**: `GET /favicon.ico` → `204 No Content`, to silence the benign
  but noisy 404 browsers were triggering automatically.
- **Unchanged**: `components/ethernet`, `components/lldp`, `components/probe`,
  `components/transport`, the HTTP server setup, the mDNS setup, and both
  REST API handlers' logic (`/api/status`, `/api/neighbor`) in
  `components/web_appliance/pocketlan_web_appliance.c`.

## Architecture

```
components/ethernet          components/probe (+ lldp)
   |  pocketlan_eth_get_link_info()      |  pocketlan_probe_get_neighbor()
   v                                      v
        components/web_appliance
   |  GET /             -> embedded index.html (static asset)
   |  GET /api/status    -> JSON, read-only snapshot of link/IP state
   |  GET /api/neighbor  -> JSON, read-only snapshot of LLDP neighbor state
   |  GET /favicon.ico   -> 204 No Content
   v
esp_http_server (official ESP-IDF component) + espressif/mdns (managed component)
```

`components/web_appliance` only **reads** state via two existing getters
— `pocketlan_eth_get_link_info()` (`components/ethernet`) and
`pocketlan_probe_get_neighbor()` (`components/probe`). It does not
modify `components/ethernet`, `components/lldp`, or `components/probe`,
and does not implement its own LLDP/TTL/expiry logic — see "TTL/expiry
reuse" below.

## HTTP endpoints

| Method | Path | Content-Type | Purpose |
|---|---|---|---|
| GET | `/` | `text/html` | Terminal-style web UI (embedded static asset, see below) |
| GET | `/api/status` | `application/json` | Link/IP snapshot |
| GET | `/api/neighbor` | `application/json` | LLDP neighbor snapshot |
| GET | `/favicon.ico` | — | `204 No Content` (browsers request this automatically; avoids a benign 404 in the log) |

All are **read-only** — no `POST`/`PUT`/`DELETE` handlers exist, and
none of the handlers write to any component's state. See "Security /
scope" below.

### `GET /api/status`

Sourced from `pocketlan_eth_get_link_info()` — no new ioctl calls, no
new state. `speed_mbps`/`duplex` are only present in the response when
`link.state` is `"up"`; `network.ipv4`/`network.gateway` are only
present once a DHCP lease exists (`has_ip`).

Link up, with a lease:
```json
{
  "v": 1,
  "device": "PocketLAN",
  "link": { "state": "up", "speed_mbps": 100, "duplex": "full" },
  "network": { "ipv4": "192.168.2.211", "gateway": "192.168.2.1" }
}
```

Link down:
```json
{
  "v": 1,
  "device": "PocketLAN",
  "link": { "state": "down" },
  "network": {}
}
```

### `GET /api/neighbor`

Sourced from `pocketlan_probe_get_neighbor()`. Text fields
(`system_name`, `system_description`, `port_id`, `port_description`,
`management_address`) are JSON-escaped before being embedded, since they
originate from network input (the connected switch's LLDP TLVs), not
from this project's own code.

Neighbor present:
```json
{
  "v": 1,
  "protocol": "lldp",
  "present": true,
  "neighbor": {
    "chassis_id": "30:bd:13:f9:da:23",
    "system_name": "GS1900",
    "system_description": "GS1900-8",
    "port_id": "1",
    "port_description": "",
    "management_address": "192.168.2.212",
    "ttl": 120,
    "pvid": 1
  }
}
```

No neighbor (nothing received yet, or expired):
```json
{ "v": 1, "protocol": "lldp", "present": false }
```

`port_description` is always present (an empty string when the switch
sent no meaningful content for that TLV). `pvid` is only present when
the neighbor's LLDP data actually carried a PVID TLV.

## TTL/expiry reuse (no new logic)

`components/probe`'s existing neighbor-state machine
(`pocketlan_neighbor_state_tick()`, called every second from `main.c`)
already detects TTL expiry and clears the active neighbor.
`pocketlan_probe_get_neighbor()` returns `false` the moment that
happens, and `/api/neighbor` then reports `"present": false` on the
next poll — no TTL/expiry code was written for the web appliance, it
was reused as-is.

## Web UI

`components/web_appliance/web/index.html` — a single static HTML file
(HTML + inline CSS + a small vanilla-JS polling loop), embedded into the
firmware binary at build time via CMake's `EMBED_TXTFILES`. No CDN, no
external fonts, no JS framework — everything needed is on the device
itself.

**Design**: a dark, green-on-black terminal look (`root@pocketlan:~#
whereami`, a blinking cursor, `$ show location` / `$ show interface
summary` command-style section headers). Three large cells for
**Switch / Port / VLAN** — the primary "where am I" answer — followed by
a compact `interface summary` block (link speed/duplex, switch
management address, PocketLAN's own IP, LLDP status). This design was
supplied as a fixed design reference and intentionally kept as-is —
only the data behind it was made dynamic, not the visual language.

**Data mapping** (`/api/status` + `/api/neighbor` → UI):

| UI field | Source | Fallback |
|---|---|---|
| Switch | `neighbor.system_description`, then `neighbor.system_name` | `-` |
| Port | `neighbor.port_id` | `-` |
| VLAN | `neighbor.pvid` | `-` |
| Link | `status.link.speed_mbps` + `status.link.duplex` | `down` / `-` |
| Management | `neighbor.management_address` | `-` |
| PocketLAN (own IP) | `status.network.ipv4` | `-` |
| LLDP | derived from `neighbor.present` + `status.link.state` | — |

No demo values are hardcoded anywhere in the page — every field starts
as `-` (or "Contacting probe..." for the headline) and is only ever set
from a real API response.

**States**, per the task's own state matrix:

- **A — neighbor present**: headline "Network attachment detected.",
  Switch/Port/VLAN show real values, `lldp` row shows "neighbor
  detected" (accent color).
- **B — link up, no LLDP yet**: headline "Waiting for LLDP
  neighbor...", Switch/Port/VLAN show `-`, `lldp` row shows "waiting".
- **C — link down**: headline "No Ethernet link." (warning color),
  Switch/Port/VLAN show `-`, `link` row shows "down", `lldp` row shows
  "no neighbor".
- **D — API temporarily unreachable**: after 2 consecutive failed polls
  (~4s, to avoid flicker on one dropped request), headline switches to
  "Connection to probe lost." (warning color) and every field resets to
  `-` — the page never keeps showing a stale "last known good" value as
  if it were current.

**Live update**: `poll()` runs immediately on load, then every 2 seconds
via `setInterval`, fetching `/api/status` and `/api/neighbor` in
parallel (`Promise.all`) and re-rendering from scratch each time — no
client-side caching of "the last good value" beyond what's currently
rendered. No WebSockets.

## mDNS

Unchanged from the hardware-verified spike. `espressif/mdns` (managed
component, `^1.8.2`). Hostname `pocketlan` → `http://pocketlan.local`.
`_http._tcp` advertised on port 80.

**Important, not oversold:** mDNS/`.local` resolution normally only
works **within the same mDNS/broadcast domain**. Routing between VLANs
or subnets commonly does not forward mDNS multicast traffic, so
`http://pocketlan.local` may not resolve on some networks even though
PocketLAN itself is working correctly. **The DHCP-assigned IPv4 address
is always the fallback** — `pocketlan_web_appliance_service()` logs both
URLs once a lease exists:
```
PocketLAN Web UI:
  http://pocketlan.local
  http://192.168.2.211
```

## Security / scope (deliberate MVP limitation)

- Plain HTTP, port 80. No HTTPS.
- No authentication, no login, no session/cookie handling.
- No configuration endpoints of any kind — the web UI and REST API are
  **entirely read-only**. Nothing served here can change PocketLAN's
  firmware or network configuration.
- Deliberate MVP scope decision, not an oversight — see `docs/FUTURE.md`.

## Test procedure (for the user, after flashing the cleaned-up MVP)

1. `idf.py -p COMx flash monitor` (same port used for every previous
   flash in this project's history).
2. Watch the serial log for `Ethernet Link UP`, `IPv4: ...`, then
   `PocketLAN Web UI:` with both URLs.
3. From a phone/laptop on the **same LAN/VLAN**, open
   `http://pocketlan.local`; if that doesn't resolve, use the DHCP IP
   printed in the log.
4. Confirm the page shows **Switch / Port / VLAN** and updates
   automatically (no manual reload) if the neighbor changes or the cable
   is pulled/reinserted/moved to a different switch port.
5. Confirm no `/favicon.ico` 404 warning appears in the log.

## Known limitations

- mDNS reachability is network-dependent — always have the DHCP IP as a
  fallback.
- No IPv6 in the web UI/API.
- Fixed 2-second poll interval, no backoff.
- No HTTPS/auth, entirely read-only, by explicit MVP design.
