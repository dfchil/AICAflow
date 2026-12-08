# afx_soundtest for the Dreamcast (docs/soundtest.md). Plain KOS: source KOS's
# environ.sh first. The host side is built by make -C driver/host afx_soundtest.
#
#   make -C tools/soundtest      bin/afx_soundtest.elf

BIN := bin/afx_soundtest.elf
LIB := ../../driver/sh4/libaicaflow_host.a
CFLAGS := -std=gnu23 -O2 -Wall -Wextra -Werror \
	-I../../driver/format/include -I../../driver/include -I../../driver/sh4/include

all: $(BIN)

$(BIN): afx_soundtest.c ../../firmware/aicaflow.drv $(LIB)
	@mkdir -p $(@D)
	kos-cc $(CFLAGS) $< $(LIB) -o $@

$(LIB): FORCE
	$(MAKE) -C $(@D)

clean:
	rm -rf bin

FORCE:
.PHONY: all clean FORCE
