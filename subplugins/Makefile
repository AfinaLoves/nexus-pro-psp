MODULES := ambient_fx nexus_bgm nexus_cloud nexus_xmb nexus_fastio nexus_tex nexus_net nexus_joy nexus_state nexus_compat nexus_dev nexus_audio3d nexus_shaders nexus_saves nexus_macro
.DEFAULT_GOAL := all
.PHONY: all clean $(MODULES)
all: $(MODULES)
$(MODULES):
	$(MAKE) -C $@ all
clean:
	@set -e; for dir in $(MODULES); do $(MAKE) -C $$dir clean; done
