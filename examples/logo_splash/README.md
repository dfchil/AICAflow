# Logo splash

[Documentation](../../docs/README.md)

The AICAflow splash screen on its own, from the
[splash library](../../driver/splash/README.md). This is a plain KOS program:

1. It starts AICAflow.
2. It calls `afx_splash_run`. No PVR is running yet, so the splash starts its
   own in KOS's default video mode and shuts it down again after.
3. It shuts AICAflow down and returns from `main`.

The logo turns in out of the fog to a short fanfare, A–C–A, that lands on a
chord the AICA's DSP rings. START or A skips it.

```sh
source /opt/toolchains/dc/kos/environ.sh
make -C examples/logo_splash
```

Load `examples/logo_splash/bin/logo_splash.elf` with the normal Dreamcast
loader. The Makefile builds the splash and host libraries if they are missing.
The example needs only KOS: no enDjinn, files, Python or AICAforge.
