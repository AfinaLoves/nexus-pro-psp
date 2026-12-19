#include "oc_driver.h"

#include <pspsdk.h>
#include <pspkernel.h>
#ifdef NEXUS_HOST_SIM
/* HOST SIM: scePower stubs (no -lpsppower in showcase harness) */
int scePowerGetCpuClockFrequency(void) { return 222; }
int scePowerGetBusClockFrequency(void) { return 111; }
#else
#include <psppower.h>
#endif
#include <pspsysevent.h>
#ifdef NEXUS_HOST_SIM
/* HOST SIM: systemctrl stubs (no -lpspsystemctrl_kernel in showcase) */
#include <stdint.h>
static inline uint32_t sctrlHENFindFunction(const char *a, const char *b, uint32_t c) { (void)a;(void)b;(void)c; return 0; }
static inline int sctrlHENPatchSyscall(void *a, void *b) { (void)a;(void)b; return 0; }
static inline int sctrlHENUnpatchSyscall(void *a) { (void)a; return 0; }
#else
#include <systemctrl.h>
#endif

#define OC_HW_REG(addr)         (*(volatile uint32_t *)(uintptr_t)(addr))
#define OC_KSEG1_ADDR(ptr)      ((volatile uint32_t *)(uintptr_t)(((uintptr_t)(ptr) & 0x1FFFFFFFU) | 0xA0000000U))



#define OC_KSEG1_SCRATCH_WORDS  512U
#define OC_MIN_EDRAM_BUS_KHZ    75000U
#define OC_DCACHE_LINE_BYTES    64U
#define OC_PSP_RAM_PHYS_BASE    0x08000000U
#define OC_PSP_RAM_PHYS_END     0x0C000000U
#define OC_PSP_RAM_MAX_WORDS    ((OC_PSP_RAM_PHYS_END - OC_PSP_RAM_PHYS_BASE) / sizeof(uint32_t))

typedef int (*OcFnKernelGetModel)(void);
typedef int (*OcFnGeEdramSetRefreshParam)(int mode, int p1, int p2, int p3);
typedef int (*OcFnPowerSetClockFrequency)(int pllfreq, int cpufreq, int busfreq);
typedef int (*OcFnPowerSetSingleClock)(int freq);
typedef int (*OcFnRegisterSysEvent)(PspSysEventHandler *handler);
typedef int (*OcFnUnregisterSysEvent)(PspSysEventHandler *handler);
typedef int (*OcFnSysconCtrlTachyonVolt)(int voltage);
typedef uint32_t (*OcFnSysregGetFuseConfig)(void);
typedef int (*OcFnNetApctlGetState)(int *state, int *size);

static OcDriverStatus g_drv;
static volatile OcStatus g_last_status = OC_OK;
static SceUID g_oc_sema = -1;
static volatile int g_shutting_down = 0;
typedef struct {
    uint32_t cpu, bus, limit;
    int grid;
} OcProfile;
static OcProfile requested;
static uint32_t s_applied_cpu_gear = 0x01ff01ffu;
static uint32_t s_applied_bus_gear = 0x01ff01ffu;
static uint32_t s_applied_bus_khz  = OC_STOCK_BUS_KHZ;
static uint64_t skip_mask;
void oc_driver_set_skip_mask(uint64_t mask) {
    int irq = sceKernelCpuSuspendIntr();
    skip_mask = mask & ((1ULL << 38) - 1);
    sceKernelCpuResumeIntr(irq);
}
static uint64_t read_skip_mask(void) {
    int irq = sceKernelCpuSuspendIntr();
    uint64_t mask = skip_mask;
    sceKernelCpuResumeIntr(irq);
    return mask;
}
static volatile int protect_game_clocks;

/* WLAN guard (uOFW clockFrequency.c:476-499): while the infrastructure mode
 * is active, Sony restricts PLL changes (SDK>=2.00 returns an error, older
 * SDKs auto-downshift out_sel to 222 MHz). We never fight the WLAN driver:
 * sharp PLL jumps are logged and refused while WLAN is up. */
static volatile int g_wlan_active;

void oc_driver_notify_wlan(int active) {
    int irq = sceKernelCpuSuspendIntr();
    g_wlan_active = active ? 1 : 0;
    sceKernelCpuResumeIntr(irq);
}

static volatile int g_suspend_abort = 0;
static uint32_t s_kseg1_scratch_buf[OC_KSEG1_SCRATCH_WORDS] __attribute__((aligned(64)));

static OcFnKernelGetModel         g_fn_get_model = NULL;
static OcFnGeEdramSetRefreshParam g_fn_ge_edram_refresh = NULL;
static OcFnPowerSetClockFrequency g_fn_power_set_clocks = NULL;
static OcFnPowerSetSingleClock    g_fn_power_set_cpu = NULL;
static OcFnPowerSetSingleClock    g_fn_power_set_bus = NULL;
static OcFnRegisterSysEvent       g_fn_reg_sysevent = NULL;
static OcFnUnregisterSysEvent     g_fn_unreg_sysevent = NULL;
static OcFnSysconCtrlTachyonVolt  g_fn_syscon_tachyon_volt = NULL;
static OcFnSysregGetFuseConfig    g_fn_sysreg_fuse_cfg = NULL;
static OcFnNetApctlGetState       g_fn_net_apctl_state = NULL;

static int oc_sys_event_callback(int ev_id, char *ev_name, void *param, int *result);

static PspSysEventHandler g_sys_event_handler = {
    (int)sizeof(PspSysEventHandler),
    "NexusOcSysEvent",
    0x00FFFFFF,
    oc_sys_event_callback,
    0,
    0,
    NULL,
    { 0, 0, 0, 0, 0, 0, 0, 0, 0 }
};

static int oc_is_cfw_systemctrl_available(void) {
    if (sceKernelFindModuleByName("SystemControl") != NULL) return 1;
    if (sceKernelFindModuleByName("sceSystemControl") != NULL) return 1;
    if (sceKernelFindModuleByName("PRO_SystemControl") != NULL) return 1;
    if (sceKernelFindModuleByName("ME_SystemControl") != NULL) return 1;
    if (sceKernelFindModuleByName("ARK_SystemControl") != NULL) return 1;
    return 0;
}

static u32 oc_find_func_multi(const char *mod1, const char *mod2,
                              const char *lib1, const char *lib2,
                              const uint32_t *nids, size_t nid_count) {
    size_t i;
    u32 addr = 0;

    for (i = 0U; i < nid_count; i++) {
        uint32_t nid = nids[i];
        if (mod1 && lib1) {
            addr = sctrlHENFindFunction(mod1, lib1, nid);
            if (addr) return addr;
        }
        if (mod2 && lib1) {
            addr = sctrlHENFindFunction(mod2, lib1, nid);
            if (addr) return addr;
        }
        if (mod1 && lib2) {
            addr = sctrlHENFindFunction(mod1, lib2, nid);
            if (addr) return addr;
        }
        if (mod2 && lib2) {
            addr = sctrlHENFindFunction(mod2, lib2, nid);
            if (addr) return addr;
        }
    }
    return 0;
}

static void oc_resolve_kernel_nids(void) {
    static const uint32_t nids_get_model[] = { 0x6373995DU, 0x07C586A1U };
    static const uint32_t nids_edram_ref[] = { 0x2539D845U };
    static const uint32_t nids_pwr_set[]   = { 0x737486F2U, 0x469989ADU, 0xEBD177D6U };
    static const uint32_t nids_pwr_cpu[]   = { 0x843FBF43U };
    static const uint32_t nids_pwr_bus[]   = { 0xB8D7B3FBU };
    static const uint32_t nids_reg_ev[]    = { 0xCD9E4BB5U };
    static const uint32_t nids_unreg_ev[]  = { 0xD7D3FDCDU };

    g_fn_get_model = (OcFnKernelGetModel)(uintptr_t)oc_find_func_multi(
        "sceSystemMemoryManager", "SysMemForKernel",
        "SysMemForKernel", NULL,
        nids_get_model, sizeof(nids_get_model) / sizeof(nids_get_model[0]));

    g_fn_ge_edram_refresh = (OcFnGeEdramSetRefreshParam)(uintptr_t)oc_find_func_multi(
        "sceGE_Manager", "sceGe_driver",
        "sceGe_driver", NULL,
        nids_edram_ref, sizeof(nids_edram_ref) / sizeof(nids_edram_ref[0]));

    g_fn_power_set_clocks = (OcFnPowerSetClockFrequency)(uintptr_t)oc_find_func_multi(
        "scePower_Service", "scePower",
        "scePower", "scePower_driver",
        nids_pwr_set, sizeof(nids_pwr_set) / sizeof(nids_pwr_set[0]));

    g_fn_power_set_cpu = (OcFnPowerSetSingleClock)(uintptr_t)oc_find_func_multi(
        "scePower_Service", "scePower",
        "scePower", "scePower_driver",
        nids_pwr_cpu, sizeof(nids_pwr_cpu) / sizeof(nids_pwr_cpu[0]));

    g_fn_power_set_bus = (OcFnPowerSetSingleClock)(uintptr_t)oc_find_func_multi(
        "scePower_Service", "scePower",
        "scePower", "scePower_driver",
        nids_pwr_bus, sizeof(nids_pwr_bus) / sizeof(nids_pwr_bus[0]));

    g_fn_reg_sysevent = (OcFnRegisterSysEvent)(uintptr_t)oc_find_func_multi(
        "sceSystemMemoryManager", "sceSysEventForKernel",
        "sceSysEventForKernel", NULL,
        nids_reg_ev, sizeof(nids_reg_ev) / sizeof(nids_reg_ev[0]));

    g_fn_unreg_sysevent = (OcFnUnregisterSysEvent)(uintptr_t)oc_find_func_multi(
        "sceSystemMemoryManager", "sceSysEventForKernel",
        "sceSysEventForKernel", NULL,
        nids_unreg_ev, sizeof(nids_unreg_ev) / sizeof(nids_unreg_ev[0]));

    static const uint32_t nids_tachyon_v[] = { 0x82D9F1BBU };
    static const uint32_t nids_fuse_cfg[]  = { 0x4F46EEDEU };

    g_fn_syscon_tachyon_volt = (OcFnSysconCtrlTachyonVolt)(uintptr_t)oc_find_func_multi(
        "sceSYSCON_Driver", "sceSyscon_driver",
        "sceSyscon_driver", NULL,
        nids_tachyon_v, 1U);

    g_fn_sysreg_fuse_cfg = (OcFnSysregGetFuseConfig)(uintptr_t)oc_find_func_multi(
        "sceLowIO_Driver", "sceSysreg_driver",
        "sceSysreg_driver", NULL,
        nids_fuse_cfg, 1U);

    /* sceNetApctlGetState NID 0x5DEAC81B (pspsdk sceNetApctl.S, libNID 0x00090000) */
    static const uint32_t nids_apctl_state[] = { 0x5DEAC81BU };
    g_fn_net_apctl_state = (OcFnNetApctlGetState)(uintptr_t)oc_find_func_multi(
        "sceNetApctl_Driver", "sceNetApctl_driver",
        "sceNetApctl_driver", NULL,
        nids_apctl_state, 1U);
}

/* Poll WLAN infrastructure state (uOFW clockFrequency.c:476-499).
 * Returns 1 while infra mode is active. Zero-allocation, non-blocking. */
static int oc_wlan_is_active(void) {
    if (g_wlan_active) return 1; /* external notify (ad-hoc/game mode) wins */
    if (!g_fn_net_apctl_state) return 0;
    int state = 0, size = 0;
    if (g_fn_net_apctl_state(&state, &size) < 0) return 0;
    /* PSP_NET_APCTL_STATE_DISCONNECTED = 0; anything else = infra up */
    return state != 0;
}

static int oc_apply_vcore_locked(int vcore) {
    if (!g_fn_syscon_tachyon_volt) return -1;
    /* Hard safety clamp: stay strictly inside Sony factory Pommel range 0x100..0x700 */
    if (vcore < 0x100) vcore = 0x100;
    if (vcore > 0x700) vcore = 0x700;
    if (g_drv.vcore_current == vcore) return 0;
    int rc = g_fn_syscon_tachyon_volt(vcore);
    if (rc == 0) {
        g_drv.vcore_current = vcore;
        sceKernelDelayThread(5000);
    }
    return rc;
}

static int oc_target_vcore_for_cpu(uint32_t cpu_khz) {
    int stock_max = g_drv.vcore_stock_max > 0 ? g_drv.vcore_stock_max : 0x500;
    if (cpu_khz > 570000U) {
        /* Extreme +4 Sony Pommel bin for >570 MHz */
        return 0x100;
    }
    if (cpu_khz > 516000U) {
        /* Proven 09g Turbo Soft-Voltmod sweet spot (552/276 .. 564/282) */
        return 0x200;
    }
    if (cpu_khz <= 333000U && g_drv.eco_undervolt) {
        int eco = stock_max + 0x100;
        return eco > 0x700 ? 0x700 : eco;
    }
    return stock_max;
}

static int oc_wait_pll_ready(void) {
    int timeout = 100000;
    while ((OC_HW_REG(OC_REG_PLL_CTRL) & OC_PLL_STROBE_BUSY) && --timeout > 0) {
        __asm__ volatile("nop");
    }
    return (timeout > 0) ? 1 : 0;
}

static OcStatus oc_apply_power_stock_333(void) {
    if (g_fn_power_set_clocks)
        return g_fn_power_set_clocks(333, 333, 166) < 0 ? OC_ERR_POWER_API : OC_OK;
    if (!g_fn_power_set_cpu || !g_fn_power_set_bus ||
        g_fn_power_set_cpu(333) < 0 || g_fn_power_set_bus(166) < 0)
        return OC_ERR_POWER_API;
    return OC_OK;
}

static OcStatus oc_apply_edram_refresh(uint32_t bus) {
    if (bus < OC_MIN_EDRAM_BUS_KHZ) return OC_ERR_OUT_OF_RANGE;
    uint32_t p = oc_calc_edram_refresh_param1(bus);
    if (!g_fn_ge_edram_refresh || g_fn_ge_edram_refresh(0, p, 1, 6) < 0)
        return OC_ERR_POWER_API;
    g_drv.last_refresh_param1 = p;
    return OC_OK;
}

static int oc_lock(void) {
    SceUID sema = g_oc_sema;
    if (g_shutting_down || !g_drv.initialized || sema < 0) {
        return 0;
    }
    if (sceKernelWaitSema(sema, 1, NULL) < 0) {
        return 0;
    }
    if (g_shutting_down || !g_drv.initialized || g_oc_sema != sema) {
        if (g_oc_sema == sema) {
            sceKernelSignalSema(sema, 1);
        }
        return 0;
    }
    return 1;
}

static void oc_unlock(void) {
    SceUID sema = g_oc_sema;
    if (sema >= 0) {
        sceKernelSignalSema(sema, 1);
    }
}

static int oc_try_lock_bounded(int max_wait_ms) {
    int elapsed = 0;
    for (;;) {
        SceUID sema = g_oc_sema;
        if (g_shutting_down || !g_drv.initialized || sema < 0) {
            return 0;
        }
        if (sceKernelPollSema(sema, 1) >= 0) {
            if (g_shutting_down || !g_drv.initialized || g_oc_sema != sema) {
                if (g_oc_sema == sema) {
                    sceKernelSignalSema(sema, 1);
                }
                return 0;
            }
            return 1;
        }
        if (elapsed >= max_wait_ms) {
            return 0;
        }
        sceKernelDelayThread(1000);
        elapsed++;
    }
}

/* PRO's syscall service leaves kernel calls to the original exports intact. */
static void *power_exports[7];
static int g_power_hooks_installed = 0;
#define CLOCK_GATE3(n) static int gate##n(int pll, int cpu, int bus) { \
    return protect_game_clocks ? 0 : ((OcFnPowerSetClockFrequency)power_exports[n])(pll,cpu,bus); }
#define CLOCK_GATE1(n) static int gate##n(int freq) { \
    return protect_game_clocks ? 0 : ((OcFnPowerSetSingleClock)power_exports[n])(freq); }
CLOCK_GATE3(0)
CLOCK_GATE3(1)
CLOCK_GATE3(2)
CLOCK_GATE3(3)
CLOCK_GATE3(4)
CLOCK_GATE1(5)
CLOCK_GATE1(6)
static void *const gates[] = {gate0,gate1,gate2,gate3,gate4,gate5,gate6};

static void oc_install_power_hooks(void) {
    if (g_power_hooks_installed) return;
    static const uint32_t nids[] = {0x737486F2,0x545A7F3C,0xEBD177D6,0xA4E93389,
                                    0x469989AD,0x843FBF43,0xB8D7B3FB};
    for (unsigned i = 0; i < 7; ++i) {
        void *fn = (void *)sctrlHENFindFunction("scePower_Service","scePower",nids[i]);
        if (!fn) continue;
        unsigned j = 0;
        while (j < i && power_exports[j] != fn) ++j;
        if (j != i) continue;
        power_exports[i] = fn;
        sctrlHENPatchSyscall(fn,gates[i]);
    }
    sceKernelDcacheWritebackInvalidateAll();
    sceKernelIcacheInvalidateAll();
    g_power_hooks_installed = 1;
}
static void oc_remove_power_hooks(void) {
    protect_game_clocks = 0;
    if (!g_power_hooks_installed) return;
    for (unsigned i = 0; i < 7; ++i) {
        if (power_exports[i]) {
            sctrlHENPatchSyscall(gates[i],power_exports[i]);
            power_exports[i] = NULL;
        }
    }
    sceKernelDcacheWritebackInvalidateAll();
    sceKernelIcacheInvalidateAll();
    g_power_hooks_installed = 0;
}

static OcStatus oc_read_locked(OcLiveClocks *live) {
    uint32_t ctrl = OC_HW_REG(OC_REG_PLL_CTRL);
    if (ctrl & OC_PLL_STROBE_BUSY) return OC_ERR_HW_TIMEOUT;
    uint32_t fc = OC_HW_REG(OC_REG_PLL_MULT);
    uint32_t cpu = OC_HW_REG(OC_REG_CPU_GEAR);
    uint32_t bus = OC_HW_REG(OC_REG_BUS_GEAR);
    if (ctrl != OC_HW_REG(OC_REG_PLL_CTRL)) return OC_ERR_HW_TIMEOUT;
    return oc_decode_live_clocks(&g_drv.spec,fc,ctrl,cpu,bus,live);
}

static OcStatus oc_sync_status_from_hw_locked(void) {
    OcLiveClocks live;
    OcStatus st = oc_read_locked(&live);
    g_drv.live_valid = st == OC_OK;
    if (st == OC_OK) {
        g_drv.last_pll_khz = live.pll_khz;
        g_drv.last_cpu_khz = live.cpu_khz;
        g_drv.last_bus_khz = live.bus_khz;
        g_drv.oc_active = live.is_pll_overclocked;
    }
    return st;
}

static OcStatus write_pll(uint32_t addr, uint32_t value) {
    if (!oc_wait_pll_ready()) return OC_ERR_HW_TIMEOUT;
    OC_HW_REG(addr) = value;
    __asm__ volatile("sync" ::: "memory");
    if (!oc_wait_pll_ready()) return OC_ERR_HW_TIMEOUT;
    return OC_OK;
}

static OcStatus ramp_to(uint32_t num, int stock) {
    const OcPllSpec *spec = &g_drv.spec;
    uint32_t fc = OC_HW_REG(OC_REG_PLL_MULT);
    uint32_t current = (fc >> 8) & 255;
    uint32_t prefix = ((uint32_t)spec->active_msb << 16) | spec->active_den;
    if (stock && fc == 0x01221100U) return OC_OK;
    if ((fc & 255) && (fc & 255) != spec->active_den) return OC_ERR_VERIFY;
    do {
        if (!stock && g_suspend_abort) return OC_ERR_SUSPENDED;
        if (!(fc & 255)) current = spec->stock_num;
        else if (current == num) break;
        else current = oc_next_pll_num(current, num, spec->stock_num,
                                      spec->table_id == OC_PLL_TABLE_2 ? read_skip_mask() : 0);
        fc = prefix | (current << 8);
        OcStatus st = write_pll(OC_REG_PLL_MULT,fc);
        if (st != OC_OK) return st;
        sceKernelDelayThread(1000);
    } while (current != num);
    return OC_OK;
}

static OcStatus sync_result(OcStatus result) {
    OcStatus sync = oc_sync_status_from_hw_locked();
    return result == OC_OK ? sync : result;
}

static OcStatus select_stock(void) {
    if (!oc_wait_pll_ready()) return OC_ERR_HW_TIMEOUT;
    OcStatus st = ramp_to(g_drv.spec.stock_num,1);
    if (st != OC_OK) return st;
    st = oc_apply_power_stock_333();
    if (st != OC_OK) return st;
    if (!oc_wait_pll_ready()) return OC_ERR_HW_TIMEOUT;
    if ((OC_HW_REG(OC_REG_PLL_CTRL) & 15) != 5) return OC_ERR_POWER_API;
    return oc_sync_status_from_hw_locked();
}

static OcStatus oc_driver_restore_stock_locked(void) {
    OcStatus st = select_stock();
    if (st == OC_OK) {
        OC_HW_REG(OC_REG_CPU_GEAR) = 0x01ff01ff;
        OC_HW_REG(OC_REG_BUS_GEAR) = 0x01ff01ff;
        __asm__ volatile("sync" ::: "memory");
        st = oc_sync_status_from_hw_locked();
    }
    if (st == OC_OK && (g_drv.oc_active || g_drv.last_cpu_khz != g_drv.last_pll_khz ||
        g_drv.last_bus_khz != g_drv.last_pll_khz/2)) st = OC_ERR_VERIFY;
    if (st == OC_OK) st = oc_apply_edram_refresh(g_drv.last_bus_khz);
    if (g_drv.vcore_supported) {
        int restore_v = g_drv.vcore_stock_max > 0 ? g_drv.vcore_stock_max : 0x500;
        oc_apply_vcore_locked(restore_v);
    }
    if (st == OC_OK) {
        protect_game_clocks = 0;
        g_drv.pending_verify = 0;
        g_drv.target_cpu_khz = g_drv.last_cpu_khz;
        g_drv.target_bus_khz = g_drv.last_bus_khz;
    }
    return sync_result(st);
}

static OcStatus oc_apply_locked(OcProfile p) {
    if (!p.cpu || !p.bus || !p.limit) return OC_ERR_INVALID_ARG;
    if (p.bus < OC_MIN_EDRAM_BUS_KHZ || p.bus > p.limit/2 || p.cpu > p.limit)
        return OC_ERR_OUT_OF_RANGE;
    if (g_suspend_abort) return OC_ERR_SUSPENDED;
    OcStatus st = oc_sync_status_from_hw_locked();
    if (st != OC_OK) return st;
    /* WLAN safety: refuse sharp PLL jumps while infrastructure mode is up.
     * Stock-clock requests (downshift/restore) remain allowed. */
    if (oc_wlan_is_active() && (p.cpu > OC_STOCK_CPU_KHZ || p.bus > OC_STOCK_BUS_KHZ)) {
        return OC_ERR_WLAN_BUSY;
    }
    uint32_t min = p.cpu > 2*p.bus ? p.cpu : 2*p.bus;
    int custom = p.grid || min > OC_STOCK_CPU_KHZ;
    uint32_t fc = OC_HW_REG(OC_REG_PLL_MULT);
    uint32_t stock = (fc & 255) ? g_drv.spec.base_khz*g_drv.spec.stock_num/g_drv.spec.active_den : OC_STOCK_CPU_KHZ;
    uint32_t pll = stock;
    OcPllTarget target;
    if (custom) {
        st = oc_solve_pll_ceil(&g_drv.spec,min,p.limit,&target);
        if (st != OC_OK) return st;
        pll = target.pll_khz;
    } else if (stock > p.limit) return OC_ERR_OUT_OF_RANGE;
    uint32_t cpu = p.cpu, bus = p.bus;
    if (!custom && cpu == OC_STOCK_CPU_KHZ) cpu = stock;
    if (!custom && bus == OC_STOCK_BUS_KHZ) bus = stock/2;
    OcGearSolution gears;
    st = oc_solve_gears(pll,cpu,bus,&gears);
    if (st != OC_OK || gears.actual_bus_khz < OC_MIN_EDRAM_BUS_KHZ) return OC_ERR_OUT_OF_RANGE;
    g_drv.pending_verify = 1;
    if (!custom || !g_drv.oc_active) {
        st = select_stock();
        if (st != OC_OK) return sync_result(st);
        if (!custom && g_drv.last_pll_khz != pll) return OC_ERR_VERIFY;
    }
    if (custom) {
        oc_install_power_hooks();
    }
    protect_game_clocks = 1;
    if (g_suspend_abort) return OC_ERR_SUSPENDED;
    int decreasing = custom && pll < g_drv.last_pll_khz;
    if (decreasing) {
        st = ramp_to(target.pll_num,0);
        if (st != OC_OK) return sync_result(st);
        st = oc_sync_status_from_hw_locked();
        if (st != OC_OK) return st;
    }
    int faster_bus = gears.actual_bus_khz > g_drv.last_bus_khz;
    if (faster_bus) st = oc_apply_edram_refresh(gears.actual_bus_khz);
    if (st == OC_OK) {
        OC_HW_REG(OC_REG_CPU_GEAR) = gears.reg_cpu_gear;
        OC_HW_REG(OC_REG_BUS_GEAR) = gears.reg_bus_gear;
        __asm__ volatile("sync" ::: "memory");
        if (!faster_bus) st = oc_apply_edram_refresh(gears.actual_bus_khz);
    }
    if (st == OC_OK && g_drv.vcore_supported) {
        int want_v = oc_target_vcore_for_cpu(gears.actual_cpu_khz);
        if (want_v < g_drv.vcore_current) {
            oc_apply_vcore_locked(want_v); /* raise voltage (lower hex) BEFORE raising clock */
        }
    }
    if (st == OC_OK && custom && !decreasing) st = ramp_to(target.pll_num,0);
    if (st == OC_OK && g_drv.vcore_supported) {
        int want_v = oc_target_vcore_for_cpu(gears.actual_cpu_khz);
        if (want_v > g_drv.vcore_current) {
            oc_apply_vcore_locked(want_v); /* lower voltage (higher hex) AFTER lowering clock */
        }
    }
    st = sync_result(st);
    if (st == OC_OK && (pll != g_drv.last_pll_khz || gears.actual_cpu_khz != g_drv.last_cpu_khz ||
        gears.actual_bus_khz != g_drv.last_bus_khz)) st = OC_ERR_VERIFY;
    if (st == OC_OK) {
        g_drv.pending_verify = 0;
        requested = p;
        s_applied_cpu_gear = gears.reg_cpu_gear;
        s_applied_bus_gear = gears.reg_bus_gear;
        s_applied_bus_khz  = gears.actual_bus_khz;
        protect_game_clocks = g_drv.oc_active;
        g_drv.target_cpu_khz = p.cpu;
        g_drv.target_bus_khz = p.bus;
    }
    return st;
}

static OcStatus apply_with_rollback(OcProfile p) {
    OcStatus st = oc_apply_locked(p);
    if (st != OC_OK && st != OC_ERR_HW_TIMEOUT && st != OC_ERR_SUSPENDED && g_drv.pending_verify) {
        OcStatus rollback = oc_driver_restore_stock_locked();
        if (rollback != OC_OK) return rollback;
        requested = (OcProfile){0};
    }
    return st;
}

static int oc_sys_event_callback(int id, char *name, void *param, int *result) {
    (void)name; (void)param; (void)result;
    if (!g_drv.hw_supported || g_shutting_down) return 0;
    int waking = id == 0x101 || id == 0x00400000;
    if (!waking && id != 0x100 && id != 0x102 &&
        !(id >= 0x200 && id <= 0x210) && !(id >= 0x400 && id <= 0x402)) return 0;
    /* In pure STOCK mode (no OC active/requested), stay 100% passive across sleep/resume. */
    if (!g_drv.oc_active && !protect_game_clocks && !g_drv.pending_verify && !requested.cpu) {
        g_suspend_abort = 0;
        return 0;
    }
    if (!waking) g_suspend_abort = 1;
    if (!oc_try_lock_bounded(600)) {
        if (waking) g_suspend_abort = 0;
        return OC_ERR_HW_TIMEOUT;
    }
    u32 k1 = pspSdkSetK1(0);
    OcStatus st = oc_sync_status_from_hw_locked();
    if (waking) {
        g_suspend_abort = 0;
        ++g_drv.resume_count;
        if (st == OC_OK && requested.cpu) st = apply_with_rollback(requested);
    } else if (st == OC_OK && (g_drv.oc_active || protect_game_clocks || g_drv.pending_verify)) {
        ++g_drv.suspend_count;
        st = oc_driver_restore_stock_locked();
    }
    pspSdkSetK1(k1);
    oc_unlock();
    return st;
}

static void __attribute__((noinline)) oc_run_alu_loop(uint32_t count) {
    __asm__ volatile(
        ".set push\n"
        ".set noreorder\n"
        "move  $t0, %0\n"
        "move  $t1, $0\n"
        "move  $t2, $0\n"
        "move  $t3, $0\n"
        "move  $t4, $0\n"
        "move  $t5, $0\n"
        "move  $t6, $0\n"
        "move  $t7, $0\n"
        "move  $t8, $0\n"
        "1:\n"
        "addu  $t1, $t1, $t2\n"
        "addu  $t3, $t3, $t4\n"
        "addu  $t5, $t5, $t6\n"
        "addu  $t7, $t7, $t8\n"
        "addu  $t1, $t1, $t3\n"
        "addu  $t5, $t5, $t7\n"
        "addu  $t2, $t2, $t4\n"
        "addu  $t6, $t6, $t8\n"
        "addiu $t0, $t0, -1\n"
        "bne   $t0, $0, 1b\n"
        "nop\n"
        ".set pop\n"
        :
        : "r"(count)
        : "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7", "t8", "memory"
    );
}

OcStatus oc_driver_init(void) {
    u32 k1;
    int model;
    uint32_t boot_fc;
    OcStatus st;

    if (g_drv.initialized) {
        return g_drv.hw_supported ? OC_OK : OC_ERR_UNSUPPORTED_HW;
    }

    g_shutting_down            = 0;
    requested = (OcProfile){0};
    g_drv.live_valid = 0;
    g_drv.pending_verify = 0;
    g_suspend_abort            = 0;
    g_drv.initialized          = 1;
    g_drv.cfw_available        = 0;
    g_drv.hw_supported         = 0;
    g_drv.sys_event_registered = 0;
    g_drv.oc_active            = 0;
    g_drv.psp_model            = -1;
    g_drv.target_cpu_khz       = OC_STOCK_CPU_KHZ;
    g_drv.target_bus_khz       = OC_STOCK_BUS_KHZ;
    g_drv.last_pll_khz         = 0U;
    g_drv.last_cpu_khz         = 0U;
    g_drv.last_bus_khz         = 0U;
    g_drv.last_refresh_param1  = 0U;
    g_drv.suspend_count        = 0U;
    g_drv.resume_count         = 0U;
    g_drv.vcore_supported      = 0;
    g_drv.vcore_stock_max      = 0x500;
    g_drv.vcore_current        = 0x500;
    g_drv.eco_undervolt        = 0;
    g_drv.fuse_config          = 0U;

    /* PPSSPP / non-CFW guard: never invoke sctrlHENFindFunction, create kernel sema, or touch KSEG1 MMIO */
    if (!oc_is_cfw_systemctrl_available()) {
        return OC_ERR_UNSUPPORTED_HW;
    }
    g_drv.cfw_available = 1;

    k1 = pspSdkSetK1(0);
    oc_resolve_kernel_nids();
    if (g_fn_sysreg_fuse_cfg) {
        g_drv.fuse_config = g_fn_sysreg_fuse_cfg();
        int max_v = (int)((~g_drv.fuse_config) & 0x700U);
        if (max_v >= 0x100 && max_v <= 0x700) {
            g_drv.vcore_stock_max = max_v;
            g_drv.vcore_current   = max_v;
        }
    }
    g_drv.vcore_supported = (g_fn_syscon_tachyon_volt != NULL) ? 1 : 0;

    model = g_fn_get_model ? g_fn_get_model() : -1;
    g_drv.psp_model = model;
    if (model < 0 || model == OC_PSP_11000) {
        pspSdkSetK1(k1);
        return OC_ERR_UNSUPPORTED_HW;
    }

    boot_fc = OC_HW_REG(OC_REG_PLL_MULT);
    st = oc_detect_pll_spec(model, boot_fc, &g_drv.spec);
    if (st != OC_OK) {
        pspSdkSetK1(k1);
        return st;
    }

    g_oc_sema = sceKernelCreateSema("NexusOcSema", 0, 1, 1, NULL);
    if (g_oc_sema < 0) {
        pspSdkSetK1(k1);
        return OC_ERR_UNSUPPORTED_HW;
    }

    g_drv.hw_supported = 1;
    st = oc_sync_status_from_hw_locked();
    if (st == OC_OK && g_fn_reg_sysevent && g_fn_unreg_sysevent &&
        g_fn_reg_sysevent(&g_sys_event_handler) >= 0) {
        g_drv.sys_event_registered = 1;
        /* Keep scePower syscalls untouched in STOCK; install hooks lazily on first OC. */
    } else {
        g_drv.hw_supported = 0;
        if (st == OC_OK) st = OC_ERR_POWER_API;
        if (g_oc_sema >= 0) {
            sceKernelDeleteSema(g_oc_sema);
            g_oc_sema = -1;
        }
    }
    pspSdkSetK1(k1);
    return st;
}


void oc_driver_shutdown(void) {
    u32 k1;
    SceUID sema;
    int sema_locked = 0;

    if (!g_drv.initialized) {
        return;
    }

    g_shutting_down = 1;
    g_suspend_abort = 1;
    __asm__ volatile("sync");

    k1 = pspSdkSetK1(0);

    if (g_drv.sys_event_registered && g_fn_unreg_sysevent) {
        g_fn_unreg_sysevent(&g_sys_event_handler);
        g_drv.sys_event_registered = 0;
    }

    sema = g_oc_sema;
    if (sema >= 0) {
        SceUInt to = 500000;
        if (sceKernelWaitSema(sema, 1, &to) >= 0) {
            sema_locked = 1;
        }
    }

    if (sema_locked && g_drv.hw_supported && (requested.cpu || g_drv.oc_active || !g_drv.live_valid)) {

        (void)oc_driver_restore_stock_locked();

    }

    oc_remove_power_hooks();
    g_drv.hw_supported  = 0;
    g_drv.cfw_available = 0;
    g_drv.initialized   = 0;

    pspSdkSetK1(k1);

    if (sema >= 0) {
        int del_ret;
        g_oc_sema = -1;
        __asm__ volatile("sync");
        if (sema_locked) {
            sceKernelSignalSema(sema, 1);
        }
        del_ret = sceKernelDeleteSema(sema);
        (void)del_ret;
    }
}

int oc_driver_is_hw_supported(void) {
    return (g_drv.initialized && g_drv.hw_supported && !g_shutting_down) ? 1 : 0;
}

int oc_driver_is_oc_active(void) {
    return (g_drv.initialized && g_drv.hw_supported && !g_shutting_down && g_drv.oc_active) ? 1 : 0;
}

OcStatus oc_driver_last_status(void) {
    return g_last_status;
}

const char *oc_status_name(OcStatus st) {
    switch (st) {
        case OC_OK:                 return "OK";
        case OC_ERR_UNSUPPORTED_HW: return "UNSUP_HW";
        case OC_ERR_INVALID_ARG:    return "INV_ARG";
        case OC_ERR_OUT_OF_RANGE:   return "RANGE";
        case OC_ERR_HW_TIMEOUT:     return "TIMEOUT";
        case OC_ERR_VERIFY:         return "VERIFY";
        case OC_ERR_POWER_API:      return "POWER_API";
        case OC_ERR_SUSPENDED:      return "SUSP";
        case OC_ERR_WLAN_BUSY:      return "WLAN_BUSY";
        default:                    return "ERR";
    }
}

OcStatus oc_driver_get_status(OcDriverStatus *out_status) {
    SceUID sema;

    if (!out_status) {
        return OC_ERR_NULL_PTR;
    }

    sema = g_oc_sema;
    if (sema >= 0 && !g_shutting_down) {
        if (sceKernelWaitSema(sema, 1, NULL) < 0) {
            return OC_ERR_UNSUPPORTED_HW;
        }
        *out_status = g_drv;
        if (g_oc_sema == sema) {
            sceKernelSignalSema(sema, 1);
        }
        return OC_OK;
    }

    *out_status = g_drv;
    return OC_OK;
}

OcStatus oc_driver_read_live_clocks(OcLiveClocks *out_live) {
    u32 k1;
    OcStatus st;

    if (!out_live) {
        return OC_ERR_NULL_PTR;
    }
    if (!g_drv.initialized || !g_drv.hw_supported || g_shutting_down) {
        return OC_ERR_UNSUPPORTED_HW;
    }

    if (!oc_lock()) {
        return OC_ERR_UNSUPPORTED_HW;
    }
    if (!g_drv.hw_supported) {
        oc_unlock();
        return OC_ERR_UNSUPPORTED_HW;
    }

    k1 = pspSdkSetK1(0);
    st = oc_read_locked(out_live);
    pspSdkSetK1(k1);
    oc_unlock();
    return st;
}

static OcStatus oc_set_profile(OcProfile p) {
    if (g_suspend_abort) { g_last_status = OC_ERR_SUSPENDED; return OC_ERR_SUSPENDED; }
    if (!oc_lock()) { g_last_status = OC_ERR_UNSUPPORTED_HW; return OC_ERR_UNSUPPORTED_HW; }
    u32 k1 = pspSdkSetK1(0);
    OcStatus st = g_suspend_abort ? OC_ERR_SUSPENDED : apply_with_rollback(p);
    g_last_status = st;
    pspSdkSetK1(k1);
    oc_unlock();
    return st;
}

OcStatus oc_driver_set_grid(unsigned int num) {
    if (g_drv.psp_model != OC_PSP_9000 || num < 55 || num > 115) return OC_ERR_OUT_OF_RANGE;
    return oc_set_profile((OcProfile){num * 6000, num * 3000, num * 6000, 1});
}

OcStatus oc_driver_set_clocks(uint32_t cpu, uint32_t bus, uint32_t limit) {
    return oc_set_profile((OcProfile){cpu, bus, limit, 0});
}

OcStatus oc_driver_restore_stock(void) {
    if (!oc_lock()) { g_last_status = OC_ERR_UNSUPPORTED_HW; return OC_ERR_UNSUPPORTED_HW; }
    u32 k1 = pspSdkSetK1(0);
    OcStatus st = oc_driver_restore_stock_locked();
    if (st == OC_OK) {
        requested = (OcProfile){0};
        s_applied_cpu_gear = 0x01ff01ffu;
        s_applied_bus_gear = 0x01ff01ffu;
        s_applied_bus_khz  = OC_STOCK_BUS_KHZ;
    }
    g_last_status = st;
    pspSdkSetK1(k1);
    oc_unlock();
    return st;
}

void oc_driver_keep_clocks(void) {
    /* Strictly 100% passive in STOCK mode or when no OC profile was requested. */
    if (!g_drv.initialized || !g_drv.hw_supported || g_shutting_down ||
        g_suspend_abort || !requested.cpu || !g_drv.oc_active) {
        return;
    }
    if (!oc_try_lock_bounded(10)) return;
    u32 k1 = pspSdkSetK1(0);
    OcLiveClocks live;
    if (requested.cpu && oc_read_locked(&live) == OC_OK) {
        if (live.is_pll_overclocked) {
            /* Fast path: VSH scePower_driver lowered CPU/BUS gear (e.g. 546 -> 364 MHz)
             * while PLL stayed intact. Restore gears + EDRAM refresh in microseconds. */
            if (OC_HW_REG(OC_REG_CPU_GEAR) != s_applied_cpu_gear ||
                OC_HW_REG(OC_REG_BUS_GEAR) != s_applied_bus_gear) {
                (void)oc_apply_edram_refresh(s_applied_bus_khz);
                OC_HW_REG(OC_REG_CPU_GEAR) = s_applied_cpu_gear;
                OC_HW_REG(OC_REG_BUS_GEAR) = s_applied_bus_gear;
                __asm__ volatile("sync" ::: "memory");
                (void)oc_sync_status_from_hw_locked();
            }
        } else if (!oc_wlan_is_active()) {
            /* Full PLL was reset by VSH: gently re-apply requested profile. */
            (void)apply_with_rollback(requested);
        }
    }
    pspSdkSetK1(k1);
    oc_unlock();
}

void oc_driver_enforce_vsh_floor(void) {
    if (!g_drv.initialized || !g_drv.hw_supported || g_shutting_down || g_suspend_abort) {
        return;
    }
    int cpu = scePowerGetCpuClockFrequency();
    int bus = scePowerGetBusClockFrequency();
    if ((cpu <= 0 || cpu >= 333) && (bus <= 0 || bus >= 166)) {
        return;
    }
    if (!oc_try_lock_bounded(10)) return;
    u32 k1 = pspSdkSetK1(0);
    cpu = scePowerGetCpuClockFrequency();
    bus = scePowerGetBusClockFrequency();
    if ((cpu > 0 && cpu < 333) || (bus > 0 && bus < 166)) {
        if (oc_apply_power_stock_333() == OC_OK) {
            protect_game_clocks = 0;
            requested = (OcProfile){0};
            s_applied_cpu_gear = 0x01ff01ffu;
            s_applied_bus_gear = 0x01ff01ffu;
            s_applied_bus_khz  = OC_STOCK_BUS_KHZ;
            (void)oc_apply_edram_refresh(OC_STOCK_BUS_KHZ);
            (void)oc_sync_status_from_hw_locked();
        }
    }
    pspSdkSetK1(k1);
    oc_unlock();
}


OcStatus oc_driver_measure_cpu_khz(uint32_t iterations, uint32_t *out_cpu_khz,
                                   uint32_t *out_elapsed_us) {
    SceInt64 t0;
    SceInt64 t1;
    uint64_t dt_us;
    uint64_t total_cycles;
    uint32_t khz;

    if (!out_cpu_khz) {
        return OC_ERR_NULL_PTR;
    }
    if (iterations == 0U) {
        return OC_ERR_INVALID_ARG;
    }

    /* Warm up I-Cache before timed pass */
    oc_run_alu_loop(1000U);

    t0 = sceKernelGetSystemTimeWide();
    oc_run_alu_loop(iterations);
    t1 = sceKernelGetSystemTimeWide();

    dt_us = (t1 > t0) ? (uint64_t)(t1 - t0) : 0ULL;
    if (out_elapsed_us) {
        *out_elapsed_us = (dt_us > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : (uint32_t)dt_us;
    }

    if (dt_us == 0ULL) {
        *out_cpu_khz = 0U;
        return OC_ERR_OUT_OF_RANGE;
    }

    /* 11 MIPS cycles per iteration (8 addu + addiu + bne + delay-slot nop) */
    total_cycles = (uint64_t)iterations * 11ULL;
    khz = (uint32_t)((total_cycles * 1000ULL) / dt_us);
    *out_cpu_khz = khz;

    return OC_OK;
}

OcStatus oc_driver_test_kseg1_ram(uint32_t *buf_opt, size_t word_count,
                                  uint32_t seed, uint32_t *out_errors) {
    uint32_t *target;
    void *dcache_addr;
    unsigned int dcache_bytes;
    size_t count;
    size_t i;
    volatile uint32_t *uncached;
    uint32_t prng;
    uint32_t errors = 0U;
    u32 k1;

    if (!out_errors) {
        return OC_ERR_NULL_PTR;
    }
    *out_errors = 0U;

    if (!g_drv.initialized || !g_drv.hw_supported || g_shutting_down) {
        return OC_ERR_UNSUPPORTED_HW;
    }

    if (buf_opt != NULL) {
        uintptr_t addr = (uintptr_t)buf_opt;
        uintptr_t seg = addr & 0xE0000000U;
        uintptr_t phys = addr & 0x1FFFFFFFU;
        size_t byte_len;
        uintptr_t ram_end = g_drv.psp_model == OC_PSP_1000 ? 0x0A000000U : OC_PSP_RAM_PHYS_END;

        if (word_count == 0U || word_count > OC_PSP_RAM_MAX_WORDS) {
            return OC_ERR_INVALID_ARG;
        }
        if ((addr & (OC_DCACHE_LINE_BYTES - 1U)) != 0U) {
            return OC_ERR_INVALID_ARG;
        }
        if ((word_count & 15U) != 0U) {
            return OC_ERR_INVALID_ARG;
        }
        if (seg != 0x00000000U && seg != 0x80000000U && seg != 0xA0000000U) {
            return OC_ERR_INVALID_ARG;
        }
        if (phys < OC_PSP_RAM_PHYS_BASE || phys >= ram_end) {
            return OC_ERR_INVALID_ARG;
        }

        byte_len = word_count * sizeof(uint32_t);
        if (byte_len > (size_t)(ram_end - phys)) {
            return OC_ERR_INVALID_ARG;
        }

        target = buf_opt;
        count  = word_count;
        dcache_addr = (seg == 0xA0000000U)
            ? (void *)(uintptr_t)(phys | 0x80000000U)
            : (void *)target;
        dcache_bytes = (unsigned int)byte_len;
    } else {
        target = s_kseg1_scratch_buf;
        count  = (word_count > 0U && word_count <= OC_KSEG1_SCRATCH_WORDS)
            ? word_count
            : OC_KSEG1_SCRATCH_WORDS;
        dcache_addr  = (void *)target;
        dcache_bytes = (unsigned int)(((count * sizeof(uint32_t)) + (OC_DCACHE_LINE_BYTES - 1U)) &
                                      ~(OC_DCACHE_LINE_BYTES - 1U));
    }

    if (!oc_lock()) {
        return OC_ERR_UNSUPPORTED_HW;
    }
    if (!g_drv.hw_supported) {
        oc_unlock();
        return OC_ERR_UNSUPPORTED_HW;
    }

    k1 = pspSdkSetK1(0);

    sceKernelDcacheWritebackInvalidateRange(dcache_addr, dcache_bytes);
    uncached = OC_KSEG1_ADDR(target);

    prng = (seed != 0U) ? seed : 0xA5A55A5AU;
    for (i = 0U; i < count; i++) {
        uint32_t pat;
        prng ^= prng << 13;
        prng ^= prng >> 17;
        prng ^= prng << 5;
        pat = prng ^ (1U << (i & 31U));
        uncached[i] = pat;
    }

    __asm__ volatile("sync");

    prng = (seed != 0U) ? seed : 0xA5A55A5AU;
    for (i = 0U; i < count; i++) {
        uint32_t expected;
        prng ^= prng << 13;
        prng ^= prng >> 17;
        prng ^= prng << 5;
        expected = prng ^ (1U << (i & 31U));
        if (uncached[i] != expected) {
            errors++;
        }
    }

    pspSdkSetK1(k1);
    oc_unlock();

    *out_errors = errors;
    return OC_OK;
}


OcStatus oc_driver_set_vcore(int vcore) {
    if (!g_drv.initialized || !g_drv.hw_supported || !g_drv.vcore_supported) {
        return OC_ERR_UNSUPPORTED_HW;
    }
    if (vcore < 0x100 || vcore > 0x700) {
        return OC_ERR_OUT_OF_RANGE;
    }
    if (!oc_lock()) return OC_ERR_HW_TIMEOUT;
    u32 k1 = pspSdkSetK1(0);
    int rc = oc_apply_vcore_locked(vcore);
    pspSdkSetK1(k1);
    oc_unlock();
    return (rc == 0) ? OC_OK : OC_ERR_POWER_API;
}

void oc_driver_set_eco_undervolt(int enable) {
    g_drv.eco_undervolt = enable ? 1 : 0;
}
