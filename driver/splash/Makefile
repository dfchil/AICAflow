# libaicaflow_splash.a: the AICAflow splash screen, for any KOS program that
# uses AICAflow, and the sound for enDjinn's splash. Builds from the committed
# files in generated/ with KOS alone.
#
#   make           the library
#   make assets    remakes generated/ from the logo SVG and the sound's
#                  generator; needs python3, a host C compiler and AICAforge
#                  (make dependencies in the repository root)
KOS_WRAPPER ?= kos-cc
AR = sh-elf-ar
CFLAGS ?= -O2 -g -Wall -Wextra -Werror -std=gnu11
INCLUDES := -Iinclude -Isrc -Igenerated -I../sh4/include -I../include -I../format/include
OBJS := build/splash.o build/splash_audio.o build/splash_dsp.o build/splash_aicaflow_sound.o build/splash_assets.o \
	build/endjinn_splash.o build/endjinn_splash_assets.o
LIB := libaicaflow_splash.a
HEADERS := include/aicaflow/splash.h include/aicaflow/endjinn_splash.h src/logo_strips.h src/splash_audio.h \
	src/splash_dsp.h src/splash_timeline.h generated/aicaflow_logo.h generated/splash_assets.h \
	generated/endjinn_splash_assets.h \
	$(wildcard ../sh4/include/aicaflow/*.h ../include/aicaflow/*.h ../format/include/aicaflow/*.h)

all: $(LIB)

$(LIB): $(OBJS)
	@$(RM) $@
	$(AR) rcsD $@ $(OBJS)

build/%.o: src/%.c $(HEADERS)
	@mkdir -p build
	$(KOS_WRAPPER) $(CFLAGS) $(INCLUDES) -c $< -o $@

build/%_assets.o: generated/%_assets.c generated/%_assets.h
	@mkdir -p build
	$(KOS_WRAPPER) $(CFLAGS) $(INCLUDES) -c $< -o $@

clean:
	rm -rf build $(LIB)

# The generated files: the logo's strips and the sound, a fanfare written by
# tools/splash_sound.c, and enDjinn's splash's sound, written by
# tools/endjinn_sound.c.
# The closest zooms the splash draws, in screen pixels per logo unit at 640
# wide: of the whole logo, and of the chip, the mark, alone. The converter
# flattens curves finely enough for them. They must cover SPLASH_MAX_ZOOM and
# SPLASH_MARK_MAX_ZOOM in src/splash_timeline.h. The mark is the strokes left
# of LOGO_MARK_RIGHT; the name's last word, "flow", is the strokes right of
# LOGO_WORD_LEFT.
LOGO_MAX_PX_PER_UNIT := 0.8
LOGO_MARK_MAX_PX_PER_UNIT := 2.7
LOGO_MARK_RIGHT := 200
LOGO_WORD_LEFT := 520
LOGO_SVG := ../../docs/img/aicaflow.svg
AICAFORGE_DIR ?= ../../dependencies/AICAforge
AICAFORGE_FORMAT := $(AICAFORGE_DIR)/dependencies/AICAflow/driver/format
HOST_CC ?= cc
HOST_BUILD := build/host
SPLASH_SOUND_SRCS := tools/splash_sound.c $(AICAFORGE_DIR)/src/afx_compile_c.c $(AICAFORGE_FORMAT)/src/codec.c
ENDJINN_SOUND_SRCS := tools/endjinn_sound.c $(AICAFORGE_DIR)/src/afx_compile_c.c $(AICAFORGE_FORMAT)/src/codec.c

assets:
	@test -f $(AICAFORGE_DIR)/src/afx_compile_c.c || \
		{ echo "Missing AICAforge. Run make dependencies in the repository root first." >&2; exit 1; }
	@mkdir -p $(HOST_BUILD) generated
	python3 tools/svg2strips.py $(LOGO_SVG) generated/aicaflow_logo.h aicaflow \
		--max-px-per-unit $(LOGO_MAX_PX_PER_UNIT) --mark-right $(LOGO_MARK_RIGHT) \
		--mark-max-px-per-unit $(LOGO_MARK_MAX_PX_PER_UNIT) --word-left $(LOGO_WORD_LEFT)
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -I$(AICAFORGE_FORMAT)/include -I$(AICAFORGE_DIR)/src \
		$(SPLASH_SOUND_SRCS) -lm -o $(HOST_BUILD)/splash_sound
	$(HOST_BUILD)/splash_sound $(HOST_BUILD)/splash.afb $(HOST_BUILD)/splash.afx
	python3 tools/embed_assets.py $(HOST_BUILD)/splash.afb $(HOST_BUILD)/splash.afx \
		generated/splash_assets.c generated/splash_assets.h
	$(HOST_CC) -std=c11 -O2 -Wall -Wextra -Werror -I$(AICAFORGE_FORMAT)/include -I$(AICAFORGE_DIR)/src \
		$(ENDJINN_SOUND_SRCS) -lm -o $(HOST_BUILD)/endjinn_sound
	$(HOST_BUILD)/endjinn_sound $(HOST_BUILD)/endjinn.afb $(HOST_BUILD)/endjinn.afx
	python3 tools/embed_assets.py --prefix endjinn_splash --generator tools/endjinn_sound.c \
		$(HOST_BUILD)/endjinn.afb $(HOST_BUILD)/endjinn.afx \
		generated/endjinn_splash_assets.c generated/endjinn_splash_assets.h

.PHONY: all clean assets
