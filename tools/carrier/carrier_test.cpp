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

// Host model of castclassify::ExplainZero's per-entry walk (it needs RE forms, so the terms are given here as
// numbers): an entry keyed a native row (nativeRow >= 0, term nativeTerm) and maybe a served row. The walk uses
// ZeroTermsFor exactly as ExplainZero does: notes rows in order (native first, then served) and refuses on the
// first non-zero term. Returns explained; a_row = the first noted row (what the [ch.8b zero] line names).
struct HostEntry { bool carrier; int nativeRow; float nativeTerm; int served; float servedTerm; };
static bool ModelExplain(const HostEntry& a_e, int& a_row) {
    a_row = -1;
    int        terms = 0;
    const auto keys  = ZeroTermsFor(a_e.carrier, a_e.served);
    if (keys.nativeKeys && a_e.nativeRow >= 0) {
        ++terms; if (a_row < 0) a_row = a_e.nativeRow;
        if (a_e.nativeTerm != 0.0f) return false;
    }
    if (keys.served) {
        ++terms; if (a_row < 0) a_row = a_e.served;
        if (a_e.servedTerm != 0.0f) return false;
    }
    return terms != 0;
}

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

    // Explained-zero term selection (review F1): a carrier entry counts ONLY its served Script row.
    CHECK(ZeroTermsFor(true, 22).served && !ZeroTermsFor(true, 22).nativeKeys);
    CHECK(ZeroTermsFor(false, -1).nativeKeys && !ZeroTermsFor(false, -1).served);
    CHECK(ZeroTermsFor(false, 9).nativeKeys && ZeroTermsFor(false, 9).served);
    CHECK(!ZeroTermsFor(true, -1).nativeKeys && !ZeroTermsFor(true, -1).served);   // nothing keyed: refused
    {
        // A carrier of a buff WITH magnitude (Oakflesh shape: native Armor row 20, magnitude 40) whose Script
        // aiScore is 0: the engine scored only row 22 for the copy, so the 0 is explained and the lift applies,
        // naming the Script row.
        int row = -1;
        CHECK(ModelExplain({ true, 20, 40.0f, static_cast<int>(CarrierRowFor(false)), 0.0f }, row));
        CHECK(row == 22);
        // A hostile carrier (row 9) of a damage spell with a magnitude: same.
        CHECK(ModelExplain({ true, 0, 25.0f, static_cast<int>(CarrierRowFor(true)), 0.0f }, row) && row == 9);
        // The carrier's Script aiScore is NOT 0: not explained (the 0 came from outside the data).
        CHECK(!ModelExplain({ true, 20, 40.0f, 22, 3.0f }, row));
        // The SAME buff as a plain (non-carrier) entry: its native magnitude term refuses, as before F1.
        CHECK(!ModelExplain({ false, 20, 40.0f, -1, 0.0f }, row) && row == 20);
        // A plain entry with a zero native term and no served row: explained (unchanged behaviour).
        CHECK(ModelExplain({ false, 20, 0.0f, -1, 0.0f }, row) && row == 20);
    }

    // PlanKeywords / FillKeywords (review R1 of 6dfff92): every published array covers every count a count-first
    // reader can still hold.
    {
        using K = KeywordPlan::Kind;
        // no keywords on either side, or the same set: no write
        CHECK(PlanKeywords(0, 0, 0, true).kind == K::kNoWrite);
        CHECK(PlanKeywords(3, 3, 3, true).kind == K::kNoWrite);
        CHECK(PlanKeywords(5, 0, 0, true).kind == K::kNoWrite);   // after a zero-count: still nothing to do
        // case 1: srcN == 0 with an array: count 0 only, pointer kept
        const auto z = PlanKeywords(4, 4, 0, false);
        CHECK(z.kind == K::kZeroCount && z.count == 0);
        // case 2: 0 < srcN < oldN: capacity oldN, count srcN, padded with the first keyword
        const auto s = PlanKeywords(4, 4, 2, false);
        CHECK(s.kind == K::kNewArray && s.capacity == 4 && s.count == 2);
        int src[2] = { 7, 9 };
        int dst[4] = { 0, 0, 0, 0 };
        FillKeywords(dst, src, s.count, s.capacity);
        CHECK(dst[0] == 7 && dst[1] == 9 && dst[2] == 7 && dst[3] == 7);
        // case 3: srcN >= oldN: capacity srcN, no padding
        const auto g = PlanKeywords(2, 2, 5, false);
        CHECK(g.kind == K::kNewArray && g.capacity == 5 && g.count == 5);
        const auto e = PlanKeywords(3, 3, 3, false);   // same size, different set
        CHECK(e.kind == K::kNewArray && e.capacity == 3 && e.count == 3);
        int src3[3] = { 1, 2, 3 }, dst3[3] = { 0, 0, 0 };
        FillKeywords(dst3, src3, e.count, e.capacity);
        CHECK(dst3[0] == 1 && dst3[1] == 2 && dst3[2] == 3);
        // the current array's capacity is the floor, not only its count (a padded or zero-counted array)
        const auto c = PlanKeywords(6, 0, 2, false);   // zero-counted array of 6, source of 2
        CHECK(c.kind == K::kNewArray && c.capacity == 6 && c.count == 2);
        const auto p = PlanKeywords(6, 2, 1, false);   // padded array (cap 6, count 2), source of 1
        CHECK(p.kind == K::kNewArray && p.capacity == 6 && p.count == 1);
    }

    std::printf("%s: %d checks, %d failed\n", g_fail ? "FAIL" : "PASS", g_n, g_fail);
    return g_fail ? 1 : 0;
}
