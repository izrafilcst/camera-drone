idf_component_register(
    SRCS "src/body_log_core.c" "src/body_log.c"
    INCLUDE_DIRS "include"
    REQUIRES control_bus
)
