TARGET = hw_test_calib
OBJS = src/plugins/hw_test_calib/main.o

BUILD_PRX = 1
PRX_EXPORTS = exports.exp

USE_KERNEL_LIBC = 1
USE_KERNEL_LIBS = 1

INCDIR = src/plugins/hw_test_calib src/plugins/telemetry src/plugins/hw_self_test src/plugins/oc_bus src
CFLAGS = -O2 -G0 -Wall -fshort-wchar -fno-pic -mno-check-zero-division -fno-builtin
CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASFLAGS = $(CFLAGS)

LIBDIR =
LIBS = -lpspsystemctrl_kernel -lpspkernel -lpspctrl_driver -lpspdisplay_driver -lpsppower -lpsputility -lpspuser -lgcc

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build_prx.mak