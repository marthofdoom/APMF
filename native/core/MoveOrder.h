#pragma once
#include "core/MoveOrderLogic.h"

#include <string>

// THE STRICT MOVEMENT ORDER (ch.24 kApproach_Strict, ABI v48). See core/MoveOrder.cpp. The channel
// (channels/CombatApproach.cpp) owns the claim and calls Publish / Clear; the seats read the slot table.
namespace apmf::moveorder {

    // kDataLoaded, BEFORE actiongate::Install (which chains its own act() over the selector vtable): verifies every row
    // and byte guard, then writes the seven vtable seats (B1 B2 V0 V2 V3 V4, and M3 on the Return To Combat Area leaf's
    // update, H-M1 P-B), or none.
    void Install();

    // Strict orders are served: the seats are in and ch.24 is installed. Any thread.
    bool          Served();
    const char*   NotServedReason();
    std::uint32_t Caps();   // APMF_API::MoveCaps bits, 0 while not served

    // Any thread. Room for one more order on `a_fid` (he has a slot, or one is free).
    bool HasRoom(RE::FormID a_fid);

    // GAME THREAD. The order on `a_s.fid` is live with these values (a_s.serial is filled here). Writes only what
    // changed; a new a_s.gen starts the runtime block over. False = no free slot.
    bool Publish(movelogic::Snapshot a_s, std::uint64_t a_worldMs);
    // GAME THREAD. The order is not live any more (SUMMARY line; `a_repoint` = its successor follows, the line is throttled).
    // No-op without a slot.
    void Clear(RE::FormID a_fid, const char* a_why, std::uint64_t a_worldMs, bool a_repoint = false);
    void ResetAll(const char* a_why);
    std::uint32_t NextGen();

    // GAME THREAD (ch.24 Poll, every sweep of a live strict order): his graph's bAnimationDriven, the scripted-move part of a
    // block's excuse (M3 reads it on the combat thread, where the graph is never read).
    void NoteAnimDriven(RE::FormID a_fid, bool a_animDriven);

    // Both ends of ch.24's return-leaf tail are seated: M3 (the leaf's update) and core/ActionGate.cpp's act seat on the leaf.
    // Without the act seat a tail could outlive its leaf, so none is opened. Any thread, after both Installs.
    bool TailSeated();
    // His movement picks, for ch.24's stall floor and prompt end (GAME THREAD). Zeroes while no pick ran under his order yet.
    struct PickFacts {
        std::uint32_t               picks      = 0;   // under this order
        std::uint64_t               lastPickMs = 0;   // WORLD ms
        apmf::movelogic::DeadRun    dead{};           // the uncarried picks in a row whose reason no waiting cures
    };
    PickFacts   PicksOf(RE::FormID a_fid);
    // S3 (channels/CombatApproach.cpp MendOff, his own combat thread) looked at his area, found it off or missing and could not mend
    // it: from here on GetState may name that reason (movelogic::ReportedWhy). Lock-free; nothing when he has no order.
    void        NoteRepairRefused(RE::FormID a_fid, std::uint64_t a_worldMs);
    std::string NotCarriedTextOf(RE::FormID a_fid);   // the last uncarried pick's reason, in words (GAME THREAD)
    // The Return To Combat Area leaf's act(), from core/ActionGate.cpp's act seat BEFORE the engine's own (combat thread; any
    // other node returns at once). A new run: his open tail (movelogic::TailTable) closes. Called only while a tail is open.
    void NoteReturnAct(void* a_node, void* a_thread);

    // GAME THREAD (ch.24 Poll): the phase-change lines, the BLOCKED lines and the per-actor status line.
    void PollLines(RE::FormID a_fid, std::uint64_t a_worldMs);
    void HeartbeatLine();

    // Any thread.
    std::uint32_t PhaseOf(RE::FormID a_fid);
    // TRAP for every reader of `a_out->mode`: kMove_Free == 0 == zero-init. A block whose `size` is below
    // kMoveOrderInfoV48Size is not filled, and an actor with no order leaves `mode` 0 too: set `size`, and test the phase
    // (None = no order) before reading mode 0 as Free (channels/CombatEntry.cpp ch.21 watchdog does both).
    std::uint32_t GetState(RE::FormID a_fid, APMF_API::APMF_MoveOrderInfo* a_out);
    // APMF_API_v48::SetMoveOrder. GAME THREAD (else WrongThread). H-M1 P-C: Free, Stand, GoTo, Kite replace the claim's order
    // in place (ch.24 StoreOrder, published by Poll; Free keeps the last order's point with the claim's R); Disengage and
    // Path answer ModeNotServed. Every refusal is logged.
    std::uint32_t SetOrder(APMF_API::Handle a_claim, const APMF_API::APMF_MoveOrder* a_order);

}
