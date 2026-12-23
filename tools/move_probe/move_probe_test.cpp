// Host test of native/core/MoveProbeLogic.h ([Probe] bMoveProbe, P4 / P5 / P6). Needs no game and no CommonLib:
//   g++ -std=c++20 -O2 -Wall -Wextra -I native tools/move_probe/move_probe_test.cpp -o /path/t && /path/t
#include "core/MoveProbeLogic.h"

#include <cstdio>
#include <limits>
#include <string_view>

using namespace apmf::moveprobelogic;

static int g_fail = 0, g_n = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
static bool Near(float a, float b, float e = 0.05f) { return std::fabs(a - b) <= e; }

int main() {
    {   // P7: a line every 5 s of one unbroken stand; a walk, or another order, starts over
        StandClock c;
        CHECK(!c.Feed(true, 1, 0));
        CHECK(!c.Feed(true, 1, 4999));
        CHECK(c.Feed(true, 1, 5000) && c.StoodMs(5000) == 5000);
        CHECK(!c.Feed(true, 1, 5250));
        CHECK(!c.Feed(true, 1, 9999));
        CHECK(c.Feed(true, 1, 10000));
        CHECK(!c.Feed(false, 1, 14000) && c.StoodMs(14000) == 0);
        CHECK(!c.Feed(true, 1, 15001));                       // 5 s after the last line, but he had walked
        CHECK(c.Feed(true, 1, 20001) && c.StoodMs(20001) == 5000);
        CHECK(!c.Feed(true, 2, 25001));                       // another order: its own stand
        CHECK(c.Feed(true, 2, 30001));
    }
    {   // what the numbers say (Deck 2026-12-22 22:25: a skeleton 119 to 140 u away, attacks 0)
        CHECK(ReadStand(-1.0f, 141.0f, 40.0f, false) == StandRead::kNoFoe);
        CHECK(ReadStand(std::nanf(""), 141.0f, 40.0f, false) == StandRead::kNoFoe);
        CHECK(ReadStand(300.0f, 141.0f, 40.0f, true) == StandRead::kAttacking);
        CHECK(ReadStand(300.0f, 141.0f, 40.0f, false) == StandRead::kOutOfReach);
        CHECK(ReadStand(160.0f, 141.0f, 40.0f, false) == StandRead::kNearEdge);
        CHECK(ReadStand(119.0f, 141.0f, 40.0f, false) == StandRead::kHeldBack);
        CHECK(ReadStand(119.0f, 0.0f, 40.0f, false) == StandRead::kOutOfReach);   // no reach read: never "held back"
        CHECK(GroupValueCounts(0.5f, true) && !GroupValueCounts(0.5f, false) && !GroupValueCounts(1.0f, true));
    }
    {   // displacement against the point
        const V3 p{ 100, 0, 0 };
        Move m = MoveOf({ 0, 0, 0 }, { 40, 0, 0 }, p);
        CHECK(Near(m.total, 40) && Near(m.toward, 40) && Near(m.angle, 0));
        m = MoveOf({ 0, 0, 0 }, { -500, 0, 0 }, p);
        CHECK(Near(m.total, 500) && Near(m.toward, -500) && Near(m.angle, 180));
        m = MoveOf({ 0, 0, 0 }, { 0, 100, 0 }, p);
        CHECK(Near(m.toward, 100 - 141.42f) && Near(m.angle, 90));
        m = MoveOf(p, { 150, 0, 0 }, p);   // from the point itself: no direction to it
        CHECK(Near(m.toward, -50) && m.angle == -1.0f);
        CHECK(MoveOf({ 0, 0, 0 }, { 0.5f, 0, 0 }, p).angle == -1.0f);
        CHECK(AngleDeg({ std::numeric_limits<float>::quiet_NaN(), 0, 0 }, p) == -1.0f);
    }
    {   // a frame that measures nothing
        CHECK(Continuous(500, 400) && !Continuous(501, 0) && !Continuous(16, 401));
        CHECK(!Continuous(16, std::numeric_limits<float>::quiet_NaN()));
    }
    {   // caps: the reserve is only for the lines that matter
        Budget b;
        for (int i = 0; i < 3; ++i) CHECK(b.Take(3, 2, false));
        CHECK(!b.Take(3, 2, false) && b.dropped == 1);
        CHECK(b.Take(3, 2, true) && b.Take(3, 2, true) && !b.Take(3, 2, true));
        CHECK(b.used == 5 && b.dropped == 2);
        Times t;
        CHECK(t.Mean() == 0);
        t.Add(100); t.Add(300);
        CHECK(t.Mean() == 200 && t.max == 300 && t.n == 2);
    }
    {   // attacks out of the engine's attack states
        CHECK(NewAttack(0, 1) && NewAttack(0, 2) && NewAttack(0, 6) && NewAttack(0, 8));
        CHECK(!NewAttack(1, 1) && !NewAttack(1, 2) && !NewAttack(2, 3) && !NewAttack(3, 4) && !NewAttack(4, 5) && !NewAttack(5, 0));
        CHECK(NewAttack(4, 1) && NewAttack(5, 1) && NewAttack(3, 2) && NewAttack(5, 2) && NewAttack(2, 1));   // a chain
        CHECK(NewAttack(2, 6) && NewAttack(6, 1) && NewAttack(6, 2) && !NewAttack(6, 6));                     // bash
        CHECK(!NewAttack(8, 9) && !NewAttack(9, 10) && !NewAttack(10, 11) && !NewAttack(11, 12) && !NewAttack(12, 13) && !NewAttack(13, 14));
        CHECK(NewAttack(14, 8) && NewAttack(13, 8));
        CHECK(!NewAttack(15, 16) && !NewAttack(16, 17) && NewAttack(17, 15));
    }
    {   // the first step
        const V3  p{ 300, 0, 0 };
        FirstStep s;
        s.Feed({ 0, 0, 0 }, &p, 5);
        CHECK(!s.open && s.anyMs == 0);
        s.Begin({ 0, 0, 0 }, 1000);
        s.Feed({ 0, 0, 0 }, nullptr, 1000);
        CHECK(s.d0 < 0.0f);
        s.Feed({ 10, 0, 0 }, &p, 1100);
        CHECK(Near(s.d0, 300) && s.anyMs == 0 && s.closeMs == 0);
        s.Feed({ 24, 0, 0 }, &p, 1400);
        CHECK(s.anyMs == 401 && s.closeMs == 401);
        s.Feed({ 60, 0, 0 }, &p, 1500);
        CHECK(s.closeMs == 401);
        s.Begin({ 0, 0, 0 }, 1000);   // carried away first: 113 units, then he turns
        s.Feed({ -113, 0, 0 }, &p, 2000);
        CHECK(s.anyMs == 1001 && s.closeMs == 0 && Near(s.far - s.d0, 113));
        s.Feed({ -80, 0, 0 }, &p, 4000);
        CHECK(s.closeMs == 3001);
        s.Begin({ 0, 0, 0 }, 1000);   // a step in the very first frame is not "not yet"
        s.Feed({ 30, 0, 0 }, &p, 1000);
        CHECK(s.closeMs == 1);
    }
    {   // the step counts only after the engine was sent; one before it is kept apart
        const V3  p{ 146, 0, 0 };   // order #8 of 2026-12-15: 146 -> 110 unsent, sent at 0.73 s, then away
        FirstStep s;
        s.Begin({ 0, 0, 0 }, 1000);
        s.Feed({ 30, 0, 0 }, &p, 1500);
        CHECK(s.closeMs == 501 && s.Counted(false) == 0 && s.Early(false) == 501);
        CHECK(s.Counted(true) == 501 && s.Early(true) == 0);   // Free sends nobody
        s.Sent({ 36, 0, 0 });
        s.Feed({ 36, 0, 0 }, &p, 1730);
        CHECK(s.sent && s.Counted(false) == 0 && s.anyMs == 0 && s.Early(false) == 501 && Near(s.d0, 146));
        s.Feed({ -80, 0, 0 }, &p, 2500);
        CHECK(s.anyMs == 1501 && s.Counted(false) == 0 && Near(s.far - s.d0, 80));
        s.Sent({ -80, 0, 0 });   // once
        CHECK(s.anyMs == 1501 && s.Early(false) == 501);
        s.Feed({ -56, 0, 0 }, &p, 3000);
        CHECK(s.Counted(false) == 2001);
        s.Begin({ 0, 0, 0 }, 1000);   // 20 before, 10 after: no step yet; 24 after: a step
        s.Feed({ 20, 0, 0 }, &p, 1100);
        s.Sent({ 20, 0, 0 });
        s.Feed({ 30, 0, 0 }, &p, 1200);
        CHECK(s.Counted(false) == 0 && s.Early(false) == 0);
        s.Feed({ 44, 0, 0 }, &p, 1300);
        CHECK(s.Counted(false) == 301);
        s.Begin({ 0, 0, 0 }, 1000);   // sent before the point is known
        CHECK(!s.sent && s.earlyMs == 0);
        s.Sent({ 0, 0, 0 });
        s.Feed({ 0, 0, 0 }, nullptr, 1000);
        s.Feed({ 24, 0, 0 }, &p, 1100);
        CHECK(Near(s.d0, 146) && s.Counted(false) == 101);
    }
    {   // the next waypoint
        CHECK(NextNode(0.0f, 5) == 1 && NextNode(-0.5f, 5) == 1 && NextNode(std::numeric_limits<float>::quiet_NaN(), 5) == 1);
        CHECK(NextNode(0.5f, 5) == 1 && NextNode(1.0f, 5) == 2 && NextNode(2.0f, 5) == 3 && NextNode(2.9f, 5) == 3);
        CHECK(NextNode(3.5f, 5) == 4 && NextNode(4.0f, 5) == 4 && NextNode(1.0e30f, 5) == 4);
        CHECK(NextNode(0.0f, 1) == 0 && NextNode(0.7f, 1) == 0 && NextNode(3.0f, 1) == 0 && NextNode(0.0f, 0) == 0);
        CHECK(NextNode(0.0f, 2) == 1);
    }
    {   // a followed path is read again; its updates by answer
        CHECK(!RereadDue(1999, 1000) && RereadDue(2000, 1000) && !RereadDue(500, 1000));
        AnswerCounts c;
        for (const int a : { 1, 1, 2, 2, 2, -1, 0, 3, kAnswerUnread }) c.Add(a);
        CHECK(c.searching == 2 && c.following == 3 && c.gone == 1 && c.noPath == 1 && c.other == 2);
    }
    {   // whose record it is
        CHECK(OwnerOf(0, 7, true) == Owner::kSame && OwnerOf(7, 0, false) == Owner::kSame && OwnerOf(7, 7, true) == Owner::kSame);
        CHECK(OwnerOf(7, 8, true) == Owner::kTakenWithOrder && OwnerOf(7, 8, false) == Owner::kTakenNoOrder);
    }
    {   // the controller's answer
        CHECK(AnswerFails(-1) && AnswerFails(0) && !AnswerFails(1) && !AnswerFails(2) && !AnswerFails(3) && !AnswerFails(kAnswerUnread));
        CHECK(std::string_view(AnswerText(-1, true)) != AnswerText(-1, false));
    }
    std::printf(g_fail ? "move_probe: %d FAILED of %d\n" : "move_probe: PASS (%d failed of %d)\n", g_fail, g_n);
    return g_fail != 0;
}
