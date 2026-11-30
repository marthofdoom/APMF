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
    enum class ScriptNo : std::uint8_t { kNone, kFleeing, kTimer, kAfford, kApplied, kAppliesByElimination, kUnexplainedYes };

    // a_timerLeftMs > 0 means the timer still runs. a_engineYes is the engine's own answer. kNone = the engine said YES
    // and nothing replicated refuses; kUnexplainedYes = the engine said YES but a replicated condition refuses (the
    // replica is wrong, and the line says so).
    constexpr ScriptNo FirstScriptNo(bool a_engineYes, bool a_fleeing, std::int64_t a_timerLeftMs, bool a_broke, bool a_applied) {
        const ScriptNo replicated = a_fleeing ? ScriptNo::kFleeing :
                                    a_timerLeftMs > 0 ? ScriptNo::kTimer :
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
        }
        return "?";
    }

    // The engine's timer test is `now - stamp > delay` (strict). Milliseconds left, <= 0 when it has run out. A stop never
    // seen (a_stopMs 0) is "not set this session": 0.
    constexpr std::int64_t TimerLeftMs(std::uint64_t a_stopMs, float a_delaySec, std::uint64_t a_nowMs) {
        if (a_stopMs == 0 || a_nowMs < a_stopMs) return 0;
        const auto delayMs = static_cast<std::int64_t>(a_delaySec * 1000.0f);
        const auto elapsed = static_cast<std::int64_t>(a_nowMs - a_stopMs);
        return delayMs - elapsed > 0 ? delayMs - elapsed : 0;
    }

    // The engine's afford test for a spell item (0x81E170, see core/EquipGate.cpp): a cost of 0 or less is always
    // affordable, else the resource must be MORE than the cost.
    constexpr bool CannotAfford(float a_cost, float a_magicka) { return a_cost > 0.0f && !(a_magicka > a_cost); }

    // ---- cast-start windows (P2) ----
    // 0 = left, 1 = right, -1 = neither. The graph opens a cast with BeginCastLeft / BeginCastRight.
    constexpr int BeginHand(std::string_view a_tag) {
        if (a_tag == "BeginCastLeft") return 0;
        if (a_tag == "BeginCastRight") return 1;
        return -1;
    }
    // Which hand a tag names by its prefix (MLh_ left, MRh_ right), -1 for an unprefixed tag.
    constexpr int TagHand(std::string_view a_tag) {
        if (a_tag.starts_with("MLh_")) return 0;
        if (a_tag.starts_with("MRh_")) return 1;
        return -1;
    }
    // True when the tag belongs in hand a_hand's window: its own prefix, or no hand prefix at all.
    constexpr bool TagForHand(std::string_view a_tag, int a_hand) {
        const int h = TagHand(a_tag);
        return h < 0 || h == a_hand;
    }
    // The graph's start-animation choice: MLh_PreAimedOut, MRh_PreSelfConOut, MLh_PreWardLoopOut, MLh_PreChargeOut ...
    constexpr bool IsStartChoice(std::string_view a_tag) {
        const auto body = TagHand(a_tag) >= 0 ? a_tag.substr(4) : a_tag;
        return body.starts_with("Pre") && body.ends_with("Out");
    }
    // The window for a_hand is complete at its own fire, a stop or an interrupt.
    constexpr bool ClosesWindow(std::string_view a_tag, int a_hand) {
        if (a_tag == "CastStop" || a_tag == "InterruptCast") return true;   // not CastOKStop: its order against the fire is unread
        return TagHand(a_tag) == a_hand && a_tag.ends_with("SpellFire_Event");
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
