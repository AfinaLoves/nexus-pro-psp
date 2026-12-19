#ifndef NEXUS_NIGHT_RIDER_H
#define NEXUS_NIGHT_RIDER_H

#include <stdint.h>

/* NIGHT RIDER mode (VOL10 sec 2.4 LED):
 *  - kills blinding MS (LED 0) and WLAN (LED 1) indicators via
 *    sceSysconCtrlLED (NID 0x18BFBE65, resolved dynamically through
 *    sctrlHENFindFunction - safe fallback if NID absent, e.g. PPSSPP).
 *  - UI layer combines it with warm GE filter + lowered brightness.
 *
 * All functions are cheap and safe to call from the worker thread.
 * sceSysconCtrlLED is a kernel driver call -> wrapped in pspSdkSetK1(0).
 */

void night_rider_init(void);
void night_rider_set(int on);          /* 1 = LEDs OFF, 0 = restore */
int  night_rider_is_active(void);
int  night_rider_led_available(void);  /* 1 if sceSysconCtrlLED resolved */

#endif /* NEXUS_NIGHT_RIDER_H */