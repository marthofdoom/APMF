#pragma once

#include "APMF_API.h"
#include "core/BehaviorTreeCatalog.h"

#include <cstdint>
#include <string>

// ============================================================================
// [Probe] bMoveProbe (default 0): THE PASSIVE MOVEMENT PROBES P1, P2, P3 of the strict
// movement plan (MFO Docs/research/2026-11/tight-movement-plan.md section 9). They answer,
// per actor with a live ch.24 claim:
//   P1 which leaf / attack / hit reaction moved him toward or away from the claim's point;
//   P2 why a Return To Combat Area path ends with status 5 (the area switch-off);
//   P3 which aim controller holds his aim, and whether an attack leaf is running.
//   P7 while he STANDS on a strict order: every 5 s which action leaf runs, how long since an attack, the foe's distance
//      against his reach, how many allies fight the same foe, and the offensive values the engine read;
// and per strict order, one capped line per event (core/MoveProbeEvents.h): P4 attack displacement, P5 travel and
// path, P6 the time to the first real step.
// Nothing here denies, writes engine state or changes a return value. P1 and P3 ride seats
// that exist (ch.7 act/pop, ch.24 S1 and Poll); P2 is one chaining observe-only vfunc seat,
// installed only while the key is 1. Everything answers at once while nothing is watched.
// ============================================================================
namespace apmf::moveprobe {

    // kDataLoaded, after actiongate::Install() and before any claim can be served.
    void Install();

    // True when the key is 1 and the runtime is supported. One relaxed load.
    bool On();
    // ...and at least one ch.24 claim is being watched. One relaxed load.
    bool Watching();

    // ch.7 act() / pop() thunks (combat threads). Observe only. NoteAct comes AFTER the act: `a_denied` = it was
    // force-failed; such an act counts as ENTERED and changes nothing else (it never ran, so it moved nobody and
    // is no running attack). NotePop comes before the pop, a force-failed act's paired pop included.
    void NoteAct(std::uintptr_t a_vt, RE::FormID a_actor, bool a_denied);
    void NotePop(std::uintptr_t a_vt, RE::FormID a_actor);

    // ch.24 S1 (combat thread, inside the controller's own update): the controller's current aim controller.
    void NoteAim(RE::FormID a_actor, RE::CombatController* a_cc);

    // ch.24 Poll (GAME THREAD, no ch.24 lock held): one sample of a live claim. `a_why` ends nothing here.
    void Sample(RE::FormID a_id, RE::Actor* a_actor, APMF_API::Handle a_claim, const RE::NiPoint3& a_point);
    // The claim ended (GAME THREAD, no ch.24 lock held): the P1 + P2 summary, and the record is dropped.
    void Finish(RE::FormID a_id, const char* a_why);
    // Revert / load: P1 records dropped without a summary; P4 to P6 print theirs first (core/MoveProbeEvents.h).
    void Reset(const char* a_why);

    // P3: " P3 ..." for the gait line, empty while the probe is off. Any thread.
    std::string AimText(RE::FormID a_id);


    // P4 / P6 (core/MoveProbeEvents.h). GAME THREAD: every frame, before ch.24 Poll's throttle; and at each accepted
    // strict order (`a_claim` 0 = the claim's own filing or re-point).
    void Tick(std::uint64_t a_worldMs);
    void NoteOrder(RE::FormID a_actor, APMF_API::Handle a_claim, std::uint32_t a_gen, std::uint32_t a_mode);
}
