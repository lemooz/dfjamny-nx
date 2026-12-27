#ifndef DEFJAM_SALTY_FPS_H
#define DEFJAM_SALTY_FPS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void salty_fps_init(void);
void salty_fps_tick(uint16_t render_w, uint16_t render_h, uint16_t out_w, uint16_t out_h, uint8_t target_fps);
void salty_fps_exit(void);

#ifdef __cplusplus
}
#endif

#endif
