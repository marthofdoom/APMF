// Host test of native/core/CarrierLogic.h (the ch.8b carrier row, ABI v50).
//   g++ -std=c++20 -O2 -Wall -Wextra -I native tools/carrier/carrier_test.cpp -o /path/t && /path/t
#include "core/CarrierLogic.h"

#include <cstdio>
#include <cstring>

using namespace apmf::carrier;
using namespace APMF_API;
static int g_fail = 0, g_n = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static bool Has(const char* a_s, const char* a_part) { return a_s && std::strstr(a_s, a_part) != nullptr; }

int main() {
    // CarrierRowFor: one row per spell.
    CHECK(CarrierRowFor(true) == 9);
    CHECK(CarrierRowFor(false) == 22);

    // RefuseFlags: every row of the call-time table, and the bit alone / absent.
    constexpr std::uint32_t C = kCastFlag_CarrierRow;
    CHECK(RefuseFlags(0) == nullptr);
    CHECK(RefuseFlags(kCastFlag_DenyHandOnly | kCastFlag_DualCast) == nullptr);   // no carrier bit: not ours
    CHECK(RefuseFlags(C) == nullptr);
    CHECK(RefuseFlags(C | kCastFlag_LeftHand | kCastFlag_FireOnce | kCastFlag_Concentration | kCastFlag_OwnLineOfSight) == nullptr);
    CHECK(Has(RefuseFlags(C | kCastFlag_DenyHandOnly), "DenyHandOnly"));
    CHECK(Has(RefuseFlags(C | kCastFlag_CorpseTarget), "CorpseTarget"));
    CHECK(Has(RefuseFlags(C | MakeStopPct(80)), "stop percent"));
    CHECK(Has(RefuseFlags(C | MakeStopPct(1)), "stop percent"));
    CHECK(RefuseFlags(C | MakeStopPct(0)) == nullptr);
    CHECK(Has(RefuseFlags(C | kCastFlag_DualCast), "DualCast"));
    CHECK(Has(RefuseFlags(C | kCastFlag_FromPackage), "FromPackage"));

    // Decide: all 8 input combinations.
    for (int i = 0; i < 8; ++i) {
        const bool f = i & 1, t = i & 2, b = i & 4;
        const Keep k = Decide(f, t, b);
        const Keep want = f ? Keep::kFleeing : t ? Keep::kApplied : b ? Keep::kBroke : Keep::kAdmit;
        CHECK(k == want);
    }

    // CapacityVerdict.
    CHECK(CapacityVerdict(true, 0.0f, 10.0f, false, true, 1.0f) == Capacity::kNotAsked);       // cost 0
    CHECK(CapacityVerdict(true, -5.0f, 10.0f, false, true, 1.0f) == Capacity::kNotAsked);
    CHECK(CapacityVerdict(false, 500.0f, 10.0f, false, true, 1.0f) == Capacity::kNotAsked);    // charge type
    CHECK(CapacityVerdict(true, 120.0f, 64.0f, false, true, 1.0f) == Capacity::kRefuses);      // Call of the Wild
    CHECK(CapacityVerdict(true, 28.1f, 115.0f, false, true, 1.0f) == Capacity::kPasses);       // Prepare for Adventure
    CHECK(CapacityVerdict(true, 50.0f, 50.0f, false, true, 1.0f) == Capacity::kPasses);        // perm == cost passes
    CHECK(CapacityVerdict(true, 30.0f, 50.0f, true, true, 1.0f) == Capacity::kPasses);         // conc, factor 1
    CHECK(CapacityVerdict(true, 30.0f, 50.0f, true, true, 3.0f) == Capacity::kRefuses);        // conc, factor 3
    CHECK(CapacityVerdict(true, 30.0f, 50.0f, true, false, 0.0f) == Capacity::kNotJudged);     // factor unknown
    CHECK(CapacityVerdict(true, 0.0f, 50.0f, true, false, 0.0f) == Capacity::kNotAsked);
    CHECK(CapacityVerdict(false, 30.0f, 0.0f, true, false, 0.0f) == Capacity::kNotAsked);
    CHECK(CapacityCost(30.0f, true, 1.5f) == 45.0f && CapacityCost(30.0f, false, 1.5f) == 30.0f);

    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "PASS", g_n, g_fail);
    return g_fail ? 1 : 0;
}
