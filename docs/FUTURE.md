# Future ideas (not implemented)

Noted during MVP cleanup, deliberately not built. No scope creep beyond
`docs/WEB_APPLIANCE.md`'s "WHERE AM I?" appliance.

- Android app / native mobile client
- BLE advertising (no onboard radio on this board — would need external hardware)
- Wi-Fi (same — no onboard radio)
- USB or UART command transport (explored in `pocketLAN-Layer2_SPIKE1`, removed from this MVP)
- Ping / DNS lookup / TCP port scan / traceroute / speedtest tools
- CDP (Cisco Discovery Protocol) alongside LLDP
- SNMP polling of the switch
- Authentication, HTTPS
- Web-based configuration UI
- Firmware update UI / OTA
- Historical data / database of past connections
- Cloud reporting or accounts
- PWA packaging
- WebSocket-based push updates (current 2s polling is intentionally simple)

If any of these become real requirements, design them as their own
spike against `pocketLAN-Layer2_SPIKE1` (the hardware-verified
reference) rather than growing this MVP in place.
