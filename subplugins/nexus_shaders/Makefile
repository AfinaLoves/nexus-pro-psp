TARGET = nexus_shaders
EXTRA_OBJS = shader_list.o
EXTRA_CFLAGS = -I../../src/plugins/shaders
include ../plugin.mk
shader_list.o: ../../src/plugins/shaders/shader_list.c
	$(CC) $(CFLAGS) -c $< -o $@
