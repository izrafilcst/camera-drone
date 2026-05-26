#pragma once
#include "esp_err.h"
#include "esp_camera.h"

esp_err_t     camera_pipeline_init(void);
esp_err_t     camera_pipeline_start(void);
void          camera_pipeline_stop(void);
camera_fb_t * camera_pipeline_take_latest(void);
void          camera_pipeline_return(camera_fb_t *fb);
void          camera_pipeline_set_quality(uint8_t q);   // 0..63
