#pragma once

#include "APMF_API.h"

// T1 -- combat-action allowance (ch.7, Docs/CHANNEL-MAP.md). Graduated
// (2026-09-03) from the field-proven T1Probe (Docs/PROBE-ALLOWANCE.md
// "Probe 1" -- observe+deny PROVEN, deck, 1.6.1170). See ActionGate.cpp for
// the design; Docs/ALLOWANCE-TEMPLATE.md §3/§7.
namespace apmf::actiongate {

    // Patch slot 0x02 (act/Enter) on all 70 CombatBehaviorTreeNodeObject leaf
    // vtables (once), RTTI-verified. Call at kDataLoaded. VR-refused
    // (the 70 vtable indices are SE/AE-only verified). Idempotent.
    void Install();

    // The act() seat stands on this leaf vtable. Any thread, after Install.
    bool ActSeatOn(std::uintptr_t a_vtable);

    // PFP Phase 0 (marth 2026-09-06, Docs -- see ActionGate.cpp's PFP section):
    // OBSERVE-ONLY movement-leaf heartbeat, RULE C (no silent negatives). Call
    // once per frame from Arbiter::OncePerFrame (game thread) -- self-throttles
    // internally to a coarse cadence, near-zero cost when [Probe.mvcbt] is
    // disabled (the default). Prints even when every counter is zero.
    void PfpHeartbeat();

    // THE COMBAT SUBSTRATE (S2a): how many of the 95 nodes (the 70-leaf catalog + the four search
    // leaves + the 21 parameterised nodes, core/BehaviorTreeCatalog.h kParamLeaves) carry an act()/pop() pair the substrate's allow-list can force-fail (0 when the ForceFail
    // pair did not resolve). channels/CombatSubstrate.cpp refuses to install below 95. Game thread,
    // after Install.
    std::uint32_t SubstrateLeavesPaired();

    // THE SUBSTRATE MOVEMENT HOLD (fix/apmf-ooc-substrate, 2026-10-25; core/ActionGate.cpp "MOVEMENT HOLD").
    // For a held holder the root of the combat tree's Movement half ("Movement Parallel") is entered as a
    // valid EMPTY Parallel (the Parallel's own data push, never its Enter) and kept RUNNING: its update
    // (slot 0x04) does nothing while the hold stands, so the Combat Parallel never sees a failed child and
    // keeps its Action half. Armed = every row verified, the Parallel act's own call to the data push
    // re-read, and slot 0x04 installed on the Parallel vtable. Game thread, after Install.
    bool        MovementHoldArmed();
    const char* MovementHoldNotArmedReason();   // never null
    // Forget the hold records of `a_actor`'s behaviour threads (0 = every record). ONLY once those threads
    // are gone (the controller was destroyed: a close whose StopCombat left no controller, or a load).
    // A record of a live thread is removed by its own pop(), never here. Game thread.
    void ForgetMovementHolds(RE::FormID a_actor);

    // ch.31 BLOCK HOLD (ABI v43, core/CombatMoveBlock.cpp). True once Install() found every half of the hold's
    // deny: the ForceFail pair, the act/pop pair on the Block and BlockAttack leaves, and the Offense leaves
    // classified. While an actor's guard is held (combatmove::BlockHeld) his Offense, Block and BlockAttack
    // leaves fail at entry. Any thread, after Install.
    bool BlockHoldDenyArmed();

    // ch.23 PURSUIT LEASH (ABI v16, kIntent_PursuitLeash) -- the in-combat leash, its own
    // intent on ch.7's leaf seats. See ActionGate.cpp's PURSUIT LEASH section for the leaves,
    // the rule and the two seats.
    // True once Install() armed every half (INI, ForceFail pair, verified SetFailed/Ascend,
    // act+pop+update on all 14 leaves). ControlMap refuses a ch.23 request while false.
    bool        PursuitArmed();
    const char* PursuitNotArmedReason();
    // GAME THREAD ONLY (ch.23 Engage / OnOwnerChanged / Release). SetLeash resolves the
    // winning claim's anchor (param.target) to a handle and stores it with the radius
    // (param.fval); an unusable anchor/radius clears the entry instead (logged). The seats read the entry; the published claim
    // stays the gate.
    void SetLeash(RE::FormID a_id, const APMF_API::APMF_Param& a_param);
    void ClearLeash(RE::FormID a_id);
    // The load / revert boundary (plugin.cpp), beside the other channels' ResetAll: no
    // leash entry (a handle into the outgoing world) crosses it.
    void ResetLeash(const char* a_why);
    // RULE C heartbeat, once per frame from Arbiter::OncePerFrame (game thread); prints
    // every ~30 s while any leash is set, zeros included. Cheap otherwise.
    void PursuitHeartbeat();
    // ch.23 LEASH RETURN (2026-10-12), once per frame from Arbiter::OncePerFrame (game thread,
    // self-throttled 250 ms): a leashed, un-held actor whose search was just leash-denied gets a
    // Harbinger-internal combat-area bound on its anchor (channels/CombatApproach.h), so the engine's
    // Return To Combat Area walks it back instead of it standing still; ended when it stops searching,
    // holds an engagement, leaves combat or loses the leash. [PursuitLeash] bLeashReturn (default 1).
    void LeashReturnPoll();
    // ch.23 search stamps for a LEASHED actor: ms since a search leaf last ran / was last leash-denied
    // (~0 = never). Any thread (a mutex). The held engagement's "search-elsewhere" drive reads them.
    std::uint64_t SearchSeenAgeMs(RE::FormID actor);
    std::uint64_t SearchDeniedAgeMs(RE::FormID actor);
    // The held engagement was DROPPED ("not engaged", marth 2026-10-12): forget the actor's search stamps
    // and end any leash return now, so nothing of it is re-armed on the next poll. GAME THREAD.
    void ForgetEngagement(RE::FormID actor, const char* why);

    // ---- [Probe] bRangedSelect (2026-09-29, PHASE 1 of the Ranged-selection deny): a PASSIVE
    // probe. It never denies, never writes engine state and never changes a return value. For
    // an actor holding a winning ch.17 (kIntent_EquipAuthority) claim it logs, rate-limited:
    // the combat AI's Ranged admission decision (core/AiCastSeats.cpp, CheckShouldEquip 0x0F on
    // the Ranged vtable), the item the EquipObject / EquipRangedWeapon leaves are about to equip,
    // each CheckUnreachableTarget run and its outcome, and which leaves run while the claim owns
    // a hand. See ActionGate.cpp's RANGED-SELECT PROBE section and Docs/STATUS.md.
    //
    // How the ch.17 equip sink WOULD judge `a_item` in `a_slot` for `a_actor` right now (the
    // sink's verdict steps 2-6, core/EquipSink.cpp; the script / player-menu exemptions do not
    // apply to an AI decision). Returns false when the actor holds no winning ch.17 claim (not
    // in the probe's scope). Any thread: one RCU read (ControlMap::TryGetEquipSet), no lock.
    struct RangedProbeView {
        std::uint32_t owned     = 0;
        std::uint32_t denied    = 0;
        std::uint32_t competes  = 0;
        bool          inSet     = false;
        bool          wouldDeny = false;
        const char*   verdict   = "";
    };
    bool RangedProbeClassify(RE::FormID a_actor, RE::TESForm* a_item, const RE::BGSEquipSlot* a_slot,
                             RangedProbeView& a_out);
    // One probe line against the session cap (the probe runs in every session while it is ON).
    // False once the cap is reached; the trip is logged once and the heartbeat keeps counting.
    bool RangedProbeLineBudget();
    // Once per frame from Arbiter::OncePerFrame (game thread): per-actor leaf summaries every
    // ~15 s for actors that ran leaves, and a RULE C totals line every ~30 s, zeros included.
    // One relaxed load when the probe is OFF.
    void RangedProbeHeartbeat();

}
