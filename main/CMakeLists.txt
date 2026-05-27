idf_component_register(
    SRCS "app_main.c"
    INCLUDE_DIRS "."
    REQUIRES app_state metrics camera_pipeline link_transport esp_timer nvs_flash esp_event
)
