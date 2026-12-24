#pragma once

// ============================================================================
// THE OUTFIT SEAT: a conjured weapon keeps the hand (2026-12-23, feat/outfit-hold; INVARIANTS #17a).
//
// The engine's outfit routine (AE id 418622 / SE 24234 / 1.7.104 0x3C4440),
//   void(TESNPC* npc, TESObjectREFR* actor, bool, bool, bool, bool)
// strips the worn marks of the inventory, clears both hands and dresses the actor again. The hand clear
// raises no equip event (the equip sink never sees it) and it ends a bound weapon's effect. A conjured bow
// triggers it by itself: its effect script adds the arrows, a script AddItem asks for a gear re-evaluation,
// and the actor's next 3D update runs the routine through TESNPC::InitWornForm.
//
// write_call<5> on all 12 callers of the routine. While a cast claim's product is in the actor's hand
// (equipgate::HoldsProduct, the reader of the product hold) or a live cast claim is conjuring one (its spell is
// in a hand or being cast), the call is POSTPONED: recorded and not made. It is made later, once, with the same
// arguments, on the actor's own update, when neither holds any more, unless a newer call has run meanwhile.
// Never dropped for a living, loaded actor, also under a ch.17 claim. The rules are core/OutfitHold.h (pure,
// host-tested): the caller table, the decision, the owed calls and their fate.
//
// THREAD: any. The routine runs on the engine's job threads (the 3D update is a message of the "Post process"
// job, the AI update an actor-update job) and on main. The thunk reads what the equip sink reads there: the
// actor's hands, the grant leaf lock, the RCU snapshot, the product cache. The owed calls are under one leaf
// mutex, taken after those reads and with nothing called under it.
// THE REPLAY runs where the engine itself runs the routine for that actor: at the end of his own update, in his
// "Actor update" job (AE 41369 0x7706B0; 1.5.97 0x6DBAC0, 1.6.1179 0x7728E0, 1.7.104 0x7833D0). That job calls the
// actor's process update (AE 37347 -> 39108 -> 39637, where callers 5 to 8 sit) and then, on the same thread, vfunc
// 0xAD, whose Harbinger thunk is the replay's caller. The job list waits for every actor's job before the later
// lists (detection, script, "Combat and magic") may start. The player's update seat is NOT such a place: those
// lists may already run beside it (MAP "P0 OVERLAP PROBE").
//
// NOT SAVED. An owed call is lost by a load. Nothing stripped the actor (a caller that strips first always
// passes), so the save holds the gear he wears, and after the load he wears it until the engine dresses him again.
// No claim and no grant survives a load either, so nothing is held back then; the conjured weapon ends with its
// own spell, which the engine saves and loads itself (BoundItemEffect overrides the save and load slots).
// ============================================================================
namespace apmf::outfitseat {

    // kDataLoaded, after equipsink::Install() (the grants) and the self-check. Install-once.
    void Install();

    // The actor's OWN update, after the engine's (Arbiter::OnActorUpdate, any thread): make the call he is owed when it is
    // due. One atomic load while nobody is owed one. Never throws.
    void OnActorUpdate(RE::Actor* a_actor) noexcept;

    // MAIN, once per frame after the pump (Arbiter::OncePerFrame): drop the owed calls of the dead and the gone, the 60 s
    // heartbeat. Never makes the call.
    void Poll();

    // MAIN, kSaveGame, before the engine writes (the frame's jobs are idle there): what is due is replayed now. What still
    // waits for a conjured weapon stays in memory for the running game (nothing of the seat is saved) and is named in one line.
    void BeforeSave();

    // kPreLoadGame / revert: every owed call belongs to the world that goes away.
    void ResetAll(const char* a_why);

}  // namespace apmf::outfitseat
