# Common kernel PRX build. Targets have independent export objects.
.DEFAULT_GOAL := all
OBJS = main.o exports.o systemctrl.o $(EXTRA_OBJS)
BUILD_PRX = 1
PRX_EXPORTS = ../exports.exp
USE_KERNEL_LIBC = 1
USE_KERNEL_LIBS = 1
INCDIR = ../../src/cfw ../../src/core ../../src ../
CFLAGS = -Oz -G0 -Wall -Wextra -fno-pic -fno-builtin -fno-optimize-sibling-calls -ffunction-sections -fdata-sections -MMD -MP -fstack-usage $(EXTRA_CFLAGS)
LDFLAGS = -Wl,--gc-sections,-u,__library_exports,-Map=$(TARGET).map
LIBS = $(EXTRA_LIBS) -lpspkernel -lpspctrl_driver -lpspdisplay_driver -lgcc
PSPSDK ?= $(PSPDEV)/psp/sdk
include $(PSPSDK)/lib/build_prx.mak
exports.c: ../exports.exp
	psp-build-exports -b $< > $@
systemctrl.o: ../../src/cfw/systemctrl.S
	$(CC) $(CFLAGS) -DNEXUS_WAIFUFX -c $< -o $@
-include $(OBJS:.o=.d)
