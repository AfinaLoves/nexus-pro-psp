/* NIGHT RIDER - MS/WLAN LED control (VOL10 sec 2.4).
 *
 * sceSysconCtrlLED NID 0x18BFBE65 (syscon/exports.exp, uOFW):
 *   int sceSysconCtrlLED(int led, int state);  led: 0=MS, 1=WLAN
 * Resolved dynamically via sctrlHENFindFunction("sceSyscon_driver", ...).
 * If the NID is missing (PPSSPP / future firmware) we degrade gracefully:
 * the mode still works as warm-filter + dimmer, LEDs simply stay as-is.
 */
#include "night_rider.h"
#include <systemctrl.h>
#include <pspsdk.h>

#define SYSCON_CTRL_LED_NID 0x18BFBE65u

typedef int (*FnSysconCtrlLED)(int led, int state);

static FnSysconCtrlLED s_fn_led = NULL;
static int             s_tried = 0;
static int             s_active = 0;

static void nr_resolve(void) {
    if (s_tried) return;
    s_tried = 1;
    s_fn_led = (FnSysconCtrlLED)sctrlHENFindFunction(
        "sceSyscon_driver", "sceSyscon_driver", SYSCON_CTRL_LED_NID);
    if (!s_fn_led) {
        s_fn_led = (FnSysconCtrlLED)sctrlHENFindFunction(
            "sceSyscon_Service", "sceSyscon", SYSCON_CTRL_LED_NID);
    }
}

static void nr_set_leds(int on) {
    nr_resolve();
    if (!s_fn_led) return; /* graceful fallback (PPSSPP) */
    u32 k1 = pspSdkSetK1(0);
    int state = on ? 0 : 1; /* on = LEDs OFF */
    s_fn_led(0, state);     /* MS LED */
    s_fn_led(1, state);     /* WLAN LED */
    pspSdkSetK1(k1);
}

void night_rider_init(void) {
    s_active = 0;
    nr_resolve();
}

void night_rider_set(int on) {
    on = on ? 1 : 0;
    if (s_active == on) return;
    s_active = on;
    nr_set_leds(on);
}

int night_rider_is_active(void)   { return s_active; }
int night_rider_led_available(void) { nr_resolve(); return s_fn_led ? 1 : 0; }