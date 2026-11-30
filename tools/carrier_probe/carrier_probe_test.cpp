// Host test of native/core/CarrierProbeLogic.h ([Probe] bCarrierProbe, the double proxy plan's package P).
//   g++ -std=c++20 -O2 -Wall -Wextra -I native tools/carrier_probe/carrier_probe_test.cpp -o /path/t && /path/t
#include "core/CarrierProbeLogic.h"

#include <cstdio>

using namespace apmf::carrierlogic;
static int g_fail = 0, g_n = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

int main() {
    // The engine's order: fleeing, timer, afford, applied, then the applies test (by elimination).
    CHECK(FirstScriptNo(true, false, false, false, false) == ScriptNo::kNone);
    CHECK(FirstScriptNo(false, true, true, true, true) == ScriptNo::kFleeing);
    CHECK(FirstScriptNo(false, false, true, true, true) == ScriptNo::kTimer);
    CHECK(FirstScriptNo(false, false, false, true, true) == ScriptNo::kAfford);
    CHECK(FirstScriptNo(false, false, false, false, true) == ScriptNo::kApplied);
    CHECK(FirstScriptNo(false, false, false, false, false) == ScriptNo::kAppliesByElimination);
    CHECK(FirstScriptNo(true, false, true, false, false) == ScriptNo::kUnexplainedYes);
    CHECK(FirstScriptNo(true, true, false, false, false) == ScriptNo::kUnexplainedYes);

    // F1 timer, in the engine's AI clock seconds: it passes only when `clock - stamp > delay` (strict, float).
    CHECK(TimerRuns(10.0f, 5.0f, 10.0f));    // just stamped
    CHECK(TimerRuns(10.0f, 5.0f, 12.5f));    // 2.5 s in
    CHECK(TimerRuns(10.0f, 5.0f, 15.0f));    // exactly the delay: still runs (strict >)
    CHECK(!TimerRuns(10.0f, 5.0f, 15.01f));  // run out
    CHECK(!TimerRuns(0.0f, 0.0f, 3.0f));     // a controller with no stamp ({0, 0}) passes
    CHECK(TimerRuns(0.0f, 0.0f, 0.0f));      // ... except at clock 0 exactly, as the engine
    CHECK(TimerRuns(20.0f, 1.0f, 19.0f));    // a clock behind the stamp: the engine's subtraction is negative -> runs
    CHECK(TimerLeftSec(10.0f, 5.0f, 12.5f) == 2.5f && TimerLeftSec(10.0f, 5.0f, 16.0f) < 0.0f);
    // The menu case F1 is about: wall time moved 30 s, the AI clock 0.5 s (paused): the timer still runs.
    CHECK(TimerRuns(100.0f, 3.0f, 100.5f));

    // F1 clock decode: movss xmm0, [rip+disp32] at fn+0x0D. Real bytes, 1.6.1170 0x14082308D -> 0x14319B05C.
    {
        const std::uint8_t ae[8] = { 0xF3, 0x0F, 0x10, 0x05, 0xC7, 0x7F, 0x97, 0x02 };   // disp 0x2977FC7
        CHECK(DecodeRipMovssLoad(ae, 0x14082308Dull) == 0x14319B05Cull);
        const std::uint8_t se[8] = { 0xF3, 0x0F, 0x10, 0x05, 0xFF, 0x39, 0x7B, 0x02 };   // 1.5.97 0x786C3D -> 0x2F3A644
        CHECK(DecodeRipMovssLoad(se, 0x140786C3Dull) == 0x142F3A644ull);
        const std::uint8_t neg[8] = { 0xF3, 0x0F, 0x10, 0x05, 0xF8, 0xFF, 0xFF, 0xFF };  // disp -8: the instruction itself
        CHECK(DecodeRipMovssLoad(neg, 0x1000ull) == 0x1000ull);
        const std::uint8_t movsd[8] = { 0xF2, 0x0F, 0x10, 0x05, 0, 0, 0, 0 };          // movsd: refused
        CHECK(DecodeRipMovssLoad(movsd, 0x1000ull) == 0);
        const std::uint8_t reg[8] = { 0xF3, 0x0F, 0x10, 0x0D, 0, 0, 0, 0 };            // movss xmm1: refused
        CHECK(DecodeRipMovssLoad(reg, 0x1000ull) == 0);
    }

    // F2 afford: cost > 0 and the resource not MORE than it.
    CHECK(!CannotAfford(0.0f, 0.0f) && !CannotAfford(-1.0f, 0.0f));
    CHECK(CannotAfford(40.0f, 40.0f) && CannotAfford(40.0f, 10.0f) && !CannotAfford(40.0f, 40.5f));
    // F2 resource (0x5C6670): Spell / LesserPower / Poison -> Magicka; Enchantment / StaffEnchantment -> the hand's charge.
    CHECK(ResourceFor(0, false, 1) == Resource::kMagicka && ResourceFor(3, false, 0) == Resource::kMagicka);
    CHECK(ResourceFor(5, false, 3) == Resource::kMagicka);
    CHECK(ResourceFor(12, false, 0) == Resource::kLeftItemCharge);    // a staff in the left hand
    CHECK(ResourceFor(12, false, 1) == Resource::kRightItemCharge);   // a staff in the right hand
    CHECK(ResourceFor(6, false, 3) == Resource::kRightItemCharge);    // any source but left -> right
    CHECK(ResourceFor(12, true, 0) == Resource::kNone);               // constant effect: no resource
    CHECK(ResourceFor(2, false, 0) == Resource::kNone && ResourceFor(11, false, 2) == Resource::kNone);   // Power, Shout

    // F3 casting source names and the dual gate (0x89F7A0: 0 unless the context caster is the left hand).
    CHECK(DualChancePossible(0) && !DualChancePossible(1) && !DualChancePossible(2) && !DualChancePossible(-1));
    CHECK(SourceName(0)[0] == 'L' && SourceName(1)[0] == 'R' && SourceName(-1)[0] == 'u');

    // Windows.
    CHECK(BeginHand("BeginCastLeft") == 0 && BeginHand("BeginCastRight") == 1 && BeginHand("BeginCastVoice") == -1);
    CHECK(TagHand("MLh_SpellFire_Event") == 0 && TagHand("MRh_PreAimedOut") == 1 && TagHand("CastOKStart") == -1);
    CHECK(TagForHand("CastOKStart", 0) && TagForHand("CastOKStart", 1));
    CHECK(TagForHand("MLh_PreChargeOut", 0) && !TagForHand("MLh_PreChargeOut", 1));
    CHECK(IsStartChoice("MLh_PreAimedOut") && IsStartChoice("MRh_PreSelfConOut") && IsStartChoice("MLh_PreWardLoopOut"));
    CHECK(IsStartChoice("MRh_PreAimedConcentrationOut") && IsStartChoice("MLh_PreChargeOut"));
    CHECK(!IsStartChoice("Magic_Pre_Out") && !IsStartChoice("MLh_SpellFire_Event") && !IsStartChoice("BeginCastLeft"));
    CHECK(ClosesWindow("MLh_SpellFire_Event", 0) && !ClosesWindow("MLh_SpellFire_Event", 1));
    CHECK(ClosesWindow("InterruptCast", 1) && ClosesWindow("CastStop", 0) && !ClosesWindow("CastOKStart", 0) && !ClosesWindow("CastOKStop", 0));

    // F4 both-hands starts: the dual-magic and ritual starts open a window for both hands.
    CHECK(StartHand("BeginCastLeft") == 0 && StartHand("BeginCastRight") == 1);
    CHECK(StartHand("DualMagic_SpellAimedStart") == kBothHands && StartHand("DualMagic_SpellSelfConcentrationStart") == kBothHands);
    CHECK(StartHand("DualMagic_WardStart") == kBothHands);
    CHECK(StartHand("RitualSpellStart") == kBothHands && StartHand("RitualSpellAimConcentrationStart") == kBothHands);
    CHECK(StartHand("IdleRitualSpellStart") == kBothHands);
    CHECK(StartHand("DualMagic_ChargeLoop") == -1 && StartHand("RitualSpellOut") == -1 && StartHand("DualWieldParryingNG") == -1);
    CHECK(StartHand("MLh_SpellAimedStart") == -1 && StartHand("BeginCastVoice") == -1);
    CHECK(TagForHand("MLh_PreChargeOut", kBothHands) && TagForHand("MRh_PreChargeOut", kBothHands));
    CHECK(ClosesWindow("MLh_SpellFire_Event", kBothHands) && ClosesWindow("MRh_SpellFire_Event", kBothHands));
    CHECK(ClosesWindow("CastStop", kBothHands) && !ClosesWindow("Voice_SpellFire_Event", kBothHands));
    CHECK(IsStartChoice("RitualSpellOut") && IsStartChoice("RitualSpell_PreChargeOut"));
    CHECK(DiscoveryTag("DualWieldParryingNG") && DiscoveryTag("RitualSpellOut") && DiscoveryTag("IsCastingDual"));
    CHECK(!DiscoveryTag("DualMagic_SpellAimedStart") && !DiscoveryTag("BeginCastLeft") && !DiscoveryTag("MLh_SpellFire_Event"));

    CHECK(!RepeatDue(0) && RepeatDue(1) && !RepeatDue(2) && !RepeatDue(4) && RepeatDue(5) && RepeatDue(25));
    CHECK(!RepeatDue(26) && RepeatDue(125) && RepeatDue(625));

    CHECK(ShapeOf(0, false) == SlotShape::kSingle && ShapeOf(1, true) == SlotShape::kSingle);
    CHECK(ShapeOf(2, false) == SlotShape::kSplitPerHand);     // EitherHand
    CHECK(ShapeOf(2, true) == SlotShape::kOneItemBothHands);  // BothHands

    std::printf("%d/%d passed\n", g_n - g_fail, g_n);
    return g_fail ? 1 : 0;
}
