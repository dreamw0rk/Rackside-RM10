/* The panel: framebuffer (drawn turned a quarter), touch and backlight. */
#pragma once

#include <stdbool.h>

#include "lvgl.h"

/* Opens the framebuffer and makes the LVGL display; NULL on error. */
lv_display_t *panel_display(const char *fb_path);
/* Pointer input from the touch controller (found by name; it may show up after start). */
lv_indev_t *panel_touch(void);
/* Backlight 0..100 (0 turns it off; the panel itself stays on, so a touch still wakes it).
 * Returns true when the sysfs writes succeeded. */
bool panel_backlight(int percent);
/* Milliseconds since the last touch. */
uint32_t panel_idle_ms(void);
/* While asleep, the first touch only wakes the screen and is not passed on. */
void panel_set_asleep(bool asleep);
bool panel_woke(void);
/* How long the reset button (gpio-keys "keys") has been held, in ms; 0 when it is up. reset-button.service
 * does the reset itself; the screen only shows the countdown. */
uint32_t panel_reset_held_ms(void);
