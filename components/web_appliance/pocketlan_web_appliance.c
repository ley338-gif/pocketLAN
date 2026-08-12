#include "pocketlan/web_appliance.h"

#include <stdio.h>
#include <string.h>

#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "mdns.h"

#include "pocketlan/ethernet.h"
#include "pocketlan/lldp_format.h"
#include "pocketlan/probe.h"

static const char *TAG = "pocketlan_web";

#define POCKETLAN_MDNS_HOSTNAME "pocketlan"

/* index.html embedded via CMakeLists.txt EMBED_TXTFILES - a real static
 * asset file (components/web_appliance/web/index.html), not a C string
 * literal, so it needs no escaping and can be edited as plain HTML/CSS/JS.
 * ESP-IDF's EMBED_TXTFILES appends a NUL terminator; the length below
 * excludes it. */
extern const uint8_t index_html_start[] asm("_binary_index_html_start");
extern const uint8_t index_html_end[] asm("_binary_index_html_end");

static bool s_urls_logged;

/* Escapes '"'/'\\' and strips control bytes (<0x20) - LLDP text fields
 * come from the network, not from this project's own code, so they must
 * not be trusted to already be safe to embed in a JSON string literal. */
static void json_escape(char *dst, size_t dst_cap, const char *src)
{
    size_t o = 0;
    if (dst_cap == 0) {
        return;
    }
    for (const unsigned char *p = (const unsigned char *)src; *p != '\0' && o + 2 < dst_cap; p++) {
        if (*p == '"' || *p == '\\') {
            dst[o++] = '\\';
            dst[o++] = (char)*p;
        } else if (*p >= 0x20 && *p < 0x7f) {
            dst[o++] = (char)*p;
        }
    }
    dst[o] = '\0';
}

static esp_err_t index_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, (const char *)index_html_start, (ssize_t)(index_html_end - index_html_start - 1));
    return ESP_OK;
}

/* Browsers request this automatically; we don't ship one. Responding
 * 204 (rather than the default 404) avoids a spurious-looking error in
 * the server log for entirely expected, harmless browser behavior. */
static esp_err_t favicon_get_handler(httpd_req_t *req)
{
    httpd_resp_set_status(req, HTTPD_204);
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

static esp_err_t status_get_handler(httpd_req_t *req)
{
    pocketlan_eth_link_info_t info;
    pocketlan_eth_get_link_info(&info);

    char buf[256];
    int n = snprintf(buf, sizeof(buf),
                      "{\"v\":1,\"device\":\"PocketLAN\",\"link\":{\"state\":\"%s\"",
                      info.link_up ? "up" : "down");
    if (info.link_up && n > 0 && (size_t)n < sizeof(buf)) {
        n += snprintf(buf + n, sizeof(buf) - (size_t)n,
                       ",\"speed_mbps\":%u,\"duplex\":\"%s\"",
                       (unsigned)info.speed_mbps, info.duplex_full ? "full" : "half");
    }
    if (n > 0 && (size_t)n < sizeof(buf)) {
        n += snprintf(buf + n, sizeof(buf) - (size_t)n, "},\"network\":{");
    }
    if (info.has_ip && n > 0 && (size_t)n < sizeof(buf)) {
        n += snprintf(buf + n, sizeof(buf) - (size_t)n,
                       "\"ipv4\":\"" IPSTR "\",\"gateway\":\"" IPSTR "\"",
                       IP2STR(&info.ip), IP2STR(&info.gateway));
    }
    if (n > 0 && (size_t)n < sizeof(buf)) {
        snprintf(buf + n, sizeof(buf) - (size_t)n, "}}");
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t neighbor_get_handler(httpd_req_t *req)
{
    pocketlan_lldp_neighbor_t n;
    if (!pocketlan_probe_get_neighbor(&n)) {
        httpd_resp_set_type(req, "application/json");
        httpd_resp_send(req, "{\"v\":1,\"protocol\":\"lldp\",\"present\":false}", HTTPD_RESP_USE_STRLEN);
        return ESP_OK;
    }

    char chassis_id[96], chassis_id_esc[128];
    pocketlan_lldp_format_id(&n.chassis_id, chassis_id, sizeof(chassis_id));
    json_escape(chassis_id_esc, sizeof(chassis_id_esc), chassis_id);

    char port_id[96], port_id_esc[128];
    pocketlan_lldp_format_id(&n.port_id, port_id, sizeof(port_id));
    json_escape(port_id_esc, sizeof(port_id_esc), port_id);

    char sys_name_esc[96] = "";
    if (n.has_system_name) {
        json_escape(sys_name_esc, sizeof(sys_name_esc), n.system_name);
    }
    char sys_desc_esc[192] = "";
    if (n.has_system_desc) {
        json_escape(sys_desc_esc, sizeof(sys_desc_esc), n.system_desc);
    }
    char port_desc_esc[192] = "";
    if (n.has_port_desc) {
        json_escape(port_desc_esc, sizeof(port_desc_esc), n.port_desc);
    }
    char mgmt_addr_esc[64] = "";
    if (n.mgmt_addr.present) {
        char formatted[64];
        pocketlan_lldp_format_mgmt_addr(&n.mgmt_addr, formatted, sizeof(formatted));
        json_escape(mgmt_addr_esc, sizeof(mgmt_addr_esc), formatted);
    }

    char buf[512];
    int len = snprintf(buf, sizeof(buf),
                        "{\"v\":1,\"protocol\":\"lldp\",\"present\":true,\"neighbor\":{\"chassis_id\":\"%s\"",
                        chassis_id_esc);
    if (n.has_system_name && len > 0 && (size_t)len < sizeof(buf)) {
        len += snprintf(buf + len, sizeof(buf) - (size_t)len, ",\"system_name\":\"%s\"", sys_name_esc);
    }
    if (n.has_system_desc && len > 0 && (size_t)len < sizeof(buf)) {
        len += snprintf(buf + len, sizeof(buf) - (size_t)len, ",\"system_description\":\"%s\"", sys_desc_esc);
    }
    if (len > 0 && (size_t)len < sizeof(buf)) {
        len += snprintf(buf + len, sizeof(buf) - (size_t)len, ",\"port_id\":\"%s\"", port_id_esc);
    }
    if (len > 0 && (size_t)len < sizeof(buf)) {
        /* Always present (possibly empty), matching the task's example schema. */
        len += snprintf(buf + len, sizeof(buf) - (size_t)len, ",\"port_description\":\"%s\"", port_desc_esc);
    }
    if (n.mgmt_addr.present && len > 0 && (size_t)len < sizeof(buf)) {
        len += snprintf(buf + len, sizeof(buf) - (size_t)len, ",\"management_address\":\"%s\"", mgmt_addr_esc);
    }
    if (n.has_ttl && len > 0 && (size_t)len < sizeof(buf)) {
        len += snprintf(buf + len, sizeof(buf) - (size_t)len, ",\"ttl\":%u", (unsigned)n.ttl);
    }
    if (n.vlan.pvid_present && len > 0 && (size_t)len < sizeof(buf)) {
        len += snprintf(buf + len, sizeof(buf) - (size_t)len, ",\"pvid\":%u", (unsigned)n.vlan.pvid);
    }
    if (len > 0 && (size_t)len < sizeof(buf)) {
        snprintf(buf + len, sizeof(buf) - (size_t)len, "}}");
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

esp_err_t pocketlan_web_appliance_init(void)
{
    /* mDNS is started best-effort: a failure here must not prevent the
     * HTTP server (reachable via the DHCP IP regardless, see
     * docs/WEB_APPLIANCE.md) from starting. */
    esp_err_t mdns_err = mdns_init();
    if (mdns_err == ESP_OK) {
        mdns_err = mdns_hostname_set(POCKETLAN_MDNS_HOSTNAME);
        if (mdns_err != ESP_OK) {
            ESP_LOGE(TAG, "mdns_hostname_set failed: %s", esp_err_to_name(mdns_err));
        }
        mdns_instance_name_set("PocketLAN Probe");
        mdns_err = mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
        if (mdns_err != ESP_OK) {
            ESP_LOGE(TAG, "mdns_service_add failed: %s", esp_err_to_name(mdns_err));
        }
    } else {
        ESP_LOGE(TAG, "mdns_init failed: %s (http://<DHCP-IP> remains available)", esp_err_to_name(mdns_err));
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t server = NULL;
    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed: %s", esp_err_to_name(err));
        return err;
    }

    static const httpd_uri_t index_uri = {
        .uri = "/", .method = HTTP_GET, .handler = index_get_handler,
    };
    static const httpd_uri_t status_uri = {
        .uri = "/api/status", .method = HTTP_GET, .handler = status_get_handler,
    };
    static const httpd_uri_t neighbor_uri = {
        .uri = "/api/neighbor", .method = HTTP_GET, .handler = neighbor_get_handler,
    };
    static const httpd_uri_t favicon_uri = {
        .uri = "/favicon.ico", .method = HTTP_GET, .handler = favicon_get_handler,
    };
    httpd_register_uri_handler(server, &index_uri);
    httpd_register_uri_handler(server, &status_uri);
    httpd_register_uri_handler(server, &neighbor_uri);
    httpd_register_uri_handler(server, &favicon_uri);

    ESP_LOGI(TAG, "Web appliance ready (GET /, /api/status, /api/neighbor, /favicon.ico)");
    return ESP_OK;
}

void pocketlan_web_appliance_service(void)
{
    pocketlan_eth_link_info_t info;
    pocketlan_eth_get_link_info(&info);

    if (info.has_ip && !s_urls_logged) {
        s_urls_logged = true;
        ESP_LOGI(TAG, "PocketLAN Web UI:");
        ESP_LOGI(TAG, "  http://%s.local", POCKETLAN_MDNS_HOSTNAME);
        ESP_LOGI(TAG, "  http://" IPSTR, IP2STR(&info.ip));
    } else if (!info.has_ip) {
        /* Reprint the moment a new lease is obtained (e.g. after a
         * reconnect), rather than only once ever per boot. */
        s_urls_logged = false;
    }
}
