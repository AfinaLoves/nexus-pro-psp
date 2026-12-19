#ifndef NEXUS_HOOKS_H
#define NEXUS_HOOKS_H

#include <pspkernel.h>
#include <pspctrl.h>
#include <pspdisplay.h>
#include <psptypes.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Default hardware combo to toggle the Nexus overlay: L + R + SELECT */
#define NEXUS_HOTKEY_DEFAULT    (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER | PSP_CTRL_SELECT)

/* Overlay states */
#define NEXUS_OVERLAY_CLOSED    0
#define NEXUS_OVERLAY_OPEN      1

/* Intercepted framebuffer state and timing information */
typedef struct {
    void *topaddr;          /* Current framebuffer pointer in VRAM or RAM */
    int   bufferwidth;      /* Framebuffer line width / pitch (usually 512) */
    int   pixelformat;      /* Pixel format: 0=565, 1=5551, 2=4444, 3=8888 */
    int   sync;             /* Sync mode: 0=immediate, 1=next frame */
    u32   frame_count;      /* Total frames rendered / captured */
    u64   last_frame_tick;  /* Microsecond timestamp of last frame (sceKernelGetSystemTimeWide) */
} NexusFrameBufferInfo;

/* Controller state tracking (edge-triggered inputs + analog stick) */
typedef struct {
    u32 buttons_held;       /* Currently pressed / held buttons */
    u32 buttons_pressed;    /* Buttons pressed this frame (edge-triggered) */
    u32 buttons_released;   /* Buttons released this frame (edge-triggered) */
    u8  analog_x;           /* Analog stick X (0..255, 128 is center) */
    u8  analog_y;           /* Analog stick Y (0..255, 128 is center) */
} NexusCtrlState;

/* Render callback signature: dispatched per frame inside hooked sceDisplaySetFrameBuf */
typedef void (*NexusRenderCallback)(void *topaddr, int bufferwidth, int pixelformat);

/* Core Hooking Subsystem Lifecycle */
void *overlay_framebuffer(void *topaddr, int stride, int format);
int  nexus_hooks_init(void);
void nexus_hooks_cleanup(void);
int  nexus_hooks_shutdown(void);
int  nexus_display_lock(void);
void nexus_display_unlock(void);

/* Contract Interfaces */
int  nexus_intercept_ctrl(SceCtrlData *pad);
void nexus_render_frame(void *vram_buffer, int pitch, int format);

/* Overlay state query and control */
int  nexus_is_overlay_active(void);
void nexus_set_overlay_active(int active);
void nexus_toggle_overlay(void);
int  nexus_is_active(void);

/* EDRAM contention control: HUD OFF + menu closed => zero uncached VRAM writes */
void nexus_set_hud_off(int off);
int  nexus_hud_off(void);

/* Hotkey configuration */
void nexus_set_hotkey_combo(u32 combo);
u32  nexus_get_hotkey_combo(void);

/* Framebuffer info query */
void  nexus_get_framebuffer_info(NexusFrameBufferInfo *out_info);
void* nexus_get_current_vram(void);

/* Controller state query */
void nexus_get_ctrl_state(NexusCtrlState *out_state);
u32  nexus_get_pressed_buttons(void);
u32  nexus_get_held_buttons(void);
void nexus_process_ctrl(SceCtrlData *pad_data);

/* Register custom render callback for HUD / dashboard blitting */
void nexus_set_render_callback(NexusRenderCallback cb);

/* MIPS Trampoline Hook tracking structure */
typedef struct {
    u32  target_addr;
    u32  orig_inst[2];
    u32  trampoline[8];
    int  installed;
} NexusMipsHook;

/* Dynamic function lookup and hooking API */
void* nexus_find_function(const char *modname, const char *libname, u32 nid);
int   nexus_hook_syscall(u32 func_addr, void *new_func, void **orig_func);
int   nexus_hook_function(u32 target_addr, void *new_func, void **trampoline_out);
int   nexus_unhook_function(u32 target_addr);

/* Internal hook callbacks */
int hook_sceCtrlPeekBufferPositive(SceCtrlData *pad_data, int count);
int hook_sceCtrlReadBufferPositive(SceCtrlData *pad_data, int count);
int hook_sceDisplaySetFrameBuf(void *topaddr, int bufferwidth, int pixelformat, int sync);

#ifdef __cplusplus
}
#endif

#endif /* NEXUS_HOOKS_H */
