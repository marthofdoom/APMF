// Host test of the pure parts of native/core/EquipGate.h (card 1dfcuabcr7c): the itemless rebuild ask's retry floor
// (slice H1, pure::Step) and the claim's product match (slice H2, pure::ProductOf).
//   g++ -std=c++20 -O2 -Wall -Wextra -I native tools/itemless_rebuild/itemless_rebuild_test.cpp -o /path/t && /path/t
#include "core/EquipGate.h"

#include <cstdio>

using namespace apmf::equipgate::pure;
static int g_fail = 0, g_n = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

int main() {
    static_assert(kItemlessRebuildRetryMs == 2000);

    {   // an actor whose item exists from the start: never asks, never logs
        RebuildRec r{};
        for (std::uint64_t t = 0; t < 10000; t += 133) {
            const auto s = Step(r, 7, true, false, t);
            CHECK(!s.ask && !s.logFirstAsk && !s.logItemExists && !s.logStillNone);
        }
        CHECK(r.asks == 0 && r.itemSeen);
    }
    {   // cold follower: first pass asks once, the rebuild makes the item, "item exists" once
        RebuildRec r{};
        auto s = Step(r, 7, false, false, 1000);
        CHECK(s.ask && s.logFirstAsk && !s.logStillNone);
        s = Step(r, 7, false, false, 1100);   // same update, the ask not consumed yet: no ask, no STILL
        CHECK(!s.ask && !s.logFirstAsk && !s.logStillNone);
        s = Step(r, 7, true, true, 1300);
        CHECK(!s.ask && s.logItemExists && s.sinceFirstMs == 300);
        s = Step(r, 7, true, false, 1500);
        CHECK(!s.logItemExists);
        CHECK(r.asks == 1);
    }
    {   // a form that can never get an item: one ask per floor, never per update; STILL once
        RebuildRec r{};
        int asks = 0, still = 0;
        for (std::uint64_t t = 0; t <= 10000; t += 133) {
            const auto s = Step(r, 9, false, t > 0, t);   // the engine consumes every ask on its next update
            asks += s.ask;
            still += s.logStillNone;
        }
        CHECK(still == 1);
        CHECK(asks >= 5 && asks <= 6);   // t=0 then every >= 2000 ms over 10 s
        CHECK(r.asks == static_cast<std::uint32_t>(asks));
    }
    {   // STILL without the consumed signal waits for a whole floor
        RebuildRec r{};
        Step(r, 9, false, false, 0);
        CHECK(!Step(r, 9, false, false, 1999).logStillNone);
        const auto s = Step(r, 9, false, false, 2000);
        CHECK(s.logStillNone && s.ask && s.sinceFirstMs == 2000);
    }
    {   // STILL on the first pass that knows a rebuild ran, before the floor
        RebuildRec r{};
        Step(r, 9, false, false, 0);
        const auto s = Step(r, 9, false, true, 140);
        CHECK(s.logStillNone && !s.ask);
        CHECK(!Step(r, 9, false, true, 280).logStillNone);
    }
    {   // a new claim (another handle) starts a new record: asks at once and logs again
        RebuildRec r{};
        Step(r, 9, false, false, 0);
        Step(r, 9, false, true, 140);
        const auto s = Step(r, 10, false, false, 300);
        CHECK(s.ask && s.logFirstAsk && r.asks == 1 && !r.stillWarned);
    }
    {   // the product match: the exact weapon of a Bound Weapon effect only
        const bool          bw[]    = { false, true, true };
        const std::uint32_t assoc[] = { 0x111, 0x222, 0x333 };
        CHECK(ProductOf(bw, assoc, 3, 0x222));
        CHECK(ProductOf(bw, assoc, 3, 0x333));
        CHECK(!ProductOf(bw, assoc, 3, 0x111));   // associated form of a non-bound effect (e.g. a cloak's spell)
        CHECK(!ProductOf(bw, assoc, 3, 0x444));   // another spell's bound weapon
        CHECK(!ProductOf(bw, assoc, 3, 0));
        CHECK(!ProductOf(bw, assoc, 0, 0x222));
        const bool          bw0[]    = { true };
        const std::uint32_t assoc0[] = { 0 };     // a bound effect with no associated form
        CHECK(!ProductOf(bw0, assoc0, 1, 0));
    }
    std::printf(g_fail ? "itemless_rebuild: %d FAILED of %d\n" : "itemless_rebuild: PASS (%d failed of %d)\n", g_fail, g_n);
    return g_fail != 0;
}
