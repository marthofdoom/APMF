#pragma once

#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>

// ============================================================================
// [Probe] bRangedShot (core/RangedProbe.cpp owns every engine read): how a run of the engine's ranged attack leaf ended,
// the one-line-a-second clock, and who changed the distance to the foe. PURE LOGIC, std only, so
// tools/ranged_probe/ranged_probe_test.cpp runs exactly this code.
// ============================================================================
namespace apmf::rangedprobelogic {

    struct Tuning {
        static constexpr std::uint64_t kLineMs   = 1000;     // per actor: at most one NO SHOT line this often
        static constexpr std::uint64_t kGapMs    = 1000;     // two samples of a held engagement farther apart measure nothing
        static constexpr float         kTeleport = 400.0f;   // nor does a longer jump between them
        static constexpr std::size_t   kActors   = 128;      // records
    };

    // The leaf (AE 0x556130 enter, 0x556390 update; the same on 1.5.97 and 1.7.104): enter asks four things and starts the
    // draw, or fails; update waits for the drawn bow, then asks every 0.25 s until it may release. It releases when the combat
    // state's byte +0x07 is set, the aim is on the foe, the yaw is within 15 degrees of him and the projectile's path is clear,
    // and then the release action (6, AE 0x5565F5) is not refused: a refusal looks like a blocked path to the leaf (asks again).
    // Drawn for more than 10 s it cancels, which also clears the mark of an arrow released earlier in the same run.
    enum class End : std::uint8_t {
        kDenied,     // a Harbinger claim refused the leaf: it never ran
        kNoStart,    // the leaf refused at its start: the bow was not drawn
        kNoRelease,  // it started and ended, and no arrow was released
        kReleased,
        kTimedOut,   // the leaf's own 10 s ran out: whether an arrow left before that is not seen
    };
    inline constexpr std::size_t kEnds = 5;

    // The leaf's frame (row RangedProbe.LeafFrame), on the engine's AI clock.
    inline constexpr float kNever = -FLT_MAX;
    struct Frame {
        float lastAsk = 0.0f;
        float wait    = 0.0f;     // until the next ask; 0 = it waits for nothing (not drawn, released, or cancelled)
        float drawnAt = kNever;   // kNever = the bow never came to full draw
        bool  ok      = false;    // read
    };
    // The cancel of the 10 s is the one road that leaves a drawn bow with nothing to wait for and no release mark.
    constexpr bool TimedOut(const Frame& a_f) { return a_f.ok && a_f.drawnAt != kNever && a_f.wait == 0.0f; }

    // `a_released`: the aim controller's bit 0x40, set by the release alone and cleared by the leaf's cancel and by its exit.
    constexpr End EndOf(bool a_denied, bool a_started, bool a_released, bool a_timedOut) {
        if (a_denied) return End::kDenied;
        if (!a_started) return End::kNoStart;
        if (a_released) return End::kReleased;
        return a_timedOut ? End::kTimedOut : End::kNoRelease;
    }
    constexpr const char* EndText(End a_e) {
        switch (a_e) {
        case End::kDenied:    return "a Harbinger claim refused the leaf";
        case End::kNoStart:   return "the leaf REFUSED TO START (the bow was not drawn)";
        case End::kNoRelease: return "he drew and NEVER RELEASED";
        case End::kReleased:  return "released";
        case End::kTimedOut:  return "the drawn bow RAN OUT OF TIME (10 s; an arrow of the same run before that is not seen)";
        }
        return "?";
    }

    // What the four printed values leave open for a run whose bow came to full draw and was not released.
    constexpr const char* OpenText(End a_e, bool a_drawn, bool a_state, bool a_aim, bool a_yaw, bool a_path) {
        if (a_e != End::kNoRelease || !a_drawn || !a_state || !a_aim || !a_yaw || !a_path) return "";
        return "; ALL FOUR SAY YES: the release action (6) was refused, or the run ended before the next ask";
    }

    // A run longer than the leaf's own 10 s has run out of time, also when the drawn bow was armed again after the cancel (the
    // last ask then reads 0.0 s after the full draw, and TimedOut cannot see it).
    constexpr const char* LongText(End a_e, std::uint64_t a_runMs) {
        return a_e == End::kNoRelease && a_runMs > 10000 ? " (OVER 10 s: it ran out of time and was armed again)" : "";
    }

    // At most one line per kLineMs; the ends in between are counted onto the next line.
    struct ShotLines {
        std::uint64_t                    lastMs = 0;   // + 1, 0 = no line yet
        std::array<std::uint32_t, kEnds> since{};  // ends since the last line, by End, the one now printed included
        bool Feed(End a_e, std::uint64_t a_now) {
            ++since[static_cast<std::size_t>(a_e)];
            if (a_e == End::kReleased) return false;
            if (lastMs != 0 && a_now + 1 < lastMs + Tuning::kLineMs) return false;
            lastMs = a_now + 1;
            return true;
        }
        void Printed() { since = {}; }
    };

    struct P3 { float x = 0.0f, y = 0.0f, z = 0.0f; };
    inline float Dist(const P3& a, const P3& b) {
        const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
        return std::sqrt(x * x + y * y + z * z);
    }
    // How far the yaw is off the way to the point aimed at, in degrees, as the engine measures it (row RangedProbe.Heading).
    inline constexpr float kHeadingMax = 15.0f;   // half of the 30 the leaf asks with
    inline float HeadingOff(const P3& a_self, const P3& a_at, float a_yaw) {
        constexpr float kPi = 3.14159265f;
        return std::fabs(std::remainder(std::atan2(a_at.x - a_self.x, a_at.y - a_self.y) - a_yaw, 2.0f * kPi)) * 180.0f / kPi;
    }
    // The aim controller's own memory of its last path test: +0x3C bit 0x200 = never asked, +0xB0 = blocked since (AI clock).
    enum class Path : std::uint8_t { kSkipped, kClear, kBlocked };
    constexpr Path PathOf(std::uint32_t a_flags, float a_since) {
        if (a_flags & 0x200) return Path::kSkipped;
        return a_since == kNever ? Path::kClear : Path::kBlocked;   // kClear also before the first test
    }

    // The change of the distance to the foe between two samples, split: first the foe moves (against where the follower
    // stood), then the follower (against where the foe is now). The two parts add up to the change. > 0 = closer.
    struct Split { float foe = 0.0f, self = 0.0f; bool ok = false; };
    inline Split SplitOf(const P3& a_self0, const P3& a_foe0, const P3& a_self1, const P3& a_foe1, std::uint64_t a_dtMs) {
        if (a_dtMs > Tuning::kGapMs || !(Dist(a_self0, a_self1) <= Tuning::kTeleport) || !(Dist(a_foe0, a_foe1) <= Tuning::kTeleport)) return {};
        const float mid = Dist(a_self0, a_foe1);
        return { Dist(a_self0, a_foe0) - mid, mid - Dist(a_self1, a_foe1), true };
    }
    struct Moved {
        float toward = 0.0f, away = 0.0f;
        void Add(float a_v) { (a_v >= 0.0f ? toward : away) += std::fabs(a_v); }
        bool Any() const { return toward + away >= 1.0f; }
    };

}  // namespace apmf::rangedprobelogic
