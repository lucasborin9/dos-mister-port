// The parts of NitroSDK-PC's host that its 3D engine calls but the replay does
// not need: no window, no GPU renderer, no interpolation, no layout options.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct Gpu3dRenderer;

bool pc_video_headless(void) { return true; }
bool pc_video_gpu(void) { return false; }
void pc_video_gpu_failed(void) {}
const struct Gpu3dRenderer *pc_gpu3d_gpu_init(void) { return NULL; }
bool pc_compose_capture_wide(int bank) { (void)bank; return false; }
bool pc_layout_wide(void) { return false; }
uint32_t pc_lcd_frame_count(void) { return 0; }
void pc_lcd_set_speed(unsigned int speed) { (void)speed; }
unsigned int pc_lcd_speed(void) { return 1; }
const char *pc_settings_get(int setting) { (void)setting; return "off"; }
void pc_settings_watch(int setting, void (*changed)(void)) { (void)setting; (void)changed; }
