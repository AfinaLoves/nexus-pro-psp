TARGET = audio
OBJS = audio_boost.o

INCDIR = src/plugins/audio src/plugins/me_core src/core src/ui

CFLAGS = -O2 -G0 -Wall -fshort-wchar -fno-pic -mno-check-zero-division -fno-builtin
CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASFLAGS = $(CFLAGS)

LIBDIR =
LIBS = -lpspsystemctrl_kernel -lpspkernel -lpspctrl_driver -lpspdisplay_driver -lpsppower -lpsputility -lpspctrl -lgcc

PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build_prx.mak