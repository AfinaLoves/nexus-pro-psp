#include <assert.h>
#include "oc_math.h"
int main(void) {
    OcPllSpec spec;
    OcLiveClocks live;
    OcGearSolution gears;
    OcPllTarget target;
    unsigned unity = 0x01ff01ff;
    assert(oc_detect_pll_spec(8,0x01221100,&spec)==OC_OK);
    assert(oc_decode_live_clocks(&spec,0x01221100,5,unity,unity,&live)==OC_OK);
    assert(live.pll_khz==333000 && live.bus_khz==166500);
    for (unsigned n=55; n<=92; ++n) {
        unsigned cpu=n*6000;
        assert(oc_solve_pll_ceil(&spec,cpu,cpu,&target)==OC_OK && target.pll_num==n);
        assert(oc_solve_gears(cpu,cpu,cpu/2,&gears)==OC_OK && gears.reg_cpu_gear==unity && gears.reg_bus_gear==unity);
        assert(oc_decode_live_clocks(&spec,target.reg_bc1000fc,5,unity,unity,&live)==OC_OK && live.cpu_khz==cpu && live.bus_khz==cpu/2);
        assert(oc_solve_pll_ceil(&spec,cpu,cpu-1,&target)==OC_ERR_OUT_OF_RANGE);
    }
    return 0;
}