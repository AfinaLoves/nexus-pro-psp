#include "oc_math.h"

static void oc_zero_pll_spec(OcPllSpec *spec, int psp_model) {
    spec->table_id   = OC_PLL_TABLE_NONE;
    spec->psp_model  = psp_model;
    spec->base_khz   = 0U;
    spec->active_msb = 0U;
    spec->active_den = 0U;
    spec->stock_num  = 0U;
    spec->step_khz   = 0U;
}

static int oc_out_select_ratio(uint32_t out_sel, uint32_t *out_num, uint32_t *out_den) {
    switch (out_sel) {
        case 0U:  *out_num = 1U; *out_den = 9U;  return 1;
        case 1U:  *out_num = 4U; *out_den = 9U;  return 1;
        case 2U:  *out_num = 4U; *out_den = 7U;  return 1;
        case 3U:  *out_num = 2U; *out_den = 3U;  return 1;
        case 4U:  *out_num = 4U; *out_den = 5U;  return 1;
        case 5U:  *out_num = 1U; *out_den = 1U;  return 1;
        case 8U:  *out_num = 1U; *out_den = 18U; return 1;
        case 9U:  *out_num = 2U; *out_den = 9U;  return 1;
        case 10U: *out_num = 2U; *out_den = 7U;  return 1;
        case 11U: *out_num = 1U; *out_den = 3U;  return 1;
        case 12U: *out_num = 2U; *out_den = 5U;  return 1;
        case 13U: *out_num = 1U; *out_den = 2U;  return 1;
        default:  return 0;
    }
}

OcStatus oc_detect_pll_spec(int psp_model, uint32_t boot_reg_fc, OcPllSpec *out_spec) {
    OcPllTableId table_id;
    uint32_t base_khz;
    uint16_t default_msb;
    uint8_t default_den;
    uint8_t stock_num;
    uint16_t reg_msb;
    uint8_t reg_den;

    if (!out_spec) {
        return OC_ERR_NULL_PTR;
    }

    switch (psp_model) {
        case OC_PSP_1000:
        case OC_PSP_2000:
        case OC_PSP_3000:
        case OC_PSP_GO:
            table_id    = OC_PLL_TABLE_1;
            base_khz    = 37000U;
            default_msb = 0x0124U;
            default_den = 20U;
            stock_num   = 180U;
            break;

        case OC_PSP_4000:
        case OC_PSP_7000:
        case OC_PSP_9000:
            table_id    = OC_PLL_TABLE_2;
            base_khz    = 12000U;
            default_msb = 0x0122U;
            default_den = 2U;
            stock_num   = 55U;
            break;

        case OC_PSP_11000:
        default:
            oc_zero_pll_spec(out_spec, psp_model);
            return OC_ERR_UNSUPPORTED_HW;
    }

    reg_msb = (uint16_t)((boot_reg_fc >> 16) & 0xFFFFU);
    reg_den = (uint8_t)(boot_reg_fc & 0xFFU);

    if (reg_den == 0U) {
        /* Cold boot on 04g/07g/09g can report 0x01221100 (den=0 with non-zero msb). */
        if (table_id == OC_PLL_TABLE_2 && boot_reg_fc == 0x01221100U) {
            out_spec->table_id   = table_id;
            out_spec->psp_model  = psp_model;
            out_spec->base_khz   = base_khz;
            out_spec->active_msb = reg_msb;
            out_spec->active_den = default_den;
            out_spec->stock_num  = stock_num;
            out_spec->step_khz   = base_khz / (uint32_t)default_den;
            return OC_OK;
        }
        oc_zero_pll_spec(out_spec, psp_model);
        return OC_ERR_UNSUPPORTED_HW;
    }

    out_spec->table_id   = table_id;
    out_spec->psp_model  = psp_model;
    out_spec->base_khz   = base_khz;
    out_spec->active_msb = (reg_msb != 0U) ? reg_msb : default_msb;
    out_spec->active_den = reg_den;
    out_spec->stock_num  = stock_num;
    out_spec->step_khz   = base_khz / (uint32_t)reg_den;

    return OC_OK;
}

OcStatus oc_solve_pll_ceil(const OcPllSpec *spec, uint32_t min_pll_khz,
                           uint32_t max_pll_khz, OcPllTarget *out_target) {
    uint64_t rhs;
    uint64_t num_u64;
    uint64_t max_num_u64;
    uint64_t pll_khz_u64;
    uint32_t num;
    uint32_t max_num;
    uint32_t pll_khz;

    if (!spec || !out_target) {
        return OC_ERR_NULL_PTR;
    }
    if ((spec->table_id != OC_PLL_TABLE_1 && spec->table_id != OC_PLL_TABLE_2) ||
        spec->base_khz == 0U || spec->active_den == 0U || min_pll_khz == 0U ||
        max_pll_khz == 0U) {
        return OC_ERR_INVALID_ARG;
    }
    if (min_pll_khz > max_pll_khz) {
        return OC_ERR_OUT_OF_RANGE;
    }

    max_num_u64 = ((uint64_t)max_pll_khz * (uint64_t)spec->active_den) /
                  (uint64_t)spec->base_khz;
    if (max_num_u64 > 255ULL) {
        max_num_u64 = 255ULL;
    }
    max_num = (uint32_t)max_num_u64;
    if (max_num == 0U) {
        return OC_ERR_OUT_OF_RANGE;
    }

    rhs = (uint64_t)min_pll_khz * (uint64_t)spec->active_den;
    num_u64 = (rhs + (uint64_t)spec->base_khz - 1ULL) / (uint64_t)spec->base_khz;
    if (num_u64 == 0ULL) {
        num_u64 = 1ULL;
    }
    if (num_u64 > (uint64_t)max_num) {
        return OC_ERR_OUT_OF_RANGE;
    }

    num = (uint32_t)num_u64;
    pll_khz_u64 = ((uint64_t)spec->base_khz * (uint64_t)num) /
                  (uint64_t)spec->active_den;
    if (pll_khz_u64 < (uint64_t)min_pll_khz || pll_khz_u64 > (uint64_t)max_pll_khz) {
        return OC_ERR_OUT_OF_RANGE;
    }
    pll_khz = (uint32_t)pll_khz_u64;

    out_target->pll_num      = (uint8_t)num;
    out_target->pll_den      = spec->active_den;
    out_target->out_select   = (uint8_t)OC_PLL_OUTSEL_333;
    out_target->pll_khz      = pll_khz;
    out_target->reg_bc1000fc = ((uint32_t)spec->active_msb << 16) |
                               ((uint32_t)num << 8) |
                               (uint32_t)spec->active_den;
    out_target->reg_bc100068 = OC_PLL_STROBE_BUSY | OC_PLL_OUTSEL_333;

    return OC_OK;
}

size_t oc_build_pll_ramp(const OcPllSpec *spec, uint8_t cur_num, uint8_t target_num,
                         uint32_t *out_reg_fc_steps, size_t max_steps) {
    size_t total_steps;
    size_t limit;
    size_t i;

    if (!spec || !out_reg_fc_steps || max_steps == 0U) {
        return 0U;
    }
    if ((spec->table_id != OC_PLL_TABLE_1 && spec->table_id != OC_PLL_TABLE_2) ||
        spec->active_den == 0U) {
        return 0U;
    }
    if (cur_num == target_num) {
        return 0U;
    }

    total_steps = (cur_num < target_num)
        ? (size_t)(target_num - cur_num)
        : (size_t)(cur_num - target_num);
    limit = (total_steps < max_steps) ? total_steps : max_steps;

    for (i = 0U; i < limit; i++) {
        uint8_t n = (cur_num < target_num)
            ? (uint8_t)(cur_num + 1U + (uint8_t)i)
            : (uint8_t)(cur_num - 1U - (uint8_t)i);

        out_reg_fc_steps[i] = ((uint32_t)spec->active_msb << 16) |
                              ((uint32_t)n << 8) |
                              (uint32_t)spec->active_den;
    }

    return limit;
}

OcStatus oc_solve_gears(uint32_t pll_khz, uint32_t target_cpu_khz,
                        uint32_t target_bus_khz, OcGearSolution *out_gears) {
    uint32_t cpu_num;
    uint32_t bus_num;
    uint32_t actual_cpu_khz;
    uint32_t actual_bus_khz;

    if (!out_gears) {
        return OC_ERR_NULL_PTR;
    }
    if (pll_khz == 0U || target_cpu_khz == 0U || target_bus_khz == 0U) {
        return OC_ERR_INVALID_ARG;
    }
    if (target_cpu_khz > pll_khz || ((uint64_t)target_bus_khz * 2ULL) > (uint64_t)pll_khz) {
        return OC_ERR_OUT_OF_RANGE;
    }

    cpu_num = (uint32_t)(((uint64_t)target_cpu_khz * (uint64_t)OC_GEAR_MAX) / (uint64_t)pll_khz);
    bus_num = (uint32_t)(((uint64_t)target_bus_khz * 2ULL * (uint64_t)OC_GEAR_MAX) / (uint64_t)pll_khz);

    if (cpu_num == 0U || bus_num == 0U) {
        return OC_ERR_OUT_OF_RANGE;
    }
    if (cpu_num > OC_GEAR_MAX) {
        cpu_num = OC_GEAR_MAX;
    }
    if (bus_num > OC_GEAR_MAX) {
        bus_num = OC_GEAR_MAX;
    }

    actual_cpu_khz = (uint32_t)(((uint64_t)pll_khz * (uint64_t)cpu_num) / (uint64_t)OC_GEAR_MAX);
    actual_bus_khz = (uint32_t)(((uint64_t)pll_khz * (uint64_t)bus_num) / (2ULL * (uint64_t)OC_GEAR_MAX));

    out_gears->cpu_num              = (uint16_t)cpu_num;
    out_gears->cpu_den              = (uint16_t)OC_GEAR_MAX;
    out_gears->bus_num              = (uint16_t)bus_num;
    out_gears->bus_den              = (uint16_t)OC_GEAR_MAX;
    out_gears->reg_cpu_gear         = (cpu_num << 16) | OC_GEAR_MAX;
    out_gears->reg_bus_gear         = (bus_num << 16) | OC_GEAR_MAX;
    out_gears->actual_cpu_khz       = actual_cpu_khz;
    out_gears->actual_bus_khz       = actual_bus_khz;
    out_gears->edram_refresh_param1 = oc_calc_edram_refresh_param1(actual_bus_khz);

    return OC_OK;
}

uint32_t oc_calc_edram_refresh_param1(uint32_t bus_khz) {
    uint64_t scaled;
    uint32_t param1;

    scaled = (uint64_t)bus_khz * 8ULL;
    if (scaled <= 75ULL) {
        return 1U;
    }

    param1 = (uint32_t)((scaled - 75ULL) / 1024ULL);
    return (param1 > 0U) ? param1 : 1U;
}

OcStatus oc_decode_live_clocks(const OcPllSpec *spec, uint32_t reg_fc, uint32_t reg_68,
                               uint32_t reg_cpu_gear, uint32_t reg_bus_gear,
                               OcLiveClocks *out_live) {
    uint32_t num;
    uint32_t den;
    uint32_t vco_khz;
    uint32_t out_num = 1U;
    uint32_t out_den = 1U;
    uint32_t pll_khz;
    uint32_t cpu_num;
    uint32_t cpu_den;
    uint32_t bus_num;
    uint32_t bus_den;

    if (!spec || !out_live) {
        return OC_ERR_NULL_PTR;
    }
    if ((spec->table_id != OC_PLL_TABLE_1 && spec->table_id != OC_PLL_TABLE_2) ||
        spec->base_khz == 0U || spec->active_den == 0U) {
        return OC_ERR_INVALID_ARG;
    }

    num = (reg_fc >> 8) & 0xFFU;
    den = reg_fc & 0xFFU;

    if (den == 0U) {
        if (spec->table_id == OC_PLL_TABLE_2 && reg_fc == 0x01221100U) {
            vco_khz = OC_STOCK_CPU_KHZ;
        } else {
            return OC_ERR_INVALID_ARG;
        }
    } else {
        vco_khz = (uint32_t)(((uint64_t)spec->base_khz * (uint64_t)num) / (uint64_t)den);
    }

    if (!oc_out_select_ratio(reg_68 & 0x0FU, &out_num, &out_den)) {
        return OC_ERR_INVALID_ARG;
    }

    pll_khz = (uint32_t)(((uint64_t)vco_khz * (uint64_t)out_num) / (uint64_t)out_den);

    cpu_num = (reg_cpu_gear >> 16) & 0x1FFU;
    cpu_den = reg_cpu_gear & 0x1FFU;
    bus_num = (reg_bus_gear >> 16) & 0x1FFU;
    bus_den = reg_bus_gear & 0x1FFU;

    if (cpu_num == 0U || cpu_den == 0U || bus_num == 0U || bus_den == 0U) {
        return OC_ERR_INVALID_ARG;
    }

    out_live->pll_khz = pll_khz;
    out_live->cpu_khz = (uint32_t)(((uint64_t)pll_khz * (uint64_t)cpu_num) / (uint64_t)cpu_den);
    out_live->bus_khz = (uint32_t)(((uint64_t)pll_khz * (uint64_t)bus_num) / (2ULL * (uint64_t)bus_den));
    uint32_t stock_pll_khz = (spec->active_den != 0U)
        ? (uint32_t)(((uint64_t)spec->base_khz * (uint64_t)spec->stock_num) / (uint64_t)spec->active_den)
        : OC_STOCK_CPU_KHZ;
    out_live->is_pll_overclocked = (pll_khz > stock_pll_khz) ? 1 : 0;

    return OC_OK;
}

int oc_verify_measured_clock(uint32_t ref_khz, uint32_t expected_khz,
                             uint32_t t_ref_us, uint32_t t_oc_us,
                             uint32_t max_err_permille, uint32_t *out_measured_khz) {
    uint32_t measured_khz;
    uint32_t diff;

    if (ref_khz == 0U || expected_khz == 0U || t_ref_us == 0U || t_oc_us == 0U) {
        if (out_measured_khz) {
            *out_measured_khz = 0U;
        }
        return 0;
    }

    measured_khz = (uint32_t)(((uint64_t)ref_khz * (uint64_t)t_ref_us + ((uint64_t)t_oc_us / 2ULL)) /
                              (uint64_t)t_oc_us);
    if (out_measured_khz) {
        *out_measured_khz = measured_khz;
    }

    diff = (measured_khz >= expected_khz)
        ? (measured_khz - expected_khz)
        : (expected_khz - measured_khz);

    return (((uint64_t)diff * 1000ULL) <= ((uint64_t)expected_khz * (uint64_t)max_err_permille)) ? 1 : 0;
}

int oc_verify_relative_jitter(uint32_t baseline_jitter_us, uint32_t measured_jitter_us,
                              uint32_t mult_num, uint32_t mult_den, uint32_t floor_margin_us) {
    uint64_t allowed_us;

    if (mult_den == 0U) {
        return 0;
    }

    allowed_us = (((uint64_t)baseline_jitter_us * (uint64_t)mult_num) / (uint64_t)mult_den) +
                 (uint64_t)floor_margin_us;

    return ((uint64_t)measured_jitter_us <= allowed_us) ? 1 : 0;
}

uint8_t oc_next_pll_num(uint8_t current, uint8_t target, uint8_t stock, uint64_t mask) {
    if (current == target) return current;
    int direction = current < target ? 1 : -1;
    do {
        current = (uint8_t)(current + direction);
    } while (current != target && current != stock && current >= 55 && current <= 92 &&
             (mask & (1ULL << (current - 55))));
    return current;
}
