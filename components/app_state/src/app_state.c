#include "app_state.h"
#include <stdatomic.h>

static _Atomic link_state_t  s_link;
static _Atomic adapt_level_t s_level;

typedef struct { uint8_t quality; uint8_t fps; } level_cfg_t;
static const level_cfg_t LEVEL_CFG[] = {
    [L0]       = { 10, 24 },
    [L1]       = { 16, 24 },
    [L2]       = { 24, 24 },
    [L3]       = { 32, 12 },
    [L4]       = { 40, 6  },
    [L_PAUSED] = { 40, 0  },
};

void app_state_init(void) {
    atomic_store(&s_link, LINK_INIT);
    atomic_store(&s_level, L1);
}

link_state_t app_state_get_link(void) {
    return atomic_load(&s_link);
}

void app_state_set_link(link_state_t s) {
    atomic_store(&s_link, s);
}

adapt_level_t app_state_get_level(void) {
    return atomic_load(&s_level);
}

void app_state_set_level(adapt_level_t l) {
    atomic_store(&s_level, l);
}

uint8_t app_state_get_jpeg_quality(void) {
    return LEVEL_CFG[atomic_load(&s_level)].quality;
}

uint8_t app_state_get_fps_target(void) {
    return LEVEL_CFG[atomic_load(&s_level)].fps;
}
