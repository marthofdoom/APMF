#include "PCH.h"

#include <cstring>    // ABI v35 CanServe: std::memcpy
#include <intrin.h>   // _ReturnAddress: the client DLL that called us (Harbinger 1a, Q7)
#include "core/ClientAPI.h"
#include "core/ControlMap.h"
#include "core/EquipSink.h"
#include "core/Sources.h"     // Harbinger 1a: the calling DLL is the claim's client source (Q7)
#include "core/SpaceQuery.h"
#include "core/Awareness.h"
#include "core/Sightline.h"
#include "channels/Travel.h"
#include "channels/CombatApproach.h"   // ABI v19 GetCombatApproachState
#include "core/EquipPreference.h"      // ABI v22 SetEquipPreference / GetEquipPreferenceState (ch.26)
#include "channels/Idle.h"             // ABI v24 GetIdleState (ch.12) and its three client-call notes
#include "channels/CombatSubstrate.h"  // ABI v26 GetSubstrateState, v27 IsSubstrateAvailable (ch.27)
#include "core/Place.h"                // ABI v28 kIntent_Place (a one-shot, never a claim) + GetPlaceState
#include "channels/CombatEntry.h"     // ABI v31 GetClaimEndReason (ch.20 / ch.21 end records)
#include "core/AttackSelect.h"        // ABI v34 SetAttackMix / GetAttackMixState (ch.18)
#include "core/ProjectileAim.h"       // ABI v36 GetProjectileAimState (ch.29)
#include "core/PotionAllowance.h"     // ABI v37 SetPotionAllowance / GetPotionAllowanceState (ch.30)
#include "core/CombatMove.h"          // ABI v38 kIntent_CombatMove (a one-shot, never a claim) + GetCombatMoveState
#include "core/MoveOrder.h"           // ABI v48 SetMoveOrder / GetMoveOrderState (ch.24 strict order)
#include "core/CastSeats.h"           // ABI v46 CastSeatCoverage: the seated caster rows
#include "core/CastClassify.h"        // ABI v46: SkillGateInstalled
#include "core/EquipGate.h"           // ABI v46: RowEquipAdmissionArmed
#include "core/ReanimateSeat.h"       // ABI v46: Installed (the v42 corpse seat)

// The C-ABI implementation behind APMF_API.h. These free functions forward to the
// in-process multi-NPC engine (core/ControlMap) over its thread-safe enqueue path,
// so a client's worker thread may call them directly. No client-specific code here.
namespace {

    // ABI v28 (kIntent_Place): a ONE-SHOT that never becomes a claim (core/Place.h, the kCastFlag_AtPosition
    // shape). It is diverted HERE, before the control map (which has no channel for intent 28 and would refuse
    // it). The handle comes from the claim counter, so it never collides with a claim; the calling client is
    // attributed FIRST and captured, so the game-thread step can rank the actor's ch.19 / ch.1 owner against it.
    // A synchronous refusal forgets the attribution and returns kInvalidHandle. `basis` is not read.
    APMF_API::Handle RequestPlace(RE::FormID actor, const APMF_API::APMF_Param* param, const void* returnAddress) {
        const auto h = apmf::ControlMap::Get().NextHandle();
        apmf::sources::NoteClientRequest(h, returnAddress, APMF_API::kIntent_Place);
        if (apmf::place::Enqueue(h, actor, param, apmf::sources::ClientForHandle(h))) return h;
        apmf::sources::ForgetHandle(h);
        return APMF_API::kInvalidHandle;
    }

    // ABI v38 (kIntent_CombatMove): the same one-shot shape as RequestPlace above (core/CombatMove.h). The calling
    // client is attributed FIRST and captured: the game-thread step ranks it against the Engine source on the
    // CombatAction facet. A synchronous refusal forgets the attribution and returns kInvalidHandle. `basis` is not read.
    APMF_API::Handle RequestCombatMove(RE::FormID actor, const APMF_API::APMF_Param* param, const void* returnAddress) {
        const auto h = apmf::ControlMap::Get().NextHandle();
        apmf::sources::NoteClientRequest(h, returnAddress, APMF_API::kIntent_CombatMove);
        if (apmf::combatmove::Enqueue(h, actor, param, apmf::sources::ClientForHandle(h))) return h;
        apmf::sources::ForgetHandle(h);
        return APMF_API::kInvalidHandle;
    }

    // NO exception may cross the DLL boundary (APMF_API.h). A throw unwinding across
    // MFO's separately-compiled DLL is UB, so every exported body is a hard catch-all
    // (bad_alloc from m_queue.push_back, an spdlog throw, ...). A swallowed throw
    // degrades to "no control taken", never a crash in the client.
    APMF_API::Handle APMF_Request(RE::FormID actor, APMF_API::Intent intent, float basis) {
        try {
            if (intent == APMF_API::kIntent_Place) return RequestPlace(actor, nullptr, _ReturnAddress());   // refused: no param
            if (intent == APMF_API::kIntent_CombatMove) return RequestCombatMove(actor, nullptr, _ReturnAddress());   // refused: no param
            const auto h = apmf::ControlMap::Get().EnqueueRequest(actor, intent, basis, nullptr);
            apmf::sources::NoteClientRequest(h, _ReturnAddress(), intent);
            if (intent == APMF_API::kIntent_EquipPreference) apmf::equippref::NoteClaim(h);   // ABI v22 (F4)
            if (intent == APMF_API::kIntent_AttackSelection) apmf::attackselect::NoteClaim(h);   // ABI v34
            if (intent == APMF_API::kIntent_PotionAllowance) apmf::potionallowance::NoteClaim(h);   // ABI v37
            return h;
        } catch (...) {
            return APMF_API::kInvalidHandle;
        }
    }

    // ABI v2: carries the POD param down to the channel (e.g. the cast-select spell).
    // The pointer is read+copied synchronously here; APMF never retains it.
    APMF_API::Handle APMF_RequestEx(RE::FormID actor, APMF_API::Intent intent, float basis,
                                    const APMF_API::APMF_Param* param) {
        try {
            if (intent == APMF_API::kIntent_Place) return RequestPlace(actor, param, _ReturnAddress());   // ABI v28
            if (intent == APMF_API::kIntent_CombatMove) return RequestCombatMove(actor, param, _ReturnAddress());   // ABI v38
            const auto h = apmf::ControlMap::Get().EnqueueRequest(actor, intent, basis, param);
            apmf::sources::NoteClientRequest(h, _ReturnAddress(), intent);
            if (intent == APMF_API::kIntent_EquipPreference) apmf::equippref::NoteClaim(h);   // ABI v22 (F4)
            if (intent == APMF_API::kIntent_AttackSelection) apmf::attackselect::NoteClaim(h);   // ABI v34
            if (intent == APMF_API::kIntent_PotionAllowance) apmf::potionallowance::NoteClaim(h);   // ABI v37
            if (intent == APMF_API::kIntent_Idle) apmf::idle::NoteFiled(h, actor, param);      // ABI v24: Pending
            return h;
        } catch (...) {
            return APMF_API::kInvalidHandle;
        }
    }

    void APMF_Release(APMF_API::Handle handle) {
        try {
            apmf::ControlMap::Get().EnqueueRelease(handle);
            apmf::sources::ForgetHandle(handle);
            apmf::equippref::Forget(handle);   // ABI v22: a released ch.26 claim's declaration goes with it
            apmf::attackselect::Forget(handle);   // ABI v34: a released ch.18 claim's attack mix goes with it
            apmf::potionallowance::Forget(handle);   // ABI v37: a released ch.30 claim's declaration goes with it
            apmf::idle::NoteReleased(handle);  // ABI v24: its idle state turns terminal (kept for the grace)
        } catch (...) {
        }
    }

    // ABI v3: re-point an existing claim's param in place (same handle) -- e.g.
    // combat-target switches the held foe without a release/re-request. Copied
    // synchronously; APMF never retains the pointer.
    void APMF_Repoint(APMF_API::Handle handle, const APMF_API::APMF_Param* param) {
        try {
            // ABI v24: BEFORE the enqueue, so the game thread's play of the new param always lands after it.
            apmf::idle::NoteRepoint(handle, param);
            apmf::ControlMap::Get().EnqueueRepoint(handle, param);
        } catch (...) {
        }
    }

    // ABI v4: attach a bounded ADDITIONAL allow-set of spell FormIDs to an
    // existing kIntent_SelectSpell claim (see APMF_API.h's APMF_API_v4 doc
    // comment). `forms` is READ AND COPIED synchronously here -- APMF never
    // retains the pointer, same contract as RequestEx/Repoint's `param`; `count`
    // is clamped to kMaxSpellAllowList inside EnqueueSetSpellAllowList.
    void APMF_SetSpellAllowList(APMF_API::Handle handle, const RE::FormID* forms, std::uint32_t count) {
        try {
            apmf::ControlMap::Get().EnqueueSetSpellAllowList(handle, forms, count);
        } catch (...) {
        }
    }

    // ABI v5: claim the cast-EXECUTION facet (ch.8b). The rich APMF_CastRequest is
    // read+copied synchronously here (APMF never retains the pointer, same contract
    // as RequestEx's `param`). APMF fires NO cast -- it records the claim, denies the
    // AI's competing cast/re-arm at the three gates, and auto-releases at the TTL;
    // the CLIENT executes its own animated cast (design.md §1a).
    APMF_API::Handle APMF_RequestCast(RE::FormID actor, float basis,
                                      const APMF_API::APMF_CastRequest* req) {
        try {
            const auto h = apmf::ControlMap::Get().EnqueueCast(actor, basis, req);
            apmf::sources::NoteClientRequest(h, _ReturnAddress(), APMF_API::kIntent_Cast);
            return h;
        } catch (...) {
            return APMF_API::kInvalidHandle;
        }
    }

    // ABI v6: read-only cast-claim observability (see APMF_API_v6's doc comment).
    // Neither call mutates anything -- both forward straight to ControlMap's
    // handle-keyed RCU-snapshot scan. Safe from any thread, same contract as
    // every other exported entry here.
    RE::FormID APMF_GetCastProxy(APMF_API::Handle handle) {
        try {
            return apmf::ControlMap::Get().GetCastProxy(handle);
        } catch (...) {
            return 0;
        }
    }

    bool APMF_IsClaimLive(APMF_API::Handle handle) {
        try {
            return apmf::ControlMap::Get().IsClaimLive(handle);
        } catch (...) {
            return false;
        }
    }

    // ABI v7 (ch.17, kIntent_EquipAuthority): DECLARE the worn set on an existing
    // equip-authority claim (see APMF_API_v7's doc comment). `forms` is READ AND
    // COPIED synchronously here -- APMF never retains the pointer, same contract as
    // SetSpellAllowList's array; `count` is clamped to kMaxEquipSet inside
    // EnqueueSetEquipSet. Applied on the game thread at the next Drain.
    void APMF_SetEquipSet(APMF_API::Handle handle, const RE::FormID* forms, std::uint32_t count) {
        try {
            apmf::ControlMap::Get().EnqueueSetEquipSet(handle, forms, count);
        } catch (...) {
        }
    }

    // ABI v8 (ch.17): the same declaration with a HAND per item (see APMF_API_v8's
    // doc comment). `entries` is READ AND COPIED synchronously inside
    // EnqueueSetEquipSetEx -- APMF never retains the pointer; `count` is clamped
    // to kMaxEquipSet there. Applied on the game thread at the next Drain.
    void APMF_SetEquipSetEx(APMF_API::Handle handle, const APMF_API::APMF_EquipEntry* entries, std::uint32_t count) {
        try {
            apmf::ControlMap::Get().EnqueueSetEquipSetEx(handle, entries, count);
        } catch (...) {
        }
    }

    // ABI v8: seat status -- installed AND not observe-only (see APMF_API_v8's doc
    // comment). Two atomic loads; safe from any thread.
    bool APMF_IsEquipAuthorityEnforced() {
        try {
            return apmf::equipsink::Enforcing();
        } catch (...) {
            return false;
        }
    }

    // ABI v9 (ch.17): SCOPE an equip-authority claim to owned/denied categories
    // (see APMF_API_v9's doc comment). `scope` is READ AND COPIED synchronously
    // inside EnqueueSetEquipScope -- APMF never retains the pointer; nullptr
    // resets to the defaults. Applied on the game thread at the next Drain.
    void APMF_SetEquipScope(APMF_API::Handle handle, const APMF_API::APMF_EquipScope* scope) {
        try {
            apmf::ControlMap::Get().EnqueueSetEquipScope(handle, scope);
        } catch (...) {
        }
    }

    // ABI v11: the two read-only SPACE QUERIES (see APMF_API.h, "ABI v11: SPACE
    // QUERIES"). Synchronous and main-thread-only by contract; the refusal for any
    // other thread lives inside core/SpaceQuery.cpp. A throw never crosses the
    // boundary: it becomes kQuery_Failed.
    std::uint32_t APMF_FindEmptySpace(const APMF_API::APMF_SpaceQuery* q, APMF_API::APMF_SpaceResult* out) {
        try {
            return apmf::spacequery::FindEmptySpace(q, out);
        } catch (...) {
            return APMF_API::kQuery_Failed;
        }
    }

    std::uint32_t APMF_FindHostilesInSpace(const APMF_API::APMF_HostileQuery* q, RE::FormID* outActors,
                                           std::uint32_t capacity, std::uint32_t* outCount, std::uint32_t* outTotal) {
        try {
            return apmf::spacequery::FindHostilesInSpace(q, outActors, capacity, outCount, outTotal);
        } catch (...) {
            return APMF_API::kQuery_Failed;
        }
    }

    // ABI v12: the travel leg-state read (see APMF_API_v12's doc comment). Read-only,
    // any thread: channels/Travel.cpp copies a per-actor record under its own mutex. A
    // throw never crosses the boundary: it becomes kLeg_None with nothing written.
    std::uint32_t APMF_GetTravelLegState(RE::FormID actor, APMF_API::APMF_TravelLegInfo* out) {
        try {
            return apmf::travel::GetLegState(actor, out);
        } catch (...) {
            return APMF_API::kLeg_None;
        }
    }

    // ABI v18: Harbinger's own-ray line of sight (see APMF_API_v18's doc comment). Any
    // thread, lock-free: core/Sightline.cpp reads its seqlock table and marks the pair
    // asked-for. A throw never crosses the boundary: it becomes kLos_Unknown, nothing written.
    std::uint32_t APMF_GetLineOfSight(RE::FormID viewer, RE::FormID target, APMF_API::APMF_LosInfo* out) {
        try {
            return apmf::sightline::GetLineOfSight(viewer, target, out);
        } catch (...) {
            return APMF_API::kLos_Unknown;
        }
    }

    // ABI v19: ch.24's state (channels/CombatApproach.cpp). Any thread: a copy under the
    // channel's own lock, no game call. A throw becomes kApproachState_None, nothing written.
    std::uint32_t APMF_GetCombatApproachState(RE::FormID actor, APMF_API::APMF_CombatApproachInfo* out) {
        try {
            return apmf::combatapproach::GetState(actor, out);
        } catch (...) {
            return APMF_API::kApproachState_None;
        }
    }

    // ABI v18: the awareness query. Synchronous and main-thread-only by contract; the
    // refusal for any other thread lives inside core/Awareness.cpp. A throw becomes
    // kQuery_Failed.
    std::uint32_t APMF_SenseActor(const APMF_API::APMF_AwarenessQuery* q, APMF_API::APMF_AwarenessResult* out) {
        try {
            return apmf::awareness::SenseActor(q, out);
        } catch (...) {
            return APMF_API::kQuery_Failed;
        }
    }

    // ABI v22 (ch.26): declare a kIntent_EquipPreference claim's preferred items. Copied
    // synchronously, published at once (core/EquipPreference.cpp); any thread.
    void APMF_SetEquipPreference(APMF_API::Handle handle, const APMF_API::APMF_EquipPrefEntry* entries,
                                 std::uint32_t count) {
        try {
            apmf::equippref::Set(handle, entries, count);
        } catch (...) {
        }
    }

    // ABI v22: what ch.26 last did for an actor. Any thread; a throw writes nothing.
    std::uint32_t APMF_GetEquipPreferenceState(RE::FormID actor, APMF_API::APMF_EquipPrefInfo* out) {
        try {
            return apmf::equippref::GetState(actor, out);
        } catch (...) {
            return APMF_API::kEquipPrefState_None;
        }
    }

    // ABI v24 (ch.12): what became of an idle claim's PlayIdle call. Any thread: a copy under the
    // channel's leaf lock, no game call. A throw becomes kIdleState_Unknown, nothing written.
    std::uint32_t APMF_GetIdleState(APMF_API::Handle handle, APMF_API::APMF_IdleStateInfo* out) {
        try {
            return apmf::idle::GetState(handle, out);
        } catch (...) {
            return APMF_API::kIdleState_Unknown;
        }
    }

    // ABI v26 (ch.27): is an actor's combat substrate-only? Any thread: a lock-free read of the substrate's
    // holder table, no game call. A throw becomes kSubstrateState_None.
    std::uint32_t APMF_GetSubstrateState(RE::FormID actor) {
        try {
            return apmf::combatsubstrate::StateOf(actor);
        } catch (...) {
            return APMF_API::kSubstrateState_None;
        }
    }

    // ABI v27 (ch.27): is the substrate installed and usable here? Any thread: one acquire load of the flag
    // Install() sets last, after every refusal check (INI, runtime, seats, rows, APMF.esl records). A throw
    // becomes false.
    bool APMF_IsSubstrateAvailable() {
        try {
            return apmf::combatsubstrate::Installed();
        } catch (...) {
            return false;
        }
    }

    // ABI v28 (kIntent_Place): what became of a placement. Any thread: a copy under the placement records'
    // leaf lock, no game call. A throw becomes kPlaceState_Unknown, nothing written.
    std::uint32_t APMF_GetPlaceState(APMF_API::Handle handle, APMF_API::APMF_PlaceStateInfo* out) {
        try {
            return apmf::place::GetState(handle, out);
        } catch (...) {
            return APMF_API::kPlaceState_Unknown;
        }
    }

    // ABI v29: the CALLING client's priority on a facet (the Harbinger page / APMF_Sources.ini; 0 = off). The
    // client is the module `_ReturnAddress()` lands in, the attribution every claim gets (Request / RequestEx
    // above), so a client reads only its own priorities. Any thread, read-only (sources::CallerPriority: atomics
    // and leaf locks, no game call, no registration). An unknown facet value or a throw is kFacetPriorityUnknown.
    std::int32_t APMF_GetClientFacetPriority(std::uint32_t facet) {
        try {
            if (facet >= static_cast<std::uint32_t>(apmf::sources::kFacetCount)) return APMF_API::kFacetPriorityUnknown;
            return apmf::sources::CallerPriority(_ReturnAddress(), static_cast<apmf::sources::Facet>(facet));
        } catch (...) {
            return APMF_API::kFacetPriorityUnknown;
        }
    }

    // ABI v31 (ch.20 / ch.21): why Harbinger ended a claim. Any thread: a copy under the end records' leaf
    // lock, no game call. A throw becomes kClaimEnd_None.
    std::uint32_t APMF_GetClaimEndReason(APMF_API::Handle handle) {
        try {
            return apmf::combatentry::ClaimEndReason(handle);
        } catch (...) {
            return APMF_API::kClaimEnd_None;
        }
    }

    // ABI v33 (ch.17): the PER-ITEM DENY list of an equip-authority claim (see APMF_API_v33's doc comment).
    // `forms` is READ AND COPIED synchronously inside EnqueueSetEquipDenyItems -- APMF never retains the
    // pointer. Applied on the game thread at the next Drain.
    void APMF_SetEquipDenyItems(APMF_API::Handle handle, const RE::FormID* forms, std::uint32_t count) {
        try {
            apmf::ControlMap::Get().EnqueueSetEquipDenyItems(handle, forms, count);
        } catch (...) {
        }
    }

    // ABI v33 (ch.26): what ch.26 last did for ONE preferred item. Any thread: a copy under the state's leaf
    // lock, no game call. A throw becomes kEquipPrefState_None, nothing written.
    std::uint32_t APMF_GetEquipPreferenceItemState(RE::FormID actor, RE::FormID form, std::uint32_t slot,
                                                   APMF_API::APMF_EquipPrefInfo* out) {
        try {
            return apmf::equippref::GetItemState(actor, form, slot, out);
        } catch (...) {
            return APMF_API::kEquipPrefState_None;
        }
    }

    // ABI v34 (ch.18): declare a kIntent_AttackSelection claim's attack mix. `mix` is READ AND COPIED
    // synchronously and published at once (core/AttackSelect.cpp); any thread.
    void APMF_SetAttackMix(APMF_API::Handle handle, const APMF_API::APMF_AttackMix* mix) {
        try {
            apmf::attackselect::Set(handle, mix);
        } catch (...) {
        }
    }

    // ABI v34 (ch.18): what ch.18 is doing for an actor. Any thread: an RCU read and a copy under the seat's leaf
    // lock, no game call. A throw becomes kAttackMixState_None, nothing written.
    std::uint32_t APMF_GetAttackMixState(RE::FormID actor, APMF_API::APMF_AttackMixInfo* out) {
        try {
            return apmf::attackselect::GetState(actor, out);
        } catch (...) {
            return APMF_API::kAttackMixState_None;
        }
    }

    // ABI v36 (ch.29): what the projectile-aim seat is doing for an actor. Any thread: an RCU read and a copy under
    // the seat's leaf lock, no game call. A throw becomes kProjectileAimState_None, nothing written.
    std::uint32_t APMF_GetProjectileAimState(RE::FormID actor, APMF_API::APMF_ProjectileAimInfo* out) {
        try {
            return apmf::projectileaim::GetState(actor, out);
        } catch (...) {
            return APMF_API::kProjectileAimState_None;
        }
    }

    // ABI v37 (ch.30): declare a kIntent_PotionAllowance claim's deny predicate. `allowance` is READ AND COPIED
    // synchronously and published at once (core/PotionAllowance.cpp); any thread.
    void APMF_SetPotionAllowance(APMF_API::Handle handle, const APMF_API::APMF_PotionAllowance* allowance) {
        try {
            apmf::potionallowance::Set(handle, allowance);
        } catch (...) {
        }
    }

    // ABI v37 (ch.30): what the potion seats are doing for an actor. Any thread: an RCU read and a copy under the
    // seats' leaf lock, no game call. A throw becomes kPotionState_None, nothing written.
    std::uint32_t APMF_GetPotionAllowanceState(RE::FormID actor, APMF_API::APMF_PotionAllowanceInfo* out) {
        try {
            return apmf::potionallowance::GetState(actor, out);
        } catch (...) {
            return APMF_API::kPotionState_None;
        }
    }

    // ABI v38 (kIntent_CombatMove): what became of a combat move. Any thread: a copy under the move records' leaf
    // lock, no game call. A throw becomes kCombatMoveState_Unknown, nothing written.
    std::uint32_t APMF_GetCombatMoveState(APMF_API::Handle handle, APMF_API::APMF_CombatMoveStateInfo* out) {
        try {
            return apmf::combatmove::GetState(handle, out);
        } catch (...) {
            return APMF_API::kCombatMoveState_Unknown;
        }
    }

    // ABI v48: the strict movement order (core/MoveOrder.cpp). SetMoveOrder: main thread only (it answers WrongThread).
    // GetMoveOrderState: any thread, seqlock read. A throw becomes NotInstalled / None.
    std::uint32_t APMF_SetMoveOrder(APMF_API::Handle claim, const APMF_API::APMF_MoveOrder* order) {
        try {
            return apmf::moveorder::SetOrder(claim, order);
        } catch (...) {
            return APMF_API::kMoveOrder_NotInstalled;
        }
    }
    std::uint32_t APMF_GetMoveOrderState(RE::FormID actor, APMF_API::APMF_MoveOrderInfo* out) {
        try {
            return apmf::moveorder::GetState(actor, out);
        } catch (...) {
            return APMF_API::kMovePhase_None;
        }
    }

    // ABI v35: the claim DRY RUN (APMF_API_v35 CanServe). The real call's own enqueue function runs in CHECK mode
    // (apmf::ServeCheck, core/ControlMap.h): RequestEx / Request -> EnqueueRequest (kIntent_Place -> place::Enqueue,
    // the same diversion RequestEx makes), RequestCast -> EnqueueCast. Nothing is filed, attributed, posted or
    // logged. `offFacets` is read with this body's own `_ReturnAddress()` (the v29 rule: the slot must stay a direct
    // exported body). Any thread the real call may be made from; read-only. Everything is computed before `*out` is
    // written, so a throw writes nothing and returns kServe_Failed.
    std::uint32_t APMF_CanServe(const APMF_API::APMF_ServeQuery* query, APMF_API::APMF_ServeInfo* out) {
        try {
            if (!query || query->size < sizeof(APMF_API::APMF_ServeQuery)) return APMF_API::kServe_Failed;
            apmf::ServeCheck chk{};
            std::uint32_t    intent = APMF_API::kIntent_None;
            switch (query->call) {
            case APMF_API::kServeCall_RequestEx:
                intent = query->intent;
                if (intent == APMF_API::kIntent_Place)
                    apmf::place::Enqueue(APMF_API::kInvalidHandle, query->actor, query->param, apmf::sources::kNoSource,
                                         &chk);
                else if (intent == APMF_API::kIntent_CombatMove)   // ABI v38: the same diversion RequestEx makes
                    apmf::combatmove::Enqueue(APMF_API::kInvalidHandle, query->actor, query->param,
                                              apmf::sources::kNoSource, &chk);
                else
                    apmf::ControlMap::Get().EnqueueRequest(query->actor, static_cast<APMF_API::Intent>(intent),
                                                           query->basis, query->param, &chk);
                break;
            case APMF_API::kServeCall_RequestCast:
                intent = APMF_API::kIntent_Cast;
                apmf::ControlMap::Get().EnqueueCast(query->actor, query->basis, query->cast, &chk);
                break;
            default:
                return APMF_API::kServe_Failed;
            }
            const std::uint32_t verdict = chk.refusal != APMF_API::kServeRefusal_None ? APMF_API::kServe_Refused
                                                                                      : APMF_API::kServe_Accepted;
            if (!out || out->size < APMF_API::kServeInfoV35Size) return verdict;
            const std::uint32_t facets = apmf::sources::FacetMaskForIntent(static_cast<APMF_API::Intent>(intent));
            std::uint32_t       off    = 0;
            for (int f = 0; f < apmf::sources::kFacetCount; ++f)
                if ((facets & (1u << f)) != 0 &&
                    apmf::sources::CallerPriority(_ReturnAddress(), static_cast<apmf::sources::Facet>(f)) == 0)
                    off |= 1u << f;
            APMF_API::APMF_ServeInfo info{};
            info.size      = out->size;
            info.verdict   = verdict;
            info.refusal   = chk.refusal;
            info.pending   = verdict == APMF_API::kServe_Accepted ? chk.pending : 0u;
            info.facets    = facets;
            info.offFacets = off;
            // ABI v46: what this install's cast seats cover (APMF_API::CastSeatCoverage). Atomics only.
            // kCastSeat_TypeEquip only with at least one of its four rows covered (review S1): the admission of an
            // item is gated on its own row's bit at each call.
            const std::uint32_t rows    = apmf::castseats::CoverageMask();
            const std::uint32_t hostile = APMF_API::kCastSeat_Stagger | APMF_API::kCastSeat_Disarm |
                                          APMF_API::kCastSeat_TargetEffect | APMF_API::kCastSeat_Paralyze;
            info.castSeats = rows |
                             (apmf::reanimateseat::Installed() ? APMF_API::kCastSeat_Reanimate : 0u) |
                             (apmf::equipgate::RowEquipAdmissionArmed() && (rows & hostile) != 0 ? APMF_API::kCastSeat_TypeEquip : 0u) |
                             (apmf::castclassify::SkillGateInstalled() ? APMF_API::kCastSeat_SkillGate : 0u) |
                             (apmf::castseats::FireOnceArmed() ? APMF_API::kCastSeat_FireOnce : 0u) |   // ABI v47
                             (apmf::castclassify::CarrierArmed() ? APMF_API::kCastSeat_CarrierRow : 0u);   // ABI v50
            info.moveCaps = apmf::moveorder::Caps();   // ABI v48
            if (verdict == APMF_API::kServe_Refused && chk.why) {
                std::size_t n = 0;
                for (; n + 1 < sizeof(info.why) && chk.why[n] != '\0'; ++n) info.why[n] = chk.why[n];
                info.why[n] = '\0';
            }
            std::memcpy(out, &info, sizeof(info));
            return verdict;
        } catch (...) {
            return APMF_API::kServe_Failed;
        }
    }

    // ABI -> the first APMF release that implements it, for the "client too new"
    // refusal log below (MFO wiring review SEV-3 F4): a user running an older
    // APMF under a newer client must be able to read WHICH APMF they need. Keep in
    // step with kABIVersion bumps (git tags: v0.2.0 v1, v0.2.3 v2, v0.3.0-rc.1 v3,
    // v0.3.0-rc.3 v4, v0.9.1 v5, v0.9.3 v6; v7, v8, v9 and v10 ship together in the
    // first release after 0.9.4 -- REVIEW-BACKLOG APMF-B10: name it at the cut; v11 and
    // v12 ship together in 0.9.8; v13 and v14 ship in 0.9.9; v15, v16 and v17 ship in 0.9.10;
    // v18, v19 and v20 ship in 0.11.0; v21 ships in 0.12.0; v22 ships in the release after
    // 0.13.0 -- name it at the cut; so do v23 and v24; v25, the ch.17 entry instance, ships in
    // the release after 0.13.1 -- name it at the cut; so do v26, the substrate state query, v27, the
    // substrate availability query, and v28, kIntent_Place and its state query; v29, the client facet
    // priority query, and v30, ch.19's kTravel_CrossCells, ship in 0.15.0; v31, the claim end reason, ships
    // in 0.15.2; v32, the ch.25 kCastGuard_Bystanders bit, ships in 0.16.0; v33, the ch.17 per-item deny and the
    // ch.26 per-entry state, ships in 0.17.0; v34, ch.18 attack selection, and v35, the claim dry run CanServe,
    // ship together in 0.18.0 (0.18.0 was not cut when v35 was written -- confirm at the cut).
    const char* MinReleaseForAbi(std::uint32_t abi) {
        switch (abi) {
        case 1:  return "0.2.0";
        case 2:  return "0.2.3";
        case 3:  return "0.3.0-rc.1";
        case 4:  return "0.3.0-rc.3";
        case 5:  return "0.9.1";
        case 6:  return "0.9.3";
        case 7:
        case 8:
        case 9:
        case 10: return "0.9.5";
        case 11:
        case 12: return "0.9.8";
        case 13:
        case 14: return "0.9.9";
        case 15:
        case 16:
        case 17: return "0.9.10";
        case 18:
        case 19:
        case 20: return "0.11.0";
        case 21: return "0.12.0";
        case 22:
        case 23:
        case 24: return "0.13.1";
        case 25:
        case 26:
        case 27:
        case 28: return "0.14.0";
        case 29:
        case 30: return "0.15.0";
        case 31: return "0.15.2";
        case 32: return "0.16.0";
        case 33: return "0.17.0";
        case 34:
        case 35: return "0.18.0";
        case 36: return "0.19.0";
        case 37: return "0.20.0";   // ch.30 potion allowance: the release after 0.19.0 (confirm at the cut)
        case 38: return "0.20.0";   // ch.31 combat move: the same release (confirm at the cut)
        case 39: return "0.20.0";   // ch.24 kApproach_Point: the same release (confirm at the cut)
        case 40: return "0.20.0";   // ch.7 Offense means hostile: the same release (confirm at the cut)
        case 41: return "0.20.0";   // ch.32 aversion: the same release (confirm at the cut)
        case 42: return "0.20.0";   // ch.8b kCastFlag_CorpseTarget: the same release (confirm at the cut)
        case 43: return "0.20.0";   // ch.31 kCombatMove_Block: the same release (confirm at the cut)
        case 44: return "0.20.0";   // ch.31 kCombatMove_PowerAttack: the same release (confirm at the cut)
        case 45: return "0.20.0";   // ch.33 combat style: the same release (confirm at the cut)
        case 46: return "0.21.0";   // cast seat coverage (name it at the cut)
        case 47: return "0.21.0";   // ch.8b kCastFlag_FireOnce: the same release (confirm at the cut)
        case 48: return "0.21.0";   // ch.24 strict movement order: the same release (confirm at the cut)
        case 49: return "a later release (reserved: the placed plan's point seat)";   // not implemented, nothing gates on 49
        case 50: return "0.21.0";   // ch.8b kCastFlag_CarrierRow (confirm at the cut)
        case 51: return "0.21.0";   // ch.24 APMF_MoveOrderInfo::notCarriedWhy (confirm at the cut)
        default: return "a release newer than this one";
        }
    }

    // The single static POD interface handed to clients. It is the NEWEST revision
    // (APMF_API_v19 since ABI v19), constant-initialized (the pointers are to static functions), so
    // it is valid the instant the DLL loads. Because each revision's leading members
    // are exactly the previous revision's (v9 extends v8 extends v7 extends v6
    // extends v5 extends v4, base laid out first), a v1..v8 client reading it through
    // its own struct pointer sees only its prefix. The v4 base subobject is
    // brace-initialized explicitly.
    //
    // ABI v10 (ch.19 kIntent_Travel) added NO function-pointer slot, so there is
    // deliberately no APMF_API_v10: the new intent rode the existing
    // RequestEx/Repoint/Release slots. ABI v11 appends the two space-query slots, so
    // the object is now an APMF_API_v11 (which extends v9 directly). `abiVersion`
    // reports 11; a v1..v10 client still reads exactly its own prefix. ABI v12 appends
    // the one travel leg-state slot, so the object is now an APMF_API_v12 (extends v11)
    // and `abiVersion` reports 12. ABI v13 (ch.20 kIntent_TargetPin) adds NO slot, like
    // v10: the object stays an APMF_API_v12 and `abiVersion` reports 13. ABI v14 (ch.21
    // kIntent_CombatEntry) adds NO slot either: still an APMF_API_v12, `abiVersion` 14.
    // ABI v15 (ch.22 kIntent_CombatReentryDeny) adds NO slot either: still an APMF_API_v12,
    // `abiVersion` 15. ABI v16 (ch.23 kIntent_PursuitLeash, reading the existing
    // param.target / param.fval) adds NO slot either: still an APMF_API_v12, `abiVersion` 16.
    // ABI v17 (ch.12 idle v2, reading the existing param.form / param.target for
    // kIntent_Idle) adds NO slot either: still an APMF_API_v12, `abiVersion` 17.
    // ABI v11 layout proof (review F8d): the two query slots start exactly where the
    // v9 prefix ends, so a v1..v10 client reading its own prefix never overlaps them.
    // offsetof on a derived struct is conditionally-supported; MSVC (the only compiler
    // this DLL is built with, CI) accepts it. The sizeof twin proves the same with no
    // offsetof at all: base first, two pointers appended, no padding between.
    static_assert(offsetof(APMF_API::APMF_API_v11, FindEmptySpace) == sizeof(APMF_API::APMF_API_v9),
                  "APMF_API_v11's first slot must start right after the v9 prefix");
    static_assert(sizeof(APMF_API::APMF_API_v11) == sizeof(APMF_API::APMF_API_v9) + 2 * sizeof(void*),
                  "APMF_API_v11 = the v9 prefix plus exactly two function pointers");
    // ABI v12 layout proof, same two forms: the one leg-state slot starts exactly where
    // the v11 prefix ends, and the struct is that prefix plus one pointer.
    static_assert(offsetof(APMF_API::APMF_API_v12, GetTravelLegState) == sizeof(APMF_API::APMF_API_v11),
                  "APMF_API_v12's slot must start right after the v11 prefix");
    static_assert(sizeof(APMF_API::APMF_API_v12) == sizeof(APMF_API::APMF_API_v11) + sizeof(void*),
                  "APMF_API_v12 = the v11 prefix plus exactly one function pointer");
    // ABI v18 (own line of sight + awareness) appends TWO slots to the v12 prefix, so the
    // object is now an APMF_API_v18 and `abiVersion` reports 18. Same two-form layout proof.
    static_assert(offsetof(APMF_API::APMF_API_v18, GetLineOfSight) == sizeof(APMF_API::APMF_API_v12),
                  "APMF_API_v18's first slot must start right after the v12 prefix");
    static_assert(sizeof(APMF_API::APMF_API_v18) == sizeof(APMF_API::APMF_API_v12) + 2 * sizeof(void*),
                  "APMF_API_v18 = the v12 prefix plus exactly two function pointers");

    // ABI v19 (ch.24 combat approach) appends ONE slot to the v18 prefix, so the object is now an
    // APMF_API_v19 and `abiVersion` reports 19. Same two-form layout proof.
    static_assert(offsetof(APMF_API::APMF_API_v19, GetCombatApproachState) == sizeof(APMF_API::APMF_API_v18),
                  "APMF_API_v19's slot must start right after the v18 prefix");
    static_assert(sizeof(APMF_API::APMF_API_v19) == sizeof(APMF_API::APMF_API_v18) + sizeof(void*),
                  "APMF_API_v19 = the v18 prefix plus exactly one function pointer");

    // ABI v22 (ch.26 equip preference) appends TWO slots to the v19 prefix (v20 and v21 added
    // none), so the object is now an APMF_API_v22 and `abiVersion` reports 22. Same two-form proof.
    static_assert(offsetof(APMF_API::APMF_API_v22, SetEquipPreference) == sizeof(APMF_API::APMF_API_v19),
                  "APMF_API_v22's first slot must start right after the v19 prefix");
    static_assert(sizeof(APMF_API::APMF_API_v22) == sizeof(APMF_API::APMF_API_v19) + 2 * sizeof(void*),
                  "APMF_API_v22 = the v19 prefix plus exactly two function pointers");

    // ABI v24 (ch.12 idle state) appends ONE slot to the v22 prefix (v23 added none), so the object is
    // now an APMF_API_v24 and `abiVersion` reports 24. Same two-form proof.
    static_assert(offsetof(APMF_API::APMF_API_v24, GetIdleState) == sizeof(APMF_API::APMF_API_v22),
                  "APMF_API_v24's slot must start right after the v22 prefix");
    static_assert(sizeof(APMF_API::APMF_API_v24) == sizeof(APMF_API::APMF_API_v22) + sizeof(void*),
                  "APMF_API_v24 = the v22 prefix plus exactly one function pointer");

    // ABI v26 (ch.27 substrate state) appends ONE slot to the v24 prefix (v25 added none), so the object is
    // now an APMF_API_v26 and `abiVersion` reports 26. Same two-form proof.
    static_assert(offsetof(APMF_API::APMF_API_v26, GetSubstrateState) == sizeof(APMF_API::APMF_API_v24),
                  "APMF_API_v26's slot must start right after the v24 prefix");
    static_assert(sizeof(APMF_API::APMF_API_v26) == sizeof(APMF_API::APMF_API_v24) + sizeof(void*),
                  "APMF_API_v26 = the v24 prefix plus exactly one function pointer");

    // ABI v27 (ch.27 substrate availability) appends ONE slot to the v26 prefix, so the object is now an
    // APMF_API_v27 and `abiVersion` reports 27. Same two-form proof.
    static_assert(offsetof(APMF_API::APMF_API_v27, IsSubstrateAvailable) == sizeof(APMF_API::APMF_API_v26),
                  "APMF_API_v27's slot must start right after the v26 prefix");
    static_assert(sizeof(APMF_API::APMF_API_v27) == sizeof(APMF_API::APMF_API_v26) + sizeof(void*),
                  "APMF_API_v27 = the v26 prefix plus exactly one function pointer");

    // ABI v28 (kIntent_Place + its state query) appends ONE slot to the v27 prefix, so the object is now an
    // APMF_API_v28 and `abiVersion` reports 28. Same two-form proof.
    static_assert(offsetof(APMF_API::APMF_API_v28, GetPlaceState) == sizeof(APMF_API::APMF_API_v27),
                  "APMF_API_v28's slot must start right after the v27 prefix");
    static_assert(sizeof(APMF_API::APMF_API_v28) == sizeof(APMF_API::APMF_API_v27) + sizeof(void*),
                  "APMF_API_v28 = the v27 prefix plus exactly one function pointer");

    // ABI v29 (the client facet priority query) appends ONE slot to the v28 prefix, so the object is now an
    // APMF_API_v29 and `abiVersion` reports 29. Same two-form proof.
    static_assert(offsetof(APMF_API::APMF_API_v29, GetClientFacetPriority) == sizeof(APMF_API::APMF_API_v28),
                  "APMF_API_v29's slot must start right after the v28 prefix");
    static_assert(sizeof(APMF_API::APMF_API_v29) == sizeof(APMF_API::APMF_API_v28) + sizeof(void*),
                  "APMF_API_v29 = the v28 prefix plus exactly one function pointer");

    // ABI v30 (ch.19 kTravel_CrossCells, a TravelFlags bit read through the existing RequestEx / Repoint) adds NO
    // slot, like v13: the object stays an APMF_API_v29 and `abiVersion` reports 30.

    // ABI v31 (the claim end reason) appends ONE slot to the v29 prefix (v30 added none), so the object is now an
    // APMF_API_v31 and `abiVersion` reported 31. ABI v32 (kCastGuard_Bystanders, a CastGuardFlags bit) adds NO
    // slot, like v30: the object stays an APMF_API_v31 and `abiVersion` reports 32. Same two-form proof.
    static_assert(offsetof(APMF_API::APMF_API_v31, GetClaimEndReason) == sizeof(APMF_API::APMF_API_v29),
                  "APMF_API_v31's slot must start right after the v29 prefix");
    static_assert(sizeof(APMF_API::APMF_API_v31) == sizeof(APMF_API::APMF_API_v29) + sizeof(void*),
                  "APMF_API_v31 = the v29 prefix plus exactly one function pointer");

    // ABI v33 (the ch.17 per-item deny + the ch.26 per-entry state) appends TWO slots to the v31 prefix (v32
    // added none), so the object is now an APMF_API_v33 and `abiVersion` reports 33. Same two-form proof.
    static_assert(offsetof(APMF_API::APMF_API_v33, SetEquipDenyItems) == sizeof(APMF_API::APMF_API_v31),
                  "APMF_API_v33's first slot must start right after the v31 prefix");
    static_assert(offsetof(APMF_API::APMF_API_v33, GetEquipPreferenceItemState) ==
                      sizeof(APMF_API::APMF_API_v31) + sizeof(void*),
                  "APMF_API_v33's second slot follows the first");
    static_assert(sizeof(APMF_API::APMF_API_v33) == sizeof(APMF_API::APMF_API_v31) + 2 * sizeof(void*),
                  "APMF_API_v33 = the v31 prefix plus exactly two function pointers");

    // ABI v34 (ch.18 attack selection) appends TWO slots to the v33 prefix, so the object is now an APMF_API_v34
    // and `abiVersion` reports 34. Same two-form proof.
    static_assert(offsetof(APMF_API::APMF_API_v34, SetAttackMix) == sizeof(APMF_API::APMF_API_v33),
                  "APMF_API_v34's first slot must start right after the v33 prefix");
    static_assert(offsetof(APMF_API::APMF_API_v34, GetAttackMixState) == sizeof(APMF_API::APMF_API_v33) + sizeof(void*),
                  "APMF_API_v34's second slot follows the first");
    static_assert(sizeof(APMF_API::APMF_API_v34) == sizeof(APMF_API::APMF_API_v33) + 2 * sizeof(void*),
                  "APMF_API_v34 = the v33 prefix plus exactly two function pointers");

    // ABI v35 (the claim dry run) appends ONE slot to the v34 prefix, so the object is now an APMF_API_v35 and
    // `abiVersion` reports 35. Same two-form proof.
    static_assert(offsetof(APMF_API::APMF_API_v35, CanServe) == sizeof(APMF_API::APMF_API_v34),
                  "APMF_API_v35's slot must start right after the v34 prefix");
    static_assert(sizeof(APMF_API::APMF_API_v35) == sizeof(APMF_API::APMF_API_v34) + sizeof(void*),
                  "APMF_API_v35 = the v34 prefix plus exactly one function pointer");

    // ABI v36 (ch.29 projectile aim) appends ONE slot to the v35 prefix, so the object is now an APMF_API_v36 and
    // `abiVersion` reports 36. Same two-form proof.
    static_assert(offsetof(APMF_API::APMF_API_v36, GetProjectileAimState) == sizeof(APMF_API::APMF_API_v35),
                  "APMF_API_v36's slot must start right after the v35 prefix");
    static_assert(sizeof(APMF_API::APMF_API_v36) == sizeof(APMF_API::APMF_API_v35) + sizeof(void*),
                  "APMF_API_v36 = the v35 prefix plus exactly one function pointer");

    // ABI v37 (ch.30 potion allowance) appends TWO slots to the v36 prefix, so the object is now an APMF_API_v37
    // and `abiVersion` reports 37. Same two-form proof.
    static_assert(offsetof(APMF_API::APMF_API_v37, SetPotionAllowance) == sizeof(APMF_API::APMF_API_v36),
                  "APMF_API_v37's first slot must start right after the v36 prefix");
    static_assert(offsetof(APMF_API::APMF_API_v37, GetPotionAllowanceState) == sizeof(APMF_API::APMF_API_v36) + sizeof(void*),
                  "APMF_API_v37's second slot follows the first");
    static_assert(sizeof(APMF_API::APMF_API_v37) == sizeof(APMF_API::APMF_API_v36) + 2 * sizeof(void*),
                  "APMF_API_v37 = the v36 prefix plus exactly two function pointers");

    // ABI v38 (ch.31 combat move) appends ONE slot to the v37 prefix, so the object is now an APMF_API_v38 and
    // `abiVersion` reports 38. Same two-form proof.
    static_assert(offsetof(APMF_API::APMF_API_v38, GetCombatMoveState) == sizeof(APMF_API::APMF_API_v37),
                  "APMF_API_v38's slot must start right after the v37 prefix");
    static_assert(sizeof(APMF_API::APMF_API_v38) == sizeof(APMF_API::APMF_API_v37) + sizeof(void*),
                  "APMF_API_v38 = the v37 prefix plus exactly one function pointer");

    // ABI v48 (ch.24 strict movement order) appends TWO slots to the v38 prefix (v39..v47 added none), so the object is
    // now an APMF_API_v48 and `abiVersion` reports 48. Same two-form proof.
    static_assert(offsetof(APMF_API::APMF_API_v48, SetMoveOrder) == sizeof(APMF_API::APMF_API_v38),
                  "APMF_API_v48's first slot must start right after the v38 prefix");
    static_assert(offsetof(APMF_API::APMF_API_v48, GetMoveOrderState) == sizeof(APMF_API::APMF_API_v38) + sizeof(void*),
                  "APMF_API_v48's second slot follows the first");
    static_assert(sizeof(APMF_API::APMF_API_v48) == sizeof(APMF_API::APMF_API_v38) + 2 * sizeof(void*),
                  "APMF_API_v48 = the v38 prefix plus exactly two function pointers");

    constexpr APMF_API::APMF_API_v48 g_api{
        {
        {
        {
        {
        {
        {
        {
        {
        {
        {
        {
        {
        {
        {
        {
        {
        {
        {
        {
            {
                {
                    {
                        {
                            APMF_API::kABIVersion,
                            &APMF_Request,
                            &APMF_Release,
                            &APMF_RequestEx,
                            &APMF_Repoint,
                            &APMF_SetSpellAllowList,
                        },
                        &APMF_RequestCast,
                    },
                    &APMF_GetCastProxy,
                    &APMF_IsClaimLive,
                },
                &APMF_SetEquipSet,
            },
            &APMF_SetEquipSetEx,
            &APMF_IsEquipAuthorityEnforced,
        },
        &APMF_SetEquipScope,
        },
        &APMF_FindEmptySpace,
        &APMF_FindHostilesInSpace,
        },
        &APMF_GetTravelLegState,
        },
        &APMF_GetLineOfSight,
        &APMF_SenseActor,
        },
        &APMF_GetCombatApproachState,
        },
        &APMF_SetEquipPreference,
        &APMF_GetEquipPreferenceState,
        },
        &APMF_GetIdleState,
        },
        &APMF_GetSubstrateState,
        },
        &APMF_IsSubstrateAvailable,
        },
        &APMF_GetPlaceState,
        },
        &APMF_GetClientFacetPriority,
        },
        &APMF_GetClaimEndReason,
        },
        &APMF_SetEquipDenyItems,
        &APMF_GetEquipPreferenceItemState,
        },
        &APMF_SetAttackMix,
        &APMF_GetAttackMixState,
        },
        &APMF_CanServe,
        },
        &APMF_GetProjectileAimState,
        },
        &APMF_SetPotionAllowance,
        &APMF_GetPotionAllowanceState,
        },
        &APMF_GetCombatMoveState,
        },
        &APMF_SetMoveOrder,
        &APMF_GetMoveOrderState,
    };

}

// Exported, undecorated (extern "C"). A client does
// GetProcAddress(GetModuleHandleA("APMF.dll"), "APMF_GetInterface"). Returns the
// base type; a v2 client checks p->abiVersion and casts up to APMF_API_v2*.
extern "C" __declspec(dllexport) const APMF_API::APMF_API_v1* APMF_GetInterface(std::uint32_t abiVersion) {
    try {
        if (abiVersion > APMF_API::kABIVersion) {
            // Name the running APMF and the one the client needs (SEV-3 F4): with
            // this null every channel the client would use stays off, and the only
            // diagnosis a user gets is this line.
            const auto* self = SKSE::PluginDeclaration::GetSingleton();
            spdlog::warn("[api] APMF_GetInterface: client wants ABI v{} but this APMF ({}) implements v{} -- returning "
                         "null, so EVERY facet that client would claim stays off. The client needs APMF {} or newer "
                         "(the first release implementing ABI v{}).",
                         abiVersion, self ? self->GetVersion().string(".") : "version unknown", APMF_API::kABIVersion,
                         MinReleaseForAbi(abiVersion), abiVersion);
            return nullptr;   // we cannot satisfy a newer contract than we implement
        }
        spdlog::info("[api] APMF_GetInterface: handed v{} interface to a client (requested v{}).",
                     APMF_API::kABIVersion, abiVersion);
        // Hand back the base-type view of the newest struct; every shipped revision
        // shares v1's identical initial sequence, so this is layout-safe.
        return reinterpret_cast<const APMF_API::APMF_API_v1*>(&g_api);
    } catch (...) {
        return nullptr;   // an spdlog throw must not unwind into the client
    }
}
