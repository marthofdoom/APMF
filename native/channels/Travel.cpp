#include "PCH.h"
#include "core/CombatOps.h"   // #4a: no read through a controller a queued Harbinger StopCombat may free
#include "core/Allowance.h"   // SeatVerified(): the mit-3.7 F1 self-check gate (ABI v12 gate probe)
#include "core/Clock.h"
#include "core/ControlMap.h"
#include "core/Log.h"
#include "core/MainThread.h"
#include "core/PackageData.h"
#include "core/PositionCast.h"   // ABI v11: PlaceMarker / DeleteMarker for kTravel_ToPosition legs
#include "core/Registry.h"
#include "core/Sources.h"
#include "channels/CombatSubstrate.h"   // Suppressing(): a substrate hold is not a fight
#include "channels/Travel.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>

// Win32 INI reader, declared by hand (the PCH does not pull in <Windows.h>) --
// the same one-line import core/Input.cpp, core/ActionGate.cpp and
// core/NonAliasProbe.cpp already use.
extern "C" __declspec(dllimport) unsigned long __stdcall GetPrivateProfileIntA(
    const char* lpAppName, const char* lpKeyName, int nDefault, const char* lpFileName);

// ============================================================================
// Channel 19 -- TRAVEL (kIntent_Travel, ABI v10, marth 2026-09-22).
//
// THE CONTRACT, in marth's own words: "it goes to the target 50-100u from it. And
// combat interrupts and cancels the movement. That's all."
//
// A client claims kIntent_Travel naming a DESTINATION. APMF walks the claimed
// actor to it and lets go the moment the actor is in combat. That is the entire
// feature. Move-to-a-place is a staple, not a niche: the hotkey-hunt case below is
// one caller of it.
//
// ---------------------------------------------------------------------------
// WHAT A DESTINATION MAY BE, and what it may NOT -- all of it read off the engine
// ---------------------------------------------------------------------------
// `param.form` is ONE FormID and its record type decides which location kind is
// written. No new struct, no new field, no flag, and no ambiguity -- a FormID is
// exactly one kind of record.
//
//   * an object REFERENCE (REFR/ACHR, incl. an actor or an XMarker)
//         -> PackageLocation::Type::kNearReference (0), the ref's handle.
//            Arrival = distance to the ref <= the leg's radius.
//   * a CELL
//         -> PackageLocation::Type::kInCell (1), a pointer to the cell.
//            Arrival = the actor's PARENT CELL is that cell. Distance means nothing
//            for a cell, so the radius is not consulted for this kind (it is still
//            written, for symmetry; the engine's own in-cell path never reads it).
//
//   * a WORLD POINT (ABI v11, `kTravel_ToPosition`, `param.form` = 0, `param.pos`)
//         -> APMF places its OWN non-persistent XMarker at the point (the idiom
//            vanilla uses for "go to this spot") and the leg is an ordinary
//            REFERENCE leg to that marker. Nothing below changes for it except that
//            a marker never "dies". The marker's lifetime is the leg's: see
//            RetireMarkerLater and every EndLeg / Release / Compose path. This is
//            NOT Docs/INVARIANTS.md #0 action (e): no cast, no decision, only a
//            package destination.
//
// EVERYTHING ELSE IS REFUSED, and here is the evidence rather than an opinion.
// `PackageLocation::AllocateLocation` (vtable slot 1) switches on locType through a
// 13-entry jump table; both unpacked images were decoded, 2026-09-22 (SE fn
// 0x441BE0 / table 0x442194, AE fn 0x49C9E0 / table 0x49CF94), and every case body
// is instruction-for-instruction identical across the two runtimes:
//
//   0 kNearReference             4-byte handle read       -> SUPPORTED
//   1 kInCell                    8-byte pointer read      -> SUPPORTED
//   2 kNearPackageStartLocation  reads the CONTEXT only, no payload. Not a
//                                destination a client can name. REFUSED.
//   3 kNearEditorLocation        loads three CONSTANT floats from .rdata; it never
//                                reads this struct for coordinates, and our
//                                generated record has no editor location. REFUSED.
//   4 kObjectID, 5 kObjectType, 7 kAtPackagelocation
//                                the jump table sends all three STRAIGHT TO THE
//                                EPILOGUE -- the engine does not implement them
//                                here at all. REFUSED, with proof.
//   6 kNearLinkedReference       8-byte KEYWORD pointer; resolves against the
//                                ACTOR's own linked ref. The client is not naming a
//                                destination, APMF would be choosing one. REFUSED.
//   8/9 kAlias_*                 a 4-byte ALIAS INDEX resolved against the OWNING
//                                QUEST's alias machinery. Our record carries no
//                                QNAM, and giving it one would hijack that quest.
//                                REFUSED.
//   12 kNearSelf                 reads the actor only, no payload. "Stay put" is
//                                ch.1's facet, not travel's. REFUSED.
//
// AN EXPLICIT WORLD POSITION IS NOT EXPRESSIBLE AT ALL -- this is a hard NOT FOUND,
// proven three ways, not a decision:
//   (a) `PackageLocation` is 0x18 bytes: vptr, locType, rad, and an 8-byte union of
//       `TESForm*` / `ObjectRefHandle`. There is no coordinate storage anywhere in
//       it.
//   (b) the on-disk PLDT subrecord is 12 bytes -- type, data, radius -- in ALL 1988
//       vanilla instances of the Travel template in Skyrim.esm. No vanilla record
//       carries coordinates in a package location either.
//   (c) no case in the switch above reads coordinates out of the struct.
// Vanilla's own idiom for "go to this spot" is to place an XMarker and point at the
// REFERENCE -- which is case 0, already supported. So a client that wants a point
// passes a marker ref. A claim carrying `param.posX/posY/posZ` is REFUSED with that
// message rather than silently reinterpreted.
//
// WHAT PROBLEM IT SOLVES. A third-party "hotkey sends my teammates at that enemy"
// plugin failed on ABI v9 because nothing in the public API moves an NPC to
// somewhere: ch.6 only records who owns the combat-target facet, and ch.9 offers a
// package the CLIENT has to ship in its own plugin. Their plugin fell back to
// calling the engine's start-combat function on a timer, which makes an actor
// search and pace rather than charge, because the engine will not path anyone to a
// foe they have never detected. Travel is the missing verb.
//
// ---------------------------------------------------------------------------
// ONE INTENT, ONE FACET -- ch.19 DOES NOT COMPOSE OTHER INTENTS
// ---------------------------------------------------------------------------
// marth, 2026-09-22: "We should avoid combining intents anyway." An earlier cut of
// this channel filed an internal ch.6 `kIntent_CombatTarget` claim on the client's
// behalf. **That is gone.** A client that wants the combat-target facet arbitrated
// claims `kIntent_CombatTarget` itself -- which is exactly what the third-party
// plugin already did. Intents stay orthogonal: ch.19 owns movement-to-a-place and
// nothing else.
//
// The ONE internal claim that remains is a ch.9 `kIntent_OfferPackage` claim, and
// it is NOT a composed client intent -- it is the IMPLEMENTATION of travel. The
// only way to move an NPC natively is to give the engine a package, so the package
// offer is to travel what a vtable write is to a deny: mechanism, not meaning. It
// is filed at the ch.19 claim's own basis so that arbitration stays honest (see
// RefileOffer), and a client never sees it.
//
// ---------------------------------------------------------------------------
// WHAT IT DOES, AND THE SHORT LIST OF WHAT IT DOES NOT
// ---------------------------------------------------------------------------
// DOES: point an APMF-OWNED Travel package (Data/APMF.esl, one record per
// concurrent leg) at the destination via its "Place to Travel" Location input
// (core/PackageData.cpp), offer it through ch.9's proven 0x49 redirect + the posted
// EvaluatePackage nudge, and END the leg on ARRIVAL, on the ACTOR ENTERING COMBAT,
// on the destination going away, or (ABI v12) BLOCKED: the engine holding the actor in
// its own Movement Blocked package for kBlockedEndMs. Every end is recorded as a
// TravelLegState a client reads with APMF_API_v12::GetTravelLegState, because the
// client's claim outlives the leg.
//
// A CELL LEG HOLDS AFTER ARRIVAL (marth 2026-10-20: "mfo claims need to hold for the
// duration of the mfo event"; field: Markarth inn doors). Arrival in a destination CELL
// keeps the offer and its package slot: the travel package stands at its destination
// (the engine's DONE procedure, read off the disassembly at HoldAtCell) and the actor
// stays in the cell until the client Releases or Repoints. A REFERENCE leg still ends
// and drops its offer on arrival. An UNLOADED actor is not "gone": a living actor whose
// handle resolves keeps its leg (crossing a load door into an interior the player is not
// in unloads him at once), so only death or an unresolvable actor ends a leg as
// kLeg_ActorGone.
//
// A FAILED LEG HOLDS TOO (2026-10-26, see HoldAfterFailure): a BLOCKED or STUCK end records
// its state but keeps the offer and slot while the client's claim stands, so the actor is
// never handed back to his own package under a live claim; Release or Repoint end it. A
// ref leg whose package the engine ends OUTSIDE the radius (DONE-WHILE-WALKING) is
// re-issued on a fresh slot, at most kDoneRestartMax times, then ends STUCK at once.
//
// DOES NOT: claim the target (no ch.6), enter combat (no `StartCombat`), pin a
// combat target (no 0xE4 seat), or fake perception of any kind. There is NO
// line-of-sight test and NO detection test -- an earlier cut had both, and ending
// on line of sight was actively wrong: LOS is GEOMETRY, and an actor beside the
// player with a clear view of an enemy across the room has line of sight to a foe
// the engine has not detected, which is precisely the send-them-at-that-enemy case,
// so the leg ended on the first poll before the actor had moved. Detection went
// with it because `RequestDetectionLevel` is an UNOBSERVED path for this project
// (CLAUDE.md principle 5) and the contract does not mention perception at all.
//
// `Docs/INVARIANTS.md #0` is UNTOUCHED by this channel, and needs no amendment:
// travel calls no decision-generating engine function.
//
// ---------------------------------------------------------------------------
// THREADING -- every line in this file is on the confirmed-main seat
// ---------------------------------------------------------------------------
// `Engage`/`OnOwnerChanged`/`Release` run inside `ControlMap::Drain`'s apply loop,
// which runs on the PlayerCharacter 0xAD seat. `Poll()` runs on that same seat,
// later in the same `Arbiter::OncePerFrame`. Every deferred step goes through
// `mainthread::Post`, whose `Pump()` is also that seat. So `g_legs` and
// `g_slotOwner` are touched by exactly one thread and need no lock.
//
// ABI v12 adds exactly two cross-thread structures, each behind its own mutex and
// never holding it across an engine call: the leg-state mirror `g_state` (written here,
// read by any client thread through GetTravelLegState) and the gate-probe watch list
// `g_watches` (written here, read by the OpenClose / Activate event sinks, which run on
// whatever thread the engine sends those events from). The sinks read only plain
// fields of the event's own reference and hand every engine call (GetOpenState, form
// lookups) to `mainthread::Post`.
//
// `Channel::Tick` is deliberately NOT overridden. Tick runs from the *Character*
// 0xAD seat, which is field-proven multi-threaded (core/Hook.cpp's [threadcheck]),
// and the monitor resolves actor handles and makes engine calls. The monitor lives
// on OncePerFrame instead. It is also NOT a re-assert (Channel.h: "a re-assert loop
// is a FAILED block"): it never re-offers anything, it only decides when a leg is
// OVER.
//
// ---------------------------------------------------------------------------
// ORDERING -- why every ControlMap write is POSTED
// ---------------------------------------------------------------------------
// Channel.h forbids writing to the ControlMap from a lifecycle call, because those
// calls run BEFORE `Drain` publishes the new snapshot. This channel's job is to
// make one more claim, so every one of them is posted through `mainthread::Post`
// and runs one hop PAST that Publish -- the same idiom, for the same reason, that
// ch.9's own nudge uses (INVARIANTS #20). Each posted task RE-VALIDATES the ch.19
// claim it was posted for against the now-published snapshot and drops itself if
// the state moved.
// ============================================================================

// TESPackageEvent: CommonLibSSE-NG only FORWARD-declares it (ScriptEventSourceHolder.h), so the
// payload is defined here, READ OFF THE DISASSEMBLY (2026-10-21), not assumed. THREE senders build it on
// the stack and hand it to the ScriptEventSourceHolder+0x948 source (1.6.1170 0x6EABDD end, 0x6EA8AF begin;
// 1.5.97 0x65804D end; 1.7.104 0x6FD79D end; Docs/VERIFIED-ADDRESSES.md has the table):
//     +0x00  NiPointer<TESObjectREFR>  (the actor's reference; HELD across the send, so the raw
//                                       pointer read here is alive for the whole callback)
//     +0x08  FormID                    = [package + 0x14], the package's form id
//     +0x0C  uint32                    type: 0 = Start, 1 = End (OnPackageEnd), 2 = Change
// An evaluation that REPLACES the package sends type 2 (Change), not End. Verified on 1.6.1170, 1.5.97 and
// 1.7.104 (VM sink type switches 0x9C6430 / 0x9280E0 / 0x9DDE22).
namespace RE {
    struct TESPackageEvent {
        TESObjectREFR* actor;
        FormID         package;
        std::uint32_t  type;
    };
    static_assert(sizeof(TESPackageEvent) == 0x10);
    static_assert(offsetof(TESPackageEvent, package) == 0x08 && offsetof(TESPackageEvent, type) == 0x0C);
}

namespace {

    using apmf::log::Hex;

    // ---- Shipped plugin + its FROZEN FormID band (APMF_GenerateESL.py) ----
    constexpr const char* kPlugin        = "APMF.esl";
    constexpr RE::FormID  kTravelPkgBase = 0x800;   // APMF_TravelPackage0
    // One package record per CONCURRENT leg. The Location input lives on the
    // RECORD, not on the actor, so two actors walking to two different places need
    // two records -- the same reason MFO ships four loot-travel records. Eight is
    // generous for a party-scale client and costs 8 PACK records in a 2.5 KB
    // plugin; past it the leg is REFUSED and logged loudly (never silently shared,
    // which would send both actors to one destination).
    constexpr std::size_t kTravelSlots = 8;

    // THE ARRIVAL RADIUS. marth's contract is "it goes to the target 50-100u from
    // it", so the default is the middle of that band. A client may pass its own in
    // `param.fval`; it is CLAMPED to [kMinRadiusUnits, kMaxRadiusUnits] and the
    // clamp is LOGGED, never applied silently.
    //
    // The same number is written into the package record's own Location radius for
    // this leg (core/PackageData.cpp SetTravelTarget writes `loc->rad`), so the
    // engine's own package stop and APMF's arrival test fire at the same distance
    // and cannot drift apart. The record's AUTHORED radius is only a placeholder --
    // it is overwritten before the package is ever offered, and if that write is
    // declined the leg is refused outright rather than offered with a stale one.
    // **The DLL's own test is the AUTHORITY** for ending the leg: it is what
    // releases the ch.9 claim; the record's radius only decides where the engine
    // parks the actor.
    //
    // Bounds: below ~50u an actor cannot reliably reach the point (bodies,
    // furniture and the destination's own collision), and above 512u "arrived"
    // stops meaning anything for the hand-off this exists to make.
    constexpr float kDefaultRadiusUnits = 75.0f;
    constexpr float kMinRadiusUnits     = 50.0f;
    constexpr float kMaxRadiusUnits     = 512.0f;

    // How often the monitor evaluates. It does one distance compare and one virtual
    // `IsInCombat()` per live leg -- at most kTravelSlots of each, four times a
    // second. Far finer than a travel leg needs, and cheap.
    constexpr std::uint64_t kPollPeriodMs = 250;

    // A SAFETY NET, not a feature budget (CLAUDE.md principle 9: size a deadline
    // from the real cadence, never from a guess). A leg that has not arrived, not
    // been cancelled by combat, and not lost its destination in two minutes is STUCK
    // -- unreachable destination, blocked navmesh, an outranking package we are
    // losing. Two minutes is far longer than any legitimate cross-cell travel we
    // expect to see, so it cannot cut a live leg short. When it fires the leg is
    // dropped and the reason is logged as a FAILURE, loudly and by name -- it is not
    // retried and it is not hidden (principle 7).
    // ABI v30 (review F1 of c206088): a kTravel_CrossCells leg is NOT timed from its start. A walk through
    // several load doors to a vendor can legitimately take longer than two minutes, so a flagged leg's net
    // fires kLegMaxMs after its last PROGRESS (Leg::xProgressMs): the actor changed parent cell, closed the
    // same-space distance by kXProgressUnits on its best so far, or is waiting for an unloaded destination.
    // An unflagged leg is timed from its start exactly as before.
    constexpr std::uint64_t kLegMaxMs = 120000;
    constexpr float         kXProgressUnits = 128.0f;

    // DONE-WHILE-WALKING RESTARTS (2026-10-26, field: LoreRim v2.7.2, Sven / Auri at a moving vendor). When the
    // engine ends a ref leg's own package OUTSIDE the arrival radius (the destination moved after the engine's
    // last path target, or the engine's stop fired short), the package stays current in DONE and the actor
    // stands (HoldAtCell's note) until the safety net. The leg is instead RE-ISSUED on a FRESH slot
    // (StartOnFreshSlot, the fresh-slot re-point path) on the next poll that still fails the arrival test, so
    // the engine meets a DIFFERENT package and paths again to the destination's CURRENT position. At most
    // kDoneRestartMax restarts per client-composed leg (reset by Compose, never by a restart); the next DONE
    // outside the radius ends the leg STUCK at once, with the DONE text, instead of standing out kLegMaxMs.
    constexpr std::uint32_t kDoneRestartMax = 3;

    // ABI v12: THE BLOCKED END. The engine answers "this actor cannot move along its
    // path" by running a runtime package of type 36, Movement Blocked
    // (PACKAGE_PROCEDURE_TYPE::kMovementBlocked). The type is PACKAGE_DATA::packType,
    // TESPackage+0x24; the engine's own name lookup (TESPackage vfunc 0x39,
    // GetObjectTypeName) is `movsx rax, byte [rcx+0x24]` into a string table whose entry
    // 36 is "Movement Blocked" -- read on BOTH images (1.6.1170 fn 0x496D50 / table
    // 0x200F670, 1.5.97 fn 0x43B790 / table 0x1DEC060). It is that exact label APMF's
    // [obs] line prints, which is how the field freezes were seen.
    //
    // SIZED FROM THE FIELD (deck 2026-09-24, design doc section 4): healthy legs show a
    // Movement Blocked blip of about one [obs] sample (the ~1 s observability cadence)
    // and then arrive; a lever portcullis held two followers in it for 39-45 s. Three
    // seconds of Movement Blocked in RUNNING game time (see kMbMaxStepMs for the clock and
    // its one-missed-poll tolerance) is therefore above every healthy blip seen
    // and ends a real freeze about 40 s sooner than the two-minute stuck net. It is not a
    // deny and not a fight with the engine: the engine's collision answer is observed and
    // the leg is ended as BLOCKED, so the client can decide.
    constexpr std::uint64_t kBlockedEndMs = 3000;

    // THE BLOCKED CLOCK COUNTS RUNNING GAME TIME, NOT THE WALL CLOCK (review F1). Poll runs
    // from the player's update, which does not run while a menu pauses the game, so a wall
    // clock would turn a 1 s blip plus 3 s in the inventory into a false BLOCKED on the
    // first poll after the menu closes. Instead each poll that sees Movement Blocked adds
    // the time since this leg's previous poll, CAPPED at kMbMaxStepMs (two poll periods):
    // a paused stretch contributes at most one capped step, while a real 60 fps game polls
    // every 250 ms and adds that in full. A frame rate so low that polls are > 500 ms
    // apart only makes the end LATER (a floor, never an early end; principle 9).
    // ONE non-Movement-Blocked poll inside a run is TOLERATED (review F6): a flicker of the
    // running package shorter than a poll must not restart a real gate's clock; a second
    // consecutive miss ends the run. A healthy ~1 s blip therefore accrues ~0.75-1 s and is
    // then cleared by two clean polls.
    constexpr std::uint64_t kMbMaxStepMs = 2 * kPollPeriodMs;

    // THE BLOCKER CHECK (review F3, marth 2026-09-24: "do a directional proximity check to
    // see if its another follower, or the player, or an NPC"). At the BLOCKED verdict the
    // nearest live actor IN FRONT of the stalled actor is looked for: centre-to-centre
    // within kBlockerReach on the ground plane, |dz| <= kBlockerMaxDz, and inside a cone of
    // +-kBlockerHalfAngleDeg around EITHER the actor's facing (data.angle.z; Skyrim's
    // forward is (sin z, cos z)) OR the straight bearing to the destination. Why these
    // numbers (an engineering choice, sized to be observed in the field, not an engine
    // constant): a humanoid's collision capsule is a few tens of units across, so two
    // bodies in contact stand well under 100u apart; the engine's avoidance gives up with
    // some room to spare; 192u covers "right in front" plus the body behind it without
    // reaching into the next room. The two cones exist because an actor stuck while turning
    // may face along the path while the blocker stands toward the goal, or the reverse.
    // One floor of height (128u) keeps an actor on a balcony above out of it.
    constexpr float kBlockerReach        = 192.0f;
    constexpr float kBlockerMaxDz        = 128.0f;
    constexpr float kBlockerHalfAngleDeg = 60.0f;
    // Clamp a client-supplied radius, saying so when it lands outside the band.
    float ClampRadius(RE::FormID a_id, float a_requested) {
        if (a_requested <= 0.0f) return kDefaultRadiusUnits;   // 0 == "use the default"
        if (a_requested < kMinRadiusUnits || a_requested > kMaxRadiusUnits) {
            const float clamped = a_requested < kMinRadiusUnits ? kMinRadiusUnits : kMaxRadiusUnits;
            spdlog::warn("[travel] 0x{} requested arrival radius {} is outside [{}, {}] -- CLAMPED to {}.",
                         Hex(a_id), a_requested, kMinRadiusUnits, kMaxRadiusUnits, clamped);
            return clamped;
        }
        return a_requested;
    }

    // ---- Install state (written once at kDataLoaded, read from any thread) ----
    std::atomic<bool>        g_installed{ false };
    // Atomic for the same reason core/EquipSink.cpp's twin is: ControlMap's
    // synchronous refusal reads it from whatever thread the client called RequestEx
    // on, while Install writes it on the game thread.
    std::atomic<const char*> g_notInstalledReason{ "not yet initialized (before kDataLoaded)" };
    RE::TESPackage*          g_pkg[kTravelSlots]{};

    // ABI v12 GAIT. The AUTHORED speed of each package record (APMF_GenerateESL.py writes
    // PKDT flags 0x2000 + byte 6 = 2, Run), captured at Install, so a leg WITHOUT
    // kTravel_SpeedSet walks at exactly what was authored even when the same record's
    // previous leg declared another gait. `g_gaitVerified` = the running build is one the
    // speed path was read on (1.6.1170 / 1.5.97); anything else leaves the record alone
    // and says so.
    bool                     g_authoredPrefSpeed[kTravelSlots]{};
    std::uint8_t             g_authoredSpeed[kTravelSlots]{};
    bool                     g_gaitVerified = false;

    // ---- Per-leg state. GAME THREAD ONLY (see the threading note). ----
    // Which kind of destination `destId` names. Decided ONCE, at claim time, from
    // the form's own record type -- never re-inferred later.
    enum class DestKind { kRef, kCell };

    struct Leg {
        RE::ActorHandle       actorHandle{};
        RE::FormID            destId   = 0;
        DestKind              destKind = DestKind::kRef;
        RE::ObjectRefHandle   destHandle{};   // kRef only: a REFERENCE, not necessarily an actor
        float                 radius = kDefaultRadiusUnits;
        std::uint32_t         flags  = 0;
        float                 basis  = 0.0f;
        int                   slot   = -1;                          // -1 == no package slot held
        APMF_API::Handle      hPackage = APMF_API::kInvalidHandle;  // the INTERNAL ch.9 offer
        // The basis the ch.9 offer was actually FILED at. A claim's basis is
        // IMMUTABLE once applied (`ApplyRepoint` updates the param and nothing
        // else), so when the ch.19 winner changes and the new owner's basis differs,
        // the offer does NOT follow by itself -- it has to be re-filed. See Compose.
        float                 basisPackage = 0.0f;
        bool                  legLive = false;
        std::uint64_t         legStartedMs = 0;
        // Was the destination ALIVE when it was targeted (engage or re-point)? Only
        // then does its death end the leg ("the destination died during travel"). A
        // destination already dead at target time is a corpse to walk to (MFO's loot
        // legs), so its deadness never ends the leg. Sampled in Compose, reset on
        // every re-point. False for a cell and until Compose has sampled it.
        bool                  destAliveAtTarget = false;

        // ABI v11 position legs (kTravel_ToPosition). `point` is what the client
        // declared; `marker` is APMF's XMarker for the point `markerPoint` (the two
        // differ only between a Repoint and the Compose that replaces the marker).
        // While a marker exists, destHandle/destId name it. APMF owns the marker and
        // deletes it when the leg ends for any reason.
        bool                  toPosition = false;
        RE::NiPoint3          point{};
        RE::ObjectRefHandle   marker{};
        RE::FormID            markerId = 0;
        RE::NiPoint3          markerPoint{};

        // ABI v12 BLOCKED clock (see kBlockedEndMs / Poll). `mbAccumMs` = Movement
        // Blocked time accumulated over RUNNING polls in the current run (0 = not
        // blocked); `mbLastPollMs` = when Poll last evaluated this leg; `mbMissed` = the
        // previous poll of a run did not see MB (one such poll is tolerated). All reset
        // by ResetBlockedClock at every leg start, re-point and end. `gaitLogged` = the
        // one passive [travel-gait] line for this leg has been written. `ownerHandle` =
        // the winning ch.19 claim's handle when this leg was last composed (reported as
        // APMF_TravelLegInfo::ownerHandle; 0 until the first Compose).
        std::uint32_t         mbAccumMs    = 0;
        std::uint64_t         mbLastPollMs = 0;
        bool                  mbRun        = false;   // a Movement Blocked run is being timed
        bool                  mbMissed     = false;
        bool                  gaitLogged   = false;
        bool                  substrateLogged = false;   // the one "substrate-held, not combat" line per leg
        APMF_API::Handle      ownerHandle  = APMF_API::kInvalidHandle;

        // THE CELL HOLD (2026-10-20, see HoldAtCell). `held` = a CELL leg ARRIVED and keeps
        // its ch.9 offer and slot (legLive stays true) until the client releases or re-points;
        // Poll then ends it only on the actor's death or loss. `heldOutside` = a held actor was
        // last seen outside the destination cell (one line per departure, never an action).
        // `unloadedLogged` = the one "actor unloaded, leg continues" line for this unload.
        bool                  held           = false;
        bool                  heldOutside    = false;
        bool                  unloadedLogged = false;
        bool                  heldRef        = false;   // ABI v30: `held` came from a CROSS-CELL ref arrival (HoldAtRef)
        // FAILURE HOLD (2026-10-26, see HoldAfterFailure): `held` came from a BLOCKED or STUCK end. The offer and
        // slot stay while the client's claim stands; the state reads kLeg_Blocked / kLeg_StuckTimeout.
        bool                  heldFailed     = false;

        // FRESH-SLOT RE-POINT (2026-10-21). OnOwnerChanged sets this when a Repoint names a
        // DIFFERENT destination than the one the leg was last composed for (form id, kind, or
        // point). ComposeLeg consumes it: a LIVE leg whose destination changed runs on a fresh
        // slot exactly like a held one, because rewriting the Location of a package the engine
        // already holds as current keeps the SAME package without a restart (HoldAtCell's note).
        // Sticky across two Repoints before one Compose; cleared when Compose has run.
        bool                  destChanged    = false;

        // DONE-WHILE-WALKING (passive diagnostic, 2026-10-21): the engine sent OnPackageEnd for
        // this leg's package while the actor was still outside the arrival radius (PackageEndSink).
        // Logged once per leg; the STUCK end then names this case. `doneDist` = distance at the poll
        // that saw it. Reset at every leg start and in-place re-point.
        bool                  doneWhileWalking = false;
        float                 doneDist         = 0.0f;
        // How many times this client-composed leg was re-issued on a fresh slot after a DONE-WHILE-WALKING
        // (kDoneRestartMax). Reset by ComposeLeg (engage / re-point), NOT by StartLeg: a restart keeps counting.
        std::uint32_t         doneRestarts     = 0;
        // Where the destination stood when THIS leg (or restart) started (review F2 of 42b0e2b): a DONE restart
        // runs only if the destination has since moved at least as far as the actor is outside the radius.
        // Set by StartLeg for a ref leg whose destination resolves; `destPosValid` false otherwise.
        RE::NiPoint3          destPosAtStart{};
        bool                  destPosValid     = false;

        // CROSS-CELL legs (ABI v30, kTravel_CrossCells; see CrossCells / XArrival). Passive log state only:
        // the parent cells last logged for the actor and the destination (0 = not logged yet), and the one
        // "waiting for the destination to load" line per wait. Reset at every leg start and in-place re-point.
        RE::FormID            xActorCell  = 0;
        RE::FormID            xDestCell   = 0;
        bool                  xWaitLogged = false;
        // The PROGRESS clock of a cross-cell leg (review F1 of c206088): the stuck net of a flagged leg fires
        // kLegMaxMs after the last progress, not after the start. Progress = the ACTOR's parent cell changed
        // (which also re-bases `xBestDist`), the same-space distance beat `xBestDist` by kXProgressUnits, or
        // arrival is waiting for an unloaded destination (XArrive::kWait). Reset with the log state above.
        std::uint64_t         xProgressMs = 0;
        float                 xBestDist   = std::numeric_limits<float>::max();
    };

    // ABI v30: does this leg run the cross-cell rules? A FORM reference destination whose claim set
    // kTravel_CrossCells. A cell leg already arrives by cell and holds; a kTravel_ToPosition leg's marker is
    // placed in the actor's own space, so the bit means nothing there (Engage logs that it is ignored).
    static_assert(APMF_API::kTravel_CrossCells == 0x20u &&
                      (APMF_API::kTravel_CrossCells &
                       (APMF_API::kTravel_ReleaseOnTargetDead | APMF_API::kTravel_ToPosition | APMF_API::kTravel_SpeedSet |
                        APMF_API::kTravel_SpeedMask)) == 0,
                  "kTravel_CrossCells is bit 5, clear of every earlier TravelFlags bit (append-only)");
    bool CrossCells(const Leg& a_leg) {
        return a_leg.destKind == DestKind::kRef && !a_leg.toPosition &&
               (a_leg.flags & APMF_API::kTravel_CrossCells) != 0;
    }

    void ResetCrossCellLog(Leg& a_leg) {
        a_leg.xActorCell  = 0;
        a_leg.xDestCell   = 0;
        a_leg.xWaitLogged = false;
        a_leg.xProgressMs = apmf::clock::MonotonicMs();   // a start or re-point is the first progress
        a_leg.xBestDist   = std::numeric_limits<float>::max();
    }

    void ResetBlockedClock(Leg& a_leg) {
        a_leg.mbAccumMs    = 0;
        a_leg.mbLastPollMs = 0;
        a_leg.mbRun        = false;
        a_leg.mbMissed     = false;
    }

    std::unordered_map<RE::FormID, Leg> g_legs;
    RE::FormID                          g_slotOwner[kTravelSlots]{};   // 0 == free
    std::atomic<std::uint32_t>          g_legCount{ 0 };               // Poll's relaxed pre-gate
    std::uint64_t                       g_lastPollMs = 0;
    // Which package records were last pointed at an APMF marker (ABI v11). Read at the
    // load boundary (ResetAll), where the record would otherwise keep a handle to a
    // marker from the world being replaced.
    // The marker FormID each record was last pointed at (0 = not a marker).
    RE::FormID                          g_slotMarkerId[kTravelSlots]{};

    // ---- ABI v12: the LEG-STATE MIRROR (APMF_API_v12::GetTravelLegState) -----------
    // g_legs is game-thread-only and must stay lock-free, so the any-thread read gets its
    // own small record per actor, written by the game-thread paths below at every state
    // change and read by GetLegState under `g_stateMx`. Nothing but these records is under
    // the mutex, and nothing is called while it is held, so it cannot deadlock or stall a
    // frame. Cleared at the load boundary (ResetAll); bounded by the actors that have
    // travelled since the last load.
    struct LegStateRec {
        std::uint32_t state     = APMF_API::kLeg_None;
        RE::FormID    destForm  = 0;
        RE::NiPoint3  point{};
        std::uint64_t sinceMs   = 0;
        std::uint32_t seq       = 0;
        RE::NiPoint3  stall{};
        std::uint32_t blockedMs = 0;
        std::uint32_t speed     = 0xFFFFFFFFu;
        std::uint32_t owner     = 0;
        RE::FormID    blocker   = 0;
        std::uint32_t blockerKind = APMF_API::kBlocker_None;
    };
    std::mutex                                  g_stateMx;
    std::unordered_map<RE::FormID, LegStateRec> g_state;   // guarded by g_stateMx
    // One stamp counter for every record, NEVER reset while the game runs (ResetAll
    // clears the records, not this), so a `seq` a client cached before a load can never
    // equal one issued after it (review F5). Guarded by g_stateMx.
    std::uint32_t                               g_seqCounter = 0;

    // What a BLOCKED end carries into the mirror (kLeg_Blocked only).
    struct BlockInfo {
        RE::NiPoint3  stall{};
        std::uint32_t ms          = 0;
        RE::FormID    blocker     = 0;
        std::uint32_t blockerKind = APMF_API::kBlocker_None;
    };

    const char* LegStateName(std::uint32_t a_state) {
        switch (a_state) {
        case APMF_API::kLeg_None:            return "none";
        case APMF_API::kLeg_Pending:         return "pending";
        case APMF_API::kLeg_Walking:         return "walking";
        case APMF_API::kLeg_Arrived:         return "arrived";
        case APMF_API::kLeg_Blocked:         return "BLOCKED";
        case APMF_API::kLeg_CombatCancelled: return "combat-cancelled";
        case APMF_API::kLeg_DestGone:        return "destination-gone";
        case APMF_API::kLeg_StuckTimeout:    return "stuck-timeout";
        case APMF_API::kLeg_ActorGone:       return "actor-gone";
        case APMF_API::kLeg_Failed:          return "failed";
        case APMF_API::kLeg_Released:        return "released";
        default:                             return "?";
        }
    }

    // The gait a leg's flags DECLARE (0..3), or 0xFFFFFFFF for none.
    std::uint32_t DeclaredSpeed(std::uint32_t a_flags) {
        if ((a_flags & APMF_API::kTravel_SpeedSet) == 0) return 0xFFFFFFFFu;
        return (a_flags & APMF_API::kTravel_SpeedMask) >> 3;
    }

    // Record a state change. GAME THREAD (every caller is). `a_speed` = what was written
    // into the record (0xFFFFFFFF = nothing written); pass the previous value to keep it.
    // `a_owner` = the ch.19 claim handle the state belongs to.
    void SetLegState(RE::FormID a_id, std::uint32_t a_state, RE::FormID a_destForm, const RE::NiPoint3& a_point,
                     std::uint32_t a_speed, APMF_API::Handle a_owner, const BlockInfo* a_block = nullptr) {
        std::uint32_t seq = 0;
        {
            std::lock_guard lk(g_stateMx);
            auto& r       = g_state[a_id];
            r.state       = a_state;
            r.destForm    = a_destForm;
            r.point       = a_point;
            r.sinceMs     = apmf::clock::MonotonicMs();
            r.seq         = ++g_seqCounter;
            r.stall       = a_block ? a_block->stall : RE::NiPoint3{};
            r.blockedMs   = a_block ? a_block->ms : 0;
            r.blocker     = a_block ? a_block->blocker : 0;
            r.blockerKind = a_block ? a_block->blockerKind : static_cast<std::uint32_t>(APMF_API::kBlocker_None);
            r.speed       = a_speed;
            r.owner       = a_owner;
            seq           = r.seq;
        }
        spdlog::info("[travel-state] 0x{} -> {} (seq {}, destination 0x{}, claim h={}).", Hex(a_id),
                     LegStateName(a_state), seq, Hex(a_destForm), a_owner);
    }

    // The speed field the mirror currently holds for `a_id` (0xFFFFFFFF if none).
    std::uint32_t MirroredSpeed(RE::FormID a_id) {
        std::lock_guard lk(g_stateMx);
        auto it = g_state.find(a_id);
        return it == g_state.end() ? 0xFFFFFFFFu : it->second.speed;
    }

    // SetLegState for a leg: a point leg reports its declared point and destForm 0 (its
    // destId is APMF's marker, a FormID the client never sees).
    void SetLegStateFor(RE::FormID a_id, const Leg& a_leg, std::uint32_t a_state, std::uint32_t a_speed,
                        const BlockInfo* a_block = nullptr) {
        SetLegState(a_id, a_state, a_leg.toPosition ? 0 : a_leg.destId,
                    a_leg.toPosition ? a_leg.point : RE::NiPoint3{}, a_speed, a_leg.ownerHandle, a_block);
    }

    // Point a FREE slot's record back at its authored placeholder (PlayerRef,
    // APMF_GenerateESL.py) if it still names `a_markerId`, so no record keeps a
    // handle to a marker APMF is deleting. A slot another leg already took has been
    // re-pointed by that leg (its id no longer matches) and is left alone. GAME THREAD.
    void UnpointSlotsAt(RE::FormID a_markerId, const char* a_why) {
        auto* player = RE::PlayerCharacter::GetSingleton();
        for (std::size_t i = 0; i < kTravelSlots; ++i) {
            if (a_markerId == 0 || g_slotMarkerId[i] != a_markerId) continue;
            if (g_slotOwner[i] != 0) continue;   // still a live leg's record; that leg re-points it
            g_slotMarkerId[i] = 0;
            const bool ok = g_pkg[i] && player &&
                            apmf::packagedata::SetTravelTarget(g_pkg[i], player, kDefaultRadiusUnits);
            if (ok) {
                spdlog::info("[travel] package slot {} pointed back at its placeholder (PlayerRef) -- it named marker "
                             "0x{} ({}).", i, Hex(a_markerId), a_why);
            } else {
                spdlog::error("[travel] package slot {} could NOT be pointed back at its placeholder (see the [pkgdata] "
                              "line) -- it keeps a handle to deleted marker 0x{} until its next leg re-points it; no "
                              "leg offers it before then.", i, Hex(a_markerId));
            }
        }
    }

    bool SamePoint(const RE::NiPoint3& a, const RE::NiPoint3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

    // Delete a leg's marker ONE HOP LATER. From every caller (Poll, which runs after
    // Pump; a posted Release/Compose, which run inside Pump) a Post lands on the next
    // frame's Pump, strictly after the Drain that applies the ch.9 offer release queued
    // beside it -- so the package is never still offered at a deleted marker. The
    // delete re-checks handle, FormID and base (poscast::DeleteMarker), so a recycled
    // 0xFF FormID is never touched. GAME THREAD.
    void RetireMarkerLater(RE::FormID a_id, RE::ObjectRefHandle a_marker, RE::FormID a_markerId, const char* a_why) {
        if (a_markerId == 0) return;
        // PostAfterDrain: this task's contract is the NEXT Drain (above), so the kSaveGame drain stops in front of it.
        apmf::mainthread::PostAfterDrain([a_id, a_marker, a_markerId, a_why] {
            // First take the marker out of every free package record, then delete it:
            // nothing of APMF's names it afterwards. (The slot was freed by a Post queued
            // BEFORE this one, so FIFO order makes it free here.)
            UnpointSlotsAt(a_markerId, a_why);
            if (const char* no = apmf::poscast::DeleteMarker(a_marker, a_markerId)) {
                spdlog::warn("[travel] 0x{} destination marker 0x{} NOT deleted ({}) -- {}.", Hex(a_id),
                             Hex(a_markerId), a_why, no);
            } else {
                spdlog::info("[travel] 0x{} destination marker 0x{} deleted ({}).", Hex(a_id), Hex(a_markerId),
                             a_why);
            }
        });
    }

    // Hand a leg's marker to RetireMarkerLater and forget it on the leg.
    void DropLegMarker(RE::FormID a_id, Leg& a_leg, const char* a_why) {
        if (a_leg.markerId == 0) return;
        RetireMarkerLater(a_id, a_leg.marker, a_leg.markerId, a_why);
        a_leg.marker   = {};
        a_leg.markerId = 0;
    }

    // ---- Slots ----------------------------------------------------------------

    // `a_current` = the package the actor is running RIGHT NOW (main thread). A slot whose package
    // is that one is skipped even when free: a fresh offer on the package the engine already holds
    // current keeps it without a restart (HoldAtCell's note), which is the stand-still the
    // fresh-slot re-point exists to avoid (review F1).
    int AcquireSlot(RE::FormID a_actor, const RE::TESPackage* a_current = nullptr) {
        for (std::size_t i = 0; i < kTravelSlots; ++i) {
            if (a_current && g_pkg[i] == a_current) continue;
            if (g_slotOwner[i] == 0) {
                g_slotOwner[i] = a_actor;
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    void FreeSlot(int a_slot) {
        if (a_slot >= 0 && static_cast<std::size_t>(a_slot) < kTravelSlots) g_slotOwner[a_slot] = 0;
    }

    // Release the internal ch.9 offer and give its package slot back -- IN THAT
    // ORDER, WITH A HOP BETWEEN THEM. This is the one piece of ordering in this file
    // that is not obvious, so it is spelled out.
    //
    // `EnqueueRelease` does not release anything; it queues an op that the NEXT
    // `ControlMap::Drain` applies. Until that Drain the ch.9 claim is still in the
    // PUBLISHED snapshot, so the 0x49 thunk can still answer with this package.
    // Freeing the slot in the same breath would therefore open a window in which a
    // DIFFERENT leg can take the slot and re-point that record's Location -- and for
    // one frame the outgoing actor's still-live offer would walk it somewhere else.
    //
    // `mainthread::Pump` swaps its queue, so a task posted from inside Pump runs on
    // the NEXT frame's Pump (core/MainThread.cpp), which is strictly after that
    // frame's `Drain` -- i.e. strictly after the release above has been applied. One
    // hop is exactly enough, and it is enough from EVERY caller (the lifecycle
    // Release, which already runs a hop late, and the per-frame monitor).
    void DropOfferAndFreeSlot(APMF_API::Handle a_hPackage, int a_slot) {
        if (a_hPackage != APMF_API::kInvalidHandle)
            apmf::ControlMap::Get().EnqueueRelease(a_hPackage);
        if (a_slot >= 0)   // PostAfterDrain: "strictly after that frame's Drain" (above) -- never run by the kSaveGame drain
            apmf::mainthread::PostAfterDrain([a_slot] { FreeSlot(a_slot); });
    }

    // Re-file the internal ch.9 offer at a NEW basis, because a claim's basis cannot
    // be changed in place: `ControlMap::ApplyRepoint` updates the param and nothing
    // else, and `Claim::basis` is fixed at apply time. Without this, a ch.19 claim
    // that changed owner kept arbitrating its package offer at the FIRST owner's
    // basis -- so after client B outbid ch.19 at 50, a third client could still take
    // the package facet from B at 30, and every document that says "at YOUR basis"
    // was wrong.
    //
    // REQUEST THE NEW CLAIM FIRST, THEN RELEASE THE OLD ONE. The order is the whole
    // point, not a style choice. Both ops land in the SAME `Drain`, which applies its
    // queue in enqueue order (`core/ControlMap.cpp` Drain's `for (const auto& op :
    // ops)`), so ch.9's claim count on this actor goes 1 -> 2 -> 1 and NEVER touches
    // 0. No `Release`/`Engage` lifecycle fires, the offer is never withdrawn for even
    // one frame, and the 0x49 thunk keeps answering throughout. Releasing first would
    // drop the facet, the framework package would resume, and the actor would stop
    // walking -- for a re-file the client never asked to feel.
    //
    // On a REFUSED fresh request the OLD claim is kept (re-pointed, so it is at least
    // aimed correctly) rather than released: an offer at a stale basis is strictly
    // better than no offer. The refusal is logged and `basisPackage` is left alone,
    // so the next Compose tries again.
    APMF_API::Handle RefileOffer(RE::FormID a_id, APMF_API::Handle a_old, float a_oldBasis,
                                 float a_newBasis, const APMF_API::APMF_Param& a_param) {
        auto& map = apmf::ControlMap::Get();
        const APMF_API::Handle fresh =
            map.EnqueueRequest(a_id, APMF_API::kIntent_OfferPackage, a_newBasis, &a_param);
        if (fresh == APMF_API::kInvalidHandle) {
            // UNREACHABLE TODAY, and written down so nobody spends an afternoon trying
            // to make it fire (Fable round 2 on 3c8adbf, SEV-5). `EnqueueRequest`
            // refuses only for an intent no channel serves, for ch.17 with its seat
            // down, and for ch.19's own gates -- none of which applies to a ch.9
            // request -- and there is no per-actor claim cap anywhere in the
            // ControlMap. So ch.9 has no synchronous refusal path at all and this
            // branch cannot currently be entered. It stays because the refusal is part
            // of `EnqueueRequest`'s CONTRACT rather than of today's implementation, and
            // the alternative to handling it is dropping the facet on a case we did not
            // foresee. If a future ch.9 gate makes it reachable, this is already the
            // right behaviour: keep the old claim, re-point it, log, and leave
            // `basisPackage` alone so the next Compose retries.
            map.EnqueueRepoint(a_old, &a_param);
            spdlog::error("[travel] 0x{} internal package offer could NOT be re-filed from basis {} to {} "
                          "(the request was refused; ControlMap logged why). KEEPING h={} at the old "
                          "basis -- a stale basis beats dropping the leg.",
                          Hex(a_id), a_oldBasis, a_newBasis, a_old);
            return a_old;
        }
        map.EnqueueRelease(a_old);
        spdlog::info("[travel] 0x{} internal package offer RE-FILED basis {} -> {} (h={} -> h={}; the new "
                     "claim is requested BEFORE the old is released, in one Drain, so the offer is never "
                     "unheld).",
                     Hex(a_id), a_oldBasis, a_newBasis, a_old, fresh);
        return fresh;
    }

    // Classify a client-named destination FormID. Returns false (having logged the
    // reason) for anything ch.19 cannot honestly point a package at -- see the
    // locType table in this file's header for why each kind is in or out.
    bool ClassifyDestination(RE::FormID a_id, RE::FormID a_dest, DestKind& out, const char* a_step) {
        auto* form = RE::TESForm::LookupByID(a_dest);
        if (!form) {
            spdlog::error("[travel] 0x{} {} REFUSED -- destination 0x{} is not a live form.",
                          Hex(a_id), a_step, Hex(a_dest));
            return false;
        }
        if (form->As<RE::TESObjectREFR>()) { out = DestKind::kRef;  return true; }
        if (form->As<RE::TESObjectCELL>()) { out = DestKind::kCell; return true; }

        spdlog::error("[travel] 0x{} {} REFUSED -- destination 0x{} is a {} ({}), and a travel "
                      "destination must be an object REFERENCE or a CELL. A world POSITION is not "
                      "expressible: a package's location carries a form or a handle and no "
                      "coordinates at all, on disk or at runtime. Place a marker and pass the "
                      "MARKER REFERENCE, which is what vanilla does.",
                      Hex(a_id), a_step, Hex(a_dest),
                      static_cast<std::uint32_t>(form->GetFormType()),
                      form->GetFormEditorID() ? form->GetFormEditorID() : "?");
        return false;
    }

    // ---- ABI v12: GAIT -------------------------------------------------------------

    const char* SpeedName(std::uint32_t a_speed) {
        switch (a_speed) {
        case 0:  return "Walk";
        case 1:  return "Jog";
        case 2:  return "Run";
        case 3:  return "FastWalk";
        default: return "authored";
        }
    }

    // Write the leg's declared gait (kTravel_SpeedSet + bits 3-4) into its package record,
    // or put the record's AUTHORED speed back when the leg declares none, so a gait never
    // leaks from one leg to the next leg on the same record. Returns what the leg-state
    // mirror reports as `speed` (0..3, or 0xFFFFFFFF when nothing was written). GAME
    // THREAD, called right after a successful PointPackage on the same record.
    //
    // THE ENGINE PATH, read on both images (2026-09-24), not assumed:
    //   * When a package STARTS on an actor, the engine copies the record into the actor's
    //     running-package state (ActorPackage): 1.6.1170 0x6CE2C0 (id 38970) / 1.5.97
    //     0x63BD40 (id 38015) do `mov eax,[pkg+0x20]; mov [ap+0x24],eax` (packFlags ->
    //     modifiedPackageFlag) and `call getter; mov [ap+0x2B],al`, where the getter
    //     (1.6.1170 0x491340 id 29543 / 1.5.97 0x4363E0 id 28769) is `movzx eax, byte
    //     [pkg+0x26]; ret` (PACKAGE_DATA::maxSpeed).
    //   * The movement code reads that COPY: e.g. 1.6.1170 0x482841 / 1.5.97 0x4280C1 take
    //     the running ActorPackage (process->middleHigh->runOncePackage when it holds a
    //     package, else process->currentPackage: 1.6.1170 0x70F590 / 1.5.97 0x67BDD0), test
    //     bit 13 of +0x24 (0x2000, kPreferredSpeed) and only then pass +0x2B on.
    // So the record's flag and byte are the engine's own gait input, read at package start.
    // APMF writes them BEFORE the ch.9 offer is queued (a fresh leg), so no actor can start
    // this record between the two writes. A live re-point that changes the gait rewrites
    // the record, but the running copy keeps the old speed until the package next starts:
    // that is logged, never hidden.
    std::uint32_t ApplyGait(RE::FormID a_id, const Leg& a_leg, int a_slot, bool a_liveRepoint) {
        using Flag  = RE::PACKAGE_DATA::GeneralFlag;
        using Speed = RE::PACKAGE_DATA::PreferredSpeed;
        RE::TESPackage* pkg = (a_slot >= 0 && static_cast<std::size_t>(a_slot) < kTravelSlots) ? g_pkg[a_slot] : nullptr;
        if (!pkg) return 0xFFFFFFFFu;

        const std::uint32_t want = DeclaredSpeed(a_leg.flags);
        if (!g_gaitVerified) {
            if (want != 0xFFFFFFFFu) {
                spdlog::error("[travel-gait] 0x{} declared gait {} NOT applied -- the running build ({}) is not one the "
                              "package speed path was read on (1.6.1170 / 1.6.1179 / 1.5.97 / 1.7.104). The leg walks at the record's "
                              "authored speed, and GetTravelLegState reports speed = none.",
                              Hex(a_id), SpeedName(want), REL::Module::get().version().string("."));
            }
            return 0xFFFFFFFFu;
        }

        auto&      pd          = pkg->packData;
        const bool beforeFlag  = pd.packFlags.all(Flag::kPreferredSpeed);
        const auto beforeSpeed = pd.maxSpeed.underlying();
        if (want == 0xFFFFFFFFu) {
            // Clear the flag BEFORE touching the byte, set it AFTER, so a reader never pairs
            // the flag with a byte that is not the authored one.
            if (!g_authoredPrefSpeed[a_slot]) pd.packFlags.reset(Flag::kPreferredSpeed);
            pd.maxSpeed = static_cast<Speed>(g_authoredSpeed[a_slot]);
            if (g_authoredPrefSpeed[a_slot]) pd.packFlags.set(Flag::kPreferredSpeed);
        } else {
            // The byte first, then the flag that makes the engine honour it.
            pd.maxSpeed = static_cast<Speed>(want);
            pd.packFlags.set(Flag::kPreferredSpeed);
        }
        const bool changed = beforeFlag != pd.packFlags.all(Flag::kPreferredSpeed) ||
                             beforeSpeed != pd.maxSpeed.underlying();
        if (want != 0xFFFFFFFFu) {
            spdlog::info("[travel-gait] 0x{} slot {} package 0x{}: gait {} written (PKDT flag 0x2000 set, speed byte "
                         "{}).", Hex(a_id), a_slot, Hex(pkg->GetFormID()), SpeedName(want), want);
        }
        if (a_liveRepoint && changed) {
            spdlog::warn("[travel-gait] 0x{} re-point CHANGED the gait of a live leg (record now {}). The engine copies "
                         "the speed when the package STARTS, so the actor keeps the gait it started with until the "
                         "package next starts. Release and re-request to change gait mid-walk.",
                         Hex(a_id), SpeedName(want));
        }
        return want;
    }

    // One passive line per leg that declared a gait: what the ENGINE's running-package copy
    // holds once our package runs, which is the field proof the write above lands. Read
    // under the ActorPackage's own spin lock. GAME THREAD (Poll).
    void ObserveGait(RE::FormID a_id, RE::Actor* a_actor, Leg& a_leg) {
        if (a_leg.gaitLogged || DeclaredSpeed(a_leg.flags) == 0xFFFFFFFFu) return;
        if (a_leg.slot < 0 || !g_pkg[a_leg.slot]) return;
        auto* proc = a_actor->GetActorRuntimeData().currentProcess;
        if (!proc) return;
        RE::ActorPackage* ap = (proc->middleHigh && proc->middleHigh->runOncePackage.package)
                                   ? &proc->middleHigh->runOncePackage
                                   : &proc->currentPackage;
        RE::TESPackage* running = nullptr;
        std::uint32_t   flags   = 0;
        std::int32_t    speed   = -1;
        {
            RE::BSSpinLockGuard lk(ap->packageLock);
            running = ap->package;
            flags   = ap->modifiedPackageFlag;
            speed   = ap->preferredSpeed;
        }
        if (running != g_pkg[a_leg.slot]) return;   // not running yet; try again next poll
        a_leg.gaitLogged = true;
        spdlog::info("[travel-gait] 0x{} running package 0x{}: engine copy preferred-speed flag={} speed={} ({}); "
                     "declared {}.", Hex(a_id), Hex(running->GetFormID()), (flags & 0x2000u) != 0, speed,
                     SpeedName(static_cast<std::uint32_t>(speed)), SpeedName(DeclaredSpeed(a_leg.flags)));
    }

    // ---- The leg ---------------------------------------------------------------

    // Release the internal ch.9 offer and free the package slot. The client's own
    // ch.19 claim is NOT touched: APMF never revokes a claim the client still holds
    // -- it only ends the work it started.
    // ABI v12: `a_state` is the TravelLegState the end is recorded as (GetTravelLegState);
    // `a_block` is for kLeg_Blocked only.
    // A CELL leg's ARRIVAL does not come here: it goes to HoldAtCell, which keeps the offer.
    // Neither does a BLOCKED or STUCK end (2026-10-26): it goes to HoldAfterFailure, which keeps it too.
    // A held leg comes here only when it really ends (the actor died or no longer resolves,
    // the cell no longer resolves, or a re-point was refused).
    void EndLeg(RE::FormID a_id, Leg& a_leg, const char* a_why, bool a_failure, std::uint32_t a_state,
                const BlockInfo* a_block = nullptr) {
        if (!a_leg.legLive) return;
        a_leg.legLive = false;
        a_leg.held    = false;
        a_leg.heldOutside = false;
        a_leg.heldRef = false;
        a_leg.heldFailed = false;
        ResetBlockedClock(a_leg);
        SetLegStateFor(a_id, a_leg, a_state, MirroredSpeed(a_id), a_block);

        DropOfferAndFreeSlot(a_leg.hPackage, a_leg.slot);
        a_leg.hPackage = APMF_API::kInvalidHandle;
        a_leg.slot     = -1;
        // ABI v11: a position leg's marker lives exactly as long as the leg. The
        // claim may stand on; a later Repoint/Compose places a fresh marker.
        DropLegMarker(a_id, a_leg, "the leg ended");

        const auto elapsed = apmf::clock::MonotonicMs() - a_leg.legStartedMs;
        if (a_failure) {
            spdlog::error("[travel-leg] 0x{} ABANDONED after {} ms -- {}. The ch.19 claim still stands "
                          "and is now doing NOTHING; the client should Release it or Repoint to a "
                          "reachable destination.",
                          Hex(a_id), elapsed, a_why);
        } else {
            spdlog::info("[travel-leg] 0x{} ENDED after {} ms -- {}.", Hex(a_id), elapsed, a_why);
        }
    }

    // A CELL leg ARRIVED: record kLeg_Arrived and HOLD. The ch.9 offer and the package slot
    // are KEPT (legLive stays true), so the 0x49 seat keeps answering this travel package
    // and the actor stays in the cell for as long as the client's ch.19 claim stands (marth
    // 2026-10-20: "mfo claims need to hold for the duration of the mfo event"). The client
    // ends the hold by Release (the offer is dropped and ch.9's release nudge hands the actor
    // back to its own package) or by Repoint (a new leg from here). No release nudge here:
    // that nudge is what pulled the Markarth followers straight back out of the inn.
    //
    // WHAT HOLDS HIM: the travel package itself, standing at its destination. No second
    // package and no substitution (CLAUDE.md principle 3): the same offer keeps the same
    // facet. Read off the disassembly, not assumed (2026-10-20):
    //   * The procedure advance (1.6.1170 0x6D6FC0 / 1.5.97 0x644600 / 1.7.104 0x6E9B70)
    //     indexes the package type's procedure list; when the entry is 0x36 (PROCEDURE_DONE,
    //     the procedure-name table at 1.6.1170 0x20145D0 + 0x36*8) and AIProcess+0x136 bit 0x20
    //     (kPackageDoneOnce) is clear, it calls the package-end handler (1.6.1170 0x6EAB50 /
    //     1.5.97 0x657FC0 / 1.7.104 0x6FD710) and sets that bit. The handler sends ONE
    //     TESPackageEvent with type 1 (kEnd, OnPackageEnd) through ScriptEventSourceHolder
    //     +0x948. Neither function changes the actor's package: the package stays CURRENT in
    //     its DONE procedure and the actor stands.
    //   * Package evaluation (1.6.1170 0x6DA270), for a current package already in DONE,
    //     re-selects through 0x6D9290. The DECIDING branch is the re-select's own early-out:
    //     0x6D9290 asks 0x65DE90 (Character vtable +0x248, slot 0x49, the alias-package
    //     question APMF answers); when the answer is the SAME package (`cmp rax,[rsi+0x20]`)
    //     it returns 0 at 0x6D934C and the caller exits via 0x6DA5BD: no restart, no second
    //     OnPackageStart. (The 0x6DA55B compare runs only when the re-select returned 1.) Only
    //     a DIFFERENT package is started (0x6EA820: kBegin event, then the done bit cleared).
    //     Twins verified by the tier-3 review: 1.5.97 re-select 0x6467D0, early-out 0x64688C;
    //     1.7.104 evaluation 0x6ECE20, re-select 0x6EBE40, early-out 0x6EBEFC.
    //   * DEPENDENCY ON OUR PKDT FLAGS (APMF_GenerateESL.py writes 0x2000 only): a package
    //     with general-flag bit 11 (0x48FE40 tests it) takes a clear-and-restart path, and
    //     bit 14 (0x48FEB0) makes a forced evaluation exit early. Neither is set on our
    //     travel records; setting either changes this hold.
    // So while the offer stands, every evaluation returns this package and the actor stays in
    // the cell in DONE, with one OnPackageEnd per package start. The procedure-advance and
    // end-event shape were read on all three builds.
    void HoldAtCell(RE::FormID a_id, Leg& a_leg) {
        a_leg.held        = true;
        a_leg.heldOutside = false;
        ResetBlockedClock(a_leg);
        SetLegStateFor(a_id, a_leg, APMF_API::kLeg_Arrived, MirroredSpeed(a_id));
        const auto elapsed = apmf::clock::MonotonicMs() - a_leg.legStartedMs;
        spdlog::info("[travel-leg] 0x{} ARRIVED after {} ms in destination CELL 0x{} -- HOLDING: the package offer "
                     "and slot {} stay until the client releases or re-points the ch.19 claim (the travel package "
                     "stands at its destination).",
                     Hex(a_id), elapsed, Hex(a_leg.destId), a_leg.slot);
    }

    // A BLOCKED or STUCK end while the client's ch.19 claim STANDS (2026-10-26, marth: "Still some issues with
    // maintaining control"; field: LoreRim v2.7.2, Sven's BLOCKED end released the offer and his own follow
    // package ran until the client re-pointed 7 s later). The failure is RECORDED exactly as before (the state
    // reads kLeg_Blocked / kLeg_StuckTimeout, the line is an error naming why) but the ch.9 offer and the
    // package slot are KEPT (legLive stays true, `held` + `heldFailed`), so the 0x49 seat keeps answering the
    // travel package and the actor's own package does not run under a claim the client still holds (MFO
    // CLAUDE.md: a client's claim holds for its whole event). Only the client's Release drops the offer (ch.9's
    // release nudge then hands the actor back); a Repoint, to the same destination or another, starts a new leg
    // on a FRESH slot (ComposeLeg's held branch). Poll skips a failure hold in every detector, like a cell hold;
    // the actor's death or loss still ends it.
    //
    // WHAT HOLDS HIM, per end (no new engine call, no new seat):
    //   * STUCK after DONE-WHILE-WALKING: the travel package is current in its DONE procedure, and while the
    //     offer stands every evaluation re-selects it without a restart (HoldAtCell's disassembly note). He
    //     STANDS where the engine ended the walk. Field-proven by the very failure: Sven stood 2 min in DONE
    //     (2026-10-26 09:18:23-09:20:22).
    //   * BLOCKED: the actor is in the engine's own Movement Blocked runtime package, which this file never
    //     fights. While the block lasts he stands at the stall (a closed gate held followers 39-45 s on the
    //     2026-09-24 deck). When the engine leaves Movement Blocked its next evaluation answers this same travel
    //     package, which resumes the walk the claim declared (the ~1 s healthy blips of the same deck resumed
    //     and arrived). So a BLOCKED hold keeps the actor on the CLIENT's package -- never his own -- but it is
    //     NOT a stand-still: a client that wants him still must claim ch.1 (kIntent_MovementBlock) itself.
    //   * STUCK without DONE (an unreachable destination, or a package outranking ours): the offer still stands,
    //     so nothing the client did not declare is let in by Harbinger; what the engine already runs, it runs.
    void HoldAfterFailure(RE::FormID a_id, Leg& a_leg, const char* a_why, std::uint32_t a_state,
                          const BlockInfo* a_block = nullptr) {
        a_leg.held        = true;
        a_leg.heldFailed  = true;
        a_leg.heldRef     = false;
        a_leg.heldOutside = false;
        ResetBlockedClock(a_leg);
        SetLegStateFor(a_id, a_leg, a_state, MirroredSpeed(a_id), a_block);
        const auto elapsed = apmf::clock::MonotonicMs() - a_leg.legStartedMs;
        spdlog::error("[travel-leg] 0x{} FAILED after {} ms -- {}. HOLDING: the ch.19 claim still stands, so the "
                      "package offer and slot {} stay (the actor is not handed back to his own package); the client "
                      "should Repoint (a new leg on a fresh slot) or Release (the actor's own package resumes).",
                      Hex(a_id), elapsed, a_why, a_leg.slot);
    }

    // ---- ABI v30: CROSS-CELL reference legs (kTravel_CrossCells) ------------------------------------------
    // marth 2026-10-25: "So harbingers moveto's need to navigate doorways natively" / "Moveto using harbinger
    // will have a flag for cell crossing." The package side is UNCHANGED: a ref leg already writes the
    // kNearReference Location as the destination's HANDLE (PointPackage -> SetTravelTarget), so the engine
    // resolves the ref itself, paths through load doors and follows a moving actor. What the flag changes is
    // APMF's side: (1) ARRIVAL is decided in the destination's own space, never by distance alone (an
    // interior's coordinates and an exterior's can be close while the two are worlds apart), and (2) an
    // arrival HOLDS like a cell leg (HoldAtCell's disassembly note: the travel package stands current in DONE
    // while its offer stands). The destination's position is re-read every poll (GetPosition() =
    // data.location), so a moving actor is tracked.
    //
    // READS (plain members, GAME THREAD, the same reads SpaceOf / GateProbe / core/Place.cpp /
    // core/Awareness.cpp already make on every build): TESObjectREFR::parentCell, TESObjectCELL::cellFlags
    // (the interior bit) and cellState (IsAttached), the cell's runtime-data worldSpace (fork
    // RelocateMemberIfNewer: +0x120 on 1.5.97, +0x128 on 1.6.1170 and 1.7.104; Docs/VERIFIED-ADDRESSES.md
    // "TESObjectCELL runtime data": identical on 1.6.1170 / 1.7.104), data.location, and Is3DLoaded() (the
    // Get3D vfunc this file already calls on the actor). No address id, no new seat, no write.
    //
    // "UNLOADED OUTDOORS": an exterior destination whose parent cell is NOT ATTACHED (outside the loaded grid:
    // the worldspace's persistent cell, or an exterior cell that is not loaded) and that has no 3D. Arrival is
    // then WAITED for (logged once per wait) until it loads. The test deliberately does not read
    // TESWorldSpace::persistentCell: that member has no verified read in this DLL (an offline scan of all three
    // images found no `[cell->worldSpace]+0x88` read to prove it by), and "not attached, no 3D" is the engine's
    // own loaded state. UNPROVEN, to be read off the first field log: that a persistent cell never reads
    // kAttached (if it did, such a destination would be judged by its data.location, which is still the
    // engine's own position for it). The passive [travel-xcell] lines print "cell not loaded" per change.
    enum class XArrive { kNo, kYes, kWait };

    // The space a cell is: its own FormID for an interior, its worldspace's for an exterior (0 = unknown).
    RE::FormID XSpaceId(const RE::TESObjectCELL* a_cell) {
        if (!a_cell) return 0;
        if (a_cell->IsInteriorCell()) return a_cell->GetFormID();
        const auto* ws = a_cell->GetRuntimeData().worldSpace;
        return ws ? ws->GetFormID() : 0;
    }

    XArrive XArrival(const RE::Actor* a_actor, const RE::TESObjectREFR* a_dest, float a_dist, float a_radius) {
        const auto* dc = a_dest->GetParentCell();
        const auto* ac = a_actor->GetParentCell();
        if (!dc || !ac) return XArrive::kNo;
        if (dc->IsInteriorCell()) {
            // INTERIOR: the destination's CURRENT parent cell, and only that cell.
            return (ac == dc && a_dist <= a_radius) ? XArrive::kYes : XArrive::kNo;
        }
        // EXTERIOR: the same worldspace (exterior cells are 4096u tiles; a vendor on a tile border is still
        // beside the actor), never from an interior.
        if (ac->IsInteriorCell()) return XArrive::kNo;
        const auto* dws = dc->GetRuntimeData().worldSpace;
        if (!dws || ac->GetRuntimeData().worldSpace != dws || a_dist > a_radius) return XArrive::kNo;
        if (!dc->IsAttached() && !a_dest->Is3DLoaded()) return XArrive::kWait;
        return XArrive::kYes;
    }

    // PASSIVE: a line when the leg starts (a_when set) and whenever the actor's or the destination's parent
    // cell changes (a_when null). Returns true when the ACTOR's parent cell changed since the last line (the
    // progress test of review F1; a destination wandering between cells is not the actor's progress).
    bool XLogCells(RE::FormID a_id, Leg& a_leg, const RE::Actor* a_actor, const RE::TESObjectREFR* a_dest,
                   float a_dist, const char* a_when) {
        const auto*      ac  = a_actor->GetParentCell();
        const auto*      dc  = a_dest->GetParentCell();
        const RE::FormID aId = ac ? ac->GetFormID() : 0;
        const RE::FormID dId = dc ? dc->GetFormID() : 0;
        if (!a_when && aId == a_leg.xActorCell && dId == a_leg.xDestCell) return false;
        const bool actorMoved = !a_when && aId != a_leg.xActorCell;
        if (!a_when) a_when = (a_leg.xActorCell == 0 && a_leg.xDestCell == 0) ? "first poll" : "CELL CHANGE";
        a_leg.xActorCell = aId;
        a_leg.xDestCell  = dId;
        const RE::FormID aSpace = XSpaceId(ac);
        const RE::FormID dSpace = XSpaceId(dc);
        spdlog::info("[travel-xcell] 0x{} {} -- actor in cell 0x{} ({} 0x{}), destination 0x{} in cell 0x{} ({} "
                     "0x{}{}), {:.0f}u apart, {}.",
                     Hex(a_id), a_when, Hex(aId),
                     ac && ac->IsInteriorCell() ? "interior" : "worldspace", Hex(aSpace), Hex(a_leg.destId), Hex(dId),
                     dc && dc->IsInteriorCell() ? "interior" : "worldspace", Hex(dSpace),
                     dc && !dc->IsInteriorCell() && !dc->IsAttached() ? ", cell not loaded" : "", a_dist,
                     aSpace != 0 && aSpace == dSpace ? "same space" : "DIFFERENT space");
        return actorMoved;
    }

    // PASSIVE (Engage / OnOwnerChanged): say whether a claim's kTravel_CrossCells bit applies. It is honoured on
    // a FORM reference destination only; on a cell (already arrives by cell and holds) or a kTravel_ToPosition
    // point (APMF's marker sits in the actor's own space) it is stored and IGNORED, and the log says so.
    void NoteCrossCellsFlag(RE::FormID a_id, const Leg& a_leg, const char* a_step) {
        if ((a_leg.flags & APMF_API::kTravel_CrossCells) == 0) return;
        if (CrossCells(a_leg))
            spdlog::info("[travel-xcell] 0x{} {}: kTravel_CrossCells ON for destination ref 0x{} -- arrival = the "
                         "destination's current cell (interior) or worldspace (exterior) plus the radius, then HOLD.",
                         Hex(a_id), a_step, Hex(a_leg.destId));
        else
            spdlog::info("[travel-xcell] 0x{} {}: kTravel_CrossCells IGNORED -- the destination is a {}, not a form "
                         "reference.", Hex(a_id), a_step, a_leg.toPosition ? "POINT (kTravel_ToPosition)" : "CELL");
    }

    // A CROSS-CELL ref leg ARRIVED: hold exactly like HoldAtCell (kLeg_Arrived; the ch.9 offer and slot are
    // kept, legLive stays true). Ended only by Poll's held branch (the actor's death / loss, or the destination
    // deleted, disabled or dead after being alive at target time), a refused re-point, or the client's Release;
    // a Repoint runs on a fresh slot (ComposeLeg's held branch, HoldAtCell's note).
    void HoldAtRef(RE::FormID a_id, Leg& a_leg, const RE::TESObjectREFR* a_dest, float a_dist) {
        a_leg.held        = true;
        a_leg.heldRef     = true;
        a_leg.heldOutside = false;
        ResetBlockedClock(a_leg);
        SetLegStateFor(a_id, a_leg, APMF_API::kLeg_Arrived, MirroredSpeed(a_id));
        const auto  elapsed = apmf::clock::MonotonicMs() - a_leg.legStartedMs;
        const auto* dc      = a_dest->GetParentCell();
        spdlog::info("[travel-leg] 0x{} ARRIVED after {} ms at destination ref 0x{} BY CELL -- both in {} 0x{} "
                     "(destination cell 0x{}), {:.0f}u (radius {:.0f}u). HOLDING: the package offer and slot {} stay "
                     "until the client releases or re-points the ch.19 claim (kTravel_CrossCells).",
                     Hex(a_id), elapsed, Hex(a_leg.destId), dc && dc->IsInteriorCell() ? "interior" : "worldspace",
                     Hex(XSpaceId(dc)), Hex(dc ? dc->GetFormID() : 0), a_dist, a_leg.radius, a_leg.slot);
    }

    // Write this leg's destination into `a_pkg`'s Location input, by KIND. The two
    // kinds write DIFFERENT members of the same 8-byte union (a 4-byte handle for a
    // reference, an 8-byte form pointer for a cell) -- see core/PackageData.h for the
    // disassembly that establishes which, and why they are separate functions.
    bool PointPackage(RE::FormID a_id, const Leg& a_leg, RE::TESPackage* a_pkg) {
        if (a_leg.destKind == DestKind::kCell) {
            auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(a_leg.destId);
            if (!cell) {
                spdlog::error("[travel] 0x{} destination CELL 0x{} no longer resolves.",
                              Hex(a_id), Hex(a_leg.destId));
                return false;
            }
            return apmf::packagedata::SetTravelCell(a_pkg, cell, a_leg.radius);
        }
        auto  ptr = a_leg.destHandle.get();
        auto* ref = ptr.get();
        if (!ref) {
            spdlog::error("[travel] 0x{} destination ref 0x{} no longer resolves.",
                          Hex(a_id), Hex(a_leg.destId));
            return false;
        }
        return apmf::packagedata::SetTravelTarget(a_pkg, ref, a_leg.radius);
    }

    // Point this leg's package slot at the destination and offer it through ch.9.
    // Returns false (having offered nothing) if anything in the chain declines --
    // the failure is LOGGED, never masked with a retry or a fallback.
    bool StartLeg(RE::FormID a_id, Leg& a_leg) {
        const RE::TESPackage* current = nullptr;
        {
            auto  aptr = a_leg.actorHandle.get();
            auto* act  = aptr.get();
            if (act) current = act->GetCurrentPackage();
        }
        const int slot = AcquireSlot(a_id, current);
        if (slot < 0) {
            spdlog::error("[travel-leg] 0x{} REFUSED -- all {} package slots are in use by other legs. A "
                          "package's destination lives on the RECORD, so two legs cannot share one.",
                          Hex(a_id), kTravelSlots);
            SetLegStateFor(a_id, a_leg, APMF_API::kLeg_Failed, 0xFFFFFFFFu);
            return false;
        }

        RE::TESPackage* pkg = g_pkg[slot];
        if (!pkg) {
            spdlog::error("[travel-leg] 0x{} REFUSED -- slot {} has no package (0x{} in {} did not "
                          "resolve).", Hex(a_id), slot, Hex(kTravelPkgBase + slot, 3), kPlugin);
            FreeSlot(slot);
            SetLegStateFor(a_id, a_leg, APMF_API::kLeg_Failed, 0xFFFFFFFFu);
            return false;
        }

        if (!PointPackage(a_id, a_leg, pkg)) {
            spdlog::error("[travel-leg] 0x{} REFUSED -- could not point package 0x{}'s Location at "
                          "destination 0x{} (see the [pkgdata] line above for which guard failed). "
                          "NOTHING was offered: an unpointed travel package would walk the actor to the "
                          "placeholder ref.",
                          Hex(a_id), Hex(pkg->GetFormID()), Hex(a_leg.destId));
            FreeSlot(slot);
            SetLegStateFor(a_id, a_leg, APMF_API::kLeg_Failed, 0xFFFFFFFFu);
            return false;
        }

        g_slotMarkerId[slot] = (a_leg.markerId != 0 && a_leg.destId == a_leg.markerId) ? a_leg.markerId : 0;

        // ABI v12 gait: written into the record BEFORE the offer below is queued, so the
        // package cannot start on the actor with the previous leg's speed.
        const std::uint32_t speed = ApplyGait(a_id, a_leg, slot, false);

        APMF_API::APMF_Param p9{};
        p9.form = pkg->GetFormID();
        const APMF_API::Handle h =
            apmf::ControlMap::Get().EnqueueRequest(a_id, APMF_API::kIntent_OfferPackage, a_leg.basis, &p9);
        if (h == APMF_API::kInvalidHandle) {
            spdlog::error("[travel-leg] 0x{} REFUSED -- the internal ch.9 offer was refused (ControlMap "
                          "logged why).", Hex(a_id));
            FreeSlot(slot);
            SetLegStateFor(a_id, a_leg, APMF_API::kLeg_Failed, speed);
            return false;
        }

        a_leg.slot         = slot;
        a_leg.hPackage     = h;
        a_leg.basisPackage = a_leg.basis;   // what the offer was actually FILED at
        a_leg.legLive      = true;
        a_leg.legStartedMs = apmf::clock::MonotonicMs();
        ResetBlockedClock(a_leg);
        a_leg.gaitLogged   = false;
        a_leg.substrateLogged = false;
        a_leg.held           = false;
        a_leg.heldOutside    = false;
        a_leg.unloadedLogged = false;
        a_leg.heldRef        = false;
        a_leg.heldFailed     = false;
        a_leg.doneWhileWalking = false;   // (doneRestarts is NOT reset here: a DONE restart keeps counting)
        a_leg.destPosValid     = false;   // review F2 of 42b0e2b: the destination's position at this start
        if (a_leg.destKind == DestKind::kRef) {
            auto  dptr = a_leg.destHandle.get();
            if (auto* dst = dptr.get()) {
                a_leg.destPosAtStart = dst->GetPosition();
                a_leg.destPosValid   = true;
            }
        }
        ResetCrossCellLog(a_leg);
        SetLegStateFor(a_id, a_leg, APMF_API::kLeg_Walking, speed);
        spdlog::info("[travel-leg] 0x{} STARTED -- slot {}, package 0x{} -> destination 0x{}, radius {}, "
                     "internal ch.9 handle {} at basis {}. ch.9 posts its own EvaluatePackage nudge.",
                     Hex(a_id), slot, Hex(p9.form), Hex(a_leg.destId),
                     static_cast<std::uint32_t>(a_leg.radius), h, a_leg.basis);
        if (CrossCells(a_leg)) {   // ABI v30: passive start line (where both ends are)
            auto  aptr = a_leg.actorHandle.get();
            auto  dptr = a_leg.destHandle.get();
            auto* act  = aptr.get();
            auto* dst  = dptr.get();
            if (act && dst)
                XLogCells(a_id, a_leg, act, dst, act->GetPosition().GetDistance(dst->GetPosition()),
                          "CROSS-CELL leg STARTED (kTravel_CrossCells: arrival = the destination's cell or worldspace "
                          "plus the radius, then HOLD)");
        }
        apmf::sources::NoteServedClaim(a_leg.ownerHandle, apmf::sources::Facet::kPackage);   // ch.19: a leg started (menu "Served")
        return true;
    }

    // THE FRESH-SLOT START (2026-10-21, extracted 2026-10-26 so the DONE-WHILE-WALKING restart shares it). A LIVE
    // leg whose package the engine already holds as current (held, re-pointed to another destination, or DONE
    // outside the radius) is NOT re-pointed in place: an evaluation that selects the SAME package keeps it
    // without a restart (HoldAtCell's disassembly note). StartLeg files the new ch.9 offer on a DIFFERENT
    // record FIRST (AcquireSlot skips the actor's current package, and the old slot is still owned), then the
    // old offer is released in the same Drain (ch.9's claim count goes 1 -> 2 -> 1, the RefileOffer idiom,
    // never 0), so the engine meets a different package and starts it. The old slot is freed one hop later
    // (DropOfferAndFreeSlot). GAME THREAD.
    // `a_keepOldOnFail`: when StartLeg cannot start (no fresh slot, a declined Location write, a refused offer;
    // StartLeg logged it and recorded kLeg_Failed), put the OLD offer and slot back on the leg (legLive again)
    // instead of releasing them. The Compose caller passes false (the claim names a new destination, and
    // Harbinger enforces only what is declared); the DONE restart passes true (the claim is unchanged).
    bool StartOnFreshSlot(RE::FormID a_id, Leg& a_leg, bool a_keepOldOnFail) {
        const int              oldSlot = a_leg.slot;
        const APMF_API::Handle oldH    = a_leg.hPackage;
        a_leg.legLive     = false;   // StartLeg builds a new live leg; nothing else reads it in between
        a_leg.held        = false;
        a_leg.heldOutside = false;
        a_leg.heldRef     = false;
        a_leg.heldFailed  = false;
        a_leg.slot        = -1;
        a_leg.hPackage    = APMF_API::kInvalidHandle;
        const bool started = StartLeg(a_id, a_leg);
        if (!started && a_keepOldOnFail) {
            a_leg.slot     = oldSlot;
            a_leg.hPackage = oldH;
            a_leg.legLive  = true;
            return false;
        }
        DropOfferAndFreeSlot(oldH, oldSlot);
        return started;
    }

    // Re-read the published ch.19 claim and confirm this deferred step is still the
    // one the world wants. A posted task outlives the moment it was posted for: the
    // claim may have been released, replaced by a higher-basis one, or re-pointed at
    // another destination before Pump ran.
    bool StillOurs(RE::FormID a_id, const Leg& a_leg, const char* a_step, float* a_outBasis,
                   APMF_API::Handle* a_outOwner = nullptr) {
        APMF_API::APMF_Param now{};
        float                basis = 0.0f;
        APMF_API::Handle     owner = APMF_API::kInvalidHandle;
        const bool claimed = apmf::ControlMap::Get().TryGetOwningClaimBasis(
            a_id, APMF_API::kIntent_Travel, now, basis, &owner);
        // ABI v11: a position leg is identified by its declared POINT (its destId is
        // APMF's marker, a FormID the client never sees).
        const bool nowToPos = (static_cast<std::uint32_t>(now.ival) & APMF_API::kTravel_ToPosition) != 0;
        const bool same = a_leg.toPosition
                              ? (nowToPos && SamePoint(a_leg.point, RE::NiPoint3{ now.posX, now.posY, now.posZ }))
                              : (!nowToPos && now.form == a_leg.destId);
        if (!claimed || !same) {
            spdlog::info("[travel] 0x{} {} DROPPED (stale) -- posted for destination 0x{}{}, now claim={} "
                         "destination 0x{}{}; a newer claim owns this edge.",
                         Hex(a_id), a_step, Hex(a_leg.destId), a_leg.toPosition ? " (point)" : "", claimed,
                         Hex(now.form), nowToPos ? " (point)" : "");
            return false;
        }
        if (a_outBasis) *a_outBasis = basis;
        if (a_outOwner) *a_outOwner = owner;
        return true;
    }

    // ---- ABI v12: the running package, read the engine's way, under its lock ----------
    // The engine picks the RUNNING ActorPackage as process->middleHigh->runOncePackage when
    // that holds a package, else process->currentPackage (1.6.1170 0x70F590 / 1.5.97
    // 0x67BDD0, the same selection CommonLib's AIProcess::GetRunningPackage makes, unlocked
    // in the engine too). The package pointer and its type are then read under that
    // ActorPackage's own `packageLock` (review F7): follower AI updates run on job threads
    // and swap the package under that lock, and a runtime package such as Movement Blocked
    // (an 0xFF form) is not something this file may assume outlives the swap. If the
    // selection races a runOnce clear, the locked read sees no package: one missed poll,
    // which the BLOCKED clock tolerates. GAME THREAD (Poll).
    struct RunningPackage {
        RE::FormID formId          = 0;
        bool       movementBlocked = false;
    };

    RunningPackage ReadRunningPackage(RE::Actor* a_actor) {
        RunningPackage out{};
        auto* proc = a_actor->GetActorRuntimeData().currentProcess;
        if (!proc) return out;
        RE::ActorPackage* ap = (proc->middleHigh && proc->middleHigh->runOncePackage.package)
                                   ? &proc->middleHigh->runOncePackage
                                   : &proc->currentPackage;
        RE::BSSpinLockGuard lk(ap->packageLock);
        if (const auto* pkg = ap->package) {
            out.formId          = pkg->GetFormID();
            out.movementBlocked = pkg->packData.packType.get() == RE::PACKAGE_PROCEDURE_TYPE::kMovementBlocked;
        }
        return out;
    }

    const char* BlockerKindName(std::uint32_t a_kind) {
        switch (a_kind) {
        case APMF_API::kBlocker_Player:   return "the PLAYER";
        case APMF_API::kBlocker_Teammate: return "a TEAMMATE";
        case APMF_API::kBlocker_Actor:    return "an ACTOR";
        default:                          return "nothing";
        }
    }

    // The directional proximity check at a BLOCKED verdict (see kBlockerReach). Fills
    // `a_blk.blocker` / `blockerKind` with the nearest live actor in front, or leaves them
    // 0 / kBlocker_None (a static block). Candidates: the high-process actors and the
    // player. Reads positions, angles and flags only. GAME THREAD (Poll).
    void FindBlocker(RE::Actor* a_actor, const Leg& a_leg, BlockInfo& a_blk) {
        const RE::NiPoint3 me    = a_actor->GetPosition();
        const float        face  = a_actor->GetAngleZ();
        const RE::NiPoint3 fwdA{ std::sin(face), std::cos(face), 0.0f };
        RE::NiPoint3       fwdB{};
        bool               haveB = false;
        {
            RE::NiPoint3 goal{};
            bool         haveGoal = false;
            if (a_leg.destKind == DestKind::kRef) {
                auto dptr = a_leg.destHandle.get();
                if (auto* d = dptr.get()) {
                    goal     = d->GetPosition();
                    haveGoal = true;
                }
            }
            if (haveGoal) {
                const float gx = goal.x - me.x, gy = goal.y - me.y;
                const float gl = std::sqrt(gx * gx + gy * gy);
                if (gl > 1.0f) {
                    fwdB  = RE::NiPoint3{ gx / gl, gy / gl, 0.0f };
                    haveB = true;
                }
            }
        }
        const float cosLimit = std::cos(kBlockerHalfAngleDeg * 3.14159265f / 180.0f);
        auto* const player   = RE::PlayerCharacter::GetSingleton();
        float       bestD    = kBlockerReach + 1.0f;
        RE::Actor*  best     = nullptr;
        const auto consider = [&](RE::Actor& o) {
            if (&o == a_actor || o.IsDead() || o.IsDisabled() || !o.Is3DLoaded())
                return RE::BSContainer::ForEachResult::kContinue;
            const RE::NiPoint3 p = o.GetPosition();
            const float dx = p.x - me.x, dy = p.y - me.y, dz = p.z - me.z;
            if (std::fabs(dz) > kBlockerMaxDz) return RE::BSContainer::ForEachResult::kContinue;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d > kBlockerReach || d >= bestD) return RE::BSContainer::ForEachResult::kContinue;
            // Inside 1u counts as in front (standing on top of each other).
            const bool inA = d < 1.0f || (dx * fwdA.x + dy * fwdA.y) / d >= cosLimit;
            const bool inB = haveB && d >= 1.0f && (dx * fwdB.x + dy * fwdB.y) / d >= cosLimit;
            if (!inA && !inB) return RE::BSContainer::ForEachResult::kContinue;
            bestD = d;
            best  = &o;
            return RE::BSContainer::ForEachResult::kContinue;
        };
        if (auto* pl = RE::ProcessLists::GetSingleton()) {
            pl->ForEachHighActor([&](RE::Actor* o_p) {
                RE::Actor& o = *o_p;  // upstream sync: ForEach callbacks take a pointer
                return (player && &o == player) ? RE::BSContainer::ForEachResult::kContinue : consider(o);
            });
        }
        if (player) consider(*player);
        if (!best) return;
        a_blk.blocker     = best->GetFormID();
        a_blk.blockerKind = best == player              ? APMF_API::kBlocker_Player
                            : best->IsPlayerTeammate() ? APMF_API::kBlocker_Teammate
                                                        : APMF_API::kBlocker_Actor;
        spdlog::info("[travel-leg] 0x{} blocker check: {} 0x{} '{}' {:.0f}u in front (reach {:.0f}u, cone +-{:.0f} deg of "
                     "facing or goal bearing).",
                     Hex(a_actor->GetFormID()), BlockerKindName(a_blk.blockerKind), Hex(a_blk.blocker),
                     best->GetName() ? best->GetName() : "", bestD, kBlockerReach, kBlockerHalfAngleDeg);
    }

    // ---- ABI v12: the PASSIVE GATE PROBE -------------------------------------------
    // Answers the two unknowns the loot design (2026-09-24, section 1d) needs before any
    // reachability work: (a) what the thing a follower stalls at IS (a DOOR portal, or an
    // ACTIVATOR with the Obstacle / NavMesh-filter record flags, like a lever portcullis),
    // and (b) whether the engine's own open state and events see it open. It CHANGES
    // NOTHING: it reads, logs and forgets (CLAUDE.md "probes must be fully passive").
    //   * At a BLOCKED end: every DOOR and ACTIVATOR reference within kProbeRadius of the
    //     stall, nearest first, capped at kProbeMaxRefs: base form, type, record flags
    //     (Obstacle 1<<25, NavMesh filter 1<<26), BGSOpenCloseForm::GetOpenState,
    //     disabled, distance.
    //   * Then, for kWatchMs, an OpenClose or Activate event whose reference is one of those
    //     or lies within kWatchRadius of the stall is logged (who, what, opened), and the
    //     watched references' GetOpenState is read again on the main thread right away and
    //     kRereadDelayMs later (a lever's gate animates for a few seconds).
    //   Bounded: at most one probe per actor per kProbeRepeatMs at the same place,
    //   kWatchMax live watches, kWatchLinesMax event lines per watch.
    // Engine calls: GetOpenState (1.6.1170 id 14288 0x1D4A50 / 1.5.97 id 14180 0x189750:
    // rcx = the ref, reads its base at +0x40 and switches on the base form type, answering
    // for ACTI/CONT/DOOR), ScriptEventSourceHolder::GetSingleton (id 14298 0x1D5230 / id
    // 14108 0x186790; the OpenClose source is +0x8F0, confirmed by SendOpenCloseEvent id
    // 14299/14190 `add rcx, 0x8F0`; Activate is +0x58, the offset the engine's own senders
    // use), TES::GetCell (the verified PositionCast row). All three are self-check rows;
    // the probe arms only when every one verifies on an exact 1.6.1170 / 1.5.97 build.
    constexpr float         kProbeRadius    = 1024.0f;
    constexpr std::size_t   kProbeMaxRefs   = 8;
    constexpr std::uint64_t kProbeRepeatMs  = 60000;
    constexpr float         kWatchRadius    = 2048.0f;
    constexpr std::uint64_t kWatchMs        = 600000;   // 10 minutes
    constexpr std::size_t   kWatchMax       = 8;
    constexpr std::uint32_t kWatchLinesMax  = 24;
    constexpr std::uint64_t kRereadDelayMs  = 4000;

    std::atomic<bool> g_probeReady{ false };

    struct WatchedRef {
        RE::FormID ref  = 0;
        RE::FormID base = 0;
    };
    struct GateWatch {
        RE::FormID              actor   = 0;
        RE::FormID              space   = 0;   // interior cell, or exterior worldspace
        RE::NiPoint3            stall{};
        std::uint64_t           untilMs = 0;
        std::uint32_t           lines   = 0;
        std::vector<WatchedRef> refs;
    };
    std::mutex                 g_watchMx;          // guards g_watches (sinks run on engine threads)
    std::vector<GateWatch>     g_watches;
    std::atomic<std::uint32_t> g_watchCount{ 0 };  // the sinks' relaxed pre-gate
    // Last probe per actor (GAME THREAD only): when and where.
    std::unordered_map<RE::FormID, std::pair<std::uint64_t, RE::NiPoint3>> g_lastProbe;

    const char* OpenStateName(RE::BGSOpenCloseForm::OPEN_STATE a_s) {
        switch (a_s) {
        case RE::BGSOpenCloseForm::OPEN_STATE::kNone:    return "none";
        case RE::BGSOpenCloseForm::OPEN_STATE::kOpen:    return "Open";
        case RE::BGSOpenCloseForm::OPEN_STATE::kOpening: return "Opening";
        case RE::BGSOpenCloseForm::OPEN_STATE::kClosed:  return "Closed";
        case RE::BGSOpenCloseForm::OPEN_STATE::kClosing: return "Closing";
        default:                                         return "?";
        }
    }

    // The "space" a reference is in: its interior cell, or its exterior worldspace. Plain
    // member reads only (safe on the sinks' threads).
    RE::FormID SpaceOf(const RE::TESObjectREFR* a_ref) {
        const auto* cell = a_ref ? a_ref->GetParentCell() : nullptr;
        if (!cell) return 0;
        if (cell->IsInteriorCell()) return cell->GetFormID();
        const auto* ws = cell->GetRuntimeData().worldSpace;
        return ws ? ws->GetFormID() : 0;
    }

    const char* GateTypeName(const RE::TESBoundObject* a_base) {
        if (!a_base) return "?";
        switch (a_base->GetFormType()) {
        case RE::FormType::Door:      return "DOOR";
        case RE::FormType::Activator: return "ACTI";
        default:                      return "other";
        }
    }

    // GAME THREAD. Re-read and log the open state of `a_refs` ("after" an event).
    void LogOpenStates(RE::FormID a_actor, const std::vector<WatchedRef>& a_refs, const char* a_when) {
        for (const auto& w : a_refs) {
            auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(w.ref);
            auto* base = ref ? ref->GetBaseObject() : nullptr;
            if (!ref || !base || base->GetFormID() != w.base) {
                spdlog::info("[travel-gate] 0x{} {}: watched ref 0x{} no longer resolves to base 0x{}.", Hex(a_actor),
                             a_when, Hex(w.ref), Hex(w.base));
                continue;
            }
            const auto st = RE::BGSOpenCloseForm::GetOpenState(ref);
            spdlog::info("[travel-gate] 0x{} {}: ref 0x{} base 0x{} {} GetOpenState={}({}) disabled={}.", Hex(a_actor),
                         a_when, Hex(w.ref), Hex(w.base), GateTypeName(base), OpenStateName(st),
                         static_cast<std::uint32_t>(st), ref->IsDisabled());
        }
    }

    // GAME THREAD. Re-post until `a_dueMs`, then log (the idiom MainThread.h names for a
    // task that needs a later frame).
    void RereadLater(RE::FormID a_actor, std::vector<WatchedRef> a_refs, std::uint64_t a_dueMs) {
        apmf::mainthread::Post([a_actor, refs = std::move(a_refs), a_dueMs]() mutable {
            if (apmf::clock::MonotonicMs() < a_dueMs) {
                RereadLater(a_actor, std::move(refs), a_dueMs);
                return;
            }
            LogOpenStates(a_actor, refs, "4 s after the event");
        });
    }

    // ANY THREAD (the sinks). If `a_ref` is watched or near a watched stall, log one event
    // line and schedule the main-thread re-reads. Returns quietly otherwise.
    void OnGateEvent(const char* a_kind, RE::TESObjectREFR* a_ref, RE::TESObjectREFR* a_by, int a_opened) {
        if (!a_ref || g_watchCount.load(std::memory_order_relaxed) == 0) return;
        const RE::FormID   refId = a_ref->GetFormID();
        const auto*        base  = a_ref->GetBaseObject();
        const RE::FormID   space = SpaceOf(a_ref);
        const RE::NiPoint3 pos   = a_ref->GetPosition();
        const std::uint64_t now  = apmf::clock::MonotonicMs();

        RE::FormID              actor = 0;
        float                   dist  = 0.0f;
        bool                    listed = false;
        std::vector<WatchedRef> refs;
        {
            std::lock_guard lk(g_watchMx);
            for (auto& w : g_watches) {
                if (now >= w.untilMs || w.lines >= kWatchLinesMax) continue;
                bool inList = false;
                for (const auto& r : w.refs) inList = inList || r.ref == refId;
                const float d = pos.GetDistance(w.stall);
                if (!inList && (space == 0 || space != w.space || d > kWatchRadius)) continue;
                ++w.lines;
                actor  = w.actor;
                dist   = d;
                listed = inList;
                refs   = w.refs;
                break;
            }
        }
        if (actor == 0) return;

        const auto* player = RE::PlayerCharacter::GetSingleton();
        spdlog::info("[travel-gate] 0x{} {} EVENT: ref 0x{} base 0x{} {} {}by 0x{}{}, {:.0f}u from the BLOCKED stall, "
                     "{} a reference the probe listed.",
                     Hex(actor), a_kind, Hex(refId), Hex(base ? base->GetFormID() : 0), GateTypeName(base),
                     a_opened < 0 ? "" : (a_opened ? "OPENED " : "CLOSED "), Hex(a_by ? a_by->GetFormID() : 0),
                     (a_by && a_by == player) ? " (the player)" : "", dist, listed ? "IS" : "is NOT");
        // The event's own ref is read too, if the probe had not listed it.
        if (!listed && base) refs.push_back(WatchedRef{ refId, base->GetFormID() });
        apmf::mainthread::Post([actor, refs] { LogOpenStates(actor, refs, "right after the event"); });
        RereadLater(actor, refs, now + kRereadDelayMs);
    }

    class GateEventSink final : public RE::BSTEventSink<RE::TESOpenCloseEvent>,
                                public RE::BSTEventSink<RE::TESActivateEvent> {
    public:
        static GateEventSink* GetSingleton() { static GateEventSink s; return &s; }

        RE::BSEventNotifyControl ProcessEvent(const RE::TESOpenCloseEvent* a_event,
                                              RE::BSTEventSource<RE::TESOpenCloseEvent>*) override {
            try {
                if (a_event) OnGateEvent("OPEN-CLOSE", a_event->ref.get(), a_event->activeRef.get(), a_event->opened ? 1 : 0);
            } catch (...) {
            }
            return RE::BSEventNotifyControl::kContinue;
        }

        RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent* a_event,
                                              RE::BSTEventSource<RE::TESActivateEvent>*) override {
            try {
                if (a_event) OnGateEvent("ACTIVATE", a_event->objectActivated.get(), a_event->actionRef.get(), -1);
            } catch (...) {
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    // ---- Passive: OnPackageEnd for a travel-slot package (the DONE-WHILE-WALKING diagnostic) ----
    // The sink runs on whatever thread the engine sends the event from, so it touches NOTHING
    // that is game-thread-only: it stamps (actor -> package, time) under its own mutex for the
    // kEnd of one of OUR slot packages, and Poll (game thread) reads it. It never acts.
    struct EndRec {
        RE::FormID    package = 0;
        std::uint64_t ms      = 0;
    };
    std::mutex                                 g_endMx;
    std::unordered_map<RE::FormID, EndRec>     g_endRec;   // guarded by g_endMx
    std::atomic<bool>                          g_endSinkReady{ false };

    class PackageEndSink final : public RE::BSTEventSink<RE::TESPackageEvent> {
    public:
        static PackageEndSink* GetSingleton() { static PackageEndSink s; return &s; }

        RE::BSEventNotifyControl ProcessEvent(const RE::TESPackageEvent* a_event,
                                              RE::BSTEventSource<RE::TESPackageEvent>*) override {
            try {
                if (a_event && (a_event->type == 0 || a_event->type == 1) && a_event->actor) {
                    bool ours = false;
                    for (std::size_t i = 0; i < kTravelSlots; ++i)
                        if (g_pkg[i] && g_pkg[i]->GetFormID() == a_event->package) { ours = true; break; }
                    if (ours) {
                        std::lock_guard lk(g_endMx);
                        if (a_event->type == 1)
                            g_endRec[a_event->actor->GetFormID()] = EndRec{ a_event->package, apmf::clock::MonotonicMs() };
                        else
                            g_endRec.erase(a_event->actor->GetFormID());   // the package (re)started: no longer ended
                    }
                }
            } catch (...) {
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    // GAME THREAD (Poll, after the arrival test failed). If the engine ended this leg's own package
    // since the leg started, the package is current and DONE at its destination while the actor is
    // still outside the radius: the same package kept without a restart (HoldAtCell's note).
    void NoteDoneWhileWalking(RE::FormID a_id, Leg& a_leg, const RE::Actor* a_actor, const RE::TESObjectREFR* a_dest,
                              float a_dist) {
        if (!g_endSinkReady.load(std::memory_order_acquire) || a_leg.doneWhileWalking) return;
        if (a_leg.slot < 0 || !g_pkg[a_leg.slot]) return;
        EndRec rec{};
        {
            std::lock_guard lk(g_endMx);
            auto it = g_endRec.find(a_id);
            if (it == g_endRec.end()) return;
            rec = it->second;
            if (rec.package != g_pkg[a_leg.slot]->GetFormID() || rec.ms < a_leg.legStartedMs) return;
            g_endRec.erase(it);
        }
        a_leg.doneWhileWalking = true;
        a_leg.doneDist         = a_dist;
        // PASSIVE geometry (review F2 of 42b0e2b): the ground-plane distance and the height difference, so a field
        // log shows whether the engine's stop and the 3D arrival test disagree on height or on reach, and how far
        // the destination has moved since this leg started (-1 = not recorded).
        const RE::NiPoint3 ap    = a_actor->GetPosition();
        const RE::NiPoint3 dp    = a_dest->GetPosition();
        const float        xy    = std::sqrt((ap.x - dp.x) * (ap.x - dp.x) + (ap.y - dp.y) * (ap.y - dp.y));
        const float        dz    = dp.z - ap.z;
        const float        moved = a_leg.destPosValid ? dp.GetDistance(a_leg.destPosAtStart) : -1.0f;
        spdlog::warn("[travel-leg] DONE-WHILE-WALKING {:.0f} -- 0x{} package 0x{} (slot {}) sent OnPackageEnd {} ms "
                     "ago while the actor is {:.0f}u from destination 0x{} (XY {:.0f}u, dz {:.0f}u; arrival radius "
                     "{:.0f}u; the destination moved {:.0f}u since the leg started): the engine ended it outside the "
                     "radius. If the next poll still fails the arrival test, the leg is re-issued on a fresh slot when "
                     "the destination has moved, or ends STUCK ({} of {} restarts used).",
                     a_dist, Hex(a_id), Hex(rec.package), a_leg.slot, apmf::clock::MonotonicMs() - rec.ms, a_dist,
                     Hex(a_leg.destId), xy, dz, a_leg.radius, moved, a_leg.doneRestarts, kDoneRestartMax);
    }

    // The STUCK text for a leg whose own package was seen DONE outside the radius. `a_tail` says what ended it
    // (the safety net, or the restart budget). GAME THREAD.
    std::string DoneStuckWhy(RE::Actor* a_actor, const Leg& a_leg, const char* a_tail) {
        const RE::TESPackage* curPkg    = a_actor->GetCurrentPackage();
        const bool            stillOurs = a_leg.slot >= 0 && g_pkg[a_leg.slot] && curPkg == g_pkg[a_leg.slot];
        return stillOurs
                   ? std::format("STUCK -- our package is current and DONE at the old destination: the engine sent "
                                 "OnPackageEnd {:.0f}u from the destination (radius {:.0f}u) and kept the same package "
                                 "without restarting it, so the actor stood still {}",
                                 a_leg.doneDist, a_leg.radius, a_tail)
                   : std::format("STUCK -- OnPackageEnd for our package was seen {:.0f}u from the destination (radius "
                                 "{:.0f}u); the current package now is 0x{} ({})",
                                 a_leg.doneDist, a_leg.radius, Hex(curPkg ? curPkg->GetFormID() : 0), a_tail);
    }

    // GAME THREAD (Poll, ref leg, after the arrival test failed AGAIN on a poll after the one that saw
    // DONE-WHILE-WALKING). See kDoneRestartMax. Restart in place on a fresh slot, or, with the budget spent,
    // end STUCK now with the DONE text (a failure hold: HoldAfterFailure keeps the offer while the claim stands).
    // ONLY A MOVED DESTINATION IS RESTARTED (review F2 of 42b0e2b; field: 173u / 170u on LoreRim v2.7.2, 92u / 50u
    // on v2.7.0 half a second after the start, both at a destination standing still). A restart makes the engine
    // path again to where the destination is NOW; if it has not moved at least as far as the actor stands outside
    // the radius (dist - radius) since this leg started, the new package would stop at the same place, so the
    // restart is futile: the leg ends STUCK at once instead, named for what it is. No radius margin is invented.
    void RestartAfterDone(RE::FormID a_id, Leg& a_leg, RE::Actor* a_actor, const RE::TESObjectREFR* a_dest,
                          float a_dist) {
        const float shortBy = a_dist - a_leg.radius;
        const float moved   = a_leg.destPosValid ? a_dest->GetPosition().GetDistance(a_leg.destPosAtStart) : 0.0f;
        if (moved < shortBy) {
            const std::string tail = std::format(
                "-- destination static (moved {:.0f}u since the leg started, the actor is {:.0f}u outside the radius): "
                "the engine's stop disagrees with the arrival test, so a restart would stop at the same place",
                moved, shortBy);
            HoldAfterFailure(a_id, a_leg, DoneStuckWhy(a_actor, a_leg, tail.c_str()).c_str(),
                             APMF_API::kLeg_StuckTimeout);
            return;
        }
        if (a_leg.doneRestarts >= kDoneRestartMax) {
            const std::string tail = std::format("after {} fresh-slot restart(s), still {:.0f}u away", a_leg.doneRestarts,
                                                 a_dist);
            HoldAfterFailure(a_id, a_leg, DoneStuckWhy(a_actor, a_leg, tail.c_str()).c_str(),
                             APMF_API::kLeg_StuckTimeout);
            return;
        }
        const int oldSlot = a_leg.slot;
        ++a_leg.doneRestarts;
        if (StartOnFreshSlot(a_id, a_leg, true)) {
            spdlog::warn("[travel-leg] 0x{} DONE-WHILE-WALKING RESTART {} of {} -- {:.0f}u from destination 0x{} "
                         "(radius {:.0f}u) a poll after the engine ended the walk: the leg is re-issued on slot {} "
                         "(old slot {} released after the new offer was filed), so the engine paths again to the "
                         "destination's current position.",
                         Hex(a_id), a_leg.doneRestarts, kDoneRestartMax, a_dist, Hex(a_leg.destId), a_leg.radius,
                         a_leg.slot, oldSlot);
        } else {
            // StartLeg logged why and recorded kLeg_Failed; the old offer and slot are back on the leg. The claim
            // is unchanged, so this is a STUCK end, held like any other.
            const std::string tail = std::format("and the fresh-slot restart {} of {} could not start (logged above)",
                                                 a_leg.doneRestarts, kDoneRestartMax);
            HoldAfterFailure(a_id, a_leg, DoneStuckWhy(a_actor, a_leg, tail.c_str()).c_str(),
                             APMF_API::kLeg_StuckTimeout);
        }
    }

    // GAME THREAD (Poll, at a BLOCKED end). See the section header.
    void GateProbe(RE::FormID a_id, RE::Actor* a_actor, const RE::NiPoint3& a_stall) {
        if (!g_probeReady.load(std::memory_order_acquire)) return;   // why was logged once at Install
        const std::uint64_t now = apmf::clock::MonotonicMs();
        if (auto it = g_lastProbe.find(a_id); it != g_lastProbe.end() && now - it->second.first < kProbeRepeatMs &&
                                              it->second.second.GetDistance(a_stall) < 256.0f) {
            spdlog::info("[travel-gate] 0x{} BLOCKED again at the same place within {} s -- probe not repeated.",
                         Hex(a_id), kProbeRepeatMs / 1000);
            return;
        }
        g_lastProbe[a_id] = { now, a_stall };

        auto* cell = a_actor->GetParentCell();
        if (!cell) {
            spdlog::info("[travel-gate] 0x{} BLOCKED: the actor has no parent cell; nothing to scan.", Hex(a_id));
            return;
        }
        // The cells to scan: the actor's own, plus (outdoors) the loaded exterior cells
        // under the four corners of the probe square, resolved by coordinates with the
        // same verified TES::GetCell PositionCast uses. Only attached cells of the same
        // worldspace; each once.
        std::vector<RE::TESObjectCELL*> cells{ cell };
        if (cell->IsExteriorCell()) {
            auto*       tes = RE::TES::GetSingleton();
            const auto* ws  = cell->GetRuntimeData().worldSpace;
            for (const float dx : { -kProbeRadius, kProbeRadius }) {
                for (const float dy : { -kProbeRadius, kProbeRadius }) {
                    auto* c = tes ? tes->GetCell(RE::NiPoint3{ a_stall.x + dx, a_stall.y + dy, a_stall.z }) : nullptr;
                    if (!c || !c->IsExteriorCell() || !c->IsAttached() || c->GetRuntimeData().worldSpace != ws) continue;
                    if (std::find(cells.begin(), cells.end(), c) == cells.end()) cells.push_back(c);
                }
            }
        }

        struct Hit {
            float                            dist;
            RE::NiPointer<RE::TESObjectREFR> ref;
        };
        std::vector<Hit> hits;
        for (auto* c : cells) {
            c->ForEachReferenceInRange(a_stall, kProbeRadius, [&](RE::TESObjectREFR* r_p) {
                RE::TESObjectREFR& r = *r_p;  // upstream sync: ForEach callbacks take a pointer
                const auto* b = r.GetBaseObject();
                if (b && (b->GetFormType() == RE::FormType::Door || b->GetFormType() == RE::FormType::Activator))
                    hits.push_back(Hit{ r.GetPosition().GetDistance(a_stall), RE::NiPointer<RE::TESObjectREFR>(&r) });
                return RE::BSContainer::ForEachResult::kContinue;
            });
        }
        std::sort(hits.begin(), hits.end(), [](const Hit& x, const Hit& y) { return x.dist < y.dist; });

        spdlog::info("[travel-gate] 0x{} BLOCKED at {:.0f},{:.0f},{:.0f} (cell 0x{}): {} DOOR/ACTI reference(s) within "
                     "{:.0f}u across {} cell(s){}.",
                     Hex(a_id), a_stall.x, a_stall.y, a_stall.z, Hex(cell->GetFormID()), hits.size(), kProbeRadius,
                     cells.size(), hits.size() > kProbeMaxRefs ? " -- the nearest are listed" : "");

        std::vector<WatchedRef> watched;
        for (std::size_t i = 0; i < hits.size() && i < kProbeMaxRefs; ++i) {
            auto*       r    = hits[i].ref.get();
            const auto* base = r->GetBaseObject();
            if (!base) continue;
            const std::uint32_t rf = base->GetFormFlags();
            const auto          st = RE::BGSOpenCloseForm::GetOpenState(r);
            const char*         ed = base->GetFormEditorID();
            const char*         nm = r->GetName();
            spdlog::info("[travel-gate] 0x{}   #{} ref 0x{} base 0x{} '{}' '{}' {} recordFlags 0x{} obstacle={} "
                         "navmeshFilter={} GetOpenState={}({}) disabled={} dist {:.0f}.",
                         Hex(a_id), i, Hex(r->GetFormID()), Hex(base->GetFormID()), ed ? ed : "", nm ? nm : "",
                         GateTypeName(base), Hex(rf, 8), (rf & (1u << 25)) != 0, (rf & (1u << 26)) != 0,
                         OpenStateName(st), static_cast<std::uint32_t>(st), r->IsDisabled(), hits[i].dist);
            watched.push_back(WatchedRef{ r->GetFormID(), base->GetFormID() });
        }

        {
            std::lock_guard lk(g_watchMx);
            std::erase_if(g_watches, [now](const GateWatch& w) { return now >= w.untilMs; });
            if (g_watches.size() >= kWatchMax) g_watches.erase(g_watches.begin());   // the oldest goes
            g_watches.push_back(GateWatch{ a_id, SpaceOf(a_actor), a_stall, now + kWatchMs, 0, std::move(watched) });
            g_watchCount.store(static_cast<std::uint32_t>(g_watches.size()), std::memory_order_relaxed);
        }
        spdlog::info("[travel-gate] 0x{} watching OPEN-CLOSE and ACTIVATE events on those references and within {:.0f}u "
                     "of the stall for {} min (at most {} event lines).",
                     Hex(a_id), kWatchRadius, kWatchMs / 60000, kWatchLinesMax);
    }

    // ---- PASSIVE GATE PROBE 2 ([Travel] bGateProbe2) -----------------------------------
    // Probe 1 (above) could not tell a gate from anything else: every ACTIVATOR reads
    // GetOpenState == Closed, and no stall in the 2026-09-26 field sessions sat next to a
    // gate. Probe 2 asks the questions a reachability query would have to rely on, per
    // BLOCKED leg, and CHANGES NOTHING (reads, logs, forgets):
    //   (1) the destination: its position, whether it lies over a navmesh triangle, and
    //       the vertical gap to that triangle (a chest under the floor, an item upstairs);
    //   (2) the navmesh at the stall and at the destination: navmesh form id, triangle
    //       index and flags, and that mesh's doorPortals / closedDoors / obstacles /
    //       triangleToObstacleMap sizes, plus whether the triangle is a key of that map;
    //   (4) every DOOR / ACTIVATOR / Obstacle-flagged reference whose BOUND BOX lies within
    //       kP2SegMargin of the stall->destination segment (not a disc around the stall),
    //       with the base's plugin, and for doors and activators their behaviour-graph
    //       state (the OpenClose state machine's current state) and their Havok collision
    //       (in the physics world, layer, motion type, the body node's height over the
    //       reference origin -- a raised portcullis shows here).
    //   (3) the engine's own path goal is NOT read: no layout for MovementPathManager /
    //       BSPathingSolution exists anywhere, and the RE is its own round (STATUS).
    // Layout (all verified on 1.6.1170 AND 1.5.97; spec.json layout_facts, VERIFIED-ADDRESSES):
    //   BSNavmesh (NavMesh + 0x28): vertices 0x10 (0xC each), triangles 0x28 (0x10 each:
    //   u16 vertices[3], flags u16 @0xC), doorPortals 0x58, closedDoors 0x70, obstacles 0xD0,
    //   triangleToObstacleMap 0xE8 (a BSTHashMap<u16, ptr>*) -- the BSNavmesh destructor and
    //   GetEdgeVertices on both builds. CommonLib's BSNavmesh declares exactly these.
    //   Havok members come from the engine's own hkClassMember reflection (identical on both):
    //   hkbBehaviorGraph.rootGenerator 0x80 / rootGeneratorClone 0x90, hkbStateMachine
    //   currentStateId 0x80 / isActive 0x88 / states 0x90, StateInfo name 0x60 / stateId 0x68,
    //   hkbCharacter.behaviorGraph 0x58, hkpWorldObject world 0x10 / collisionFilterInfo 0x4C,
    //   hkpRigidBody motion type 0x160. BShkbAnimationGraph.behaviorGraph (0x208) is NOT
    //   disassembled: it is read only when it equals characterInstance(0xC0).behaviorGraph
    //   and carries the verified hkbBehaviorGraph vtable. Every object is vtable-checked
    //   against a self-check row BEFORE any member of it is read.
    // GAME THREAD (Poll, at a BLOCKED end), the same seat as probe 1. What makes the navmesh
    // read safe is game-thread serialisation, NOT the cell spinLock (held only for the mesh
    // array): obstacle cuts are copy-on-write (ObstacleTaskData builds a NEW NavMesh on a
    // worker, 1.6.1170 0x4CE690, and publishes it through the manager's queue), and each mesh
    // is held by a strong reference while it is read. Bounded: once per actor per kP2RepeatMs
    // at the same place, kP2TriBudget triangles + vertices per PROBE, kP2MaxRefs refs.
    constexpr float         kP2SegMargin = 160.0f;
    constexpr std::size_t   kP2MaxRefs   = 10;
    constexpr std::size_t   kP2TriBudget = 262144;
    constexpr std::uint64_t kP2RepeatMs  = 60000;

    std::atomic<bool> g_probe2Ready{ false };
    std::uintptr_t    g_vtAnimGraph      = 0;   // written once at Install, before g_probe2Ready
    std::uintptr_t    g_vtBehaviorGraph  = 0;
    std::uintptr_t    g_vtStateMachine   = 0;
    // Last probe-2 per actor (GAME THREAD only): when and where.
    std::unordered_map<RE::FormID, std::pair<std::uint64_t, RE::NiPoint3>> g_lastProbe2;

    template <class T>
    T Rd(std::uintptr_t a_addr) {
        return *reinterpret_cast<const T*>(a_addr);
    }

    // The attached cells to search around a point: a_cell, plus (outdoors) the loaded
    // exterior cells under the corners of a 1024u square, as probe 1 does.
    void P2Cells(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_p, std::vector<RE::TESObjectCELL*>& a_out) {
        auto add = [&](RE::TESObjectCELL* c) {
            if (c && c->IsAttached() && std::find(a_out.begin(), a_out.end(), c) == a_out.end()) a_out.push_back(c);
        };
        add(a_cell);
        if (!a_cell || !a_cell->IsExteriorCell()) return;
        auto*       tes = RE::TES::GetSingleton();
        const auto* ws  = a_cell->GetRuntimeData().worldSpace;
        for (const float dx : { -kProbeRadius, 0.0f, kProbeRadius }) {
            for (const float dy : { -kProbeRadius, 0.0f, kProbeRadius }) {
                auto* c = tes ? tes->GetCell(RE::NiPoint3{ a_p.x + dx, a_p.y + dy, a_p.z }) : nullptr;
                if (c && c->IsExteriorCell() && c->GetRuntimeData().worldSpace == ws) add(c);
            }
        }
    }

    struct MeshSpot {
        RE::FormID    mesh      = 0;
        std::uint32_t tri       = 0xFFFFFFFFu;
        std::uint16_t triFlags  = 0;
        float         gap       = 0.0f;     // point z minus the triangle's z there (+ = above)
        bool          onMesh    = false;    // a triangle lies under/over the point in XY
        float         nearVert  = -1.0f;    // 3D distance to the nearest vertex (any mesh)
        std::uint32_t doorPortals = 0, closedDoors = 0, obstacles = 0;
        std::int64_t  obsMap    = -1;       // -1 == no map allocated
        bool          mapped    = false;    // `tri` is a key of triangleToObstacleMap
        std::uint32_t meshes    = 0;
        std::size_t   tris      = 0;
        bool          budgetHit = false;
    };

    // Locates a_p on the loaded navmesh of a_cells. Among the triangles whose XY contains
    // the point, the one with the smallest |vertical gap| wins. Reads only.
    void P2Locate(const std::vector<RE::TESObjectCELL*>& a_cells, const RE::NiPoint3& a_p, MeshSpot& o,
                  std::size_t& a_work) {
        float bestAbs  = std::numeric_limits<float>::max();
        float bestVert = std::numeric_limits<float>::max();
        for (auto* cell : a_cells) {
            auto&               rd = cell->GetRuntimeData();
            RE::BSSpinLockGuard lock(rd.spinLock);
            auto*               arr = rd.navMeshes;
            if (!arr) continue;
            for (const auto& meshPtr : arr->navMeshes) {
                RE::NavMesh* nm = meshPtr.get();
                if (!nm) continue;
                // A strong ref while read, through the BSNavmesh base (its intrusive count;
                // BSTSmartPointer<NavMesh> is ambiguous: NavMesh inherits two operator deletes).
                const RE::BSTSmartPointer<RE::BSNavmesh> hold{ static_cast<RE::BSNavmesh*>(nm) };
                const RE::BSNavmesh&                     bn = *hold;
                ++o.meshes;
                const auto& vs = bn.vertices;
                const std::uint32_t vcount = vs.size();
                for (const auto& v : vs) {
                    if (++a_work > kP2TriBudget) {
                        o.budgetHit = true;
                        break;
                    }
                    const float d = a_p.GetDistance(v.location);
                    if (d < bestVert) bestVert = d;
                }
                bool   hitHere = false;
                std::uint32_t hitTri = 0;
                for (std::uint32_t t = 0; t < bn.triangles.size(); ++t) {
                    if (o.budgetHit || ++a_work > kP2TriBudget) {
                        o.budgetHit = true;
                        break;
                    }
                    ++o.tris;
                    const auto& tr = bn.triangles[t];
                    if (tr.triangleFlags.all(RE::BSNavmeshTriangle::TriangleFlag::kDeleted)) continue;
                    if (tr.vertices[0] >= vcount || tr.vertices[1] >= vcount || tr.vertices[2] >= vcount) continue;
                    const auto& p0 = vs[tr.vertices[0]].location;
                    const auto& p1 = vs[tr.vertices[1]].location;
                    const auto& p2 = vs[tr.vertices[2]].location;
                    const float den = (p1.y - p2.y) * (p0.x - p2.x) + (p2.x - p1.x) * (p0.y - p2.y);
                    if (std::fabs(den) < 1e-6f) continue;
                    const float a = ((p1.y - p2.y) * (a_p.x - p2.x) + (p2.x - p1.x) * (a_p.y - p2.y)) / den;
                    const float b = ((p2.y - p0.y) * (a_p.x - p2.x) + (p0.x - p2.x) * (a_p.y - p2.y)) / den;
                    const float c = 1.0f - a - b;
                    constexpr float eps = -1e-4f;
                    if (a < eps || b < eps || c < eps) continue;
                    const float gap = a_p.z - (a * p0.z + b * p1.z + c * p2.z);
                    if (std::fabs(gap) < bestAbs) {
                        bestAbs    = std::fabs(gap);
                        o.gap      = gap;
                        o.tri      = t;
                        o.triFlags = tr.triangleFlags.underlying();
                        o.onMesh   = true;
                        hitHere    = true;
                        hitTri     = t;
                    }
                }
                if (hitHere) {
                    o.mesh        = nm->GetFormID();
                    o.doorPortals = bn.doorPortals.size();
                    o.closedDoors = bn.closedDoors.size();
                    o.obstacles   = bn.obstacles.size();
                    o.obsMap      = -1;
                    o.mapped      = false;
                    if (const auto* map = bn.triangleToObstacleMap) {
                        o.obsMap = static_cast<std::int64_t>(map->size());
                        for (const auto& e : *map) {
                            if (e.first == hitTri) {
                                o.mapped = true;
                                break;
                            }
                        }
                    }
                }
                if (o.budgetHit) break;
            }
            if (o.budgetHit) break;
        }
        if (bestVert < std::numeric_limits<float>::max()) o.nearVert = bestVert;
    }

    std::string P2SpotText(const MeshSpot& s) {
        if (s.meshes == 0) return "NO NAVMESH loaded in the searched cells";
        std::string t = s.onMesh ? std::format("ON-MESH nav 0x{} tri #{} flags 0x{} gap {:+.0f}u; mesh doorPortals {} "
                                               "closedDoors {} obstacles {} obstacleMap {} triMapped={}",
                                               Hex(s.mesh), s.tri, Hex(s.triFlags, 4), s.gap, s.doorPortals,
                                               s.closedDoors, s.obstacles, s.obsMap, s.mapped)
                                 : std::string("OFF-MESH (no triangle under or over it in XY)");
        t += std::format("; nearest vertex {:.0f}u; {} mesh(es), {} triangle(s) read{}", s.nearVert, s.meshes, s.tris,
                         s.budgetHit ? " -- BUDGET HIT, result partial" : "");
        return t;
    }

    // The OpenClose state machine's current state, read from a vtable-verified hkbStateMachine.
    std::string P2Sm(std::uintptr_t a_sm) {
        if (!a_sm) return "none";
        if (Rd<std::uintptr_t>(a_sm) != g_vtStateMachine) return "not-a-state-machine";
        const auto cur    = Rd<std::int32_t>(a_sm + 0x80);
        const bool active = Rd<bool>(a_sm + 0x88);
        const auto data   = Rd<std::uintptr_t>(a_sm + 0x90);
        const auto n      = Rd<std::int32_t>(a_sm + 0x98);
        std::string name  = "?";
        for (std::int32_t i = 0; data && i < n && i < 64; ++i) {
            const auto si = Rd<std::uintptr_t>(data + 8 * static_cast<std::uintptr_t>(i));
            if (si && Rd<std::int32_t>(si + 0x68) == cur) {
                const auto np = Rd<std::uintptr_t>(si + 0x60) & ~static_cast<std::uintptr_t>(1);
                name          = np ? reinterpret_cast<const char*>(np) : "";
                break;
            }
        }
        return std::format("state {} '{}' active={} ({} states)", cur, name, active, n);
    }

    std::string P2Graph(RE::TESObjectREFR* a_ref) {
        RE::BSTSmartPointer<RE::BSAnimationGraphManager> mgr;
        if (!a_ref->GetAnimationGraphManager(mgr) || !mgr) return "graph none";
        std::string out = std::format("graphs {}", mgr->graphs.size());
        for (std::uint32_t i = 0; i < mgr->graphs.size() && i < 2; ++i) {
            const auto g = reinterpret_cast<std::uintptr_t>(mgr->graphs[i].get());
            if (!g) continue;
            if (Rd<std::uintptr_t>(g) != g_vtAnimGraph) {
                out += std::format(" [{}] not a BShkbAnimationGraph", i);
                continue;
            }
            const auto bg = Rd<std::uintptr_t>(g + 0x208);
            if (!bg || bg != Rd<std::uintptr_t>(g + 0xC0 + 0x58)) {
                out += std::format(" [{}] behaviorGraph layout DISAGREES -- not read", i);
                continue;
            }
            if (Rd<std::uintptr_t>(bg) != g_vtBehaviorGraph) {
                out += std::format(" [{}] behaviorGraph vtable mismatch -- not read", i);
                continue;
            }
            out += std::format(" [{}] live (clone): {}; template: {}", i, P2Sm(Rd<std::uintptr_t>(bg + 0x90)),
                               P2Sm(Rd<std::uintptr_t>(bg + 0x80)));
        }
        return out;
    }

    // Havok collision of the reference's 3D: up to 3 bodies from the first 64 nodes.
    std::string P2Collision(RE::TESObjectREFR* a_ref) {
        auto* root = a_ref->Get3D();
        if (!root) return "3D not loaded";
        std::vector<RE::NiAVObject*> stack{ root };
        std::string out;
        int         nodes = 0, bodies = 0;
        while (!stack.empty() && nodes < 64 && bodies < 3) {
            auto* node = stack.back();
            stack.pop_back();
            ++nodes;
            if (auto* co = node->collisionObject.get()) {
                auto* nco  = co->AsBhkNiCollisionObject();
                auto* body = nco ? nco->body.get() : nullptr;
                const auto wo = body ? reinterpret_cast<std::uintptr_t>(body->referencedObject.get()) : 0;
                if (wo) {
                    ++bodies;
                    const bool rigid  = body->AsBhkRigidBody() != nullptr;
                    const auto filter = Rd<std::uint32_t>(wo + 0x4C);
                    out += std::format("{}body on '{}' inWorld={} layer {} motion {} dz {:+.0f}", out.empty() ? "" : "; ",
                                       node->name.c_str(), Rd<std::uintptr_t>(wo + 0x10) != 0, filter & 0x7F,
                                       rigid ? std::format("{}", Rd<std::uint8_t>(wo + 0x160)) : std::string("n/a"),
                                       node->world.translate.z - root->world.translate.z);
                }
            }
            if (auto* n = node->AsNode()) {
                auto& ch = n->GetChildren();
                for (std::uint16_t i = 0; i < ch.capacity(); ++i)
                    if (auto* c = ch[i].get()) stack.push_back(c);
            }
        }
        return out.empty() ? std::format("no collision body in {} node(s)", nodes) : out;
    }

    // GAME THREAD (Poll, at a BLOCKED end). See the section header. a_dest is the leg's
    // destination (a reference, or null for a point leg); a_destPos its position.
    void GateProbe2(RE::FormID a_id, RE::Actor* a_actor, const RE::NiPoint3& a_stall, RE::TESObjectREFR* a_dest,
                    RE::FormID a_destId, bool a_haveDest, const RE::NiPoint3& a_destPos) {
        if (!g_probe2Ready.load(std::memory_order_acquire)) return;
        const std::uint64_t now = apmf::clock::MonotonicMs();
        if (auto it = g_lastProbe2.find(a_id); it != g_lastProbe2.end() && now - it->second.first < kP2RepeatMs &&
                                               it->second.second.GetDistance(a_stall) < 256.0f)
            return;   // probe 1's "not repeated" line already says so
        g_lastProbe2[a_id] = { now, a_stall };
        const auto t0 = std::chrono::steady_clock::now();

        auto* cell = a_actor->GetParentCell();
        std::vector<RE::TESObjectCELL*> stallCells;
        P2Cells(cell, a_stall, stallCells);
        std::size_t work = 0;   // one triangle + vertex budget for the whole probe
        MeshSpot    stallSpot;
        P2Locate(stallCells, a_stall, stallSpot, work);

        MeshSpot                        destSpot;
        std::vector<RE::TESObjectCELL*> destCells;
        if (a_haveDest) {
            RE::TESObjectCELL* dc = a_dest ? a_dest->GetParentCell() : nullptr;
            if (!dc && cell && cell->IsExteriorCell()) {
                auto* tes = RE::TES::GetSingleton();
                dc        = tes ? tes->GetCell(a_destPos) : nullptr;
            }
            P2Cells(dc ? dc : cell, a_destPos, destCells);
            P2Locate(destCells, a_destPos, destSpot, work);
        }

        // (4) references whose bound box is near the stall->destination segment.
        struct SegHit {
            float                            dist;
            float                            along;
            bool                             box;
            RE::NiPointer<RE::TESObjectREFR> ref;
        };
        std::vector<SegHit> hits;
        float               segLen = 0.0f;
        if (a_haveDest) {
            std::vector<RE::TESObjectCELL*> cells = stallCells;
            for (auto* c : destCells)
                if (std::find(cells.begin(), cells.end(), c) == cells.end()) cells.push_back(c);
            const RE::NiPoint3 seg   = a_destPos - a_stall;
            segLen                   = seg.Length();
            const RE::NiPoint3 mid   = a_stall + seg * 0.5f;
            const std::uint32_t n    = std::clamp(static_cast<std::uint32_t>(segLen / 32.0f) + 1u, 2u, 256u);
            // Collect under the cell lock (types and flags only), measure after it.
            std::vector<RE::NiPointer<RE::TESObjectREFR>> cand;
            for (auto* c : cells) {
                c->ForEachReferenceInRange(mid, segLen * 0.5f + kP2SegMargin + 1024.0f, [&](RE::TESObjectREFR* r_p) {
                    RE::TESObjectREFR& r = *r_p;  // upstream sync: ForEach callbacks take a pointer
                    const auto* b = r.GetBaseObject();
                    if (!b) return RE::BSContainer::ForEachResult::kContinue;
                    const bool gateType = b->GetFormType() == RE::FormType::Door ||
                                          b->GetFormType() == RE::FormType::Activator;
                    if (gateType || (b->GetFormFlags() & (1u << 25)) != 0)
                        cand.emplace_back(RE::NiPointer<RE::TESObjectREFR>(&r));
                    return RE::BSContainer::ForEachResult::kContinue;
                });
            }
            for (auto& rp : cand) {
                {
                    auto&       r    = *rp;
                    const auto* b    = r.GetBaseObject();
                    if (!b) continue;
                    auto*       root = r.Get3D();
                    const auto& bd   = b->boundData;
                    const bool  box  = root && (bd.boundMin.x != bd.boundMax.x || bd.boundMin.y != bd.boundMax.y ||
                                              bd.boundMin.z != bd.boundMax.z);
                    const RE::NiTransform inv = box ? root->world.Invert() : RE::NiTransform{};
                    const float           scl = box ? root->world.scale : 1.0f;
                    float best = std::numeric_limits<float>::max(), bestT = 0.0f;
                    for (std::uint32_t k = 0; k < n; ++k) {
                        const float        t = static_cast<float>(k) / static_cast<float>(n - 1);
                        const RE::NiPoint3 p = a_stall + seg * t;
                        float              d;
                        if (box) {
                            const RE::NiPoint3 l = inv * p;
                            const float dx = std::max({ bd.boundMin.x - l.x, 0.0f, l.x - bd.boundMax.x });
                            const float dy = std::max({ bd.boundMin.y - l.y, 0.0f, l.y - bd.boundMax.y });
                            const float dz = std::max({ bd.boundMin.z - l.z, 0.0f, l.z - bd.boundMax.z });
                            d              = std::sqrt(dx * dx + dy * dy + dz * dz) * scl;
                        } else {
                            d = p.GetDistance(r.GetPosition());
                        }
                        if (d < best) {
                            best  = d;
                            bestT = t;
                        }
                    }
                    if (best <= kP2SegMargin) hits.push_back(SegHit{ best, bestT * segLen, box, rp });
                }
            }
            std::sort(hits.begin(), hits.end(), [](const SegHit& x, const SegHit& y) { return x.along < y.along; });
        }
        const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();

        // The compact line, then the detail block.
        spdlog::info("[travel-gate2] 0x{} BLOCKED at {:.0f},{:.0f},{:.0f} -> dest 0x{} {} | stall {} | dest {} | {} "
                     "door/activator/obstacle ref(s) within {:.0f}u of the {:.0f}u segment | {} us",
                     Hex(a_id), a_stall.x, a_stall.y, a_stall.z, Hex(a_destId),
                     a_haveDest ? std::format("at {:.0f},{:.0f},{:.0f}", a_destPos.x, a_destPos.y, a_destPos.z)
                                : std::string("(position unknown)"),
                     stallSpot.onMesh ? std::format("nav 0x{}#{} gap {:+.0f}", Hex(stallSpot.mesh), stallSpot.tri, stallSpot.gap)
                                      : std::string("OFF-MESH"),
                     !a_haveDest ? std::string("-")
                     : destSpot.onMesh ? std::format("nav 0x{}#{} gap {:+.0f}", Hex(destSpot.mesh), destSpot.tri, destSpot.gap)
                                       : std::string("OFF-MESH"),
                     hits.size(), kP2SegMargin, segLen, us);
        spdlog::info("[travel-gate2] 0x{}   stall: {}.", Hex(a_id), P2SpotText(stallSpot));
        if (a_haveDest) spdlog::info("[travel-gate2] 0x{}   dest:  {}.", Hex(a_id), P2SpotText(destSpot));
        for (std::size_t i = 0; i < hits.size() && i < kP2MaxRefs; ++i) {
            auto*       r    = hits[i].ref.get();
            const auto* base = r->GetBaseObject();
            if (!base) continue;
            const auto* file = base->GetFile(0);
            const auto  rf   = base->GetFormFlags();
            const bool  gate = base->GetFormType() == RE::FormType::Door || base->GetFormType() == RE::FormType::Activator;
            spdlog::info("[travel-gate2] 0x{}   #{} ref 0x{} base 0x{} [{}] {} recordFlags 0x{} obstacle={} navmeshFilter={} "
                         "GetOpenState={} disabled={} | {:.0f}u from the segment ({}), {:.0f}u along it | {} | {}",
                         Hex(a_id), i, Hex(r->GetFormID()), Hex(base->GetFormID()),
                         file ? std::string(file->GetFilename()) : std::string("?"), GateTypeName(base), Hex(rf, 8),
                         (rf & (1u << 25)) != 0, (rf & (1u << 26)) != 0,
                         OpenStateName(RE::BGSOpenCloseForm::GetOpenState(r)), r->IsDisabled(), hits[i].dist,
                         hits[i].box ? "bound box" : "origin, no 3D", hits[i].along, gate ? P2Graph(r) : std::string("-"),
                         P2Collision(r));
        }
        if (hits.size() > kP2MaxRefs)
            spdlog::info("[travel-gate2] 0x{}   ... {} more not listed.", Hex(a_id), hits.size() - kP2MaxRefs);
    }

    // ---- The channel -----------------------------------------------------------

    class TravelChannel final : public apmf::Channel {
    public:
        const char*      Name() const override { return "travel"; }
        int              ChannelNo() const override { return 19; }
        APMF_API::Intent ServesIntent() const override { return APMF_API::kIntent_Travel; }

        // NO test-surface hotkey. The crosshair test surface can only name ONE ref,
        // and ch.19 needs an actor AND a destination; a hotkey that sent the aimed
        // NPC to a destination APMF picked would be APMF inventing intent (CLAUDE.md
        // principle 4). Drive it from the C-ABI.

        void Engage(RE::FormID id, RE::Actor* actor, const APMF_API::APMF_Param& param) override {
            // ControlMap::EnqueueRequest already refused a claim with no destination
            // and a claim made while the channel is down, so reaching here means both
            // held at request time. Re-test anyway -- the request was enqueued on some
            // other thread, possibly frames ago.
            const bool toPos = (static_cast<std::uint32_t>(param.ival) & APMF_API::kTravel_ToPosition) != 0;
            if (param.form == 0 && !toPos) {
                spdlog::error("[travel] 0x{} engage IGNORED -- param.form is 0 (no destination).", Hex(id));
                return;
            }

            Leg leg{};
            leg.destId = param.form;
            leg.radius = ClampRadius(id, param.fval);
            leg.flags  = static_cast<std::uint32_t>(param.ival);
            if (actor && actor->IsHandleValid()) leg.actorHandle = actor->GetHandle();

            // ABI v11 position leg: the marker is placed by Compose, one hop past this
            // Drain's Publish, on the same confirmed-main seat as every other leg step.
            if (toPos) {
                if (param.form != 0) {   // ControlMap already refused this; re-tested, never trusted
                    spdlog::error("[travel] 0x{} engage IGNORED -- kTravel_ToPosition with a non-zero form.",
                                  Hex(id));
                    return;
                }
                leg.toPosition = true;
                leg.point      = RE::NiPoint3{ param.posX, param.posY, param.posZ };
                leg.destId     = 0;
                leg.destKind   = DestKind::kRef;
                g_legs[id]     = leg;
                g_legCount.store(static_cast<std::uint32_t>(g_legs.size()), std::memory_order_relaxed);
                SetLegStateFor(id, leg, APMF_API::kLeg_Pending, 0xFFFFFFFFu);
                spdlog::info("[travel] 0x{} travel facet CLAIMED -- destination POINT {:.0f},{:.0f},{:.0f} (APMF "
                             "places its own XMarker there), radius {}, flags 0x{}.",
                             Hex(id), leg.point.x, leg.point.y, leg.point.z, static_cast<std::uint32_t>(leg.radius),
                             Hex(leg.flags, 2));
                NoteCrossCellsFlag(id, leg, "engage");   // ABI v30, passive
                apmf::mainthread::Post([id] { Compose(id, "engage"); });
                return;
            }

            if (!ClassifyDestination(id, leg.destId, leg.destKind, "engage")) {
                SetLegStateFor(id, leg, APMF_API::kLeg_Failed, 0xFFFFFFFFu);   // ABI v12: the claim does nothing
                return;
            }

            const char* destName = "?";
            if (leg.destKind == DestKind::kRef) {
                auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(leg.destId);
                if (!ref) return;                       // ClassifyDestination just resolved it
                leg.destHandle = ref->CreateRefHandle();
                if (ref->GetName()) destName = ref->GetName();
            } else {
                auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(leg.destId);
                if (!cell) return;
                if (cell->GetFormEditorID()) destName = cell->GetFormEditorID();
            }

            g_legs[id] = leg;
            g_legCount.store(static_cast<std::uint32_t>(g_legs.size()), std::memory_order_relaxed);
            SetLegStateFor(id, leg, APMF_API::kLeg_Pending, 0xFFFFFFFFu);

            spdlog::info("[travel] 0x{} travel facet CLAIMED -- destination {} 0x{} '{}', radius {}, "
                         "flags 0x{}.",
                         Hex(id), leg.destKind == DestKind::kCell ? "CELL" : "ref", Hex(leg.destId),
                         destName, static_cast<std::uint32_t>(leg.radius), Hex(leg.flags, 2));

            // Compose one hop past this Drain's Publish (see the ordering note).
            NoteCrossCellsFlag(id, leg, "engage");   // ABI v30, passive
            apmf::mainthread::Post([id] { Compose(id, "engage"); });
        }

        void OnOwnerChanged(RE::FormID id, RE::Actor* actor, const APMF_API::APMF_Param& param) override {
            auto it = g_legs.find(id);
            if (it == g_legs.end()) {
                // A winning claim arrived on a channel that was already engaged but
                // whose state we never built (a refused engage). Treat it as a fresh
                // engage rather than half-applying a re-point.
                Engage(id, actor, param);
                return;
            }
            Leg& leg = it->second;

            // ABI v12 (review F2): a REFUSED re-point. The claim now declares a destination
            // ch.19 cannot walk to, so the previous leg is ENDED rather than left walking to
            // a destination nobody declares any more (CLAUDE.md principle 4: enforce only
            // what was declared), and the state names the REFUSED destination as kLeg_Failed
            // so the client learns at once. The leg entry stays (not live); a later valid
            // Repoint starts a fresh leg through Compose. Nothing on `leg` is changed before
            // the refusal is decided.
            const auto refuse = [&](const char* a_why, RE::FormID a_form, const RE::NiPoint3& a_point) {
                spdlog::error("[travel] 0x{} re-point REFUSED -- {}. {}", Hex(id), a_why,
                              leg.legLive ? "The previous leg is ENDED (it no longer matches the claim)."
                                          : "No leg was running.");
                EndLeg(id, leg, "a re-point was refused", true, APMF_API::kLeg_Failed);
                SetLegState(id, APMF_API::kLeg_Failed, a_form, a_point, MirroredSpeed(id), leg.ownerHandle);
            };

            // ABI v11: a Repoint to a POINT. The current destination (a ref, a cell, or
            // the previous marker) stays in force until Compose places the new marker and
            // re-points the package; Compose then deletes the old marker.
            if ((static_cast<std::uint32_t>(param.ival) & APMF_API::kTravel_ToPosition) != 0) {
                const RE::NiPoint3 pt{ param.posX, param.posY, param.posZ };
                if (param.form != 0 || !std::isfinite(pt.x) || !std::isfinite(pt.y) || !std::isfinite(pt.z)) {
                    refuse("kTravel_ToPosition needs form 0 and a finite point", param.form,
                           std::isfinite(pt.x) && std::isfinite(pt.y) && std::isfinite(pt.z) ? pt : RE::NiPoint3{});
                    return;
                }
                if (!leg.toPosition || !SamePoint(leg.point, pt)) leg.destChanged = true;
                leg.toPosition = true;
                leg.point      = pt;
                leg.radius     = ClampRadius(id, param.fval);
                leg.flags      = static_cast<std::uint32_t>(param.ival);
                spdlog::info("[travel] 0x{} travel claim RE-POINTED -- destination 0x{} -> POINT {:.0f},{:.0f},{:.0f}.",
                             Hex(id), Hex(leg.destId), pt.x, pt.y, pt.z);
                SetLegStateFor(id, leg, APMF_API::kLeg_Pending, MirroredSpeed(id));
                NoteCrossCellsFlag(id, leg, "re-point");   // ABI v30, passive
                apmf::mainthread::Post([id] { Compose(id, "re-point"); });
                return;
            }

            if (param.form == 0) {
                refuse("param.form is 0 (no destination)", 0, RE::NiPoint3{});
                return;
            }

            DestKind kind = DestKind::kRef;
            if (!ClassifyDestination(id, param.form, kind, "re-point")) {
                refuse("the destination is not a live reference or cell (logged above)", param.form, RE::NiPoint3{});
                return;
            }
            // Resolve the new reference BEFORE touching the leg, so a failure cannot leave it
            // half re-pointed (review F2).
            RE::ObjectRefHandle newHandle{};
            if (kind == DestKind::kRef) {
                auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(param.form);
                if (!ref) {
                    refuse("the destination reference no longer resolves", param.form, RE::NiPoint3{});
                    return;
                }
                newHandle = ref->CreateRefHandle();
            }

            const RE::FormID was = leg.destId;
            if (leg.toPosition || was != param.form || leg.destKind != kind) leg.destChanged = true;
            leg.toPosition = false;   // a form destination; any marker is deleted by Compose
            leg.destId     = param.form;
            leg.destKind   = kind;
            leg.destHandle = newHandle;
            leg.radius     = ClampRadius(id, param.fval);
            leg.flags      = static_cast<std::uint32_t>(param.ival);

            spdlog::info("[travel] 0x{} travel claim RE-POINTED -- destination 0x{} -> {} 0x{}.",
                         Hex(id), Hex(was), kind == DestKind::kCell ? "CELL" : "ref", Hex(leg.destId));
            SetLegStateFor(id, leg, APMF_API::kLeg_Pending, MirroredSpeed(id));

            NoteCrossCellsFlag(id, leg, "re-point");   // ABI v30, passive
            apmf::mainthread::Post([id] { Compose(id, "re-point"); });
        }

        void Release(RE::FormID id, RE::Actor* /*actor*/) override {
            auto it = g_legs.find(id);
            if (it == g_legs.end()) {
                spdlog::info("[travel] 0x{} travel facet released (nothing was started).", Hex(id));
                SetLegState(id, APMF_API::kLeg_Released, 0, RE::NiPoint3{}, 0xFFFFFFFFu,
                            APMF_API::kInvalidHandle);   // ABI v12
                return;
            }
            SetLegStateFor(id, it->second, APMF_API::kLeg_Released, MirroredSpeed(id));   // ABI v12
            const Leg leg = it->second;   // by VALUE: the entry goes away now
            g_legs.erase(it);
            g_legCount.store(static_cast<std::uint32_t>(g_legs.size()), std::memory_order_relaxed);

            spdlog::info("[travel] 0x{} travel facet RELEASED -- dropping the internal package offer.",
                         Hex(id));

            // POSTED, like every other ControlMap write here: this Release runs inside
            // Drain's apply loop, before Publish. The slot stays OWNED until the posted
            // teardown runs, so a release-then-re-request inside ONE Drain cannot hand
            // the new leg the very record the outgoing ch.9 claim is still offering
            // (there are kTravelSlots of them; it gets another).
            apmf::mainthread::Post([id, leg] {
                DropOfferAndFreeSlot(leg.hPackage, leg.slot);
                // ABI v11: the marker goes one hop after the offer release is queued
                // (RetireMarkerLater posts again from inside this Pump).
                RetireMarkerLater(id, leg.marker, leg.markerId, "the claim was released");
            });
        }

    private:
        // Build (or rebuild) the leg for `id`. Runs on the confirmed-main seat, one
        // hop past the Drain that engaged/re-pointed the claim.
        static void Compose(RE::FormID id, const char* step) {
            auto it = g_legs.find(id);
            if (it == g_legs.end()) return;   // released before this ran
            Leg& leg = it->second;

            float            basis = 0.0f;
            APMF_API::Handle owner = APMF_API::kInvalidHandle;
            if (!StillOurs(id, leg, step, &basis, &owner)) return;
            leg.basis       = basis;
            leg.ownerHandle = owner;   // ABI v12: the claim this leg now belongs to

            // ABI v11: a marker that no longer matches what the claim declares (a
            // form destination now, or a different point) is taken OFF the leg here
            // and deleted after this Compose has re-pointed or ended the leg, on every
            // exit (see the tail of this function).
            RE::ObjectRefHandle oldMarker{};
            RE::FormID          oldMarkerId = 0;
            RE::NiPoint3        oldMarkerPoint{};
            if (leg.markerId != 0 && (!leg.toPosition || !SamePoint(leg.markerPoint, leg.point))) {
                oldMarker      = leg.marker;
                oldMarkerId    = leg.markerId;
                oldMarkerPoint = leg.markerPoint;
                leg.marker   = {};
                leg.markerId = 0;
            }

            ComposeLeg(id, leg, step);
            leg.destChanged = false;   // consumed (or moot: the leg ended or never started)

            // NEVER DELETE A MARKER A LIVE SLOT STILL NAMES (review F5). If ComposeLeg
            // returned early with the leg still live and its package record still aimed
            // at the old marker (the new destination did not resolve, so nothing was
            // re-pointed), the old marker goes back on the leg: it is retired when that
            // leg ends (EndLeg frees the slot first), not now under a live offer.
            if (oldMarkerId != 0 && leg.legLive && leg.slot >= 0 && g_slotMarkerId[leg.slot] == oldMarkerId) {
                if (leg.markerId != 0) DropLegMarker(id, leg, "placed for a re-point that did not take");
                leg.marker      = oldMarker;
                leg.markerId    = oldMarkerId;
                leg.markerPoint = oldMarkerPoint;
                spdlog::info("[travel] 0x{} {}: marker 0x{} KEPT -- the live leg's package still names it; it is "
                             "deleted when the leg ends.", Hex(id), step, Hex(oldMarkerId));
                oldMarkerId = 0;
            }
            RetireMarkerLater(id, oldMarker, oldMarkerId, "re-pointed away from it");
            // A position leg that did not start (or was ended above) must not keep a
            // marker nothing walks to.
            if (!leg.legLive) DropLegMarker(id, leg, "the leg did not start");
        }

        // The body of Compose. Every return leaves `leg` consistent; Compose's tail
        // disposes of markers.
        static void ComposeLeg(RE::FormID id, Leg& leg, const char* step) {
            const float basis = leg.basis;
            leg.doneRestarts  = 0;   // a client engage / re-point is a new leg: a fresh DONE-restart budget

            // ABI v11: place this position leg's marker. The leg then IS a reference
            // leg to it, through the unchanged path below.
            if (leg.toPosition && leg.markerId == 0) {
                auto  aptr  = leg.actorHandle.get();
                auto* actor = aptr.get();
                std::string why = "the actor no longer resolves";
                RE::ObjectRefHandle h{};
                if (actor) h = apmf::poscast::PlaceMarker(actor, leg.point, why);
                auto  mptr   = h.get();
                auto* marker = mptr.get();
                if (!marker) {
                    spdlog::error("[travel] 0x{} {} REFUSED -- no destination marker at {:.0f},{:.0f},{:.0f}: {}.",
                                  Hex(id), step, leg.point.x, leg.point.y, leg.point.z, why);
                    if (leg.legLive) EndLeg(id, leg, "the destination marker could not be placed", true, APMF_API::kLeg_Failed);
                    else SetLegStateFor(id, leg, APMF_API::kLeg_Failed, 0xFFFFFFFFu);
                    return;
                }
                leg.marker      = h;
                leg.markerId    = marker->GetFormID();
                leg.markerPoint = leg.point;
                leg.destKind    = DestKind::kRef;
                leg.destHandle  = h;
                leg.destId      = leg.markerId;
                spdlog::info("[travel] 0x{} {}: destination marker 0x{} placed at {:.0f},{:.0f},{:.0f} (cell 0x{}).",
                             Hex(id), step, Hex(leg.markerId), leg.point.x, leg.point.y, leg.point.z,
                             Hex(marker->GetParentCell() ? marker->GetParentCell()->GetFormID() : 0));
            }

            // A ref destination must still RESOLVE; a cell destination is a plain form
            // that does not unload, so the lookup in PointPackage is the only check it
            // needs.
            RE::NiPointer<RE::TESObjectREFR> destPtr;
            if (leg.destKind == DestKind::kRef) {
                destPtr = leg.destHandle.get();
                if (!destPtr.get()) {
                    spdlog::error("[travel] 0x{} {} DROPPED -- destination ref 0x{} no longer resolves "
                                  "(unloaded or deleted).", Hex(id), step, Hex(leg.destId));
                    // ABI v12 (review F2): a live leg would otherwise keep walking to the OLD
                    // destination while the state reads Failed for the new one. End it.
                    if (leg.legLive) EndLeg(id, leg, "the re-pointed destination no longer resolves", true,
                                            APMF_API::kLeg_Failed);
                    else SetLegStateFor(id, leg, APMF_API::kLeg_Failed, MirroredSpeed(id));
                    return;
                }
                if (leg.toPosition) {
                    // A marker cannot die: the death rule does not apply to it.
                    leg.destAliveAtTarget = false;
                } else {
                    // Sample the destination's life at TARGET time (marth: "If the target
                    // is dead when targeted, it's fine. But if it dies during travel,
                    // drop."). Same IsDead call Poll's death end makes.
                    leg.destAliveAtTarget = !destPtr->IsDead();
                    spdlog::info("[travel] 0x{} {}: destination 0x{} {}.", Hex(id), step, Hex(leg.destId),
                                 leg.destAliveAtTarget ? "alive at target time"
                                                       : "dead at target time -- walking to a corpse");
                }
            } else {
                leg.destAliveAtTarget = false;
            }

            // A HELD cell leg, or a LIVE leg re-pointed to a DIFFERENT destination, is NOT re-pointed
            // in place (2026-10-21: a walking follower stood two minutes after her live ref leg was
            // re-pointed in place; the engine kept the same current package in its DONE procedure). Its package is current in the engine's
            // DONE procedure, and an evaluation that selects the SAME package keeps it without a
            // restart (HoldAtCell's disassembly note), so rewriting that record's Location would
            // leave the actor standing. The new leg therefore runs on a FRESH slot: StartLeg files
            // the new ch.9 offer FIRST, then the held offer is released in the same Drain (ch.9's
            // claim count goes 1 -> 2 -> 1, the RefileOffer idiom, never 0), so the engine meets a
            // DIFFERENT package and starts it. The held slot is freed one hop later
            // (DropOfferAndFreeSlot). If no fresh slot or offer can be had, StartLeg records
            // kLeg_Failed and the held offer is dropped all the same: the claim no longer names
            // the cell, and Harbinger enforces only what is declared (principle 4).
            // 2026-10-26: a FAILURE hold (HoldAfterFailure, `held`) takes this branch on ANY Repoint, the same
            // destination included (the client's retry after BLOCKED / STUCK); so does a live leg whose own
            // package was seen DONE outside the radius (`doneWhileWalking`): its package is current in DONE too.
            // The body is StartOnFreshSlot (shared with the DONE-WHILE-WALKING restart).
            if (leg.legLive && (leg.held || leg.destChanged || leg.doneWhileWalking)) {
                const char* const      heldKind = !leg.held       ? (leg.destChanged ? "LIVE" : "LIVE (DONE-while-walking)")
                                                  : leg.heldFailed ? "HELD after failure"
                                                  : leg.heldRef    ? "HELD cross-cell ref"
                                                                   : "HELD cell";
                const int              heldSlot = leg.slot;
                const bool started = StartOnFreshSlot(id, leg, false);
                if (started) {
                    spdlog::info("[travel-leg] 0x{} {}: a {} leg re-pointed -- the new leg runs on fresh slot {} (old "
                                 "slot {} released after the new offer was filed).",
                                 Hex(id), step, heldKind, leg.slot, heldSlot);
                } else {
                    spdlog::error("[travel-leg] 0x{} {}: a {} leg could not be re-pointed (logged above); "
                                  "the old offer is released, the ch.19 claim stands and does nothing.",
                                  Hex(id), step, heldKind);
                }
                return;
            }

            // A live leg is RE-POINTED in place (rewrite the record's Location, then
            // either re-file the offer at a moved basis or re-point it so its nudge
            // fires again); otherwise start a fresh one.
            if (leg.legLive && leg.slot >= 0 && g_pkg[leg.slot]) {
                if (!PointPackage(id, leg, g_pkg[leg.slot])) {
                    spdlog::error("[travel-leg] 0x{} re-point FAILED -- could not re-point package 0x{}'s "
                                  "Location; ENDING the leg rather than leaving the actor walking at the "
                                  "old destination.",
                                  Hex(id), Hex(g_pkg[leg.slot]->GetFormID()));
                    EndLeg(id, leg, "the Location re-point was declined", true, APMF_API::kLeg_Failed);
                    return;
                }
                g_slotMarkerId[leg.slot] = (leg.markerId != 0 && leg.destId == leg.markerId) ? leg.markerId : 0;
                const std::uint32_t speed = ApplyGait(id, leg, leg.slot, true);   // ABI v12
                APMF_API::APMF_Param p9{};
                p9.form = g_pkg[leg.slot]->GetFormID();
                if (leg.basisPackage != basis) {
                    const APMF_API::Handle kept =
                        RefileOffer(id, leg.hPackage, leg.basisPackage, basis, p9);
                    if (kept != leg.hPackage) {   // the re-file took; the stale-basis claim is gone
                        leg.hPackage     = kept;
                        leg.basisPackage = basis;
                    }
                } else {
                    apmf::ControlMap::Get().EnqueueRepoint(leg.hPackage, &p9);
                }
                leg.legStartedMs = apmf::clock::MonotonicMs();   // a new leg, a new deadline
                ResetBlockedClock(leg);                          // ABI v12: a new route, a new blocked clock
                leg.unloadedLogged = false;
                leg.doneWhileWalking = false;
                // review F2 of 42b0e2b: an in-place re-point is a new start for the moved-destination test too
                // (destPtr resolved above for a ref leg; a cell leg never restarts).
                leg.destPosValid = destPtr.get() != nullptr;
                if (leg.destPosValid) leg.destPosAtStart = destPtr->GetPosition();
                ResetCrossCellLog(leg);   // ABI v30: the next poll logs where both ends are
                SetLegStateFor(id, leg, APMF_API::kLeg_Walking, speed);
                spdlog::info("[travel-leg] 0x{} RE-POINTED -- slot {}, package 0x{} -> destination 0x{}.",
                             Hex(id), leg.slot, Hex(p9.form), Hex(leg.destId));
            } else {
                StartLeg(id, leg);
            }
        }
    };

}

namespace apmf::travel {

    void Install() {
        if (g_installed.load(std::memory_order_relaxed)) return;

        if (REL::Module::IsVR()) {
            g_notInstalledReason.store("VR runtime (ch.9's 0x49 seat is SE/AE only, so travel has no "
                                       "delivery mechanism)", std::memory_order_release);
            spdlog::warn("[travel] NOT installed -- {}.",
                         g_notInstalledReason.load(std::memory_order_relaxed));
            return;
        }
        if (!apmf::allowance::RuntimeSupported()) {   // G1: ch.9's 0x49 seat refuses off the exact pair
            g_notInstalledReason.store("runtime is not exactly 1.6.1170, 1.6.1179, 1.5.97 or 1.7.104 (ch.9's 0x49 seat is "
                                       "refused there, so travel has no delivery mechanism)",
                                       std::memory_order_release);
            spdlog::error("[travel] NOT installed -- {} (running {}).",
                          g_notInstalledReason.load(std::memory_order_relaxed),
                          REL::Module::get().version().string("."));
            return;
        }

        if (GetPrivateProfileIntA("Travel", "bTravel", 1, "Data/SKSE/Plugins/APMF.ini") == 0) {
            g_notInstalledReason.store("[Travel] bTravel=0 in Data/SKSE/Plugins/APMF.ini",
                                       std::memory_order_release);
            spdlog::info("[travel] NOT installed -- {}.",
                         g_notInstalledReason.load(std::memory_order_relaxed));
            return;
        }


        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh) {
            g_notInstalledReason.store("TESDataHandler unavailable at kDataLoaded",
                                       std::memory_order_release);
            spdlog::error("[travel] NOT installed -- {}.",
                          g_notInstalledReason.load(std::memory_order_relaxed));
            return;
        }

        std::size_t resolved = 0;
        for (std::size_t i = 0; i < kTravelSlots; ++i) {
            const RE::FormID local = kTravelPkgBase + static_cast<RE::FormID>(i);
            g_pkg[i] = dh->LookupForm<RE::TESPackage>(local, kPlugin);
            if (g_pkg[i]) {
                ++resolved;
            } else {
                // Name the form. A bare count is the aggregate that hides a
                // 100%-systematic failure.
                spdlog::error("[travel] MISSING APMF_TravelPackage{} (0x{} in {}) -- is the plugin "
                              "installed and enabled?", i, Hex(local, 3), kPlugin);
            }
        }

        if (resolved == 0) {
            g_notInstalledReason.store("Data/APMF.esl is missing or disabled (no travel package resolved)",
                                       std::memory_order_release);
            spdlog::error("[travel] NOT installed -- {}. A kIntent_Travel claim will be REFUSED so the "
                          "client's own degrade path runs.",
                          g_notInstalledReason.load(std::memory_order_relaxed));
            return;
        }

        // ABI v12 GAIT: remember each record's AUTHORED speed (see ApplyGait), and whether
        // this build is one the speed path was read on.
        for (std::size_t i = 0; i < kTravelSlots; ++i) {
            if (!g_pkg[i]) continue;
            g_authoredPrefSpeed[i] = g_pkg[i]->packData.packFlags.all(RE::PACKAGE_DATA::GeneralFlag::kPreferredSpeed);
            g_authoredSpeed[i]     = g_pkg[i]->packData.maxSpeed.underlying();
        }
        // F2b: 1.7.104 too -- the package-start copy (AE 0x6CE2C0), the maxSpeed getter
        // (0x491340), the movement reader (0x482800) and the running-ActorPackage pick
        // (0x70F590) are identical there, as are the gate probe's three calls.
        const auto game  = REL::Module::get().version();
        const bool exact = apmf::allowance::RuntimeSupported();
        g_gaitVerified   = exact;
        spdlog::info("[travel-gait] {} -- authored record speed {} (flag 0x2000 {}). A leg with kTravel_SpeedSet "
                     "writes its own gait into its record before the package is offered.",
                     exact ? "gait ARMED" : "gait NOT armed (this build is not 1.6.1170 / 1.6.1179 / 1.5.97 / 1.7.104; a declared gait is "
                                            "refused by name per leg)",
                     g_pkg[0] ? SpeedName(g_authoredSpeed[0]) : "?", g_pkg[0] && g_authoredPrefSpeed[0] ? "set" : "clear");

        // PASSIVE OnPackageEnd SINK (DONE-WHILE-WALKING): the payload layout was verified on 1.6.1170,
        // 1.5.97 and 1.7.104 (see TESPackageEvent above), so it arms on exactly those, with the holder's
        // GetSingleton verified by the mit-3.7 self-check. Never changes behaviour.
        if (exact) {
            const bool holderOk = apmf::allowance::SeatVerified(
                REL::Relocation<std::uintptr_t>{ RELOCATION_ID(14108, 14298) }.address(),
                "Travel.ScriptEventSourceHolder.GetSingleton");
            auto* holder = holderOk ? RE::ScriptEventSourceHolder::GetSingleton() : nullptr;
            if (holder) {
                holder->AddEventSink<RE::TESPackageEvent>(PackageEndSink::GetSingleton());
                g_endSinkReady.store(true, std::memory_order_release);
                spdlog::info("[travel-leg] OnPackageEnd sink ARMED (passive): a leg whose own package ends outside the "
                             "arrival radius logs DONE-WHILE-WALKING and names it at the STUCK end.");
            } else {
                spdlog::warn("[travel-leg] OnPackageEnd sink NOT armed -- {}.",
                             holderOk ? "ScriptEventSourceHolder is unavailable at kDataLoaded"
                                      : "the mit-3.7 self-check refused ScriptEventSourceHolder::GetSingleton");
            }
        } else {
            spdlog::info("[travel-leg] OnPackageEnd sink NOT armed -- the event layout was verified on 1.6.1170, 1.6.1179, 1.5.97 and 1.7.104 only.");
        }

        // ABI v12 PASSIVE GATE PROBE: arms only when every engine address it calls verifies
        // on an exact build. A refusal leaves travel itself untouched.
        if (!exact) {
            spdlog::warn("[travel-gate] probe NOT armed -- runtime {} is not verified (only 1.6.1170, 1.6.1179, 1.5.97 and 1.7.104 are).",
                         game.string("."));
        } else {
            bool verified = apmf::allowance::SeatVerified(
                REL::Relocation<std::uintptr_t>{ RELOCATION_ID(14180, 14288) }.address(), "Travel.GetOpenState");
            verified = apmf::allowance::SeatVerified(
                           REL::Relocation<std::uintptr_t>{ RELOCATION_ID(14108, 14298) }.address(),
                           "Travel.ScriptEventSourceHolder.GetSingleton") && verified;
            verified = apmf::allowance::SeatVerified(
                           REL::Relocation<std::uintptr_t>{ RELOCATION_ID(13177, 13322) }.address(), "Travel.TES.GetCell") &&
                       verified;
            auto* holder = verified ? RE::ScriptEventSourceHolder::GetSingleton() : nullptr;
            if (!verified) {
                spdlog::error("[travel-gate] probe NOT armed -- the mit-3.7 self-check refused an address it calls.");
            } else if (!holder) {
                spdlog::error("[travel-gate] probe NOT armed -- ScriptEventSourceHolder is unavailable at kDataLoaded.");
            } else {
                holder->AddEventSink<RE::TESOpenCloseEvent>(GateEventSink::GetSingleton());
                holder->AddEventSink<RE::TESActivateEvent>(GateEventSink::GetSingleton());
                g_probeReady.store(true, std::memory_order_release);
                spdlog::info("[travel-gate] probe ARMED (passive): a BLOCKED leg logs the DOOR/ACTI references within "
                             "{:.0f}u of the stall, then OPEN-CLOSE / ACTIVATE events near it for {} min.",
                             kProbeRadius, kWatchMs / 60000);

                // Probe 2 (passive, [Travel] bGateProbe2, default OFF since v0.9.10): arms only
                // with probe 1 (it reuses probe 1's verified GetOpenState / TES::GetCell) and
                // when the three vtables it identifies objects by verify on this exact build.
                if (GetPrivateProfileIntA("Travel", "bGateProbe2", 0, "Data/SKSE/Plugins/APMF.ini") == 0) {
                    spdlog::info("[travel-gate2] probe 2 NOT armed -- [Travel] bGateProbe2=0.");
                } else {
                    const auto vtA = REL::Relocation<std::uintptr_t>{ RE::VTABLE_BShkbAnimationGraph[0] }.address();
                    const auto vtB = REL::Relocation<std::uintptr_t>{ RE::VTABLE_hkbBehaviorGraph[0] }.address();
                    const auto vtS = REL::Relocation<std::uintptr_t>{ RE::VTABLE_hkbStateMachine[0] }.address();
                    bool v2 = apmf::allowance::SeatVerified(vtA, "Travel.Probe2.BShkbAnimationGraph");
                    v2      = apmf::allowance::SeatVerified(vtB, "Travel.Probe2.hkbBehaviorGraph") && v2;
                    v2      = apmf::allowance::SeatVerified(vtS, "Travel.Probe2.hkbStateMachine") && v2;
                    if (!v2) {
                        spdlog::error("[travel-gate2] probe 2 NOT armed -- the mit-3.7 self-check refused a vtable it "
                                      "identifies objects by.");
                    } else {
                        g_vtAnimGraph     = vtA;
                        g_vtBehaviorGraph = vtB;
                        g_vtStateMachine  = vtS;
                        g_probe2Ready.store(true, std::memory_order_release);
                        spdlog::info("[travel-gate2] probe 2 ARMED (passive): a BLOCKED leg logs the navmesh under the "
                                     "stall and the destination, and the door/activator/obstacle references near the "
                                     "stall->destination segment with their behaviour-graph state and Havok collision.");
                    }
                }
            }
        }

        g_installed.store(true, std::memory_order_release);
        spdlog::info("[travel] installed -- {} of {} travel packages resolved from {}. "
                     "Arrival radius default {}u (client range {}-{}u), poll {} ms, leg safety net {} ms. "
                     "A leg ends on ARRIVAL, on the ACTOR ENTERING COMBAT, on the destination being "
                     "gone, or BLOCKED (the engine's Movement Blocked package held for {} ms) -- and nothing "
                     "else; a BLOCKED or STUCK end keeps the package offer while the client's claim stands, and a "
                     "walk the engine ends outside the radius is restarted on a fresh slot (at most {} times). No "
                     "perception test of any kind, and no other intent is claimed on the client's behalf.",
                     resolved, kTravelSlots, kPlugin,
                     static_cast<std::uint32_t>(kDefaultRadiusUnits),
                     static_cast<std::uint32_t>(kMinRadiusUnits),
                     static_cast<std::uint32_t>(kMaxRadiusUnits),
                     kPollPeriodMs, kLegMaxMs, kBlockedEndMs, kDoneRestartMax);
    }

    bool Installed() { return g_installed.load(std::memory_order_acquire); }

    const char* NotInstalledReason() { return g_notInstalledReason.load(std::memory_order_acquire); }

    // ABI v11: put every package record that was last pointed at an APMF marker back
    // on its AUTHORED placeholder (PlayerRef, APMF_GenerateESL.py), so no record
    // carries a handle to a marker from the world being replaced into the next one.
    // The markers themselves are FORGOTTEN, never touched: they belong to that world.
    void RestoreMarkerSlots(const char* why) {
        auto* player = RE::PlayerCharacter::GetSingleton();
        for (std::size_t i = 0; i < kTravelSlots; ++i) {
            if (g_slotMarkerId[i] == 0) continue;
            g_slotMarkerId[i] = 0;
            if (!g_pkg[i] || !player) continue;
            const bool ok = apmf::packagedata::SetTravelTarget(g_pkg[i], player, kDefaultRadiusUnits);
            if (ok) {
                spdlog::info("[travel] {} -- package slot {} pointed back at its placeholder (PlayerRef); it last "
                             "pointed at an APMF marker.", why, i);
            } else {
                spdlog::error("[travel] {} -- package slot {} could NOT be pointed back at its placeholder (see the "
                              "[pkgdata] line). It keeps a stale marker handle until its next leg re-points it; "
                              "no leg offers it before then.", why, i);
            }
        }
    }

    std::string NavmeshText(RE::Actor* a_actor, const RE::NiPoint3& a_p) {
        static const bool s_ok = apmf::allowance::RuntimeSupported() &&
                                 apmf::allowance::SeatVerified(REL::Relocation<std::uintptr_t>{ RELOCATION_ID(13177, 13322) }.address(),
                                                               "Travel.TES.GetCell (the navmesh words)");
        auto* const cell = a_actor ? a_actor->GetParentCell() : nullptr;
        if (!s_ok || !cell) return "NOT READ";
        std::vector<RE::TESObjectCELL*> cells;
        P2Cells(cell, a_p, cells);
        MeshSpot    spot;
        std::size_t work = 0;
        P2Locate(cells, a_p, spot, work);
        return P2SpotText(spot);
    }

    void ResetAll(const char* why) {
        RestoreMarkerSlots(why);
        // ABI v12: the leg-state mirror and the gate-probe watches describe the world being
        // replaced. The package records keep whatever gait their last leg wrote; the next
        // leg on each record writes its own (or the authored one) before it is offered.
        {
            std::lock_guard lk(g_stateMx);
            g_state.clear();
        }
        {
            std::lock_guard lk(g_watchMx);
            g_watches.clear();
            g_watchCount.store(0, std::memory_order_relaxed);
        }
        {
            std::lock_guard lk(g_endMx);
            g_endRec.clear();
        }
        g_lastProbe.clear();
        g_lastProbe2.clear();
        if (g_legs.empty()) {
            for (auto& o : g_slotOwner) o = 0;
            return;
        }
        std::size_t markers = 0;
        for (const auto& [id, leg] : g_legs) markers += leg.markerId != 0 ? 1 : 0;
        if (markers != 0) {
            spdlog::warn("[travel] {} -- forgetting {} destination marker(s) WITHOUT deleting them (they belong to "
                         "the world being replaced; a save taken mid-leg records them, and its load deletes them).",
                         why, markers);
        }
        spdlog::info("[travel] {} -- dropping {} leg(s) and freeing every package slot without releasing "
                     "the internal offers (the world is being replaced).", why, g_legs.size());
        g_legs.clear();
        g_legCount.store(0, std::memory_order_relaxed);
        for (auto& o : g_slotOwner) o = 0;
    }

    void Poll() {
        // Relaxed pre-gate: nothing travelling costs one atomic load.
        if (g_legCount.load(std::memory_order_relaxed) == 0) return;

        const std::uint64_t now = apmf::clock::MonotonicMs();
        if (now - g_lastPollMs < kPollPeriodMs) return;
        g_lastPollMs = now;

        for (auto& [id, leg] : g_legs) {
            if (!leg.legLive) continue;

            // The ACTOR first: a leg whose actor is gone or dead is over whatever the
            // destination is doing.
            auto  aptr = leg.actorHandle.get();
            auto* a    = aptr.get();
            if (!a) {
                EndLeg(id, leg, "the actor no longer resolves (deleted, or its reference left memory)", false,
                       APMF_API::kLeg_ActorGone);
                continue;
            }
            if (a->IsDead()) {
                EndLeg(id, leg, "the actor is dead", false, APMF_API::kLeg_ActorGone);
                continue;
            }

            // A FAILURE HOLD (HoldAfterFailure, 2026-10-26): a BLOCKED or STUCK end that keeps the offer while the
            // client's claim stands. Nothing below applies to it (no combat end, no destination end, no BLOCKED
            // clock, no stuck net, no arrival); the actor's death or loss above, the client's Repoint (a fresh
            // slot) or Release end it. It must come BEFORE the cell-hold branch, which would read a failed CELL
            // leg as arrived.
            if (leg.held && leg.heldFailed) continue;

            // ABI v30: a HELD CROSS-CELL ref leg (HoldAtRef). The same hold as a cell leg below (no combat end,
            // no BLOCKED, no stuck net, leaving is logged once per departure and never acted on); its further
            // ends are the destination's own DestGone ends, unchanged from the walking leg: deleted, disabled, or
            // dead after being alive at target time.
            if (leg.held && leg.heldRef) {
                auto  dptr = leg.destHandle.get();
                auto* d    = dptr.get();
                if (!d) {
                    EndLeg(id, leg, "the held destination no longer resolves (deleted)", false, APMF_API::kLeg_DestGone);
                    continue;
                }
                if (d->IsDisabled()) {
                    EndLeg(id, leg, "the held destination was disabled", false, APMF_API::kLeg_DestGone);
                    continue;
                }
                if (leg.destAliveAtTarget && d->IsDead()) {
                    EndLeg(id, leg, "the held destination died", false, APMF_API::kLeg_DestGone);
                    continue;
                }
                const float   dist = a->GetPosition().GetDistance(d->GetPosition());
                const XArrive at   = XArrival(a, d, dist, leg.radius);
                XLogCells(id, leg, a, d, dist, nullptr);
                if (at == XArrive::kNo && !leg.heldOutside) {
                    leg.heldOutside = true;
                    spdlog::warn("[travel-leg] 0x{} HELD at destination ref 0x{} but now {:.0f}u from it (radius {:.0f}u) "
                                 "or in another cell -- not acted on (the offer still stands; the travel package is DONE "
                                 "and does not walk him back). The client decides: Repoint to walk him back, or Release.",
                                 Hex(id), Hex(leg.destId), dist, leg.radius);
                } else if (at == XArrive::kYes && leg.heldOutside) {
                    leg.heldOutside = false;
                    spdlog::info("[travel-leg] 0x{} HELD actor is back at destination ref 0x{} ({:.0f}u).", Hex(id),
                                 Hex(leg.destId), dist);
                }
                continue;
            }

            // A HELD cell leg (HoldAtCell) has arrived; nothing below applies to it. It keeps the
            // offer until the client releases or re-points. The only further end is the cell
            // itself ceasing to resolve. Leaving the cell is LOGGED once per departure and never
            // acted on: the package stands in DONE (HoldAtCell's note), so Harbinger does not walk
            // him back, and re-offering would be a re-assert (Channel.h). Combat does not end a
            // hold: the walk it cancels is over, and the engine's own combat runs over the package
            // and hands it back.
            if (leg.held && leg.destKind == DestKind::kCell) {   // review F5 of c206088: a CELL hold only (a ref hold is the branch above)
                auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(leg.destId);
                if (!cell) {
                    EndLeg(id, leg, "the held destination cell no longer resolves", false, APMF_API::kLeg_DestGone);
                    continue;
                }
                const auto* pc     = a->GetParentCell();
                const bool  inCell = pc == cell;
                if (!inCell && !leg.heldOutside) {
                    leg.heldOutside = true;
                    spdlog::warn("[travel-leg] 0x{} HELD in cell 0x{} but now in cell 0x{} -- not acted on (the "
                                 "offer still stands; the travel package is DONE and does not walk him back). The "
                                 "client decides: Repoint to walk him back, or Release.",
                                 Hex(id), Hex(leg.destId), Hex(pc ? pc->GetFormID() : 0));
                } else if (inCell && leg.heldOutside) {
                    leg.heldOutside = false;
                    spdlog::info("[travel-leg] 0x{} HELD actor is back in destination cell 0x{}.", Hex(id),
                                 Hex(leg.destId));
                }
                continue;
            }

            // AN UNLOADED ACTOR IS NOT GONE (2026-10-20, field: Markarth inn doors). Crossing a load
            // door into an interior the player is not in unloads the actor at once, and this test
            // used to come FIRST and end the leg kLeg_ActorGone before the cell-arrival test below
            // could ever see him inside. A living actor whose handle resolves keeps his leg and
            // his package while unloaded: arrival, destination and combat are still decided below
            // from plain data (parent cell, data.location, the combat controller pointer); the
            // running-package reads (BLOCKED, gait) are skipped while there is no 3D.
            const bool loaded = a->Is3DLoaded();
            if (!loaded && !leg.unloadedLogged) {
                leg.unloadedLogged = true;
                const auto* pc = a->GetParentCell();
                spdlog::info("[travel-leg] 0x{} actor UNLOADED (parent cell 0x{}) -- the leg continues and keeps its "
                             "package (an unloaded, living actor is not gone).",
                             Hex(id), Hex(pc ? pc->GetFormID() : 0));
            } else if (loaded && leg.unloadedLogged) {
                leg.unloadedLogged = false;
                spdlog::info("[travel-leg] 0x{} actor loaded again -- the leg continues.", Hex(id));
            }

            // COMBAT CANCELS THE MOVEMENT. marth's contract: "combat interrupts and
            // cancels the movement."
            //
            // WHAT `IsInCombat()` ACTUALLY IS, verified rather than assumed (both
            // unpacked images, 2026-09-22). It is Character vtable slot 0xE3 (VR 0xE5,
            // which never runs here), and on BOTH runtimes its whole body is:
            //     mov rax, [rcx + 0x158]   (SE 1.5.97)  /  [rcx + 0x160]  (AE 1.6.1170)
            //     test rax, rax  -> je  return false          ; the CombatController*
            //     cmp byte [rax + 0x43], 0 -> jne return false
            //     return true
            // SE 0x625660 (addrlib 37609), AE 0x6B6DD0 (addrlib 38562), instruction-for-
            // instruction identical apart from that one member offset -- which is the
            // AE +8 shift, and which we never touch ourselves because the call goes
            // through the vtable.
            //
            // So the answer to "what does this mean for an actor the engine has not
            // given a controller yet" is: it reads the actor's `combatController`
            // pointer, and a NULL controller returns FALSE cleanly with no dereference.
            // An actor who has not been put in combat is simply not in combat. There is
            // no cheaper signal worth using: this IS the cheap signal -- one virtual
            // call, two loads and a compare, no allocation, no search.
            //
            // ONLY THE MOVEMENT IS CANCELLED. The client's ch.19 claim is left standing
            // (APMF never revokes a claim the client holds), and nothing else is
            // touched -- ch.19 owns no other facet to give back.
            //
            // A COMBAT SUBSTRATE HOLD IS NOT A FIGHT (INVARIANTS #0 (j), the same pattern as
            // ch.24's CombatApproach.cpp). While a Held substrate stands on this actor the
            // engine gave it a CombatController against Harbinger's own anchor, so the raw
            // IsInCombat() above is true by construction; cancelling the walk on that would
            // end every leg the instant a dry run (or a cast client) opened a substrate
            // (field 2026-10-19: kLeg_CombatCancelled within ms of every substrate open).
            // Suppressing() is false once the REAL bit fires (a real fight, or the party's),
            // so real combat still cancels.
            const bool inCombat   = apmf::combatops::InCombat(a);   // #4a (review F1 of 75e1f75): IsInCombat reads controller+0x43
            const bool subHeld    = inCombat && apmf::combatsubstrate::Suppressing(id);
            if (subHeld && !leg.substrateLogged) {
                leg.substrateLogged = true;
                spdlog::info("[travel] 0x{} substrate-held, not combat -- leg continues (a Harbinger combat "
                             "substrate is open on the actor; only a REAL fight cancels the walk).", Hex(id));
            }
            if (inCombat && !subHeld) {
                EndLeg(id, leg, "the actor is IN COMBAT -- combat cancels the movement", false,
                       APMF_API::kLeg_CombatCancelled);
                continue;
            }

            // The DESTINATION, and ARRIVAL -- both depend on which KIND it is.
            if (leg.destKind == DestKind::kCell) {
                auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(leg.destId);
                if (!cell) {
                    EndLeg(id, leg, "the destination cell no longer resolves", false, APMF_API::kLeg_DestGone);
                    continue;
                }
                // ARRIVAL FOR A CELL IS PARENT-CELL IDENTITY, not distance. A cell has
                // no single position to measure against -- an interior is a volume and
                // an exterior cell is a 4096-unit tile -- so "within 75u of a cell" has
                // no meaning. The actor is either in it or not, which is also exactly
                // what the engine's own in-cell package path is steering towards, so
                // the two agree by construction. The leg's radius is not consulted here
                // (it is still written into the record, for symmetry).
                // ARRIVAL HOLDS (2026-10-20): the offer is kept, see HoldAtCell. Decided from the
                // parent cell alone, so an actor unloaded by the very load door he crossed arrives.
                if (a->GetParentCell() == cell) {
                    HoldAtCell(id, leg);
                    continue;
                }
            } else {
                // THE DESTINATION IS NOT REQUIRED TO BE LOADED, and this is the one
                // place it is easy to get backwards (Fable round 2 on 3c8adbf, SEV-3).
                // An earlier cut ended the leg as soon as `d->Is3DLoaded()` went false,
                // which forbade BY CONSTRUCTION the thing a vanilla Travel package
                // exists to do -- path across cells to somewhere the actor cannot yet
                // see -- so any destination outside the loaded area ended on the FIRST
                // poll, as a non-failure, with the actor never having moved. It also
                // put the documented XMarker case at risk, since whether a marker
                // reference carries a live NiNode at all is not something this pass
                // could establish (see below). The test is GONE.
                //
                // Nothing needs it: the arrival compare below uses `GetPosition()`,
                // which is a plain read of the reference's own `data.location` and is
                // valid whether or not any 3D is attached.
                //
                // WHAT BOUNDS A LEG, then, now that "too far away" is not an end
                // condition: (1) the actor entering combat, which is the contract's own
                // cancel and fires wherever the actor is; (2) the destination dying
                // DURING travel (alive when targeted), being disabled, or its HANDLE
                // going stale (the checks that remain
                // below -- a handle that no longer resolves really is gone, unlike an
                // unloaded-but-alive ref); (3) the client's own Release; and (4) the
                // kLegMaxMs safety net, which reports a leg that got nowhere as a
                // FAILURE rather than letting it hold a package slot for ever.
                //
                // DELIBERATELY NOT ADDED: a cross-worldspace refusal. It was considered
                // and rejected because it is the same mistake one level up -- an
                // interior has no worldspace at all, so "different worldspace" does not
                // mean "unreachable", and travelling from an interior out into Tamriel
                // is exactly what vanilla Travel packages do. No pathing heuristics
                // either; the engine owns pathing and the safety net owns giving up.
                //
                // IsDisabled() reads the ref's kInitiallyDisabled form flag, which is
                // the SAME flag the engine's runtime Disable() sets -- so it covers a
                // scripted despawn, not only an editor-disabled ref.
                auto  dptr = leg.destHandle.get();
                auto* d    = dptr.get();
                if (!d) {
                    EndLeg(id, leg, "the destination no longer resolves (deleted)", false, APMF_API::kLeg_DestGone);
                    continue;
                }
                if (d->IsDisabled()) {
                    EndLeg(id, leg, "the destination was disabled", false, APMF_API::kLeg_DestGone);
                    continue;
                }
                // DEATH ends the leg only if the destination was ALIVE when targeted
                // (see Leg::destAliveAtTarget). A destination dead at target time is a
                // corpse to walk to, and ends the leg only on the other checks here.
                if (leg.destAliveAtTarget && d->IsDead()) {
                    EndLeg(id, leg, "the destination died during travel", false, APMF_API::kLeg_DestGone);
                    continue;
                }

                // ARRIVED. The same radius this leg wrote into the package record, so
                // the engine's own stop and this test fire at the same distance.
                // `GetPosition()` is `data.location` -- no 3D required.
                const float dist = a->GetPosition().GetDistance(d->GetPosition());
                XArrive     at   = XArrive::kNo;   // hoisted (review F1 of 42b0e2b): the DONE gate below reads it
                if (CrossCells(leg)) {
                    // ABI v30 kTravel_CrossCells: arrival in the destination's own space, then HOLD (see
                    // XArrival / HoldAtRef). Distance alone never arrives: an interior's coordinates can sit
                    // within the radius of an exterior point.
                    const bool    cellMoved = XLogCells(id, leg, a, d, dist, nullptr);
                    at = XArrival(a, d, dist, leg.radius);
                    // PROGRESS (review F1 of c206088): the stuck net below is timed from the last of these.
                    {
                        const RE::FormID aSp       = XSpaceId(a->GetParentCell());
                        const bool       sameSpace = aSp != 0 && aSp == XSpaceId(d->GetParentCell());
                        bool             progress  = cellMoved || at == XArrive::kWait;
                        if (cellMoved) leg.xBestDist = sameSpace ? dist : std::numeric_limits<float>::max();
                        else if (sameSpace && dist < leg.xBestDist - kXProgressUnits) {
                            leg.xBestDist = dist;
                            progress      = true;
                        }
                        if (progress) leg.xProgressMs = now;
                    }
                    if (at == XArrive::kYes) {
                        HoldAtRef(id, leg, d, dist);
                        continue;
                    }
                    if (at == XArrive::kWait && !leg.xWaitLogged) {
                        leg.xWaitLogged = true;
                        spdlog::info("[travel-xcell] 0x{} within {:.0f}u of destination 0x{} in the same worldspace, "
                                     "but the destination is UNLOADED OUTDOORS (its cell 0x{} is not loaded and it has no "
                                     "3D) -- arrival waits until it loads.",
                                     Hex(id), dist, Hex(leg.destId),
                                     Hex(d->GetParentCell() ? d->GetParentCell()->GetFormID() : 0));
                    } else if (at != XArrive::kWait) {
                        leg.xWaitLogged = false;
                    }
                } else if (dist <= leg.radius) {
                    EndLeg(id, leg, "ARRIVED (inside the arrival radius)", false, APMF_API::kLeg_Arrived);
                    continue;
                }
                // DONE-WHILE-WALKING (2026-10-26): seen on an EARLIER poll and the arrival test above failed
                // again, so the engine really ended the walk short: restart on a fresh slot (kDoneRestartMax),
                // or end STUCK at once (budget spent, or a destination that has not moved). Either way this poll
                // is done with the leg. ONLY OUTSIDE THE RADIUS (review F1 of 42b0e2b): a cross-cell leg waiting
                // for an unloaded destination (kWait) is inside it, and so is one within the radius whose cell
                // test failed; neither is a walk the engine ended short.
                const bool outside = dist > leg.radius && !(CrossCells(leg) && at == XArrive::kWait);
                if (outside && leg.doneWhileWalking) {
                    RestartAfterDone(id, leg, a, d, dist);
                    continue;
                }
                if (outside) NoteDoneWhileWalking(id, leg, a, d, dist);   // OnPackageEnd seen outside the radius: marks the leg
            }

            // ABI v12: BLOCKED. After every legitimate end above (arrival wins over a blip at
            // the destination), before the safety net. See kBlockedEndMs / kMbMaxStepMs for the
            // engine fact, the sizing and the running-time clock. The running package is read
            // under its own ActorPackage lock (review F7): see ReadRunningPackage.
            // NOT while UNLOADED (2026-10-20): an actor with no 3D has no movement to block, so
            // the clock is reset and the run starts afresh if he loads again.
            if (!loaded) {
                ResetBlockedClock(leg);
            } else {
                const RunningPackage cur  = ReadRunningPackage(a);
                const std::uint64_t  step = leg.mbLastPollMs == 0 ? 0 : std::min(now - leg.mbLastPollMs, kMbMaxStepMs);
                leg.mbLastPollMs = now;
                if (cur.movementBlocked) {
                    if (!leg.mbRun) {
                        leg.mbRun     = true;
                        leg.mbAccumMs = 0;
                        const auto p  = a->GetPosition();
                        spdlog::info("[travel-leg] 0x{} Movement Blocked (package 0x{}) at {:.0f},{:.0f},{:.0f} -- the leg "
                                     "ends as BLOCKED if it holds {} ms of running time.",
                                     Hex(id), Hex(cur.formId), p.x, p.y, p.z, kBlockedEndMs);
                    } else {
                        leg.mbAccumMs += static_cast<std::uint32_t>(step);
                    }
                    leg.mbMissed = false;
                    if (leg.mbAccumMs >= kBlockedEndMs) {
                        // Probe 2 needs the destination; EndLeg deletes a point leg's marker.
                        RE::NiPointer<RE::TESObjectREFR> p2Dest;
                        RE::NiPoint3                     p2DestPos{};
                        bool                             p2HaveDest = false;
                        if (leg.toPosition) {
                            p2DestPos  = leg.point;
                            p2HaveDest = true;
                        } else if (leg.destKind == DestKind::kRef) {
                            p2Dest = leg.destHandle.get();
                            if (p2Dest) {
                                p2DestPos  = p2Dest->GetPosition();
                                p2HaveDest = true;
                            }
                        }
                        const RE::FormID p2DestId = leg.destId;
                        BlockInfo blk{};
                        blk.stall = a->GetPosition();
                        blk.ms    = leg.mbAccumMs;
                        FindBlocker(a, leg, blk);
                        const std::string why = std::format(
                            "BLOCKED -- the engine held the actor in its Movement Blocked package (0x{}) for {} ms of "
                            "running time at {:.0f},{:.0f},{:.0f}; {}",
                            Hex(cur.formId), blk.ms, blk.stall.x, blk.stall.y, blk.stall.z,
                            blk.blockerKind == APMF_API::kBlocker_None
                                ? std::string("no actor in front (a STATIC block)")
                                : std::format("{} 0x{} in front", BlockerKindName(blk.blockerKind), Hex(blk.blocker)));
                        HoldAfterFailure(id, leg, why.c_str(), APMF_API::kLeg_Blocked, &blk);   // 2026-10-26: keeps the offer
                        GateProbe(id, a, blk.stall);
                        GateProbe2(id, a, blk.stall, p2Dest.get(), p2DestId, p2HaveDest, p2DestPos);
                        continue;
                    }
                } else if (leg.mbRun) {
                    if (!leg.mbMissed) {
                        leg.mbMissed = true;   // one miss tolerated (review F6)
                    } else {
                        spdlog::info("[travel-leg] 0x{} Movement Blocked cleared after {} ms of running time (under the "
                                     "{} ms end).", Hex(id), leg.mbAccumMs, kBlockedEndMs);
                        leg.mbRun     = false;
                        leg.mbMissed  = false;
                        leg.mbAccumMs = 0;
                    }
                }
            }

            if (loaded) ObserveGait(id, a, leg);   // ABI v12: one passive line per gait leg, never a write

            // The safety net, last: everything above is a legitimate end, this is a
            // failure report. It runs for an unloaded actor too: it is a clock, not a movement
            // read, and a leg that has not arrived in kLegMaxMs is reported whether or not the
            // player can see the actor.
            // ABI v30 (review F1 of c206088): a CROSS-CELL leg is timed from its last PROGRESS (Leg::xProgressMs),
            // not from its start, so a long walk through several doors is not cut at two minutes while it moves.
            const bool xNet = CrossCells(leg);
            if (xNet ? (now - leg.xProgressMs > kLegMaxMs) : (now - leg.legStartedMs > kLegMaxMs)) {
                const std::string xs =
                    xNet ? std::format(" (cross-cell leg: no progress for {} s)", (now - leg.xProgressMs) / 1000)
                         : std::string();
                // 2026-10-26: a STUCK end is a FAILURE HOLD (HoldAfterFailure keeps the offer while the claim
                // stands). A ref leg's DONE-while-walking is restarted (or ended) on the poll after it is seen, and
                // only ref legs set the flag, so the first arm is not reached today; it keeps the DONE text right
                // should that ever change.
                if (leg.doneWhileWalking) {
                    const std::string why = DoneStuckWhy(a, leg, "until the leg safety net elapsed");
                    HoldAfterFailure(id, leg, (why + xs).c_str(), APMF_API::kLeg_StuckTimeout);
                } else {
                    const std::string why = std::string("STUCK -- no arrival, no combat, and the destination is still there "
                                    "after the leg safety net elapsed (unreachable or cross-worldspace "
                                    "destination, blocked path, or an outranking package is winning)") + xs;
                    HoldAfterFailure(id, leg, why.c_str(), APMF_API::kLeg_StuckTimeout);
                }
            }
        }
    }

    std::uint32_t GetLegState(RE::FormID actor, APMF_API::APMF_TravelLegInfo* out) {
        LegStateRec r{};
        bool        found = false;
        {
            std::lock_guard lk(g_stateMx);
            if (auto it = g_state.find(actor); it != g_state.end()) {
                r     = it->second;
                found = true;
            }
        }
        const std::uint32_t state = found ? r.state : static_cast<std::uint32_t>(APMF_API::kLeg_None);
        // THE SIZE RULE (review R2-1): test against the FROZEN v12 prefix size, never against
        // sizeof(APMF_TravelLegInfo), which grows when a later ABI appends a field and would
        // then starve every shipped v12 client. A field appended later is written only when
        // it lies entirely inside `out->size` (offsetof(field) + sizeof(field) <= size).
        if (out && out->size >= APMF_API::kTravelLegInfoV12Size) {
            const std::uint64_t age = found ? apmf::clock::MonotonicMs() - r.sinceMs : 0;
            out->state     = state;
            out->actor     = actor;
            out->destForm  = r.destForm;
            out->destX     = r.point.x;
            out->destY     = r.point.y;
            out->destZ     = r.point.z;
            out->msInState = age > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<std::uint32_t>(age);
            out->seq       = r.seq;
            out->stallX    = r.stall.x;
            out->stallY    = r.stall.y;
            out->stallZ    = r.stall.z;
            out->blockedMs = r.blockedMs;
            out->speed     = found ? r.speed : 0xFFFFFFFFu;
            out->reserved  = 0;
            out->ownerHandle = r.owner;
            out->blocker     = r.blocker;
            out->blockerKind = r.blockerKind;
        }
        return state;
    }

}

APMF_REGISTER_CHANNEL(TravelChannel);
