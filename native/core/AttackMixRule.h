#pragma once

#include <cmath>
#include <cstdint>

// ============================================================================
// ch.18 PROSPECTIVE SHARE RULE (APMF_API kAtkMix_Prospective, 2026-12-15).
//
// PURE LOGIC, std only, no lock and no engine type. BYTE-SHARED: MFO's sim copies this file
// byte for byte (tools/iaus_sim/AttackMixRule.h, md5 equal on both sides), so the game and the
// sim decide with the same code. tools/attack_mix/attack_mix_test.cpp is the host test and its
// vector table is the one MFO's sim check copies verbatim.
//
// THE RULE. Of any `window` consecutive Power-or-Normal starts, at most PowerBudget are Power and
// at most NormalBudget are Normal. It is checked BEFORE a start (prospective) against the last
// min(fill, window - 1) recorded starts, from the FIRST recorded start: a partial (or empty)
// window is checked the same way as a full one, and an empty window is the most permissive state.
//   powerBud = floor(powerShareMax * W + 1e-6)          (when the ceiling is declared)
//   normBud  = W - ceil(powerShareMin * W - 1e-6)       (when the floor is declared)
//   deny Power  if power(recent)  + 1 > powerBud
//   deny Normal if normal(recent) + 1 > normBud
// A share is DECLARED only above 0 (APMF_AttackMix: 0 or negative = undeclared). The epsilon
// absorbs the float error of the declared share (at most 32 x 2^-25 < 1e-6 for W <= 32), so
// 0.15 x 20 is a budget of 3, not 2. The caller clamps W to [4, 32] (the declaration's rule).
// BUDGETS COVER W (review F5 of 91c0e792): with both shares declared, powerBud + normBud >= W must
// hold, or a recent run can deny BOTH classes on every roll (e.g. W 20, ceiling 0.22 -> 4, floor 0.21
// -> 15: 4 Power + 15 Normal leaves no start). The full-window rule could never do that (min <= max).
// The caller refuses such a declaration loudly (BudgetsCover false: both shares ignored, as a floor
// above the ceiling is), never masks it.
// ============================================================================
namespace apmf::attackmix {

    struct MixVerdict {
        bool denyPower  = false;
        bool denyNormal = false;
    };

    // At most this many of any `a_window` consecutive starts may be Power. -1 = no ceiling declared.
    inline int PowerBudget(std::uint32_t a_window, float a_maxShare) {
        if (!(a_maxShare > 0.0f)) return -1;
        return static_cast<int>(std::floor(static_cast<double>(a_maxShare) * a_window + 1e-6));
    }

    // At most this many of any `a_window` consecutive starts may be Normal. -1 = no floor declared.
    inline int NormalBudget(std::uint32_t a_window, float a_minShare) {
        if (!(a_minShare > 0.0f)) return -1;
        return static_cast<int>(a_window) -
               static_cast<int>(std::ceil(static_cast<double>(a_minShare) * a_window - 1e-6));
    }

    // False only when BOTH shares are declared and their budgets leave room for fewer than `a_window` starts
    // (ceil(minShare x W) > floor(maxShare x W)): the prospective rule would then deny both classes after such a run.
    inline bool BudgetsCover(std::uint32_t a_window, float a_maxShare, float a_minShare) {
        const int pb = PowerBudget(a_window, a_maxShare);
        const int nb = NormalBudget(a_window, a_minShare);
        if (pb < 0 || nb < 0) return true;
        return pb + nb >= static_cast<int>(a_window);
    }

    // `a_ringNewestFirst[i]` is 1 for a Power start, 0 for a Normal start, newest at index 0; it holds
    // at least min(a_fill, a_window - 1) entries. `a_fill` = recorded starts (any number, only the
    // newest a_window - 1 are read).
    inline MixVerdict Prospective(const std::uint8_t* a_ringNewestFirst, std::uint32_t a_fill, std::uint32_t a_window,
                                  float a_maxShare, float a_minShare) {
        MixVerdict v;
        if (a_window == 0) return v;
        const std::uint32_t n = a_fill < a_window - 1 ? a_fill : a_window - 1;
        int power = 0;
        for (std::uint32_t i = 0; i < n; ++i) power += a_ringNewestFirst[i] ? 1 : 0;
        const int normal = static_cast<int>(n) - power;
        const int pb = PowerBudget(a_window, a_maxShare);
        const int nb = NormalBudget(a_window, a_minShare);
        if (pb >= 0 && power + 1 > pb) v.denyPower = true;
        if (nb >= 0 && normal + 1 > nb) v.denyNormal = true;
        return v;
    }

}  // namespace apmf::attackmix
