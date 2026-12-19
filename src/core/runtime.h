#pragma once
#include "nexus_services.h"
int nexus_callback_owner(const void *addr);
int nexus_worker_paused(void);
void nx_runtime_present(void);
void nx_runtime_forget(int modid);
void nx_runtime_shutdown(void);
void nx_runtime_ctrl(unsigned *buttons, unsigned char *lx, unsigned char *ly);
void nx_runtime_ctrl_filter(unsigned *buttons, unsigned char *lx, unsigned char *ly, int vsh_or_paused);
int  nx_runtime_shader_busy(void);
int  nx_runtime_shader_active(void);
int  nx_runtime_shader_apply(void *topaddr, int stride, int format, int draw);
int  nx_runtime_shader_release_ge(void);
void nx_runtime_set_game_vol(int pct);
int  nx_runtime_get_game_vol(void);
void nx_runtime_init_game_audio(void);
int  nx_runtime_audio_hooked(void); /* 1=active, 0=not armed, -1=blocked by another plugin */
