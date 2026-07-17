idf_component_register(
    SRCS "app_main.c"
    INCLUDE_DIRS "."
    REQUIRES app_state metrics control_bus body control_source_bench
             camera_pipeline link_transport pair_store pairing_ble
             esp_timer nvs_flash esp_event
)
