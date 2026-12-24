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
    for (int m = 0; m < 8; ++m) {
        const bool denied = m & 1, started = m & 2, released = m & 4;
        const End  e = EndOf(denied, started, released);
        CHECK(e == (denied ? End::kDenied : !started ? End::kNoStart : released ? End::kReleased : End::kNoRelease));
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
    {   // who changed the distance
        Split s = SplitOf({ 0, 0, 0 }, { 1000, 0, 0 }, { -100, 0, 0 }, { 1000, 0, 0 }, 250);
        CHECK(s.ok && std::fabs(s.self + 100.0f) < 0.01f && std::fabs(s.foe) < 0.01f);     // he walked away
        s = SplitOf({ 0, 0, 0 }, { 1000, 0, 0 }, { 0, 0, 0 }, { 1200, 0, 0 }, 250);
        CHECK(s.ok && std::fabs(s.foe + 200.0f) < 0.01f && std::fabs(s.self) < 0.01f);     // the foe did
        s = SplitOf({ 0, 0, 0 }, { 1000, 0, 0 }, { 50, 0, 0 }, { 1200, 0, 0 }, 250);
        CHECK(s.ok && std::fabs(s.foe + s.self + 150.0f) < 0.01f && s.self > 0.0f);        // the parts add up
        CHECK(!SplitOf({ 0, 0, 0 }, { 1000, 0, 0 }, { 900, 0, 0 }, { 1000, 0, 0 }, 250).ok);   // a teleport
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
