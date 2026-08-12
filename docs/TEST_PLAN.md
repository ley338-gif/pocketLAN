# Test plan and verification status

## Status categories

- **BUILD VERIFIED** — `idf.py build` actually ran successfully.
- **HARDWARE VERIFIED** — actually observed working on a real Waveshare
  ESP32-P4-ETH board.
- **SPIKE/SOURCE HARDWARE VERIFIED** — verified on real hardware in
  `C:\Projekte\pocketLAN-Layer2_SPIKE1` (kept unmodified as this
  project's hardware-verified reference), using logic that is
  **unchanged** in this cleaned-up MVP — but not yet re-confirmed after
  the cleanup itself.
- **CLEAN MVP NOT YET REGRESSION VERIFIED** — the cleanup (removing
  uart_transport/usb_transport, replacing the web UI) could in principle
  affect this even though the underlying logic wasn't touched; must be
  re-run on real hardware before being called HARDWARE VERIFIED again.
- **NOT TESTED** — nothing done beyond writing the code.

Full incident-level history (every build error, root-cause analysis,
and hardware-run log from the original Ethernet/LLDP bring-up and the
later web-appliance spike) lives in `pocketLAN-Layer2_SPIKE1`'s own
`docs/TEST_PLAN.md`, `docs/ETHERNET.md`, and `docs/WEB_APPLIANCE.md` —
not duplicated here. This document tracks only the current MVP.

## Baseline: MVP copy, unmodified, builds

| Date | Command | Result |
|---|---|---|
| 2026-08-12 | `idf.py build` on `pocketLAN-WEBAPP-MVP` immediately after copying from `pocketLAN-Layer2_SPIKE1` (before any cleanup) | **SUCCESS.** `Project build complete.`, exit code 0. `pocketlan_probe.bin`: 0x83b40 bytes, 49% of the app partition free — identical to SPIKE1's own last confirmed build, confirming the copy is faithful. |

## Core functionality (SPIKE/SOURCE HARDWARE VERIFIED, logic unchanged in this MVP)

| Item | Status | Evidence |
|---|---|---|
| Ethernet Link UP, 100 Mbps / Full Duplex | SPIKE/SOURCE HARDWARE VERIFIED | `pocketLAN-Layer2_SPIKE1/docs/ETHERNET.md`, `docs/TEST_PLAN.md` |
| DHCP lease, IPv4/Gateway | SPIKE/SOURCE HARDWARE VERIFIED | same |
| Link Down/Up/reconnect | SPIKE/SOURCE HARDWARE VERIFIED | same |
| L2TAP raw frame capture | SPIKE/SOURCE HARDWARE VERIFIED | same |
| LLDP multicast MAC filter (`01:80:C2:00:00:0E`) | SPIKE/SOURCE HARDWARE VERIFIED — confirmed necessary root-cause fix | same |
| LLDP reception + parsing, real Zyxel GS1900-8 | SPIKE/SOURCE HARDWARE VERIFIED | `Chassis ID: 30:bd:13:f9:da:23`, `System Name: GS1900`, `System Description: GS1900-8`, `Port ID: 1`, `Management Address: 192.168.2.212`, `TTL: 120s`, `PVID: 1` |
| HTTP server (`GET /`, `/api/status`, `/api/neighbor`) | SPIKE/SOURCE HARDWARE VERIFIED | `pocketLAN-Layer2_SPIKE1/docs/WEB_APPLIANCE.md`, WEB-02..07 |
| mDNS (`pocketlan.local`) | SPIKE/SOURCE HARDWARE VERIFIED | same, WEB-06 |
| Web UI live update (poll, no reload), including port-move | SPIKE/SOURCE HARDWARE VERIFIED | same, WEB-09/WEB-10, real port-1-to-port-2 cable move confirmed |

None of the above's underlying implementation (`components/ethernet`,
`components/lldp`, `components/probe`, the HTTP/mDNS setup and REST
handler logic in `components/web_appliance`) was modified during this
MVP's cleanup — see `docs/WEB_APPLIANCE.md`, "What changed vs. the
hardware-verified spike".

## MVP cleanup — what changed, and what needs regression testing

| ID | Item | Status | Notes |
|---|---|---|---|
| MVP-01 | Firmware builds after removing `uart_transport`/`usb_transport` | **BUILD VERIFIED** (2026-08-12) | See "Build history" below |
| MVP-02 | Firmware builds after replacing `index.html` + adding `/favicon.ico` | **BUILD VERIFIED** (2026-08-12) | See "Build history" below |
| MVP-03 | Ethernet/DHCP regression | CLEAN MVP NOT YET REGRESSION VERIFIED | Logic unchanged, but must be re-confirmed on the actual cleaned-up binary |
| MVP-04 | LLDP regression (GS1900-8) | CLEAN MVP NOT YET REGRESSION VERIFIED | Logic unchanged; re-confirm real neighbor data reaches `/api/neighbor` |
| MVP-05 | `GET /` serves the new terminal-design UI | CLEAN MVP NOT YET REGRESSION VERIFIED | Visual + functional check, new HTML |
| MVP-06 | UI state A: neighbor present | CLEAN MVP NOT YET REGRESSION VERIFIED | "Network attachment detected.", real Switch/Port/VLAN |
| MVP-07 | UI state B: link up, no LLDP yet | CLEAN MVP NOT YET REGRESSION VERIFIED | "Waiting for LLDP neighbor...", fields show `-` |
| MVP-08 | UI state C: link down | CLEAN MVP NOT YET REGRESSION VERIFIED | "No Ethernet link.", fields show `-`/`down` |
| MVP-09 | UI state D: API unreachable | CLEAN MVP NOT YET REGRESSION VERIFIED | "Connection to probe lost." after 2 failed polls, no stale data shown |
| MVP-10 | `pocketlan.local` reachable | CLEAN MVP NOT YET REGRESSION VERIFIED | Logic unchanged from SPIKE1, network-dependent regardless |
| MVP-11 | `GET /favicon.ico` returns 204, no 404 log line | CLEAN MVP NOT YET REGRESSION VERIFIED | New handler |
| MVP-12 | Live update (port move) still works with new UI | CLEAN MVP NOT YET REGRESSION VERIFIED | Same JS polling mechanism, new rendering code — re-confirm end to end |
| MVP-13 | PoE power-up | **NOT YET HARDWARE VERIFIED** | Hardware vorgesehen / Modul vorhanden (see `docs/HARDWARE.md`, "Reset / power") — this project has only powered the board via USB-C so far; booting/running from PoE has never been tested |

### Build history (MVP cleanup)

| Date | Command | Result |
|---|---|---|
| 2026-08-12 | `idf.py build` after removing `components/uart_transport`, `components/usb_transport`, `test/uart_pc_test`, `test/usb_pc_test`, the now-unneeded `EXCLUDE_COMPONENTS` line, and stale `main.c`/`sdkconfig.defaults` references | **SUCCESS.** `Project build complete.`, exit code 0. |
| 2026-08-12 | `idf.py build` after replacing `components/web_appliance/web/index.html` with the terminal-style design (dynamically wired to the existing API, no hardcoded values) and adding the `/favicon.ico` → 204 handler | **SUCCESS.** `Project build complete.`, exit code 0. See final report for exact firmware size. |

## Not part of this MVP (see `pocketLAN-Layer2_SPIKE1` for the full history)

BLE/ESP32-C6/Wi-Fi, USB CDC-ACM transport, UART command transport —
none of these are present in this repository. They were investigated in
`pocketLAN-Layer2_SPIKE1` and found either inapplicable to this board
(no onboard C6/Wi-Fi/BLE radio) or unnecessary once the web appliance
approach worked. See that project's `docs/BLE.md`, `docs/USB.md`,
`docs/UART_TRANSPORT.md` for the full research trail.
