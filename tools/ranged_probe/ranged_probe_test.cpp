// Host test of native/core/RangedProbeLogic.h ([Probe] bRangedShot) and of the shared leaf lists in
// native/core/MoveProbeLogic.h. Needs no game and no CommonLib:
//   g++ -std=c++20 -Wall -Wextra -I native tools/ranged_probe/ranged_probe_test.cpp -o /path/ranged_probe_test && /path/ranged_probe_test
#include "core/MoveProbeLogic.h"
#include "core/RangedProbeLogic.h"

#include <cstdio>

using namespace apmf::rangedprobelogic;

static int g_fail = 0;
#define CHECK(x) do { if (!(x)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

int main() {
    // how a run ended
    for (int m = 0; m < 16; ++m) {
        const bool denied = m & 1, started = m & 2, released = m & 4, timedOut = m & 8;
        const End  e = EndOf(denied, started, released, timedOut);
        CHECK(e == (denied ? End::kDenied : !started ? End::kNoStart : released ? End::kReleased : timedOut ? End::kTimedOut : End::kNoRelease));
        CHECK(static_cast<std::size_t>(e) < kEnds);
        CHECK(EndText(e)[0] != '?');
    }
    {   // the leaf's own 10 s: its frame says nothing is waited for although the bow was drawn
        CHECK(TimedOut({ 50.0f, 0.0f, 40.0f, true }));
        CHECK(!TimedOut({ 50.0f, 0.25f, 40.0f, true }));    // still asking when something else ended the run
        CHECK(!TimedOut({ 0.0f, 0.0f, kNever, true }));     // never drawn
        CHECK(!TimedOut({ 50.0f, 0.0f, 40.0f, false }));    // not read
        CHECK(!TimedOut(Frame{}));
        // an arrow, then the time ran out (the cancel cleared the release mark): not "never released"
        CHECK(EndOf(false, true, false, TimedOut({ 50.0f, 0.0f, 40.0f, true })) == End::kTimedOut);
    }
    {   // the aim controller's memory of its last path test
        CHECK(PathOf(0x000, kNever) == Path::kClear);
        CHECK(PathOf(0x000, 0.0f) == Path::kBlocked);
        CHECK(PathOf(0x120, 812.5f) == Path::kBlocked);
        CHECK(PathOf(0x200, 812.5f) == Path::kSkipped);
        CHECK(PathOf(0x240, kNever) == Path::kSkipped);
    }
    {   // the yaw: 0 = north (+y), clockwise, the short way round
        const float deg = 3.14159265f / 180.0f;
        CHECK(std::fabs(HeadingOff({ 0, 0, 0 }, { 0, 100, 0 }, 0.0f)) < 0.01f);
        CHECK(std::fabs(HeadingOff({ 0, 0, 0 }, { 100, 0, 50 }, 0.0f) - 90.0f) < 0.01f);
        CHECK(std::fabs(HeadingOff({ 0, 0, 0 }, { 100, 0, 0 }, 90.0f * deg)) < 0.01f);
        CHECK(std::fabs(HeadingOff({ 5, 5, 0 }, { 5, 105, 0 }, 350.0f * deg) - 10.0f) < 0.01f);
        CHECK(kHeadingMax == 15.0f);
    }
    {   // an actor whose leaf is refused every 125 ms for a minute: at most one line a second, every end counted once
        ShotLines     s;
        std::uint32_t lines = 0, counted = 0;
        for (std::uint64_t t = 5000; t < 65000; t += 125)
            if (s.Feed(End::kNoStart, t)) {
                ++lines;
                counted += s.since[static_cast<std::size_t>(End::kNoStart)];
                s.Printed();
            }
        CHECK(lines == 60);
        CHECK(counted + s.since[static_cast<std::size_t>(End::kNoStart)] == 480);
    }
    {   // the first line comes at once, also at time 0; a release prints nothing and is counted
        ShotLines s;
        CHECK(!s.Feed(End::kReleased, 0));
        CHECK(s.Feed(End::kNoRelease, 0));
        CHECK(s.since[static_cast<std::size_t>(End::kReleased)] == 1);
        s.Printed();
        CHECK(!s.Feed(End::kDenied, 999));
        CHECK(s.Feed(End::kDenied, 1000));
        CHECK(s.since[static_cast<std::size_t>(End::kDenied)] == 2);
    }
    {   // four YES and no arrow: the line says what is left, and only then
        CHECK(OpenText(End::kNoRelease, true, true, true, true, true)[0] != '\0');
        CHECK(OpenText(End::kTimedOut, true, true, true, true, true)[0] == '\0');
        for (int i = 0; i < 5; ++i) CHECK(OpenText(End::kNoRelease, i != 0, i != 1, i != 2, i != 3, i != 4)[0] == '\0');
        // a timed-out bow that was armed again shows by its length
        CHECK(LongText(End::kNoRelease, 10001)[0] != '\0' && LongText(End::kNoRelease, 10000)[0] == '\0');
        CHECK(LongText(End::kNoStart, 20000)[0] == '\0');
    }
    {   // who changed the distance
        Split s = SplitOf({ 0, 0, 0 }, { 1000, 0, 0 }, { -100, 0, 0 }, { 1000, 0, 0 }, 250);
        CHECK(s.ok && std::fabs(s.self + 100.0f) < 0.01f && std::fabs(s.foe) < 0.01f);     // he walked away
        s = SplitOf({ 0, 0, 0 }, { 1000, 0, 0 }, { 0, 0, 0 }, { 1200, 0, 0 }, 250);
        CHECK(s.ok && std::fabs(s.foe + 200.0f) < 0.01f && std::fabs(s.self) < 0.01f);     // the foe did
        s = SplitOf({ 0, 0, 0 }, { 1000, 0, 0 }, { 50, 0, 0 }, { 1200, 0, 0 }, 250);
        CHECK(s.ok && std::fabs(s.foe + s.self + 150.0f) < 0.01f && s.self > 0.0f);        // the parts add up
        CHECK(!SplitOf({ 0, 0, 0 }, { 1000, 0, 0 }, { 900, 0, 0 }, { 1000, 0, 0 }, 250).ok);   // a teleport
        CHECK(!SplitOf({ 0, 0, 0 }, { 1000, 0, 0 }, { 0, 0, 0 }, { 1900, 0, 0 }, 250).ok);     // the foe's teleport
        CHECK(!SplitOf({ 0, 0, 0 }, { 1000, 0, 0 }, { 0, 0, 0 }, { 1000, 0, 0 }, 5000).ok);    // a gap
        Moved m;
        m.Add(-30.0f); m.Add(10.0f); m.Add(-5.0f);
        CHECK(m.toward == 10.0f && m.away == 35.0f && m.Any() && !Moved{}.Any());
    }
    {   // the one reader of a leaf's kind, on catalogue names
        using namespace apmf::moveprobelogic;
        CHECK(LeafKindOf("CombatBehaviorRangedAttack") == kLeafAttack);
        CHECK(LeafKindOf("CombatBehaviorAttackFromCover") == (kLeafMove | kLeafAttack));
        CHECK(LeafKindOf("CombatBehaviorMaintainOptimalRange") == kLeafMove);
        CHECK(LeafKindOf("CombatBehaviorFlee<float>") == kLeafMove);
        CHECK(LeafKindOf("CombatBehaviorFollowPath<AcquireWeapon>") == kLeafMove);
        CHECK(LeafKindOf("CombatBehaviorForceFail") == 0);
        CHECK(LeafKindOf("") == 0);
    }

    if (g_fail) { std::printf("%d failure(s)\n", g_fail); return 1; }
    std::printf("ranged_probe: all checks passed\n");
    return 0;
}
