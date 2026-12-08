# libaicaflow_splash.a: the AICAflow splash screen, for any KOS program that
# uses AICAflow. Builds from the committed files in generated/ with KOS alone.
#
#   make           the library
#   make assets    remakes generated/ from the logo SVG and the sound's
#                  generator; needs python3, a host C compiler and AICAforge
#                  (make dependencies in the repository root)
KOS_WRAPPER ?= kos-cc
AR = sh-elf-ar
CFLAGS ?= -O2 -g -Wall -Wextra -Werror -std=gnu11
INCLUDES := -Iinclude -Isrc -Igenerated -I../sh4/include -I../include -I../format/include
OBJS := build/splash.o build/splash_audio.o build/splash_assets.o
LIB := libaicaflow_splash.a
HEADERS := include/aicaflow/splash.h src/logo_strips.h src/splash_audio.h src/splash_timeline.h \
	generated/aicaflow_logo.h generated/splash_assets.h \
	$(wildcard ../sh4/include/aicaflow/*.h ../include/aicaflow/*.h ../format/include/aicaflow/*.h)

all: $(LIB)

$(LIB): $(OBJS)
	@$(RM) $@
	$(AR) rcsD $@ $(OBJS)

build/%.o: src/%.c $(HEADERS)
	@mkdir -p build
	$(KOS_WRAPPER) $(CFLAGS) $(INCLUDES) -c $< -o $@

build/splash_assets.o: generated/splash_assets.c generated/splash_assets.h
	@mkdir -p build
	$(KOS_WRAPPER) $(CFLAGS) $(INCLUDES) -c $< -o $@

clean:
	rm -rf build $(LIB)

# The generated files. Which sound, see tools/splash_sound.c: pulse (a pulse
# train rung through DSP resonators), bloom (32 voices gliding into a chord)
# or bloom_pulse (both). SPLASH_FOLLOW=1 has the splash steer it from the
# picture through lane modifiers.
SPLASH_SOUND ?= pulse
SPLASH_FOLLOW ?= 0
# The closest zoom the splash draws, in screen pixels per logo unit at 640
# wide; the converter flattens curves finely enough for it. It must cover
# SPLASH_MAX_ZOOM in src/splash_timeline.h.
LOGO_MAX_PX_PER_UNIT := 0.8
LOGO_SVG := ../../docs/img/aicaflow.svg
AICAFORGE_DIR ?= ../../dependencies/AICAforge
AICAFORGE_FORMAT := $(AICAFORGE_DIR)/dependencies/AICAflow/driver/format
HOST_CC ?= cc
HOST_BUILD := build/host
SPLASH_SOUND_SRCS := tools/splash_sound.c $(AICAFORGE_DIR)/src/afx_compile_c.c $(AICAFORGE_FORMAT)/src/codec.c

assets:
	@test -f $(AICAFORGE_DIR)/src/afx_compile_c.c || \
		{ echo "Missing AICAforge. Run make dependencies in the repository root first." >&2; exit 1; }
	@case "$(SPLASH_SOUND)" in bloom|pulse|bloom_pulse) ;; \
		*) echo "SPLASH_SOUND must be bloom, pulse or bloom_pulse" >&2; exit 1;; esac
	@case "$(SPLASH_FOLLOW)" in 0|1) ;; *) echo "SPLASH_FOLLOW must be 0 or 1" >&2; exit 1;; esac
	@mkdir -p $(HOST_BUILD) generated
	python3 tools/svg2strips.py $(LOGO_SVG) generated/aicaflow_logo.h aicaflow \
		--max-px-per-unit $(LOGO_MAX_PX_PER_UNIT)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -I$(AICAFORGE_FORMAT)/include -I$(AICAFORGE_DIR)/src \
		$(SPLASH_SOUND_SRCS) -lm -o $(HOST_BUILD)/splash_sound
	$(HOST_BUILD)/splash_sound $(SPLASH_SOUND) $(if $(filter 1,$(SPLASH_FOLLOW)),follow,fixed) \
		$(HOST_BUILD)/splash.afb $(HOST_BUILD)/splash.afx
	python3 tools/embed_assets.py $(SPLASH_SOUND) $(SPLASH_FOLLOW) $(HOST_BUILD)/splash.afb \
		$(HOST_BUILD)/splash.afx generated/splash_assets.c generated/splash_assets.h

.PHONY: all clean assets
