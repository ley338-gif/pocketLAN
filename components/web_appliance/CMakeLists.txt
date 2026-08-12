idf_component_register(
    SRCS "pocketlan_web_appliance.c"
    INCLUDE_DIRS "include"
    EMBED_TXTFILES "web/index.html"
    REQUIRES esp_http_server ethernet probe
)
