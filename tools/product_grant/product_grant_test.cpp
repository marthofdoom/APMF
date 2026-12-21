// Host test of native/core/ProductGrant.h (bound-bow plan 1.3: a ch.8b claim's product as the client's own declared
// item). Needs no game and no CommonLib:
//   g++ -std=c++20 -Wall -Wextra -I native tools/product_grant/product_grant_test.cpp -o /path/product_grant_test && /path/product_grant_test
#include "core/ProductGrant.h"

#include <cstdio>

using namespace apmf::productgrant;

static int g_fail = 0;
#define CHECK(x) do { if (!(x)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

// The equip sink's grant steps around its real entry decision (productgrant::SinkEntry), as core/EquipSink.cpp SinkThunk
// runs them: entry (NoteEquip, then governed or not), the BoundItem step, record, worker, record. `duringWorker` runs
// between the worker placing the item and the second record: what a combat-thread 0x0F read sees there.
struct Equip {
    bool claimed = false, forced = false, handHeld = false;   // ch.17 claim / ch.26 force / a live cast claim on a hand
    bool heldNow = false;                                     // the item is in a hand when the equip enters
    bool boundPath = true, live = false;                      // the BoundItem path; a live cast claim's product
    Grant grant{};
};
template <class F>
static bool Sink(Table& t, Form a_actor, Form a_item, const Equip& e, F&& duringWorker) {
    if (!SinkEntry(e.claimed, e.forced, [&] { t.NoteEquip(a_actor, a_item, e.heldNow); }, [&] { return e.handHeld; }))
        return false;   // the early return: worker only
    if (e.boundPath && !e.live) t.Forget(a_actor, a_item);
    if (e.boundPath && e.live) t.Record(a_actor, a_item, e.grant);
    duringWorker();
    if (e.boundPath && e.live) t.Record(a_actor, a_item, e.grant);
    return true;
}
static bool Sink(Table& t, Form a_actor, Form a_item, const Equip& e) { return Sink(t, a_actor, a_item, e, [] {}); }

int main() {
    constexpr Form     kActor = 0x0001B4D2, kOther = 0x000A2C94, kBow = 0x00058F60, kSword = 0xFE25DBEA;
    constexpr SourceId kMfo = 3, kElse = 7;

    {   // grant add; honoured only while held; a read never erases (review R2 of 188ad9ae)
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
        CHECK(!t.Honour(kActor, kBow, false, g));            // not held: refused, but the read may be older than the equip
        CHECK(t.Size() == 1);
        CHECK(t.Honour(kActor, kBow, true, g));              // so the held bow is still answered for
    }
    {   // the entry decision: the grant step runs first and for every actor; the hands are asked only when needed
        for (int m = 0; m < 8; ++m) {
            const bool claimed = m & 1, forced = m & 2, hand = m & 4;
            int order = 0, noted = 0, asked = 0;
            const bool governed = SinkEntry(claimed, forced, [&] { noted = ++order; }, [&] { asked = ++order; return hand; });
            CHECK(noted == 1);
            CHECK(asked == ((claimed || forced) ? 0 : 2));
            CHECK(governed == (claimed || forced || hand));
        }
    }
    const Grant g98{ kMfo, 0x000211ED, 98 };
    Equip mine;   // the claimed conjure: the cast claim holds the hand, the product is live
    mine.handHeld = true; mine.live = true; mine.grant = g98;
    {   // review R1 of 188ad9ae, ch.15-only actor: MFO's bow is granted, the claim releases, the bow expires, and the AI
        // conjures the same bow. No ch.17, no force, no held hand: the sink leaves early, and the grant is gone all the same.
        Table t;
        Grant g{};
        CHECK(Sink(t, kActor, kBow, mine));
        CHECK(t.Honour(kActor, kBow, true, g) && g.castHandle == 98);
        CHECK(!Sink(t, kActor, kBow, Equip{}));              // the AI's own conjure, into empty hands: the early return
        CHECK(t.Size() == 0);
        CHECK(!t.Honour(kActor, kBow, true, g));             // the ch.15 0x0F asks with the new bow held: no grant
    }
    {   // conjured while unclaimed, a ch.15 / ch.17 claim arrives while that bow is held: its reads and its repeat equips
        // find nothing
        Table t;
        Grant g{};
        Sink(t, kActor, kBow, mine);
        Sink(t, kActor, kBow, Equip{});
        Equip later; later.claimed = true; later.heldNow = true; later.boundPath = false;
        CHECK(Sink(t, kActor, kBow, later));
        CHECK(!t.Honour(kActor, kBow, true, g));
    }
    {   // a repeat equip of the still-held bow (any path, governed or not) keeps the grant; another item's or another
        // actor's equip never touches it
        Table t;
        Grant g{};
        Sink(t, kActor, kBow, mine);
        Equip again; again.heldNow = true; again.boundPath = false;
        CHECK(!Sink(t, kActor, kBow, again));
        CHECK(t.Honour(kActor, kBow, true, g) && g.castHandle == 98);
        again.claimed = true;
        CHECK(Sink(t, kActor, kBow, again));
        CHECK(t.Honour(kActor, kBow, true, g));
        Sink(t, kActor, kSword, Equip{});
        Sink(t, kOther, kBow, Equip{});
        CHECK(t.Honour(kActor, kBow, true, g));
        CHECK(!t.NoteEquip(kActor, kBow, true));
        CHECK(t.NoteEquip(kActor, kBow, false));             // true = a grant was erased
        CHECK(!t.NoteEquip(kActor, kBow, false));
    }
    {   // a governed actor whose caller was not recovered (not the BoundItem path): the entry step still ends the grant
        Table t;
        Grant g{};
        Sink(t, kActor, kBow, mine);
        Equip lost; lost.claimed = true; lost.boundPath = false;
        CHECK(Sink(t, kActor, kBow, lost));
        CHECK(!t.Honour(kActor, kBow, true, g));
    }
    {   // review R2 of 188ad9ae: the claim ends while the worker runs. A read that still sees empty hands answers no and
        // costs nothing; a read that sees the bow, before the record after the worker, is honoured; so is every later one
        Table t;
        Grant g{};
        int   seen = 0;
        CHECK(Sink(t, kActor, kBow, mine, [&] {
            CHECK(!t.Honour(kActor, kBow, false, g));
            CHECK(t.Honour(kActor, kBow, true, g) && g.castHandle == 98);
            CHECK(!t.Honour(kActor, kBow, false, g));        // a slow reader whose hand read predates the equip
            ++seen;
        }));
        CHECK(seen == 1);
        CHECK(t.Honour(kActor, kBow, true, g) && g.castHandle == 98);
        // whatever dropped the grant while the worker ran, the record after it stands
        Table u;
        CHECK(Sink(u, kActor, kBow, mine, [&] { u.NoteEquip(kActor, kBow, false); }));
        CHECK(u.Honour(kActor, kBow, true, g));
    }
    {   // a re-record replaces (a new cast claim conjured the same bow)
        Table t;
        Grant g{};
        t.Record(kActor, kBow, Grant{ kMfo, 0x000211ED, 98 });
        t.Record(kActor, kBow, Grant{ kMfo, 0x000211ED, 140 });
        CHECK(t.Size() == 1);
        CHECK(t.Honour(kActor, kBow, true, g) && g.castHandle == 140);
    }
    {   // review F1 of 91c0e792: a governed actor's non-live conjure. The bow the claim conjured expires; the AI's own later conjure of the same base WEAP reaches the sink's BoundItem path with no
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
