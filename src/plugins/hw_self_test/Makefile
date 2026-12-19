include $(PSPPROJECT)/Makefile.defs

TARGET = hw_self_test.prx
OBJS = hw_self_test.o

LIBS = -lpspkernel -lpsppower -lpspsysreg -lpspdisplay

all: $(TARGET)

clean:
	rm -f *.o *.prx

install: $(TARGET)
	$(COPY) $(TARGET) $(PSPDIR)/plugins

include $(PSPPROJECT)/Makefile.rules