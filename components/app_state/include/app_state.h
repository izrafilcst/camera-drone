#pragma once
#include <stdint.h>

typedef enum {
    LINK_INIT = 0,
    LINK_PAIRING,
    LINK_RUNNING,
    LINK_PAUSED,
} link_state_t;

typedef enum {
    L0 = 0,
    L1,
    L2,
    L3,
    L4,
    L_PAUSED,
} adapt_level_t;

void          app_state_init(void);
link_state_t  app_state_get_link(void);
void          app_state_set_link(link_state_t s);
adapt_level_t app_state_get_level(void);
void          app_state_set_level(adapt_level_t l);
uint8_t       app_state_get_jpeg_quality(void);
uint8_t       app_state_get_fps_target(void);
