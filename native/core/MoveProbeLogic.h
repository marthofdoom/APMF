#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <string_view>

// ============================================================================
// [Probe] bMoveProbe, probes P4 / P5 / P6: the arithmetic (core/MoveProbeEvents.cpp owns every engine read).
// PURE LOGIC, std only, no engine type and no lock, so tools/move_probe/move_probe_test.cpp runs exactly this code.
// Every tunable of the three probes: ProbeTuning.
// ============================================================================
namespace apmf::moveprobelogic {

    struct ProbeTuning {
        static constexpr std::uint32_t kTravelLines   = 60;      // P5 lines per claim, every kind
        static constexpr std::uint32_t kFailLines     = 60;      // ...and as many again for refused / lost / short-path lines only
        static constexpr std::uint32_t kStepLines     = 60;      // P6 lines per claim
        static constexpr std::uint32_t kSlowLines     = 40;      // ...and as many again for steps slower than kSlowStepMs
        static constexpr std::uint64_t kSlowStepMs    = 2000;
        static constexpr std::uint32_t kAttackLines   = 40;      // P4 lines per claim, every attack
        static constexpr std::uint32_t kFarLines      = 40;      // ...and as many again for attacks that moved him kFarMove
        static constexpr float         kFarMove       = 96.0f;
        static constexpr float         kRealStep      = 24.0f;   // P6: this much displacement is a step
        static constexpr std::uint64_t kStepTimeoutMs = 10000;   // P6: no step this long after the order went live
        static constexpr std::uint64_t kLengthWaitMs  = 1000;    // P5: the path is followed but its length never read
        static constexpr std::uint64_t kRereadMs      = 1000;    // P5: a followed path is read again this often (no line)
        static constexpr std::uint64_t kStandLineMs   = 5000;    // P7: one line this often while he stands
        static constexpr float         kBodyWidth     = 64.0f;   // P7: two standing people, centre to surface (assumed, not read)
        static constexpr std::uint32_t kStandLines    = 60;      // P7 lines per claim
        static constexpr std::uint64_t kGapMs         = 500;     // a longer gap between two frames measures nothing
        static constexpr float         kTeleport      = 400.0f;  // nor does a longer jump between two frames
    };

    // ---- what a behaviour leaf does, by its catalogue name (core/BehaviorTreeCatalog.h): the ONE list of both ----
    inline constexpr std::uint8_t kLeafMove   = 1;   // starts a path (plan table 1.3 rows 1 to 12, 15, 16, 23)
    inline constexpr std::uint8_t kLeafAttack = 2;   // a weapon attack leaf
    constexpr std::uint8_t LeafKindOf(std::string_view a_name) {
        constexpr std::string_view kMoves[] = {
            "Advance", "Reposition", "Backoff", "Circle", "CircleDistant", "Fallback", "FallbackToRanged", "Surround", "Strafe",
            "MaintainOptimalRange", "FindAttackLocation", "FindLateralAttackLocation", "FindAllyAttackLocation", "FindCover",
            "AttackFromCover", "WaitBehindCover", "Chase", "Flank", "FlankDistant", "Stalk", "Search", "SearchCenter",
            "SearchLocation", "SearchWander", "SearchInvestigateDoor", "Flee", "FleeToAlly", "FleeToCover", "FleeThroughDoor",
            "Hide", "ReturnToCombatArea", "ExitWater", "DodgeThreat", "FindWeapon", "AcquireItem", "FollowPath", "PursueTarget" };
        constexpr std::string_view kAttacks[] = { "Attack", "AttackLow", "Bash", "SpecialAttack", "RangedAttack",
                                                  "AttackFromCover", "BlockAttack" };
        if (constexpr std::string_view pre = "CombatBehavior"; a_name.starts_with(pre)) a_name.remove_prefix(pre.size());
        a_name = a_name.substr(0, a_name.find('<'));   // the parameterised nodes: Flee<float>, AcquireItem<AcquireWeapon>, FollowPath<...>
        std::uint8_t kind = 0;
        if (std::find(std::begin(kMoves), std::end(kMoves), a_name) != std::end(kMoves)) kind |= kLeafMove;
        if (std::find(std::begin(kAttacks), std::end(kAttacks), a_name) != std::end(kAttacks)) kind |= kLeafAttack;
        return kind;
    }

    struct V3 { float x = 0.0f, y = 0.0f, z = 0.0f; };
    inline V3    Sub(const V3& a, const V3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
    inline float Len(const V3& a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
    inline float Dist(const V3& a, const V3& b) { return Len(Sub(a, b)); }

    // The angle between two directions in degrees, 0..180; -1 when one of them is shorter than a unit.
    inline float AngleDeg(const V3& a, const V3& b) {
        const float la = Len(a), lb = Len(b);
        if (!(la >= 1.0f) || !(lb >= 1.0f)) return -1.0f;
        const float c = (a.x * b.x + a.y * b.y + a.z * b.z) / (la * lb);
        return std::acos(std::clamp(c, -1.0f, 1.0f)) * 57.2957795f;
    }

    // A move from `a_from` to `a_to` against a point.
    struct Move {
        float total  = 0.0f;    // straight displacement
        float toward = 0.0f;    // > 0: that much closer to the point, < 0: farther
        float angle  = -1.0f;   // its direction against the direction to the point: 0 = at it, 180 = away; -1 = too short to say
    };
    inline Move MoveOf(const V3& a_from, const V3& a_to, const V3& a_point) {
        return { Dist(a_from, a_to), Dist(a_from, a_point) - Dist(a_to, a_point), AngleDeg(Sub(a_to, a_from), Sub(a_point, a_from)) };
    }

    // One frame to the next measures a movement (no pause, no load, no teleport).
    inline bool Continuous(std::uint64_t a_dtMs, float a_moved) {
        return a_dtMs <= ProbeTuning::kGapMs && a_moved <= ProbeTuning::kTeleport;   // a NaN is not continuous
    }

    // Lines per claim: `a_cap` of any kind, then `a_reserve` more for the ones that matter most.
    struct Budget {
        std::uint32_t used = 0, dropped = 0;
        bool Take(std::uint32_t a_cap, std::uint32_t a_reserve = 0, bool a_matters = false) {
            if (used < a_cap + (a_matters ? a_reserve : 0u)) { ++used; return true; }
            ++dropped;
            return false;
        }
    };

    // Count, mean and maximum of a duration.
    struct Times {
        std::uint32_t n = 0;
        std::uint64_t sum = 0, max = 0;
        void Add(std::uint64_t a_ms) { ++n; sum += a_ms; max = (std::max)(max, a_ms); }
        std::uint64_t Mean() const { return n != 0 ? sum / n : 0; }
    };

    // ---- P4 ----
    // ATTACK_STATE_ENUM as the phase of one attack: 0 none, 1 wind-up, 2 swing / release, 3 hit, 4 next, 5 follow-through.
    constexpr std::uint32_t AttackPhase(std::uint32_t a_state) {
        if (a_state <= 5) return a_state;                          // None Draw Swing Hit NextAttack FollowThrough
        if (a_state == 6) return 2;                                // Bash
        if (a_state <= 10) return 1;                               // BowDraw BowAttached BowDrawn
        if (a_state <= 14) return a_state == 11 ? 2 : a_state - 9; // BowReleasing 2, Released 3, NextAttack 4, FollowThrough 5
        return a_state - 14;                                       // Fire Firing Fired
    }
    // Between two frames a new attack began: from none, back to an earlier wind-up or swing, or a bash after a swing.
    constexpr bool NewAttack(std::uint32_t a_prev, std::uint32_t a_now) {
        const std::uint32_t p = AttackPhase(a_prev), n = AttackPhase(a_now);
        if (n == 0) return false;
        if (p == 0) return true;
        if (n <= 2 && n < p) return true;
        return (a_prev == 6) != (a_now == 6);
    }

    // ---- P6: the time from an order's acceptance to his first real step ----
    // Only a step AFTER the engine was sent on the way answers the order (kMove_Free sends nobody: any step counts).
    struct FirstStep {
        bool          open = false, sent = false;
        std::uint64_t t0 = 0;
        std::uint64_t anyMs = 0, closeMs = 0;   // since t0 + 1 (0 = not yet); once sent, of the steps after it
        std::uint64_t earlyMs = 0;              // the closing step made before he was sent, moved here by Sent()
        V3            from{};
        float         ref = -1.0f;              // the farthest since the measure began (Begin, then Sent)
        float         d0 = -1.0f, far = -1.0f;  // distance to the point at the start (-1 = no point yet), the farthest since
        void Begin(const V3& a_pos, std::uint64_t a_now) {
            *this = FirstStep{};
            open = true;
            t0   = a_now;
            from = a_pos;
        }
        // The engine was sent: the measure starts over from here, the time base stays.
        void Sent(const V3& a_pos) {
            if (!open || sent) return;
            sent    = true;
            earlyMs = closeMs;
            anyMs = closeMs = 0;
            from  = a_pos;
            ref   = -1.0f;
        }
        // The step that counts (`a_free` = a kMove_Free order), and the one made too early to be an answer. 0 = none.
        std::uint64_t Counted(bool a_free) const { return a_free ? anyMs : sent ? closeMs : 0; }
        std::uint64_t Early(bool a_free) const { return a_free ? 0 : sent ? earlyMs : closeMs; }
        // `a_point` null = the point is not known yet. A closing step counts from the FARTHEST he had got, so a man an
        // attack carried off still has a first step; `far - d0` says how far he was carried first.
        void Feed(const V3& a_pos, const V3* a_point, std::uint64_t a_now) {
            if (!open || a_now < t0) return;
            if (anyMs == 0 && Dist(a_pos, from) >= ProbeTuning::kRealStep) anyMs = a_now - t0 + 1;
            if (!a_point) return;
            const float d = Dist(a_pos, *a_point);
            if (d0 < 0.0f) d0 = far = Dist(from, *a_point);
            far = (std::max)(far, d);
            ref = (std::max)(ref < 0.0f ? Dist(from, *a_point) : ref, d);
            if (closeMs == 0 && ref - d >= ProbeTuning::kRealStep) closeMs = a_now - t0 + 1;
        }
    };

    // ---- P7: a follower told to stand, beside a fight ----
    // Due after kStandLineMs of ONE unbroken stand, then again every kStandLineMs. Another order starts over.
    struct StandClock {
        std::uint64_t since = 0, last = 0;   // since + 1 when standing, 0 = not standing
        std::uint32_t gen = 0;
        bool Feed(bool a_standing, std::uint32_t a_gen, std::uint64_t a_now) {
            if (!a_standing) { *this = StandClock{}; return false; }
            if (since == 0 || gen != a_gen) { since = a_now + 1; last = a_now; gen = a_gen; return false; }
            if (a_now < last + ProbeTuning::kStandLineMs) return false;
            last = a_now;
            return true;
        }
        std::uint64_t StoodMs(std::uint64_t a_now) const { return since != 0 && a_now + 1 >= since ? a_now + 1 - since : 0; }
    };
    // What the two numbers say when no attack leaf ran for the whole interval. The engine's own reach (AE 0x6B5630 / SE 0x623F10 /
    // 1.7.104 0x6C80B0) is fCombatDistance times the weapon's reach; it measures body to body, `a_dist` centre to centre, hence `a_slack`.
    enum class StandRead { kNoFoe, kAttacking, kOutOfReach, kNearEdge, kHeldBack };
    constexpr StandRead ReadStand(float a_dist, float a_reach, float a_slack, bool a_attackedLately) {
        if (!(a_dist >= 0.0f)) return StandRead::kNoFoe;   // a NaN too
        if (a_attackedLately) return StandRead::kAttacking;
        if (!(a_reach > 0.0f) || a_dist > a_reach + a_slack) return StandRead::kOutOfReach;
        return a_dist > a_reach ? StandRead::kNearEdge : StandRead::kHeldBack;
    }
    constexpr const char* StandText(StandRead a_r) {
        switch (a_r) {
        case StandRead::kNoFoe:      return "no foe";
        case StandRead::kAttacking:  return "he attacks";
        case StandRead::kOutOfReach: return "OUT OF REACH: the foe is farther than his weapon goes and the order keeps him here";
        case StandRead::kNearEdge:   return "AT THE EDGE of his reach (body width decides), no attack";
        case StandRead::kHeldBack:   return "IN REACH and no attack: the engine holds him back";
        }
        return "?";
    }
    // The engine's offensive value (AE 0x8DBFD0 / SE 0x844C70 / 1.7.104 0x8F1AD0): the style's offensive multiplier, times
    // max(floor, groupOffensive ^ (attackers - 1)) ONLY when the foe is the player and more than one attacks him. So against any other
    // foe the group value is not read at all.
    constexpr bool GroupValueCounts(float a_group, bool a_foeIsPlayer) { return a_foeIsPlayer && a_group < 1.0f; }

    // ---- the claim a record belongs to ----
    // `a_have` / `a_now`: the record's claim and the one seen now (0 = not known yet). `a_unclaimed`: the newest order was
    // filed with a claim nobody had named yet, so it is the new claim's.
    enum class Owner { kSame, kTakenWithOrder, kTakenNoOrder };
    constexpr Owner OwnerOf(std::uint32_t a_have, std::uint32_t a_now, bool a_unclaimed) {
        if (a_have == 0 || a_now == 0 || a_have == a_now) return Owner::kSame;
        return a_unclaimed ? Owner::kTakenWithOrder : Owner::kTakenNoOrder;
    }

    // ---- P5: the path being walked ----
    // The waypoint he walks TO at `a_t` along `a_n` nodes: the end of the segment the engine's own length code measures
    // from, [trunc(t), trunc(t) + 1] (AE 0x11BBA40). On a node (a fresh path: t = 0) it is the one after it.
    constexpr std::uint32_t NextNode(float a_t, std::uint32_t a_n) {
        if (a_n == 0) return 0;
        if (!(a_t > 0.0f)) return (std::min)(1u, a_n - 1);   // a NaN too
        if (a_t >= static_cast<float>(a_n - 1)) return a_n - 1;
        return (std::min)(static_cast<std::uint32_t>(a_t) + 1, a_n - 1);
    }
    constexpr bool RereadDue(std::uint64_t a_now, std::uint64_t a_last) { return a_now >= a_last + ProbeTuning::kRereadMs; }

    // ---- P5: what the actor's movement controller answered for the return leaf's path request ----
    constexpr std::int32_t kAnswerUnread = -2;
    constexpr std::int32_t kAnswerNotOurs = -1;   // the engine's own answer when its request is not the asked one
    // `a_held`: the controller holds some request. The numbers are the engine's (MovementPathManagerArbiter +0x48).
    constexpr const char* AnswerText(std::int32_t a_answer, bool a_held) {
        switch (a_answer) {
        case kAnswerUnread:  return "not read";
        case kAnswerNotOurs: return a_held ? "it holds ANOTHER request" : "it holds NO request, ours was dropped";
        case 0:              return "it holds ours and has no path: the path search FAILED";
        case 1:              return "it holds ours, the path is still being searched";
        case 2:              return "it follows ours";
        case 3:              return "it finished ours";
        default:             return "unknown";
        }
    }
    // A travel's updates by the answer before them.
    struct AnswerCounts {
        std::uint32_t following = 0, searching = 0, gone = 0, noPath = 0, other = 0;
        void Add(std::int32_t a_answer) {
            ++(a_answer == 2 ? following : a_answer == 1 ? searching : a_answer == kAnswerNotOurs ? gone : a_answer == 0 ? noPath : other);
        }
    };
    // The engine's leaf fails (status 5) at its next update when the answer is 0 or less (CombatPath::Update).
    constexpr bool AnswerFails(std::int32_t a_answer) { return a_answer == 0 || a_answer == kAnswerNotOurs; }
}
