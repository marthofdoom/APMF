#pragma once

#include "APMF_API.h"

#include <cstddef>
#include <cstdint>

// ============================================================================
// ch.8b CHARGE GUARD: the shape table and the pure part of the predicate (bound-bow plan 2.3-2.4,
// 2026-12-15). PURE LOGIC, no engine include, so tools/charge_guard/charge_guard_test.cpp runs exactly
// this code. core/CastSeats.cpp (ChargeGuardHolds) owns the engine reads: the live driving claims, the
// spell facts (core/EquipGate.cpp SpellShapeOf, cached) and whether a hand is casting the driven form.
//
// While a hand charges the driven form of a LIVE, DRIVING ch.8b claim whose spell is in a GUARDED shape,
// the actor's own melee attack leaves fail at entry (core/ActionGate.cpp). A concentration claim or spell
// is never guarded: a channel is open-ended, and the guard would hold every swing for its whole length.
//
// THE TABLE (principle 12: one named table; a new shape is one row and one case below). marth 2026-12-15
// (plan Q2 = A): bound-weapon and both-hands spells only, widened later on field evidence (the
// INTERRUPT-ATTRIB lines count attack-attributed interrupts on the other shapes).
// ============================================================================
namespace apmf::chargeguard {

    enum class Shape : std::uint8_t {
        kBoundProduct,       // the spell conjures a weapon (a Bound Weapon effect with an associated form)
        kBothHands,          // the claim carries kCastFlag_DualCast, or the spell's slot is one item for both hands
        kAnyFireAndForget,   // every other driving fire-and-forget claim
    };

    struct ShapeRow {
        const char* name;
        Shape       shape;
        bool        on;
    };

    inline constexpr ShapeRow kChargeGuardShapes[] = {
        { "BoundProduct", Shape::kBoundProduct, true },
        { "BothHands", Shape::kBothHands, true },
        { "AnyFireAndForget", Shape::kAnyFireAndForget, false },   // plan Q2: OFF until field evidence
    };

    // The facts of one claim: its flags and its spell's cached facts.
    struct Facts {
        std::uint32_t claimFlags         = 0;       // APMF_API::kCastFlag_*
        bool          spellKnown         = false;   // the spell facts were read (false: never guard)
        bool          weaponProduct      = false;
        bool          bothHandsSlot      = false;
        bool          concentrationSpell = false;
    };

    // The first ON row the claim matches (its name), or nullptr when the claim is not guarded.
    constexpr const char* GuardedShape(const Facts& a_f, const ShapeRow* a_rows = kChargeGuardShapes,
                                       std::size_t a_n = sizeof(kChargeGuardShapes) / sizeof(kChargeGuardShapes[0])) {
        if (!a_f.spellKnown) return nullptr;
        if ((a_f.claimFlags & APMF_API::kCastFlag_Concentration) != 0 || a_f.concentrationSpell) return nullptr;
        if ((a_f.claimFlags & APMF_API::kCastFlag_DenyHandOnly) != 0) return nullptr;   // drives nothing
        for (std::size_t i = 0; i < a_n; ++i) {
            const auto& r = a_rows[i];
            if (!r.on) continue;
            switch (r.shape) {
            case Shape::kBoundProduct:
                if (a_f.weaponProduct) return r.name;
                break;
            case Shape::kBothHands:
                if ((a_f.claimFlags & APMF_API::kCastFlag_DualCast) != 0 || a_f.bothHandsSlot) return r.name;
                break;
            case Shape::kAnyFireAndForget:
                return r.name;   // concentration was excluded above
            }
        }
        return nullptr;
    }

}  // namespace apmf::chargeguard
