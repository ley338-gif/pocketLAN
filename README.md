# PocketLAN

**A small Ethernet "Where am I?" network probe powered by ESP32-P4.**

PocketLAN helps identify where an Ethernet outlet is connected.

Connect the device to an Ethernet port, open the web interface from your
smartphone or notebook, and PocketLAN uses **LLDP** to show the connected
switch, switch port and VLAN/PVID.

```text
Ethernet Outlet
      │
      ▼
┌─────────────┐
│  PocketLAN  │
│ ESP32-P4    │
└──────┬──────┘
       │
       │ LLDP + DHCP
       ▼
    Network
       │
       ▼
http://pocketlan.local
```

## What does it show?

The web interface focuses on the information needed to identify a network
connection:

- **Switch** — LLDP system name / description
- **Port** — switch port reported via LLDP
- **VLAN** — PVID reported by the switch
- **Link** — Ethernet speed and duplex
- **Switch Management IP** — LLDP management address
- **PocketLAN IP** — DHCP address of the probe
- **LLDP status** — current neighbor detection state

The primary use case is deliberately simple:

> Plug PocketLAN into an unknown Ethernet outlet and find out which switch
> and port it is connected to.

## Web interface

PocketLAN runs its own lightweight HTTP server.

After connecting the device to the network, open:

```text
http://pocketlan.local
```

No Android app or desktop software is required. The interface works directly
in a browser and automatically updates when the LLDP neighbor changes.

If mDNS is unavailable in the network, the DHCP-assigned IPv4 address can be
used instead:

```text
http://<POCKETLAN-IP>
```

> [!NOTE]
> `pocketlan.local` uses mDNS. mDNS normally does not cross routed VLAN or
> subnet boundaries unless the network provides an mDNS reflector/repeater.
> Direct access via the PocketLAN IPv4 address can still work when routing and
> firewall policies allow it.

## Hardware

Current hardware target:

**Waveshare ESP32-P4-ETH**

PocketLAN currently uses:

- ESP32-P4
- 100 Mbps Ethernet
- IP101 Ethernet PHY
- DHCP
- LLDP
- HTTP
- mDNS

PoE can be used with the appropriate hardware module, but should only be
considered verified once tested on suitable PoE infrastructure.

## Architecture

```text
┌──────────────────────────────┐
│      Smartphone / Notebook   │
│           Browser            │
└──────────────┬───────────────┘
               │ HTTP
               │
        existing network
               │
┌──────────────▼───────────────┐
│          PocketLAN           │
│                              │
│  Web UI / REST API           │
│  mDNS                        │
│  DHCP / Ethernet             │
│  LLDP Parser                 │
│  Raw L2 Capture              │
└──────────────┬───────────────┘
               │ Ethernet
               │
┌──────────────▼───────────────┐
│            Switch            │
└──────────────────────────────┘
```

## REST API

The web interface is backed by a small read-only REST API.

### `GET /api/status`

Returns the current Ethernet and IP state.

Example:

```json
{
  "v": 1,
  "device": "PocketLAN",
  "link": {
    "state": "up",
    "speed_mbps": 100,
    "duplex": "full"
  },
  "network": {
    "ipv4": "192.168.2.211",
    "gateway": "192.168.2.1"
  }
}
```

### `GET /api/neighbor`

Returns the currently detected LLDP neighbor.

Example:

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

The API is **read-only**. PocketLAN does not modify switch or network
configuration.

## Build

PocketLAN uses ESP-IDF.

Set the target:

```bash
idf.py set-target esp32p4
```

Build the firmware:

```bash
idf.py build
```

## Flash

```bash
idf.py -p <PORT> flash monitor
```

For example on Windows:

```powershell
idf.py -p COM6 flash monitor
```

Exit the ESP-IDF monitor with:

```text
Ctrl+]
```

After DHCP succeeds, the serial log prints the available web interface URLs.

Example:

```text
PocketLAN Web UI:
  http://pocketlan.local
  http://192.168.2.211
```

## Repository structure

```text
main/
  app_main(): application wiring and startup

components/
  ethernet/       MAC/PHY setup, L2TAP capture and Ethernet events
  lldp/           C99 LLDP TLV parser and neighbor state
  probe/          LLDP capture and neighbor orchestration
  transport/      console output abstraction
  web_appliance/  HTTP server, REST API, mDNS and embedded Web UI

test/
  lldp_parser/    host-testable LLDP parser tests

docs/
  HARDWARE.md       hardware identification and GPIO/PHY information
  ETHERNET.md       Ethernet and raw Layer-2 implementation
  LLDP.md           LLDP parser and neighbor handling
  WEB_APPLIANCE.md  Web UI, REST API and mDNS
  TEST_PLAN.md      hardware/software verification status
  FUTURE.md         deliberately deferred ideas
```

## Project status

**MVP — hardware verified**

The core workflow has been tested on real hardware:

```text
Ethernet
   ↓
DHCP
   ↓
LLDP reception
   ↓
Switch / Port / PVID detection
   ↓
HTTP + mDNS
   ↓
pocketlan.local
   ↓
Browser
```

LLDP neighbor changes caused by moving PocketLAN between switch ports have
also been verified and are reflected automatically in the web interface.

See [`docs/TEST_PLAN.md`](docs/TEST_PLAN.md) for the detailed verification
status.

## Scope

PocketLAN intentionally has a narrow scope.

The current MVP does **not** include:

- Ping / DNS / TCP diagnostic tools
- Wi-Fi
- Bluetooth / BLE
- Android application
- USB transport
- UART command protocol
- authentication
- HTTPS
- configuration interface
- cloud services

These are not required for the core use case and are deliberately kept out of
the MVP.

Possible future work is documented in
[`docs/FUTURE.md`](docs/FUTURE.md).

## Why PocketLAN?

When troubleshooting structured cabling, one of the simplest questions can
still be annoying to answer:

**"Where does this Ethernet outlet actually go?"**

PocketLAN is intended to make that a quick workflow:

```text
Plug in → open pocketlan.local → read switch + port + VLAN
```

That's it.