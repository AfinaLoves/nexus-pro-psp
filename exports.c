#include <pspmoduleexport.h>
#define NULL ((void *) 0)

extern int module_start;
extern int module_stop;
extern int module_reboot_before;
extern int module_info;
static const unsigned int __syslib_exports[8] __attribute__((section(".rodata.sceResident"))) = {
	0xD632ACDB,
	0xCEE8593C,
	0x2F064FA6,
	0xF01D73A7,
	(unsigned int) &module_start,
	(unsigned int) &module_stop,
	(unsigned int) &module_reboot_before,
	(unsigned int) &module_info,
};

extern int nexus_ext_register_render;
extern int nexus_ext_toast;
extern int nexus_ext_is_vsh;
extern int nexus_ext_get_abi_version;
extern int nexus_ext_get_hw_info;
extern int nexus_ext_register_panel;
static const unsigned int __NexusBridge_exports[12] __attribute__((section(".rodata.sceResident"))) = {
	0x40518BE0,
	0x10E52BCE,
	0x560186ED,
	0x28826FF1,
	0xA1A936D1,
	0x5F784406,
	(unsigned int) &nexus_ext_register_render,
	(unsigned int) &nexus_ext_toast,
	(unsigned int) &nexus_ext_is_vsh,
	(unsigned int) &nexus_ext_get_abi_version,
	(unsigned int) &nexus_ext_get_hw_info,
	(unsigned int) &nexus_ext_register_panel,
};

extern int nexus_ext_get_services;
extern int nexus_ext_get_services_v2;
extern int nexus_ext_register_bgm_drawer;
static const unsigned int __NexusRuntime_exports[6] __attribute__((section(".rodata.sceResident"))) = {
	0x3FB5A879,
	0x85ABFB55,
	0x09298312,
	(unsigned int) &nexus_ext_get_services,
	(unsigned int) &nexus_ext_get_services_v2,
	(unsigned int) &nexus_ext_register_bgm_drawer,
};

const struct _PspLibraryEntry __library_exports[3] __attribute__((section(".lib.ent"), used)) = {
	{ NULL, 0x0000, 0x8000, 4, 1, 3, (unsigned int *) &__syslib_exports },
	{ "NexusBridge", 0x0000, 0x0001, 4, 0, 6, (unsigned int *) &__NexusBridge_exports },
	{ "NexusRuntime", 0x0000, 0x0001, 4, 0, 3, (unsigned int *) &__NexusRuntime_exports },
};
