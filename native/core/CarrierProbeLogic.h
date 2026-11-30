#pragma once

#include <cstdint>
#include <string_view>

// [Probe] bCarrierProbe (core/CarrierProbe.cpp): the pure half. Which of the Script item's own 0x0F conditions said NO,
// the Script delay timer arithmetic, and which animation-graph tags open, extend or close a cast-start window.
// PURE LOGIC, no engine type (tools/carrier_probe/carrier_probe_test.cpp).
namespace apmf::carrierlogic {

    // The Script item's CheckShouldEquip body, in the engine's own order (1.6.1170 0x822E50, 1.5.97 0x786A90, 1.7.104
    // 0x838340, read for the double proxy plan's package P): (1) the actor is fleeing, (2) the actor's one Script delay
    // timer has not run out, (3) the item cannot be afforded, (4) the spell's effect is already on the target, (5) the
    // effect does not apply to the target (0x81E290). The probe replicates (1) to (4) from form data and its own record
    // of the timer, so a NO it cannot explain is put on (5) BY ELIMINATION and is labelled so.
    enum class ScriptNo : std::uint8_t { kNone, kFleeing, kTimer, kAfford, kApplied, kAppliesByElimination, kUnexplainedYes, kUnreplicated };

    // a_timerRuns: the engine's own timer test fails (see TimerRuns). a_engineYes is the engine's own answer. kNone = the
    // engine said YES and nothing replicated refuses; kUnexplainedYes = the engine said YES but a replicated condition
    // refuses (the replica is wrong, and the line says so).
    constexpr ScriptNo FirstScriptNo(bool a_engineYes, bool a_fleeing, bool a_timerRuns, bool a_broke, bool a_applied) {
        const ScriptNo replicated = a_fleeing ? ScriptNo::kFleeing :
                                    a_timerRuns ? ScriptNo::kTimer :
                                    a_broke ? ScriptNo::kAfford :
                                    a_applied ? ScriptNo::kApplied :
                                                ScriptNo::kNone;
        if (a_engineYes) return replicated == ScriptNo::kNone ? ScriptNo::kNone : ScriptNo::kUnexplainedYes;
        return replicated == ScriptNo::kNone ? ScriptNo::kAppliesByElimination : replicated;
    }

    constexpr const char* ScriptNoName(ScriptNo a_n) {
        switch (a_n) {
        case ScriptNo::kNone:                 return "none (YES)";
        case ScriptNo::kFleeing:              return "fleeing";
        case ScriptNo::kTimer:                return "Script delay timer still running";
        case ScriptNo::kAfford:               return "cannot afford";
        case ScriptNo::kApplied:              return "effect already on the target";
        case ScriptNo::kAppliesByElimination: return "applies-to-target test (0x81E290), BY ELIMINATION";
        case ScriptNo::kUnexplainedYes:       return "engine said YES although a replicated condition refuses (replica wrong)";
        case ScriptNo::kUnreplicated:         return "NOT EXPLAINED: the timer or the afford could not be read, so no elimination";
        }
        return "?";
    }

    // ---- the Script delay timer, in the ENGINE'S clock ----
    // The stamp and the test both use the engine's AI clock (a float of seconds the frame loop advances, 1.6.1170 0x319B05C,
    // 1.5.97 0x2F3A644, 1.7.104 0x324430C: it stops in menus and pause and follows slow time), never wall time. The Script
    // item's 0x0F passes when `clock - stamp > delay` (1.6.1170 0x822EF6: subss, comiss, single precision). A controller
    // whose blackboard has no stamp reads {0, 0}. True while the timer still RUNS (the test fails).
    constexpr bool TimerRuns(float a_stamp, float a_delay, float a_now) {
        const float elapsed = a_now - a_stamp;
        return !(elapsed > a_delay);
    }
    // Seconds left (<= 0 once it has run out), for the line only.
    constexpr float TimerLeftSec(float a_stamp, float a_delay, float a_now) { return a_delay - (a_now - a_stamp); }

    // The clock's address, read from the Script caster's own NotifyStopCast body: at fn+0x0D the engine loads it with
    // `movss xmm0, dword ptr [rip+disp32]` (F3 0F 10 05 disp32, 8 bytes; read on 1.6.1170 0x82308D, 1.5.97 0x786C3D,
    // 1.7.104 0x83857D). a_insnAddr is the instruction's address; 0 = the bytes are not that instruction (refuse).
    inline constexpr std::uint32_t kStopCastClockLoadOffset = 0x0D;
    constexpr std::uint64_t DecodeRipMovssLoad(const std::uint8_t (&a_b)[8], std::uint64_t a_insnAddr) {
        if (a_b[0] != 0xF3 || a_b[1] != 0x0F || a_b[2] != 0x10 || a_b[3] != 0x05) return 0;
        const std::uint32_t u = static_cast<std::uint32_t>(a_b[4]) | (static_cast<std::uint32_t>(a_b[5]) << 8) |
                                (static_cast<std::uint32_t>(a_b[6]) << 16) | (static_cast<std::uint32_t>(a_b[7]) << 24);
        const auto disp = static_cast<std::int64_t>(static_cast<std::int32_t>(u));
        return static_cast<std::uint64_t>(static_cast<std::int64_t>(a_insnAddr) + 8 + disp);
    }

    // The engine's afford test for a magic item (1.6.1170 0x81E170, 1.5.97 0x781DC0, 1.7.104 0x833660): a cost (item+0x40)
    // of 0 or less is always affordable, else the resource must be MORE than the cost.
    constexpr bool CannotAfford(float a_cost, float a_resource) { return a_cost > 0.0f && !(a_resource > a_cost); }

    // Which actor value pays for it (1.6.1170 0x5C6670, 1.5.97 0x556780, 1.7.104 0x5D51C0, one body on all three): by the
    // spell type, Spell (0) / LesserPower (3) / Poison (5) -> Magicka; Enchantment (6) / StaffEnchantment (12) that is not
    // constant effect -> the charge of the item's hand (source 0 = left -> LeftItemCharge, any other -> RightItemCharge);
    // anything else has no resource (the engine answers "affordable").
    enum class Resource : std::uint8_t { kNone, kMagicka, kLeftItemCharge, kRightItemCharge };
    constexpr Resource ResourceFor(std::uint32_t a_spellType, bool a_constantEffect, int a_source) {
        if (a_spellType == 0 || a_spellType == 3 || a_spellType == 5) return Resource::kMagicka;
        if (a_spellType == 6 || a_spellType == 12) {
            if (a_constantEffect) return Resource::kNone;
            return a_source == 0 ? Resource::kLeftItemCharge : Resource::kRightItemCharge;
        }
        return Resource::kNone;
    }
    constexpr const char* ResourceName(Resource a_r) {
        switch (a_r) {
        case Resource::kNone:            return "none (always affordable)";
        case Resource::kMagicka:         return "Magicka";
        case Resource::kLeftItemCharge:  return "LeftItemCharge";
        case Resource::kRightItemCharge: return "RightItemCharge";
        }
        return "?";
    }

    // ---- the item's casting source ----
    // The engine maps an item's equip slot to a casting source (1.6.1170 0x14E150, 1.5.97 0x103C90, 1.7.104 0x1536E0): the
    // LeftHand default object 0, RightHand 1, Voice 2, else the first parent's source, else 3 (instant). The magic context
    // (1.6.1170 0x89EAE0) takes the actor's MagicCaster of THAT source, and the AI's dual chance (0x89F7A0) is 0 unless the
    // context caster's source is 0 (left).
    constexpr const char* SourceName(int a_s) {
        switch (a_s) {
        case 0:  return "Left";
        case 1:  return "Right";
        case 2:  return "Other (voice)";
        case 3:  return "Instant";
        default: return "unresolved";
        }
    }
    constexpr bool DualChancePossible(int a_source) { return a_source == 0; }

    // ---- cast-start windows (P2) ----
    // 0 = left, 1 = right, -1 = neither. The graph opens a one-hand cast with BeginCastLeft / BeginCastRight.
    constexpr int BeginHand(std::string_view a_tag) {
        if (a_tag == "BeginCastLeft") return 0;
        if (a_tag == "BeginCastRight") return 1;
        return -1;
    }
    // A both-hands start: the dual-magic starts (DualMagic_SpellAimedStart, DualMagic_SpellSelfStart, ...ConcentrationStart,
    // DualMagic_WardStart) and the ritual starts (RitualSpellStart, RitualSpellAimConcentrationStart, IdleRitualSpellStart),
    // names read from the shipped behaviour graphs (magicbehavior / mt_behavior / 0_master string tables). A name that is a
    // state, not an event, never arrives, so matching it is harmless.
    constexpr bool BothStart(std::string_view a_tag) {
        if (!a_tag.ends_with("Start")) return false;
        return a_tag.starts_with("DualMagic_") || a_tag.starts_with("RitualSpell") || a_tag == "IdleRitualSpellStart";
    }
    inline constexpr int kBothHands = 2;   // a window for both hands
    // The hand a tag opens a window for: 0, 1, kBothHands, or -1.
    constexpr int StartHand(std::string_view a_tag) {
        const int h = BeginHand(a_tag);
        if (h >= 0) return h;
        return BothStart(a_tag) ? kBothHands : -1;
    }
    // Which hand a tag names by its prefix (MLh_ left, MRh_ right), -1 for an unprefixed tag.
    constexpr int TagHand(std::string_view a_tag) {
        if (a_tag.starts_with("MLh_")) return 0;
        if (a_tag.starts_with("MRh_")) return 1;
        return -1;
    }
    // True when the tag belongs in hand a_hand's window: its own prefix, or no hand prefix at all. A both-hands window
    // takes every tag.
    constexpr bool TagForHand(std::string_view a_tag, int a_hand) {
        if (a_hand == kBothHands) return true;
        const int h = TagHand(a_tag);
        return h < 0 || h == a_hand;
    }
    // The graph's start-animation choice: MLh_PreAimedOut, MRh_PreSelfConOut, MLh_PreWardLoopOut, MLh_PreChargeOut ...
    // and the ritual's RitualSpellOut / RitualSpell_PreChargeOut.
    constexpr bool IsStartChoice(std::string_view a_tag) {
        const auto body = TagHand(a_tag) >= 0 ? a_tag.substr(4) : a_tag;
        if (body.starts_with("RitualSpell") && body.ends_with("Out")) return true;
        return body.starts_with("Pre") && body.ends_with("Out");
    }
    // The window for a_hand is complete at its own fire (either hand's for a both-hands window), a stop or an interrupt.
    constexpr bool ClosesWindow(std::string_view a_tag, int a_hand) {
        if (a_tag == "CastStop" || a_tag == "InterruptCast") return true;   // not CastOKStop: its order against the fire is unread
        if (!a_tag.ends_with("SpellFire_Event")) return false;
        const int h = TagHand(a_tag);
        return a_hand == kBothHands ? h >= 0 : h == a_hand;
    }
    // A tag worth one discovery line: it names a dual or ritual road but opens no window (its name is not in the lists
    // above), so a both-hands start the graph sends under another name is still seen once.
    constexpr bool DiscoveryTag(std::string_view a_tag) {
        if (StartHand(a_tag) >= 0) return false;
        return a_tag.find("Dual") != std::string_view::npos || a_tag.find("Ritual") != std::string_view::npos;
    }

    // Log-spaced repeats of one key: the 1st, 5th, 25th, 125th ... occurrence prints.
    constexpr bool RepeatDue(std::uint32_t a_count) {
        if (a_count == 0) return false;
        std::uint32_t n = 1;
        while (n < a_count && n <= 0x0FFFFFFFu) n *= 5;
        return n == a_count;
    }

    // An equip slot with two or more parents and the all-parents flag is ONE combat item for both hands (CombatInventory
    // AddItem, 1.6.1170 0x811AC0: it splits a multi-parent slot into one item per parent only when that flag is clear;
    // BothHands has it set). EitherHand is split.
    enum class SlotShape : std::uint8_t { kSingle, kSplitPerHand, kOneItemBothHands };
    constexpr SlotShape ShapeOf(std::uint32_t a_parents, bool a_allParents) {
        if (a_parents <= 1) return SlotShape::kSingle;
        return a_allParents ? SlotShape::kOneItemBothHands : SlotShape::kSplitPerHand;
    }
}
