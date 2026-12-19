#ifndef NEXUS_OC_MATH_H
#define NEXUS_OC_MATH_H

#include <stdint.h>
#include <stddef.h>

/* Verified MMIO addresses (KSEG1 uncached) */
#define OC_REG_PLL_CTRL     0xBC100068U
#define OC_REG_PLL_MULT     0xBC1000FCU
#define OC_REG_CPU_GEAR     0xBC200000U
#define OC_REG_BUS_GEAR     0xBC200004U

/* Verified PSP hardware model IDs (uofw sysmem_kernel.h / systemctrl.h) */
#define OC_PSP_1000         0   /* 01g: Table 1 (37 MHz) */
#define OC_PSP_2000         1   /* 02g: Table 1 (37 MHz) */
#define OC_PSP_3000         2   /* 03g: TA-090v2..TA-092, Table 1 (37 MHz) */
#define OC_PSP_4000         3   /* 04g: TA-093, Table 2 (12 MHz) */
#define OC_PSP_GO           4   /* 05g: TA-091/094, Table 1 (37 MHz) */
#define OC_PSP_7000         6   /* 07g: TA-095, Table 2 (12 MHz) */
#define OC_PSP_9000         8   /* 09g: TA-095, Table 2 (12 MHz) [PRIMARY] */
#define OC_PSP_11000        10  /* 11g: TA-096/097 Street (UNSUPPORTED) */

/* Limits & gear constants */
#define OC_GEAR_MAX         511U
#define OC_PLL_OUTSEL_333   5U
#define OC_PLL_STROBE_BUSY  0x80U
#define OC_STOCK_CPU_KHZ    333000U
#define OC_STOCK_BUS_KHZ    166500U
#define OC_ECO_CPU_KHZ      222000U
#define OC_ECO_BUS_KHZ      111000U
#define OC_ARK_MAX_KHZ      483000U
#define OC_SCAN_MAX_KHZ     552000U

typedef enum {
    OC_OK = 0,
    OC_ERR_NULL_PTR       = -1,
    OC_ERR_UNSUPPORTED_HW = -2,
    OC_ERR_INVALID_ARG    = -3,
    OC_ERR_OUT_OF_RANGE   = -4,
    OC_ERR_HW_TIMEOUT = -5,
    OC_ERR_POWER_API = -6,
    OC_ERR_SUSPENDED = -7,
    OC_ERR_VERIFY = -8,
    OC_ERR_WLAN_BUSY = -9  /* WLAN infra mode active: sharp PLL jumps refused */
} OcStatus;

typedef enum {
    OC_PLL_TABLE_NONE = 0,
    OC_PLL_TABLE_1    = 1,  /* base = 37 MHz, den = 20, msb = 0x0124 */
    OC_PLL_TABLE_2    = 2   /* base = 12 MHz, den = 2,  msb = 0x0122 */
} OcPllTableId;

typedef struct {
    OcPllTableId table_id;
    int          psp_model;
    uint32_t     base_khz;       /* 37000 or 12000 */
    uint16_t     active_msb;     /* Preserved from live 0xBC1000FC if valid */
    uint8_t      active_den;     /* 20 (Table 1) or 2 (Table 2) */
    uint8_t      stock_num;      /* 180 (Table 1) or 55 (Table 2) */
    uint32_t     step_khz;       /* Exact kHz per +1 num at OutSelect=5 */
} OcPllSpec;

typedef struct {
    uint8_t  pll_num;
    uint8_t  pll_den;
    uint8_t  out_select;
    uint32_t pll_khz;
    uint32_t reg_bc1000fc;
    uint32_t reg_bc100068;
} OcPllTarget;

typedef struct {
    uint16_t cpu_num;
    uint16_t cpu_den;
    uint16_t bus_num;
    uint16_t bus_den;
    uint32_t reg_cpu_gear;
    uint32_t reg_bus_gear;
    uint32_t actual_cpu_khz;
    uint32_t actual_bus_khz;
    uint32_t edram_refresh_param1;
} OcGearSolution;

typedef struct {
    uint32_t pll_khz;
    uint32_t cpu_khz;
    uint32_t bus_khz;
    int      is_pll_overclocked;
} OcLiveClocks;

/* Detect PLL table for PSP model and validate boot 0xBC1000FC (catches Street den=0) */
OcStatus oc_detect_pll_spec(int psp_model, uint32_t boot_reg_fc, OcPllSpec *out_spec);

/* Solve PLL register for ceiling >= min_pll_khz (clamped to max_pll_khz) */
OcStatus oc_solve_pll_ceil(const OcPllSpec *spec, uint32_t min_pll_khz,
                           uint32_t max_pll_khz, OcPllTarget *out_target);

/* Build safe +/-1 numerator step sequence from cur_num to target_num */
size_t   oc_build_pll_ramp(const OcPllSpec *spec, uint8_t cur_num, uint8_t target_num,
                           uint32_t *out_reg_fc_steps, size_t max_steps);

/* Integer divider solver: floor(target * 511 / pll), CPU <= PLL, 2*BUS <= PLL */
OcStatus oc_solve_gears(uint32_t pll_khz, uint32_t target_cpu_khz,
                        uint32_t target_bus_khz, OcGearSolution *out_gears);

/* Calculate GE eDRAM refresh cycle count for BUS MHz (uofw clockFrequency.c:789) */
uint32_t oc_calc_edram_refresh_param1(uint32_t bus_khz);

/* Decode live PLL/CPU/BUS kHz from raw hardware registers (works for both ARK & Plugin OC) */
OcStatus oc_decode_live_clocks(const OcPllSpec *spec, uint32_t reg_fc, uint32_t reg_68,
                               uint32_t reg_cpu_gear, uint32_t reg_bus_gear,
                               OcLiveClocks *out_live);

/* Verify measured clock MHz = ref * T_ref / T_oc and relative jitter against 333 baseline */
int      oc_verify_measured_clock(uint32_t ref_khz, uint32_t expected_khz,
                                  uint32_t t_ref_us, uint32_t t_oc_us,
                                  uint32_t max_err_permille, uint32_t *out_measured_khz);

int      oc_verify_relative_jitter(uint32_t baseline_jitter_us, uint32_t measured_jitter_us,
                                   uint32_t mult_num, uint32_t mult_den, uint32_t floor_margin_us);

uint8_t oc_next_pll_num(uint8_t current, uint8_t target, uint8_t stock, uint64_t skip_mask);

#endif /* NEXUS_OC_MATH_H */
