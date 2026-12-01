#pragma once

#include "APMF_API.h"

#include <cstddef>
#include <cstdint>

// The ch.8b carrier row (ABI v50, kCastFlag_CarrierRow): the pure decisions. PURE LOGIC, no engine include
// (tools/carrier/carrier_test.cpp). Each function is the ONE reader of its fact:
//   to change which row carries          -> CarrierRowFor
//   to admit a carrier past one more engine reason -> Decide
//   to refuse one more flag pair at the call       -> RefuseFlags
//   the capacity gate's verdict (castclassify::CapacityRefuses supplies the engine numbers) -> CapacityVerdict
namespace apmf::carrier {

    // The two Script rows of the classify table (core/CastClassify.cpp kExpectedRows): {Script, other, hostile} and
    // {Script, self, beneficial}. One row per SPELL: hostile when any effect is hostile, so a mixed spell never ends
    // on two Script rows.
    inline constexpr std::size_t kScriptHostileRow    = 9;
    inline constexpr std::size_t kScriptBeneficialRow = 22;
    constexpr std::size_t CarrierRowFor(bool a_anyHostile) { return a_anyHostile ? kScriptHostileRow : kScriptBeneficialRow; }

    // The call-time refusal of a RequestCast with kCastFlag_CarrierRow, by flag pair (nullptr = the flags are fine).
    // "Not armed" is decided by the caller (castclassify::CarrierArmed), not here.
    constexpr const char* RefuseFlags(std::uint32_t a_flags) {
        if ((a_flags & APMF_API::kCastFlag_CarrierRow) == 0) return nullptr;
        if (a_flags & APMF_API::kCastFlag_DenyHandOnly) return "kCastFlag_CarrierRow with kCastFlag_DenyHandOnly: a deny-only claim drives nothing";
        if (a_flags & APMF_API::kCastFlag_CorpseTarget)
            return "kCastFlag_CarrierRow with kCastFlag_CorpseTarget: the corpse seat is the Reanimate caster's";
        if (a_flags & APMF_API::kCastFlag_StopPctMask)
            return "kCastFlag_CarrierRow with a stop percent: it is read by the Restore caster only, a Script caster reads none";
        if (a_flags & APMF_API::kCastFlag_DualCast)
            return "kCastFlag_CarrierRow with kCastFlag_DualCast: not served together in ABI 50";
        if (a_flags & APMF_API::kCastFlag_FromPackage)
            return "kCastFlag_CarrierRow with kCastFlag_FromPackage: the spell must be named at the call";
        return nullptr;
    }

    // The Script item's 0x0F admission for a carrier claim (core/EquipGate.cpp): which of the engine's own reasons
    // keeps its NO. Kept: fleeing, already applied on the CLAIM's target, afford. Overridden: the shared Script timer,
    // "applies to the target" and "already applied" asked of the foe (carrier-probes-re.md section 3).
    enum class Keep : std::uint8_t { kAdmit, kFleeing, kApplied, kBroke };
    constexpr Keep Decide(bool a_fleeing, bool a_onTarget, bool a_broke) {
        if (a_fleeing) return Keep::kFleeing;
        if (a_onTarget) return Keep::kApplied;
        if (a_broke) return Keep::kBroke;
        return Keep::kAdmit;
    }

    // The engine's magicka capacity gate at combat item creation (AE 0x8132A0 at 0x81337B, SE 0x778E80, 1.7.104
    // 0x828180; carrier-probes-re.md 4a / 6.2): no item when the cost AV is Magicka, cost > 0 and the PERMANENT
    // Magicka is below the cost. cost = MagicItem::CalculateCost(spell, actor), times the kept row's minimum cast time
    // GMST for a Concentration spell. An unknown factor is never judged.
    enum class Capacity : std::uint8_t { kNotAsked, kPasses, kRefuses, kNotJudged };
    constexpr Capacity CapacityVerdict(bool a_magickaCost, float a_cost, float a_permanent, bool a_concentration,
                                       bool a_factorKnown, float a_factor) {
        if (!a_magickaCost) return Capacity::kNotAsked;   // charge AVs skip the gate
        if (a_concentration && !a_factorKnown) return a_cost > 0.0f ? Capacity::kNotJudged : Capacity::kNotAsked;
        const float cost = a_concentration ? a_cost * a_factor : a_cost;
        if (!(cost > 0.0f)) return Capacity::kNotAsked;
        return a_permanent < cost ? Capacity::kRefuses : Capacity::kPasses;
    }
    constexpr float CapacityCost(float a_cost, bool a_concentration, float a_factor) {
        return a_concentration ? a_cost * a_factor : a_cost;
    }

    // Explained-zero (castclassify::ExplainZero, review F1 on 6433cd5): which row terms one captured entry of a
    // score call contributes. A normal entry counts the engine's own primary / secondary keys plus any row Harbinger
    // served. A carrier copy's entry (seat 0's carrier branch) skipped the chain, so the engine computed ONE row for
    // it, the served Script row: its native keys never entered the score and are not evaluated.
    struct ZeroTerms {
        bool nativeKeys;   // evaluate the effect's native primary / secondary key rows
        bool served;       // evaluate the served row
    };
    constexpr ZeroTerms ZeroTermsFor(bool a_carrierEntry, int a_served) {
        return { !a_carrierEntry, a_served >= 0 };
    }

}
