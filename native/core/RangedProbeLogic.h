#pragma once

#include <array>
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
    // draw, or fails; update waits for the drawn bow, then asks the aim again until it may release.
    enum class End : std::uint8_t {
        kDenied,     // a Harbinger claim refused the leaf: it never ran
        kNoStart,    // the leaf refused at its start: the bow was not drawn
        kNoRelease,  // it started and ended, and no arrow was released
        kReleased,
    };
    // `a_released`: the aim controller's bit 0x40, set by the release alone and cleared by the leaf's cancel and by its exit.
    constexpr End EndOf(bool a_denied, bool a_started, bool a_released) {
        if (a_denied) return End::kDenied;
        if (!a_started) return End::kNoStart;
        return a_released ? End::kReleased : End::kNoRelease;
    }
    constexpr const char* EndText(End a_e) {
        switch (a_e) {
        case End::kDenied:    return "a Harbinger claim refused the leaf";
        case End::kNoStart:   return "the leaf REFUSED TO START (the bow was not drawn)";
        case End::kNoRelease: return "he drew and NEVER RELEASED";
        case End::kReleased:  return "released";
        }
        return "?";
    }

    // At most one line per kLineMs; the ends in between are counted onto the next line.
    struct ShotLines {
        std::uint64_t                lastMs = 0;   // + 1, 0 = no line yet
        std::array<std::uint32_t, 4> since{};      // ends since the last line, by End, the one now printed included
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
