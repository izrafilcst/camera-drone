#include "body_log_core.h"

static int16_t s_l = 0;
static int16_t s_r = 0;

static int16_t sat_i16(int32_t v) {
    if (v >  1000) return  1000;
    if (v < -1000) return -1000;
    return (int16_t)v;
}

void body_log_core_apply(const control_command_t *cmd) {
    int32_t thr = cmd->axis[0];
    int32_t str = cmd->axis[1];
    s_l = sat_i16(thr + str);
    s_r = sat_i16(thr - str);
}

void body_log_core_safe(void) {
    s_l = 0;
    s_r = 0;
}

void body_log_core_get(int16_t *out_l, int16_t *out_r) {
    if (out_l) *out_l = s_l;
    if (out_r) *out_r = s_r;
}
