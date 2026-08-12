/*
 * Output transport abstraction (Phase 7 architecture prep).
 *
 * Today this only writes to stdout (USB serial console via
 * CONFIG_ESP_CONSOLE_UART_DEFAULT). It exists as its own component/API
 * boundary so that a future Android transport (BLE/Wi-Fi, out of scope for
 * this spike - see docs/ANDROID_INTEGRATION_FUTURE.md) can be added
 * without probe/lldp/ethernet code needing to change.
 */
#ifndef POCKETLAN_TRANSPORT_H
#define POCKETLAN_TRANSPORT_H

#ifdef __cplusplus
extern "C" {
#endif

void pocketlan_transport_init(void);

/* printf-style output to the active transport (stdout today). */
void pocketlan_transport_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#ifdef __cplusplus
}
#endif

#endif /* POCKETLAN_TRANSPORT_H */
