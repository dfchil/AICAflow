include ../../dependencies/enDjinn/base_link.mk

# The swap: at SWAP_S seconds bank A (samples silent by then) leaves AICA RAM
# and bank B (samples first played SWAP_GAP seconds later or after) takes its
# place. The gap covers loading B: about 150 ms on hardware.
SWAP_S := 64.05
SWAP_GAP := 0.4
SWAP_MS := 64050
ROOM := room_large 208

B := build
SPLIT := $(B)/split
OUT := $(B)/assets
ASSETS := $(addprefix $(OUT)/sunrise.,afb a.afb b.afb afx afc afv afi names.afi swp)
FETCHED := sources/.verified
DISC := $(ENJ_ROMDIR)/$(ENJ_BASENAME)
DISC_STAMP := $(DISC)/.assets
FIRMWARE := $(DISC)/aicaflow.drv
HOSTCC ?= cc
FORMAT := ../../driver/format
include ../authoring.mk
AUTHOR := $(AICAFORGE_BIN)/afx_compile
BANK_AUTHOR := $(AICAFORGE_BIN)/afx_bank
PROFILE_AUTHOR := $(AICAFORGE_BIN)/afx_profile

.PHONY: assets fetch-assets check

assets: $(OUT)/.built $(FIRMWARE)

fetch-assets: $(FETCHED)

$(FETCHED): fetch_assets.sh vsco_samples.sha256 iowa_sources.sha256
	sh fetch_assets.sh sources
	touch $@

$(B)/sunrise.mid: sunrise.py
	@mkdir -p $(@D)
	python3 -I sunrise.py $@

$(B)/iowa/.cut: tools/iowa_cut.py iowa_takes.txt $(FETCHED)
	rm -rf $(B)/iowa
	python3 -I tools/iowa_cut.py iowa_takes.txt sources/iowa $(B)/iowa
	touch $@

$(B)/afx_timeline: tools/afx_timeline.c $(wildcard $(FORMAT)/src/*.c)
	@mkdir -p $(@D)
	$(HOSTCC) -std=c11 -O2 -Wall -Wextra -I$(FORMAT)/include -o $@ $< $(FORMAT)/src/*.c

# One bank for the whole song (base), the hall profile on top (h), shorter
# releases for the notes that would ring into the swap, then the three banks.
$(OUT)/.built: sunrise.afbm $(wildcard instruments/*/*.sfz) $(B)/sunrise.mid $(B)/iowa/.cut $(FETCHED) \
		$(B)/afx_timeline tools/bank_swap.py $(AUTHOR) $(BANK_AUTHOR) $(PROFILE_AUTHOR)
	rm -rf $(B)/base $(B)/h $(SPLIT) $(OUT)
	mkdir -p $(B)/base $(B)/h $(SPLIT) $(OUT)
	$(BANK_AUTHOR) --oversize sunrise.afbm $(B)/base $(B)/base/sunrise.afb > $(B)/bank.log
	$(PROFILE_AUTHOR) init $(B)/base/sunrise.afx $(B)/sunrise.afp $(ROOM) > /dev/null
	$(PROFILE_AUTHOR) apply $(B)/base/sunrise.afx $(B)/base/sunrise.afc $(B)/sunrise.afp $(B)/h/sunrise.afx $(B)/h/sunrise.afc
	cp $(B)/base/sunrise.afb $(B)/base/sunrise.afi $(B)/base/sunrise.names.afi $(B)/h/
	$(B)/afx_timeline $(B)/h/sunrise.afx > $(B)/profiled.tl
	$(PROFILE_AUTHOR) inventory $(B)/base/sunrise.afx > $(B)/inventory.json
	python3 -I tools/bank_swap.py fades $(B)/profiled.tl $(B)/base/sunrise.names.afi $(B)/inventory.json \
		$(B)/sunrise.afp $(SWAP_S) $(SWAP_GAP) $(B)/fades.afp
	$(PROFILE_AUTHOR) apply $(B)/base/sunrise.afx $(B)/base/sunrise.afc $(B)/fades.afp $(B)/h/sunrise.afx $(B)/h/sunrise.afc
	$(B)/afx_timeline $(B)/h/sunrise.afx > $(B)/sunrise.tl
	python3 -I tools/bank_swap.py split $(B)/sunrise.tl $(B)/base/sunrise.names.afi $(SWAP_S) $(SWAP_GAP) $(SPLIT)/split.json
	python3 -I tools/bank_swap.py banks $(B)/base/sunrise.afb $(B)/base/sunrise.names.afi $(SPLIT)/split.json $(SPLIT)
	$(BANK_AUTHOR) --merge --shared $(SPLIT)/A.afb --shared $(SPLIT)/B.afb $(SPLIT)/core.afb $(SPLIT) $(B)/h/sunrise.afx
	cp $(SPLIT)/core.afb $(OUT)/sunrise.afb
	cp $(SPLIT)/A.afb $(OUT)/sunrise.a.afb
	cp $(SPLIT)/B.afb $(OUT)/sunrise.b.afb
	cp $(SPLIT)/sunrise.afx $(SPLIT)/sunrise.afc $(B)/base/sunrise.afi $(B)/base/sunrise.names.afi $(OUT)/
	$(AUTHOR) --visual $(OUT)/sunrise.afx $(OUT)/sunrise.afv
	printf '%s\n' $(SWAP_MS) > $(OUT)/sunrise.swp
	@mkdir -p $(B)/include
	@set -e; set -- $$($(AUTHOR) --summary $(OUT)/sunrise.afb $(OUT)/sunrise.afx); { \
		printf '%s\n' 'static const struct song { const char *title, *file, *bank, *dsp; bool wraps; uint32_t bytes, sample_bytes, stream_bytes, setup_bytes, padding_bytes, command_baseline_bytes, note_count; uint16_t sample_count, setup_count, tempo; uint8_t channel_count; } songs[] = {'; \
		printf '{"Strauss - Also sprach Zarathustra: Sunrise","sunrise.afx","sunrise.afb","hall",false,%s,%s,%s,%s,0,0,%s,%s,%s,256,%s},\n' $$1 $$2 $$3 $$4 $$5 $$6 $$6 $$7; \
		printf '%s\n' '};'; } > $(B)/include/songs.h
	touch $@

$(B)/include/songs.h: $(OUT)/.built

$(DISC_STAMP): $(OUT)/.built
	@mkdir -p $(DISC)
	cp $(ASSETS) $(DISC)/
	touch $@

$(FIRMWARE): ../../firmware/aicaflow.drv
	@mkdir -p $(@D)
	cp $< $@

$(ENJ_BUILDDIR)/code/main.o: $(B)/include/songs.h ../player_framework/music_player.c tests/autoplay.h code/hall.h ../../firmware/aicaflow.drv
$(ENJ_BINDIR)/$(ENJ_BASENAME).elf: $(DISC_STAMP) $(FIRMWARE) ../../driver/sh4/libaicaflow_host.a
$(ENJ_BINDIR)/$(ENJ_BASENAME).cdi: $(ENJ_BINDIR)/$(ENJ_BASENAME).elf $(DISC_STAMP) $(FIRMWARE)

../../driver/sh4/libaicaflow_host.a:
	$(MAKE) -C $(@D)

../../driver/build/afx_validate:
	$(MAKE) -C ../../driver smoke

# The flow validates, and the song fits: core bank plus the larger of A and B,
# with the hall's 32K-word delay ring, inside the AICA arena.
check: $(OUT)/.built ../../driver/build/afx_validate
	../../driver/build/afx_validate $(OUT)/sunrise.afx
	@set -e; core=$$(wc -c < $(OUT)/sunrise.afb); a=$$(wc -c < $(OUT)/sunrise.a.afb); b=$$(wc -c < $(OUT)/sunrise.b.afb); \
		peak=$$((core + (a > b ? a : b))); \
		printf 'core %s + A %s / B %s bytes: peak %s bytes\n' $$core $$a $$b $$peak; \
		test $$peak -le 1980000 || { echo "sunrise: banks do not fit" >&2; exit 1; }
