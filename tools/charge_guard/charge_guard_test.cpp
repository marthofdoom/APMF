// Host test of native/core/ChargeGuardLogic.h (the ch.8b charge guard's shape table and the concentration exclusion,
// bound-bow plan 2.4). Needs no game and no CommonLib:
//   g++ -std=c++20 -Wall -Wextra -I native tools/charge_guard/charge_guard_test.cpp -o /path/charge_guard_test && /path/charge_guard_test
#include "core/ChargeGuardLogic.h"

#include <cstdio>
#include <cstring>

using namespace apmf::chargeguard;

static int g_fail = 0;
#define CHECK(x) do { if (!(x)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static bool Is(const char* a, const char* b) { return a && b && std::strcmp(a, b) == 0; }

int main() {
    Facts bow{};   // Bound Bow: a fire-and-forget spell whose effect conjures a WEAP
    bow.spellKnown    = true;
    bow.weaponProduct = true;

    Facts heal{};   // a one-hand heal: not a guarded shape (b1a.weapon_stays_right)
    heal.spellKnown = true;

    Facts ritual{};   // a master / both-hands spell
    ritual.spellKnown    = true;
    ritual.bothHandsSlot = true;

    // The default table (plan Q2 = A): bound weapon and both hands only.
    CHECK(Is(GuardedShape(bow), "BoundProduct"));
    CHECK(GuardedShape(heal) == nullptr);
    CHECK(Is(GuardedShape(ritual), "BothHands"));
    {
        Facts dual = heal;
        dual.claimFlags = APMF_API::kCastFlag_DualCast;   // a dual-cast claim of a one-hand spell holds both hands
        CHECK(Is(GuardedShape(dual), "BothHands"));
    }
    // The concentration exclusion: by the claim's flag or by the spell, whatever else it is.
    {
        Facts f = bow;
        f.claimFlags = APMF_API::kCastFlag_Concentration;
        CHECK(GuardedShape(f) == nullptr);
        f = ritual;
        f.concentrationSpell = true;
        CHECK(GuardedShape(f) == nullptr);
        f = heal;
        f.claimFlags = APMF_API::kCastFlag_DualCast | APMF_API::kCastFlag_Concentration;
        CHECK(GuardedShape(f) == nullptr);
    }
    // A deny-only floor drives nothing; unknown facts never guard.
    {
        Facts f = bow;
        f.claimFlags = APMF_API::kCastFlag_DenyHandOnly;
        CHECK(GuardedShape(f) == nullptr);
        f = bow;
        f.spellKnown = false;
        CHECK(GuardedShape(f) == nullptr);
    }
    // The table is the switch: a widened table guards every fire-and-forget claim, never a concentration one.
    {
        const ShapeRow wide[] = { { "BoundProduct", Shape::kBoundProduct, true },
                                  { "BothHands", Shape::kBothHands, true },
                                  { "AnyFireAndForget", Shape::kAnyFireAndForget, true } };
        CHECK(Is(GuardedShape(heal, wide, 3), "AnyFireAndForget"));
        CHECK(Is(GuardedShape(bow, wide, 3), "BoundProduct"));
        Facts f = heal;
        f.concentrationSpell = true;
        CHECK(GuardedShape(f, wide, 3) == nullptr);
        const ShapeRow none[] = { { "BoundProduct", Shape::kBoundProduct, false } };
        CHECK(GuardedShape(bow, none, 1) == nullptr);
    }
    // The shipped table's defaults.
    CHECK(kChargeGuardShapes[0].on && kChargeGuardShapes[1].on && !kChargeGuardShapes[2].on);

    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("charge_guard: all checks passed\n");
    return 0;
}
