#pragma once

// ============================================================================
// ch.8b -- THE ENGINE CAST SEATS. The keystone of the cast facet: while a
// `kIntent_Cast` claim {actor A, spell S, target T} stands, APMF answers the
// vfunc seats the combat AI's OWN cast decision is BUILT OUT OF, so that the
// NPC's own AI selects, equips, charges, aims, fires and channels S at T --
// with the engine's own animation, timing, magicka, LOS and interrupt handling.
// APMF makes NO cast write: no EquipSpell, no CastSpell/CastSpellImmediate, no
// NotifyAnimationGraph, no MagicCaster state poke. Every one of those is the
// engine's, from the engine's own behavior tree. This module only ANSWERS.
//
// It REPLACES the forced-cast drive that used to live in core/CastExecutor.cpp
// (PhaseSelect -> PhaseRest -> PhaseDrawn -> PhaseFire -> PhaseHold -> ParkHand
// + a CastSpellImmediate fallback), which is retired in the same pass.
//
// ── THE FIVE SEATS (RE: the 1.6.1170 disassembly notebook "cast-on-friendly")──
// FOUR live here (the CombatMagicCasterRestore vtable); the fifth, the SELECTION
// gate, lives in core/EquipGate.cpp because that file already owns slot 0x0F.
//
//   0x0F CheckShouldEquip   (core/EquipGate.cpp)  -- WHICH item enters the hands
//   0x06 CheckStartCast     (here)                -- WHETHER to start the cast
//   0x0A GetMagicTarget     (here)                -- WHERE it is aimed/applied
//   0x07 CheckStopCast      (here)                -- HOW LONG a channel runs
//   0x0D SetupAimController (here)                -- the projectile/facing aim
//
// ── WHY THE 0x0F SEAT IS THE ONE THAT UNBLOCKS EVERYTHING ───────────────────
// The five concrete Restore ITEM templates OVERRIDE CheckShouldEquip with
// `CombatInventoryItemMagic::CheckShouldEquip (return true) && 0x81f7c0(ctrl,
// item)`. That static pre-check has NO caster object -- it reads its target
// DIRECTLY off the CombatController (`delivery == kSelf ? ctrl.attacker :
// ctrl.TARGET`) and runs `ShouldRestore` on it. So a HEALTHY follower fighting a
// HEALTHY foe never lets a heal into its equipment set at all, the magic context
// is never built, and 0x06/0x0A/0x07 are NEVER CALLED for that spell. Redirecting
// GetMagicTarget alone is necessary and NOT sufficient -- 0x0F is the seat one
// level upstream, and it is the only one of the five that cannot be answered by
// redirecting an input, because there is no interposable seat between it and the
// CombatController fields it reads. It is therefore answered FROM THE CLAIM,
// WITHOUT chaining. That is a deliberate, narrowly-scoped exception to this
// codebase's otherwise universal "chain unconditionally, only ever flip YES->NO"
// rule -- see Docs/INVARIANTS.md #20, which states the exception and its three
// conditions. Every OTHER seat in APMF still chains.
//
// ── SCOPE IS THE SAFETY ARGUMENT ────────────────────────────────────────────
// `GetMagicTarget`'s implementation (0x81e020) is the BASE, SHARED by 13 of the
// 14 caster vtables -- including Stagger, Disarm and Reanimate. An unscoped
// redirect would aim HOSTILE effects at the ally. So:
//   * WIDENED 2026-10-05 (feat/apmf-buff-summon-seats): these seats now install on
//     TEN caster vtables -- Restore, Offensive, Ward, Summon, Cloak, Light,
//     Invisibility, BoundItem, Armor, Script -- every type a claimed buff, ward,
//     summon or rowless spell keys (see CastSeats.cpp SeatTypes()); still never
//     Stagger, Disarm, TargetEffect, Paralyze or Reanimate. A summon / reanimate
//     SELF claim keeps the engine's own placement (0x0A chains, 0x0D leaves the
//     engine default; NativePlacement in the .cpp). The paragraph below is the
//     2026-09-06 history of the scope rule:
//   * these seats install on `VTABLE_CombatMagicCasterRestore` AND
//     `VTABLE_CombatMagicCasterOffensive` ONLY (2026-09-06: a claimed hostile
//     spell -- e.g. Firebolt -- classifies into the Offensive caster, never
//     Restore, so a claim on it is inert without a seat there too; Stagger,
//     Disarm, Reanimate and the other 11 caster categories are still NEVER
//     touched), RTTI-verified at install; and
//   * every thunk additionally requires an exact match on the DRIVEN FORM
//     (`this->magicItem == the claim's proxy-or-spell`) for the deliberating
//     actor. Two independent gates, either of which alone would suffice.
// A Restore/Offensive caster that is not the claim's is untouched; it chains.
//
// ── kSelf SPELLS STILL NEED THE PROXY ───────────────────────────────────────
// `ControlMap::ApplyRequest` mints a kTargetActor delivery-flip copy of a kSelf
// spell claimed at an ally (core/CastProxy.h) and the seats drive THAT form -- the
// field-proven road. (CORRECTED 2026-10-06, APMF-B62: `FindTargets`' Self branch DOES
// read `desiredTarget` when it is an Actor, and 0x0A feeds it; the old "never reads"
// premise was wrong, the un-proxied road is simply unproven.) kTargetActor spells
// (Healing Hands) need no proxy: seat 0x0A's handle becomes `desiredTarget`.
//
// ── THREADING ───────────────────────────────────────────────────────────────
// All four thunks run on the COMBAT thread. Each does exactly one lock-free RCU
// read (`ControlMap::TryGetCastSeatClaim`), touches no follower list, takes no
// mutex, and reads only `CombatController` members BELOW the AE +0x68 layout
// divergence (`attackerHandle` 0x28) -- static_assert'd in the .cpp. The target
// is carried as a pre-resolved native `ActorHandle` so no thunk ever runs a form
// lookup (which would take the engine's forms-map lock).
//
// ── CONFIG ──────────────────────────────────────────────────────────────────
// `Data/SKSE/Plugins/APMF.ini`, section `[CastSeats]`:
//   EnableAimSeat=0|1   (default 1) -- kill-switch for seat 0x0D ONLY. The
//     `CombatProjectileAimController::+0x30` target override is the one field
//     here reached by a raw offset rather than a pinned CommonLib member (the
//     class has no header in the pinned rev -- only a forward declaration), so it
//     gets its own switch AND a runtime vtable-identity check before any write.
//     See the .cpp's guard. The other four seats have no flag: they are pure
//     vfunc answers on pinned, RTTI-verified symbols.
//   EnableChargeGuard=0|1 (default 1, bound-bow plan 2.3) -- the ch.8b charge guard
//     (a claimed charge of a guarded shape holds the actor's own melee leaves).
// ============================================================================

#include "core/ControlMap.h"   // CastSeatClaim (ClaimMatch)

namespace apmf::castseats {

    // Install the four caster seats (0x06/0x07/0x0A/0x0D) on the Restore caster
    // vtable. Call at kDataLoaded, AFTER core/AiCastSeats.cpp's passive probe so
    // that probe keeps observing the ENGINE's raw answer beneath these (write_vfunc
    // chains newest-first: last installed sits outermost). VR-refused (the vtable
    // indices are SE/AE-verified only). Idempotent / install-once.
    void Install();

    // PASSIVE (principle 5, feat/apmf-buff-summon-seats): per seated caster type, the number of
    // seat calls a live claim ANSWERED, "Type=0x06/0x07/0x0A/0x0D" (plus the 0x0A calls that kept
    // the engine's own placement for a summon / reanimate self claim). Relaxed atomic reads; any
    // thread. Printed by the [ctcensus] HEARTBEAT.
    std::string SeatCountsLine();

    // ABI v46: the APMF_API::CastSeatCoverage ROW bits of the caster types whose 0x06, 0x07 and 0x0A seats
    // were written at Install() (0 before it, on a refused runtime, or for a row switched off). Any thread.
    std::uint32_t CoverageMask();

    // The engine's "already applied" walk (AE 0x81E400 / 0x81E6C0, see the Bound note in CastSeats.cpp): does
    // `a_actor` carry an active effect whose spell IS `a_item`? Always false for a concentration spell, as in
    // the engine. Combat thread (the same read the 0x06 seat makes there).
    bool EffectAlreadyOn(RE::Actor* a_actor, RE::MagicItem* a_item);

    // ---- FIRE ONCE (ABI v47, kCastFlag_FireOnce; the banner is in CastSeats.cpp) ----
    // Is the flag served on this install? False before Install(), on a refused runtime, with [CastSeats]
    // EnableFireOnce=0, or without its event source; the reason is a static string. Any thread.
    bool        FireOnceArmed();
    const char* FireOnceNotArmedReason();
    // Has this claim's one cast fired? Any thread (leaf mutex, no engine call).
    bool FireOnceSpent(APMF_API::Handle a_handle);
    // The WHETHER half for a seat in another file: true (logged) = answer NO. False for a claim without the flag.
    bool FireOnceHold(RE::CombatMagicCaster* a_this, RE::CombatController* a_cc, const CastSeatClaim& a_claim,
                      RE::FormID a_actor);
    // The seat is about to answer YES for this claim. No-op without the flag. `a_type`: a string literal.
    void FireOnceNoteYes(const CastSeatClaim& a_claim, RE::FormID a_actor, RE::FormID a_driven, const char* a_type);
    // Drop every record (a load, a new game). GAME THREAD.
    void ResetFireOnce(const char* a_why);

    // The ONE claim test every caster seat uses, for a seat that lives in another file
    // (core/ReanimateSeat.cpp, ABI v42): does a live, winning kIntent_Cast claim on the
    // deliberating actor (`a_cc->attackerHandle`) drive `a_this->magicItem`, with a resolved
    // target handle, and does it outrank (Cast facet) the source of the answer it replaces
    // (`a_prevFn` = the function that seat's 0x06 displaced on its vtable)? `a_count`: true at the
    // seat that starts a cast (0x06), false at the others, so each cast is counted once. Combat
    // thread; one lock-free RCU read. `a_needTarget` false drops ONLY the resolved-target-handle
    // requirement (every other test, the ranking included, is the same): the Reanimate corpse seat
    // must answer NO for a corpse claim whose target never resolved, not chain to the engine.
    struct ClaimMatch {
        RE::FormID          actor  = 0;
        RE::FormID          driven = 0;   // the claim's proxy, else its spell
        apmf::CastSeatClaim claim{};
    };
    bool MatchClaim(RE::CombatMagicCaster* a_this, RE::CombatController* a_cc, std::uintptr_t a_prevFn, bool a_count,
                    ClaimMatch& a_out, bool a_needTarget = true);

    // ---- ch.8b CHARGE GUARD (bound-bow plan 2.3; the banner is in CastSeats.cpp) ----
    // Armed at Install ([CastSeats] EnableChargeGuard, default 1, and a covered caster row). Any thread.
    bool ChargeGuardArmed();
    struct ChargeGuardHold {
        APMF_API::Handle handle = APMF_API::kInvalidHandle;   // the cast claim (ranked against the Engine's tree)
        RE::FormID       spell  = 0;
        RE::FormID       driven = 0;                          // the claim's proxy, else its spell
        int              hand   = -1;                         // 0 left, 1 right: the hand casting it
        const char*      shape  = nullptr;                    // the kChargeGuardShapes row (a string literal)
    };
    // True when a hand of `a_actor` is casting (currentSpell) the driven form of a LIVE, DRIVING kIntent_Cast claim whose
    // spell is in an ON row of kChargeGuardShapes (never a concentration claim or spell). COMBAT THREAD (the act thunk):
    // one RCU copy-out, the actor's own caster slots, the cached spell facts. Never throws.
    bool ChargeGuardHolds(RE::Actor* a_actor, ChargeGuardHold& a_out);
    // Count a leaf the guard held (`a_held`) or that the ranking let run, and log the first held leaf per (actor, claim).
    void ChargeGuardNote(RE::FormID a_actor, const ChargeGuardHold& a_hold, const char* a_leaf, bool a_held);

}
