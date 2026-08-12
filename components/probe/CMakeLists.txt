idf_component_register(
    SRCS "pocketlan_probe.c"
    INCLUDE_DIRS "include"
    REQUIRES lldp ethernet transport
)
