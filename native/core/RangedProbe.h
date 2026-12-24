#pragma once

#include <cstdint>
#include <string>

// ============================================================================
// [Probe] bRangedShot (default 0): WHY AN ARCHER IN RANGE DOES NOT SHOOT, AND WHO CARRIES HIM AWAY. PASSIVE.
// Deck 2026-12-23: past about 1,250 units bow users stop shooting although the ranged attack leaf is entered.
//   1. `[ranged-probe] .. NO SHOT` when a run of the engine's RangedAttack leaf ends without a released arrow, at most one
//      a second per actor: what the four askers of a shot can see (distance, the item's own range, the ranges the combat
//      inventory settled on, the style's cap, whether the aim's computed impact lies on the foe, the settings, the arrow).
//   2. On every `[hold]` window line of a follower with a bow or crossbow in hand: how much closer / farther he got by the
//      movement leaf running, and by the foe's own movement.
// It rides seats that exist (ch.7 act / pop, the [hold] poll) and installs none. It writes nothing and refuses nothing.
// The three engine functions its offsets were read from are address rows (RangedProbe.*); if one does not verify, the
// NO SHOT line prints `not verified on this build` instead of the reads. Every other call is one relaxed load while off.
// ============================================================================
namespace apmf::rangedprobe {

    void Install();   // kDataLoaded, after actiongate::Install()
    bool On();        // any thread, one relaxed load

    // ch.7 act() / pop() thunks (combat threads). NoteAct AFTER the act: `a_denied` = Harbinger force-failed it. NotePop
    // BEFORE the pop, a force-failed act's paired pop included.
    void NoteAct(std::uintptr_t a_vt, RE::FormID a_actor, void* a_thread, bool a_denied);
    void NotePop(std::uintptr_t a_vt, RE::FormID a_actor, void* a_thread);

    // The [hold] poll (GAME THREAD): one sample of a held engagement, and the text of its window line ("" when he has no
    // bow in hand). The text starts a new window.
    void        Sample(RE::FormID a_id, RE::Actor* a_actor, const RE::NiPoint3& a_foe, bool a_sameSpace);
    std::string WindowText(RE::FormID a_id);

    void Reset();     // kPreLoadGame / revert

}  // namespace apmf::rangedprobe
