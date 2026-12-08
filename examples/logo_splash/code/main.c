/* The AICAflow splash screen on its own: a plain KOS program that starts
 * AICAflow, runs the splash from driver/splash and returns. START or A skips
 * it. The program starts no PVR, so the splash starts its own in 24-bit
 * colour; a program with more to show calls pvr_init after it. */
#include <aicaflow/host.h>
#include <aicaflow/splash.h>

#include <stdalign.h>
#include <stdio.h>

alignas(32) static const unsigned char firmware[] = {
#embed "../../../firmware/aicaflow.drv"
};

int main(void) {
  /* Without AICAflow the splash still plays, silently. */
  const int init = afx_init(firmware, sizeof(firmware));
  afx_splash_options_t options = AFX_SPLASH_DEFAULTS;
  options.sound = init == AFX_OK;
  const int splash = afx_splash_run(&options);
  printf("Logo splash: done, AICAflow %d, sound %d\n", init, splash);
  if (init == AFX_OK) {
    afx_shutdown();
  }
  return 0;
}
