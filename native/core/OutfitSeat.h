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
// (equipgate::HoldsProduct, the reader of the product hold) or a live cast claim is conjuring one, the call
// is POSTPONED: recorded and not made. It is made later, once, with the same arguments, on the game thread,
// when neither holds any more. Never dropped for a living, loaded actor, also under a ch.17 claim. The rules
// are core/OutfitHold.h (pure, host-tested): the caller table, the decision, the owed calls and their fate.
//
// THREAD: any. The routine runs on the engine's job threads (the 3D update is a message of the "Post process"
// job, the AI update an actor-update job) and on main. The thunk reads what the equip sink reads there: the
// actor's hands, the grant leaf lock, the RCU snapshot, the product cache. The owed calls are under one leaf
// mutex, taken after those reads and with nothing called under it.
// ============================================================================
namespace apmf::outfitseat {

    // kDataLoaded, after equipsink::Install() (the grants) and the self-check. Install-once.
    void Install();

    // MAIN, once per frame after the pump (Arbiter::OncePerFrame): replay what is due, the 60 s heartbeat.
    void Poll();

    // MAIN, kSaveGame, before the engine writes: what is due is replayed now. What still waits for a conjured
    // weapon stays in memory for the running game (nothing of the seat is saved) and is named in one line.
    void BeforeSave();

    // kPreLoadGame / revert: every owed call belongs to the world that goes away.
    void ResetAll(const char* a_why);

}  // namespace apmf::outfitseat
