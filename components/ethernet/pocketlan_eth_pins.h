/*
 * GPIO pin map for the Waveshare ESP32-P4-ETH board's IP101 PHY
 * over RMII. DO NOT change these without updating docs/HARDWARE.md and
 * re-verifying against the board's schematic - see that document for the
 * sourcing/confidence of every one of these numbers.
 *
 * Not installed in components/ethernet/include/ on purpose: this pin map
 * is a private implementation detail of this board's bring-up, not part
 * of the public component API.
 */
#ifndef POCKETLAN_ETH_PINS_H
#define POCKETLAN_ETH_PINS_H

#define POCKETLAN_ETH_GPIO_MDC        31
#define POCKETLAN_ETH_GPIO_MDIO       52
#define POCKETLAN_ETH_GPIO_TX_EN      49
#define POCKETLAN_ETH_GPIO_TXD0       34
#define POCKETLAN_ETH_GPIO_TXD1       35
#define POCKETLAN_ETH_GPIO_CRS_DV     28
#define POCKETLAN_ETH_GPIO_RXD0       29
#define POCKETLAN_ETH_GPIO_RXD1       30
#define POCKETLAN_ETH_GPIO_REF_CLK_IN 50 /* PHY drives this; EMAC_CLK_EXT_IN */
#define POCKETLAN_ETH_GPIO_PHY_RESET  51 /* active-low */

#define POCKETLAN_ETH_PHY_ADDR        1

#endif /* POCKETLAN_ETH_PINS_H */
