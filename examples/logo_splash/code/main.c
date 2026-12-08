/* The AICAflow splash screen on its own: a plain KOS program that starts the
 * PVR and AICAflow, runs the splash from driver/splash and returns. START or
 * A skips it. */
#include <aicaflow/host.h>
#include <aicaflow/splash.h>

#include <dc/pvr.h>

#include <stdalign.h>
#include <stdio.h>

alignas(32) static const unsigned char firmware[] = {
#embed "../../../firmware/aicaflow.drv"
};

int main(void) {
  if (pvr_init_defaults() != 0) {
    printf("Logo splash: no PVR\n");
    return 1;
  }
  /* Without AICAflow the splash still plays, silently. */
  const int init = afx_init(firmware, sizeof(firmware));
  afx_splash_options_t options = AFX_SPLASH_DEFAULTS;
  options.sound = init == AFX_OK;
  const int splash = afx_splash_run(&options);
  printf("Logo splash: done, AICAflow %d, sound %d\n", init, splash);
  if (init == AFX_OK) {
    afx_shutdown();
  }
  pvr_shutdown();
  return 0;
}
