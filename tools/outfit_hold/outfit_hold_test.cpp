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
    o.actor = a_actor; o.handle = 0x0010327E; o.sinceMs = a_ms; o.caller = static_cast<std::uint8_t>(a_caller);
    o.args[0] = true; o.args[1] = a_a4;
    return o;
}

int main() {
    constexpr Form kA = 0x00015D09, kB = 0x0009BCB0;

    {   // Decide: the whole table, row by row and name by name. InitLoadGame passes whatever is held, and so do the two that
        // have stripped the actor before they call; every other caller, and one that is none of the 12, waits exactly while a
        // product is held or being conjured
        constexpr struct { const char* name; bool passes; } kWant[] = {
            { "InitWornForm", false },         { "ResetInventory", true },     { "InitLoadGame", true },
            { "sleep outfit change", false },  { "AI update case 0x22", false }, { "AI update case 7", false },
            { "AI update case 7 (2)", false }, { "AI update case 3", false },  { "AIProcess 40083", false },
            { "AIProcess 40088", false },      { "console SetLevel", true },   { "reference pass 35498", false },
        };
        CHECK(kCallerCount == 12 && std::size(kWant) == 12);
        for (std::size_t c = 0; c < kCallerCount; ++c) CHECK(std::strcmp(kCallers[c].name, kWant[c].name) == 0 && kCallers[c].alwaysPass == kWant[c].passes);
        for (std::size_t c = 0; c <= kUnknownCaller; ++c)
            for (int m = 0; m < 4; ++m) {
                const bool    held = m & 1, cast = m & 2;
                const Verdict v    = Decide(c, held, cast);
                if (c < kCallerCount && kWant[c].passes) { CHECK(v == Verdict::kPassCaller); CHECK(!Holds(v)); continue; }
                CHECK(v == (held ? Verdict::kHoldHeld : cast ? Verdict::kHoldCast : Verdict::kPass));
                CHECK(Holds(v) == (held || cast));
            }
    }
    {   // Due: replayed only for a living, loaded actor with nothing conjured at stake
        Look ok{}; ok.resolves = ok.loaded = true;
        const auto Due = [](const Look& a_l) { return apmf::outfithold::Due(a_l, Seat::kOwnUpdate); };
        CHECK(Due(ok) == Fate::kReplay);
        Look l = ok; l.held = true;     CHECK(Due(l) == Fate::kWait);
        l = ok; l.casting = true;       CHECK(Due(l) == Fate::kWait);        // the next bow is on its way
        l = ok; l.loaded = false;       CHECK(Due(l) == Fate::kWait);        // unloaded: kept, not run and not lost
        l = ok; l.dead = true;          CHECK(Due(l) == Fate::kDropDead);
        l.held = true;                  CHECK(Due(l) == Fate::kDropDead);    // a corpse is never dressed, bow or not
        l.loaded = false;               CHECK(Due(l) == Fate::kDropDead);
        l = ok; l.resolves = false;     CHECK(Due(l) == Fate::kDropGone);
        CHECK(Due(Look{}) == Fate::kDropGone);
        // at a save the same answers; from the player's update (engine jobs run beside it) a call is dropped or left, never made
        for (int m = 0; m < 32; ++m) {
            Look x{}; x.resolves = m & 1; x.dead = m & 2; x.loaded = m & 4; x.held = m & 8; x.casting = m & 16;
            CHECK(apmf::outfithold::Due(x, Seat::kSave) == Due(x));
            const Fate p = apmf::outfithold::Due(x, Seat::kPump);
            CHECK(p != Fate::kReplay);
            CHECK(p == (Due(x) == Fate::kReplay ? Fate::kWait : Due(x)));
        }
    }
    {   // a conjured weapon is on its way only while the claim's driven form is in a hand or being cast: an idle claim holds
        // nothing, however long it lives
        constexpr Form kSpell = 0x000211ED, kProxy = 0xFF000812, kSword = 0x00012EB7;
        CHECK(!OnItsWay(true, kSpell, {}));
        CHECK(!OnItsWay(true, kSpell, { { kSword, 0 }, { 0, 0 } }));
        CHECK(!OnItsWay(true, kSpell, { { kSword, 0 }, { 0, kProxy } }));     // another spell
        for (int i = 0; i < 2; ++i) {
            Hands h{};
            h.object[i] = kSpell;
            CHECK(OnItsWay(true, kSpell, h));                                  // drawn, not cast yet
            CHECK(!OnItsWay(false, kSpell, h));                                // the spell conjures nothing
            CHECK(!OnItsWay(true, kProxy, h));
            h           = {};
            h.casting[i] = kSpell;
            CHECK(OnItsWay(true, kSpell, h));                                  // being cast, the hand shown empty
        }
        CHECK(!OnItsWay(true, 0, {}));                                         // no form is not "both hands empty"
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
        const auto see = [&](Form a) { Owed s{}; s.actor = a; t.Find(a, s); return s; };
        CHECK(see(kA).serial != see(kB).serial && !t.Find(0x1234, got));
        const Owed seenA = see(kA);
        CHECK(t.Take(seenA, got) && got.args[1] == true && got.caller == 4 && got.sinceMs == 1000 && got.merged == 2);
        CHECK(!t.Take(seenA, got));                                     // replayed exactly once
        CHECK(t.Size() == 1);
        CHECK(t.Take(see(kB), got) && got.actor == kB && got.sawHeld);
        CHECK(t.Size() == 0);
        Owed again = Call(kA, 9000);
        CHECK(t.Record(again) && again.merged == 0 && again.sinceMs == 9000 && !again.sawHeld);   // a new hold starts over
        CHECK(t.Clear() == 1 && t.Size() == 0 && t.Clear() == 0);
        CHECK(!t.Take(again, got));                                     // nothing crosses a load
    }
    {   // looked at (the bow is gone: replay), then a worker holds a NEWER call for the next bow, then the take: the newer one
        // is not consumed on the look at the older one
        Table t;
        Owed  first = Call(kA, 1000);
        CHECK(t.Record(first));
        Owed seen{}, got{};
        CHECK(t.Find(kA, seen));
        Owed newer = Call(kA, 1500, false, 1);
        CHECK(t.Record(newer) && newer.serial != seen.serial);
        CHECK(!t.Take(seen, got) && t.Size() == 1);
        CHECK(t.Find(kA, seen) && t.Take(seen, got) && got.args[1] == false && t.Size() == 0);
        // the same after the older one was taken, or forgotten at a load: a serial names one hold for the whole run
        Table u;
        Owed  a = Call(kA, 2000), b = Call(kA, 3000);
        CHECK(u.Record(a) && u.Clear() == 1 && u.Record(b) && !u.Take(a, got) && u.Size() == 1);
    }
    {   // a call that runs answers for the older one still owed: that one is not made afterwards. Another actor's stays
        Table t;
        Owed  o = Call(kA, 1000), other = Call(kB, 1000), old{};
        CHECK(t.Enter(Verdict::kHoldHeld, o, old) == Entry::kWaits && t.Enter(Verdict::kHoldCast, other, old) == Entry::kWaits);
        Owed now = Call(kA, 4000, false, 1);
        CHECK(t.Enter(Verdict::kPassCaller, now, old) == Entry::kRunsNewest && old.sinceMs == 1000 && old.serial == o.serial);
        CHECK(t.Size() == 1 && !t.Find(kA, old) && t.Find(kB, old));
        CHECK(t.Enter(Verdict::kPass, now, old) == Entry::kRuns && t.Size() == 1);
        CHECK(t.Enter(Verdict::kPass, other, old) == Entry::kRunsNewest && t.Size() == 0);
        for (Form i = 1; i <= Table::kMax; ++i) { Owed x = Call(i, i); CHECK(t.Record(x)); }
        Owed more = Call(0xFFFF, 1);
        CHECK(t.Enter(Verdict::kHoldHeld, more, old) == Entry::kRunsFull && t.Size() == Table::kMax);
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
            Owed o = Call(kA, ms), old{};
            if (t.Enter(Decide(0, held, cast), o, old) != Entry::kWaits) ++ran;
        };
        const auto frame = [&](Look l) {
            for (const auto& o : t.All()) {
                const Fate f = Due(l, Seat::kOwnUpdate);
                Owed       x{};
                if (f != Fate::kWait && t.Take(o, x) && f == Fate::kReplay) ++ran;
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
