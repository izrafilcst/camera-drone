idf_component_register(
    SRCS "src/link_transport.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_wifi esp_now nvs_flash frag_codec metrics
)
