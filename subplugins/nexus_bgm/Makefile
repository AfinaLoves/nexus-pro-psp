TARGET = nexus_bgm
EXTRA_LIBS = -lpspaudio_driver
HELIX_OBJS = \
	helix/bitstream.o helix/buffers.o helix/dct32.o helix/dequant.o \
	helix/dqchan.o helix/huffman.o helix/hufftabs.o helix/imdct.o \
	helix/mp3dec.o helix/mp3tabs.o helix/polyphase.o helix/scalfact.o \
	helix/stproc.o helix/subband.o helix/trigtabs.o
EXTRA_OBJS = $(HELIX_OBJS)
EXTRA_CFLAGS = -Ihelix
include ../plugin.mk
$(HELIX_OBJS): CFLAGS += -O3 -fwrapv -Wno-unused-parameter -Wno-sign-compare -Wno-unused-variable -Wno-misleading-indentation -Wno-unused-but-set-variable
