TARGET = ambient_fx
OBJS = main.o exports.o systemctrl.o

BUILD_PRX = 1
PRX_EXPORTS = exports.exp

USE_KERNEL_LIBC = 1
USE_KERNEL_LIBS = 1

INCDIR = ../../src/cfw
CFLAGS = -Oz -G0 -Wall -Wextra -fno-pic -fno-builtin -MMD -MP
LDFLAGS = -Wl,-Map=ambient_fx.map
LIBS = -lpspkernel -lpspctrl_driver -lpspdisplay_driver

PSPSDK ?= $(PSPDEV)/psp/sdk
include $(PSPSDK)/lib/build_prx.mak

-include main.d

systemctrl.o: ../../src/cfw/systemctrl.S
	$(CC) $(CFLAGS) -DNEXUS_WAIFUFX -c $< -o $@
