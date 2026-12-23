// Host test of native/core/MoveOrderLogic.h (the strict movement order, ABI v48). Needs no game and no CommonLib:
//   g++ -std=c++20 -O2 -pthread -Wall -Wextra -I native tools/move_order/move_order_test.cpp -o /path/t && /path/t
#include "core/MoveOrderLogic.h"
#include "core/MoveSuppressLogic.h"

#include <cstdio>
#include <limits>
#include <memory>
#include <thread>
#include <vector>

using namespace APMF_API;
using namespace apmf::movelogic;

static int g_fail = 0, g_n = 0;
#define CHECK(x) do { ++g_n; if (!(x)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static APMF_MoveOrder Ord(std::uint32_t a_mode) {
    APMF_MoveOrder o{};
    o.size = sizeof(o);
    o.mode = a_mode;
    return o;
}
template <class F>
static std::uint32_t V(std::uint32_t a_mode, F a_edit, std::uint32_t a_caps = kMoveCaps_Strict, float a_r = 64.0f) {
    auto  o = Ord(a_mode);
    Order out;
    a_edit(o);
    return Validate(&o, a_r, a_caps, out);
}

int main() {
    constexpr float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    {   // Validation: one named result each.
        Order out;
        CHECK(Validate(nullptr, 64, 0, out) == kMoveOrder_BadSize);
        CHECK(V(kMove_Stand, [](auto& o) { o.size = 60; }) == kMoveOrder_BadSize);
        CHECK(V(kMove_Stand, [](auto& o) { o.size = 96; }) == kMoveOrder_Ok);
        CHECK(V(6, [](auto&) {}) == kMoveOrder_BadMode);
        CHECK(V(kMove_Disengage, [](auto&) {}, ~0u) == kMoveOrder_ModeNotServed);
        CHECK(V(kMove_Path, [](auto& o) { o.waypointCount = 2; }) == kMoveOrder_ModeNotServed);
        CHECK(V(kMove_Stand, [](auto& o) { o.flags = kMove_NoDodge; }, ~0u) == kMoveOrder_BadFlags);
        CHECK(V(kMove_Stand, [](auto& o) { o.flags = kMove_HoldAttacks; }, ~0u) == kMoveOrder_BadFlags);
        CHECK(V(kMove_Stand, [](auto& o) { o.flags = 1u << 9; }, ~0u) == kMoveOrder_BadFlags);
        CHECK(V(kMove_Stand, [](auto& o) { o.flags = kMove_AttackInPlace; }) == kMoveOrder_BadFlags);
        CHECK(V(kMove_Stand, [](auto& o) { o.flags = kMove_AttackInPlace; }, kMoveCaps_AttackInPlace) == kMoveOrder_Ok);
        CHECK(V(kMove_Stand, [](auto& o) { o.faceTarget = 1; }) == kMoveOrder_BadFlags);
        CHECK(V(kMove_Stand, [](auto& o) { o.reserved[4] = 1; }) == kMoveOrder_BadFlags);
        CHECK(V(kMove_Stand, [](auto& o) { o.arriveR = 7.9f; }) == kMoveOrder_BadRadii);
        CHECK(V(kMove_Stand, [](auto& o) { o.leashR = 23.0f; }) == kMoveOrder_BadRadii);
        CHECK(V(kMove_Stand, [=](auto& o) { o.leashR = inf; }) == kMoveOrder_BadRadii);
        CHECK(V(kMove_Stand, [=](auto& o) { o.arriveR = nan; }) == kMoveOrder_BadRadii);
        CHECK(V(kMove_Stand, [](auto& o) { o.leashR = -5.0f; }) == kMoveOrder_BadRadii);
        CHECK(V(kMove_Stand, [=](auto& o) { o.pos[2] = nan; }) == kMoveOrder_BadPoint);
        CHECK(V(kMove_Stand, [](auto& o) { o.pos[0] = 4100000.0f; }) == kMoveOrder_BadPoint);
        CHECK(V(kMove_Stand, [](auto& o) { o.waypointCount = 2; }) == kMoveOrder_BadWaypoint);
        CHECK(V(kMove_Path, [](auto& o) { o.waypointCount = 8; }, ~0u) == kMoveOrder_BadWaypoint);
        CHECK(V(kMove_Path, [](auto& o) { o.waypointCount = 3; o.waypointIndex = 3; }, ~0u) == kMoveOrder_BadWaypoint);
        auto o = Ord(kMove_GoTo);
        CHECK(Validate(&o, 64, 0, out) == kMoveOrder_Ok && out.leashR == 64.0f && out.arriveR == 24.0f);
        WaypointSeq s;
        CHECK(!s.Accept(1, 3));                                        // no start
        CHECK(s.Accept(0, 3) && !s.Accept(2, 3));                      // gap
        CHECK(!s.Accept(0, 8));                                        // more than 7
        CHECK(s.Accept(1, 3) && !s.Accept(1, 3) && !s.Complete());     // repeat
        CHECK(!s.Accept(2, 4) && s.Accept(2, 3) && s.Complete());      // wrong count, then whole
    }
    const Order stand{ kMove_Stand, 0, 64.0f, 24.0f };
    {   // Stand.
        Runtime r;
        CHECK(Step(stand, r, 100.0f, 1) == Pick::kTravel && r.phase == kMovePhase_Travelling);
        CHECK(Step(stand, r, 40.0f, 2) == Pick::kTravel && r.phase == kMovePhase_Travelling);   // inside the leash, not arrived
        CHECK(Step(stand, r, 24.0f, 3) == Pick::kStand && r.phase == kMovePhase_Standing && r.phaseSinceMs == 3);
        CHECK(Step(stand, r, 64.0f, 4) == Pick::kStand && r.displacedCount == 0);
        CHECK(Step(stand, r, 64.5f, 5) == Pick::kTravel && r.phase == kMovePhase_Returning && r.displacedCount == 1);
        CHECK(Step(stand, r, 50.0f, 6) == Pick::kTravel && r.phase == kMovePhase_Returning);
        CHECK(Step(stand, r, 10.0f, 7) == Pick::kStand && r.arrivedCount == 0);
        Runtime in;
        CHECK(Step(stand, in, 20.0f, 1) == Pick::kStand && in.phase == kMovePhase_Standing);
        int flips = 0;
        for (int i = 0; i < 1000; ++i) {   // held half way between the radii
            const auto before = in.phase;
            if (Step(stand, in, 44.0f, 2 + i) != Pick::kStand || in.phase != before) ++flips;
        }
        CHECK(flips == 0);
        for (const auto ph : { kMovePhase_Yielded, kMovePhase_NotCarried }) {   // back: by distance, no history
            Runtime b;
            b.phase = ph;
            CHECK(Step(stand, b, 30.0f, 9) == Pick::kTravel && b.phase == kMovePhase_Travelling);
            b.phase = ph;
            CHECK(Step(stand, b, 5.0f, 9) == Pick::kStand);
        }
        Runtime n;
        CHECK(Step(stand, n, nan, 1) == Pick::kTravel);
        Runtime f;
        CHECK(Step(Order{ kMove_Free, 0, 64, 24 }, f, 500.0f, 1) == Pick::kOrig && f.phase == kMovePhase_Pending);
        CHECK(Step(Order{ kMove_Disengage, 0, 64, 24 }, f, 500.0f, 1) == Pick::kOrig);
    }
    {   // Short stop: two ended returns without progress.
        Runtime r;
        CHECK(Step(stand, r, 200.0f, 1) == Pick::kTravel && r.refDist == 200.0f);
        CHECK(Step(stand, r, 120.0f, 2) == Pick::kTravel && r.shortEnds == 0);                // an update pick counts nothing
        CHECK(Step(stand, r, 40.0f, 3, true) == Pick::kTravel && r.shortEnds == 0);           // ended, but it brought him nearer
        CHECK(Step(stand, r, 39.0f, 4, true) == Pick::kTravel && r.shortEnds == 1);
        CHECK(Step(stand, r, 39.0f, 5) == Pick::kTravel && r.shortEnds == 1);
        CHECK(Step(stand, r, 38.0f, 6, true) == Pick::kStand && r.phase == kMovePhase_Standing && r.stopError == 38.0f && r.shortStops == 1);
        CHECK(Step(stand, r, 64.0f, 7, true) == Pick::kStand && r.shortEnds == 0);            // standing: entered again, counts nothing
        CHECK(Step(stand, r, 70.0f, 8) == Pick::kTravel && r.phase == kMovePhase_Returning && r.stopError == 0.0f && r.refDist == 70.0f);
        CHECK(Step(stand, r, 69.0f, 9, true) == Pick::kTravel);
        // P-B: outside the leash a short stop is a ShortPath BLOCK (counted): Blocked, 1 s back-off
        CHECK(Step(stand, r, 69.0f, 10, true) == Pick::kStand && r.phase == kMovePhase_Blocked && r.shortHolds == 1 && r.stopError == 0.0f &&
              r.blockedCount == 1 && r.lastBlockWhy == kMoveBlock_ShortPath && r.retryAtMs == 1010);
        CHECK(Step(stand, r, 69.0f, 1009) == Pick::kStand && r.phase == kMovePhase_Blocked);   // the back-off
        CHECK(Step(stand, r, 69.0f, 1010) == Pick::kTravel && r.phase == kMovePhase_Travelling && r.shortEnds == 0 && r.refDist == 69.0f);
        CHECK(Step(stand, r, 69.0f, 1011, true) == Pick::kTravel && Step(stand, r, 69.0f, 1012, true) == Pick::kStand && r.shortHolds == 2 &&
              r.blockedCount == 2);
        CHECK(Step(stand, r, 20.0f, 1013) == Pick::kStand && r.phase == kMovePhase_Blocked);     // inside the back-off he stands, Blocked
        CHECK(Step(stand, r, 20.0f, 2012) == Pick::kStand && r.phase == kMovePhase_Standing && r.blockN == 0);   // then arrived: the ring empties
        Runtime e;   // exactly the leash is inside, progress of exactly 8 counts
        Step(stand, e, 72.0f, 1);
        CHECK(Step(stand, e, 64.0f, 2, true) == Pick::kTravel && e.shortEnds == 0);
        CHECK(Step(stand, e, 64.0f, 3, true) == Pick::kTravel && Step(stand, e, 64.0f, 4, true) == Pick::kStand && e.stopError == 64.0f);
        Runtime q;   // a NaN distance never stands by a short stop
        Step(stand, q, nan, 1);
        Step(stand, q, nan, 2, true);
        CHECK(Step(stand, q, nan, 3, true) == Pick::kStand && q.phase == kMovePhase_Blocked && q.shortStops == 0 && q.blockedCount == 1);
        Runtime y;   // the back-off survives a NotCarried interlude (he was blocked), then a fresh try by distance
        Step(stand, y, 90.0f, 1);
        Step(stand, y, 90.0f, 2, true);
        CHECK(Step(stand, y, 90.0f, 3, true) == Pick::kStand && y.phase == kMovePhase_Blocked);
        y.phase = kMovePhase_NotCarried;
        CHECK(Step(stand, y, 90.0f, 4) == Pick::kStand && y.phase == kMovePhase_Blocked);
        CHECK(Step(stand, y, 90.0f, 1003) == Pick::kTravel && y.phase == kMovePhase_Travelling);
        Runtime z;   // a short path while his body is busy: an EXCUSED block, retried at once, never counted
        Step(stand, z, 90.0f, 1);
        Step(stand, z, 90.0f, 2, true);
        CHECK(Step(stand, z, 90.0f, 3, true, true) == Pick::kTravel && z.phase == kMovePhase_Travelling && z.excusedBlocks == 1 &&
              z.blockedCount == 0 && z.retryAtMs == 0 && z.lastBlockWhy == kMoveBlock_ShortPath);
    }
    {   // Review F1 of c476a91: an end M3 counted during an uncarried stretch is the engine's own path. The picks are driven
        // as core/MoveOrder.cpp DecideNow does: returnSeen caught up on every carried pick, lastPick read before it is
        // stored; the uncarried branch stores Pick::kOrig / kDenyOnly (and the Yielded / NotCarried phase) and never syncs.
        std::uint32_t done = 0, seen = 0, last = static_cast<std::uint32_t>(Pick::kOrig);
        auto carried = [&](Runtime& a_r, float a_d, std::uint64_t a_t) {
            const std::uint32_t was = seen;
            seen = done;
            const Pick p = Step(stand, a_r, a_d, a_t, ReturnEnded(was, done, last));
            last = static_cast<std::uint32_t>(p);
            return p;
        };
        auto uncarried = [&](Runtime& a_r, Pick a_none, std::uint32_t a_phase) {
            a_r.phase = a_phase;
            last      = static_cast<std::uint32_t>(a_none);
        };
        Runtime u;   // inside the leash: stale end + one real end would have short-stopped him at 50
        CHECK(carried(u, 80.0f, 1) == Pick::kTravel);
        uncarried(u, Pick::kOrig, kMovePhase_NotCarried);
        ++done;   // the engine's own return path ended while he was NotCarried
        CHECK(carried(u, 50.0f, 2) == Pick::kTravel && u.shortEnds == 0 && seen == done);   // stale: no end, the copy caught up
        ++done;   // our Travel's path ends once: one end, no short stop
        CHECK(carried(u, 50.0f, 3) == Pick::kTravel && u.shortEnds == 1 && u.shortStops == 0 && u.phase == kMovePhase_Travelling);
        ++done;   // the second real end stops him short, as before
        CHECK(carried(u, 50.0f, 4) == Pick::kStand && u.shortStops == 1 && u.stopError == 50.0f);
        Runtime w;   // outside the leash: stale end + one real end would have counted a ShortPath block
        done = seen = 0;
        last = static_cast<std::uint32_t>(Pick::kOrig);
        CHECK(carried(w, 200.0f, 1) == Pick::kTravel);
        uncarried(w, Pick::kDenyOnly, kMovePhase_Yielded);
        done += 3;   // engine-picked return paths ended during the Yielded stretch
        CHECK(carried(w, 200.0f, 2) == Pick::kTravel && w.shortEnds == 0 && w.phase == kMovePhase_Travelling);
        ++done;
        CHECK(carried(w, 200.0f, 3) == Pick::kTravel && w.shortEnds == 1 && w.blockedCount == 0 && w.shortHolds == 0);
        ++done;   // the second real end is a counted ShortPath block, as before
        CHECK(carried(w, 200.0f, 4) == Pick::kStand && w.blockedCount == 1 && w.shortHolds == 1 && w.lastBlockWhy == kMoveBlock_ShortPath);
        // an end counts only after our Travel pick, and only once
        CHECK(!ReturnEnded(0, 1, static_cast<std::uint32_t>(Pick::kOrig)) && !ReturnEnded(0, 1, static_cast<std::uint32_t>(Pick::kDenyOnly)) &&
              !ReturnEnded(0, 1, static_cast<std::uint32_t>(Pick::kStand)) && ReturnEnded(0, 1, static_cast<std::uint32_t>(Pick::kTravel)) &&
              !ReturnEnded(1, 1, static_cast<std::uint32_t>(Pick::kTravel)));
        // M3's status-5 block counts only after our Travel pick
        CHECK(TravelOwned(static_cast<std::uint32_t>(Pick::kTravel)) && !TravelOwned(static_cast<std::uint32_t>(Pick::kOrig)) &&
              !TravelOwned(static_cast<std::uint32_t>(Pick::kDenyOnly)) && !TravelOwned(static_cast<std::uint32_t>(Pick::kStand)));
    }
    {   // Blocks (H-M1 P-B): back-off, three counted in 10 s without progress = Unreachable, excused never count.
        Runtime a;   // back-off holds Stand for exactly kBlockBackoffMs
        Step(stand, a, 200.0f, 0);
        CHECK(!Block(a, 200.0f, 100, kMoveBlock_PathBuild, false) && a.phase == kMovePhase_Blocked && a.retryAtMs == 1100);
        CHECK(Step(stand, a, 200.0f, 1099) == Pick::kStand && a.phase == kMovePhase_Blocked);
        CHECK(Step(stand, a, 200.0f, 1100) == Pick::kTravel && a.phase == kMovePhase_Travelling);
        Runtime u;   // three counted, no progress, inside 10 s: Unreachable, and it stays (Stand)
        Step(stand, u, 300.0f, 0);
        CHECK(!Block(u, 300.0f, 1000, kMoveBlock_PathBuild, false) && !Block(u, 290.0f, 2100, kMoveBlock_PathFollow, false));
        CHECK(Block(u, 280.0f, 3200, kMoveBlock_PathBuild, false) && u.phase == kMovePhase_Unreachable && u.blockedCount == 3);
        CHECK(Step(stand, u, 280.0f, 9000) == Pick::kStand && u.phase == kMovePhase_Unreachable);
        CHECK(PhaseNow(kMovePhase_Unreachable, 0, 60000) == kMovePhase_Unreachable);   // never aged into NotCarried
        Runtime g;   // 40 units of progress from the first to the third: not unreachable
        CHECK(!Block(g, 300.0f, 1000, 1, false) && !Block(g, 280.0f, 2100, 1, false) && !Block(g, 260.0f, 3200, 1, false) &&
              g.phase == kMovePhase_Blocked);
        Runtime w;   // three over 11 s: not unreachable; a fourth inside the window of the last three is
        CHECK(!Block(w, 300.0f, 0, 1, false) && !Block(w, 300.0f, 5000, 1, false) && !Block(w, 300.0f, 11000, 1, false));
        CHECK(Block(w, 300.0f, 12000, 1, false) && w.blockedCount == 4);
        Runtime x;   // excused blocks never count, never back off
        for (int i = 0; i < 10; ++i) CHECK(!Block(x, 300.0f, 1000 + 100 * i, 1, true));
        CHECK(x.excusedBlocks == 10 && x.blockedCount == 0 && x.retryAtMs == 0 && x.phase == kMovePhase_Pending);
        Runtime q;   // a NaN distance is no progress
        CHECK(!Block(q, 300.0f, 0, 1, false) && !Block(q, nan, 1000, 1, false) && Block(q, nan, 2000, 1, false));
        Runtime e;   // exactly kBlockProgress (32) nearer is progress; exactly 10 s is inside the window
        CHECK(!Block(e, 300.0f, 0, 1, false) && !Block(e, 300.0f, 1000, 1, false) && !Block(e, 268.0f, 10000, 1, false));
        Runtime f;
        CHECK(!Block(f, 300.0f, 0, 1, false) && !Block(f, 300.0f, 1000, 1, false) && Block(f, 268.5f, 10000, 1, false));
        // the excuse and the why
        CHECK(BodyBits(0, 0, false, false) == 0 && BodyBits(10, 0, false, false) == 0 && BodyBits(16, 0, false, false) == 0);   // bow drawn, spell firing
        CHECK(BodyBits(2, 0, false, false) == kBodyAttack && BodyBits(6, 0, false, false) == kBodyAttack && BodyBits(7, 0, false, false) == 0);
        CHECK(BodyBits(0, 3, true, true) == (kBodyKnock | kBodyStagger | kBodyScripted));
        CHECK(FailWhy(1) == kMoveBlock_PathBuild && FailWhy(6) == kMoveBlock_PathBuild && FailWhy(2) == kMoveBlock_PathFollow &&
              FailWhy(3) == kMoveBlock_PathFollow);
        Runtime h;   // a new order (Reset = a fresh Runtime) starts with nothing
        CHECK(h.blockedCount == 0 && h.blockN == 0 && h.retryAtMs == 0);
    }
    {   // Not carried (free-flee-hole, marth 2026-12-08 "Not the engines"): Flee / Hide refused on EVERY uncarried pick while
        // the order is in force; only a higher-priority area or a claim 1b stood down lets the engine's through. Unjudged
        // (a NEW claim before S1's first verdict, window (a), marth 2026-12-08 follow-up) REFUSES.
        CHECK(Uncarried(false, Rank::kRanks) == Pick::kDenyOnly);
        CHECK(Uncarried(false, Rank::kUnjudged) == Pick::kDenyOnly);   // window (a): refused from the first pick
        CHECK(Uncarried(false, Rank::kStood) == Pick::kOrig);          // 1b stood it down: not in force, the engine's
        CHECK(Uncarried(true, Rank::kRanks) == Pick::kOrig);           // a higher-priority area (a package's HoldPosition)
        CHECK(Uncarried(true, Rank::kUnjudged) == Pick::kOrig);
        CHECK(Uncarried(true, Rank::kStood) == Pick::kOrig);
        // RankOf mirrors ch.24 Poll's read of S1's seat flags (kSeatRanked, kSeatStood); S1 never sets both, stood wins if so
        CHECK(RankOf(false, false) == Rank::kUnjudged && RankOf(true, false) == Rank::kRanks && RankOf(false, true) == Rank::kStood &&
              RankOf(true, true) == Rank::kStood);
        CHECK(static_cast<std::uint32_t>(Rank::kUnjudged) == 0);   // a zero-initialised Snapshot / Slot is unjudged, never stood
        // PickCarry: a passed pick never carries but keeps kOutranked (review free-flee-hole F2)
        enum class C { kCarried, kOutranked, kNot };
        CHECK(PickCarry(C::kCarried, false) == C::kCarried && PickCarry(C::kCarried, true) == C::kNot);
        CHECK(PickCarry(C::kOutranked, false) == C::kOutranked && PickCarry(C::kOutranked, true) == C::kOutranked);
        CHECK(PickCarry(C::kNot, false) == C::kNot && PickCarry(C::kNot, true) == C::kNot);
    }
    {   // Window (a), the published verdict over a claim's life (ch.24 Poll publishes RankOf(seat flags) through the Slot):
        // Apply zeroes the flags; S1's update sets exactly one; SetMoveOrder (a re-point: new gen, same entry) leaves them.
        Slot     slot;
        Snapshot s;
        s.fid = 0x14;
        s.gen = 1;
        const auto pick = [&](bool a_outranked) {
            Snapshot rd;
            if (!slot.Read(0x14, rd)) return Pick::kOrig;   // a busy read: the engine's (the informational seqlock pick)
            return Uncarried(a_outranked, static_cast<Rank>(rd.rank));
        };
        const auto publish = [&](bool a_ranked, bool a_stood) {
            s.rank = static_cast<std::uint32_t>(RankOf(a_ranked, a_stood));
            slot.Write(s);
        };
        publish(false, false);   // a NEW claim: Apply zeroed S1's flags, Poll published before S1's first update
        for (int k = 0; k < 4; ++k) CHECK(FleeHideAnswer(pick(false), 1) == 0);   // first picks (0.25 s apart, ~1 s) refuse
        CHECK(FleeHideAnswer(pick(true), 1) == 1);                                 // a HoldPosition area current: passes
        publish(false, true);    // S1's first update: 1b stood the claim down
        CHECK(FleeHideAnswer(pick(false), 1) == 1);
        s.gen = 2;               // SetMoveOrder re-point: the flags are untouched, the stood verdict stands
        publish(false, true);
        CHECK(FleeHideAnswer(pick(false), 1) == 1);
        publish(true, false);    // a later S1 update: the claim ranks (the user raised its priority)
        CHECK(FleeHideAnswer(pick(false), 1) == 0);
        s.gen = 3;               // re-point again: still refused, no unjudged gap
        publish(true, false);
        CHECK(FleeHideAnswer(pick(false), 1) == 0);
        publish(false, false);   // OnOwnerChanged (a new declaration): unjudged again, refused
        CHECK(FleeHideAnswer(pick(false), 1) == 0);
    }
    {   // DecideNow's routing for one pick, every mode x area read x passed child x 1b verdict x Flee / Hide x first / later
        // pick. The seats see the engine's YES (1) at Flee and Hide; an order in force must answer 0 at both on every pick.
        enum class C { kCarried, kOutranked, kNot };
        enum Pass : std::uint32_t { kNone = 0, kFlight = 1, kExitWater = 2 };
        enum Road { kCarriedArea, kNotCarried, kCarryNowMissed, kAreaOff, kOutrankedArea };
        const auto route = [&](const Order& a_o, Runtime& a_r, Road a_road, std::uint32_t a_passed, Rank a_rank, float a_dist,
                               std::uint64_t a_now) {
            // mirrors core/MoveOrder.cpp DecideNow: carry = PickCarry(CarryOf, passed); uncarried -> Uncarried(outranked,
            // rank) whatever the mode; carried -> FreeStep (Free) or Step (strict). CarryNow/CarryMiss/AreaOff read kNot.
            const C read = a_road == kCarriedArea ? C::kCarried : a_road == kOutrankedArea ? C::kOutranked : C::kNot;
            const C carry = PickCarry(read, a_passed != 0);
            if (carry != C::kCarried) return Uncarried(carry == C::kOutranked, a_rank);
            return a_o.mode == kMove_Free ? FreeStep(a_o, a_r, a_dist, a_now) : Step(a_o, a_r, a_dist, a_now);
        };
        const std::uint32_t modes[] = { kMove_Stand, kMove_GoTo, kMove_Kite, kMove_Free };
        const Road roads[] = { kCarriedArea, kNotCarried, kCarryNowMissed, kAreaOff, kOutrankedArea };
        int inForce = 0, notInForce = 0, passedOutranked = 0;
        for (const auto m : modes)
            for (const auto road : roads)
                for (const std::uint32_t passed : { 0u, 1u, 2u })
                    for (const Rank rank : { Rank::kUnjudged, Rank::kRanks, Rank::kStood })
                        for (const float d : { 0.0f, 50.0f, 400.0f, 5000.0f, nan }) {
                            if (road == kCarriedArea && rank == Rank::kStood) continue;   // a carried area is S1's write: ranked
                            const Order o{ m, 0, 300.0f, 24.0f };
                            Runtime     r;   // a fresh order: this is its FIRST pick
                            for (std::uint64_t now = 1; now <= 6; ++now) {   // first pick, then 0.25 s re-picks
                                const Pick p = route(o, r, road, passed, rank, d, now * 250);
                                // in force unless a higher-priority area is current (passed or not) or 1b stood the claim down
                                const bool force = road == kCarriedArea && passed == 0
                                                   ? true
                                                   : road != kOutrankedArea && rank != Rank::kStood;
                                if (road == kOutrankedArea && passed != 0) ++passedOutranked;
                                // ValueThunk sends BOTH child 2 (Flee) and child 3 (Hide) through FleeHideAnswer(Decide(), a)
                                const std::uint32_t flee = FleeHideAnswer(p, 1), hide = FleeHideAnswer(p, 1);
                                if (force) {
                                    CHECK(flee == 0 && hide == 0);
                                    ++inForce;
                                } else {
                                    CHECK(p == Pick::kOrig && flee == 1 && hide == 1);   // not in force: the engine's own
                                    ++notInForce;
                                }
                                CHECK(FleeHideAnswer(p, 0) == 0);   // the engine's no is never turned into a yes
                                // V0 / V4 under Free and on every uncarried or passed pick: never ours
                                if (m == kMove_Free || road != kCarriedArea || passed != 0)
                                    CHECK(p != Pick::kStand && p != Pick::kTravel);
                            }
                        }
        CHECK(inForce > 0 && notInForce > 0 && passedOutranked > 0);   // F4: passed + outranked is a road the matrix runs
        // a flee already running when the order lands (his area switched off): refused from the first pick, no latch needed
        CHECK(FleeHideAnswer(Uncarried(false, Rank::kRanks), 1) == 0 && FleeHideAnswer(Uncarried(false, Rank::kUnjudged), 1) == 0);
        // Hide never latched isFleeing: still refused on every uncarried pick (the hole review-hm1-pc-3 F1 named)
        for (int k = 0; k < 8; ++k) CHECK(FleeHideAnswer(Uncarried(false, Rank::kRanks), 1) == 0);
    }
    {   // The reported phase once the engine stopped asking.
        CHECK(PhaseNow(kMovePhase_Standing, 0, 1000) == kMovePhase_Standing);
        CHECK(PhaseNow(kMovePhase_Standing, 0, 1001) == kMovePhase_NotCarried);
        CHECK(PhaseNow(kMovePhase_Standing, kMovePass_EssentialDown, 1001) == kMovePhase_Yielded);
        CHECK(PhaseNow(kMovePhase_Travelling, kMovePass_Flight, 5000) == kMovePhase_NotCarried);
        CHECK(PhaseNow(kMovePhase_Pending, 0, 99999) == kMovePhase_Pending);
    }
    for (const auto mode : { kMove_GoTo, kMove_Kite }) {   // arrival reported once per order
        const Order o{ mode, 0, 64.0f, 24.0f };
        Runtime     r;
        Step(o, r, 300.0f, 1);
        CHECK(r.arrivedCount == 0);
        Step(o, r, 20.0f, 2);
        CHECK(r.arrivedCount == 1);
        Step(o, r, 90.0f, 3);
        Step(o, r, 20.0f, 4);
        CHECK(r.arrivedCount == 1 && r.displacedCount == 1);
    }
    {   // H-M1 P-C: a new order on a live claim (SetMoveOrder replaced it in place). Renew: how it starts.
        constexpr auto T = static_cast<std::uint32_t>(Pick::kTravel), S = static_cast<std::uint32_t>(Pick::kStand),
                       O = static_cast<std::uint32_t>(Pick::kOrig);
        CHECK(Renew(true, kMovePhase_Standing, S, true) == kRenewKeepStanding);
        CHECK(Renew(true, kMovePhase_Travelling, T, false) == kRenewInterrupt);
        CHECK(Renew(true, kMovePhase_Returning, T, false) == kRenewInterrupt);
        CHECK(Renew(false, kMovePhase_Standing, S, true) == kRenewFresh);       // not the predecessor's runtime: by distance
        CHECK(Renew(false, kMovePhase_Travelling, T, false) == kRenewFresh);
        CHECK(Renew(true, kMovePhase_Travelling, T, true) == kRenewFresh);      // same point: the running path is right
        CHECK(Renew(true, kMovePhase_Standing, S, false) == kRenewFresh);       // 0 -> 4: the selector interrupts the wait itself
        CHECK(Renew(true, kMovePhase_Blocked, S, false) == kRenewFresh);        // nothing of ours runs
        CHECK(Renew(true, kMovePhase_NotCarried, O, false) == kRenewFresh);     // the engine's own pick ran
        CHECK(Renew(true, kMovePhase_Travelling, O, false) == kRenewFresh);     // phase says travel, the last pick was not ours
        CHECK(Renew(true, kMovePhase_Pending, 0, false) == kRenewFresh);

        auto renewed = [](const Runtime& a_prev, std::uint32_t a_lastPick, bool a_samePoint) {
            Runtime n;   // Begin: Reset, then the decision
            n.renew = Renew(true, a_prev.phase, a_lastPick, a_samePoint);
            return n;
        };
        // radii change while standing inside the new leash: no Travel answer, ever (the wait leaf is never interrupted)
        Runtime held;
        CHECK(Step(stand, held, 20.0f, 1) == Pick::kStand && held.phase == kMovePhase_Standing);
        CHECK(Step(stand, held, 50.0f, 2) == Pick::kStand);   // between arriveR and leashR: held
        const Order tighter{ kMove_Stand, 0, 56.0f, 16.0f };
        Runtime k = renewed(held, S, true);
        CHECK(Step(tighter, k, 50.0f, 3) == Pick::kStand && k.phase == kMovePhase_Standing && k.renew == kRenewFresh);
        int travels = 0;
        for (int i = 0; i < 100; ++i) travels += Step(tighter, k, 50.0f, 4 + i) == Pick::kTravel;
        CHECK(travels == 0 && k.displacedCount == 0);
        // the same with mode GoTo / Kite (review F1 of 214285c): kept standing ONLY inside arriveR, where it is an arrival
        // (reported once); between arriveR and leashR he travels in, and nothing is reported until he is within arriveR
        for (const auto mode : { kMove_GoTo, kMove_Kite }) {
            const Order go{ mode, 0, 64.0f, 24.0f };
            Runtime     g = renewed(held, S, true);
            CHECK(Step(go, g, 50.0f, 5) == Pick::kTravel && g.phase == kMovePhase_Travelling && g.arrivedCount == 0 &&
                  g.renew == kRenewFresh && g.displacedCount == 0);
            CHECK(Step(go, g, 30.0f, 6) == Pick::kTravel && g.arrivedCount == 0);
            CHECK(Step(go, g, 24.0f, 7) == Pick::kStand && g.phase == kMovePhase_Standing && g.arrivedCount == 1);
            CHECK(Step(go, g, 20.0f, 8) == Pick::kStand && g.arrivedCount == 1);
            Runtime h = renewed(held, S, true);
            CHECK(Step(go, h, 20.0f, 5) == Pick::kStand && h.phase == kMovePhase_Standing && h.arrivedCount == 1);
        }
        // Stand -> GoTo on the SAME point, standing outside arriveR (a lunge left him at 40 under leash 64): it must travel
        {
            Runtime sd;
            CHECK(Step(stand, sd, 20.0f, 1) == Pick::kStand);
            CHECK(Step(stand, sd, 40.0f, 2) == Pick::kStand && sd.phase == kMovePhase_Standing);
            CHECK(Renew(true, sd.phase, S, true) == kRenewKeepStanding);
            const Order go{ kMove_GoTo, 0, 64.0f, 24.0f };
            Runtime     g = renewed(sd, S, true);
            CHECK(Step(go, g, 40.0f, 3) == Pick::kTravel && g.phase == kMovePhase_Travelling && g.arrivedCount == 0);
            int early = 0;
            for (int i = 0; i < 10; ++i) early += Step(go, g, 39.0f - i, 4 + i) != Pick::kTravel || g.arrivedCount != 0;
            CHECK(early == 0);   // 39..30: all outside arriveR 24
            CHECK(Step(go, g, 23.0f, 20) == Pick::kStand && g.arrivedCount == 1);
        }
        // kept, but the new leash is smaller than where he stands: by distance (travel, not counted as displaced)
        Runtime out = renewed(held, S, true);
        CHECK(Step(Order{ kMove_Stand, 0, 40.0f, 24.0f }, out, 50.0f, 6) == Pick::kTravel && out.phase == kMovePhase_Travelling &&
              out.displacedCount == 0);
        // point change while Travelling: exactly one Stand answer, then Travel to the new point
        Runtime tr;
        CHECK(Step(stand, tr, 300.0f, 1) == Pick::kTravel);
        Runtime rp = renewed(tr, T, false);
        CHECK(Step(stand, rp, 400.0f, 2) == Pick::kStand && rp.phase == kMovePhase_Travelling && rp.interrupts == 1);
        CHECK(Step(stand, rp, 400.0f, 3) == Pick::kTravel && rp.interrupts == 1);
        int stands = 0;
        for (int i = 0; i < 50; ++i) stands += Step(stand, rp, 390.0f - i, 4 + i) == Pick::kStand;
        CHECK(stands == 0 && rp.interrupts == 1);
        // ... and while Returning (a lunge carried him out, the client re-points): the same single interrupt
        Runtime ret;
        Step(stand, ret, 20.0f, 1);
        CHECK(Step(stand, ret, 90.0f, 2) == Pick::kTravel && ret.phase == kMovePhase_Returning);
        Runtime rr = renewed(ret, T, false);
        CHECK(Step(stand, rr, 200.0f, 3) == Pick::kStand && Step(stand, rr, 200.0f, 4) == Pick::kTravel && rr.interrupts == 1);
        // re-pointed onto where he already is (inside arriveR): no interrupt, he stands there (arrival)
        Runtime ri = renewed(tr, T, false);
        CHECK(Step(Order{ kMove_GoTo, 0, 64.0f, 24.0f }, ri, 10.0f, 5) == Pick::kStand && ri.interrupts == 0 &&
              ri.phase == kMovePhase_Standing && ri.arrivedCount == 1);
        // point change while Standing: travel at once (the selector's own 0 -> 4 interrupt), no stand pick
        Runtime st = renewed(held, S, false);
        CHECK(Step(stand, st, 200.0f, 6) == Pick::kTravel && st.interrupts == 0);
        // same point while Travelling: the running path is right, travel on
        Runtime sp = renewed(tr, T, true);
        CHECK(Step(stand, sp, 300.0f, 7) == Pick::kTravel && sp.interrupts == 0);
        // the renewal waits for the first CARRIED pick (Step is not called on an uncarried one) and is consumed by it
        Runtime w = renewed(tr, T, false);
        w.phase = kMovePhase_NotCarried;
        CHECK(Step(stand, w, 400.0f, 8) == Pick::kStand && w.interrupts == 1 && w.renew == kRenewFresh);
        CHECK(Step(stand, w, 400.0f, 9) == Pick::kTravel);
        // a counted block's back-off is the old order's: the new one starts with none (Reset), so nothing waits
        Runtime bk = renewed(tr, T, false);
        CHECK(bk.retryAtMs == 0 && bk.blockN == 0);
    }
    {   // H-M1 P-C kMove_Free through SetMoveOrder (marth 2026-12-08: "Free at the new spot").
        Order out;
        // R from the claim: a zero leashR is the claim's R, arriveR the default; any radius on Free is refused (BadRadii)
        auto fo = Ord(kMove_Free);
        CHECK(Validate(&fo, 300.0f, kMoveCaps_Strict, out) == kMoveOrder_Ok && out.mode == kMove_Free && out.leashR == 300.0f &&
              out.arriveR == 24.0f);
        CHECK(V(kMove_Free, [](auto& o) { o.leashR = 100.0f; }) == kMoveOrder_BadRadii);
        CHECK(V(kMove_Free, [](auto& o) { o.arriveR = 30.0f; }) == kMoveOrder_BadRadii);
        CHECK(V(kMove_Free, [=](auto& o) { o.pos[0] = nan; }) == kMoveOrder_Ok);   // pos is not read for Free
        CHECK(V(kMove_Free, [](auto& o) { o.flags = kMove_AttackInPlace; }) == kMoveOrder_BadFlags);
        // the point: carried from the last GoTo; Free after Free keeps it; no earlier order = the claim's own point
        const float p1[3] = { 100.0f, 200.0f, 30.0f }, p2[3] = { -50.0f, 7.0f, 1.0f }, junk[3] = { 9e9f, 9e9f, 9e9f };
        OrderAt at = NextOrderAt(OrderAt{}, false, kMove_Free, junk);
        CHECK(!at.own);                                                        // no earlier order: the claim's point
        at = NextOrderAt(at, true, kMove_GoTo, p1);
        CHECK(at.own && at.pos[0] == 100.0f && at.pos[1] == 200.0f && at.pos[2] == 30.0f);
        at = NextOrderAt(at, true, kMove_Free, junk);
        CHECK(at.own && at.pos[0] == 100.0f && at.pos[1] == 200.0f && at.pos[2] == 30.0f);   // the last GoTo's point
        at = NextOrderAt(at, true, kMove_Free, junk);
        CHECK(at.own && at.pos[0] == 100.0f);                                   // Free after Free: unchanged
        at = NextOrderAt(at, true, kMove_Stand, p2);
        CHECK(at.own && at.pos[0] == -50.0f && at.pos[1] == 7.0f);
        at = NextOrderAt(at, false, kMove_Free, junk);                          // re-filed claim (Apply): the claim's own again
        CHECK(!at.own);
        // the pick: Step never answers for Free; FreeStep keeps the leash phase and answers kDenyOnly (marth 2026-12-08:
        // "Not the engines, yes to sentient AI or Gambits": the engine's Flee / Hide refused, every other seat the engine's)
        const Order free{ kMove_Free, 0, 300.0f, 24.0f };
        Runtime     f;
        CHECK(Step(free, f, 500.0f, 1) == Pick::kOrig && f.phase == kMovePhase_Pending);
        CHECK(FreeStep(free, f, 120.0f, 2) == Pick::kDenyOnly);
        CHECK(f.phase == kMovePhase_Standing && f.arrivedCount == 0 && f.displacedCount == 0);
        FreeStep(free, f, 300.0f, 3);
        CHECK(f.phase == kMovePhase_Standing);
        FreeStep(free, f, 301.0f, 4);
        CHECK(f.phase == kMovePhase_Returning && f.displacedCount == 1 && f.phaseSinceMs == 4);
        FreeStep(free, f, 350.0f, 5);
        CHECK(f.phase == kMovePhase_Returning && f.displacedCount == 1);
        FreeStep(free, f, 200.0f, 6);
        CHECK(f.phase == kMovePhase_Standing && f.arrivedCount == 0);
        {   // the Flee / Hide refusal under Free: inside the leash, outside it, NaN, and over a consumed renewal
            Runtime fd;
            for (const float d : { 0.0f, 299.0f, 300.0f, 301.0f, 5000.0f, nan }) {
                const Pick p = FreeStep(free, fd, d, 10);
                CHECK(p == Pick::kDenyOnly && FleeHideAnswer(p, 1) == 0 && FleeHideAnswer(p, 7) == 0 && FleeHideAnswer(p, 0) == 0);
                CHECK(p != Pick::kStand && p != Pick::kTravel && !TravelOwned(static_cast<std::uint32_t>(p)));   // V0 / V4: the engine's
            }
            fd.renew = kRenewKeepStanding;
            CHECK(FreeStep(free, fd, 10.0f, 11) == Pick::kDenyOnly && fd.renew == kRenewFresh);
            // the seat mapping itself: only kOrig lets the engine's yes through
            CHECK(FleeHideAnswer(Pick::kOrig, 1) == 1 && FleeHideAnswer(Pick::kOrig, 0) == 0);
            CHECK(FleeHideAnswer(Pick::kStand, 1) == 0 && FleeHideAnswer(Pick::kTravel, 1) == 0 && FleeHideAnswer(Pick::kDenyOnly, 1) == 0);
            // uncarried under Free answers what the strict modes answer (Uncarried is mode-blind): refused whenever the order
            // is in force (fleeing or not, Flight / Exit Water passed or not), the engine's own only under a higher area or a
            // claim 1b stood down
            CHECK(FleeHideAnswer(Uncarried(false, Rank::kRanks), 1) == 0 && FleeHideAnswer(Uncarried(false, Rank::kUnjudged), 1) == 0);
            CHECK(FleeHideAnswer(Uncarried(true, Rank::kRanks), 1) == 1 && FleeHideAnswer(Uncarried(false, Rank::kStood), 1) == 1);
        }
        Runtime fn;
        CHECK(FreeStep(free, fn, nan, 1) == Pick::kDenyOnly);
        CHECK(fn.phase == kMovePhase_Returning && fn.displacedCount == 0);   // NaN: outside, never counted from Pending
        Runtime fr;   // GoTo -> Free in place: the renewal is consumed, never a stand pick of ours
        fr.renew = kRenewInterrupt;
        FreeStep(free, fr, 50.0f, 1);
        CHECK(fr.renew == kRenewFresh && fr.interrupts == 0);
        // Free -> GoTo: what Free ran was the engine's own (prevFree). Moved point: ONE stand pick interrupts any path to
        // the old centre (the engine's Return To Combat Area read it at enter), then travel; same point: by distance; never
        // KeepStanding (nothing of ours stood him)
        constexpr auto O = static_cast<std::uint32_t>(Pick::kOrig);
        CHECK(Renew(true, kMovePhase_Standing, O, false, true) == kRenewInterrupt);
        CHECK(Renew(true, kMovePhase_Returning, O, false, true) == kRenewInterrupt);
        CHECK(Renew(true, kMovePhase_Standing, O, true, true) == kRenewFresh);
        CHECK(Renew(true, kMovePhase_NotCarried, O, false, true) == kRenewInterrupt);
        CHECK(Renew(false, kMovePhase_Standing, O, false, true) == kRenewFresh);   // not in place: a new claim
        const Order go{ kMove_GoTo, 0, 64.0f, 24.0f };
        Runtime     g;
        g.renew = Renew(true, f.phase, O, false, true);
        CHECK(Step(go, g, 400.0f, 10) == Pick::kStand && g.phase == kMovePhase_Travelling && g.interrupts == 1 && g.arrivedCount == 0);
        CHECK(Step(go, g, 400.0f, 11) == Pick::kTravel && g.interrupts == 1);
        CHECK(Step(go, g, 20.0f, 12) == Pick::kStand && g.arrivedCount == 1 && g.interrupts == 1);
        Runtime gs;   // same point, inside R but outside arriveR: travels (no keep-standing), arrival only within arriveR
        gs.renew = Renew(true, kMovePhase_Standing, O, true, true);
        CHECK(Step(go, gs, 100.0f, 10) == Pick::kTravel && gs.arrivedCount == 0 && gs.interrupts == 0);
        Runtime gi;   // moved onto where he already is (inside arriveR): no interrupt, the arrival
        gi.renew = Renew(true, kMovePhase_Standing, O, false, true);
        CHECK(Step(go, gi, 10.0f, 10) == Pick::kStand && gi.interrupts == 0 && gi.arrivedCount == 1);
    }
    {   // The return's mean: a return that has not ended, or ended elsewhere, is in no mean (2026-11-25: "walked back 1, mean 9766").
        WalkBack w;
        for (int i = 0; i < 14; ++i) w.Book(kMovePhase_Returning, kMovePhase_Returning, 250);
        w.Book(kMovePhase_Returning, kMovePhase_Standing, 200);
        CHECK(w.done == 1 && w.MeanMs() == 3700 && w.openMs == 0);
        w.Book(kMovePhase_Standing, kMovePhase_Returning, 250);
        for (int i = 0; i < 24; ++i) w.Book(kMovePhase_Returning, kMovePhase_Returning, 250);
        CHECK(w.done == 1 && w.MeanMs() == 3700 && w.openMs == 6000);
        w.Book(kMovePhase_Returning, kMovePhase_NotCarried, 250);
        CHECK(w.done == 1 && w.doneMs == 3700 && w.openMs == 0);
        CHECK(WalkBack{}.MeanMs() == 0);
    }
    {   // The early look at the area: once per order, only an area the engine updates and can pick.
        CHECK(HurryDue(false, true, true, 1.0f));
        CHECK(!HurryDue(true, true, true, 1.0f) && !HurryDue(false, false, true, 1.0f) && !HurryDue(false, true, false, 1.0f));
        CHECK(!HurryDue(false, true, true, kHurryPeriod));
    }
    {   // Which leaf is a melee attack.
        CHECK(MeleeLeaf(kLeafMelee, false) && MeleeLeaf(kLeafMelee, true));   // an archer's bash too
        CHECK(!MeleeLeaf(kLeafRanged, true) && !MeleeLeaf(kLeafRanged, false) && !MeleeLeaf(0, false));
        CHECK(MeleeLeaf(kLeafMelee | kLeafRanged, false) && !MeleeLeaf(kLeafMelee | kLeafRanged, true));
    }
    {   // The swing chain: which start-of-action is a melee swing.
        const HandsNow sword{ false, true, false }, dual{ false, true, true }, bow{ true, false, false }, spell{ false, false, false };
        const ActionAsk swing{ AttackAction::kOther, true, false }, bash{ AttackAction::kRight, true, true };
        CHECK(MeleeStart(swing, sword) && MeleeStart(bash, sword) && MeleeStart(bash, bow));   // a map attack; an archer's bash
        CHECK(!MeleeStart(swing, bow));
        const ActionAsk right{ AttackAction::kRight }, both{ AttackAction::kDual }, left{ AttackAction::kLeft }, other{};
        CHECK(MeleeStart(right, sword) && MeleeStart(both, dual) && MeleeStart(left, dual));   // the engine picks the idle
        CHECK(!MeleeStart(left, sword));                              // the left action is his block
        CHECK(!MeleeStart(right, bow) && !MeleeStart(right, spell) && !MeleeStart(both, spell));
        CHECK(!MeleeStart(other, sword) && !MeleeStart(other, dual));   // a dodge, a draw, a release
    }
    {   // No new attack while travelling, and no way to strand him.
        SuppressClock c;
        SuppressEnd   e;
        std::uint64_t t = 1000;
        float         x = 0;
        for (int i = 0; i < 20; ++i, t += 250, x += 60) CHECK(c.Pick(true, false, x, 0, 0, t, e));   // he walks: refused
        CHECK(!c.Pick(false, true, x, 0, 0, t, e) && e == SuppressEnd::kNone);                        // arrived: at once
        // a wait outside the leash, not carried, yielded: not travel
        CHECK(!c.Pick(false, false, x, 0, 0, t += 250, e));
        // S1: a wait of 3 s (not carried / yielded / down) between two walks is not a stall: the first travel pick after it refuses
        c = {};
        t = 1000;
        CHECK(c.Pick(true, false, 0, 0, 0, t, e) && c.Pick(true, false, 5, 0, 0, t += 250, e));
        for (int i = 0; i < 12; ++i) CHECK(!c.Pick(false, false, 5, 0, 0, t += 250, e));
        CHECK(c.Pick(true, false, 5, 0, 0, t += 250, e) && e == SuppressEnd::kNone);
        // BLOCKED: travelling, not moving
        c = {};
        t = 1000;
        std::uint64_t on = 0, off = 0, run = 0, worst = 0;
        bool          stall = false;
        for (int i = 0; i < 400; ++i, t += 250) {
            const bool s = c.Pick(true, false, static_cast<float>(i % 2) * 20.0f, 0, 0, t, e);
            stall = stall || e == SuppressEnd::kStall;
            s ? ++on : ++off;
            run   = s ? run + 250 : 0;
            worst = run > worst ? run : worst;
        }
        CHECK(stall && worst <= SuppressTuning::kStallMs + 250 && off > on);
        // TIMEOUT: he moves for ever (a chain drags him in circles), re-pointed as often as the client likes
        c = {};
        t = 1000;
        run = worst = 0;
        bool leg = false;
        for (int i = 0; i < 400; ++i, t += 250) {
            const bool s = c.Pick(true, false, static_cast<float>(i * 60), 0, 0, t, e);
            leg   = leg || e == SuppressEnd::kLeg;
            run   = s ? run + 250 : 0;
            worst = run > worst ? run : worst;
        }
        CHECK(leg && worst <= SuppressTuning::kLegMs + 250);
        // a short wait does not restart the leg, standing does
        c = {};
        c.Pick(true, false, 0, 0, 0, 1000, e);
        c.Pick(false, false, 0, 0, 0, 1250, e);
        c.Pick(true, false, 500, 0, 0, 1500, e);
        CHECK(c.legMs == 1000);
        c.Pick(false, true, 500, 0, 0, 1750, e);
        c.Pick(true, false, 500, 0, 0, 2000, e);
        CHECK(c.legMs == 2000);
        // a rest ends by arriving, not only by the clock
        c = {};
        for (t = 1000; t <= 4000; t += 250) c.Pick(true, false, 0, 0, 0, t, e);
        CHECK(!c.Pick(true, false, 0, 0, 0, 4250, e));
        c.Pick(false, true, 0, 0, 0, 4500, e);
        CHECK(c.Pick(true, false, 0, 0, 0, 4750, e));
        // the swing he was in when the order came (up to 4 s on the spot) is not a stall; the leg bound still runs
        c = {};
        for (t = 1000; t <= 5000; t += 250) CHECK(c.Pick(true, false, 0, 0, 0, t, e, true));
        for (; t <= 7500; t += 250) CHECK(c.Pick(true, false, 0, 0, 0, t, e));
        CHECK(!c.Pick(true, false, 0, 0, 0, t, e) && e == SuppressEnd::kStall);
        // staggered again and again on the spot is a stall: he may hit back after kStallMs
        CHECK(FinishingSwing(BodyBits(3, 0, true, false)) && !FinishingSwing(BodyBits(0, 1, true, true)));
        c = {};
        for (t = 1000; t <= 3500; t += 250) CHECK(c.Pick(true, false, 0, 0, 0, t, e, FinishingSwing(BodyBits(0, 0, true, false))));
        CHECK(!c.Pick(true, false, 0, 0, 0, t, e, FinishingSwing(BodyBits(0, 0, true, false))) && e == SuppressEnd::kStall);
        c = {};
        leg = false;
        for (t = 1000; t <= 17000; t += 250) { c.Pick(true, false, 0, 0, 0, t, e, true); leg = leg || e == SuppressEnd::kLeg; }
        CHECK(leg);
        // the back-off of a failed path: refused outside the leash, he fights inside it
        CHECK(HoldsBlocked(true, 197.0f, 150.0f) && !HoldsBlocked(true, 100.0f, 150.0f) && !HoldsBlocked(false, 197.0f, 150.0f));
        CHECK(HoldsBlocked(true, std::numeric_limits<float>::quiet_NaN(), 150.0f));
        c = {};
        // the selector stopped for seconds (another fight): a fresh leg
        CHECK(c.Pick(true, false, 0, 0, 0, 60000, e) && c.legMs == 60000);
    }
    {   // H1 F-C.1: the reason of an uncarried pick, every case.
        AreaFacts f;
        CHECK(WhyNot(f, Rank::kRanks) == NotWhy::kNoArea);
        f.own = true;   // no current area and his own switched off: Cicero h=70 / h=71
        CHECK(WhyNot(f, Rank::kUnjudged) == NotWhy::kOff);
        f.ownActive = 1;
        CHECK(WhyNot(f, Rank::kUnjudged) == NotWhy::kDisabled);
        f.ownEnabled = 1;
        CHECK(WhyNot(f, Rank::kUnjudged) == NotWhy::kWaiting && WhyNot(f, Rank::kRanks) == NotWhy::kWaiting);
        CHECK(WhyNot(f, Rank::kStood) == NotWhy::kStoodDown);
        f.current = AreaKind::kHisStandard;
        CHECK(WhyNot(f, Rank::kRanks) == NotWhy::kWaiting);
        f.current = AreaKind::kOther;
        f.priority = 3;
        CHECK(WhyNot(f, Rank::kStood) == NotWhy::kOtherArea);
        f.ownActive = 0;   // a package's area wins whatever his own is
        CHECK(WhyNot(f, Rank::kRanks) == NotWhy::kOtherArea);
    }
    {   // H1 F-A: the tail of a return leaf. The world as core/MoveOrder.cpp (M3, NoteReturnAct) and channels/CombatApproach.cpp drive it.
        struct World {
            TailTable t;
            int       active = 1;
            bool      bound  = false;   // his area still carries the finished claim's bound (S3 has not put the engine's back yet)
            void Release() { t.Open(0x14); bound = true; }
            void PutBack() { bound = false; }
            void Act() { if (t.IsOpen(0x14) && TailActCloses(bound)) t.Close(0x14); }
            bool End(int a_status) {   // the engine's own update, then M3
                const int was = active;
                if (a_status == 5) active = 0;
                if (!t.IsOpen(0x14)) return false;
                const auto s = TailEnd(a_status, was, active, bound);
                if (s.repair) active = 1;
                if (s.close) t.Close(0x14);
                return s.repair;
            }
        };
        {   // the bug: a leaf running at the release, its path fails after S3 put the area back
            World w; w.Act(); w.Release(); w.PutBack();
            CHECK(!w.End(2) && !w.End(1) && w.t.IsOpen(0x14));   // still walking
            CHECK(w.End(5) && w.active == 1 && !w.t.IsOpen(0x14) && !w.t.Any());
            CHECK(!w.End(5) && w.active == 0);   // the engine's own later failure stands
        }
        {   // a new run after the release is the engine's own, on its own area: never repaired (trap T3)
            World w; w.Act(); w.Release(); w.PutBack(); w.Act();
            CHECK(!w.t.IsOpen(0x14) && !w.End(5) && w.active == 0);
        }
        {   // ... unless it set out while the area still carried our point: that one is still ours
            World w; w.Release(); w.Act(); w.PutBack();
            CHECK(w.t.IsOpen(0x14) && w.End(5) && w.active == 1 && !w.t.IsOpen(0x14));
            World v; v.Release(); v.End(0); v.Act(); v.PutBack();   // the first run ended inside that same frame
            CHECK(v.End(5) && v.active == 1 && !v.t.IsOpen(0x14));
        }
        {   // whose bound is it: marked for the put-back; a re-pointed claim's; the live claim's own; a live internal one
            CHECK(FinishedBound(true, false, false) && FinishedBound(true, true, false) && FinishedBound(true, false, true));
            CHECK(FinishedBound(false, false, false) && !FinishedBound(false, false, true) && !FinishedBound(false, true, false));
        }
        {   // review F1: an old tail under a live PLAIN claim on a moving X. Poll rewrites `want` every 100 ms, S1 writes the bound every
            // 250 ms, so the bound and `want` differ most of the time. The live claim's own failed walks stay its own.
            const auto run = [](int a_walkAt) {
                World         w;
                int           want = 1000, ours = 1, repaired = 0;   // `ours` = claim A's point
                std::uint32_t applied = 0;
                bool          live = false, mark = false;
                const auto    look = [&] { w.bound = FinishedBound(mark, false, LiveClaimsOwn(live, want == ours, applied)); };
                w.t.Open(0x14); mark = true; look();   // A ended, no walk was running
                CHECK(w.bound);
                live = true; look();                   // B is live, S1 has not written yet: his area still carries A's
                CHECK(w.bound);
                for (int t = 10; t <= 2000; t += 10) {
                    if (t % 100 == 0) want = 1000 + t;
                    if (t % 250 == 0) { ours = want; mark = false; ++applied; }
                    look();
                    if (t >= 500 && t % 250 == a_walkAt) {
                        w.active = 1;
                        w.Act();
                        CHECK(!w.t.IsOpen(0x14));   // a new walk, to the live claim's point: the old one's tail is over
                        repaired += w.End(5);
                    }
                }
                return repaired;
            };
            for (const int at : { 0, 60, 110, 160, 240 }) CHECK(run(at) == 0);
        }
        {   // ... and a bound that IS over is still seen
            CHECK(LiveClaimsOwn(true, true, 0) && LiveClaimsOwn(true, false, 1));
            CHECK(!LiveClaimsOwn(true, false, 0));                                        // re-pointed or replaced: the old bound
            CHECK(!LiveClaimsOwn(false, true, 5) && !LiveClaimsOwn(false, false, 5));     // ended, or leashed
            CHECK(FinishedBound(true, false, LiveClaimsOwn(true, false, 5)));             // marked for the put-back: over, always
        }
        for (const int s : { 0, 4 }) {
            World w; w.Release(); w.PutBack();
            CHECK(!w.End(s) && !w.t.IsOpen(0x14));
        }
        {   // only the write of THIS update on a standard area is denied
            CHECK(!TailEnd(5, 0, 0, false).repair && !TailEnd(5, -1, -1, false).repair && !TailEnd(5, 1, 1, false).repair);
            CHECK(TailEnd(5, 0, 0, false).close && !TailEnd(3, 1, 1, false).close && !TailEnd(6, 1, 0, false).repair);
        }
        {   // combat end / reset: closed by the game thread, a second close and a foreign id do nothing
            TailTable t;
            CHECK(!t.Any() && !t.Open(0) && t.Open(7) && t.Open(7) && t.Count() == 1 && t.Any() && !t.IsOpen(8));
            CHECK(t.Close(7) && !t.Close(7) && !t.Close(0) && t.Count() == 0 && !t.IsOpen(7));
            for (std::uint32_t i = 1; i <= TailTable::kSlots; ++i) CHECK(t.Open(i));
            CHECK(!t.Open(1000) && t.Count() == TailTable::kSlots && t.Close(9) && t.Open(1000) && t.IsOpen(1000));
        }
        {   // the game thread opens while two combat threads close: the count never drifts and never reads "none" with one open
            auto              t = std::make_unique<TailTable>();
            std::atomic<bool> stop{ false };
            std::thread       a([&] { while (!stop) { t->Close(1); t->Close(3); } }), b([&] { while (!stop) { t->Close(2); t->Close(1); } });
            for (int i = 0; i < 300000; ++i) t->Open(1 + static_cast<std::uint32_t>(i % 3));
            stop = true;
            a.join();
            b.join();
            for (std::uint32_t i = 1; i <= 3; ++i) t->Close(i);
            CHECK(t->Count() == 0 && !t->Any());
        }
    }
    {   // H2 F-B: an area found off when a claim starts, every case.
        OffFacts f;
        CHECK(FoundOff(f) == OffStep::kNone);   // nobody's claim
        f.live = f.strict = f.own = f.active = true;
        CHECK(FoundOff(f) == OffStep::kNone);   // healthy
        f.active = false;
        CHECK(FoundOff(f) == OffStep::kMend);   // Cicero h=70 / h=71
        f.mended = true;
        CHECK(FoundOff(f) == OffStep::kRefuse);   // off AGAIN under the same declaration: never repaired twice
        f.mended = false;
        f.record = true;
        CHECK(FoundOff(f) == OffStep::kMendOwn);   // a re-point after our own walk failed
        f.carried = true;
        CHECK(FoundOff(f) == OffStep::kRefuse);    // M3's to deny: a hole there is not hidden here
        f.record = false;
        CHECK(FoundOff(f) == OffStep::kMend);
        f.strict = false;
        CHECK(FoundOff(f) == OffStep::kRefuse);    // a plain claim that was carried ends loudly, as designed
        f.carried = false;
        CHECK(FoundOff(f) == OffStep::kMend);
        f.own = false;
        CHECK(FoundOff(f) == OffStep::kRefuse);    // no standard area at all
    }
    {   // H2 F-B: on at the start, off again at the end, also across an S1 update and a CarryNow in between (they rewrite the
        // area's own record, trap T4), across a save, and only by his own controller.
        struct World {
            int           area = 0;   // the active byte
            FoundOffTable t;
            void*         at() { return &area; }
            std::uint32_t S3(const void* a_ctl) {
                return t.Step(a_ctl, [&](void* a) { return a == at(); }, [&](void*, int v) { area = v; });
            }
            void Save() { t.Save([&](void* a, std::uint32_t, const void*) { return a == at(); }, [&](void*, int v) { area = v; }); }
        };
        int   c1 = 0, c2 = 0;
        World w;
        w.area = 1; w.t.Note(w.at(), 0x14, &c1);
        CHECK(w.t.Due() == 0 && w.S3(&c1) == 0 && w.area == 1);   // the claim stands
        w.t.End(0x15);
        CHECK(w.t.Due() == 0);   // another actor's claim ended
        w.Save();
        CHECK(w.area == 0 && w.t.Due() == 1 && w.t.Size() == 1);   // the save holds the engine's own state
        CHECK(w.S3(&c2) == 0 && w.area == 0 && w.S3(&c1) == 0 && w.area == 1 && w.t.Due() == 0 && w.t.Size() == 1);   // and it goes on
        w.t.End(0x14);
        CHECK(w.t.Due() == 1 && w.S3(&c2) == 0 && w.area == 1);
        CHECK(w.S3(&c1) == 1 && w.area == 0 && w.t.Size() == 0 && w.t.Due() == 0);
        w.area = 1; w.t.Note(w.at(), 0x14, &c1); w.Save(); w.t.End(0x14);
        CHECK(w.S3(&c1) == 1 && w.area == 0 && w.t.Size() == 0);   // the claim ended between the save and the next update
        // review F3: the claim ended, S3 was late, a new claim of his is live before it ran: on until the NEW claim ends
        w.area = 1; w.t.Note(w.at(), 0x14, &c1); w.t.End(0x14); w.t.Inherit(0x15);
        CHECK(w.t.Due() == 1);   // another actor's claim takes nothing over
        w.t.Inherit(0x14);
        CHECK(w.t.Due() == 0 && w.S3(&c1) == 0 && w.area == 1 && w.t.Size() == 1);
        w.t.End(0x14);
        CHECK(w.S3(&c1) == 1 && w.area == 0 && w.t.Size() == 0);
        w.area = 1; w.t.Note(w.at(), 0x14, &c1); w.t.End(0x14); w.Save(); w.t.Inherit(0x14);   // a save in between: due, and ON
        CHECK(w.area == 0 && w.t.Due() == 1 && w.S3(&c1) == 0 && w.area == 1 && w.t.Size() == 1 && w.t.Due() == 0);
        w.t.End(0x14); w.S3(&c1);
        int gone = 0;
        w.t.Note(&gone, 0x14, &c1); w.t.End(0x14);
        CHECK(w.S3(&c1) == 0 && w.t.Size() == 0);   // the area is not in his controller any more: forgotten, never written
        w.t.Note(w.at(), 0x14, &c1); w.t.Note(&gone, 0x15, &c2);
        CHECK(w.t.Actors().size() == 2);
        w.t.Drop([](std::uint32_t a) { return a == 0x15; });
        CHECK(w.t.Size() == 1 && w.t.Actors()[0] == 0x14);
    }
    {   // H2 F-C.3: off and not mendable -> ended between 1000 and 1300 ms; waiting for S1 -> never by this rule. Picks every
        // 250 ms from 110 ms on, the sweep every 100 ms, S3 every 50 ms (the numbers of the field session).
        const auto run = [](NotWhy a_why, bool a_looked, std::uint64_t a_mendAt) {
            DeadRun       d;
            std::uint64_t refused = 0;
            for (std::uint64_t t = 10; t <= 4000; t += 10) {
                const bool bad = t < a_mendAt;
                if (a_looked && bad && t % 50 == 0) refused = t;
                if (t >= 110 && (t - 110) % 250 == 0) d.Pick(bad ? a_why : NotWhy::kNone, t);
                if (t % 100 == 0 && CannotStart(d, refused, t)) return t;
            }
            return std::uint64_t{ 0 };
        };
        for (const auto w : { NotWhy::kOff, NotWhy::kNoArea }) {
            const auto t = run(w, true, ~0ull);
            CHECK(t >= 1000 && t <= 1300);
            CHECK(run(w, false, ~0ull) == 0);   // S3 never looked: the 3 s stall floor's, not this one's
            CHECK(run(w, true, 800) == 0);      // mended before the floor
        }
        for (const auto w : { NotWhy::kWaiting, NotWhy::kOtherArea, NotWhy::kDisabled, NotWhy::kStoodDown, NotWhy::kNone })
            CHECK(run(w, true, ~0ull) == 0);
        DeadRun d;   // few picks: a paused combat update is no reason to end
        d.Pick(NotWhy::kOff, 100); d.Pick(NotWhy::kOff, 1400);
        CHECK(!CannotStart(d, 1400, 1500));
        d.Pick(NotWhy::kNoArea, 1650);
        CHECK(CannotStart(d, 1400, 1700) && !CannotStart(d, 99, 1700));   // a look from before this run does not count
    }
    {   // H2 F-C.2: the parkour loop of Cicero h=70: 1.03 s animation driven every 1.7 s, the area never updated. With picks
        // running the 3 s floor ends the claim; with picks silent the move is excused.
        const auto run = [](bool a_picks, bool a_areaAlive) {
            constexpr std::uint64_t kStall = 3000, kCap = 10000;   // channels/CombatApproach.cpp kStallMs / kAnimExcuseMs
            PickWatch     w;
            std::uint64_t seen = 0, animLast = 0, lastPick = 0;
            std::uint32_t picks = 0;
            for (std::uint64_t t = 10; t <= 20000; t += 10) {
                const bool anim = t % 1700 < 1030;
                if (a_areaAlive && t % 250 == 0) seen = t;
                if (a_picks && t % 260 == 0) { ++picks; lastPick = t; }
                if (t % 100 != 0) continue;
                if (anim) animLast = t;
                const std::uint64_t raw = seen;
                std::uint64_t       since = raw;
                if (ExcuseHolds(w.Since(raw, picks), lastPick, raw) && animLast > since) since = std::min(animLast, raw + kCap);
                if (t - since > kStall) return t;
            }
            return std::uint64_t{ 0 };
        };
        CHECK(run(true, false) > 3000 && run(true, false) <= 3200);
        CHECK(run(false, false) >= 13000);
        CHECK(run(true, true) == 0);
        PickWatch w;
        CHECK(w.Since(100, 40) == 0 && w.Since(100, 47) == 7 && w.Since(100, 2) == 0 && w.Since(100, 5) == 3 && w.Since(400, 9) == 0);
        CHECK(ExcuseHolds(5, 5000, 100) && ExcuseHolds(9, 1500, 100) && !ExcuseHolds(6, 1600, 100));
        // one pick right after the last update, then a real climb: still excused
        CHECK(ExcuseHolds(1, 200, 100));
    }
    {   // H3: notCarriedWhy, and how much of the block a caller's size gets (a v48 client's struct is 64 bytes: never past it)
        CHECK(InfoBytes(0) == 0 && InfoBytes(63) == 0 && InfoBytes(64) == 64 && InfoBytes(67) == 64 && InfoBytes(68) == 68 && InfoBytes(200) == 68);
        CHECK(ReportedWhy(kMovePhase_NotCarried, NotWhy::kOff, 250, true) == NotWhy::kOff);
        CHECK(ReportedWhy(kMovePhase_NotCarried, NotWhy::kOff, MoveTuning::kStaleMs + 1, true) == NotWhy::kNotAsked);   // old news
        CHECK(ReportedWhy(kMovePhase_Yielded, NotWhy::kOtherArea, 250, false) == NotWhy::kOtherArea);
        CHECK(ReportedWhy(kMovePhase_Yielded, NotWhy::kOtherArea, 5000, false) == NotWhy::kNone);
        for (const auto p : { kMovePhase_None, kMovePhase_Pending, kMovePhase_Travelling, kMovePhase_Standing, kMovePhase_Returning,
                              kMovePhase_Blocked, kMovePhase_Unreachable })
            CHECK(ReportedWhy(p, NotWhy::kOff, 0, true) == NotWhy::kNone);   // the reason of an earlier stretch is not this phase's
        for (const auto w : { NotWhy::kOtherArea, NotWhy::kDisabled, NotWhy::kWaiting, NotWhy::kStoodDown })
            CHECK(ReportedWhy(kMovePhase_NotCarried, w, 250, false) == w && ReportedWhy(kMovePhase_NotCarried, w, 250, true) == w);
    }
    {   // MFO review F3: Off / NoArea are said only once S3 looked in THIS run of dead picks and refused. One combat update every 50 ms:
        // S3 first, then (every 250 ms) the pick. Returns when a client first reads a reason that ends the order (0 = never).
        // a_live: the claim is live from here on (S3 sees nothing before). a_mendAt: S3 mends from here on (~0 = it refuses).
        const auto run = [](NotWhy a_why, std::uint64_t a_live, std::uint64_t a_mendAt, std::uint64_t a_looksFrom, std::uint64_t a_refused = 0) {
            DeadRun d;
            NotWhy  last = NotWhy::kNone;
            bool    mended = false;
            for (std::uint64_t t = 1000; t <= 3000; t += 10) {
                if (t % 50 == 0 && t >= a_live && t >= a_looksFrom && !mended) {
                    if (t >= a_mendAt) mended = true;
                    else a_refused = t;
                }
                if (t % 250 == 0) { last = mended ? NotWhy::kNone : a_why; d.Pick(last, t); }
                const auto say = ReportedWhy(kMovePhase_NotCarried, last, t % 250, RepairRefused(a_refused, d.sinceMs));
                if (CannotCarry(say)) return t;
                CHECK(say == (last == NotWhy::kNone ? NotWhy::kNone : NotWhy::kWaiting));
            }
            return std::uint64_t{ 0 };
        };
        for (const auto w : { NotWhy::kOff, NotWhy::kNoArea }) {
            CHECK(run(w, 0, ~0ull, 0) == 1000);        // S3 refused in the same update as the pick: said at once
            CHECK(run(w, 1001, ~0ull, 0) == 1050);     // the claim went live between S3 and the pick: one update later
            CHECK(run(w, 1001, 1050, 0) == 0);         // ... and that update mends it: a healthy order, never said
            CHECK(run(w, 0, 0, 1100) == 0);            // another selector answered first for two updates, then S3 mends it
            CHECK(run(w, 0, ~0ull, ~0ull) == 0);       // S3 never looks: the 3 s stall floor's
            CHECK(run(w, 0, ~0ull, ~0ull, 400) == 0);  // a refusal from before this run of dead picks does not count
        }
        CHECK(!RepairRefused(500, 0) && !RepairRefused(0, 0) && !RepairRefused(0, 500) && RepairRefused(500, 500) && !RepairRefused(499, 500));
    }
    {   // Seqlock: one writer rewriting the slot 1e6 times against 4 readers, 0 mixed snapshots.
        auto              slot = std::make_unique<Slot>();
        std::atomic<bool> stop{ false };
        std::atomic<long> mixed{ 0 }, good{ 0 };
        auto make = [](std::uint32_t i) {
            Snapshot s;
            s.fid = 0x14;
            s.owner = s.mode = s.flags = s.waypointCount = s.gen = s.rank = s.serial = s.chain = i;
            s.leashR = s.arriveR = static_cast<float>(i);
            for (auto& p : s.points) p = { static_cast<float>(i), static_cast<float>(i), static_cast<float>(i) };
            return s;
        };
        slot->Write(make(1));
        std::vector<std::thread> rd;
        for (int t = 0; t < 4; ++t)
            rd.emplace_back([&] {
                Snapshot s;
                while (!stop.load(std::memory_order_relaxed)) {
                    if (!slot->Read(0x14, s)) continue;
                    if (s == make(s.gen)) good.fetch_add(1, std::memory_order_relaxed);
                    else mixed.fetch_add(1, std::memory_order_relaxed);
                }
            });
        for (std::uint32_t i = 2; i < 1000000; ++i) slot->Write(make(i & 0xFFFFF));
        // Contended reads may all back off: give the readers an idle writer before stopping.
        while (good.load() < 1000) std::this_thread::yield();
        stop = true;
        for (auto& t : rd) t.join();
        CHECK(mixed.load() == 0);
        CHECK(good.load() >= 1000);
        Snapshot s;
        CHECK(!slot->Read(0x15, s) && !slot->Read(0, s));
    }
    std::printf(g_fail ? "move_order: %d FAILED of %d\n" : "move_order: PASS (%d failed of %d)\n", g_fail, g_n);
    return g_fail != 0;
}
