idf_component_register(
    SRCS "src/control_source_bench.c"
    INCLUDE_DIRS "include"
    REQUIRES control_bus esp_timer
)
