idf_component_register(
    SRCS "pocketlan_eth.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "."
    REQUIRES esp_eth esp_netif esp_event vfs lwip
)
