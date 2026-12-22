#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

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
        static constexpr std::uint64_t kGapMs         = 500;     // a longer gap between two frames measures nothing
        static constexpr float         kTeleport      = 400.0f;  // nor does a longer jump between two frames
    };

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
    struct FirstStep {
        bool          open = false;
        std::uint64_t t0 = 0;
        std::uint64_t anyMs = 0, closeMs = 0;   // since t0 + 1 (0 = not yet)
        V3            from{};
        float         d0 = -1.0f, far = -1.0f;  // distance to the point at the start (-1 = no point yet), the farthest since
        void Begin(const V3& a_pos, std::uint64_t a_now) {
            *this = FirstStep{};
            open = true;
            t0   = a_now;
            from = a_pos;
        }
        // `a_point` null = the point is not known yet. A closing step counts from the FARTHEST he had got, so a man an
        // attack carried off still has a first step; `far - d0` says how far he was carried first.
        void Feed(const V3& a_pos, const V3* a_point, std::uint64_t a_now) {
            if (!open || a_now < t0) return;
            if (anyMs == 0 && Dist(a_pos, from) >= ProbeTuning::kRealStep) anyMs = a_now - t0 + 1;
            if (!a_point) return;
            const float d = Dist(a_pos, *a_point);
            if (d0 < 0.0f) d0 = far = Dist(from, *a_point);
            far = (std::max)(far, d);
            if (closeMs == 0 && far - d >= ProbeTuning::kRealStep) closeMs = a_now - t0 + 1;
        }
    };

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
    // The engine's leaf fails (status 5) at its next update when the answer is 0 or less (CombatPath::Update).
    constexpr bool AnswerFails(std::int32_t a_answer) { return a_answer == 0 || a_answer == kAnswerNotOurs; }
}
