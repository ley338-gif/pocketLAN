#include <stdint.h>
#include <stdio.h>

#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "pocketlan/ethernet.h"
#include "pocketlan/probe.h"
#include "pocketlan/transport.h"
#include "pocketlan/web_appliance.h"

#define POCKETLAN_FW_VERSION "0.1.0"

static const char *TAG = "pocketlan_main";

void app_main(void)
{
    pocketlan_transport_init();
    pocketlan_probe_init();
#if CONFIG_POCKETLAN_LLDP_DEBUG
    pocketlan_probe_set_debug(true);
#endif

    pocketlan_transport_printf("[PocketLAN Probe]\n");
    pocketlan_transport_printf("Firmware: %s\n\n", POCKETLAN_FW_VERSION);

    esp_err_t err = pocketlan_eth_init(pocketlan_probe_on_lldp_frame, NULL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "pocketlan_eth_init failed: %s", esp_err_to_name(err));
        return;
    }

    err = pocketlan_web_appliance_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "pocketlan_web_appliance_init failed: %s", esp_err_to_name(err));
        /* Not fatal - Ethernet/LLDP path continues even if this fails. */
    }

    uint8_t mac[6];
    pocketlan_eth_get_mac(mac);
    pocketlan_transport_printf("Ethernet:\n");
    pocketlan_transport_printf("PHY: IP101 (RMII)\n");
    pocketlan_transport_printf("MAC: %02x:%02x:%02x:%02x:%02x:%02x\n",
                                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    pocketlan_transport_printf("Link: %s\n\n", pocketlan_eth_link_is_up() ? "UP" : "DOWN");

    /* Link-up/down, speed/duplex and DHCP lines are printed by
     * pocketlan_eth_service() below, once per loop iteration, not directly
     * by the ETH/IP event handlers - see docs/ETHERNET.md "sys_evt stack
     * overflow" for why that split exists. */

    uint32_t now_s = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        now_s++;
        pocketlan_eth_service();
        pocketlan_probe_tick(now_s);
        pocketlan_web_appliance_service();
    }
}
