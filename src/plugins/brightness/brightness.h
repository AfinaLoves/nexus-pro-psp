#ifndef NEXUS_BRIGHTNESS_H
#define NEXUS_BRIGHTNESS_H

#define BRIGHTNESS_MIN       8
#define BRIGHTNESS_MAX       100
#define BRIGHTNESS_STEP_MIN  1
#define BRIGHTNESS_STEP_MAX  11

int  brightness_init(void);
int  brightness_set_level(int level);
int  brightness_get_level(void);
int  brightness_set_step11(int step11);
int  brightness_get_step11(void);
int  brightness_get_step10(void); /* legacy alias -> step11 */
int  brightness_step_up(void);
int  brightness_step_down(void);
int  brightness_step_cycle(void); /* 1..11 -> 1 */
void brightness_set_screen_off(int off);
void brightness_toggle_screen_off(void);
int  brightness_is_screen_off(void);

#endif
