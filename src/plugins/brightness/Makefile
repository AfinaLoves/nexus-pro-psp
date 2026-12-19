# Makefile for brightness plugin

OBJS = brightness.o
LIBS = -lpspdisplay -lpspkernel

# Build rule for the plugin
libbrightness.a: $(OBJS)
	$(AR) r $@ $^

# Compile rule for brightness.o
brightness.o: brightness.c
	$(CC) -c $< -o $@ -I../ui/ -I../plugins/brightness/