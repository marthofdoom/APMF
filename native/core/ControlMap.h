#pragma once
#include "APMF_API.h"
#include "core/Channel.h"

// ============================================================================
// APMF core -- the MULTI-NPC CONTROL MAP. The scalable heart of Phase 1: any
// number of NPCs controlled independently and simultaneously (design.md, ROADMAP
// Phase 1). Replaces v0.1.0's single crosshair-captured target.
//
// SHAPE. A hash map keyed by NPC FormID -> that NPC's control state (its engaged
// channels, and per channel the list of client claims). Client Requests engage a
// channel on an NPC; the channel stays engaged until the LAST claim is released.
//
// PERFORMANCE (INVARIANTS #13). The 0xAD hook calls OnActorUpdate for EVERY NPC
// every frame. An UNCONTROLLED NPC pays near-zero: a relaxed atomic<size_t> check
// (m_anyControlled) that skips the shared_ptr traffic entirely, then at most one
// atomic snapshot load + ONE hash lookup that misses -- no allocation, no iteration
// over all NPCs. Only a controlled NPC runs its channels' per-tick work (and most
// channels no-op there).
//
// THREADING -- RCU SNAPSHOT (INVARIANTS #12/#13). Field evidence ([threadcheck],
// 2026-09-02) proved the 0xAD hook does NOT run on one serial thread: a Character
// seat fired on a different worker thread than the PlayerCharacter/Drain seat. The
// WRITER side stays single-threaded (Drain on the PlayerCharacter seat, and the
// SKSE revert/kPreLoadGame callbacks -- all confirmed the same MAIN thread; only the
// per-NPC Character seats are parallelized across workers). The READER side
// (OnActorUpdate) is NOT single-threaded. So instead of one mutable map read
// unlocked, the map is published as an immutable snapshot:
//   * API calls only ENQUEUE a small POD op under a brief queue lock (m_queue/m_qmx)
//     -- unchanged, any thread, never touch the map.
//   * The WRITER (Drain/ReleaseAll/Clear -- all on the single writer thread) builds
//     a private COPY of the last-published map (m_current), applies ops/the unload
//     sweep/a wipe against that copy, and -- ONLY if something actually changed --
//     atomically PUBLISHES it (Publish(): m_published.store(newSnapshot, release)).
//     A no-op Drain frame allocates nothing.
//   * READERS (OnActorUpdate, any thread) atomically LOAD a local shared_ptr copy of
//     m_published (acquire) and read that frozen generation lock-free: no torn
//     reads, no UAF even if the writer publishes a newer generation mid-call (the
//     reader's local shared_ptr keeps its own generation alive via refcount).
//   * Every NpcCtl field is read-only to readers once published, with TWO sanctioned
//     exceptions -- NpcCtl::obsTick is a `mutable std::atomic<uint64_t>` (relaxed) so
//     OnActorUpdate's per-tick counter can still fetch_add through the const
//     snapshot, and NpcCtl::obsLastPkg (same discipline) holds the package id of the
//     previous [obs] sample so the line can say whether it CHANGED. No other field may ever be reader-mutated; a future channel's Tick()
//     must not write anything else in NpcCtl/ChannelCtl/Claim.
//   * m_index and m_queue are UNCHANGED: m_index has no reader (Drain-thread-only,
//     never consulted by OnActorUpdate) so it needs no snapshot wrapper; m_queue
//     stays m_qmx-guarded exactly as before.
// Handles are allocated with an atomic counter so Request() can return synchronously
// before the op is drained; ops are FIFO so a Release enqueued right after its
// Request is applied after it.
// ============================================================================

namespace apmf {

    using Handle = APMF_API::Handle;
    using Intent = APMF_API::Intent;

    // ABI v35 (CanServe, the claim dry run). Handed to the enqueue paths below (EnqueueRequest, EnqueueCast,
    // core/Place Enqueue, core/PositionCast Enqueue) it turns each of them into a CHECK: every refusal site
    // records its code and reason here instead of logging, and the function returns before it allocates a
    // handle, queues, posts, attributes or uses a once-per-session log. With nullptr (every real call) the
    // functions behave exactly as before. ONE code path for the real call and the dry run, so they cannot
    // drift. Caller-owned, on the caller's stack, any thread.
    struct ServeCheck {
        std::uint32_t refusal = 0;         // APMF_API::ServeRefusal (0 = none: every check passed)
        const char*   why     = nullptr;   // a static string or a module's load-time reason, never freed
        std::uint32_t pending = 0;         // APMF_API::ServePending bits (set only when nothing refused)
        void Refuse(std::uint32_t a_refusal, const char* a_why) {
            refusal = a_refusal;
            why     = a_why;
        }
    };

    // ch.8b -- everything the five ENGINE SEATS (core/CastSeats.cpp, core/EquipGate.cpp)
    // need out of a winning kIntent_Cast claim, copied OUT BY VALUE in ONE lock-free RCU
    // read. Internal C++ only (NOT part of the C-ABI) -- free to change shape.
    //
    // Why BY VALUE: a seat runs on the COMBAT thread and must not hold, alias or re-read
    // snapshot-owned storage after its single read returns (INVARIANTS #12).
    // Why the HANDLE and not just the FormID: seat 0x0A must hand the engine a native
    // ActorHandle, and seat 0x07 must resolve the target's live health -- both on the
    // combat thread, where a `TESForm::LookupByID` would take the engine's own forms-map
    // lock. The handle is resolved ONCE on the writer thread (`ApplyRequest`, where form
    // lookups are already legal) and stored, so a seat pays only a handle-table read.
    struct CastSeatClaim {
        RE::FormID      spell      = 0;   // param.form -- the spell the claim names
        RE::FormID      proxy      = 0;   // castProxy -- its delivery-flip substitute (0 if none)
        RE::FormID      target     = 0;   // castTarget FormID. A RequestCast self claim (client target 0)
                                          //   stores the CLAIMANT's own FormID here (APMF-B39); 0 only on a
                                          //   deny-only claim or a degenerate RequestEx(kIntent_Cast) claim
        RE::ActorHandle targetHandle{};   // resolved once on the writer thread; invalid if unresolved
        std::uint32_t   flags      = 0;   // APMF_API::kCastFlag_* (hand hint, concentration, stop-pct)
        std::uint64_t   expiresMs  = 0;   // monotonic-ms hard cap; 0 == none (never for a real cast claim)
        APMF_API::Handle handle    = APMF_API::kInvalidHandle;   // the claim's handle; set only by TryGetCastSeatClaimForForm
        // ABI v50 (H-C1): this claim drives a CARRIER copy (Claim::castCarrier): `proxy` is a carrier-kind pool form
        // that seat 0 keys on the Script row. The seats read THIS, never the raw kCastFlag_CarrierRow bit: a claim
        // whose bit did nothing (placement, heal shaped, own proxy) is false here. Internal, not ABI.
        bool             carrier   = false;
    };

    // feat/per-hand-cast-claims (2026-09-06): which hand a T2 gate has resolved
    // ITS OWN deliberation to be about, from an engine-native source (never
    // invented) -- mirrors apmf::allowance::Hand exactly (kept as a SEPARATE type
    // here rather than an include-dependency on core/Allowance.h; callers convert
    // with a one-line switch). kUnknown means "degrade to the actor-wide floor,
    // regardless of hand" -- the existing TryGetCastClaim/TryGetCastSeatClaim
    // overloads below (unchanged) ARE that floor; the *ForHand overloads forward
    // to them exactly when `hand == kUnknown`.
    enum class CastHand { kUnknown, kLeft, kRight };

    // ch.17 EquipAuthority (ABI v7): the COPY-OUT view of an actor's winning
    // kIntent_EquipAuthority claim, read by the engine-equip seat
    // (core/EquipSink.cpp) on whatever engine thread performs an equip. BY VALUE,
    // like CastSeatClaim and for the same reason (INVARIANTS #12): the seat must
    // never hold, alias or re-read snapshot-owned storage after its single read
    // returns. Bounded (kMaxEquipSet entries) so the copy is a fixed, small POD (forms + slots + flags + the v9 scope).
    // `count == 0` means "claimed, but no worn set declared (or cleared)" -- the
    // seat passes every equip through in that state (declare->enforce: never
    // enforce a set the client did not give). Internal C++ only, not the C-ABI.
    struct EquipSetView {
        RE::FormID    forms[APMF_API::kMaxEquipSet]{};
        std::uint32_t count = 0;
        std::uint32_t flags = 0;   // the winning claim's param.ival (APMF_API::EquipAuthFlags)
        // ABI v8: the hand per entry (APMF_API::EquipSlot values, parallel to
        // `forms`; kEquipSlot_Default for a v7 SetEquipSet). Read by the ENFORCE
        // pass only (channels/EquipAuthority.cpp); the seat's in-set test stays a
        // FormID compare. Appended at the END.
        std::uint8_t  slots[APMF_API::kMaxEquipSet]{};
        // ABI v9: the winning claim's SCOPE (APMF_API::EquipCategory masks), copied
        // out in the SAME snapshot read as forms/count/slots so the seat can never
        // pair a set from one generation with a scope from another. Defaults are
        // the v8 whole-facet behaviour (All owned, nothing denied). Appended at
        // the END.
        std::uint32_t owned  = APMF_API::kEquipCat_All;
        std::uint32_t denied = 0;
        // D2 (2026-10-12): the winning claim's handle, from the SAME snapshot read, so the sink
        // ranks a deny with that claim's client priority (facetattr::Decide). Appended at the END.
        Handle        handle = APMF_API::kInvalidHandle;
        // ABI v25: the instance per entry (an ExtraUniqueID uniqueID; 0 = none, base-form match),
        // parallel to `forms`, from the SAME snapshot read. Read by the seat's in-set test
        // (equipsink::DeclaredSetVerdict with an instance), the 0x0F seat and the enforce pass.
        // Appended at the END.
        std::uint16_t uids[APMF_API::kMaxEquipSet]{};
        // ABI v33: the winning claim's PER-ITEM DENY list (base FormIDs, SetEquipDenyItems), from the
        // SAME snapshot read. equipsink::DeclaredSetVerdict reads a listed item as `blacked`, exactly
        // like an item in a denied category. Appended at the END.
        RE::FormID    denyForms[APMF_API::kMaxEquipDeny]{};
        std::uint32_t denyCount = 0;
    };

    class ControlMap {
    public:
        static ControlMap& Get();

        // ---- Client/API side: THREAD-SAFE (any thread). Enqueue only. ----
        // Allocate + return a handle synchronously; the claim is applied at the next
        // game-thread Drain. Returns kInvalidHandle if no channel serves `intent`.
        // `param` (may be null) is COPIED synchronously into the queued op — APMF
        // never retains the client's pointer; null == a zero param (channel default).
        // ABI v35: `dry` non-null = CHECK ONLY (ServeCheck above): nothing is filed, kInvalidHandle returned.
        Handle EnqueueRequest(RE::FormID actor, Intent intent, float basis,
                              const APMF_API::APMF_Param* param, ServeCheck* dry = nullptr);
        void   EnqueueRelease(Handle handle);
        // Re-point an existing claim's param in place (same handle). `param` copied
        // synchronously; null == no-op. Applied at the next Drain. See APMF_API_v3.
        void   EnqueueRepoint(Handle handle, const APMF_API::APMF_Param* param);
        // Attach a bounded allow-set of spell FormIDs to an existing claim (same
        // handle), clamped to APMF_API::kMaxSpellAllowList and copied synchronously.
        // `forms` may be null (== count 0, clears the allow-set). Applied at the
        // next Drain: no-op on an unknown handle or a claim not on the
        // kIntent_SelectSpell channel. See APMF_API_v4 / SetSpellAllowList.
        void   EnqueueSetSpellAllowList(Handle handle, const RE::FormID* forms, std::uint32_t count);
        // ABI v7 (ch.17, kIntent_EquipAuthority): DECLARE the worn set for an
        // existing claim (same handle), clamped to APMF_API::kMaxEquipSet and copied
        // synchronously. `forms` may be null (== count 0, CLEARS the declaration).
        // Applied at the next Drain: no-op on an unknown handle or a claim not on
        // the kIntent_EquipAuthority channel. See APMF_API_v7 / SetEquipSet.
        // Implemented as EnqueueSetEquipSetEx with every slot = kEquipSlot_Default.
        void   EnqueueSetEquipSet(Handle handle, const RE::FormID* forms, std::uint32_t count);
        // ABI v8: the same declaration with a HAND per item (APMF_EquipEntry: form +
        // an APMF_API::EquipSlot). Same clamp, same synchronous copy, same clear on
        // null/0. A slot value outside EquipSlot is stored as kEquipSlot_Default
        // and logged once per handle at Apply. See APMF_API_v8 / SetEquipSetEx.
        void   EnqueueSetEquipSetEx(Handle handle, const APMF_API::APMF_EquipEntry* entries, std::uint32_t count);
        // ABI v9: SCOPE the authority of an existing claim (same handle) to the
        // owned/denied category masks in `scope`, copied synchronously; nullptr
        // == reset to {kEquipCat_All, 0}. Bits outside kEquipCat_All are masked
        // off at Apply and logged once per handle. Applied at the next Drain:
        // no-op on an unknown handle or a claim not on the kIntent_EquipAuthority
        // channel. See APMF_API_v9 / SetEquipScope.
        void   EnqueueSetEquipScope(Handle handle, const APMF_API::APMF_EquipScope* scope);
        // ABI v33: the PER-ITEM DENY list of an existing claim (same handle), copied synchronously and
        // clamped to kMaxEquipDeny at enqueue (the client's unclamped count rides along for the
        // once-per-handle overflow log). nullptr or count 0 CLEARS it. Applied at the next Drain: no-op on
        // an unknown handle or a claim not on kIntent_EquipAuthority. See APMF_API_v33 / SetEquipDenyItems.
        void   EnqueueSetEquipDenyItems(Handle handle, const RE::FormID* forms, std::uint32_t count);

        // ABI v5 (ch.8b, kIntent_Cast): claim the cast-EXECUTION facet for a bounded
        // TTL window. `req` (may be null) is COPIED synchronously; APMF never retains
        // the client pointer. Allocates + returns a handle synchronously (like
        // EnqueueRequest); the claim is applied at the next Drain, where a
        // kCastFlag_FromPackage request extracts spell+target on the WRITER thread
        // (form lookups legal there) and REFUSES -- dropping the op, never running the
        // package -- if the package carries no readable spell input. Returns
        // kInvalidHandle only if no channel serves kIntent_Cast.
        // ABI v35: `dry` non-null = CHECK ONLY (ServeCheck above), as EnqueueRequest.
        Handle EnqueueCast(RE::FormID actor, float basis, const APMF_API::APMF_CastRequest* req,
                           ServeCheck* dry = nullptr);

        // ---- Hot path: ANY thread (RCU reader -- field-proven the 0xAD Character
        // seat is not single-threaded; see the header comment above). ----
        // One snapshot load + one lookup; ticks the engaged channels of a controlled NPC.
        void OnActorUpdate(RE::Actor* actor);

        // ---- Allowance-template read: ANY thread (RCU reader). See
        // Docs/ALLOWANCE-TEMPLATE.md §3/§5 -- the T2 hooks (core/Allowance.h's
        // InstallOnVtables/Allowed) call this from combat-thread thunks. Look up
        // whether `actor` has a winning claim on `intent`'s channel; if so, copy
        // its APMF_Param out and return true. Same RCU discipline as
        // OnActorUpdate: relaxed pre-gate, one acquire-load, one hash lookup on a
        // frozen snapshot generation. Read-only -- does NOT touch obsTick (a
        // separate reader path from OnActorUpdate), never blocks, no
        // follower-list touch, no mutation of anything.
        bool TryGetOwningClaim(RE::FormID actor, Intent intent,
                               APMF_API::APMF_Param& outParam) const;
        // Overload that also hands back the winning claim's allow-set (ch.8's
        // SetSpellAllowList addition, APMF_API_v4). `outAllowSet` (may be null to
        // skip it) must have room for at least APMF_API::kMaxSpellAllowList
        // RE::FormIDs; `outAllowCount` receives how many were copied (0 if the
        // winning claim has no allow-set). The allow-set is copied OUT BY VALUE
        // (bounded, <=32 uint32_t -- cheap) rather than handed back as a
        // pointer/span into the snapshot's internal Claim storage, so the result
        // has no RCU-lifetime coupling to this call's local snapshot generation
        // once TryGetOwningClaim returns -- the same "copy out, don't alias"
        // discipline `outParam` already uses for the primary param, just applied
        // to the allow-set too. Internal C++ only -- NOT part of the C-ABI, free
        // to change shape.
        bool TryGetOwningClaim(RE::FormID actor, Intent intent, APMF_API::APMF_Param& outParam,
                               RE::FormID* outAllowSet, std::uint32_t& outAllowCount) const;

        // ch.19 (kIntent_Travel): the winning claim's param AND its BASIS.
        //
        // WHY THIS EXISTS, since no other reader needed it. ch.19 moves an actor by
        // filing ONE internal ch.9 package offer -- the IMPLEMENTATION of travel, not
        // a second client intent. That offer must arbitrate against OTHER clients'
        // ch.9 claims at the SAME weight the travel client asked for: filed at an
        // invented basis it would either steal the package facet from a client that
        // outbid us, or lose it to one we outbid. The basis is not reachable any
        // other way: it is a private `Claim` member, `Channel::Engage` is not handed
        // it, and the two `TryGetOwningClaim` overloads above deliberately expose
        // only the param.
        //
        // Same RCU reader discipline as `TryGetOwningClaim` -- relaxed pre-gate, one
        // acquire-load of a LOCAL frozen snapshot, one hash lookup, copy out by
        // value, mutate nothing. Any thread by construction; channels/Travel.cpp
        // calls it from the confirmed-main seat.
        //
        // Internal C++ ONLY -- not part of the C-ABI, free to change shape.
        // ABI v12: `outHandle` (optional) receives the winning claim's handle, so ch.19
        // can report WHICH claim a leg belongs to (APMF_TravelLegInfo::ownerHandle).
        bool TryGetOwningClaimBasis(RE::FormID actor, Intent intent,
                                    APMF_API::APMF_Param& outParam, float& outBasis,
                                    Handle* outHandle = nullptr) const;

        // ch.8b (kIntent_Cast): hand back the winning cast claim's spell (param.form)
        // AND its runtime FF-form proxy (castProxy) -- the two FormIDs the cast gates
        // (CastGate/EquipGate via Allowance::AllowedCast) allow while the claim
        // stands. Same RCU reader discipline as TryGetOwningClaim (any thread; relaxed
        // pre-gate, one acquire-load, one hash lookup on a frozen snapshot). Returns
        // false (and leaves outputs 0) when the actor has no winning kIntent_Cast
        // claim -- where "winning" means the best of the LIVE claims: one whose TTL has
        // elapsed is not a candidate at all (F5-3), so it can neither answer for the
        // channel nor mask a live lower-basis claim while it waits for the Drain sweep. castProxy is not expressible through APMF_Param, hence this dedicated
        // read. `outFlags` (optional, default nullptr -- existing callers unaffected)
        // additionally hands back the claim's raw CastFlags (APMF_API::kCastFlag_*),
        // e.g. kCastFlag_LeftHand -- the per-hand deny (2026-09-0x, INVARIANTS #18)
        // reads this to scope the narrowing to the claimed hand only. Internal C++
        // only -- not part of the C-ABI.
        bool TryGetCastClaim(RE::FormID actor, RE::FormID& outSpell, RE::FormID& outProxy,
                             std::uint32_t* outFlags = nullptr) const;

        // feat/per-hand-cast-claims: HAND-SCOPED variant. Two concurrent kIntent_Cast
        // claims can now coexist on one actor (one per hand, or a single
        // kCastFlag_DualCast claim occupying both) -- this answers "which claim
        // occupies THIS hand", never "the actor-wide best-basis claim regardless of
        // hand" (that would let the OTHER hand's claim mask this hand's own, the
        // exact self-deny-across-hands bug class this pass exists to close). A
        // kCastFlag_DualCast claim occupies BOTH hands (matches either query). ANY
        // thread, same RCU discipline as the 3-arg overload above. `hand ==
        // kUnknown` forwards VERBATIM to the 3-arg overload (the pre-existing
        // actor-wide floor for a caller that cannot resolve a hand) -- byte-identical
        // behavior for every existing caller of that shape.
        bool TryGetCastClaimForHand(RE::FormID actor, CastHand hand, RE::FormID& outSpell,
                                    RE::FormID& outProxy, std::uint32_t* outFlags = nullptr) const;

        // ch.8b -- the FULL winning cast claim for the five engine seats, in ONE
        // lock-free RCU read (see CastSeatClaim above for why by value / why the
        // handle). Same reader discipline as TryGetCastClaim: any thread, relaxed
        // pre-gate, one acquire-load of a frozen snapshot generation, one hash lookup;
        // read-only, no allocation, no mutex, no follower-list touch. Returns false
        // (and leaves `out` default-constructed) when the actor has no winning
        // kIntent_Cast claim -- which is exactly how a seat learns "released, chain to
        // the engine". Internal C++ only -- not part of the C-ABI.
        bool TryGetCastSeatClaim(RE::FormID actor, CastSeatClaim& out) const;

        // ABI v11 (review F2): would a DRIVING cast request at `basis`, arriving now, be
        // outranked on this actor's cast facet? True when a LIVE kIntent_Cast claim (any
        // hand, a kCastFlag_DenyHandOnly floor included) has a higher basis, or an EQUAL
        // basis and drives something (earliest keeps a tie; a deny-only claim loses a tie
        // to a driving one -- the same order as BetterClaim). Fills the winning blocker's
        // handle/basis/flags. ANY thread: one RCU snapshot read, like TryGetCastClaim. It
        // sees PUBLISHED claims only; a claim still in the request queue is not seen.
        bool CastFacetOutranks(RE::FormID actor, float basis, Handle& outHandle, float& outBasis,
                               std::uint32_t& outFlags) const;

        // feat/per-hand-cast-claims: HAND-SCOPED sibling of TryGetCastSeatClaim,
        // same rationale as TryGetCastClaimForHand above -- used by core/EquipGate.cpp
        // (the ONE seat/gate site that both (a) needs the full CastSeatClaim shape,
        // e.g. target/expiry, AND (b) already resolves a native hand). `hand ==
        // kUnknown` forwards to the unscoped overload above.
        bool TryGetCastSeatClaimForHand(RE::FormID actor, CastHand hand, CastSeatClaim& out) const;

        // feat/per-hand-cast-claims: FORM-SCOPED sibling. core/CastSeats.cpp's four
        // caster-vtable seats and core/CastClassify.cpp's SEAT 0 never resolve a
        // hand at all (no native hand signal reaches a `CombatMagicCaster*` /
        // `CombatMagicItemData*`) -- they instead already know the CANDIDATE FORM
        // they are deliberating about (`this->magicItem`, or the effect's own
        // spell). With two claims potentially live at once (one per hand), "the
        // actor-wide best-basis claim" is the WRONG read for these call sites too:
        // it can hide the live claim whose driven form actually matches, exactly
        // when the OTHER hand's claim happens to have a higher basis (the same bug
        // class TryGetCastClaimForHand/TryGetCastSeatClaimForHand close for the
        // hand-aware callers). This instead searches every LIVE (unexpired) claim
        // on the actor's cast channel for the one whose DRIVEN form (proxy, else
        // spell) equals `form`, independent of basis -- the two concurrent claims
        // never compete for the SAME magic-item instance, so there is nothing to
        // arbitrate here at all. Same RCU discipline (any thread, one acquire-load,
        // one hash lookup). Returns false when no live claim's driven form matches.
        bool TryGetCastSeatClaimForForm(RE::FormID actor, RE::FormID form, CastSeatClaim& out) const;

        // Bound-bow plan 1.3 / 2.3 (2026-12-15): COPY-OUT of every LIVE (unexpired) DRIVING claim on the actor's
        // cast channel (a kCastFlag_DenyHandOnly floor and a claim naming no form are skipped), with its handle,
        // in the shape TryGetCastSeatClaimForForm fills. Up to `max` written to `out`; returns the count written.
        // Same RCU discipline (any thread, one acquire-load, one hash lookup, no allocation, no mutex). The
        // product admission (core/EquipGate.cpp ProductAdmission) and the charge guard (core/CastSeats.cpp
        // ChargeGuardHolds) read it, and call nothing that looks a form up until it has returned.
        std::size_t LiveCastClaims(RE::FormID actor, CastSeatClaim* out, std::size_t max) const;

        // ABI v6 (APMF_API_v6::GetCastProxy/IsClaimLive) -- closes the MFO<->APMF
        // observability blind spot diagnosed 2026-09-06: a client only has the
        // Handle RequestCast returned, not the actor FormID at every later call
        // site, so both of these key by HANDLE ALONE and scan the (small,
        // INVARIANTS #13) controlled set rather than doing a single hash lookup.
        // Observability use only -- never the hot per-tick path. Same RCU reader
        // discipline as ClaimedActors: any thread, relaxed pre-gate, one
        // acquire-load of a frozen snapshot generation. A claim whose TTL has
        // elapsed but not yet been swept by the writer's TTL pass (Drain) is
        // treated as ALREADY GONE here, same as TryGetCastSeatClaimForForm's
        // expiresMs check -- never hand back a proxy/liveness answer for a claim
        // the writer is about to release.
        //
        // GetCastProxy: the delivery-flip proxy FormID APMF minted for the claim
        // behind `handle` (any channel -- castProxy is 0 by construction for every
        // non-cast claim, so this degrades harmlessly). Returns 0 if `handle` is
        // unknown/stale/expired/released.
        RE::FormID GetCastProxy(Handle handle) const;

        // IsClaimLive: true while `handle`'s claim is still held (found in the
        // published snapshot and not past its TTL). False for an
        // unknown/stale/expired/released handle.
        bool IsClaimLive(Handle handle) const;

        // ABI v28 (kIntent_Place, core/Place.cpp): a fresh handle from the SAME counter every claim uses, for a
        // one-shot that never becomes a claim (the kCastFlag_AtPosition shape), so its handle can never collide
        // with a claim's: IsClaimLive is false for it and Release / Repoint on it find nothing. Any thread.
        Handle NextHandle() noexcept { return m_nextHandle.fetch_add(1, std::memory_order_relaxed); }

        // ---- Observability/probe use only (Docs/SPEC-PACKAGE-HOLD.md §4): live
        // Actor* for every actor CURRENTLY claimed on `intent`'s channel (unloaded
        // NPCs filtered via the same npc.handle.get() liveness check OnActorUpdate/
        // TryGetOwningClaim already use). Same RCU reader discipline (any thread) --
        // relaxed pre-gate, one acquire-load of a frozen snapshot generation. The
        // controlled set is small (INVARIANTS #13) so this returns a fresh vector
        // rather than an iterator; meant for a ~250ms-cadence diagnostic poll, not a
        // hot per-frame path. ----
        std::vector<RE::Actor*> ClaimedActors(Intent intent) const;

        // ABI v18 OWN LINE OF SIGHT, main-thread keep-warm (core/Sightline.cpp Pump,
        // fix/apmf-los-false-occlusion): every (actor, target) pair a LIVE (unexpired) cast
        // claim asks Harbinger's own ray to judge -- the exact predicate of CastSeats'
        // OwnLosApplies (kCastFlag_OwnLineOfSight, not kCastFlag_DenyHandOnly, a target that
        // is not the actor). The STANDING CLAIM is what asks for the pair, so its verdict is
        // measured from the claim's publish on, not only while the engine happens to poll
        // seat 0x06 (whose gaps run past kLosInterestMs). Same RCU reader discipline as
        // ClaimedActors; appends to `out` (the caller clears it).
        void OwnLosCastPairs(std::vector<std::pair<RE::FormID, RE::FormID>>& out) const;
        // The same for ch.20 (kIntent_TargetPin): every live pin claim with
        // kTargetPin_OwnLineOfSight in param.ival, (actor, param.form) when the target is not
        // the actor -- the pairs channels/TargetPin.cpp's selector seat reads.
        void OwnLosPinPairs(std::vector<std::pair<RE::FormID, RE::FormID>>& out) const;

        // ch.25 (kIntent_CastGuard, ABI v21). DEFINED IN core/CastGuard.cpp (ControlMap.cpp is at its
        // size cap). Same RCU reader discipline as TryGetOwningClaim (any thread, relaxed pre-gate, one
        // acquire-load, copy out); a TTL-elapsed claim is skipped as a CANDIDATE (the cast readers' F5-3
        // rule). TryGetCastGuard: the winning live guard claim's CastGuardFlags (masked to kCastGuard_All)
        // and handle. CastGuardActors: appends (actor, flags) of every actor's winning live guard claim.
        bool TryGetCastGuard(RE::FormID actor, std::uint32_t& outFlags, Handle& outHandle) const;
        void CastGuardActors(std::vector<std::pair<RE::FormID, std::uint32_t>>& out) const;

        // ---- ch.17 EquipAuthority seat read: ANY thread (RCU reader). The
        // engine-equip sink (core/EquipSink.cpp) calls this from whatever thread
        // the engine performs an equip on. Same discipline as TryGetOwningClaim:
        // relaxed pre-gate, one acquire-load of a LOCAL snapshot copy, one hash
        // lookup on that frozen generation; the winning claim's declared set is
        // copied OUT BY VALUE into `out` (never a pointer into the snapshot).
        // Returns true iff `actor` holds a winning kIntent_EquipAuthority claim
        // (loaded); `out.count` is 0 when that claim has no declaration. False
        // (and `out` untouched) for the player, an unclaimed or unloaded actor,
        // or a channel that is not registered. FormID compares only: no form
        // lookup, no lock, no client state (INVARIANTS #12/#13). ----
        bool TryGetEquipSet(RE::FormID actor, EquipSetView& out) const;

        // ---- Writer thread ONLY (the PlayerCharacter/Drain seat and the SKSE
        // revert/preload callbacks -- all the same MAIN thread). ----
        // Once per frame: apply queued ops, then sweep unloaded controlled NPCs;
        // publishes a new snapshot only if something changed.
        void Drain();
        // Restore + clear every controlled NPC (disengage-all / kPreLoadGame).
        void ReleaseAll(const char* why);

        // Wipe all control state WITHOUT restoring (revert / new game): the actors
        // are being replaced, so a restore is wrong -- the co-saved AV ledger
        // (core/AvLedger) handles the incoming save's overrides on post-load.
        void Clear();

        // Observability: how many NPCs are currently controlled (any thread; relaxed).
        std::size_t ControlledCount() const { return m_anyControlled.load(std::memory_order_relaxed); }

        // [threadcheck retirement] one-time disclosure of whether the RCU snapshot
        // pointer is actually lock-free on this toolchain -- see Hook.cpp. Exposed
        // here so Hook::Install can log it without reaching into ControlMap's guts.
        static bool SnapshotIsLockFree();

    private:
        struct Claim {
            Handle               handle = APMF_API::kInvalidHandle;
            float                basis  = 0.0f;
            APMF_API::APMF_Param param  = {};   // what this claim wants the channel to act on
            // ch.8 SetSpellAllowList (APMF_API_v4): a bounded ADDITIONAL allow-set
            // of spell FormIDs a kIntent_SelectSpell claim's AI may also cast,
            // beyond `param.form`. Fixed-size POD array (no heap, no std::vector) so
            // Claim stays trivially copyable -- required for the RCU snapshot's
            // per-Publish deep-copy (NpcCtl's copy ctor deep-copies `channels`,
            // which deep-copies every ChannelCtl::claims, which deep-copies every
            // Claim by value). altCount == 0 (the default) means "no allow-set" --
            // a claim that never calls SetSpellAllowList reads byte-identically to
            // before this field existed.
            RE::FormID     altForms[APMF_API::kMaxSpellAllowList]{};
            std::uint32_t  altCount = 0;
            // ch.8b cast-execution claim (APMF_API_v5, kIntent_Cast). Appended at the
            // END so the RCU deep-copy stays a trivially-copyable POD copy. All zero
            // for every non-cast claim -- byte-identical to before these existed.
            // expiresMs is the ONLY TTL in the map: 0 = no TTL (all existing intents);
            // nonzero = a bounded cast claim the Drain TTL pass auto-releases at expiry
            // (never a re-assert -- design.md §5a "never a standing hold").
            RE::FormID     castProxy  = 0;   // second allowed FormID for the cast facet
            RE::FormID     castTarget = 0;   // the claimed cast target (LOAD-BEARING since the
                                             //   engine seats: 0x0A hands it to the AI as the
                                             //   magic target, 0x0D as the aim override)
            std::uint32_t  castFlags  = 0;   // kCastFlag_*
            std::uint64_t  expiresMs  = 0;   // 0 = no TTL; nonzero = monotonic-ms deadline
            // The ALREADY-CLAMPED TTL this claim was granted in ApplyRequest (0 for
            // every non-cast claim, exactly like the fields above -- byte-identical
            // to before this existed for them). Stored so ApplyRepoint can RENEW the
            // window with the claim's OWN granted length (`expiresMs = now + ttlMs`)
            // instead of guessing a default. The crash-safety guarantee is unchanged:
            // a client that STOPS repointing still loses the claim ttlMs after its
            // LAST Repoint/RequestCast, so a forgetful or crashed client can never
            // leave a standing cast hold (design.md 5a). What changes is that a
            // client which keeps asking for the window keeps it -- a renewable FLOOR
            // instead of a hard expiry that kills LIVE state mid-cast (CLAUDE.md
            // principle 9: a floor is safe, an expiry is not).
            std::uint32_t  ttlMs      = 0;   // 0 = none granted; else the clamped grant length
            // castTarget resolved to a native ActorHandle ONCE on the writer thread
            // (ApplyRequest), so a COMBAT-THREAD seat never has to run a form lookup
            // (which would take the engine's forms-map lock). RE::ActorHandle is a
            // BSPointerHandle -- a plain u32 with `= default` copy/dtor -- so Claim
            // stays trivially copyable and the RCU deep-copy is unchanged in cost.
            RE::ActorHandle castTargetHandle{};
            // The form the CLIENT actually named for this claim, when that differs
            // from `param.form` -- i.e. ONLY on a kCastFlag_FromPackage cast claim,
            // where ApplyRequest stores the spell it EXTRACTED from the package and
            // the client never learns that FormID. 0 everywhere else (every other
            // claim's stored form IS the form the client named), so this reads
            // byte-identically to before it existed for them.
            //
            // WHY IT IS STORED (F5-2, raised 2026-09-07, fixed 2026-09-08). Repoint is
            // the invited HEARTBEAT
            // for a cast window (APMF_API.h, Repoint), and a client heartbeats with
            // the param it requested with -- for a FromPackage claim that is the
            // PACKAGE. ApplyRepoint compares the incoming form against the claim's
            // stored form to refuse a spell SWAP, so every such heartbeat compared
            // package-vs-extracted-spell and was refused as a spell change: a loud
            // false alarm on a call that changed nothing (and, being a warning about
            // a working client, exactly the kind of noise that hides a real one).
            // Remembering what the client named lets that heartbeat be recognised
            // for what it is, while a genuine swap -- a DIFFERENT package, or a bare
            // spell -- is still refused and still logged.
            RE::FormID     castSrcForm = 0;
            // ch.17 EquipAuthority (APMF_API_v7, kIntent_EquipAuthority): the worn
            // set the client DECLARED with SetEquipSet. Fixed-size POD array, same
            // shape and same reason as altForms above (Claim must stay trivially
            // copyable for the RCU deep-copy). equipCount == 0 (the default) means
            // "no declaration" -- the equip seat passes everything through for
            // the actor, and every non-equip-authority claim reads byte-identically
            // to before these fields existed. Appended at the END.
            RE::FormID     equipForms[APMF_API::kMaxEquipSet]{};
            std::uint32_t  equipCount = 0;
            // The UNCLAMPED count of the last declaration that overflowed
            // kMaxEquipSet (0 == never). Exists so the truncation is logged ONCE
            // per handle per distinct overflow, not on every re-declaration
            // (Fable tier-3 on d1aa66b, SEV-4 #6): a silently clamped set denies
            // items 33+ with nothing in the log saying why.
            std::uint32_t  equipRequested = 0;
            // ABI v8: the hand per declared item (APMF_API::EquipSlot), parallel to
            // equipForms; all kEquipSlot_Default for a v7 SetEquipSet. Appended at
            // the END, POD, same RCU deep-copy discipline as equipForms.
            std::uint8_t   equipSlots[APMF_API::kMaxEquipSet]{};
            // Once-per-handle guard for the out-of-range-slot log (mirrors
            // equipRequested's shape): the count of out-of-range slots in the last
            // declaration that had any (0 == none), so an identical re-send does
            // not re-log.
            std::uint32_t  equipBadSlots = 0;
            // ABI v9: the claim's SCOPE (APMF_API::EquipCategory masks). Defaults
            // are v8's whole facet: everything owned, nothing denied. Stored
            // whether or not the claim owns the channel (same non-owning semantics
            // as the declaration). POD, appended at the END.
            std::uint32_t  equipOwned  = APMF_API::kEquipCat_All;
            std::uint32_t  equipDenied = 0;
            // Once-per-handle guard for the unknown-category-bit log: the OR of
            // the out-of-range bits in the last scope that had any (0 == none), so
            // an identical re-send does not re-log.
            std::uint32_t  equipBadScopeBits = 0;
            // ch.8b: true when `castProxy` came from castproxy::Acquire, i.e. this
            // claim OWNS one ref on that pooled form and must give it back through
            // castproxy::Unref (posted one main-thread hop after its removal
            // publishes) wherever it leaves the map. False for every other claim,
            // including one carrying a client-supplied req.proxy, which APMF never
            // taught and must never un-teach. POD, appended at the END.
            bool           castProxyRef = false;
            // ABI v25 (ch.17): the INSTANCE per declared item -- the ExtraUniqueID uniqueID the
            // entry names (0 = none: base-form match, the v8 meaning), parallel to equipForms.
            // Validated at Apply. POD, appended at the END, same RCU deep-copy discipline.
            std::uint16_t  equipUids[APMF_API::kMaxEquipSet]{};
            // Once-per-handle guard for the malformed-instance log (equipBadSlots' shape).
            std::uint32_t  equipBadInst = 0;
            // ABI v33 (ch.17): the PER-ITEM DENY list (SetEquipDenyItems), base FormIDs. Stored whether
            // or not the claim owns the channel, like the scope. POD, appended at the END, same RCU
            // deep-copy discipline as equipForms.
            RE::FormID     equipDenyForms[APMF_API::kMaxEquipDeny]{};
            std::uint32_t  equipDenyCount = 0;
            // The UNCLAMPED count of the last deny list that overflowed kMaxEquipDeny (0 == never), for
            // the once-per-handle-per-distinct-overflow log (equipRequested's shape).
            std::uint32_t  equipDenyRequested = 0;
            // ABI v50 (H-C1): true only when ApplyRequest acquired a CARRIER-kind pool copy for this claim
            // (kCastFlag_CarrierRow and none of the "bit does nothing" cases). Copied into CastSeatClaim::carrier.
            // POD, appended at the END.
            bool           castCarrier = false;
        };

        // ---- THE ONE CLAIM COMPARATOR (2026-09-06) ------------------------------
        // Every winner-selection in this class goes through here. There are SEVEN of
        // them -- ApplyRequest's oldBest, ApplyRelease's ownerOf, ApplyRepoint's
        // best, and the four cast reads (TryGetCastClaim, TryGetCastSeatClaim and
        // both *ForHand overloads) -- and they MUST all agree: the channel OWNER (the
        // claim OnOwnerChanged fires for) and the answer the per-hand gates give have
        // to be the SAME claim, or a client is told one thing and denied by another.
        // Before this existed each site open-coded `c.basis > best->basis`, so adding
        // the tie rule below to only some of them would have manufactured exactly
        // that disagreement.
        //
        // WHAT IS *NOT* A WINNER-SELECTION, and therefore correctly does NOT call
        // this (F5-4, spelled out 2026-09-07 -- "SEVEN" above counts selections, and
        // a reader who greps for bare basis compares finds three more that are fine):
        //   * `ControlMap.cpp`'s dual-vs-single collision scan -- it asks "does any
        //     OTHER-shaped claim exist here, and what is the highest basis among
        //     them", a MAX over a filtered set, not "who owns this facet". It already
        //     skips deny-only claims explicitly (they drive nothing, so they cannot
        //     collide), which is the same rule this comparator encodes, applied where
        //     it belongs.
        //   * `ControlMap.cpp`'s proxy-mint precedence check -- same shape: the
        //     highest incumbent basis, used to decide whether to spend a pool slot,
        //     not to pick an owner.
        //   * `TryGetOwningClaim`'s plain strict compare -- deliberate and commented
        //     at its own site: it is never called for kIntent_Cast, and every
        //     non-cast claim has castFlags == 0, so the tie rule cannot change its
        //     answer.
        // All three were traced NON-DIVERGENT against this comparator. If any of them
        // ever starts ANSWERING WHO OWNS A FACET, it must move to BetterClaim.
        //
        // WHAT IT IS NEVER ASKED TO RANK ON THE READER SIDE (F5-3, raised 2026-09-07,
        // fixed 2026-09-08). The four cast READS feed it only the claims that are still
        // LIVE: a claim past its TTL is skipped as a CANDIDATE, not tested after the
        // fact. Testing only the winner let a lapsed high-basis claim speak for the
        // channel and take a live lower-basis claim's answer down with it (dropping
        // that claim's deny, or leaving it undriven) for up to a frame, until the Drain
        // sweep published the release. This comparator is unchanged by that fix -- it
        // simply never sees a dead claim on those paths.
        //
        // THE THREE WRITER-SIDE SELECTIONS STILL DO SEE LAPSED CLAIMS, AND THAT IS
        // LEFT ALONE DELIBERATELY -- for the real reason, not the one the F5-3 commit
        // message gave (corrected by review, 2026-09-08; the message said Drain's TTL
        // pass "releases expired claims in that same call", which is true but does NOT
        // make the apply loop safe, because that pass runs AFTER the loop -- see the
        // TTL expiry pass in ControlMap.cpp's Drain, below the op switch). So
        // ApplyRequest's oldBestClaim, ApplyRelease's ownerOf and ApplyRepoint's best
        // genuinely can pick a claim whose window has already elapsed: a Repoint on a
        // lapsed claim that is also `best` fires OnOwnerChanged with that lapsed
        // claim's param, and the TTL pass then releases it and fires OnOwnerChanged for
        // the next claim. It is harmless ONLY because (a) the cast channel's Engage /
        // OnOwnerChanged are log lines and nothing else (channels/CastCompose.cpp) and
        // (b) Publish() happens after BOTH passes, so no reader ever observes the
        // intermediate state -- one extra log line is the entire cost. Both halves of
        // that are load-bearing: if a channel's OnOwnerChanged ever performs a real
        // engine write, this must be revisited, and the fix then belongs in the ORDER
        // of Drain's passes, not in this comparator.
        //
        // THE ORDER. Higher basis wins -- unchanged, and still the only thing that
        // ranks two DRIVING claims. What is ADDED is the tie: at an EQUAL basis a
        // DENY-ONLY claim (kCastFlag_DenyHandOnly) LOSES to a driving one. Otherwise
        // the earliest keeps it, exactly as before (return false == no displacement).
        //
        // Why this ENFORCES a declaration rather than INVENTING a rank (CLAUDE.md
        // principle 4): the client set kCastFlag_DenyHandOnly itself, and that flag
        // says "this claim drives NOTHING, it only closes the hand". A claim that
        // drives nothing cannot meaningfully outrank one that drives something at the
        // same basis -- letting it would mean the client's own floor silencing the
        // client's own cast, which is exactly what a client using ONE uniform basis
        // for every claim (MFO's kOwnBasis = 200.0f) would get the moment it issued a
        // floor before a gambit. The flag is a fact the client declared; this is a
        // total order over that fact, not a precedence APMF made up.
        //
        // ABOVE an equal basis nothing changes: a floor requested at a STRICTLY
        // HIGHER basis than a driving claim still wins, and ApplyRequest still warns
        // loudly about it (never masked -- principle 7), because there the client
        // really did declare that the hand must stay shut.
        //
        // Non-cast claims carry castFlags == 0 by construction, so for every other
        // channel this is byte-identical to the strict `>` it replaced.
        static bool BetterClaim(const Claim& cand, const Claim& incumbent) {
            if (cand.basis != incumbent.basis) return cand.basis > incumbent.basis;
            const bool candDeny = (cand.castFlags      & APMF_API::kCastFlag_DenyHandOnly) != 0;
            const bool incDeny  = (incumbent.castFlags & APMF_API::kCastFlag_DenyHandOnly) != 0;
            return incDeny && !candDeny;   // only a DRIVING candidate displaces a deny-only incumbent
        }

        struct ChannelCtl {
            Channel*           channel = nullptr;
            std::vector<Claim> claims;   // engaged <=> !claims.empty()
        };
        // RCU snapshot node. Once published, every field here is READ-ONLY to reader
        // threads except `obsTick` -- the one sanctioned exception (see the header
        // comment above). `mutable` + atomic lets OnActorUpdate fetch_add it through
        // the const NpcCtl& a snapshot lookup hands back.
        struct NpcCtl {
            RE::ActorHandle                    handle;
            RE::FormID                         pkgAtCapture = 0;
            std::vector<ChannelCtl>            channels;     // only engaged channels
            mutable std::atomic<std::uint64_t> obsTick{ 0 };
            // The package id the previous [obs] sample saw (0xFFFFFFFF = no sample yet). A logging
            // aid only, written by OnActorUpdate through the const snapshot like obsTick.
            mutable std::atomic<std::uint32_t> obsLastPkg{ 0xFFFFFFFFu };

            NpcCtl() = default;
            // std::atomic disables the implicit copy ctor -- the writer thread needs
            // to deep-copy NpcCtl (building the next snapshot generation from the
            // last-published one), so make the copy explicit: obsTick is copied via
            // a relaxed load (it is a pure logging-cadence counter with no ordering
            // dependency on anything else).
            NpcCtl(const NpcCtl& o)
                : handle(o.handle), pkgAtCapture(o.pkgAtCapture), channels(o.channels),
                  obsTick(o.obsTick.load(std::memory_order_relaxed)),
                  obsLastPkg(o.obsLastPkg.load(std::memory_order_relaxed)) {}
            // No move ctor/assignment and no copy-assignment declared: the atomic
            // member makes them ill-formed to default, and nothing in ControlMap
            // needs them -- unordered_map builds nodes in place (operator[]/emplace)
            // and the one deep-copy site (MapType next = *m_current) uses the copy
            // ctor above, never assignment.
        };
        using MapType = std::unordered_map<RE::FormID, NpcCtl>;

        struct PendingOp {
            enum class Kind : std::uint8_t { kRequest, kRelease, kRepoint, kSetAllowList, kCast, kSetEquipSet, kSetEquipScope,
                                             kSetEquipDeny } kind{};
            Handle               handle = APMF_API::kInvalidHandle;
            RE::FormID           actor  = 0;         // request/cast only
            Intent               intent = APMF_API::kIntent_None;   // request/cast only
            float                basis  = 0.0f;      // request/cast only
            APMF_API::APMF_Param param  = {};        // request/repoint/cast (copied at enqueue;
                                                     //   cast: form = spell, ival = flags)
            // kCast only (APMF_API_v5): the rich cast payload, copied at enqueue. On a
            // degenerate RequestEx(kIntent_Cast) these stay 0 and ApplyRequest reads
            // flags from param.ival with a default TTL. See EnqueueCast/ApplyRequest.
            RE::FormID           castProxy  = 0;
            RE::FormID           castTarget = 0;
            std::uint32_t        castFlags  = 0;
            std::uint32_t        ttlMs      = 0;
            // kSetAllowList only: copied synchronously at enqueue, same discipline
            // as `param` above. altCount is pre-clamped to kMaxSpellAllowList by
            // EnqueueSetSpellAllowList so Apply never has to re-check the bound.
            RE::FormID           altForms[APMF_API::kMaxSpellAllowList]{};
            std::uint32_t        altCount = 0;
            // kSetEquipSet only (ch.17, APMF_API_v7): copied synchronously at
            // enqueue, pre-clamped to kMaxEquipSet by EnqueueSetEquipSet. Kept as
            // its OWN array rather than aliasing altForms so the two declarations
            // can never be confused by a future reader of the op.
            RE::FormID           equipForms[APMF_API::kMaxEquipSet]{};
            std::uint32_t        equipCount = 0;
            std::uint32_t        equipRequested = 0;   // the client's UNCLAMPED count (for the once-per-handle truncation log)
            std::uint8_t         equipSlots[APMF_API::kMaxEquipSet]{};   // ABI v8: the hand per item, parallel to equipForms (raw client value; validated at Apply)
            // ABI v25: each entry's three RAW reserved bytes (entry i at [3*i .. 3*i+2]: the instance
            // flags and the uid, APMF_API::kEquipEntry_HasUid), parallel to equipForms. Validated at Apply.
            std::uint8_t         equipInst[APMF_API::kMaxEquipSet * 3]{};
            // kSetEquipScope only (ABI v9): the client's RAW masks, copied at
            // enqueue (nullptr -> the defaults); unknown bits masked at Apply.
            std::uint32_t        equipOwned  = APMF_API::kEquipCat_All;
            std::uint32_t        equipDenied = 0;
            // kSetEquipDeny only (ABI v33): the per-item deny list, copied at enqueue, pre-clamped to
            // kMaxEquipDeny. Its own array, never aliasing equipForms (the two lists mean opposite things).
            RE::FormID           equipDenyForms[APMF_API::kMaxEquipDeny]{};
            std::uint32_t        equipDenyCount = 0;
            std::uint32_t        equipDenyRequested = 0;   // the client's UNCLAMPED count (overflow log)
        };

        // All four apply against the WRITER's private working copy (`map`), never a
        // member -- writer thread only, called from Drain()/ReleaseAll() before that
        // copy is (maybe) published. Return whether they actually changed `map`, so
        // the caller only Publish()es on a real change (copy-on-CHANGE, not
        // copy-every-frame).
        bool ApplyRequest(const PendingOp& op, MapType& map);
        bool ApplyRelease(Handle handle, MapType& map);
        bool ApplyRepoint(Handle handle, const APMF_API::APMF_Param& param, MapType& map);
        // Writer-thread-only, mirrors ApplyRepoint's shape exactly: look the claim
        // up via m_index, write altForms/altCount on the matching Claim regardless
        // of whether it currently OWNS the channel (non-owning semantics, same as
        // Repoint) -- takes effect immediately if it owns (no engine write to make;
        // Allowance::Allowed reads the stored claim directly), otherwise if/when it
        // later wins arbitration. No-op on an unknown handle or a claim not on the
        // kIntent_SelectSpell channel.
        bool ApplySetSpellAllowList(Handle handle, const RE::FormID* forms, std::uint32_t count, MapType& map);
        // ch.17 (APMF_API_v7): writer-thread-only, ApplySetSpellAllowList's shape --
        // look the claim up via m_index, write equipForms/equipCount on the matching
        // Claim regardless of whether it currently OWNS the channel (non-owning
        // semantics, same as Repoint). If the claim IS the current owner, the
        // channel's OnOwnerChanged fires on EVERY applied declaration, changed or
        // not (the channel's inventory walk is the dedupe; it holds an item it
        // already queued for 3 s, and coalesces nothing else) (still inside
        // Drain, BEFORE Publish) so channels/EquipAuthority.cpp can post its ONE
        // main-thread enforcement hop, which lands strictly AFTER Publish (the
        // mainthread::Pump runs after Drain returns -- INVARIANTS #20's release-
        // ordering rule, applied to an engage-side engine write). No-op on an
        // unknown handle or a claim not on the kIntent_EquipAuthority channel.
        // `slots` (ABI v8) is parallel to `forms` (never null when count > 0 --
        // the enqueue side always fills it); a value outside APMF_API::EquipSlot
        // is stored as kEquipSlot_Default and logged once per handle.
        // `inst` (ABI v25) is the entries' raw reserved bytes, 3 per entry (PendingOp::equipInst);
        // a malformed instance (a flag with uid 0, an unknown flag bit, uid bytes without the flag)
        // is stored as "no uid" (base-form match) and logged once per handle.
        bool ApplySetEquipSet(Handle handle, const RE::FormID* forms, const std::uint8_t* slots, const std::uint8_t* inst,
                              std::uint32_t count, std::uint32_t requested, MapType& map);
        // ABI v9: writer-thread-only, ApplySetEquipSet's shape -- look the claim up
        // via m_index, mask `owned`/`denied` to kEquipCat_All (unknown bits logged
        // once per handle), store both on the matching Claim whether or not it
        // owns the channel. If the claim IS the owner AND the stored scope CHANGED,
        // fires channel->OnOwnerChanged (a scope change is a declaration event:
        // one enforce hop after Publish); an unchanged re-send fires nothing.
        // No-op on an unknown handle or a claim not on kIntent_EquipAuthority.
        bool ApplySetEquipScope(Handle handle, std::uint32_t owned, std::uint32_t denied, MapType& map);
        // ABI v33: writer-thread-only, ApplySetEquipScope's shape -- store the per-item deny list on the
        // matching Claim whether or not it owns the channel. If the claim IS the owner AND the stored list
        // CHANGED, fires channel->OnOwnerChanged (a declaration event: the enforce pass unequips a worn
        // denied item after Publish). An unchanged re-send fires nothing. An overflow is logged once per
        // handle per distinct requested count. No-op on an unknown handle or a claim not on
        // kIntent_EquipAuthority.
        bool ApplySetEquipDeny(Handle handle, const RE::FormID* forms, std::uint32_t count, std::uint32_t requested,
                               MapType& map);

        // Writer-thread-only choke point: takes ownership of the finished working
        // copy, makes it the new immutable snapshot, and publishes it for readers.
        // The ONLY place m_current/m_published/m_anyControlled are written.
        void Publish(MapType&& next);

        // Writer-thread-only "last published" handle -- Drain/ReleaseAll/Clear always
        // build their next working copy from *m_current (never touched by readers).
        std::shared_ptr<const MapType> m_current = std::make_shared<const MapType>();

        // Reader-visible RCU snapshot. Written ONLY via Publish() (writer thread);
        // read via a LOCAL shared_ptr copy + acquire load from OnActorUpdate (any
        // thread) -- see the header comment above and ControlMap.cpp.
        std::atomic<std::shared_ptr<const MapType>> m_published{ m_current };

        // Relaxed pre-gate so an uncontrolled world never touches m_published at all
        // (INVARIANTS #13) -- mirrors m_current->size(), updated only in Publish().
        std::atomic<std::size_t> m_anyControlled{ 0 };

        std::unordered_map<Handle, std::pair<RE::FormID, Channel*>>   m_index;   // writer-thread-only, no reader -- unchanged, no snapshot wrapper needed

        // Cross-thread queue (the ONLY shared-with-workers state).
        std::vector<PendingOp> m_queue;
        std::mutex             m_qmx;
        std::atomic<Handle>    m_nextHandle{ 1 };   // 0 is kInvalidHandle
    };

}
