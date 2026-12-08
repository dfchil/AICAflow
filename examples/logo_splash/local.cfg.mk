# The splash is untextured triangle strips made from the logo SVG at build
# time, with a sound AICAflow plays from a flow generated at build time.
ENJ_ROMDIR := embeds
# The strips carry their own one-pixel alpha feather, so no FSAA.
ENJ_FSAA := 0
OPTLEVEL := 2
ENJ_CFLAGS += -Wall -Wextra -Werror

SH4ZAM_DIR ?= ../../dependencies/sh4zam
LOGO_SVG := ../../docs/img/aicaflow.svg
# The closest zoom the splash draws, in screen pixels per logo unit; the
# converter flattens curves finely enough for it. Keep in step with
# SPLASH_MAX_ZOOM in code/main.c.
LOGO_MAX_PX_PER_UNIT := 0.8
LOGO_GENERATED := build/generated
LOGO_HEADER := $(LOGO_GENERATED)/aicaflow_logo.h

ENJ_INCLUDES += -I$(SH4ZAM_DIR)/include -I$(LOGO_GENERATED)
ENJ_HOST_APP_CPPFLAGS += -I$(SH4ZAM_DIR)/include -I$(LOGO_GENERATED)

$(LOGO_HEADER): $(LOGO_SVG) tools/svg2strips.py local.cfg.mk
	@mkdir -p $(@D)
	python3 tools/svg2strips.py $(LOGO_SVG) $@ aicaflow --max-px-per-unit $(LOGO_MAX_PX_PER_UNIT)

$(ENJ_BUILDDIR)/code/main.o build/pc-endjinn/code/main.o: $(LOGO_HEADER)

# The PC build uses sh4zam's software back-end, which keeps XMTRX in memory
# defined in one of sh4zam's sources. The Dreamcast build needs no library.
ENJ_HOST_EXTRA_OBJS += build/pc-endjinn/sh4zam/shz_xmtrx_sw.o
build/pc-endjinn/sh4zam/%.o: $(SH4ZAM_DIR)/source/sw/%.c
	@mkdir -p $(@D)
	$(CC) $(ENJ_HOST_CFLAGS) -I$(SH4ZAM_DIR)/include -c $< -o $@

# The sound: tools/splash_sound.c writes an AFB and AFX with AICAforge's event
# compiler (as afx_demo_assets does); the program embeds them with the firmware.
ENJ_INCLUDES += -I../../driver/format/include -I../../driver/include -I../../driver/sh4/include
ENJ_LDLIBS += ../../driver/sh4/libaicaflow_host.a
AICAFORGE_DIR ?= ../../dependencies/AICAforge
AICAFORGE_FORMAT := $(AICAFORGE_DIR)/dependencies/AICAflow/driver/format
HOST_CC ?= cc
# Which sound, see tools/splash_sound.c: pulse (a pulse train rung through DSP
# resonators), bloom (32 voices gliding into a chord) or bloom_pulse (both).
# SPLASH_FOLLOW=1 has the program steer it from the picture.
SPLASH_SOUND ?= pulse
SPLASH_FOLLOW ?= 0
ifeq ($(filter bloom pulse bloom_pulse,$(SPLASH_SOUND)),)
$(error SPLASH_SOUND must be bloom, pulse or bloom_pulse)
endif
ifeq ($(filter 0 1,$(SPLASH_FOLLOW)),)
$(error SPLASH_FOLLOW must be 0 or 1)
endif
SPLASH_DEFINES := -DSPLASH_SOUND_FOLLOW=$(SPLASH_FOLLOW) \
	-DSPLASH_SOUND_PULSE=$(if $(filter pulse bloom_pulse,$(SPLASH_SOUND)),1,0)
SPLASH_VARIANT := $(SPLASH_SOUND) $(if $(filter 1,$(SPLASH_FOLLOW)),follow,fixed)
ENJ_CFLAGS += $(SPLASH_DEFINES)
ENJ_HOST_APP_CPPFLAGS += $(SPLASH_DEFINES)
SPLASH_GENERATOR := $(LOGO_GENERATED)/splash_sound
SPLASH_SOUND_SRCS := tools/splash_sound.c $(AICAFORGE_DIR)/src/afx_compile_c.c $(AICAFORGE_FORMAT)/src/codec.c
SPLASH_ASSETS := $(LOGO_GENERATED)/splash.afb $(LOGO_GENERATED)/splash.afx

$(AICAFORGE_DIR)/src/afx_compile_c.c:
	@echo "Missing AICAforge. Run make dependencies in the repository root first." >&2
	@exit 1

$(SPLASH_GENERATOR): $(SPLASH_SOUND_SRCS) $(AICAFORGE_DIR)/src/afx_compile_c.h
	@mkdir -p $(@D)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -I$(AICAFORGE_FORMAT)/include -I$(AICAFORGE_DIR)/src $(SPLASH_SOUND_SRCS) -lm -o $@

# The variant's name, in a file rewritten only when the variant changes, so
# switching remakes the assets and the objects that depend on it. make 3.81
# compares times to the second, so the stamp waits one out first: otherwise a
# switch straight after a build would look up to date.
SPLASH_VARIANT_STAMP := $(LOGO_GENERATED)/splash_variant
$(SPLASH_VARIANT_STAMP): FORCE_SPLASH_VARIANT
	@mkdir -p $(@D)
	@test "`cat $@ 2>/dev/null`" = "$(SPLASH_VARIANT)" || { sleep 1; echo "$(SPLASH_VARIANT)" > $@; }
.PHONY: FORCE_SPLASH_VARIANT
FORCE_SPLASH_VARIANT:

# One run writes both files (make 3.81 has no grouped targets): the AFX is
# the target, and the AFB is touched after it so it never looks stale.
$(LOGO_GENERATED)/splash.afx: $(SPLASH_GENERATOR) $(SPLASH_VARIANT_STAMP)
	$(SPLASH_GENERATOR) $(SPLASH_VARIANT) $(LOGO_GENERATED)/splash.afb $@
	@touch $(LOGO_GENERATED)/splash.afb
$(LOGO_GENERATED)/splash.afb: $(LOGO_GENERATED)/splash.afx
	@:

$(ENJ_BUILDDIR)/code/main.o build/pc-endjinn/code/main.o: $(SPLASH_ASSETS) ../../firmware/aicaflow.drv
$(ENJ_BUILDDIR)/code/splash_audio.o build/pc-endjinn/code/splash_audio.o: $(SPLASH_VARIANT_STAMP)
$(ENJ_BINDIR)/$(ENJ_BASENAME).elf: ../../driver/sh4/libaicaflow_host.a

../../driver/sh4/libaicaflow_host.a:
	$(MAKE) -C $(@D)
