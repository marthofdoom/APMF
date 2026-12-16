// Host test of native/core/AttackMixRule.h (the ch.18 prospective share rule, kAtkMix_Prospective). Needs no game
// and no CommonLib:
//   g++ -std=c++20 -Wall -Wextra -I native tools/attack_mix/attack_mix_test.cpp -o /path/attack_mix_test && /path/attack_mix_test
// The VECTOR TABLE between the BEGIN / END markers is the one MFO's sim check copies verbatim (bound-bow plan 3.6).
#include "core/AttackMixRule.h"

#include <cstdio>
#include <cstring>
#include <vector>

using apmf::attackmix::NormalBudget;
using apmf::attackmix::PowerBudget;
using apmf::attackmix::Prospective;

static int g_fail = 0;
#define CHECK(x) do { if (!(x)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

// One vector: the recorded starts NEWEST FIRST ('P' Power, 'N' Normal; fill = the string's length unless `fill` is
// set above it, the extra older starts being Power), the window, the declared ceiling / floor, the expected verdict.
struct Vec {
    const char*   ring;
    std::uint32_t fill;      // 0 = strlen(ring)
    std::uint32_t window;
    float         maxShare;
    float         minShare;
    bool          denyPower;
    bool          denyNormal;
};

// ---- BEGIN VECTOR TABLE (copied verbatim by MFO's sim check) ----
static const Vec kVectors[] = {
    // cold start: the empty window is the most permissive state, a power opener is allowed
    { "",                     0,  8, 0.25f, -1.0f, false, false },
    { "",                     0, 20, 0.15f, -1.0f, false, false },
    { "",                     0,  8, 0.10f, -1.0f, true,  false },   // budget 0 of 8: Power never starts
    { "",                     0,  8, -1.0f, 0.40f, false, false },
    // undeclared shares never deny (0 and negative alike)
    { "PPPPPPP",              0,  8, 0.0f,  0.0f,  false, false },
    { "NNNNNNN",              0,  8, -1.0f, -1.0f, false, false },
    // W = 8, ceiling 0.15 / 0.20 -> budget 1, 0.25 -> budget 2
    { "N",                    0,  8, 0.15f, -1.0f, false, false },
    { "P",                    0,  8, 0.15f, -1.0f, true,  false },
    { "NNNNNNP",              0,  8, 0.20f, -1.0f, true,  false },
    { "NNNNNNNP",             0,  8, 0.20f, -1.0f, false, false },   // the 8th newest is outside the W-1 recent
    { "P",                    0,  8, 0.25f, -1.0f, false, false },
    { "PP",                   0,  8, 0.25f, -1.0f, true,  false },   // partial window, budget already spent
    { "PNNNNNN",             32,  8, 0.25f, -1.0f, false, false },   // full ring of 32: older Power starts not read
    // W = 8, floor 0.40 -> at least 4 of 8 Power -> Normal budget 4
    { "NNN",                  0,  8, -1.0f, 0.40f, false, false },
    { "NNNN",                 0,  8, -1.0f, 0.40f, false, true  },
    { "PNNNN",                0,  8, -1.0f, 0.40f, false, true  },
    { "PPPNNN",               0,  8, -1.0f, 0.40f, false, false },
    // W = 20, ceiling 0.15 -> 3, 0.20 -> 4, 0.25 -> 5
    { "PPP",                  0, 20, 0.15f, -1.0f, true,  false },   // partial window: 3 of 3 already
    { "PP",                   0, 20, 0.15f, -1.0f, false, false },
    { "NNNNNNNNNNNNNNNNPPP",  0, 20, 0.15f, -1.0f, true,  false },
    { "NNNNNNNNNNNNNNNNNPP",  0, 20, 0.15f, -1.0f, false, false },
    { "NNNNNNNNNNNNNNNNNNNP", 0, 20, 0.15f, -1.0f, false, false },   // the 20th newest is outside the W-1 recent
    { "PPPP",                 0, 20, 0.20f, -1.0f, true,  false },
    { "PPP",                  0, 20, 0.20f, -1.0f, false, false },
    { "PPPPP",                0, 20, 0.25f, -1.0f, true,  false },
    { "PPPP",                 0, 20, 0.25f, -1.0f, false, false },
    // W = 20, floor 0.40 -> at least 8 of 20 Power -> Normal budget 12
    { "NNNNNNNNNNNN",         0, 20, -1.0f, 0.40f, false, true  },
    { "NNNNNNNNNNN",          0, 20, -1.0f, 0.40f, false, false },
    // both declared (W = 20, 0.25 / 0.40): budgets 5 Power, 12 Normal. PURE RULE ONLY: a floor above the ceiling is a
    // declaration SetAttackMix rejects (BOTH ignored), and these budgets cover fewer than W (BudgetsCover false), so the
    // game never runs this pair; the vectors pin the function, not a reachable game state.
    { "PPPPPNNNNNNNNNNNNNN",  0, 20, 0.25f, 0.40f, true,  true  },
    { "PPPPNNNNNNNNNNNN",     0, 20, 0.25f, 0.40f, false, true  },
    { "PPPPNNNNNNN",          0, 20, 0.25f, 0.40f, false, false },
    // both declared and ACCEPTED (W = 20, ceiling 0.40 -> 8 Power, floor 0.25 -> 15 Normal; 8 + 15 >= 20, review F5):
    // never both denied
    { "PPPPPPPP",             0, 20, 0.40f, 0.25f, true,  false },
    { "PPPPPPPPNNNNNNNNNNN",  0, 20, 0.40f, 0.25f, true,  false },
    { "PPPPNNNNNNNNNNNNNNN",  0, 20, 0.40f, 0.25f, false, true  },
    { "PPPPNNNNNNNNNNNNNN",   0, 20, 0.40f, 0.25f, false, false },
    // the tightest accepted pair at W = 20 (ceiling 0.20 -> 4, floor 0.20 -> 16; 4 + 16 = 20): exactly one class denied
    { "PPPPNNNNNNNNNNNNNNN",  0, 20, 0.20f, 0.20f, true,  false },
    { "PPPNNNNNNNNNNNNNNNN",  0, 20, 0.20f, 0.20f, false, true  },
    // W = 4 (the clamp floor), ceiling 0.25 -> 1
    { "NNN",                  0,  4, 0.25f, -1.0f, false, false },
    { "NNP",                  0,  4, 0.25f, -1.0f, true,  false },
    { "NNNP",                 0,  4, 0.25f, -1.0f, false, false },
};
// ---- END VECTOR TABLE ----

int main() {
    // The budgets the plan names (bound-bow plan 3.2).
    CHECK(PowerBudget(8, 0.15f) == 1);
    CHECK(PowerBudget(8, 0.20f) == 1);
    CHECK(PowerBudget(8, 0.25f) == 2);
    CHECK(NormalBudget(8, 0.40f) == 4);
    CHECK(PowerBudget(20, 0.15f) == 3);
    CHECK(PowerBudget(20, 0.20f) == 4);
    CHECK(PowerBudget(20, 0.25f) == 5);
    CHECK(NormalBudget(20, 0.40f) == 12);
    CHECK(PowerBudget(20, -1.0f) == -1);
    CHECK(PowerBudget(20, 0.0f) == -1);
    CHECK(NormalBudget(20, 0.0f) == -1);
    CHECK(PowerBudget(32, 1.0f) == 32);
    CHECK(NormalBudget(32, 1.0f) == 0);
    // Every two-decimal share at every legal window: the budget is the exact floor / ceiling of share x W.
    for (std::uint32_t w = 4; w <= 32; ++w)
        for (int c = 1; c <= 100; ++c) {
            const float s = static_cast<float>(c) / 100.0f;
            CHECK(PowerBudget(w, s) == static_cast<int>((c * w) / 100));
            CHECK(NormalBudget(w, s) == static_cast<int>(w) - static_cast<int>((c * w + 99) / 100));
        }

    // Review F5 of 91c0e792: BudgetsCover, the prospective declaration check. The reviewer's case (W 20, 0.22 / 0.21 ->
    // 4 + 15 < 20) is refused; an undeclared share always covers.
    CHECK(!apmf::attackmix::BudgetsCover(20, 0.22f, 0.21f));
    CHECK(!apmf::attackmix::BudgetsCover(20, 0.25f, 0.40f));
    CHECK(apmf::attackmix::BudgetsCover(20, 0.40f, 0.25f));
    CHECK(apmf::attackmix::BudgetsCover(20, 0.20f, 0.20f));
    CHECK(apmf::attackmix::BudgetsCover(20, -1.0f, 0.21f));
    CHECK(apmf::attackmix::BudgetsCover(20, 0.22f, 0.0f));
    // Sweep: every two-decimal pair at every legal window. An accepted pair (BudgetsCover) can never deny both classes
    // for ANY recent run (every fill and every Power count); a refused pair has such a run.
    for (std::uint32_t w = 4; w <= 32; ++w)
        for (int cx = 1; cx <= 100; ++cx)
            for (int cn = 1; cn <= 100; ++cn) {
                const float mx = static_cast<float>(cx) / 100.0f, mn = static_cast<float>(cn) / 100.0f;
                const bool  cover = apmf::attackmix::BudgetsCover(w, mx, mn);
                bool        both  = false;
                for (std::uint32_t fill = 0; fill < w && !both; ++fill)
                    for (std::uint32_t p = 0; p <= fill && !both; ++p) {
                        std::vector<std::uint8_t> ring(fill + 1, 0);
                        for (std::uint32_t i = 0; i < p; ++i) ring[i] = 1;
                        const auto r = Prospective(ring.data(), fill, w, mx, mn);
                        both = r.denyPower && r.denyNormal;
                    }
                if (cover == both) {
                    ++g_fail;
                    if (g_fail < 20) std::printf("FAIL cover sweep: W %u max %.2f min %.2f cover %d both-denied %d\n", w, mx, mn, cover, both);
                }
            }

    int n = 0;
    for (const auto& v : kVectors) {
        const std::size_t len  = std::strlen(v.ring);
        const std::uint32_t fill = v.fill ? v.fill : static_cast<std::uint32_t>(len);
        std::vector<std::uint8_t> ring(fill > len ? fill : len, 1);
        for (std::size_t i = 0; i < len; ++i) ring[i] = v.ring[i] == 'P' ? 1 : 0;
        const auto r = Prospective(ring.data(), fill, v.window, v.maxShare, v.minShare);
        if (r.denyPower != v.denyPower || r.denyNormal != v.denyNormal) {
            ++g_fail;
            std::printf("FAIL vector %d: ring '%s' fill %u W %u max %.2f min %.2f -> P %d N %d, want P %d N %d\n", n, v.ring,
                        fill, v.window, v.maxShare, v.minShare, r.denyPower, r.denyNormal, v.denyPower, v.denyNormal);
        }
        ++n;
    }
    // window 0 is never passed (the caller clamps), and answers no deny.
    CHECK(!Prospective(nullptr, 0, 0, 0.25f, 0.40f).denyPower);

    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("attack_mix: all %d vectors + budget sweep passed\n", n);
    return 0;
}
