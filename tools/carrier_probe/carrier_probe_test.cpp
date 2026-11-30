// Host test of native/core/CarrierProbeLogic.h ([Probe] bCarrierProbe, the double proxy plan's package P).
//   g++ -std=c++20 -O2 -Wall -Wextra -I native tools/carrier_probe/carrier_probe_test.cpp -o /path/t && /path/t
#include "core/CarrierProbeLogic.h"

#include <cstdio>

using namespace apmf::carrierlogic;
static int g_fail = 0, g_n = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

int main() {
    // The engine's order: fleeing, timer, afford, applied, then the applies test (by elimination).
    CHECK(FirstScriptNo(true, false, 0, false, false) == ScriptNo::kNone);
    CHECK(FirstScriptNo(false, true, 500, true, true) == ScriptNo::kFleeing);
    CHECK(FirstScriptNo(false, false, 500, true, true) == ScriptNo::kTimer);
    CHECK(FirstScriptNo(false, false, 0, true, true) == ScriptNo::kAfford);
    CHECK(FirstScriptNo(false, false, -3, false, true) == ScriptNo::kApplied);
    CHECK(FirstScriptNo(false, false, 0, false, false) == ScriptNo::kAppliesByElimination);
    CHECK(FirstScriptNo(true, false, 10, false, false) == ScriptNo::kUnexplainedYes);
    CHECK(FirstScriptNo(true, true, 0, false, false) == ScriptNo::kUnexplainedYes);

    // Timer: strict `now - stamp > delay`.
    CHECK(TimerLeftMs(0, 5.0f, 99999) == 0);
    CHECK(TimerLeftMs(1000, 5.0f, 1000) == 5000);
    CHECK(TimerLeftMs(1000, 5.0f, 3500) == 2500);
    CHECK(TimerLeftMs(1000, 5.0f, 6000) == 0);
    CHECK(TimerLeftMs(1000, 5.0f, 9000) == 0);
    CHECK(TimerLeftMs(5000, 1.0f, 4000) == 0);   // a clock that went backwards reads "run out", never negative
    CHECK(TimerLeftMs(1000, 0.0f, 1000) == 0);

    CHECK(!CannotAfford(0.0f, 0.0f) && !CannotAfford(-1.0f, 0.0f));
    CHECK(CannotAfford(40.0f, 40.0f) && CannotAfford(40.0f, 10.0f) && !CannotAfford(40.0f, 40.5f));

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

    CHECK(!RepeatDue(0) && RepeatDue(1) && !RepeatDue(2) && !RepeatDue(4) && RepeatDue(5) && RepeatDue(25));
    CHECK(!RepeatDue(26) && RepeatDue(125) && RepeatDue(625));

    CHECK(ShapeOf(0, false) == SlotShape::kSingle && ShapeOf(1, true) == SlotShape::kSingle);
    CHECK(ShapeOf(2, false) == SlotShape::kSplitPerHand);     // EitherHand
    CHECK(ShapeOf(2, true) == SlotShape::kOneItemBothHands);  // BothHands

    std::printf("%d/%d passed\n", g_n - g_fail, g_n);
    return g_fail ? 1 : 0;
}
