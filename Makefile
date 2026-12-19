TARGET = nexus_core
.DEFAULT_GOAL := all
OBJS = \
	exports.o src/cfw/systemctrl.o \
	src/core/main.o src/core/runtime.o src/core/ram_budget.o src/core/panels.o src/i18n/i18n.o \
	src/core/hooks.o \
	src/core/config.o \
	src/core/profiles.o \
	src/ui/renderer.o \
	src/ui/hud.o \
	src/ui/menu.o \
	src/ui/bgm_drawer.o \
	src/plugins/oc_bus/oc_math.o \
	src/plugins/oc_bus/oc_driver.o \
	src/plugins/brightness/brightness.o \
	src/plugins/hot_reload/hot_reload.o \
	src/plugins/mod_loader/mod_loader.o \
	src/plugins/fps_unlock/fps_unlock.o \
	src/plugins/auto_tuner/auto_tuner.o \
	src/plugins/input_pro/input_pro.o \
	src/plugins/screenshot/screenshot_pro.o \
	src/plugins/gallery/gallery_pro.o \
	src/plugins/graphs/graphs.o \
	src/plugins/osd_pro/osd_pro.o \
	src/plugins/playtime/playtime.o \
	src/plugins/night_rider/night_rider.o

BUILD_PRX = 1
PRX_EXPORTS = exports.exp

USE_KERNEL_LIBC = 1
USE_KERNEL_LIBS = 1

INCDIR = src/cfw src/plugins/playtime src/plugins/graphs src/plugins/osd_pro src/plugins/input_pro src/plugins/screenshot src/plugins/auto_tuner src/plugins/fps_unlock src/plugins/hot_reload src/plugins/mod_loader src src/core src/ui src/plugins src/plugins/oc_bus src/plugins/brightness src/plugins/gallery
CFLAGS = -Oz -flto -flto-partition=one -fstack-usage -MMD -MP -G0 -Wall -fshort-wchar -fno-pic -mno-check-zero-division -fno-builtin -ffunction-sections -fdata-sections
LDFLAGS = -Wl,--gc-sections,-u,__library_exports,-Map=nexus.map
exports.o: CFLAGS += -fno-lto
CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASFLAGS = $(CFLAGS)

LIBDIR =
LIBS = -lpspkernel -lpspctrl_driver -lpspdisplay_driver -lpsppower -lpsprtc -lgcc

PSPSDK ?= $(PSPDEV)/psp/sdk
include $(PSPSDK)/lib/build_prx.mak

src/ui/renderer.o: src/ui/font_compact.h

-include $(OBJS:.o=.d)
