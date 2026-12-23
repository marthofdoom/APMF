#pragma once

#include "APMF_API.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <unordered_map>
#include <vector>

// ============================================================================
// THE STRICT MOVEMENT ORDER (ch.24 kApproach_Strict, ABI v48): the decision core.
//
// PURE LOGIC, std + APMF_API.h only, no engine type and no lock, so tools/move_order/move_order_test.cpp runs exactly
// this code. core/MoveOrder.cpp owns the seats, the slot table and every engine read.
// To add a mode: one row of Counts / Strict below. The tunables: MoveTuning.
// ============================================================================
namespace apmf::movelogic {

    // Labelled placeholders until the first field sessions are read (hm1-seat-brief 7.2).
    struct MoveTuning {
        static constexpr float         kDefaultArriveR = APMF_API::kMoveDefaultArriveR;
        static constexpr float         kMinArriveR     = APMF_API::kMoveMinArriveR;
        static constexpr std::uint32_t kMaxWaypoints   = APMF_API::kMoveMaxWaypoints;
        static constexpr std::uint64_t kLineMs         = 3000;    // per-actor status line
        static constexpr std::uint64_t kSilentMs       = 60000;   // live in combat and never asked: say so
        static constexpr std::uint64_t kPickGapMs      = 1000;    // a pick-to-pick gap counts at most this much phase time
        static constexpr std::uint64_t kStaleMs        = 1000;    // no pick for this long (the selector re-picks every 0.25 s): the
                                                                  //   phase of the last one is not reported any more
        static constexpr std::uint64_t kFailLineMs     = 2000;    // a failed path back: the engine's reason, per actor
        static constexpr std::uint64_t kFailMeshMs     = 10000;   // ... and what the navmesh is at both ends (it walks the loaded meshes)
        static constexpr std::uint64_t kChangeLineMs   = 500;     // phase-change / displaced lines, per order
        static constexpr std::uint64_t kRepointLineMs  = 1000;    // PUBLISHED / re-point SUMMARY lines, per actor
        static constexpr std::uint32_t kShortStopEnds  = 2;       // ended returns in a row without progress
        static constexpr float         kProgress       = 8.0f;    // a return that brought him this much nearer was progress
        // H-M1 P-B: a BLOCKED leg (the engine's return path failed, or it ended outside the leash).
        static constexpr std::uint64_t kBlockBackoffMs     = 1000;    // after a counted block he stands this long, then travels again
        static constexpr std::uint64_t kBlockWindowMs      = 10000;   // the counted blocks that end the order fall inside this
        static constexpr std::uint32_t kBlocksToUnreachable = 3;      //   many of them (MoveBlocks keeps exactly this many)
        static constexpr float         kBlockProgress      = 32.0f;   // nearer by this much from the first to the last: not unreachable
        // An order that cannot start (2026-12-22, plan-orders-never-start F-C). Picks come every 0.25 s and the standard area is
        // updated every 0.25 s (kHurryPeriod) in the same combat update; the longest healthy wait of 81 orders was 291 ms.
        static constexpr std::uint64_t kDeadAreaMs      = 1000;   // his area cannot carry the order for this long AND ...
        static constexpr std::uint32_t kDeadAreaPicks   = 3;      // ... this many picks in a row said so: the claim ends
        static constexpr std::uint64_t kExcuseSilentMs  = 1500;   // picks still running this long after the area's last update AND ...
        static constexpr std::uint32_t kExcusePicks     = 6;      // ... this many of them: a dead area, not a paused combat update
    };

    inline constexpr float kCoordBound = 4000000.0f;   // channels/CombatApproach.h kPointCoordBound (asserted there)

    // What the Movement Selector's value seats answer for one pick.
    enum class Pick : std::uint8_t {
        kOrig,     // every seat returns the engine's own answer
        kStand,    // child 0 (the native wait) says yes
        kTravel,   // child 4 (Return To Combat Area) says yes
        kDenyOnly, // Flee and Hide say no, every other seat returns the engine's own answer (every carried Free pick, every uncarried pick in force)
    };

    struct Order {
        std::uint32_t mode    = APMF_API::kMove_Free;
        std::uint32_t flags   = 0;
        float         leashR  = 0.0f;
        float         arriveR = 0.0f;
    };

    // The combat thread's per-order state (plain copy of the slot's atomics for one step).
    struct Runtime {
        std::uint32_t phase          = APMF_API::kMovePhase_Pending;
        std::uint32_t arrivedCount   = 0;
        std::uint32_t displacedCount = 0;
        std::uint64_t phaseSinceMs   = 0;
        // short stop (hm1-seat-brief section 6): returns that ended before arriveR
        std::uint32_t shortEnds  = 0;      // ended in a row without progress
        float         refDist    = 0.0f;   // the distance progress is measured from
        float         stopError  = 0.0f;   // the distance a short stop was accepted at (0 = none)
        std::uint32_t shortStops = 0;      // accepted
        std::uint32_t shortHolds = 0;      // outside the leash: short-path blocks (counted or excused)
        // blocks (H-M1 P-B): a failed return path (core/MoveOrder.cpp's M3) or a short path outside the leash (Step)
        std::uint64_t retryAtMs     = 0;   // after a counted block: he stands until then (phase Blocked)
        std::uint32_t blockedCount  = 0;   // counted blocks since the order
        std::uint32_t excusedBlocks = 0;   // blocks while his body was busy (attack, stagger, knock, scripted move): never counted
        std::uint32_t lastBlockWhy  = APMF_API::kMoveBlock_None;
        std::uint32_t blockN        = 0;   // counted blocks in the ring below (at most kBlocksToUnreachable), oldest first
        std::array<std::uint64_t, MoveTuning::kBlocksToUnreachable> blockMs{};
        std::array<float, MoveTuning::kBlocksToUnreachable>         blockDist{};
        // H-M1 P-C: how this order took over from the one it replaced in place (SetMoveOrder): a Renewal, consumed by the
        // first carried pick.
        std::uint32_t renew      = 0;
        std::uint32_t interrupts = 0;   // one-pick interrupts of a path to the old point (a re-point in flight)
    };

    constexpr bool Strict(std::uint32_t a_mode) {
        return a_mode == APMF_API::kMove_Stand || a_mode == APMF_API::kMove_GoTo || a_mode == APMF_API::kMove_Kite ||
               a_mode == APMF_API::kMove_Path;
    }
    // Modes whose arrival is reported (once per order).
    constexpr bool Counts(std::uint32_t a_mode) { return Strict(a_mode) && a_mode != APMF_API::kMove_Stand; }

    inline void SetPhase(Runtime& a_r, std::uint32_t a_phase, std::uint64_t a_now) {
        if (a_r.phase == a_phase) return;
        a_r.phase        = a_phase;
        a_r.phaseSinceMs = a_now;
    }

    inline void BeginTravel(Runtime& a_r, std::uint32_t a_phase, float a_dist, std::uint64_t a_now) {
        SetPhase(a_r, a_phase, a_now);
        a_r.shortEnds = 0;
        a_r.refDist   = a_dist;
        a_r.stopError = 0.0f;
    }

    // His body is busy (the excuse of a block, hm1-seat-brief section 6): a MELEE attack state (draw to bash, 1 to 6: the
    // swing's root motion owns the body), a knock state (down, ragdoll), a stagger, or a scripted move. A bow or a spell in
    // any of its states is NOT busy: an archer holds a drawn bow the whole fight and walks with it. Raw engine values
    // (ActorState ATTACK_STATE_ENUM, KNOCK_STATE_ENUM) so the host test runs this exactly. Busy = any bit.
    enum BodyBit : std::uint32_t { kBodyAttack = 1u << 0, kBodyKnock = 1u << 1, kBodyStagger = 1u << 2, kBodyScripted = 1u << 3 };
    constexpr std::uint32_t BodyBits(std::uint32_t a_attackState, std::uint32_t a_knockState, bool a_staggered, bool a_animDriven) {
        return ((a_attackState >= 1 && a_attackState <= 6) ? kBodyAttack : 0u) | (a_knockState != 0 ? kBodyKnock : 0u) |
               (a_staggered ? kBodyStagger : 0u) | (a_animDriven ? kBodyScripted : 0u);
    }
    // The one busy state that pauses the melee refusal's STALL clock (MoveSuppressLogic.h Pick): the swing he is finishing. A stagger
    // or a knock-down does not: a man who is beaten and cannot get away hits back after kStallMs (review F2 of feat/chain-sneak).
    constexpr bool FinishingSwing(std::uint32_t a_body) { return (a_body & kBodyAttack) != 0; }

    // The block's why from the failed path's status at its last update's entry (CombatPath +0x18, core/MoveProbe.cpp P2):
    // 2 (following) or 3 (paused) = a path that ran and was lost; anything else (1 never followed, 6 the async build) = none
    // could be built.
    constexpr std::uint32_t FailWhy(std::int32_t a_prevStatus) {
        return a_prevStatus == 2 || a_prevStatus == 3 ? static_cast<std::uint32_t>(APMF_API::kMoveBlock_PathFollow)
                                                      : static_cast<std::uint32_t>(APMF_API::kMoveBlock_PathBuild);
    }

    // One block of the travel leg, `a_dist` from the target at `a_now`. Excused (his body was busy): counted apart, retried
    // at the next pick, never toward Unreachable. Counted: he stands kBlockBackoffMs (phase Blocked), then travels again.
    // kBlocksToUnreachable counted blocks inside kBlockWindowMs that did not bring him kBlockProgress nearer (first to
    // last; a NaN distance is no progress) make the order Unreachable: true. Unreachable is final for the order.
    inline bool Block(Runtime& a_r, float a_dist, std::uint64_t a_now, std::uint32_t a_why, bool a_excused) {
        constexpr std::uint32_t N = MoveTuning::kBlocksToUnreachable;
        a_r.lastBlockWhy = a_why;
        if (a_r.phase == APMF_API::kMovePhase_Unreachable) return true;
        if (a_excused) {
            ++a_r.excusedBlocks;
            return false;
        }
        ++a_r.blockedCount;
        if (a_r.blockN == N) {
            for (std::uint32_t i = 1; i < N; ++i) {
                a_r.blockMs[i - 1]   = a_r.blockMs[i];
                a_r.blockDist[i - 1] = a_r.blockDist[i];
            }
            --a_r.blockN;
        }
        a_r.blockMs[a_r.blockN]   = a_now;
        a_r.blockDist[a_r.blockN] = a_dist;
        ++a_r.blockN;
        a_r.retryAtMs = a_now + MoveTuning::kBlockBackoffMs;
        if (a_r.blockN == N && a_now - a_r.blockMs[0] <= MoveTuning::kBlockWindowMs &&
            !(a_r.blockDist[0] - a_dist >= MoveTuning::kBlockProgress)) {
            SetPhase(a_r, APMF_API::kMovePhase_Unreachable, a_now);
            return true;
        }
        SetPhase(a_r, APMF_API::kMovePhase_Blocked, a_now);
        return false;
    }

    // Harbinger 1b's verdict on the claim, as the movement pick reads it (ch.24 Poll publishes it from S1's seat flags:
    // kSeatRanked / kSeatStood, rebuilt by EVERY S1 update, both zeroed by a new declaration, Engage or OnOwnerChanged, and
    // untouched by SetMoveOrder). kUnjudged = S1 has not run since the declaration (window (a), the first ~1 s of a NEW
    // order); kRanks = the claim outranks the source its area substitutes; kStood = it does not (APMF_Sources.ini), the
    // area's own source stands and the order is not in force.
    enum class Rank : std::uint32_t { kUnjudged = 0, kRanks = 1, kStood = 2 };
    constexpr Rank RankOf(bool a_ranked, bool a_stood) { return a_stood ? Rank::kStood : a_ranked ? Rank::kRanks : Rank::kUnjudged; }

    // The pick's carry from the area read (combatapproach::CarryOf, a pure read made on EVERY pick, passed or not) and the
    // engine's passed children (Essential Down / Flight / Exit Water: the order never overrides those). A passed pick never
    // carries, but a higher-priority area current under it stays kOutranked (review free-flee-hole F2: the "not in force"
    // gate below must see it on a passed pick too). Templated on the enum so the host test runs the same code.
    template <class C>
    constexpr C PickCarry(C a_read, bool a_passed) { return a_passed && a_read == C::kCarried ? C::kNot : a_read; }

    // One pick whose area does NOT carry the order's target: the area is off, inactive, not yet carrying the point (a new
    // order, a re-point, CarryNow refused or missed, every uncarried Free pick: Free waits for S1), or the engine was passed
    // Flight / Exit Water (the order never overrides those). Nothing of ours stands or travels him, but the engine's Flee
    // and Hide are refused (Pick::kDenyOnly) on EVERY such pick, in every mode, Free included (marth 2026-12-08: "Not the
    // engines, yes to sentient AI or Gambits"; principle 2, no hole): the selector takes the FIRST non-zero child, and Exit
    // Water (child 5) comes after Flee (2) and Hide (3), so an engine yes there would otherwise win over it. A flee that
    // already runs (it switched his area off) is dropped at the selector's next re-pick the same way.
    // Two gates only, both "the order is not in force" (marth 2026-12-08 follow-up ruling): `a_outranked` (a higher-priority
    // area is current, passed pick or not: a package's HoldPosition forces and wins, ch.24's DENY-COMPLETENESS note) and
    // `a_rank` == kStood (Harbinger 1b stood the claim down: the area's own source stands). kUnjudged REFUSES: a NEW order
    // refuses from its first pick, before S1's first verdict (window (a)), until the claim actually loses on priority.
    constexpr Pick Uncarried(bool a_outranked, Rank a_rank) {
        return !a_outranked && a_rank != Rank::kStood ? Pick::kDenyOnly : Pick::kOrig;
    }

    // ---- WHY an uncarried pick was uncarried (2026-12-22, plan-orders-never-start F-C.1) -------------------------------
    // What the pick reads of his combat areas on his own combat thread (combatapproach::FactsOf); the game thread prints it.
    enum class AreaKind : std::uint32_t { kNone = 0, kHisStandard = 1, kOther = 2 };
    struct AreaFacts {
        AreaKind      current    = AreaKind::kNone;   // the controller's current area
        std::int32_t  priority   = 0;                 // its priority (the engine's pick key; the standard area's is 1)
        bool          own        = false;             // a standard area of this controller is in its areas array
        std::uint32_t ownActive  = 0;                 // that area's +0x2C: 0 = the engine never updates or picks it
        std::uint32_t ownEnabled = 0;                 // that area's +0x2D
    };
    // Append-only (the client reads it: APMF_API::MoveNotCarriedWhy has the same numbers).
    enum class NotWhy : std::uint32_t {
        kNone        = 0,   // carried, or the engine was passed Flight / Exit Water / Essential Down
        kNoArea      = 1,   // no standard area of his own exists: nothing can carry the order
        kOtherArea   = 2,   // another area is current
        kOff         = 3,   // his standard area is switched OFF (+0x2C == 0)
        kDisabled    = 4,   // the engine disabled it (fleeing, or not high process)
        kWaiting     = 5,   // on and enabled: it waits for S1's next update
        kStoodDown   = 6,   // Harbinger 1b: the claim does not outrank the area's source
        kNotAsked    = 7,   // no pick for MoveTuning::kStaleMs, or a foreign movement tree: nothing newer is known (ReportedWhy)
    };
    static_assert(static_cast<std::uint32_t>(NotWhy::kNone) == APMF_API::kMoveNotCarried_None &&
                  static_cast<std::uint32_t>(NotWhy::kNoArea) == APMF_API::kMoveNotCarried_NoArea &&
                  static_cast<std::uint32_t>(NotWhy::kOtherArea) == APMF_API::kMoveNotCarried_OtherArea &&
                  static_cast<std::uint32_t>(NotWhy::kOff) == APMF_API::kMoveNotCarried_AreaOff &&
                  static_cast<std::uint32_t>(NotWhy::kDisabled) == APMF_API::kMoveNotCarried_AreaDisabled &&
                  static_cast<std::uint32_t>(NotWhy::kWaiting) == APMF_API::kMoveNotCarried_Waiting &&
                  static_cast<std::uint32_t>(NotWhy::kStoodDown) == APMF_API::kMoveNotCarried_StoodDown &&
                  static_cast<std::uint32_t>(NotWhy::kNotAsked) == APMF_API::kMoveNotCarried_NotAsked);
    constexpr NotWhy WhyNot(const AreaFacts& a_f, Rank a_rank) {
        if (a_f.current == AreaKind::kOther) return NotWhy::kOtherArea;
        if (!a_f.own) return NotWhy::kNoArea;
        if (a_f.ownActive == 0) return NotWhy::kOff;
        if (a_f.ownEnabled == 0) return NotWhy::kDisabled;
        return a_rank == Rank::kStood ? NotWhy::kStoodDown : NotWhy::kWaiting;
    }

    // ---- THE TAIL OF A RETURN LEAF (2026-12-22, plan-orders-never-start F-A) --------------------------------------------
    // The engine's Return To Combat Area leaf switches the area off when its path fails, whoever's point it was walking to. A
    // leaf that set out towards a bound of ch.24's is ch.24's until it ends, whether or not the claim still stands: such an
    // actor has an open TAIL. Open (GAME THREAD: channels/CombatApproach.cpp, every time a carried bound stops being live) and
    // Reset; closed by the leaf's end or its next act() (his own combat thread), or when he leaves combat (game thread).
    // Lock-free: a slot is one atomic FormID, only the game thread fills an empty one, whoever closes takes it by compare-exchange.
    // The table does not know WHOSE walk a slot stands for (Open on an open one keeps it, for both): a combat thread that closes
    // because the bound is a live claim's holds the claims' lock across that answer and Close, or the claim could end in between.
    class TailTable {
    public:
        static constexpr std::size_t kSlots = APMF_API::kMoveMaxOrders;
        bool Any() const { return m_open.load(std::memory_order_relaxed) != 0; }   // the hot path's one load
        bool IsOpen(std::uint32_t a_fid) const {
            if (a_fid == 0 || !Any()) return false;
            for (const auto& s : m_fid)
                if (s.load(std::memory_order_acquire) == a_fid) return true;
            return false;
        }
        // Game thread. False = no room (nothing is tracked for him: the caller says it).
        bool Open(std::uint32_t a_fid) {
            if (a_fid == 0) return false;
            if (IsOpen(a_fid)) return true;
            for (auto& s : m_fid) {
                std::uint32_t none = 0;
                m_open.fetch_add(1, std::memory_order_acq_rel);   // first: a reader that sees the slot sees Any()
                if (s.compare_exchange_strong(none, a_fid, std::memory_order_acq_rel)) return true;
                m_open.fetch_sub(1, std::memory_order_acq_rel);
            }
            return false;
        }
        bool Close(std::uint32_t a_fid) {
            if (a_fid == 0) return false;
            for (auto& s : m_fid) {
                std::uint32_t fid = a_fid;
                if (s.compare_exchange_strong(fid, 0, std::memory_order_acq_rel)) {
                    m_open.fetch_sub(1, std::memory_order_acq_rel);
                    return true;
                }
            }
            return false;
        }
        std::uint32_t At(std::size_t a_i) const { return m_fid[a_i].load(std::memory_order_acquire); }
        std::uint32_t Count() const { return m_open.load(std::memory_order_relaxed); }

    private:
        std::array<std::atomic<std::uint32_t>, kSlots> m_fid{};
        std::atomic<std::uint32_t>                     m_open{ 0 };
    };

    // The leaf of an actor with an open tail ended (path status 0, 4 or 5). `a_was` / `a_now`: the area's active byte before and
    // after the engine's own update (-1 = not a standard area). `a_stillBound`: his current area STILL carries the bound of a
    // claim that is over (at most one combat update after a release, until S3 or S1 puts the engine's own geometry back): the
    // leaf's next run would set out to our point again, so the tail stays open.
    struct TailStep {
        bool repair = false;   // this very update switched the area off: the write is ours to deny
        bool close  = false;
    };
    constexpr TailStep TailEnd(std::int32_t a_status, int a_was, int a_now, bool a_stillBound) {
        if (a_status != 0 && a_status != 4 && a_status != 5) return {};
        return { a_status == 5 && a_was == 1 && a_now == 0, !a_stillBound };
    }
    // The bound his area carries now is a finished one: marked for the put-back (its claim ended), or a claim's that no live claim
    // declares any more (a re-point, whose record is not marked). A Harbinger-internal bound that is not marked is live.
    // The live claim's own: it declares exactly that geometry now, or it was carried at least once since it was declared (Apply
    // zeroes `applied`). S1 erases an area's record before it writes the next one, so from the first carry on every unmarked claim
    // record is this declaration's. Geometry alone does not say it: a plain claim's X moves, and Poll (100 ms) rewrites `want`
    // between two of S1's writes (250 ms).
    constexpr bool LiveClaimsOwn(bool a_live, bool a_sameGeo, std::uint32_t a_applied) { return a_live && (a_sameGeo || a_applied != 0); }
    constexpr bool FinishedBound(bool a_putBackDue, bool a_internal, bool a_liveClaimsOwn) {
        return a_putBackDue || (!a_internal && !a_liveClaimsOwn);
    }
    // The leaf's act(): a new run. The engine's own, on its own area, unless the area still carries the finished bound.
    constexpr bool TailActCloses(bool a_stillBound) { return !a_stillBound; }

    // ---- AN AREA FOUND OFF WHEN A CLAIM STARTS (2026-12-22, plan-orders-never-start F-B) -------------------------------
    // Under a live claim an area that is off is a competing state with total influence on the claimed facet: S3 switches it on
    // (once per declaration) before the same combat update's UpdateAreas, and it is switched off again when the claim ends.
    enum class OffStep : std::uint8_t {
        kNone,      // no live claim, or his standard area is on
        kMend,      // off, and nothing of ours touched it: on now, off again at the claim's end (FoundOffTable)
        kMendOwn,   // off under the record of this actor's PREVIOUS declaration (a re-point): the walk to our old point did it, on
                    //   for good, as M3 and F3 do
        kRefuse,    // it cannot be mended: no standard area of his own, or it went off again after this declaration was carried
                    //   or mended (a second repair would hide a failure): the order ends by CannotStart
    };
    struct OffFacts {
        bool live    = false;   // his ch.24 claim is live
        bool strict  = false;
        bool own     = false;   // a standard area of this controller exists
        bool active  = false;
        bool record  = false;   // the touched-area table holds a record of his for it
        bool carried = false;   // the area carried this declaration's bound at least once
        bool mended  = false;   // this declaration was mended already
    };
    constexpr OffStep FoundOff(const OffFacts& a_f) {
        if (!a_f.live || (a_f.own && a_f.active)) return OffStep::kNone;
        if (!a_f.own || a_f.mended) return OffStep::kRefuse;
        if (a_f.record) return a_f.carried ? OffStep::kRefuse : OffStep::kMendOwn;
        // Carried, and no record any more: the engine's own update took the area back (it was disabled) and the engine's own
        // walk failed. A plain claim that was carried ends by the stall floor, as designed: only a strict one is mended.
        return a_f.carried && !a_f.strict ? OffStep::kRefuse : OffStep::kMend;
    }

    // The areas FoundOff switched on, until they are off again. The caller holds the area lock (unique) for every call but Due.
    // In its own table: an area's own record is erased by every update of the area (S1's step 1) and rewritten by CarryNow.
    class FoundOffTable {
    public:
        std::uint32_t Due() const { return m_due.load(std::memory_order_relaxed); }   // records Step has work for (lock-free gate)
        std::size_t   Size() const { return m_map.size(); }
        std::vector<std::uint32_t> Actors() const {
            std::vector<std::uint32_t> v;
            for (const auto& [area, r] : m_map) v.push_back(r.actor);
            return v;
        }
        void          Note(void* a_area, std::uint32_t a_actor, const void* a_ctl) { m_map[a_area] = Rec{ a_actor, a_ctl, false, false }; Count(); }
        void          End(std::uint32_t a_actor) {   // his claim is over
            for (auto& [area, r] : m_map)
                if (r.actor == a_actor) r.off = true;
            Count();
        }
        // A new claim of his goes live before Step ran (S3 can be late: a selector of higher priority answered first): the area is
        // the new claim's from here on, and goes off when THAT one ends. A pending `saved` stays due (Step switches it on again).
        void          Inherit(std::uint32_t a_actor) {
            for (auto& [area, r] : m_map)
                if (r.actor == a_actor) r.off = false;
            Count();
        }
        // His own combat thread, controller `a_ctl` running. a_alive(area): it is one of the controller's areas and a standard
        // one. a_set(area, byte) writes its active byte. Returns the areas switched off for good.
        template <class Alive, class Set>
        std::uint32_t Step(const void* a_ctl, Alive a_alive, Set a_set) {
            std::uint32_t n = 0;
            for (auto it = m_map.begin(); it != m_map.end();) {
                if (it->second.ctl != a_ctl || (!it->second.off && !it->second.saved)) { ++it; continue; }
                const bool alive = a_alive(it->first);
                if (alive) a_set(it->first, it->second.off ? 0 : 1);
                if (it->second.off && alive) ++n;
                if (it->second.off || !alive) it = m_map.erase(it);
                else { it->second.saved = false; ++it; }
            }
            Count();
            return n;
        }
        // Before the game writes a save: the engine's own state (off) in every one; Step switches those of a standing claim on
        // again. a_alive(area, actor, ctl).
        template <class Alive, class Set>
        void Save(Alive a_alive, Set a_set) {
            for (auto it = m_map.begin(); it != m_map.end();) {
                if (!a_alive(it->first, it->second.actor, it->second.ctl)) { it = m_map.erase(it); continue; }
                a_set(it->first, 0);
                it->second.saved = true;
                ++it;
            }
            Count();
        }
        template <class Over>
        void Drop(Over a_over) {   // a_over(actor): his fight is over, the controller and its areas are gone
            for (auto it = m_map.begin(); it != m_map.end();) it = a_over(it->second.actor) ? m_map.erase(it) : std::next(it);
            Count();
        }

    private:
        struct Rec { std::uint32_t actor = 0; const void* ctl = nullptr; bool off = false, saved = false; };
        void Count() {
            std::uint32_t n = 0;
            for (const auto& [area, r] : m_map) n += r.off || r.saved ? 1u : 0u;
            m_due.store(n, std::memory_order_relaxed);
        }
        std::unordered_map<void*, Rec> m_map;
        std::atomic<std::uint32_t>     m_due{ 0 };
    };

    // ---- AN ORDER THAT CANNOT START ENDS SOON (F-C.2, F-C.3) ----
    constexpr bool CannotCarry(NotWhy a_w) { return a_w == NotWhy::kNoArea || a_w == NotWhy::kOff; }
    // The run of uncarried picks in a row whose reason no waiting cures (the pick writes it, Poll reads it).
    struct DeadRun {
        std::uint64_t sinceMs = 0;
        std::uint32_t picks   = 0;
        constexpr void Pick(NotWhy a_w, std::uint64_t a_now) {
            if (!CannotCarry(a_w)) { sinceMs = 0; picks = 0; return; }
            if (picks++ == 0) sinceMs = a_now;
        }
    };
    // The repair comes first, always: S3 looked at his area in THIS run of dead picks (`a_sinceMs`: DeadRun, 0 = none) and could not
    // mend it. `a_refusedMs`: when it last did (0 = never; S3 runs before the pick, a refusal in the same combat update has the same ms).
    constexpr bool RepairRefused(std::uint64_t a_refusedMs, std::uint64_t a_sinceMs) {
        return a_refusedMs != 0 && a_sinceMs != 0 && a_refusedMs >= a_sinceMs;
    }
    constexpr bool CannotStart(const DeadRun& a_r, std::uint64_t a_refusedMs, std::uint64_t a_now) {
        return a_r.picks >= MoveTuning::kDeadAreaPicks && a_now >= a_r.sinceMs && a_now - a_r.sinceMs >= MoveTuning::kDeadAreaMs &&
               RepairRefused(a_refusedMs, a_r.sinceMs);
    }
    // The picks since the area's last update, counted at every sweep (GAME THREAD).
    struct PickWatch {
        std::uint64_t sinceMs = 0;
        std::uint32_t base    = 0;
        constexpr std::uint32_t Since(std::uint64_t a_sinceMs, std::uint32_t a_picks) {
            if (a_sinceMs != sinceMs || a_picks < base) { sinceMs = a_sinceMs; base = a_picks; }   // an update, or a new order's counters
            return a_picks - base;
        }
    };
    // A scripted move excuses the stall floor because the whole combat update stands still in it. UpdateAreas runs in the same
    // update as the movement pick, right before it: picks that keep running while the area is not updated mean a dead area.
    constexpr bool ExcuseHolds(std::uint32_t a_picksSince, std::uint64_t a_lastPickMs, std::uint64_t a_sinceMs) {
        return !(a_picksSince >= MoveTuning::kExcusePicks && a_lastPickMs >= a_sinceMs + MoveTuning::kExcuseSilentMs);
    }

    // One return's walking time. A return that has not ended, or that ended anywhere but Standing, is in no mean.
    struct WalkBack {
        std::uint64_t openMs = 0, doneMs = 0;
        std::uint32_t done = 0;
        void Book(std::uint32_t a_was, std::uint32_t a_next, std::uint64_t a_gapMs) {
            if (a_was != APMF_API::kMovePhase_Returning) return;
            openMs += a_gapMs;
            if (a_next == APMF_API::kMovePhase_Returning) return;
            if (a_next == APMF_API::kMovePhase_Standing) {
                doneMs += openMs;
                ++done;
            }
            openMs = 0;
        }
        std::uint64_t MeanMs() const { return done ? doneMs / done : 0; }
    };

    // The order waits for the engine's next 1.0 s look at his area (a fresh claim, or one right after another): look
    // now, once per order. Only an area the engine updates (active) and can pick (enabled).
    inline constexpr float kHurryPeriod = 0.25f;   // the bound's own period (channels/CombatApproach.cpp asserts it)
    constexpr bool HurryDue(bool a_hurried, bool a_active, bool a_enabled, float a_period) {
        return !a_hurried && a_active && a_enabled && a_period > kHurryPeriod;
    }

    // The phase to report `a_silentMs` after the last pick.
    constexpr std::uint32_t PhaseNow(std::uint32_t a_phase, std::uint32_t a_passed, std::uint64_t a_silentMs) {
        using namespace APMF_API;
        if (a_phase == kMovePhase_None || a_phase == kMovePhase_Pending || a_phase == kMovePhase_Unreachable ||
            a_silentMs <= MoveTuning::kStaleMs)
            return a_phase;   // Unreachable stays: the claim is ending on it (channels/CombatApproach.cpp Poll)
        return (a_passed & kMovePass_EssentialDown) != 0 ? static_cast<std::uint32_t>(kMovePhase_Yielded)
                                                         : static_cast<std::uint32_t>(kMovePhase_NotCarried);
    }

    // ... and the reason with it (APMF_MoveOrderInfo::notCarriedWhy). `a_phase`: PhaseNow's answer. A client gives an order up on the
    // two reasons no waiting cures, so they are said only once the repair has refused (`a_refused`: RepairRefused); until then he waits.
    constexpr NotWhy ReportedWhy(std::uint32_t a_phase, NotWhy a_last, std::uint64_t a_silentMs, bool a_refused) {
        if (CannotCarry(a_last) && !a_refused) a_last = NotWhy::kWaiting;
        if (a_phase == APMF_API::kMovePhase_NotCarried) return a_silentMs > MoveTuning::kStaleMs ? NotWhy::kNotAsked : a_last;
        return a_phase == APMF_API::kMovePhase_Yielded && a_silentMs <= MoveTuning::kStaleMs ? a_last : NotWhy::kNone;
    }
    // How much of an APMF_MoveOrderInfo a caller's `size` gets: whole versions only.
    constexpr std::uint32_t InfoBytes(std::uint32_t a_callerSize) {
        return a_callerSize >= APMF_API::kMoveOrderInfoV51Size ? APMF_API::kMoveOrderInfoV51Size
               : a_callerSize >= APMF_API::kMoveOrderInfoV48Size ? APMF_API::kMoveOrderInfoV48Size : 0u;
    }

    // H-M1 P-B (review F1 of c476a91): a return path M3 saw end or fail is THIS order's only when the last pick was our
    // Travel. M3 counts every status 0 / 4 / 5 of a strict actor's return leaf, including paths the engine started on its
    // own pick (an uncarried Yielded / NotCarried stretch answers Pick::kOrig / kDenyOnly), as P-A's `lastPick == kTravel`
    // guard excluded.
    constexpr bool TravelOwned(std::uint32_t a_lastPick) { return a_lastPick == static_cast<std::uint32_t>(Pick::kTravel); }
    // The short stop's `a_returnEnded` for one carried pick: M3's end count `a_done` moved since the copy `a_seen` the
    // previous carried pick left (the caller always catches the copy up), and the path was our Travel's.
    constexpr bool ReturnEnded(std::uint32_t a_seen, std::uint32_t a_done, std::uint32_t a_lastPick) {
        return a_seen != a_done && TravelOwned(a_lastPick);
    }

    // H-M1 P-C (hm1-seat-brief 7.2 "A new order on a live claim"): SetMoveOrder replaced the order IN PLACE (`a_inPlace`:
    // the runtime that ran belongs to the same unbroken chain of orders, same actor, same slot). How the new order starts:
    //   kKeepStanding: the point did not move (only radii, flags or mode changed) and he was Standing. The first carried
    //     pick keeps him Standing when he is inside the new leash: no Travel answer, the wait leaf is never interrupted.
    //   kInterrupt: the point moved while our Travel pick ran (Travelling or Returning). The return leaf read its goal
    //     at enter, so the running path still ends at the OLD centre and a 4 -> 4 pick interrupts nothing. The first
    //     carried pick answers Stand ONCE (the selector stores 0 and interrupts the path), the next one travels to the
    //     new centre. At most one pick (0.25 s) per re-point in flight.
    //   kFresh: everything else (by distance, as any new order).
    // KeepStanding keeps him standing only where the new order would stand him: inside leashR for Stand, inside arriveR
    // for GoTo / Kite (their arrival is `dist <= arriveR`, review F1 of 214285c); anything farther goes by distance.
    // `a_prevFree`: the order this one replaced was kMove_Free (marth 2026-12-08: "Free at the new spot"). Under Free the
    // engine's own picks ran, its own Return To Combat Area included, whose leaf read the Free centre (the last order's
    // point) at enter: a moved point interrupts that path once (kInterrupt), the same point needs nothing (kFresh). Nothing
    // of ours stood him, so never kKeepStanding.
    enum Renewal : std::uint32_t { kRenewFresh = 0, kRenewKeepStanding = 1, kRenewInterrupt = 2 };
    constexpr std::uint32_t Renew(bool a_inPlace, std::uint32_t a_prevPhase, std::uint32_t a_prevPick, bool a_samePoint,
                                  bool a_prevFree = false) {
        using namespace APMF_API;
        if (!a_inPlace) return kRenewFresh;
        if (a_prevFree) return a_samePoint ? kRenewFresh : kRenewInterrupt;
        if (a_samePoint) return a_prevPhase == kMovePhase_Standing ? kRenewKeepStanding : kRenewFresh;
        return a_prevPick == static_cast<std::uint32_t>(Pick::kTravel) &&
                       (a_prevPhase == kMovePhase_Travelling || a_prevPhase == kMovePhase_Returning)
                   ? kRenewInterrupt
                   : kRenewFresh;
    }

    // H-M1 P-C kMove_Free through SetMoveOrder (marth 2026-12-08: "Free at the new spot"). He fights free (nothing of ours
    // stands or travels him: every seat but Flee and Hide answers the engine's own value) but stays leashed: his ch.24 area
    // carries the LAST ORDER'S POINT with the claim's own R (Validate fills leashR = the claim's R and refuses a radius on
    // Free). Where that centre is after SetMoveOrder stores `a_mode` on a claim whose current centre is `a_had`
    // (`a_set` false = no order was set since the claim was filed: the implicit Stand at the claim's own point):
    //   a point mode names its own (`a_pos`); Free keeps the last order's; Free with no earlier order: the claim's own.
    // `own` false = the claim's own point (the declared point, or the target's position for a reference claim).
    struct OrderAt {
        bool  own = false;
        float pos[3]{};
    };
    constexpr OrderAt NextOrderAt(const OrderAt& a_had, bool a_set, std::uint32_t a_mode, const float* a_pos) {
        if (a_mode != APMF_API::kMove_Free) return OrderAt{ true, { a_pos[0], a_pos[1], a_pos[2] } };
        return a_set ? a_had : OrderAt{};
    }

    // One CARRIED pick under kMove_Free (the area carries the Free centre). The answer is always Pick::kDenyOnly (marth
    // 2026-12-08: "Not the engines, yes to sentient AI or Gambits"): Flee and Hide are refused exactly as under a strict
    // order, every other seat (Essential Down, Return To Combat Area) returns the engine's own value. An UNCARRIED pick under
    // Free answers what the strict modes answer there (Uncarried: Flee and Hide refused unless the order is not in force).
    // The client's own flee / hide (a scripted or package flee, a sentient-AI or gambit decision) never goes through these
    // seats and is not touched.
    // GetMoveOrderState's phase under Free says where he is against the leash, never what of ours moves him:
    //   Standing  = inside the claim's R (fighting free there; "standing" is the leash state, not a stand-still),
    //   Returning = outside it (the engine's own Return To Combat Area walks him back): displacedCount counts each
    //               Standing -> Returning.
    // Pending (no pick yet), Yielded and NotCarried are reported exactly as under the strict modes (the caller's uncarried
    // road). Never Travelling, Blocked or Unreachable, and arrivedCount stays 0 (Free has no arrival). A renewal is
    // consumed (nothing of ours runs).
    inline Pick FreeStep(const Order& a_o, Runtime& a_r, float a_dist, std::uint64_t a_now) {
        using namespace APMF_API;
        a_r.renew         = kRenewFresh;
        const bool inside = a_dist <= a_o.leashR;   // a NaN distance is outside
        if (!inside && a_r.phase == kMovePhase_Standing) ++a_r.displacedCount;
        SetPhase(a_r, inside ? kMovePhase_Standing : kMovePhase_Returning, a_now);
        return Pick::kDenyOnly;
    }

    // What the Flee (child 2) and Hide (child 3) value seats answer for one pick, given the engine's own value: any pick but
    // kOrig refuses them (a strict order's Stand / Travel, the uncarried kDenyOnly, and every carried kMove_Free pick).
    // kOrig comes only from an order not in force (Uncarried's two gates) or no order at all.
    constexpr std::uint32_t FleeHideAnswer(Pick a_pick, std::uint32_t a_engine) { return a_pick == Pick::kOrig ? a_engine : 0; }

    // One pick: the actor is `a_dist` from the current target, which his combat area carries. `a_returnEnded` = a
    // Return To Combat Area path he followed has ended since the last pick (status 0 or 4, M3 saw it). `a_busy` = his body
    // is busy (attack, stagger, knock, scripted move): a short path then is an excused block.
    inline Pick Step(const Order& a_o, Runtime& a_r, float a_dist, std::uint64_t a_now, bool a_returnEnded = false,
                     bool a_busy = false) {
        using namespace APMF_API;
        if (!Strict(a_o.mode)) return Pick::kOrig;
        if (a_r.phase == kMovePhase_Unreachable) return Pick::kStand;   // the claim ends on it
        if (a_now < a_r.retryAtMs) {   // the back-off of a counted block: he stands, he does not chase
            SetPhase(a_r, kMovePhase_Blocked, a_now);
            return Pick::kStand;
        }
        if (a_r.renew != kRenewFresh) {   // H-M1 P-C: the first carried pick of an order that replaced another in place
            const std::uint32_t rn = a_r.renew;
            a_r.renew              = kRenewFresh;
            // Stand: anywhere inside the leash. GoTo / Kite: only inside arriveR (an arrival); farther, by distance below.
            if (rn == kRenewKeepStanding && a_dist <= (Counts(a_o.mode) ? a_o.arriveR : a_o.leashR)) {
                if (Counts(a_o.mode) && a_r.arrivedCount == 0) a_r.arrivedCount = 1;   // he holds the point already
                SetPhase(a_r, kMovePhase_Standing, a_now);
                return Pick::kStand;
            }
            if (rn == kRenewInterrupt && !(a_dist <= a_o.arriveR)) {
                BeginTravel(a_r, kMovePhase_Travelling, a_dist, a_now);
                ++a_r.interrupts;
                return Pick::kStand;   // the interrupt: the next pick (still Travelling) answers Travel
            }
        }
        switch (a_r.phase) {
        case kMovePhase_Standing:
            if (a_dist <= a_o.leashR) return Pick::kStand;
            ++a_r.displacedCount;
            BeginTravel(a_r, kMovePhase_Returning, a_dist, a_now);
            return Pick::kTravel;
        case kMovePhase_Travelling:
        case kMovePhase_Returning:
            break;
        default:   // Pending, Blocked after its back-off, or back from Yielded / NotCarried: by distance, no history
            BeginTravel(a_r, kMovePhase_Travelling, a_dist, a_now);
            break;
        }
        if (!(a_dist <= a_o.arriveR)) {   // a NaN distance travels
            if (!a_returnEnded) return Pick::kTravel;
            if (a_r.refDist - a_dist >= MoveTuning::kProgress) {
                a_r.shortEnds = 0;
                a_r.refDist   = a_dist;
                return Pick::kTravel;
            }
            if (++a_r.shortEnds < MoveTuning::kShortStopEnds) return Pick::kTravel;
            a_r.shortEnds = 0;
            if (!(a_dist <= a_o.leashR)) {   // the engine's path ends outside the leash: a block
                ++a_r.shortHolds;
                a_r.refDist = a_dist;   // the next try is measured from here
                if (Block(a_r, a_dist, a_now, kMoveBlock_ShortPath, a_busy)) return Pick::kStand;
                return a_busy ? Pick::kTravel : Pick::kStand;
            }
            a_r.stopError = a_dist;
            ++a_r.shortStops;
        }
        if (Counts(a_o.mode) && a_r.arrivedCount == 0) a_r.arrivedCount = 1;
        a_r.blockN = 0;   // he is there: earlier blocks say nothing about the next leg
        SetPhase(a_r, kMovePhase_Standing, a_now);
        return Pick::kStand;
    }

    inline bool CoordOk(float a_v) { return a_v >= -kCoordBound && a_v <= kCoordBound; }   // false for NaN

    // The radii rule, after the defaults are filled in. The claim's own R goes through this too (arriveR = the default).
    inline bool RadiiOk(float a_leashR, float a_arriveR) {
        return std::isfinite(a_leashR) && std::isfinite(a_arriveR) && a_arriveR >= MoveTuning::kMinArriveR &&
               a_leashR >= a_arriveR;
    }

    // kMove_Path's call sequence (one per claim, game thread). Accepts index 0 at any time (a new path), then only the
    // next index for the same count.
    struct WaypointSeq {
        std::uint32_t next = 0, count = 0;
        bool Accept(std::uint32_t a_index, std::uint32_t a_count) {
            if (a_count < 2 || a_count > MoveTuning::kMaxWaypoints || a_index >= a_count) return false;
            if (a_index == 0) { next = 1; count = a_count; return true; }
            if (a_count != count || a_index != next) return false;
            ++next;
            return true;
        }
        bool Complete() const { return count != 0 && next == count; }
    };

    // Everything about an order that needs no state. `a_claimR` fills a zero leashR, `a_caps` = the served MoveCaps.
    inline std::uint32_t Validate(const APMF_API::APMF_MoveOrder* a_o, float a_claimR, std::uint32_t a_caps, Order& a_out) {
        using namespace APMF_API;
        if (!a_o || a_o->size < kMoveOrderV48Size) return kMoveOrder_BadSize;
        if (a_o->mode > kMove_Path) return kMoveOrder_BadMode;
        if (a_o->mode == kMove_Disengage) return kMoveOrder_ModeNotServed;
        if (a_o->mode == kMove_Path && !(a_caps & kMoveCaps_Path)) return kMoveOrder_ModeNotServed;
        const std::uint32_t served = (a_caps & kMoveCaps_AttackInPlace) ? static_cast<std::uint32_t>(kMove_AttackInPlace) : 0u;
        if ((a_o->flags & ~served) != 0 || a_o->faceTarget != 0) return kMoveOrder_BadFlags;
        for (const auto w : a_o->reserved)
            if (w != 0) return kMoveOrder_BadFlags;
        // kMove_Free (marth 2026-12-08: "Free at the new spot") fights inside the claim's own R around the last order's
        // point: it names no radius of its own. A radius on it is refused, never quietly dropped.
        if (a_o->mode == kMove_Free && (a_o->leashR != 0.0f || a_o->arriveR != 0.0f)) return kMoveOrder_BadRadii;
        a_out = Order{ a_o->mode, a_o->flags, a_o->leashR == 0.0f ? a_claimR : a_o->leashR,
                       a_o->arriveR == 0.0f ? MoveTuning::kDefaultArriveR : a_o->arriveR };
        if (!RadiiOk(a_out.leashR, a_out.arriveR)) return kMoveOrder_BadRadii;
        if (a_o->mode != kMove_Free)
            for (const float v : a_o->pos)
                if (!CoordOk(v)) return kMoveOrder_BadPoint;
        if (a_o->mode == kMove_Path) {
            if (a_o->waypointCount < 2 || a_o->waypointCount > MoveTuning::kMaxWaypoints ||
                a_o->waypointIndex >= a_o->waypointCount)
                return kMoveOrder_BadWaypoint;
        } else if (a_o->waypointIndex != 0 || a_o->waypointCount != 0) {
            return kMoveOrder_BadWaypoint;
        }
        return kMoveOrder_Ok;
    }

    // ---- one published order: a seqlock. One writer (the game thread), any reader. -------------------------------
    struct Snapshot {
        std::uint32_t fid = 0, owner = 0, mode = 0, flags = 0;
        float         leashR = 0.0f, arriveR = 0.0f;
        std::uint32_t waypointCount = 0;   // 0 = one point
        std::uint32_t gen = 0;             // the client-visible order sequence
        std::uint32_t rank = 0;            // Rank: Harbinger 1b's last verdict on the claim (S1's seat flags; 0 = unjudged)
        std::uint32_t serial = 0;          // changes on every (re)publication that must reset the runtime block
        std::uint32_t chain = 0;           // H-M1 P-C: the serial of the first order of this slot's unbroken run of in-place
                                           //   replacements (SetMoveOrder); a fresh publication starts a chain (= its serial)
        std::array<std::array<float, 3>, MoveTuning::kMaxWaypoints> points{};

        bool operator==(const Snapshot&) const = default;
    };

    class Slot {
    public:
        // Writer only.
        void Write(const Snapshot& a_s) {
            m_seq.fetch_add(1, std::memory_order_acq_rel);   // odd: readers back off
            m_fid.store(a_s.fid, std::memory_order_release);
            m_owner.store(a_s.owner, std::memory_order_release);
            m_mode.store(a_s.mode, std::memory_order_release);
            m_flags.store(a_s.flags, std::memory_order_release);
            m_leashR.store(a_s.leashR, std::memory_order_release);
            m_arriveR.store(a_s.arriveR, std::memory_order_release);
            m_wpCount.store(a_s.waypointCount, std::memory_order_release);
            m_gen.store(a_s.gen, std::memory_order_release);
            m_rank.store(a_s.rank, std::memory_order_release);
            m_serial.store(a_s.serial, std::memory_order_release);
            m_chain.store(a_s.chain, std::memory_order_release);
            for (std::size_t i = 0; i < a_s.points.size(); ++i)
                for (std::size_t k = 0; k < 3; ++k) m_points[i][k].store(a_s.points[i][k], std::memory_order_release);
            m_seq.fetch_add(1, std::memory_order_acq_rel);   // even: published
        }
        std::uint32_t Fid() const { return m_fid.load(std::memory_order_acquire); }
        // One consistent snapshot of `a_fid`'s order, or false (not his slot, or a writer was busy every time: that
        // pick is the engine's, never a mixed one).
        bool Read(std::uint32_t a_fid, Snapshot& a_out) const {
            for (int tries = 0; tries < 4; ++tries) {
                const std::uint32_t q0 = m_seq.load(std::memory_order_acquire);
                if (q0 & 1u) continue;
                Snapshot s;
                s.fid           = m_fid.load(std::memory_order_acquire);
                s.owner         = m_owner.load(std::memory_order_acquire);
                s.mode          = m_mode.load(std::memory_order_acquire);
                s.flags         = m_flags.load(std::memory_order_acquire);
                s.leashR        = m_leashR.load(std::memory_order_acquire);
                s.arriveR       = m_arriveR.load(std::memory_order_acquire);
                s.waypointCount = m_wpCount.load(std::memory_order_acquire);
                s.gen           = m_gen.load(std::memory_order_acquire);
                s.rank          = m_rank.load(std::memory_order_acquire);
                s.serial        = m_serial.load(std::memory_order_acquire);
                s.chain         = m_chain.load(std::memory_order_acquire);
                for (std::size_t i = 0; i < s.points.size(); ++i)
                    for (std::size_t k = 0; k < 3; ++k) s.points[i][k] = m_points[i][k].load(std::memory_order_acquire);
                if (m_seq.load(std::memory_order_acquire) != q0) continue;
                if (s.fid != a_fid || a_fid == 0) return false;
                a_out = s;
                return true;
            }
            return false;
        }

    private:
        std::atomic<std::uint32_t> m_seq{ 0 }, m_fid{ 0 }, m_owner{ 0 }, m_mode{ 0 }, m_flags{ 0 }, m_wpCount{ 0 }, m_gen{ 0 },
            m_rank{ 0 }, m_serial{ 0 }, m_chain{ 0 };
        std::atomic<float> m_leashR{ 0.0f }, m_arriveR{ 0.0f };
        std::array<std::array<std::atomic<float>, 3>, MoveTuning::kMaxWaypoints> m_points{};
    };

}
