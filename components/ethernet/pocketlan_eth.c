#include "pocketlan/ethernet.h"
#include "pocketlan_eth_pins.h"

#include <fcntl.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <unistd.h>

#include "esp_eth.h"
#include "esp_eth_mac.h"
#include "esp_eth_netif_glue.h"
#include "esp_eth_phy.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_vfs_l2tap.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/stats.h"

static const char *TAG = "pocketlan_eth";

/* esp_vfs_l2tap_intf_register(): verified against the actually installed
 * ESP-IDF v5.5.5 (components/esp_netif/include/esp_vfs_l2tap.h) on
 * 2026-08-11. There is no separate esp_eth_phy_ip101.h - esp_eth_phy_new_ip101()
 * is declared directly in esp_eth_phy.h (already included above), which is
 * what caused the original fatal error. esp_vfs_l2tap_intf_register() takes
 * a `l2tap_vfs_config_t *`; passing NULL is explicitly documented as valid
 * ("Default base path /dev/net/tap is used when this parameter is NULL"),
 * so POCKETLAN_L2TAP_REGISTER_ARG below is correct, not a guess. */
#define POCKETLAN_L2TAP_REGISTER_ARG NULL

#define POCKETLAN_LLDP_ETHERTYPE 0x88CCu
#define POCKETLAN_ETH_FRAME_BUF_LEN 1600

static esp_eth_handle_t s_eth_handle;
static esp_netif_t *s_eth_netif;
static uint8_t s_mac[6];
static volatile bool s_link_up;
static pocketlan_eth_stats_t s_stats;
static pocketlan_eth_lldp_frame_cb_t s_lldp_cb;
static void *s_lldp_cb_ctx;

/*
 * Event handlers below are deliberately minimal - see docs/ETHERNET.md,
 * section "sys_evt stack overflow (2026-08-11 hardware incident)" for the
 * full writeup. Summary: the default event-loop task ("sys_evt") has a
 * small stack (CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE, 2304 bytes,
 * unchanged from ESP-IDF's historic default - components/esp_system/Kconfig).
 * For every ETH_EVENT, ESP-IDF's own netif-glue layer
 * (esp_eth_new_netif_glue(), components/esp_eth/src/esp_eth_netif_glue.c)
 * already registered its own handler on that same task BEFORE this code
 * ever runs, and that handler does real work (esp_eth_ioctl(), then
 * esp_netif_action_connected()/_start() etc., which touches lwIP). The
 * previous version of these handlers then did MORE non-trivial work on
 * top of that on the same tiny stack: multiple esp_eth_ioctl() calls plus
 * several ESP_LOGI() calls per event - each ESP_LOGI() call chains through
 * esp_log_write() -> vprintf() -> newlib's _vfprintf_r()/__sbprintf(),
 * which is exactly where the observed "Stack protection fault" backtrace
 * pointed. That combination is the most probable root cause of the crash
 * observed immediately after "ethernet attached to netif" on real
 * hardware (ESP32-P4 rev v1.3, ESP-IDF v5.5.5).
 *
 * Fix: these handlers now only record *that* something happened (a few
 * bytes of state, no function calls beyond the diagnostic below) and
 * return immediately. All esp_eth_ioctl() calls and all logging happen in
 * pocketlan_eth_service(), which the caller polls from the main task loop
 * - a task with a much larger stack (CONFIG_ESP_MAIN_TASK_STACK_SIZE,
 * 3584 bytes by default) that is not shared with any ESP-IDF-internal
 * event handler.
 */
static volatile bool s_evt_start_pending;
static volatile bool s_evt_stop_pending;
static volatile bool s_evt_connected_pending;
static volatile bool s_evt_disconnected_pending;
static volatile bool s_evt_got_ip_pending;
static esp_netif_ip_info_t s_last_ip_info;

/* Backing state for pocketlan_eth_get_link_info() - written only from
 * pocketlan_eth_service() (main task), same as the ESP_LOGI lines right
 * next to each assignment below, so no additional synchronization beyond
 * what already protects the *_pending flags is needed. */
static uint32_t s_link_speed_mbps;
static bool s_link_duplex_full;
static bool s_have_ip;

#if CONFIG_POCKETLAN_ETH_EVENT_STACK_DIAG
/* Temporary diagnostic (see docs/ETHERNET.md) - uxTaskGetStackHighWaterMark()
 * itself is a cheap, non-printf FreeRTOS call, safe to use directly in the
 * event handler unlike the logging it replaces. It reports the
 * *lowest-ever* remaining stack for the calling task since boot, so one
 * call here retroactively captures how close to the edge the heavier
 * ESP-IDF-internal glue/netif/DHCP-start call chain (which always runs
 * first, for the same event) already got - not just this handler's own
 * footprint.
 *
 * UNIT, verified against the actual installed FreeRTOS port headers, not
 * assumed: uxTaskGetStackHighWaterMark() returns a count of free
 * StackType_t units. Generic FreeRTOS docs describe this as "words" (4
 * bytes each on a 32-bit machine), which is true on ESP-IDF's Xtensa
 * port - but ESP-IDF's RISC-V port (used by esp32p4) defines
 * `#define portSTACK_TYPE uint8_t`
 * (FreeRTOS-Kernel-SMP/portable/riscv/include/freertos/portmacro.h), so
 * StackType_t is ONE byte on this chip and the returned count already
 * *is* a byte count. Multiplying by sizeof(StackType_t) here would
 * silently multiply by 1 and produce the misleading
 * "2156 bytes (2156 words)" log line seen on real hardware - not a
 * separate bug, but confusing enough to fix: report bytes only, and only
 * on this port do bytes and the raw high-water-mark value coincide. */
static volatile UBaseType_t s_sys_evt_min_free_stack_bytes = (UBaseType_t)-1;

static inline void record_sys_evt_stack_margin(void)
{
    UBaseType_t free_bytes = uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t);
    if (free_bytes < s_sys_evt_min_free_stack_bytes) {
        s_sys_evt_min_free_stack_bytes = free_bytes;
    }
}
#endif

static void eth_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;

    switch (id) {
    case ETHERNET_EVENT_CONNECTED:
        s_link_up = true;
        s_evt_connected_pending = true;
        break;
    case ETHERNET_EVENT_DISCONNECTED:
        s_link_up = false;
        s_evt_disconnected_pending = true;
        break;
    case ETHERNET_EVENT_START:
        s_evt_start_pending = true;
        break;
    case ETHERNET_EVENT_STOP:
        s_link_up = false;
        s_evt_stop_pending = true;
        break;
    default:
        break;
    }

#if CONFIG_POCKETLAN_ETH_EVENT_STACK_DIAG
    record_sys_evt_stack_margin();
#endif
}

static void ip_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    if (id == IP_EVENT_ETH_GOT_IP) {
        const ip_event_got_ip_t *evt = (const ip_event_got_ip_t *)data;
        /* Copy the small fixed-size struct by value now, while evt is
         * still valid (Pointer-Lebensdauer: the event loop only
         * guarantees event_data is valid for the duration of this
         * callback) - pocketlan_eth_service() reads s_last_ip_info later,
         * never the original pointer. */
        s_last_ip_info = evt->ip_info;
        s_evt_got_ip_pending = true;
    }

#if CONFIG_POCKETLAN_ETH_EVENT_STACK_DIAG
    record_sys_evt_stack_margin();
#endif
}

/*
 * Polled from the main task loop (see main/main.c). Does all the
 * esp_eth_ioctl()/logging work that used to happen directly in the ETH/IP
 * event handlers above - safe here because this runs on the main task's
 * much larger stack, not on sys_evt.
 */
void pocketlan_eth_service(void)
{
    if (s_evt_start_pending) {
        s_evt_start_pending = false;
        ESP_LOGI(TAG, "Ethernet driver started");
    }
    if (s_evt_stop_pending) {
        s_evt_stop_pending = false;
        ESP_LOGI(TAG, "Ethernet driver stopped");
    }
    if (s_evt_connected_pending) {
        s_evt_connected_pending = false;
        eth_speed_t speed = ETH_SPEED_10M;
        eth_duplex_t duplex = ETH_DUPLEX_HALF;
        esp_eth_ioctl(s_eth_handle, ETH_CMD_G_SPEED, &speed);
        esp_eth_ioctl(s_eth_handle, ETH_CMD_G_DUPLEX_MODE, &duplex);
        s_link_speed_mbps = (speed == ETH_SPEED_100M) ? 100 : 10;
        s_link_duplex_full = (duplex == ETH_DUPLEX_FULL);
        ESP_LOGI(TAG, "Ethernet Link UP");
        ESP_LOGI(TAG, "Speed: %s Mbps", speed == ETH_SPEED_100M ? "100" : "10");
        ESP_LOGI(TAG, "Duplex: %s", duplex == ETH_DUPLEX_FULL ? "Full" : "Half");
    }
    if (s_evt_disconnected_pending) {
        s_evt_disconnected_pending = false;
        s_link_speed_mbps = 0;
        s_have_ip = false; /* stale once the link drops - GET_STATUS should not report an old IP */
        ESP_LOGI(TAG, "Ethernet Link DOWN");
    }
    if (s_evt_got_ip_pending) {
        s_evt_got_ip_pending = false;
        s_have_ip = true;
        ESP_LOGI(TAG, "IPv4: " IPSTR, IP2STR(&s_last_ip_info.ip));
        ESP_LOGI(TAG, "Gateway: " IPSTR, IP2STR(&s_last_ip_info.gw));
    }

#if CONFIG_POCKETLAN_ETH_EVENT_STACK_DIAG
    static UBaseType_t s_last_reported = (UBaseType_t)-1;
    UBaseType_t current_min_bytes = s_sys_evt_min_free_stack_bytes;
    if (current_min_bytes != s_last_reported) {
        s_last_reported = current_min_bytes;
        ESP_LOGW(TAG, "[diag] sys_evt min free stack seen so far: %u bytes",
                 (unsigned)current_min_bytes);
    }
#endif
}

/* Dedicated task: owns the L2TAP fd filtered to EtherType 0x88CC (LLDP)
 * only. This EtherType is not handled by lwIP, so tapping it this way does
 * not affect DHCP/IP connectivity - see docs/ETHERNET.md. */
static void lldp_capture_task(void *arg)
{
    (void)arg;

    esp_err_t reg_err = esp_vfs_l2tap_intf_register(POCKETLAN_L2TAP_REGISTER_ARG);
    if (reg_err != ESP_OK && reg_err != ESP_ERR_INVALID_STATE /* already registered */) {
        ESP_LOGE(TAG, "esp_vfs_l2tap_intf_register failed: %s", esp_err_to_name(reg_err));
        vTaskDelete(NULL);
        return;
    }

    int fd = open("/dev/net/tap", O_RDONLY);
    if (fd < 0) {
        ESP_LOGE(TAG, "Failed to open /dev/net/tap for LLDP capture");
        vTaskDelete(NULL);
        return;
    }

    if (ioctl(fd, L2TAP_S_DEVICE_DRV_HNDL, s_eth_handle) != 0) {
        ESP_LOGE(TAG, "L2TAP_S_DEVICE_DRV_HNDL failed");
        close(fd);
        vTaskDelete(NULL);
        return;
    }

    uint16_t ethertype = POCKETLAN_LLDP_ETHERTYPE;
    if (ioctl(fd, L2TAP_S_RCV_FILTER, &ethertype) != 0) {
        ESP_LOGE(TAG, "L2TAP_S_RCV_FILTER(0x88CC) failed");
        close(fd);
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "LLDP L2TAP capture ready (EtherType 0x88CC)");

    uint8_t *buf = malloc(POCKETLAN_ETH_FRAME_BUF_LEN);
    if (buf == NULL) {
        ESP_LOGE(TAG, "LLDP capture: out of memory");
        close(fd);
        vTaskDelete(NULL);
        return;
    }

    for (;;) {
        ssize_t n = read(fd, buf, POCKETLAN_ETH_FRAME_BUF_LEN);
        if (n <= 0) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        s_stats.rx_lldp++;
        if (s_lldp_cb != NULL) {
            s_lldp_cb(buf, (size_t)n, s_lldp_cb_ctx);
        }
    }
}

esp_err_t pocketlan_eth_init(pocketlan_eth_lldp_frame_cb_t lldp_cb, void *user_ctx)
{
    s_lldp_cb = lldp_cb;
    s_lldp_cb_ctx = user_ctx;

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
    s_eth_netif = esp_netif_new(&netif_cfg);
    if (s_eth_netif == NULL) {
        return ESP_FAIL;
    }

    eth_mac_config_t mac_config = ETH_MAC_DEFAULT_CONFIG();
    eth_esp32_emac_config_t esp32_emac_config = ETH_ESP32_EMAC_DEFAULT_CONFIG();

    /* Set every RMII/SMI/clock field explicitly rather than trusting the
     * IDF-shipped default, even though (as documented in docs/HARDWARE.md)
     * that default happens to already match this board. */
    esp32_emac_config.smi_gpio.mdc_num = POCKETLAN_ETH_GPIO_MDC;
    esp32_emac_config.smi_gpio.mdio_num = POCKETLAN_ETH_GPIO_MDIO;
    esp32_emac_config.interface = EMAC_DATA_INTERFACE_RMII;
    esp32_emac_config.clock_config.rmii.clock_mode = EMAC_CLK_EXT_IN;
    esp32_emac_config.clock_config.rmii.clock_gpio = POCKETLAN_ETH_GPIO_REF_CLK_IN;
    esp32_emac_config.emac_dataif_gpio.rmii.tx_en_num = POCKETLAN_ETH_GPIO_TX_EN;
    esp32_emac_config.emac_dataif_gpio.rmii.txd0_num = POCKETLAN_ETH_GPIO_TXD0;
    esp32_emac_config.emac_dataif_gpio.rmii.txd1_num = POCKETLAN_ETH_GPIO_TXD1;
    esp32_emac_config.emac_dataif_gpio.rmii.crs_dv_num = POCKETLAN_ETH_GPIO_CRS_DV;
    esp32_emac_config.emac_dataif_gpio.rmii.rxd0_num = POCKETLAN_ETH_GPIO_RXD0;
    esp32_emac_config.emac_dataif_gpio.rmii.rxd1_num = POCKETLAN_ETH_GPIO_RXD1;

    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&esp32_emac_config, &mac_config);
    if (mac == NULL) {
        ESP_LOGE(TAG, "esp_eth_mac_new_esp32 failed");
        return ESP_FAIL;
    }

    eth_phy_config_t phy_config = ETH_PHY_DEFAULT_CONFIG();
    phy_config.phy_addr = POCKETLAN_ETH_PHY_ADDR;
    phy_config.reset_gpio_num = POCKETLAN_ETH_GPIO_PHY_RESET;

    esp_eth_phy_t *phy = esp_eth_phy_new_ip101(&phy_config);
    if (phy == NULL) {
        ESP_LOGE(TAG, "esp_eth_phy_new_ip101 failed");
        return ESP_FAIL;
    }

    esp_eth_config_t eth_config = ETH_DEFAULT_CONFIG(mac, phy);
    ESP_ERROR_CHECK(esp_eth_driver_install(&eth_config, &s_eth_handle));

    esp_eth_ioctl(s_eth_handle, ETH_CMD_G_MAC_ADDR, s_mac);

    /* DIAGNOSTIC HARDWARE TEST (2026-08-11), not yet a confirmed fix - see
     * docs/ETHERNET.md "LLDP RX Investigation". Source analysis of the
     * installed ESP-IDF v5.5.5 (components/hal/emac_hal.c,
     * emac_hal_init_mac_default()) shows the ESP32-P4 EMAC's hardware MAC
     * Frame Filter defaults to promiscuous=off, receive-all=off, and
     * pass-all-multicast=off, with only the station's own unicast address
     * programmed into the perfect filter. The LLDP nearest-bridge
     * multicast address (01:80:C2:00:00:0E) is never added anywhere in
     * esp_eth/esp_netif/lwIP (unlike IPv6 multicast groups, which lwIP's
     * own MLD code adds automatically via this same mechanism), so the
     * hypothesis is that the EMAC hardware drops LLDP frames before
     * esp_eth/L2TAP ever see them - independent of the already-correct
     * L2TAP EtherType filter. This adds exactly one entry to the
     * existing 8-slot hardware perfect filter, using the same
     * ETH_CMD_ADD_MAC_FILTER mechanism already proven working for IPv6
     * multicast on this exact build. It changes nothing else: no
     * promiscuous mode, no L2TAP/parser/DHCP/event-handler/stack/PHY
     * changes. Must be called after esp_eth_driver_install() (MAC
     * registers, including the default filter, are only initialized by
     * mac->init() inside that call - components/esp_eth/src/mac/esp_eth_mac_esp.c,
     * emac_esp32_init()) and before esp_eth_start(), so the filter is
     * active from the very first received frame. */
    static const uint8_t LLDP_MCAST_MAC[6] = {0x01, 0x80, 0xC2, 0x00, 0x00, 0x0E};
    esp_err_t lldp_filter_err = esp_eth_ioctl(s_eth_handle, ETH_CMD_ADD_MAC_FILTER, (void *)LLDP_MCAST_MAC);
    if (lldp_filter_err == ESP_OK) {
        ESP_LOGI(TAG, "LLDP multicast MAC filter installed (01:80:C2:00:00:0E)");
    } else {
        /* Deliberately not ESP_ERROR_CHECK()/aborting init here: link-up
         * and DHCP are already hardware-verified working and must not be
         * destabilized by a diagnostic multicast-filter test failing.
         * The failure is still surfaced loudly (ESP_LOGE, not silently
         * swallowed) so nobody mistakes a subsequent "LLDP: 0" for proof
         * the filter theory is wrong when the filter was never actually
         * installed. */
        ESP_LOGE(TAG, "LLDP multicast MAC filter install FAILED: %s (LLDP RX test is not valid until this succeeds)",
                 esp_err_to_name(lldp_filter_err));
    }

    esp_eth_netif_glue_handle_t glue = esp_eth_new_netif_glue(s_eth_handle);
    ESP_ERROR_CHECK(esp_netif_attach(s_eth_netif, glue));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(ETH_EVENT, ESP_EVENT_ANY_ID, eth_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, ip_event_handler, NULL, NULL));

    ESP_ERROR_CHECK(esp_eth_start(s_eth_handle));

    xTaskCreate(lldp_capture_task, "pl_lldp_rx", 4096, NULL, 5, NULL);

    return ESP_OK;
}

bool pocketlan_eth_link_is_up(void)
{
    return s_link_up;
}

void pocketlan_eth_get_mac(uint8_t mac_out[6])
{
    memcpy(mac_out, s_mac, 6);
}

void pocketlan_eth_get_stats(pocketlan_eth_stats_t *out)
{
    out->rx_lldp = s_stats.rx_lldp;
#if LWIP_STATS
    out->rx_arp = lwip_stats.etharp.recv;
    out->rx_ipv4 = lwip_stats.ip.recv;
#if LWIP_IPV6
    out->rx_ipv6 = lwip_stats.ip6.recv;
#else
    out->rx_ipv6 = 0;
#endif
#else
    out->rx_arp = 0;
    out->rx_ipv4 = 0;
    out->rx_ipv6 = 0;
#endif
}

void pocketlan_eth_get_link_info(pocketlan_eth_link_info_t *out)
{
    out->link_up = s_link_up;
    out->speed_mbps = s_link_speed_mbps;
    out->duplex_full = s_link_duplex_full;
    out->has_ip = s_have_ip;
    out->ip = s_last_ip_info.ip;
    out->gateway = s_last_ip_info.gw;
}
