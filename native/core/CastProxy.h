#pragma once
#include "APMF_API.h"

// ============================================================================
// APMF core -- the DELIVERY-FLIP PROXY POOL (was core/CastExecutor.{h,cpp}).
//
// WHAT THIS IS NOW. The forced cast DRIVE that used to live here (PhaseSelect ->
// PhaseRest -> PhaseDrawn -> PhaseFire -> PhaseHold -> ParkHand, the wall-clock
// Budget plumbing, the `CastSpellImmediate` guaranteed-delivery fallback and the
// ch.8 `+ACT` opt-in) is RETIRED (feat/ai-cast-seats-impl, marth 2026-09-05).
// It is superseded by the five ENGINE SEATS in core/CastSeats.cpp +
// core/EquipGate.cpp, which make the NPC's OWN combat AI select, equip, charge,
// aim, fire and channel the claimed spell at the claimed target -- a real
// animated native cast, with no APMF equip/anim/cast write at all. See
// Docs/CHANNEL-MAP.md ch.8b and Docs/INVARIANTS.md #20.
//
// WHAT SURVIVED. A delivery-flipped COPY of a kSelf spell (identical data + shared
// source `Effect*`, `delivery = kTargetActor`) that the AI selects and casts at an
// ally instead -- the FIELD-PROVEN road for ally heals (2026-09-05/06).
// CORRECTED 2026-10-06 (review F6, APMF-B62): the reason this used to give -- "a kSelf
// spell ALWAYS lands on the caster; the Self branch never reads desiredTarget" -- is
// false on all three builds. FindTargets' Self branch (AE 0x5BC98A / SE 0x54D508 /
// 1.7.104 0x5CB4D1) applies a kSelf spell to `MagicCaster::desiredTarget` (+0x20) when
// that resolves to an Actor, else to the caster, and seat 0x0A FEEDS desiredTarget
// (AE 0x89EE30 -> 0x5BB720 -> SetDesiredTarget 0x5BE720). Whether an un-proxied kSelf
// claim at an ally would land on the ally is UNPROVEN (never observed); the proxy stays
// because it is the proven road, not because the other is proven impossible.
//
// THE REVERSE FLIP (feat/apmf-self-delivery-proxy, marth 2026-10-05: "a self cast is
// valid if its needed, just needs to be animated"). An AIMED / TOUCH / TARGET-ACTOR
// beneficial spell claimed at the claimant itself (an explicit self target) has the
// opposite problem: aimed, it is a projectile at its own shooter; touch, a reach test
// that cannot pick the caster; target-actor, an aim controller pointed at itself
// (APMF-B39 F1/F2). So the pool also mints a SELF-FLIP copy (`delivery = kSelf`,
// same shared effects) and the seats drive that. A kSelf form takes the engine's own
// self road, the one a native Oakflesh self claim already takes: the classifier keys
// its self=1 row natively (CombatMagicItemData ctor [+0x4c] = GetDelivery()==kSelf,
// AE 0x81D5BC / SE 0x780F5C / 1.7.104 0x832AAC), no aim controller is built (49081
// builds one for Aimed/TargetActor only: AE 0x89EBF3 / SE 0x808392 / 1.7.104
// 0x8B4093), and FindTargets' Self branch (AE 0x5BC98A / SE 0x54D508 / 1.7.104
// 0x5CB4D1) applies it to the caster (desiredTarget if it resolves to an Actor --
// seat 0x0A answers the claimant -- else the caster itself; no projectile). The
// direction of a flip is fixed by the SOURCE's delivery (kSelf -> kTargetActor,
// anything else -> kSelf), and the direction is part of the pool key.
//
// Two lifecycle rules ride on it, both INVARIANTS #19 (a runtime-minted form must
// never be reachable from a save, and must drop its borrowed pointers before a
// load):
//   * TRANSIENT TEACH. The AI's own equip selector can only choose a spell the
//     actor KNOWS, and `CombatInventory::Rebuild` only builds a
//     `CombatInventoryItem` for a spell in the actor's spell list -- so the proxy
//     is `AddSpell`'d when the cast claim is applied and `RemoveSpell`'d when it
//     is released. Never persisted as a real learned spell.
//   * BORROWED POINTERS. `Configure` shares the SOURCE spell's `Effect*` objects
//     BY POINTER. `ResetAll` clears them BEFORE nulling a slot, or the load-time
//     dynamic-form purge would free a live spell's effect array through a dead
//     proxy (MFO's `native/Actuation_Direct.cpp` lesson). Since 2026-10-26 it also
//     copies the source's menu display object (a borrowed form pointer, nulled
//     by `ResetAll` too) and its name (an OWNED pool reference, left to the form's
//     own destructor). The equip slot stays the factory's EitherHand (every proxy
//     has had it; review F1 of 6ea134d). Since H-C1 step H every copy OWNS a copy of its source's
//     keyword array (APMF-B206 closed): engine heap, freed by the form's own destructor, never by ResetAll;
//     a re-point RETIRES the old array, never frees it (review F2, a worker may still read the form).
//
// CLIENT DEPENDENCY (documented, not enforceable from here). Teaching the proxy
// only makes it selectable once the actor's `CombatInventory` REBUILDS -- the one
// confirmed dirty-trigger is a change of `Actor::GetCombatStyle()` (RE notebook
// D6). MFO already swaps `MFO_CastStyle` on a commanded cast, which dirties it.
// APMF deliberately does NOT force a rebuild: there is no RTTI/struct-verified,
// version-robust lever for it on the pinned CommonLib (#7), and inventing one
// would be manufacturing the AI's decision (#0).
//
// THE CARRIER KIND (ABI v50, kCastFlag_CarrierRow, H-C1). A claim with the carrier bit drives a pool copy that
// seat 0 keys on the Script row (core/CastClassify.cpp). The copy keeps its source's delivery (Flip::kNone) unless
// a flip is called for anyway; either way its KIND is part of the pool key. Two rules differ from a plain copy:
//   * TEACH AFTER PUBLISH (trap T1): Acquire does not teach a carrier copy, ControlMap posts TeachIfLive, which
//     runs on the pump after the claim's Publish. An item built while no claim is visible would be keyed natively
//     for its whole life.
//   * ANY-THREAD ID MIRROR: IsCarrierForm answers "is this form a carrier copy" on the combat thread, so the 0x0F
//     carrier deny (core/EquipGate.cpp) refuses a carrier copy that no live outranking claim drives.
//
// THREADING. Every entry point here is WRITER/MAIN-THREAD ONLY (IsCarrierForm excepted: any thread) -- the
// `ControlMap::Drain` seat (where `Acquire` runs, from `ApplyRequest`), the
// `apmf::mainthread` pump (where `Unref` runs, one hop AFTER the claim's removal
// has been published -- see core/ControlMap.cpp PostProxyUnref; Drain and Pump
// share the one confirmed-main seat, Arbiter::OncePerFrame), and the SKSE save / load messages
// and the save/revert callbacks. It makes engine calls (`AddSpell`/`RemoveSpell`/`DeselectSpell`) and
// must never be reached from a combat-thread seat.
// ============================================================================

namespace RE { class SpellItem; class Actor; }

namespace apmf::castproxy {

    // Which hand(s) the claim a proxy serves occupies. Part of the proxy's KEY
    // (review F3, 2026-10-05): the engine seats resolve a claim BY ITS DRIVEN FORM
    // (ControlMap::TryGetCastSeatClaimForForm), so two live claims on one actor --
    // e.g. the same heal on the left hand at ally A and on the right hand at ally
    // B -- must drive two DIFFERENT forms, or every seat resolves both hands to the
    // first claim's target. A dual claim occupies both hands and is its own key.
    enum class Hand : std::uint8_t { kRight = 0, kLeft = 1, kDual = 2 };

    // Which way a proxy flips its source's delivery. kToTargetActor: a kSelf spell
    // claimed at ANOTHER actor (the original delivery flip). kToSelf: an Aimed / Touch /
    // TargetActor spell claimed at the claimant ITSELF (the self-flip proxy,
    // feat/apmf-self-delivery-proxy). Part of the pool key; Acquire refuses a direction
    // the source's own delivery does not call for.
    // kNone (ABI v50): a same-delivery copy, legal ONLY as a carrier (Acquire refuses it otherwise).
    enum class Flip : std::uint8_t { kToTargetActor = 0, kToSelf = 1, kNone = 2 };

    // Hand this owner a delivery-flip proxy for `a_src` on `a_hand`, flipped `a_flip`,
    // and TEACH it so the AI's own inventory can build an item for it. Keyed by (owner,
    // source spell, hand, flip) and REFERENCE-COUNTED: if the owner already has a live proxy for
    // this exact spell on this exact hand key, the SAME form is returned and its ref
    // count goes up by one; otherwise a free slot is configured for it (ref count 1).
    // Two live slots never share a form, and a minted form whose FormID is 0 or
    // collides with another slot's is refused loudly, so the two hands' proxies are
    // always distinct FormIDs. A slot holding refs is never re-pointed at a
    // different spell. Every nonzero return is ONE ref the caller's claim owns and
    // must give back through Unref exactly once.
    // Returns 0 when no slot is free / the actor is not loadable / the form factory
    // refuses, or `a_flip` does not match the source's delivery (kToTargetActor needs a
    // kSelf source, kToSelf a non-kSelf one) (no ref taken) -- in which case the CALLER
    // must not let the seats serve the claim: the original kSelf form cast "at an ally"
    // would silently heal the caster, and the original aimed form cast "at the caster"
    // is a ray at its own shooter. WRITER/MAIN THREAD ONLY.
    // A kToSelf mint also arms a passive LANDING watch (principle 5), checked by
    // OnOwnerUpdate below on the owner's own update: it logs `[castproxy] ... self-flip
    // proxy ... LANDED on the caster` once, or, 5 s after the slot's last ref went without
    // one, `... NOT seen on the caster`. Read-only.
    // Slot choice for a mint (review F3): a free slot already mirroring this source with
    // this flip, else a never-minted slot, else the one freed longest ago -- a freed form
    // can still be the `spell` of a live effect until it runs out (APMF-B58).
    // CARRIER KIND (ABI v50, kCastFlag_CarrierRow): `a_carrier` is part of the key in the share loop AND in the
    // free-slot rank (a plain copy's form id is never re-used as a carrier with a stale item of the same kind, trap
    // T1). A carrier copy is configured but NOT taught here: the caller posts TeachIfLive after Publish, so seat 0
    // sees the claim before the engine can build an item for the copy. Flip::kNone is legal only with a_carrier.
    RE::FormID Acquire(RE::FormID a_owner, RE::SpellItem* a_src, Hand a_hand, Flip a_flip, bool a_carrier);

    // Teach a CARRIER copy (ABI v50) to its owner, only if the slot holding `a_proxy` is still that owner's, still
    // carrier kind and still holds a ref; logs either way. Posted by ControlMap::ApplyRequest (mainthread::Post),
    // so it runs on the pump strictly AFTER the claim's Publish (trap T1). WRITER/MAIN THREAD ONLY.
    void TeachIfLive(RE::FormID a_owner, RE::FormID a_proxy);

    // Is `a_form` a pool form configured as a CARRIER copy (ABI v50)? Relaxed atomic loads over the minted prefix,
    // no lock: ANY THREAD (the 0x0F carrier deny on the combat thread). Zeroed by ResetAll; a slot re-pointed from
    // carrier to plain clears its entry (REVIEW-BACKLOG N1: a stale item of that form is then not denied by id).
    bool IsCarrierForm(RE::FormID a_form);

    // Give back ONE claim's ref on `a_proxy` (the FormID Acquire returned to it).
    // Un-teaches + deselects + releases the slot only when the LAST ref goes, so
    // releasing one hand's claim never pulls the form out from under another live
    // claim that names it. Logged once per change, with the ref count. The single
    // choke point every claim-removal path reaches (ControlMap's ApplyRelease,
    // dual/single eviction, unload sweep and ReleaseAll). MUST run AFTER the
    // removal has been published -- the callers defer it through
    // apmf::mainthread::Post (Docs/INVARIANTS.md #20). WRITER/MAIN THREAD ONLY.
    void Unref(RE::FormID a_owner, RE::FormID a_proxy);

    // Drop ALL proxy state (revert / new game / kPreLoadGame). Clears every form's
    // BORROWED source `Effect*` FIRST, then nulls the slot, so the load-time form
    // purge can never free a live spell's effect array through a dead proxy, and
    // the fixed-size pool can never stay permanently occupied by an owner that no
    // longer exists (`ControlMap::Clear()` deliberately does not call
    // `channel->Release`, so nothing else would reset it). Also disarms every self-flip
    // landing watch (under each watch's leaf mutex). Makes
    // no engine calls. MAIN THREAD ONLY (the SKSE revert / kPreLoadGame seat).
    void ResetAll();

    // The self-flip LANDING WATCH's check (principle 5, passive). Called for EVERY NPC from
    // core/Hook.cpp's Character 0xAD thunk (via Arbiter::OnActorUpdate), right AFTER that
    // actor's own Actor::Update, on whichever worker thread runs it -- so the owner's
    // active-effect list is read on the thread that runs the owner's own effect update, not
    // from the player seat (review F4). One relaxed load when no watch is armed; otherwise
    // relaxed FormID compares, and for the owner a try_lock of that watch's leaf mutex (never
    // waits) and a read of its own list. Logs; changes nothing. ANY THREAD.
    void OnOwnerUpdate(RE::Actor* a_actor);

    // THE SAVE SWEEP (INVARIANTS #19, rewritten 2026-11-15 after the Save373 crash). Called
    // SYNCHRONOUSLY from plugin.cpp's kSaveGame message, which SKSE64 dispatches BEFORE the
    // engine writes anything (Hooks_SaveLoad.cpp SaveGame_Hook: Dispatch_Message, then the
    // original). It used to run in the co-save callback, which SKSE64 calls from the Papyrus
    // global-data hook, AFTER every actor record is already in the buffer: Save373 kept the
    // proxy in Auri's left hand and spell list although the sweep "ran".
    // For every actor of the four process lists, the player and every actor that owns or
    // earlier owned a pool slot (looked up by id: a follower with no AI process is in no
    // list), against EVERY minted pool form (live or freed slot), it leaves no reference
    // the save writes. NOT covered: an actor outside the process lists that never owned a
    // slot (an ally that left the lists while still carrying a proxied buff).
    //   * spell slots: Actor::DeselectSpell + RemoveSpell (the engine's own paths), then a
    //     re-read of every slot and a direct member write for what the engine left. The
    //     disassembly (all three builds, CastProxy.cpp) shows DeselectSpell clears a hand only
    //     when selectedSpells[i] is the spell AND AIProcess::equippedForms holds an entry for
    //     it, and RemoveSpell deselects only when the spell is in addedSpells. Each direct
    //     repair is a WARN line. A caster still MID-CAST on a pool form (state != kNone) is
    //     ended with MagicCaster::InterruptCast first (the verified "PositionCast.InterruptCast"
    //     row), which nulls its spell itself; if that row refused, the caster is left as it
    //     is and an ERROR says the save will hold the form.
    //   * active effects: an effect whose `spell` is a pool form is re-keyed to the REAL
    //     source spell (the one that owns its Effect*), so the save writes a real form and
    //     the same effect index. SaveWrittenCheck puts the proxy back once the record is out.
    // Slots keep their owner and refs; ReteachLive (posted by plugin.cpp) re-teaches.
    // Nothing to do, and nothing logged, while no pool form is minted. MAIN THREAD.
    void PreSaveSweep();

    // THE PRE-LOAD UN-TEACH (APMF-B48, stability audit H2, 2026-11-16). Called SYNCHRONOUSLY from plugin.cpp's
    // kPreLoadGame case, AFTER Arbiter::ReleaseAll and BEFORE ResetAll. ReleaseAll's per-claim Unrefs are only POSTED
    // (and the kPreLoadGame Discard then drops them unrun), and ResetAll forgets the owners and makes no engine call,
    // so nothing used to un-teach a proxy still taught when the load began: a persistent follower OUTSIDE the
    // incoming save's process lists carried the purged 0xFF form in its spell list into the new world, where the load
    // repair could not tell a reused address from a live spell (the Save373 mechanism, other slot). For every actor
    // PreSaveSweep covers -- the four process lists, the player, and every CURRENT and EARLIER owner of a pool slot
    // (by id) -- against every minted pool form: Actor::DeselectSpell + RemoveSpell (the engine's own paths, the calls
    // Unref makes), then a re-read and the same direct member write for what the engine left (a mid-cast caster
    // ended by InterruptCast first). Active effects are NOT re-keyed here (the save sweep's step 4 is for a save
    // that continues; see REVIEW-BACKLOG APMF-B48). kPreLoadGame runs where a save's load is processed: the queued
    // load in Main::Update's BGSSaveLoadManager pass (AE 0x645F3A), after the frame's job events were reset and
    // before the frame's kick, or a menu with the game paused. Nothing to do while no pool form is minted. MAIN.
    void PreLoadUnteach();

    // The SECOND CHECK, from plugin.cpp's co-save save callback (after the actor records are
    // written, inside the same save call). Scans again: a reference still found here was
    // there when the engine wrote the actor, so it WARNs that the .ess may hold it (and
    // clears it for the session). If kSaveGame never ran for this save it runs the sweep
    // late, with the same WARN. Then it re-keys the effects PreSaveSweep re-keyed back to
    // their proxy (the seats' "already applied" bound reads the proxy), each re-validated
    // on its target's own list. Its CLEAN line speaks for the actors PreSaveSweep covers
    // (process lists, player, slot owners) and says so; it is not a claim about every actor. Returns true when it had to sweep late, so the caller
    // posts ReteachLive. MAIN THREAD (the save call).
    bool SaveWrittenCheck();

    // THE LOAD-SIDE REPAIR (2026-11-15). A save written before the fix above can name a
    // runtime form in an actor's hand, selected slot, spell list or caster. On load the
    // engine resolves that id to whatever form holds it at that moment; when that form is
    // destroyed the actor keeps a pointer to freed memory, and the first reader crashes
    // (Save373: Immersive Equipment Displays, 0.8 s after the load).
    // For every actor of the four process lists and the player (no pool slot has an owner
    // right after a load) this tests every such pointer WITHOUT trusting it: a guarded 4-byte read of the id it would hold, then
    // "does the form map hold THIS pointer under that id" (TESForm's destructor erases its
    // own map entry, so a destroyed form can never pass). A DEAD pointer is cleared with a
    // direct member write (null / array erase) and one WARN line per repair. A pointer
    // proven LIVE is then checked for its form type against the slot (hands / equipped
    // list: the equippable types; selected slots / casters: MagicItem types; spell list:
    // SPEL / SCRL; power: SPEL / SHOU): a live form of a type the slot cannot hold is a
    // reused id or address and is cleared like a dead one. No engine call is ever made on
    // such a pointer (InterruptCast reads through the spell). A LIVE 0xFF
    // form in a slot is not touched (it may be another mod's persisted form), but its actor
    // is WATCHED on every pump until the form leaves the slot or dies, with no expiry, so a
    // form destroyed later is repaired on the next pump. A dead `spell` in an ACTIVE EFFECT
    // is reported (ERROR) by the two load passes and not repaired: its Effect* died with it
    // and no engine path is safe on it. The per-pump watch does not walk effects.
    // plugin.cpp calls it synchronously in kPostLoadGame (before the first frame of the
    // loaded game; the Save373 reader ran from the main loop) and posts it once more for
    // the first pump. Exactly 1.6.1170 / 1.5.97 / 1.7.104 (the member offsets are proven
    // there), else refused with one line. MAIN THREAD.
    void RepairAfterLoad(const char* a_when);

    // Re-teach every slot that still holds refs (review F1, 2026-10-05). The save
    // sweep above un-teaches the proxies of claims that are still LIVE, and only
    // Acquire teaches -- a client that keeps its claim alive with Repoint heartbeats
    // never calls it again, so its proxy stayed unknown (unselectable) for the rest
    // of the claim. plugin.cpp Posts this through apmf::mainthread right after the
    // kSaveGame sweep, so it runs on the next Pump (after Drain, on the confirmed main
    // seat), i.e. after the save call has returned; a load that follows Discard()s it.
    // Logs each re-teach. WRITER/MAIN THREAD ONLY.
    void ReteachLive();

}
