idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES ethernet lldp probe transport web_appliance
)
