/*
 * PocketLAN "WHERE AM I?" web appliance: a small read-only HTTP server +
 * REST API + mobile-first web UI exposing the already-existing,
 * hardware-verified Ethernet link/DHCP state (components/ethernet) and
 * LLDP neighbor state (components/probe). See docs/WEB_APPLIANCE.md.
 *
 * This component only reads state via existing getters - it does not
 * touch components/ethernet, components/lldp, or components/probe.
 */
#ifndef POCKETLAN_WEB_APPLIANCE_H
#define POCKETLAN_WEB_APPLIANCE_H

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Start the HTTP server (GET /, /api/status, /api/neighbor,
 * /favicon.ico) and mDNS
 * (hostname "pocketlan", advertising _http._tcp on port 80). Safe to
 * call once from app_main(), after pocketlan_eth_init() (so the network
 * interface and default event loop already exist) - does not require an
 * IP address to already be assigned; the server/mDNS come up immediately
 * and simply serve real (possibly "down"/absent) state until link and
 * DHCP complete.
 */
esp_err_t pocketlan_web_appliance_init(void);

/*
 * Call periodically (e.g. once per second) from the main task loop, same
 * cadence as pocketlan_eth_service()/pocketlan_probe_tick(). Once a DHCP
 * lease is obtained, logs the Web UI URLs (mDNS + DHCP IP) exactly once
 * per lease - re-logs after a reconnect obtains a new one. Does not
 * start/stop the server itself (that only happens once, in
 * pocketlan_web_appliance_init()).
 */
void pocketlan_web_appliance_service(void);

#ifdef __cplusplus
}
#endif

#endif /* POCKETLAN_WEB_APPLIANCE_H */
