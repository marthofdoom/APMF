#pragma once
#include "APMF_API.h"

namespace apmf::movelogic { struct AreaFacts; }   // core/MoveOrderLogic.h

// ch.24 COMBAT APPROACH (kIntent_CombatApproach, ABI v19). See channels/CombatApproach.cpp.
namespace apmf::combatapproach {

    // ABI v39 (kApproach_Point), review F2-1 of f82ece3: the largest |coordinate| a declared point may have. A finite
    // but absurd value (1e30) would overflow the distance math to infinity. No cell of any worldspace lies beyond a
    // few hundred thousand units of its origin (a cell is 4096 units); this is generous and still far below any
    // float trouble. Checked at the call (core/ControlMap.cpp) and again in the sweep (a Repoint).
    inline constexpr float kPointCoordBound = 4000000.0f;
    [[nodiscard]] inline bool PointInBounds(float a_x, float a_y, float a_z) noexcept {
        const auto ok = [](float v) { return v >= -kPointCoordBound && v <= kPointCoordBound; };   // false for NaN
        return ok(a_x) && ok(a_y) && ok(a_z);
    }

    // kDataLoaded: the exact-version gate, [CombatApproach] bCombatApproach, the self-check
    // on every vtable it writes, then the seats (all write_vfunc, chaining). All or nothing.
    void Install();
    bool Installed();
    const char* NotInstalledReason();

    // Game thread, Arbiter::OncePerFrame: resolves each claim's target, decides what the
    // seats apply, ends a claim that is over (Harbinger releases it), logs the per-actor line.
    void Poll();

    // Game thread, ~30 s: the RULE C counters, zeros included, while any claim exists.
    void Heartbeat();

    // SKSE kSaveGame (main thread, before the game writes the save): put the engine's own
    // area geometry back into every area the seats are carrying a bound in, so nothing of a
    // claim is written into the .ess. The next area update re-applies it.
    void RestoreBeforeSave();

    // kPreLoadGame / revert / new game: drop every entry (no engine write; the world is replaced).
    void ResetAll(const char* why);

    // APMF_API_v19::GetCombatApproachState. Any thread.
    std::uint32_t GetState(RE::FormID actor, APMF_API::APMF_CombatApproachInfo* out);

    // ---- HARBINGER-INTERNAL BOUND (2026-10-12) -------------------------------------------------
    // The same "within R of X" the seats carry for a ch.24 claim, set by Harbinger itself for a
    // mechanism that IS a move-to: a held engagement driving to a bleeding-out target
    // (channels/CombatEntry.cpp) and ch.23's leash return (core/ActionGate.cpp). Not a client
    // claim and not arbitrated as one: the seats carry it only while the actor has NO live ch.24
    // claim (the client's declared area always wins), and Harbinger 1b ranks `owner` (the claim the
    // bound implements) against the area's source exactly as for a claim. One per actor; a second
    // Set replaces it. `space` = SpaceOfRef(the reference X was read from). GAME THREAD.
    // Returns false (nothing set) when the seats are not installed or the input is unusable.
    bool SetInternalBound(RE::FormID actor, const RE::NiPoint3& x, const void* space, float radius,
                          APMF_API::Handle owner, const char* who);
    // Drop it; the engine's own area answers again from its next update (put back + re-activated
    // like a finished claim's). GAME THREAD.
    void ClearInternalBound(RE::FormID actor);
    struct InternalInfo {
        std::uint32_t applied      = 0;      // times the area carried it
        std::uint32_t stood        = 0;      // times 1b let the area's source stand
        std::uint64_t msSinceApply = ~0ull;  // WORLD ms since the area last carried it (~0 = never)
        bool          clientWins   = false;  // a live ch.24 claim is carried instead
    };
    bool GetInternalInfo(RE::FormID actor, InternalInfo& out);   // GAME THREAD; false = none set
    // ---- strict movement orders (ABI v48, core/MoveOrder.cpp) ----
    // The world-tick clock (ms of unpaused game time; advanced by Poll). Any thread.
    std::uint64_t WorldMs();
    // Does `ctl`'s current combat area carry exactly this target? The actor's OWN combat thread only.
    enum class Carry : std::uint8_t {
        kCarried,    // the standard area is current, active, enabled, and its centre and radius are bit-equal
        kOutranked,  // a higher-priority area (not the standard one) is current
        kNot,
    };
    Carry CarryOf(RE::CombatController* a_ctl, const float* a_pos, float a_radius);
    // H-M1 P-B (core/MoveOrder.cpp M3). `a_area`'s active byte (+0x2C), or -1 when it is not a standard combat area (then
    // nothing past the vtable is read). The actor's own combat thread.
    int ActiveByte(const void* a_area);
    // Put back the active byte the engine's failed Return To Combat Area path cleared, ONLY when `a_area` is the standard
    // area ch.24 carries for `a_fid` now (S1's record, bit-equal geometry, not a finished claim's). Shared g_areaMx. The
    // actor's own combat thread (the only thread that writes his area). True = written.
    bool RepairActive(void* a_area, RE::FormID a_fid);
    // What `a_ctl`'s areas are right now, for the reason of an uncarried pick (movelogic::WhyNot). Reads only. The actor's OWN
    // combat thread (never Poll: a queued StopCombat may free the controller, INVARIANTS #4a).
    movelogic::AreaFacts FactsOf(RE::CombatController* a_ctl);
    // THE TAIL (movelogic::TailTable, plan-orders-never-start F-A): a return leaf that set out towards a bound of ch.24's stays
    // ch.24's until it ends, also after the claim. AnyTail: one relaxed load. TailEnded: his leaf ended with path `a_status`
    // (core/MoveOrder.cpp M3, after the engine's own update); true = this update had switched his standard area off and it was
    // switched on again. TailActed: his leaf's act(). Both on the actor's OWN combat thread.
    bool AnyTail();
    bool TailEnded(RE::CombatController* a_ctl, void* a_area, RE::FormID a_fid, std::int32_t a_status, int a_wasActive);
    void TailActed(RE::CombatController* a_ctl, RE::FormID a_fid);
    // The actor's own combat thread: make the engine's next area update due now (one period write, see the .cpp). False =
    // nothing written (not the standard area, switched off, or already that short).
    bool HurryArea(RE::CombatController* a_ctl);
    // H-M1 P-C. Carry the live strict claim's bound on `a_ctl`'s current standard area NOW (S1's steps without the engine
    // update: 1b ranking, then the same write and record S1 makes, keeping an existing record's vanilla geometry). The
    // actor's OWN combat thread (inside the movement pick). True = the area carries the entry's bound; the caller re-tests
    // it against the order's slot (CarryOf). Shared g_entryMx, then unique g_areaMx (S1's order).
    bool CarryNow(RE::CombatController* a_ctl, RE::Actor* a_actor);
    // H-M1 P-C. GAME THREAD (SetMoveOrder): the strict claim `a_h` carries this validated order (radii already defaulted)
    // under the new order sequence `a_gen` from its next sweep. False = not a strict claim that is still live. kMove_Free
    // does not read `a_pos`: it keeps the last order's point (the claim's own when none was set; movelogic::NextOrderAt).
    bool StoreOrder(APMF_API::Handle a_h, std::uint32_t a_mode, std::uint32_t a_flags, float a_leashR, float a_arriveR,
                    const float* a_pos, std::uint32_t a_gen);
    // The live claim `h` (from its first sweep on): its flags and R. Any thread (shared lock).
    bool FindClaim(APMF_API::Handle a_h, std::uint32_t& a_flags, float& a_radius);
    // Why a kApproach_Strict declaration cannot be served now, or nullptr. Any thread. (`a_code`: a ServeRefusal)
    const char* StrictRefusal(RE::FormID a_actor, std::uint32_t a_flags, float a_radius, std::uint32_t& a_code);

    // The engine's own "space" of a reference (AE 0x2EA5E0 GetWorldLocation's rule): an interior cell,
    // else the worldspace (or the cell). nullptr = no parent cell. Any thread (reads pointers only).
    const void* SpaceOfRef(const RE::TESObjectREFR* ref);

}
