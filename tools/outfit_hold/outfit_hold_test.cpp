// Host test of native/core/OutfitHold.h (the outfit seat: a conjured weapon keeps the hand). Needs no game and no
// CommonLib:
//   g++ -std=c++20 -Wall -Wextra -I native tools/outfit_hold/outfit_hold_test.cpp -o /path/outfit_hold_test && /path/outfit_hold_test
#include "core/OutfitHold.h"

#include <cstdio>
#include <cstring>

using namespace apmf::outfithold;

static int g_fail = 0;
#define CHECK(x) do { if (!(x)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static Owed Call(Form a_actor, std::uint64_t a_ms, bool a_a4 = true, std::size_t a_caller = 0) {
    Owed o{};
    o.actor = a_actor; o.npc = 0x00015D08; o.handle = 0x0010327E; o.sinceMs = a_ms; o.caller = static_cast<std::uint8_t>(a_caller);
    o.args[0] = true; o.args[1] = a_a4;
    return o;
}

int main() {
    constexpr Form kA = 0x00015D09, kB = 0x0009BCB0;

    {   // Decide: the whole table. InitLoadGame (row 3) passes whatever is held; every other caller, and one that is none of
        // the 12, waits exactly while a product is held or being conjured
        CHECK(kCallerCount == 12);
        CHECK(std::strcmp(kCallers[2].name, "InitLoadGame") == 0);
        for (std::size_t c = 0; c <= kUnknownCaller; ++c)
            for (int m = 0; m < 4; ++m) {
                const bool    held = m & 1, cast = m & 2;
                const Verdict v    = Decide(c, held, cast);
                if (c == 2) { CHECK(v == Verdict::kPassCaller); CHECK(!Holds(v)); continue; }
                CHECK(v == (held ? Verdict::kHoldHeld : cast ? Verdict::kHoldCast : Verdict::kPass));
                CHECK(Holds(v) == (held || cast));
            }
    }
    {   // Due: replayed only for a living, loaded actor with nothing conjured at stake
        Look ok{}; ok.resolves = ok.loaded = true;
        CHECK(Due(ok) == Fate::kReplay);
        Look l = ok; l.held = true;     CHECK(Due(l) == Fate::kWait);
        l = ok; l.casting = true;       CHECK(Due(l) == Fate::kWait);        // the next bow is on its way
        l = ok; l.loaded = false;       CHECK(Due(l) == Fate::kWait);        // unloaded: kept, not run and not lost
        l = ok; l.dead = true;          CHECK(Due(l) == Fate::kDropDead);
        l.held = true;                  CHECK(Due(l) == Fate::kDropDead);    // a corpse is never dressed, bow or not
        l.loaded = false;               CHECK(Due(l) == Fate::kDropDead);
        l = ok; l.resolves = false;     CHECK(Due(l) == Fate::kDropGone);
        CHECK(Due(Look{}) == Fate::kDropGone);
    }
    {   // the table: record, replace (newest arguments, first time, one entry), take once, clear
        Table t;
        Owed  o = Call(kA, 1000);
        CHECK(t.Record(o) && o.merged == 0 && t.Size() == 1);
        Owed n = Call(kA, 5000, false, 1);
        n.sawHeld = true;
        CHECK(t.Record(n) && n.merged == 1 && n.sinceMs == 1000 && t.Size() == 1);
        Owed third = Call(kA, 6000, true, 4);
        CHECK(t.Record(third) && third.merged == 2 && third.sawHeld);   // what an earlier hold saw is kept
        Owed other = Call(kB, 7000);
        CHECK(t.Record(other) && t.Size() == 2 && t.All().size() == 2);
        t.NoteHeld(kB);
        t.NoteHeld(0x1234);   // nobody's
        CHECK(t.Size() == 2);
        Owed got{};
        CHECK(t.Take(kA, got) && got.args[1] == true && got.caller == 4 && got.sinceMs == 1000 && got.merged == 2);
        CHECK(!t.Take(kA, got));                                        // replayed exactly once
        CHECK(t.Size() == 1);
        CHECK(t.Take(kB, got) && got.actor == kB && got.sawHeld);
        CHECK(t.Size() == 0);
        Owed again = Call(kA, 9000);
        CHECK(t.Record(again) && again.merged == 0 && again.sinceMs == 9000 && !again.sawHeld);   // a new hold starts over
        CHECK(t.Clear() == 1 && t.Size() == 0 && t.Clear() == 0);
        CHECK(!t.Take(kA, got));                                        // nothing crosses a load
    }
    {   // a full table refuses a NEW actor (the caller then runs the engine's call) and still replaces a known one
        Table t;
        for (Form i = 1; i <= Table::kMax; ++i) { Owed o = Call(i, i); CHECK(t.Record(o)); }
        Owed more = Call(0xFFFF, 1);
        CHECK(!t.Record(more));
        CHECK(t.Size() == Table::kMax);
        Owed known = Call(7, 1);
        CHECK(t.Record(known) && known.merged == 1);
    }
    {   // the Deck case of 2026-12-23, frame by frame: conjured at 0, the script's AddItem re-evaluation at 60, a second one
        // at 900 (a piece added by script), the bow ends at 60 s. Exactly one engine call comes out, at the end
        Table t;
        int   ran = 0;
        const auto engineAsks = [&](std::uint64_t ms, bool held, bool cast) {
            if (Holds(Decide(0, held, cast))) { Owed o = Call(kA, ms); CHECK(t.Record(o)); }
            else ++ran;
        };
        const auto frame = [&](Look l) {
            for (const auto& o : t.All()) {
                const Fate f = Due(l);
                Owed       x{};
                if (f != Fate::kWait && t.Take(o.actor, x) && f == Fate::kReplay) ++ran;
            }
        };
        Look bow{}; bow.resolves = bow.loaded = bow.held = true;
        engineAsks(60, true, true);
        for (int i = 0; i < 50; ++i) frame(bow);
        engineAsks(900, true, false);
        for (int i = 0; i < 3000; ++i) frame(bow);
        CHECK(ran == 0 && t.Size() == 1);                               // however long: no expiry
        Look away = bow; away.loaded = false;
        frame(away);
        CHECK(ran == 0 && t.Size() == 1);
        Look done = bow; done.held = false;
        frame(done);
        CHECK(ran == 1 && t.Size() == 0);
        frame(done);
        CHECK(ran == 1);
        engineAsks(70000, false, false);                                // nothing conjured: the engine's call as in the plain game
        CHECK(ran == 2 && t.Size() == 0);
    }

    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("outfit_hold: all checks passed\n");
    return 0;
}
