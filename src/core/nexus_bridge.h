#ifndef NEXUS_BRIDGE_H
#define NEXUS_BRIDGE_H
#include <stdint.h>
#define NEXUS_BRIDGE_ABI 2
#define NID_NEXUS_EXT_REGISTER_RENDER 0x40518BE0u
#define NID_NEXUS_EXT_TOAST           0x10E52BCEu
#define NID_NEXUS_EXT_IS_VSH          0x560186EDu
#define NID_NEXUS_EXT_GET_ABI_VERSION 0x28826FF1u
#define NID_NEXUS_EXT_GET_HW_INFO     0xA1A936D1u
#define NID_NEXUS_EXT_REGISTER_PANEL  0x5F784406u

typedef void (*NexusExtRenderFn)(void *, int, int, int, int);
typedef struct {
    uint32_t size;     /* Caller sets sizeof(NexusHwInfo). */
    uint32_t model;    /* generation: 1=01g, 5=Go, 9=09g */
    uint32_t ram_mb;
    uint32_t free_ram; /* largest contiguous user block in bytes */
    uint32_t low_ram;
    uint32_t lang;     /* EN=0 RU=1 JP=2 */
    char storage[5];   /* preferred mounted plugin device, with colon */
    uint8_t reserved[3];
} NexusHwInfo;

enum { NX_PANEL_PREV=-1, NX_PANEL_READ=0, NX_PANEL_NEXT=1, NX_PANEL_APPLY=2 };
#define NX_PANEL_ROWS 6
/* Called on the core worker. READ must be side-effect free. Return 0
 * and write UTF-8 strings into both buffers. Keep labels/values <=20 glyphs. */
typedef int (*NexusPanelFn)(int row, int action, int lang, char *label,
                            unsigned label_size, char *value, unsigned value_size);
typedef struct {
    uint32_t size;
    const char *title;
    uint32_t rows;
    NexusPanelFn callback;
} NexusPanel;

#if defined(__PSP__) && !defined(__cplusplus)
_Static_assert(sizeof(NexusHwInfo)==32 && sizeof(NexusPanel)==16, "NexusBridge v2 ABI drift");
#endif

#ifdef __cplusplus
extern "C" {
#endif
int nexus_ext_register_render(NexusExtRenderFn cb);
void nexus_ext_toast(const char *title, const char *sub, unsigned int color);
int nexus_ext_is_vsh(void);
int nexus_ext_get_abi_version(void);
int nexus_ext_get_hw_info(NexusHwInfo *info);
/* One panel per kernel module. Register from module code, pass NULL
 * from the same PRX to detach. Keep callback resident until stop. */
int nexus_ext_register_panel(const NexusPanel *panel);
#ifdef __cplusplus
}
#endif
#endif
