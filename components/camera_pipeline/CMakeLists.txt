idf_component_register(
    SRCS "src/camera_pipeline.c"
    INCLUDE_DIRS "include"
    REQUIRES esp32-camera esp_timer freertos metrics
)
