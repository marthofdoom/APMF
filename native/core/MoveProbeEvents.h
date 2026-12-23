#pragma once

#include "APMF_API.h"

#include <cstdint>
#include <string>

// ============================================================================
// [Probe] bMoveProbe, probes P4, P5 and P6: ONE LINE PER EVENT of a strict movement order (ch.24
// kApproach_Strict), capped per claim (core/MoveProbeLogic.h ProbeTuning), and one SUMMARY per claim.
//   P5 each travel (the Return To Combat Area leaf): the path's length against the straight distance, the next
//      waypoint, and when the travel is refused, WHAT THE ACTOR'S MOVEMENT CONTROLLER ANSWERED;
//   P6 each accepted order: the time to his first real step, measured by displacement;
//   P4 each attack: how far it carried him, toward or away from the point, and the foe's distance at its start.
// PASSIVE: reads and logs only. NO SEAT OF ITS OWN: P5 rides the P2 thunk (core/MoveProbe.cpp), P4 and P6 the
// ch.24 Poll. Called by core/MoveProbe.cpp only, and only while the key is on.
// ============================================================================
namespace apmf::moveprobe::events {

    // kDataLoaded, from moveprobe::Install once the key and the runtime are accepted.
    void Install();

    // GAME THREAD, every frame (ch.24 Poll before its throttle): the attack and first-step trackers. `a_worldMs` is
    // the ch.24 world clock, the one time base of these three probes.
    void Tick(std::uint64_t a_worldMs);
    // GAME THREAD: a strict order was accepted (the claim's filing or re-point: `a_claim` 0, SetMoveOrder: its claim).
    void NoteOrder(RE::FormID a_actor, APMF_API::Handle a_claim, std::uint32_t a_gen, std::uint32_t a_mode);
    // GAME THREAD (ch.24's sweep of a live claim): the claim and the point his order names now.
    void NotePoint(RE::FormID a_actor, APMF_API::Handle a_claim, const RE::NiPoint3& a_point);
    // NoteOrder and NotePoint also see an owner change without a Release: the old claim's record is closed as by Finish.
    // GAME THREAD: the claim is over: the open events (a travel still open too) and the SUMMARY.
    void Finish(RE::FormID a_actor, const char* a_why);
    // Load and revert: the same lines for every record, from the probe's own memory (no engine read), then dropped.
    void Reset(const char* a_why);

    // COMBAT THREAD (his own): the return leaf's act that ran, and its pop.
    void TravelAct(RE::FormID a_actor);
    void TravelPop(RE::FormID a_actor);
    // COMBAT THREAD, around the return leaf's own update. Before() reads what the movement controller answers for the
    // path's request NOW, which is what the update is about to ask (a CombatPathingRequestAdapter apart, which this leaf
    // never holds: MoveProbeEvents.cpp's head); After() gives the status the update left.
    struct Answer {
        std::int32_t  state = -2;            // the path state of OUR request (moveprobelogic::AnswerText)
        std::int32_t  raw = -2;              // the controller's path state whatever request it holds
        bool          held = false;          // it holds a request
        std::int32_t  mode = -1, planned = -1;   // MovementControllerNPC +0x1C0, +0x1C5 (-1 = not read)
    };
    struct Before {
        bool   on = false;
        Answer ans;
    };
    // ALWAYS ON (core/MoveOrder.cpp's M3, not a probe line): what is known of a return path that just FAILED (status 5).
    // Read right after the leaf's own update: that failure writes the path and the area only, so the controller still holds
    // the answer the update got. Same reads, same class checks. COMBAT THREAD (his own); reads only.
    struct FailedPath {
        struct Point { float x = 0.0f, y = 0.0f, z = 0.0f; };
        bool          request = false;       // the path's request was read: `start` / `goal` below
        Point         start, goal;
        std::uint16_t startTri = 0xFFFF, goalTri = 0xFFFF;   // the navmesh triangle each location names (0xFFFF = none)
        std::string   answer;                // the movement controller's answer, in words and numbers
    };
    FailedPath ReadFailed(RE::Actor* a_actor, const void* a_path);
    void       InstallReads();               // kDataLoaded, before ReadFailed can run; idempotent
    Before TravelBefore(RE::Actor* a_actor, const void* a_path);
    void   TravelAfter(RE::Actor* a_actor, const void* a_path, std::int32_t a_status, const Before& a_before);
}
