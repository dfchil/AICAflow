# A plain KOS program: no enDjinn. It links the splash library and AICAflow's
# host library, both built here if they are missing or out of date.
KOS_WRAPPER ?= kos-cc
CFLAGS ?= -O2 -g -Wall -Wextra -Werror -std=gnu23
INCLUDES := -I../../driver/splash/include -I../../driver/sh4/include -I../../driver/include -I../../driver/format/include
SPLASH_LIB := ../../driver/splash/libaicaflow_splash.a
HOST_LIB := ../../driver/sh4/libaicaflow_host.a
ELF := bin/logo_splash.elf

all: $(ELF)

build/main.o: code/main.c ../../firmware/aicaflow.drv $(wildcard ../../driver/splash/include/aicaflow/*.h)
	@mkdir -p build
	$(KOS_WRAPPER) $(CFLAGS) $(INCLUDES) -c $< -o $@

# The splash library before the host library it calls.
$(ELF): build/main.o $(SPLASH_LIB) $(HOST_LIB)
	@mkdir -p bin
	$(KOS_WRAPPER) -o $@ build/main.o $(SPLASH_LIB) $(HOST_LIB) -lm

$(SPLASH_LIB): FORCE
	$(MAKE) -C ../../driver/splash
$(HOST_LIB): FORCE
	$(MAKE) -C ../../driver/sh4

clean:
	rm -rf build bin

.PHONY: all clean FORCE
FORCE:
