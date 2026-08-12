# Hardware Identification — PocketLAN

## Board

**Waveshare ESP32-P4-ETH.** ESP32-P4NRW32 module (32 MB stacked PSRAM +
32 MB NOR flash on-module), 10/100 Mbps Ethernet via the ESP32-P4's
internal EMAC + an IP101-family PHY over RMII, MIPI-DSI/CSI, USB OTG 2.0
HS, optional PoE module header. **No onboard ESP32-C6, no onboard
Wi-Fi/Bluetooth.**

This corrects an earlier misidentification in this project's history as
"ESP32-P4-WIFI6-POE-ETH" (a *different*, Wi-Fi-6-capable Waveshare board
with an onboard ESP32-C6). The Ethernet/RMII/PHY GPIO map below was
independently re-confirmed directly against the *correct* board's own
schematic (`files.waveshare.com/wiki/ESP32-P4-ETH/ESP32-P4-ETH-datasheet.pdf`,
which despite its filename is the schematic) and matches exactly what
was already in use — no pin changes were needed.

## Ethernet MAC / PHY / interface

| Field | Value |
|---|---|
| MAC / controller | Internal EMAC integrated in the ESP32-P4 SoC (`esp_eth_mac_new_esp32()`) |
| PHY chip | IP101-family (RMII), `esp_eth_phy_new_ip101()` |
| PHY reference clock | PHY-side 25 MHz crystal; PHY drives 50 MHz `REF_CLKO` **into** the ESP32-P4 |
| EMAC clock mode | `EMAC_CLK_EXT_IN` (ESP32-P4 receives the clock from the PHY, does not generate it) |
| Interface | RMII (the only mode ESP32-P4's internal EMAC supports) |
| PHY address | 1 |

## GPIO pin assignments (`components/ethernet/pocketlan_eth_pins.h`)

| Signal | GPIO |
|---|---|
| TXD0 | 34 |
| TXD1 | 35 |
| TX_EN | 49 |
| RXD0 | 29 |
| RXD1 | 30 |
| CRS_DV | 28 |
| REF_CLK (in, 50 MHz from PHY) | 50 |
| MDC | 31 |
| MDIO | 52 |
| PHY RESET (active-low) | 51 |

**HARDWARE VERIFIED, real board:** `esp_eth_mac_new_esp32()` /
`esp_eth_phy_new_ip101()` / `esp_eth_driver_install()` / `esp_netif_attach()`
all complete, MAC address reads back correctly (`e8:f6:0a:e0:cb:96`),
**Ethernet Link UP at 100 Mbps / Full Duplex**, DHCP lease obtained,
cable disconnect/reconnect confirmed, and real LLDP neighbor data
received and parsed from a Zyxel GS1900-8. See `docs/TEST_PLAN.md` for
the itemized evidence and dates. This confirms every GPIO in the table
above — the data-plane pins (TXD/RXD/TX_EN/CRS_DV/REF_CLK) as well as
the SMI/MDIO management pins.

This exact pin set also matches ESP-IDF's own `ETH_ESP32_EMAC_DEFAULT_CONFIG()`
macro for the `esp32p4` target (`components/esp_eth/include/esp_eth_mac_esp.h`)
— `components/ethernet` still sets every field explicitly rather than
relying on that default, so a future ESP-IDF release changing it cannot
silently break this project.

## Reset / power

| Field | Value |
|---|---|
| PHY reset GPIO | 51, active-low |
| PoE | Hardware vorgesehen / Modul vorhanden — passive module/header supplying 5V; no GPIO-controlled enable/negotiation pin documented, not driven by this firmware. **NOT YET HARDWARE VERIFIED** — this project has only powered the board via USB-C so far; PoE power-up itself has not been tested. |

## ESP-IDF

ESP-IDF v5.5.5. Driver model: `esp_eth` (`esp_eth_mac_new_esp32()` +
`esp_eth_phy_new_ip101()`) glued to TCP/IP via `esp_netif` for DHCP, and
to raw L2 frame reception via `esp_vfs_l2tap` for LLDP — see
`docs/ETHERNET.md`.

## No USB/UART/BLE transport in this MVP

The board's Type-C port is a CH343P USB-UART bridge (used for
flash/console only, via `idf.py flash monitor`) — not a native USB
device path. The board's separate 4-pin USB-OTG-HS header was
investigated but is not used by this MVP; see `README.md` and
`docs/FUTURE.md`. PocketLAN's only active data path to a client device
in this MVP is Ethernet → HTTP (`docs/WEB_APPLIANCE.md`).

## Sources

- `docs.waveshare.com/ESP32-P4-ETH`
- `files.waveshare.com/wiki/ESP32-P4-ETH/ESP32-P4-ETH-datasheet.pdf` (real schematic, confirmed via `pdftotext` text extraction)
- Espressif ESP-IDF Programming Guide, "Ethernet — ESP32-P4"
