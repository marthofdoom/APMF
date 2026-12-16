// Host test of native/core/ProductGrant.h (bound-bow plan 1.3: a ch.8b claim's product as the client's own declared
// item). Needs no game and no CommonLib:
//   g++ -std=c++20 -Wall -Wextra -I native tools/product_grant/product_grant_test.cpp -o /path/product_grant_test && /path/product_grant_test
#include "core/ProductGrant.h"

#include <cstdio>

using namespace apmf::productgrant;

static int g_fail = 0;
#define CHECK(x) do { if (!(x)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

int main() {
    constexpr Form     kActor = 0x0001B4D2, kOther = 0x000A2C94, kBow = 0x00058F60, kSword = 0xFE25DBEA;
    constexpr SourceId kMfo = 3, kElse = 7;

    {   // grant add; honoured only while held; erased when found not held
        Table t;
        Grant g{};
        CHECK(!t.Honour(kActor, kBow, true, g));             // nothing recorded
        t.Record(kActor, kBow, Grant{ kMfo, 0x000211ED, 98 });
        CHECK(t.Size() == 1);
        CHECK(t.Honour(kActor, kBow, true, g));
        CHECK(g.client == kMfo && g.spell == 0x000211ED && g.castHandle == 98);
        CHECK(t.Honour(kActor, kBow, true, g));              // a held read does not consume it
        CHECK(!t.Honour(kOther, kBow, true, g));             // per actor
        CHECK(!t.Honour(kActor, kSword, true, g));           // per item
        CHECK(!t.Honour(kActor, kBow, false, g));            // not held: refused and erased
        CHECK(t.Size() == 0);
        CHECK(!t.Honour(kActor, kBow, true, g));             // gone for good: a new bow needs a new let-through
    }
    {   // a re-record replaces (a new cast claim conjured the same bow)
        Table t;
        Grant g{};
        t.Record(kActor, kBow, Grant{ kMfo, 0x000211ED, 98 });
        t.Record(kActor, kBow, Grant{ kMfo, 0x000211ED, 140 });
        CHECK(t.Size() == 1);
        CHECK(t.Honour(kActor, kBow, true, g) && g.castHandle == 140);
    }
    {   // review F1 of 91c0e792: a grant lives exactly one conjured instance. The bow the claim conjured expires (nothing
        // reads it "not held"); the AI's own later conjure of the same base WEAP reaches the sink's BoundItem path with no
        // live claim product, and the sink forgets the grant there, so the held new bow is not read as the old product.
        Table t;
        Grant g{};
        t.Record(kActor, kBow, Grant{ kMfo, 0x000211ED, 98 });
        t.Record(kOther, kBow, Grant{ kMfo, 0x000211ED, 99 });
        t.Forget(kActor, kBow);                               // the non-live conjure on kActor
        CHECK(t.Size() == 1);
        CHECK(!t.Honour(kActor, kBow, true, g));             // held, but not the claim's product any more
        CHECK(t.Honour(kOther, kBow, true, g) && g.castHandle == 99);   // per actor
        t.Forget(kActor, kSword);                             // forgetting nothing is a no-op
        CHECK(t.Size() == 1);
        t.Record(kActor, kBow, Grant{ kMfo, 0x000211ED, 140 }); // a later live let-through records a fresh grant
        CHECK(t.Honour(kActor, kBow, true, g) && g.castHandle == 140);
    }
    {   // reset clears
        Table t;
        Grant g{};
        t.Record(kActor, kBow, Grant{ kMfo, 1, 2 });
        t.Record(kOther, kBow, Grant{ kElse, 1, 3 });
        t.Clear();
        CHECK(t.Size() == 0);
        CHECK(!t.Honour(kActor, kBow, true, g));
    }
    {   // bounded: clears at kMax rather than grow
        Table t;
        for (Form i = 1; i <= Table::kMax; ++i) t.Record(i, kBow, Grant{ kMfo, 1, i });
        CHECK(t.Size() == Table::kMax);
        t.Record(Table::kMax, kBow, Grant{ kMfo, 1, 9 });   // an existing key never clears
        CHECK(t.Size() == Table::kMax);
        t.Record(Table::kMax + 1, kBow, Grant{ kMfo, 1, 9 });
        CHECK(t.Size() == 1);
    }
    {   // same client vs other client vs blacked
        CHECK(Decide(false, kMfo, kMfo, false) == Verdict::kNotProduct);
        CHECK(Decide(false, kMfo, kMfo, true) == Verdict::kNotProduct);
        CHECK(Decide(true, kMfo, kMfo, false) == Verdict::kAdmit);
        CHECK(Decide(true, kMfo, kMfo, true) == Verdict::kBlacked);          // blacked never admitted
        CHECK(Decide(true, kMfo, kElse, false) == Verdict::kOtherClient);   // another client's claim: ranked
        CHECK(Decide(true, kMfo, kElse, true) == Verdict::kOtherClient);
        CHECK(Decide(true, kNoSource, kNoSource, false) == Verdict::kOtherClient);   // unmapped never counts as same
        CHECK(Decide(true, kMfo, kNoSource, false) == Verdict::kOtherClient);        // no refusing claim's client
        CHECK(Decide(true, kNoSource, kMfo, false) == Verdict::kOtherClient);
    }

    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("product_grant: all checks passed\n");
    return 0;
}
