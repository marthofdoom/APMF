#include "PCH.h"
#include "core/Log.h"
#include "core/Allowance.h"
#include "core/Clock.h"
#include "core/BehaviorTreeCatalog.h"
#include "core/ControlMap.h"
#include "core/MoveSuppress.h"   // the strict order: SuppressAttack at the attack leaves
#include "core/MoveOrder.h"      // ch.24's return-leaf tail: NoteReturnAct at the leaf's act
#include "core/CastGuard.h"      // ch.25 kCastGuard_Bystanders: HoldWeaponAttack at the attack leaves
#include "core/CastLeafNature.h" // ch.7 hostile offense (ABI v40): the nature of the spell a cast leaf is about to cast
#include "core/CombatMove.h"     // ch.31 block hold (ABI v43): BlockHeld at the Offense / Block / BlockAttack leaves
#include "core/CastSeats.h"      // ch.8b charge guard (bound-bow plan 2.3): ChargeGuardHolds at the melee attack leaves
#include "core/ActionGate.h"
#include "core/AiCastSeats.h"   // RangedGateProbeCounts (the [Probe] bRangedSelect heartbeat)
#include "core/EquipSink.h"     // Categorize / CategoryNames (the probe mirrors the sink verdict)
#include "core/CastObserve.h"   // NoteLeafAct (castobs interrupt attribution)
#include "core/AttackSelectProbe.h"   // [Probe] bAttackSelect: the passive observer around ActThunk
#include "core/FacetAttribution.h"   // Harbinger 1b: the tree's choice named + ranked on CombatAction
#include "core/MoveProbe.h"            // [Probe] bMoveProbe (OBSERVE ONLY)
#include "core/RangedProbe.h"   // [Probe] bRangedShot
#include "channels/CombatEntry.h"      // THE HELD ENGAGEMENT (2026-10-12): the leash exempts its approach
#include "channels/CombatApproach.h"   // ch.23 LEASH RETURN: a Harbinger-internal combat-area bound
#include "channels/CombatSubstrate.h"  // the combat substrate's leaf ALLOW-LIST (S2a, INVARIANTS #0 (j))
#include <unordered_map>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <mutex>
#include <shared_mutex>
#include <string_view>
#include <vector>

// Win32 INI read for [Probe.mvcbt] -- same hand-declared extern every other
// INI-gated file in this project uses (PCH does not pull in <Windows.h>).
extern "C" __declspec(dllimport) unsigned long __stdcall GetPrivateProfileIntA(
    const char* a_appName, const char* a_keyName, long a_default, const char* a_fileName);

// ============================================================================
// HARBINGER 1b (2026-10-12): every ch.7 deny and ch.23 leash deny / end below is decided against
// the Engine source on the CombatAction facet (ClaimOutranksTree, core/FacetAttribution): named,
// and enforced only when the claim's priority is strictly above Engine's (APMF_Sources.ini).
// ============================================================================
// T1 -- COMBAT-ACTION allowance (ch.7, Docs/CHANNEL-MAP.md). Graduated
// (2026-09-03) from the field-proven T1Probe (Docs/PROBE-ALLOWANCE.md
// "Probe 1"): SAME thunk shape (one thunk installed at slot 0x02 on all 70
// `VTABLE_CombatBehaviorTreeNodeObject_*` leaves, RTTI-verified via
// core/Allowance.h's InstallOnVtables), SAME +0x158 actor-resolution (both
// hypotheses tried -- hypothesis B, the +0x20 hop, is the one that resolves
// on 1.6.1170, but the fallback to A is kept exactly as the probe proved
// safe/necessary, INVARIANTS #17), SAME deny mechanism (invoke
// `CombatBehaviorForceFail`'s own ORIGINAL act() rather than a
// hand-reconstructed `SetFailed` call -- T1Probe.cpp's file header records
// the field crash that made the hand-rolled call the wrong approach).
//
// THE NODE PROTOCOL -- act() and pop() are a PAIR (feat/ai-cast-suppress,
// 2026-09-04, the recurring deck CTD's root cause; full RE in
// core/BehaviorTreeCatalog.h "The node protocol"). Every node's act() (slot 0x02)
// PUSHES its per-thread state onto the CombatBehaviorThread's DATA STACK
// (ForceFail: 4 bytes; a leaf: sizeof(T) rounded, e.g. CastImmediateSpell
// 0xC; the ContextMagic CreateContextNode1: 0x30 = the built context + the
// saved context window), and the tree runner calls the SAME node's pop()
// (slot 0x03) in the SAME step right after an act() that ascended -- pop()
// POPS exactly what its own act() pushed (and, for the context node, releases
// two NiPointers inside the context and restores the window). Substituting
// ForceFail's act() for a node's act() while the node's OWN pop() still runs
// therefore unbalances the data stack by (sizeof(node state) - 4) bytes AND,
// for the ContextMagic node, makes its pop() release two NiPointers read from
// the ENCLOSING frame's live data (a premature CombatInventoryItem free) and
// restore the context window from garbage. That is what corrupted the
// thread's state until the runner walked a garbage `cur_node` during an
// interrupt unwind (`call [rax+0x28]`, rax=0 -- the three 2026-09-04 deck
// crashes). The fix is structural, not a workaround: the deny now installs a
// SECOND thunk at slot 0x03 (pop) on the SAME vtables and, for a denied act(),
// records {node, control} in a THREAD-LOCAL "pending ForceFail pop"; the very
// next pop() for that {node, control} on that thread runs ForceFail's own
// ORIGINAL pop() (`top -= 4`) instead of the node's own -- so a denied node
// executes EXACTLY ForceFail's act()+pop() pair, byte-for-byte the engine's own
// failure protocol. Thread-local is exact here: the runner calls pop()
// synchronously on the same OS thread with no intervening node call (the step
// function checks phase, flips it, and calls pop() -- nothing else can pop in
// between); a mismatch is impossible by construction and is still counted +
// logged once as a protocol anomaly rather than trusted silently. If ForceFail's
// pop() cannot be resolved at install, the WHOLE deny is refused (claims become
// arbitration-only, logged) -- an unpaired deny is the corruption, never an
// acceptable degrade (INVARIANTS #17/#18).
//
// WHAT'S NEW vs the probe: the claim source. The probe read a throwaway
// hotkey-driven FormID set (core/ProbeClaimSet, now REMOVED -- superseded by
// this real channel, never left fighting the probe on the same vtables);
// this reads a REAL ControlMap claim on APMF_API::kIntent_CombatAction via
// the lock-free RCU TryGetOwningClaim (Docs/ALLOWANCE-TEMPLATE.md §3), keyed
// by a CATEGORY bitmask (APMF_API::CombatActionCategory, carried in
// APMF_Param::ival): a claim denies a LEAF only when the leaf's own
// classified category bit is SET in the claim's mask -- "claim ch.7 with
// kCombatActionCat_Offense" denies every offensive leaf and leaves
// movement/defense/utility leaves completely untouched (never a blanket
// lock, never an invented deny for an unclassified leaf).
//
// CLASSIFICATION (install-time, exact-name lookup against apmf::cbt::kLeaves
// -- Docs/ALLOWANCE-TEMPLATE.md's graduation brief's own list): offense =
// Attack, AttackLow, Bash, PowerAttack, RangedAttack, SpecialAttack,
// GroundAttack, FlyingAttack, CastImmediateSpell, CastConcentrationSpell,
// CastShout, PrepareDualCast. NOTE: "CombatBehaviorPowerAttack" has NO
// separate leaf on this build's 70-leaf catalog (BehaviorTreeCatalog.h) --
// CombatBehaviorAttack itself appears to cover both normal and power
// attacks; there is no standalone node to classify, and this is logged once
// at install (never silently dropped). "CombatBehaviorAttackFromCover"
// exists as a real leaf but is deliberately NOT classified here (not named
// in the brief) -- a later pass can add it on purpose if marth wants
// cover-attacks folded into "offense" too. Every OTHER leaf (movement,
// block, dodge, flee, cover, search, selectors, ...) is UNCLASSIFIED
// (category 0) and is NEVER looked up against the claim map -- the thunk
// skips actor resolution entirely for those, which is both the correct
// "everything else stays allowed" semantics AND the cheap path for the ~58
// of 70 leaves that are never deniable through this channel.
//
// RETIRED HERE (feat/ai-cast-seats-impl, 2026-09-05) -- read this before adding
// anything back. THREE things this gate used to do are gone, and two of them are
// gone because they now DIRECTLY CONTRADICT how the cast facet works:
//
//  1. The `CombatBehaviorContextMagic` CreateContextNode act()/pop() deny
//     (`apmf::cbt::kCastContextNodes`) is REMOVED, hooks and classification both.
//     Its whole purpose was to stop the AI ever BUILDING its magic context, so
//     APMF's own forced drive could equip and animate a cast without the AI
//     racing it for the hand. That drive is retired; the cast facet is now
//     delivered BY the AI's own magic branch (core/CastSeats.cpp), so denying the
//     context node would suppress the very cast a `kIntent_Cast` claim asks for.
//     It is also the seat whose act()-only deny caused a months-live CTD (the
//     data-stack imbalance recorded under "THE NODE PROTOCOL" above and in
//     INVARIANTS #18) -- removing it is a real, permanent risk reduction, not
//     just a cleanup. COVERAGE TRADED, stated plainly: an explicit
//     `kIntent_CombatAction` claim naming Cast/Offense no longer suppresses the
//     CONTEXT-BUILD path, only the four cast LEAVES (below), so the AI may still
//     build a magic context and equip a spell it then cannot fire. Recorded as an
//     open gap in Docs/DENY-COMPLETENESS-AUDIT.md.
//
//  2. `kIntent_Cast` (ch.8b) no longer contributes an implicit
//     `kCombatActionCat_Cast` deny. It used to mean "the client is firing its own
//     cast, keep the AI's out of the way"; it now means "the AI IS the one
//     casting, on APMF's answer" -- so contributing a Cast deny would make a cast
//     claim silence its own cast. A `kIntent_Cast` claim is invisible to this
//     gate today.
//
//  3. A ch.8 `kIntent_SelectSpell` claim with the old `+ACT` drive opt-in bit no
//     longer contributes anything either -- that bit is retired ABI-wide
//     (APMF_API.h) along with the drive it selected.
//
// WHAT REMAINS, AND WHY IT IS STILL LOAD-BEARING. The four cast LEAVES keep their
// act()/pop() deny and their Cast|Offense classification, because they serve a
// DIFFERENT, still-live intent: `kIntent_CombatAction`. A client that genuinely
// wants "this actor must not cast at all" claims ch.7 with `kCombatActionCat_Cast`
// (or Offense) and gets exactly that. That is NOT subsumed by the cast seats --
// the seats make a CLAIMED cast happen; they do not suppress casting in general.
//
// SCOPE ("when the cast/offense deny arms"). Exactly ONE source now: a winning
// ch.7 `kIntent_CombatAction` claim whose own `param.ival` mask names the leaf's
// classified category. Arm = the claim's Drain publish, disarm = its release
// publish; no separate flag to race, and never an implicit deny inferred from
// another intent.
// AMENDED 2026-12-15 (bound-bow plan 2.3, marth Q2 = A): that sentence is the ch.7
// CATEGORY deny's scope. Beside it, scoped sources deny their own leaf sets by the same
// ForceFail pair: ch.25 (bystander holds), ch.31 (the block hold), the strict order, and
// now the ch.8b CHARGE GUARD. While a hand charges the driven form of a live, driving
// kIntent_Cast claim whose spell is a guarded shape (bound weapon or both hands,
// core/ChargeGuardLogic.h), the actor's own MELEE attack leaves fail at entry: the
// competing source that ends the claim's "charge and fire S" facet (Docs/DENY-
// COMPLETENESS-AUDIT.md #18 row "ch.8b charge"). It denies MELEE leaves only, never a
// cast leaf, so it cannot silence the claim's own cast (the reason the 2026-09-05
// implicit Cast deny was retired), and it lasts at most one charge (no timer: the
// caster's currentSpell clears when the cast fires or is interrupted).
//
// PER-HAND (feat/deny-perhand): this gate is PER-ACTOR, not per-hand -- neither
// the tree node (CombatBehaviorTreeNode's fixed 10-vfunc layout, no per-instance
// data beyond it) nor CombatBehaviorTreeControl documents a hand/casting-source
// field at this seat, so there is no RTTI/struct-verified way to scope THIS
// deny to one hand. Documented gap (INVARIANTS #18) -- Docs/
// DENY-COMPLETENESS-AUDIT.md row 8b. The per-hand requirement IS met at the two
// seats that DO carry a native hand signal: CastGate.cpp
// (MagicCaster::GetCastingSource()) and EquipGate.cpp
// (CombatInventoryItem::itemSlot.equipSlot), both scoping their kIntent_Cast
// narrowing via Allowance::AllowedCastForHand.
// ============================================================================

namespace apmf::actiongate {

    namespace {

        // Exact leaf names to classify "offense" -- verbatim from the
        // graduation brief. See the file header for the two names that don't
        // land 1:1 on this build's real leaf catalog.
        constexpr std::array<const char*, 12> kOffenseLeafNames{ {
            "CombatBehaviorAttack",
            "CombatBehaviorAttackLow",
            "CombatBehaviorBash",
            "CombatBehaviorPowerAttack",   // no separate leaf on this catalog -- see header comment
            "CombatBehaviorRangedAttack",
            "CombatBehaviorSpecialAttack",
            "CombatBehaviorGroundAttack",
            "CombatBehaviorFlyingAttack",
            "CombatBehaviorCastImmediateSpell",
            "CombatBehaviorCastConcentrationSpell",
            "CombatBehaviorCastShout",
            "CombatBehaviorPrepareDualCast",
        } };

        // The FOUR cast leaves get kCombatActionCat_Cast IN ADDITION to Offense, so a
        // kIntent_CombatAction claim can name "no casting" (Cast) separately from "no
        // offense at all" (Offense). RangedAttack et al. are Offense-only, so a Cast-only
        // claim leaves them firing. All four names land 1:1 on this build's 70-leaf catalog.
        // ABI v40 (marth 2026-11-11, HOSTILE OFFENSE): Offense means HOSTILE actions. Under a
        // mask that names Offense but NOT Cast, a cast leaf is denied only when the spell it is
        // about to cast is hostile or of undeclared nature (core/CastLeafNature: the spell is
        // read from the leaf's own context; g_castLeafKind below). A mask that names Cast denies
        // every cast, as before. A leaf whose read is not proven on this runtime has no
        // g_castLeafKind entry and keeps the pre-v40 behaviour (every cast is Offense).
        // NOTE (feat/ai-cast-seats-impl): kIntent_Cast no longer maps onto this
        // category -- see the file header's RETIRED block.
        constexpr std::array<const char*, 4> kCastLeafNames{ {
            "CombatBehaviorCastImmediateSpell",
            "CombatBehaviorCastConcentrationSpell",
            "CombatBehaviorPrepareDualCast",
            "CombatBehaviorCastShout",
        } };

        // ====================================================================
        // PURSUIT LEASH -- ch.23, kIntent_PursuitLeash (ABI v16, ClickUp 86e3ex5ve batch L,
        // 2026-09-25). Its OWN intent, arbitrated separately from ch.7: these leaves carry NO
        // ch.7 category (g_category never names them), and the seats below consult the
        // ch.23 winner only. They share ch.7's act()/pop() thunks (one install per slot per
        // vtable -- a second hook on the same slot would chain two APMF thunks) and the
        // ForceFail pair.
        //
        // THE TEN PURSUIT LEAVES -- goal = the COMBAT TARGET. Measured on both unpacked
        // executables by walking each leaf's act()/update() call graph to the CombatPath type
        // it builds (agentlog apmf-pursuit.md "RE step A"):
        //   Advance, Reposition, Chase      Generic<FindTargetLocation> -> Ref   (melee close-in / out of position; flank chase)
        //   PursueTarget, Stalk             Standard|Flight -> Ref               (low-combat pursue; flanking stalk)
        //   Flank                           Generic<Flank> -> Ref
        //   FlankDistant                    Generic<FlankDistant> -> Location
        //   Surround                        Standard|Flight -> Ref (+ Generic<Retreat>)
        //   MaintainOptimalRange            StraightPath -> Location             (the ranged close-to-range)
        //   FindAttackLocation              Generic<FindAttackLocation>          (the ranged reposition)
        // THE FOUR SEARCH LEAVES -- goal = the combat GROUP's SEARCH CENTRE (CombatGroup
        // +0x100, the position SearchCenter::Enter itself reads; core/BehaviorTreeCatalog.h
        // kSearchLeaves): Search, SearchCenter, SearchLocation, SearchWander -- the 'Search'
        // tree that Low Combat's Search branch and the combat search use. Not in the 70-leaf
        // catalog, so ch.23 installs act/pop on them as well as update.
        // NOT here, on purpose: CheckUnreachableTarget (a reachability test), TrackTarget (no
        // path), the local StraightPath moves (Circle*, Strafe, Backoff, Fallback*,
        // DodgeThreat, FindLateralAttackLocation), Orbit*, flee/cover/hide/exit-water,
        // FindAllyAttackLocation (ally-relative), SearchInvestigateDoor (its goal is a DOOR,
        // not the search centre) and ReturnToCombatArea (its goal is the combat area, not a
        // target -- DENY-COMPLETENESS-AUDIT gap 14 says why neither fits the rule).
        //
        // THE RULE, for an actor whose winning ch.23 claim has a resolved leash:
        //   dist(actor, anchor) > radius  AND  dist(goal, anchor) > dist(actor, anchor)
        // -- "the move would take it FARTHER": moving straight toward the goal never leaves
        // the anchor farther than max(dActor, dGoal), so a goal nearer the anchor than the
        // actor is always allowed (it still fights whatever comes in).
        // Two seats, both the engine's own protocol (core/BehaviorTreeCatalog.h):
        //   act()    -- the ForceFail act()+pop() PAIR (the leaf never starts);
        //   update() -- slot 0x04: a leaf already running (it began inside the radius and has
        //               since carried the actor out) is ended through its own failure exit,
        //               SetFailed(thread, 1) + Ascend(thread); the runner then calls the
        //               node's OWN pop(). Without this half a chase begun inside the radius
        //               runs to the target, however far (an Advance runs its whole path in
        //               one leaf) -- so the leash is refused unless BOTH halves arm on all 14.
        enum class Goal : std::uint8_t { kTarget, kSearchCentre };
        struct LeashLeaf {
            const char*    name;
            REL::VariantID vtbl;
            Goal           goal;
        };
        constexpr std::array<const char*, 10> kPursuitLeafNames{ {
            "CombatBehaviorAdvance",
            "CombatBehaviorChase",
            "CombatBehaviorFindAttackLocation",
            "CombatBehaviorFlank",
            "CombatBehaviorFlankDistant",
            "CombatBehaviorMaintainOptimalRange",
            "CombatBehaviorPursueTarget",
            "CombatBehaviorReposition",
            "CombatBehaviorStalk",
            "CombatBehaviorSurround",
        } };
        constexpr std::size_t kPursuitN = kPursuitLeafNames.size() + apmf::cbt::kSearchLeaves.size();   // 14

        // Filled at Install(): index -> {name, vtable, goal}. Index < 10 = pursuit, >= 10 = search.
        std::array<LeashLeaf, kPursuitN> g_leashLeaves{};

        // vtable -> original update() (slot 0x04), leash leaves only.
        std::unordered_map<std::uintptr_t, std::uintptr_t> g_origUpdate;
        // vtable -> index into g_leashLeaves (a leash leaf; also the per-leaf counters).
        std::unordered_map<std::uintptr_t, std::size_t>    g_pursuitIdx;
        // The engine's leaf-failure exit (verified function rows, or the category is refused).
        std::atomic<std::uintptr_t> g_setFailed{ 0 };
        std::atomic<std::uintptr_t> g_ascend{ 0 };
        std::atomic<bool>           g_pursuitArmed{ false };
        std::atomic<const char*>    g_pursuitNotArmedWhy{ "not installed yet (before kDataLoaded)" };

        // ================================================================
        // THE SUBSTRATE MOVEMENT HOLD (fix/apmf-ooc-substrate, 2026-10-25). Field 2026-10-20 (LoreRim town run 2,
        // Auri, five windows): no substrate cast was ever reached. The combat tree's root is the Parallel "Combat
        // Parallel" {Movement Link, Action Link} (AE builder 47531 0x85F7D0). Its Movement half is the tree "Movement"
        // (AE builder 49436 0x8AD390), rooted at a second Parallel, "Movement Parallel" {Check Unreachable Target
        // Link, Acquire Weapon Link, Acquire Movement Resource > Movement Repeat > Movement Selector, Dodge Threat
        // Link} (composition 0x8ADFF3-0x8AE0C7). A Parallel's update (AE 47425 0x85B150, SE 46169 0x7C42F0,
        // 1.7.104 0x870380) marks ITSELF failed when any child thread finishes failed (state +0x148 == 1 ->
        // SetFailed) and then interrupts every other child (AE 0x85DF30). The substrate force-failed the movement
        // leaves (CheckUnreachableTarget and AcquireResource<2> "Movement", 82 each in window 1), so the Movement
        // Parallel failed, the Combat Parallel failed and interrupted its Action half every frame: "Action resource
        // let through 0, EquipSpell let through 0; the Action branch never ran for this holder". No spell was ever
        // equipped and no CombatMagicCaster built.
        //
        // marth 2026-10-20: "Harbinger should feed it true data and not let it know it was blocked. Thats part of
        // the featureset." So the Movement half is not failed: it is HELD, running. For a held holder the node
        // "Movement Parallel" is entered as a valid EMPTY Parallel and kept the thread's running node:
        //   act  (slot 0x02): the Parallel's OWN data push (AE 47532 0x85F990 / SE 46278 0x7C8260 / 1.7.104 raw
        //        0x874BC0: push 0x20, an empty BSTArray of child threads, flags 0) -- the first half of the
        //        Parallel's own act(), which calls it at +0x11 on all three runtimes (re-read at install). Its
        //        Enter (AE 47424) is NOT run: no child thread is spawned, so no movement leaf ever enters (the
        //        deny is complete at the source) and nothing can fail.
        //   update (slot 0x04, the one new seat): while the hold stands, NOTHING -- the node stays cur_node in
        //        phase 1, the runner (AE 47483 0x85DBA0 / SE 46228 / 1.7.104 0x872DD0) yields the thread every
        //        frame. When it no longer stands (real combat, the close, the hold switched off): the leaf's own
        //        failure exit, SetFailed(thread, 1) + Ascend(thread) (the ch.23 rows): the Combat Parallel fails
        //        ONCE and the controller restarts the tree as the engine built it (a real fight moves at once).
        //   pop (0x03), interrupt (0x05), SaveGame (0x06), LoadGame (0x07): the Parallel's OWN, on its own
        //        valid empty data (pop destroys the empty array, top -= 0x20; interrupt sees no child and
        //        Ascends; a save writes flags 0 + count 0, a load rebuilds an empty Parallel). A save made while
        //        held therefore loads as an ordinary empty Parallel, whose own update completes it.
        // The record below only routes slot 0x04: {thread, node} -> actor, added at the hold's act, removed by the
        // node's own pop. A record whose thread was destroyed without a pop (StopCombat frees the controller and its
        // threads, AE 0x85D9F0 pops nothing) is harmless: any later use of that {thread, node} pair begins with an
        // act(), which rewrites the record; ForgetMovementHolds clears them once the threads are known gone.
        // ================================================================
        constexpr std::size_t kHoldCap = 64;   // 16 holders x one Movement thread each, with room for stale records
        struct HoldRecord {
            void*       thread = nullptr;
            const void* node   = nullptr;
            RE::FormID  actor  = 0;
        };
        std::mutex                          g_holdMx;          // leaf lock: never held across an engine call
        std::array<HoldRecord, kHoldCap>    g_holds{};         // guarded by g_holdMx
        std::atomic<std::uint32_t>          g_holdCount{ 0 };  // records in use (the cheap pre-gate)
        std::atomic<bool>                   g_holdArmed{ false };
        std::atomic<const char*>            g_holdNotArmedWhy{ "not installed yet (before kDataLoaded)" };
        std::atomic<bool>                   g_holdFullLogged{ false };
        std::atomic<std::uint32_t>          g_holdAnomalies{ 0 };
        std::atomic<bool>                   g_holdAnomalyLogged{ false };
        std::uintptr_t                      g_parallelVt = 0;   // the CombatBehaviorParallel vtable (Install only)
        std::unordered_map<std::uintptr_t, std::uintptr_t> g_holdOrigUpdate;   // Parallel vtable -> original slot 0x04
        using DataPush_t = void* (*)(void* a_thread, void* a_out16);   // the Parallel's data push (thread, out)
        std::atomic<std::uintptr_t>         g_holdPush{ 0 };
        std::atomic<std::uintptr_t>         g_holdSetFailed{ 0 };
        std::atomic<std::uintptr_t>         g_holdAscend{ 0 };

        // The record of {thread, node}: its actor, or 0. Erase = also remove it.
        RE::FormID HoldLookup(void* a_thread, const void* a_node, bool a_erase) {
            std::scoped_lock lk(g_holdMx);
            for (auto& r : g_holds) {
                if (r.thread != a_thread || r.node != a_node) continue;
                const RE::FormID a = r.actor;
                if (a_erase) {
                    r = HoldRecord{};
                    g_holdCount.fetch_sub(1, std::memory_order_relaxed);
                }
                return a;
            }
            return 0;
        }

        // Add (or rewrite) the record. False = the table is full (the caller does not hold).
        bool HoldAdd(void* a_thread, const void* a_node, RE::FormID a_actor) {
            std::scoped_lock lk(g_holdMx);
            HoldRecord* free = nullptr;
            for (auto& r : g_holds) {
                if (r.thread == a_thread && r.node == a_node) {
                    r.actor = a_actor;
                    return true;
                }
                if (!free && !r.thread) free = &r;
            }
            if (!free) return false;
            *free = HoldRecord{ a_thread, a_node, a_actor };
            g_holdCount.fetch_add(1, std::memory_order_relaxed);
            return true;
        }

        // The hold's act(): the Parallel's own data push (a valid empty Parallel on the data stack), never its
        // Enter. True = the node is held (the caller returns without running the original act). False = not held
        // (the hold is not armed, or the record table is full: logged once as an ERROR) and the caller goes on.
        bool HoldAct(void* a_this, void* a_control, RE::FormID a_actor) {
            const auto push = g_holdPush.load(std::memory_order_relaxed);
            if (!push || !g_holdArmed.load(std::memory_order_acquire)) return false;
            if (!HoldAdd(a_control, a_this, a_actor)) {
                if (!g_holdFullLogged.exchange(true))
                    spdlog::error("[substrate] MOVEMENT HOLD table FULL ({} records): 0x{}'s Movement half runs as the "
                                  "engine built it (its leaves are force-failed, so the Combat Parallel can kill the "
                                  "Action half again). Logged once; the records free on each held node's pop.",
                                  kHoldCap, apmf::log::Hex(a_actor));
                return false;
            }
            // {thread*, offset}: the 16-byte out the act() itself passes (AE 0x85FCD9 `lea rdx,[rsp+0x20]`).
            alignas(8) std::uint8_t out[16]{};
            reinterpret_cast<DataPush_t>(push)(a_control, out);
            return true;
        }

        // Slot 0x04 on the Parallel vtable. Every Parallel's update passes through untouched (one relaxed load)
        // unless THIS {thread, node} is a held Movement Parallel.
        std::atomic<std::uint32_t> g_holdExHeld{ 0 };
        std::atomic<std::uint64_t> g_holdStaleLogMs{ 0 }, g_holdExHeldLogMs{ 0 };
        // One line per 10 s per kind (combat thread; a CAS on the last-logged time).
        bool RateOk(std::atomic<std::uint64_t>& a_last) {
            const std::uint64_t now  = apmf::clock::MonotonicMs();
            std::uint64_t       prev = a_last.load(std::memory_order_relaxed);
            return (prev == 0 || now - prev >= 10000) && a_last.compare_exchange_strong(prev, now, std::memory_order_relaxed);
        }

        // The node the hold enters: the Parallel named "Movement Parallel" (BSFixedString at node+0x08, the tree
        // builders' naming helper AE 0x85EE10 / SE 0x7C7820 / 1.7.104 0x874040; the same identification ForLeaf makes at
        // act). ASCII case-insensitive (the string pool keeps the first spelling it interned).
        bool NamedMovementParallel(const void* a_node) {
            const char* n = reinterpret_cast<const RE::BSFixedString*>(static_cast<const std::uint8_t*>(a_node) + 0x08)->c_str();
            if (!n) return false;
            const char* lit = "Movement Parallel";
            for (; *n && *lit; ++n, ++lit) {
                const char x = (*n >= 'A' && *n <= 'Z') ? static_cast<char>(*n - 'A' + 'a') : *n;
                const char y = (*lit >= 'A' && *lit <= 'Z') ? static_cast<char>(*lit - 'A' + 'a') : *lit;
                if (x != y) return false;
            }
            return *n == 0 && *lit == 0;
        }

        void HoldUpdateThunk(void* a_this, void* a_control) {
            const auto vt  = *reinterpret_cast<std::uintptr_t*>(a_this);
            const auto oit = g_holdOrigUpdate.find(vt);
            if (oit == g_holdOrigUpdate.end()) return;   // foreign vtable -- no original to recover; touch nothing
            const auto orig = reinterpret_cast<apmf::cbt::Update_t>(oit->second);
            const auto thread = reinterpret_cast<std::uintptr_t>(a_control);
            // The node's own frame: data = thread data base (+0x00) + the frame offset recorded at its entry (+0x120),
            // the same read the Parallel's own slot-0x04 wrapper makes on all three runtimes; +0x10 is the child
            // BSTArray's size (Parallel::Update reads it there). A held node's frame is the EMPTY Parallel the hold
            // pushed. (review F1 / F2 of df5635a)
            const auto frameEmpty = [&]() {
                const auto* base = *reinterpret_cast<std::uint8_t* const*>(thread);
                if (!base) return false;
                const std::uint32_t off = *reinterpret_cast<const std::uint32_t*>(thread + 0x120);
                return *reinterpret_cast<const std::uint32_t*>(base + off + 0x10) == 0;
            };
            const auto isRunning = [&]() {
                return *reinterpret_cast<void* const*>(thread + apmf::cbt::kThreadCurNode) == a_this &&
                       *reinterpret_cast<const std::uint32_t*>(thread + apmf::cbt::kThreadPhase) == 1;
            };
            const RE::FormID actor =
                g_holdCount.load(std::memory_order_relaxed) != 0 ? HoldLookup(a_control, a_this, false) : 0;
            if (actor == 0) {
                // review F2: a Parallel WITH children (node+0x20) entering its update with an EMPTY child array never
                // happens natively (its Enter spawned one thread per child; the array empties only inside this update).
                // It is an ex-held node with no record (a save made while held, then loaded): the failure exit, so the
                // tree restarts once as the engine built it, never the original's silent success with no Movement half.
                //
                // Why the empty-at-ENTRY test cannot hit a native node (disassembly, the same on all three runtimes:
                // AE 0x85B020 / 0x85B150 / 0x85DBA0, SE 0x7C41B0 / 0x7C42F0 / 0x7C6800, 1.7.104 0x870250 / 0x870380 /
                // 0x872DD0): Enter adds one child thread per child (node+0x20) to the array, then sets the thread's
                // wait bit (+0x150 |= 1), so the runner skips update in that step; the wait bit is cleared only by a
                // child thread FINISHING (runner tail: parent +0x150 &= ~1, wake) or by an interrupt (state 2, which
                // calls slot 0x05, never update). A finished child stays in the array until Update itself removes it,
                // and Update Ascends in the SAME call the array reaches 0 (all children succeeded included), so no
                // later update ever sees that node with an empty array. Restricted to the node the hold enters
                // ("Movement Parallel") on top (review of 51d6c65): no other Parallel is ever touched here.
                if (*reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(a_this) + 0x20) > 0 &&
                    isRunning() && frameEmpty() && NamedMovementParallel(a_this)) {
                    reinterpret_cast<apmf::cbt::SetFailed_t>(g_holdSetFailed.load(std::memory_order_relaxed))(a_control, true);
                    reinterpret_cast<apmf::cbt::Ascend_t>(g_holdAscend.load(std::memory_order_relaxed))(a_control);
                    const auto n = g_holdExHeld.fetch_add(1, std::memory_order_relaxed) + 1;
                    if (RateOk(g_holdExHeldLogMs))
                        spdlog::info("[substrate] MOVEMENT HOLD: an ex-held Parallel (children on the node, an empty frame, no "
                                     "record: a save made while held) ended through its failure exit; the tree restarts "
                                     "once ({} so far).", n);
                    return;
                }
                return orig(a_this, a_control);   // an ordinary Parallel (the Combat Parallel included)
            }
            // review F1: a record is trusted only on the empty frame the hold pushed. Anything else is a NATIVE Parallel
            // on a reused {thread, node} (a stale record): drop the record and let the engine's own update run.
            if (!frameEmpty()) {
                HoldLookup(a_control, a_this, true);
                const auto n = g_holdAnomalies.fetch_add(1, std::memory_order_relaxed) + 1;
                apmf::combatsubstrate::NoteHold(actor, apmf::combatsubstrate::HoldEvent::kAnomaly);
                if (RateOk(g_holdStaleLogMs))
                    spdlog::warn("[substrate] MOVEMENT HOLD: a stale record (0x{}) named a Parallel whose frame is NOT empty "
                                 "(a native node) -- record dropped, the engine's own update runs ({} anomaly(s) so far).",
                                 apmf::log::Hex(actor), n);
                return orig(a_this, a_control);
            }

            // The runner calls update on its cur_node in phase 1 (AE 0x85DC57). Anything else is not trusted: the
            // node is left as it is (never the Parallel's own update on a thread whose running node is another).
            if (*reinterpret_cast<void* const*>(thread + apmf::cbt::kThreadCurNode) != a_this ||
                *reinterpret_cast<const std::uint32_t*>(thread + apmf::cbt::kThreadPhase) != 1) {
                g_holdAnomalies.fetch_add(1, std::memory_order_relaxed);
                apmf::combatsubstrate::NoteHold(actor, apmf::combatsubstrate::HoldEvent::kAnomaly);
                if (!g_holdAnomalyLogged.exchange(true))
                    spdlog::warn("[substrate] MOVEMENT HOLD update() ANOMALY for 0x{}: the held node is not the thread's "
                                 "cur_node in phase 1 -- left untouched. Counted; the runner protocol in "
                                 "core/BehaviorTreeCatalog.h needs re-measuring if this recurs.",
                                 apmf::log::Hex(actor));
                return;
            }
            if (apmf::combatsubstrate::HoldsMovement(actor)) {
                apmf::combatsubstrate::NoteHold(actor, apmf::combatsubstrate::HoldEvent::kUpdate);
                return;   // HELD: running, nothing to do this frame (the thread yields)
            }
            // The hold no longer stands: the leaf's own failure exit. The Combat Parallel fails once and the
            // controller restarts the tree as the engine built it; the runner then calls this node's own pop().
            reinterpret_cast<apmf::cbt::SetFailed_t>(g_holdSetFailed.load(std::memory_order_relaxed))(a_control, true);
            reinterpret_cast<apmf::cbt::Ascend_t>(g_holdAscend.load(std::memory_order_relaxed))(a_control);
            apmf::combatsubstrate::NoteHold(actor, apmf::combatsubstrate::HoldEvent::kReleased);
        }

        // The per-actor leash, written ONLY on the game thread (ch.23 Engage / OnOwnerChanged /
        // Release, and the load reset), read by the seats under a shared_lock. The anchor is
        // resolved to a HANDLE on the game thread (the seats never look up a form -- the
        // ch.20 precedent). The published claim is still the gate: no winning ch.23 claim ->
        // no deny, whatever this map holds.
        struct Leash {
            RE::FormID      anchorFid = 0;
            RE::ActorHandle anchor{};
            float           radius    = 0.0f;
        };
        std::shared_mutex                      g_leashMx;
        std::unordered_map<RE::FormID, Leash>  g_leash;
        std::atomic<std::size_t>               g_leashCount{ 0 };

        // RULE C counters (printed by PursuitHeartbeat even at zero). "seen" counts every
        // leash-leaf act() on ANY actor -- the anchor that proves the leaves run at all
        // (principle 5); the rest are for leashed actors only.
        std::array<std::atomic<std::uint64_t>, kPursuitN> g_pSeen{};      // act(), any actor
        std::array<std::atomic<std::uint64_t>, kPursuitN> g_pDenyAct{};   // act() denied (never started)
        std::array<std::atomic<std::uint64_t>, kPursuitN> g_pEndUpd{};    // running leaf ended at update()
        std::atomic<std::uint64_t> g_pPassInside{ 0 };      // actor within the radius
        std::atomic<std::uint64_t> g_pPassCloser{ 0 };      // goal no farther from the anchor than the actor
        std::atomic<std::uint64_t> g_pPassNoAnchor{ 0 };    // anchor unresolved / unloaded / dead / self
        std::atomic<std::uint64_t> g_pPassOtherSpace{ 0 };  // anchor in another cell / worldspace
        std::atomic<std::uint64_t> g_pPassNoTarget{ 0 };    // no goal to measure (no target / no search centre)
        std::atomic<std::uint64_t> g_pPassStale{ 0 };       // no leash entry, or it names another anchor
        std::atomic<std::uint64_t> g_pPassHeld{ 0 };        // the goal is a HELD engagement's target (2026-10-12)
        std::atomic<std::uint64_t> g_pHeldOutranked{ 0 };   // ...but the leash claim outranks the engagement (F-3)

        // ch.23 LEASH RETURN (2026-10-12). The seats stamp, per LEASHED actor, when a search leaf last
        // ran (act) and when one was last leash-denied; LeashReturnPoll (game thread) reads them. Only
        // leashed actors ever reach the stamp (LeashAct returns earlier for everyone else).
        std::mutex                                     g_searchMx;
        std::unordered_map<RE::FormID, std::uint64_t>  g_searchSeenMs;     // monotonic ms
        std::unordered_map<RE::FormID, std::uint64_t>  g_searchDeniedMs;
        void StampSearch(RE::FormID a_id, bool a_denied) {
            const auto now = apmf::clock::MonotonicMs();
            std::scoped_lock lk(g_searchMx);
            g_searchSeenMs[a_id] = now;
            if (a_denied) g_searchDeniedMs[a_id] = now;
        }
        std::atomic<std::uint64_t> g_pUpdAnomaly{ 0 };      // update() for a node that is not cur_node / phase != 1
        std::atomic<bool>          g_pUpdAnomalyLogged{ false };
        constexpr std::uint64_t    kPursuitHeartbeatMs = 30000;
        std::atomic<std::uint64_t> g_pLastHeartbeatMs{ 0 };

        // Deny-line rate limit, per actor (the combat thread can re-enter a denied leaf every
        // tree loop). Touched only on a deny, never on the pass-through path.
        std::mutex                                     g_pLogMx;
        std::unordered_map<RE::FormID, std::uint64_t>  g_pLastLogMs;
        constexpr std::uint64_t                        kPursuitLogGapMs = 2000;
        // ====================================================================

        // ====================================================================
        // PFP PHASE 0 -- movement-leaf OBSERVE-ONLY reporting (marth 2026-09-06,
        // scratchpad/progressive-facet-probe-design.md §3.1.2). ZERO new hooks:
        // this rides the SAME act() thunk already installed above on all 70
        // leaves. Movement leaves are deliberately NEVER classified into
        // g_category (see the file header -- "everything else stays allowed"),
        // so the classification here is a SEPARATE, deny-inert lookup table
        // consulted BEFORE the `leafCat == 0` early-return, purely to observe
        // and log -- it never denies anything and never changes what `orig`
        // returns.
        //
        // THE OPEN QUESTION THIS SETTLES (design doc §3.1.2, "the single most
        // consequential unknown"): does ch.1's FULL block
        // (channels/MovementDeny.cpp: KeepOffsetFromActor(self,0) +
        // SetDontMove(true)) actually stop the combat AI's OWN movement
        // branch, or does the behaviour tree keep entering movement leaves
        // underneath the block regardless? Scope: only actors that currently
        // hold a WINNING kIntent_MovementBlock (ch.1) claim -- read the same
        // way the existing deny path reads kIntent_CombatAction, one RCU
        // snapshot lookup, no new API.
        //
        // THE LEAF LIST IS A HYPOTHESIS, NOT AN ASSERTION (RULE C/"no silent
        // negatives" -- design doc §3.1.3 item 3). Only 8 of BehaviorTreeCatalog.h's
        // 70 leaves are corroborated by an independent source (CombatPathingRevolution's
        // OWN `CombatBehaviorNodesMovement.h`, which groups exactly these 8 under a
        // "CloseMovement" context). The remaining ~22 are HYPOTHESIS-BY-NAMING only
        // (locomotion-shaped names with no independent confirmation) -- they are
        // still instrumented, because the entire point of an observe-only probe is
        // to let the field tell us which of them actually fire, not to assume it.
        // Leaves already classified Offense/Cast, equip leaves, selectors, and
        // pure-utility/control nodes (ForceFail, Pause, DrinkPotion, FindWeapon,
        // the Find*AttackLocation trio, WaitBehindCover, CheckUnreachableTarget,
        // SearchInvestigateDoor, DiveBomb, PerchAttack) are deliberately EXCLUDED
        // as ambiguous or out of scope -- a later pass can fold any of them in once
        // this run's field data says whether they behave like locomotion.
        constexpr std::array<const char*, 8> kMovementLeafConfirmed{ {
            "CombatBehaviorAdvance",
            "CombatBehaviorBackoff",
            "CombatBehaviorCircle",
            "CombatBehaviorCircleDistant",
            "CombatBehaviorFallback",
            "CombatBehaviorFallbackToRanged",
            "CombatBehaviorReposition",
            "CombatBehaviorSurround",
        } };
        constexpr std::array<const char*, 22> kMovementLeafHypothesis{ {
            "CombatBehaviorChase",
            "CombatBehaviorDodgeThreat",
            "CombatBehaviorExitWater",
            "CombatBehaviorFindCover",
            "CombatBehaviorFlank",
            "CombatBehaviorFlankDistant",
            "CombatBehaviorFlee",
            "CombatBehaviorFleeThroughDoor",
            "CombatBehaviorFleeToAlly",
            "CombatBehaviorFleeToCover",
            "CombatBehaviorHide",
            "CombatBehaviorHover",
            "CombatBehaviorLand",
            "CombatBehaviorMaintainOptimalRange",
            "CombatBehaviorOrbit",
            "CombatBehaviorOrbitDistant",
            "CombatBehaviorPursueTarget",
            "CombatBehaviorReturnToCombatArea",
            "CombatBehaviorStalk",
            "CombatBehaviorStrafe",
            "CombatBehaviorTakeoff",
            "CombatBehaviorTrackTarget",
        } };

        std::atomic<bool> g_mvcbtEnabled{ false };   // [Probe.mvcbt] Enable, default 0

        // vtable -> movement leaf name. Populated at Install() from the two lists
        // above; a lookup HIT means "this act() call is a movement-shaped leaf,"
        // independent of g_category (which stays 0 for all of these -- never denied).
        std::unordered_map<std::uintptr_t, const char*> g_movementLeaf;

        // RULE C heartbeats -- printed even at zero by PfpHeartbeat() below.
        // "anchor": every movement-leaf act() call seen while the probe is armed,
        // ANY actor -- proves the thunk itself is alive regardless of whether
        // anyone currently holds a ch.1 claim (the fact a subject-scoped count
        // alone could never establish -- see RULE C's own worked example).
        std::atomic<std::uint64_t> g_mvcbtAnchorHits{ 0 };
        // "ch1": the subset of the above where the deliberating actor currently
        // holds a WINNING kIntent_MovementBlock claim -- the number that actually
        // answers this facet's question.
        std::atomic<std::uint64_t> g_mvcbtCh1Hits{ 0 };

        // RULE D -- high-water dedup by TRANSITION, never a timer: one line per
        // (actor, new leaf), never a repeat of the same leaf. Guarded the same way
        // AiCastSeats.cpp's throttle tables are (a small mutex; combat-thread calls
        // here are rare -- gated behind an INI flag AND a live ch.1 claim).
        std::mutex                                       g_mvcbtMx;
        std::unordered_map<RE::FormID, const char*>      g_mvcbtLastLeaf;

        // RULE E/session volume cap for the transition lines (heartbeats are far
        // fewer and are never capped -- RULE C, they must never go silent).
        constexpr std::uint64_t    kMvcbtLineCap = 1500;
        std::atomic<std::uint64_t> g_mvcbtLineCount{ 0 };

        // Heartbeat cadence. No CombatController-lifetime ("episode") signal is
        // wired at this seat, so this is a fixed main-thread interval instead of a
        // true per-episode print -- a deliberate, documented approximation, not an
        // invented episode boundary.
        constexpr std::uint64_t    kMvcbtHeartbeatMs = 30000;
        std::atomic<std::uint64_t> g_mvcbtLastHeartbeatMs{ 0 };
        // ====================================================================

        std::atomic<bool> g_installed{ false };

        // vtable runtime address -> original act() (slot 0x02; always the passthrough target).
        std::unordered_map<std::uintptr_t, std::uintptr_t> g_orig;
        // vtable runtime address -> original pop() (slot 0x03; the act()'s paired half).
        std::unordered_map<std::uintptr_t, std::uintptr_t> g_origPop;
        // vtable runtime address -> classified category bitmask (0 = never denied,
        // and therefore never even looked up against a claim -- see header).
        std::unordered_map<std::uintptr_t, std::uint32_t>  g_category;
        // ch.7 HOSTILE OFFENSE (ABI v40): the cast leaves whose spell read is proven on this runtime
        // (core/CastLeafNature). Written at Install only (like g_category); a cast leaf missing here
        // counts as Offense whatever it casts.
        std::unordered_map<std::uintptr_t, apmf::castleafnature::LeafKind> g_castLeafKind;
        // The combat substrate's leaf index (0..69 = apmf::cbt::kLeaves, 70..73 = kSearchLeaves), for
        // every leaf whose act() AND pop() are installed. Written at Install only (like g_category).
        std::unordered_map<std::uintptr_t, std::uint32_t>  g_leafIdx;
        // ch.25 BYSTANDER HITS (kCastGuard_Bystanders): the weapon attack leaves (vtable -> castguard::kWeaponMelee
        // and / or kWeaponRanged), for castguard::HoldWeaponAttack. Written at Install only, PAIRED leaves only.
        std::unordered_map<std::uintptr_t, std::uint8_t>   g_weaponLeaf;
        // ch.31 BLOCK HOLD (ABI v43): the engine tree's own guard leaves, Block and BlockAttack (0 = not paired).
        // Each raises the guard at its entry and LOWERS it from its pop (AE 0x86C5F0 / 0x86C6C0: the Left Release
        // action), so while Harbinger holds an actor's guard they fail at entry. Written at Install only.
        std::uintptr_t    g_blockVt = 0, g_blockAttackVt = 0;
        std::atomic<bool> g_blockHoldArmed{ false };

        // ForceFail's ORIGINAL act() + pop() -- the proven deny mechanism, as a PAIR
        // (see header). Both must resolve or the deny is refused at install.
        std::atomic<std::uintptr_t> g_forceFailAct{ 0 };
        std::atomic<std::uintptr_t> g_forceFailPop{ 0 };

        using Pop_t = void (*)(void* a_this, void* a_control);   // slot 3, type-erased

        // The paired-pop bookkeeping: set by ActThunk on a deny, consumed by the
        // very next PopThunk for the same {node, control} on this OS thread.
        struct PendingPop {
            void* node    = nullptr;
            void* control = nullptr;
        };
        thread_local PendingPop t_pending{};

        // Protocol-anomaly counter: a pop() arrived while a DIFFERENT pending
        // pop was recorded (impossible by the runner's construction -- counted
        // and logged once, never trusted silently).
        std::atomic<std::uint32_t> g_popAnomalies{ 0 };
        std::atomic<bool>          g_popAnomalyLogged{ false };

        // The resolvers live in core/BehaviorTreeCatalog.h (one shared reader: here, core/MoveProbe, core/MoveOrder).
        using apmf::cbt::IsActorRef;
        using apmf::cbt::ResolveController;
        using apmf::cbt::ResolveDeliberatingActor;

        // ---- SUBSTRATE UNRESOLVED-ACT PROBE (fix/apmf-gate-probe-proxy-name, 2026-10-26; principle 5, PASSIVE) ----
        // Field 2026-10-26d: a substrate window closed `tree-outside-gate` with "Combat Parallel entered 0" and
        // "ForLeaf early returns 0" -- the holder's tree ran, yet ForLeaf never saw the holder's id. One suspect is
        // ResolveDeliberatingActor answering 0 for that tree's control. This logs the FIRST act() of a substrate-
        // indexed node whose deliberating actor did NOT resolve, once per substrate window (the window serial
        // combatsubstrate::WindowSerial bumps on every slot taken): the node, the control's master_controller,
        // BOTH attackerHandle reads as RAW handle values (A = master_controller+0x28, B = [master_controller+0x20]
        // +0x28; 0 = never written) and the OS thread. It re-reads exactly the words ResolveDeliberatingActor just
        // read (no new dereference, no handle resolve), writes nothing the gate reads, and changes no verdict:
        // the act still goes on as kNotHolder. Unattributed by construction -- it may be any combatant's tree.
        std::atomic<std::uint32_t> g_unresLoggedSerial{ 0 };   // the window serial the last line was for
        std::atomic<std::uint32_t> g_unresSince{ 0 };          // unresolved substrate-node acts since the last line

        const char* SubstrateNodeName(std::uint32_t a_idx) {
            if (a_idx < apmf::cbt::kLeaves.size()) return apmf::cbt::kLeaves[a_idx].name;
            a_idx -= static_cast<std::uint32_t>(apmf::cbt::kLeaves.size());
            if (a_idx < apmf::cbt::kSearchLeaves.size()) return apmf::cbt::kSearchLeaves[a_idx].name;
            a_idx -= static_cast<std::uint32_t>(apmf::cbt::kSearchLeaves.size());
            if (a_idx < apmf::cbt::kParamLeaves.size()) return apmf::cbt::kParamLeaves[a_idx].name;
            return "?";
        }

        void ProbeUnresolvedAct(std::uintptr_t a_vt, std::uint32_t a_leafIdx, void* a_control) {
            const std::uint32_t serial = apmf::combatsubstrate::WindowSerial();
            std::uint32_t       seen   = g_unresLoggedSerial.load(std::memory_order_relaxed);
            if (seen == serial || !g_unresLoggedSerial.compare_exchange_strong(seen, serial, std::memory_order_relaxed)) {
                g_unresSince.fetch_add(1, std::memory_order_relaxed);   // counted for the next window's line
                return;   // this window already has its line (or another thread is writing it)
            }
            const std::uint32_t since = g_unresSince.exchange(0, std::memory_order_relaxed) + 1;   // + this one
            void*         mc  = a_control ? reinterpret_cast<apmf::cbt::TreeControl*>(a_control)->master_controller : nullptr;
            void*         hop = nullptr;
            std::uint32_t hA = 0, hB = 0;
            if (mc) {
                hA  = reinterpret_cast<apmf::cbt::ControllerMini*>(mc)->attackerHandle.native_handle();
                hop = *reinterpret_cast<void**>(reinterpret_cast<std::uintptr_t>(mc) + 0x20);
                if (hop) hB = reinterpret_cast<apmf::cbt::ControllerMini*>(hop)->attackerHandle.native_handle();
            }
            spdlog::info("[substrate] GATE UNRESOLVED act (window serial {}): node {} '{}' (vtable rva 0x{}), control "
                         "0x{}, master_controller 0x{} (A: attackerHandle +0x28 raw 0x{}), its +0x20 0x{} (B: attackerHandle "
                         "+0x28 raw 0x{}), thread {}; neither read resolves to an actor, so the gate treated it as no "
                         "holder ({} unresolved substrate-node act(s) since the previous line; first per window only).",
                         serial, a_leafIdx, SubstrateNodeName(a_leafIdx),
                         apmf::log::Hex(a_vt - REL::Module::get().base()),
                         apmf::log::Hex(reinterpret_cast<std::uintptr_t>(a_control), 16),
                         apmf::log::Hex(reinterpret_cast<std::uintptr_t>(mc), 16), apmf::log::Hex(hA),
                         apmf::log::Hex(reinterpret_cast<std::uintptr_t>(hop), 16), apmf::log::Hex(hB),
                         REX::W32::GetCurrentThreadId(), since);
        }

        // THE leash decision, shared by the act() and update() seats (see the PURSUIT LEASH
        // section). Runs on a combat behaviour thread: the leash entry is copied out under a
        // shared_lock (released before any engine call), the actors come from handle-table
        // reads, the distances from the references' own data.location and, for a search leaf,
        // from the combat group's search centre read exactly as SearchCenter::Enter reads it
        // (unlocked, BehaviorTreeCatalog.h). Never a form lookup. Every pass-through reason is
        // counted (RULE C), so a leash that never bites says why.
        // THE HELD ENGAGEMENT vs the leash (review F-3, RANKED): the held approach is exempt only when the
        // engagement claim's priority on the leash's own facet (CombatAction) is at least the leash claim's.
        // A tie is the engagement's (marth 2026-10-12: "once an engagement is called in harbinger its
        // move-to, it cannot be lost"); a strictly higher leash still bounds it (counted, not exempted).
        bool HeldOutranksLeash(RE::FormID a_actor, std::uint32_t a_goalHandle, APMF_API::Handle a_leashH) {
            const int via = apmf::combatentry::hold::HeldVia(a_actor, a_goalHandle, false);
            if (via == 0) return false;
            APMF_API::APMF_Param p{};
            float                basis = 0.0f;
            APMF_API::Handle     eh    = APMF_API::kInvalidHandle;
            apmf::ControlMap::Get().TryGetOwningClaimBasis(
                a_actor, via == 1 ? APMF_API::kIntent_TargetPin : APMF_API::kIntent_CombatEntry, p, basis, &eh);
            int pe = 0, pl = 0;
            try {
                pe = apmf::sources::ClaimPriority(eh, apmf::sources::Facet::kCombatAction);
                pl = apmf::sources::ClaimPriority(a_leashH, apmf::sources::Facet::kCombatAction);
            } catch (...) {
                return true;   // the engagement wins the tie it would get at default priorities
            }
            if (pe < pl) {
                g_pHeldOutranked.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
            apmf::combatentry::hold::HeldVia(a_actor, a_goalHandle, true);   // count the exemption
            return true;
        }

        bool PursuitDenies(void* a_control, RE::FormID a_actorFid, const APMF_API::APMF_Param& a_claim,
                           APMF_API::Handle a_leashH, Goal a_goal, float& a_dActor, float& a_dGoal, float& a_radius) {
            Leash l{};
            {
                std::shared_lock lk(g_leashMx);
                const auto       it = g_leash.find(a_actorFid);
                if (it != g_leash.end()) l = it->second;
            }
            if (l.anchorFid == 0 || l.anchorFid != a_claim.target) {   // no entry, or mid-publish of a new anchor
                g_pPassStale.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
            RE::NiPointer<RE::Actor> self;
            auto*                    ctrl = ResolveController(a_control, self);
            if (!ctrl || !self || self->GetFormID() != a_actorFid) {
                g_pPassStale.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
            const auto anchor = l.anchor.get();
            if (!anchor || anchor.get() == self.get() || anchor->IsDead()) {
                g_pPassNoAnchor.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
            // Distances across a load door mean nothing: the anchor must share the actor's
            // worldspace (exterior) or its cell (interior). Otherwise the leash is silent.
            auto*      wsSelf = self->GetWorldspace();
            auto*      wsAnch = anchor->GetWorldspace();
            const bool same   = wsSelf ? (wsSelf == wsAnch)
                                       : (!wsAnch && self->GetParentCell() &&
                                          self->GetParentCell() == anchor->GetParentCell());
            if (!same) {
                g_pPassOtherSpace.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
            const RE::NiPoint3 pA = anchor->GetPosition();
            const float        dS = self->GetPosition().GetDistance(pA);
            if (!(dS > l.radius)) {
                g_pPassInside.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
            RE::NiPoint3 goal{};
            if (a_goal == Goal::kTarget) {
                // THE HELD ENGAGEMENT (marth 2026-10-12): a client-called engagement is a move-to that
                // cannot be lost, so the leash never bounds the approach to the HELD target; it still
                // bounds every other pursuit and every wandering search.
                if (HeldOutranksLeash(a_actorFid, ctrl->targetHandle.native_handle(), a_leashH)) {
                    g_pPassHeld.fetch_add(1, std::memory_order_relaxed);
                    return false;
                }
                const auto target = ctrl->targetHandle.get();
                if (!target) {
                    g_pPassNoTarget.fetch_add(1, std::memory_order_relaxed);
                    return false;
                }
                goal = target->GetPosition();
            } else {
                const auto group = reinterpret_cast<std::uintptr_t>(ctrl->combatGroup);
                // ...and a search FOR the held target (the group's targetToSearchFor, +0xFC: an ActorHandle
                // written by CombatGroup's own setter, AE 0x809B20 / SE 0x76FEB0, and loaded beside the search
                // centre, AE 0x80B683) is that same move-to: the leash lets it run too.
                if (group &&
                    HeldOutranksLeash(a_actorFid,
                                      *reinterpret_cast<const std::uint32_t*>(group + apmf::cbt::kGroupTargetToSearchFor),
                                      a_leashH)) {
                    g_pPassHeld.fetch_add(1, std::memory_order_relaxed);
                    return false;
                }
                if (!group || !*reinterpret_cast<void* const*>(group + apmf::cbt::kGroupSearchLocSpace)) {
                    g_pPassNoTarget.fetch_add(1, std::memory_order_relaxed);
                    return false;
                }
                goal = *reinterpret_cast<const RE::NiPoint3*>(group + apmf::cbt::kGroupSearchLoc);
            }
            const float dG = goal.GetDistance(pA);
            if (!(dG > dS)) {
                g_pPassCloser.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
            a_dActor = dS;
            a_dGoal  = dG;
            a_radius = l.radius;
            return true;
        }

        void LogPursuitDeny(RE::FormID a_id, bool a_atUpdate, std::size_t a_idx, float a_dS, float a_dG, float a_r) {
            const auto now = apmf::clock::MonotonicMs();
            {
                std::scoped_lock lk(g_pLogMx);
                auto&            last = g_pLastLogMs[a_id];
                if (last != 0 && now - last < kPursuitLogGapMs) return;   // counted either way; the line is rate-limited
                last = now;
            }
            const bool search = a_idx < kPursuitN && g_leashLeaves[a_idx].goal == Goal::kSearchCentre;
            spdlog::info("[ch.23] 0x{} LEASH {} {}: the actor is {:.0f} from its anchor (radius {:.0f}) and its "
                         "{} {:.0f} -- the move would take it farther. (Counts per leaf in the [ch.23] pursuit "
                         "heartbeat; this line is limited to one per {} ms per actor.)",
                         apmf::log::Hex(a_id), a_atUpdate ? "ENDED at update()" : "DENIED at act()",
                         a_idx < kPursuitN ? g_leashLeaves[a_idx].name : "?", a_dS, a_r,
                         search ? "search centre" : "target", a_dG, kPursuitLogGapMs);
        }

        // HARBINGER 1b (2026-10-12): a claim's deny (ch.7) or leash end (ch.23) overrides a leaf the
        // ENGINE's combat behaviour tree chose. That choice is the Engine source on the CombatAction
        // facet: named (a registry hit) and RANKED -- the deny stands only when the claim's priority
        // is strictly above Engine's (APMF_Sources.ini; defaults client 50 > unregistered 20, so
        // nothing changes unless the player raises Engine). When it does not, the leaf RUNS
        // (orig), counted as Engine "stood" and logged (rate-limited per actor). Called only after
        // every mechanism check passed, so "overruled" counts real denies. Combat thread.
        bool ClaimOutranksTree(APMF_API::Handle a_h, RE::FormID a_fid, const char* a_tag, std::uint32_t a_key) {
            // APMF-B71 (SEV-5): nothing may unwind into the engine's tree runner. A throw here (an
            // allocation in the registry, the line limiter or the log) keeps the pre-1b answer: the
            // claim's deny stands, which is also the default-priority answer.
            apmf::facetattr::Verdict v;
            try {
                v = apmf::facetattr::Decide(apmf::sources::Facet::kCombatAction, a_h, apmf::sources::kEngineSource,
                                            a_fid, "");
            } catch (...) {
                return true;
            }
            if (v.enforce) return true;
            try {
                if (!apmf::facetattr::LineDue(apmf::sources::Facet::kCombatAction, a_fid, a_key)) return false;
                spdlog::info("[{}] 0x{} the engine's combat tree chose a leaf claim h={} would deny; {} priority {} "
                             "does not outrank Engine (priority {}) on the CombatAction facet, so the leaf RUNS "
                             "(APMF_Sources.ini). Logged at most once per 5 s per actor.",
                             a_tag, apmf::log::Hex(a_fid), a_h, apmf::facetattr::NameOr(v.client, "an internal claim"),
                             v.claimPrio, v.srcPrio);
            } catch (...) {
            }
            return false;
        }

        // ch.23 act() half: a leash leaf's act(). NOT a ch.7 path -- these leaves carry no ch.7
        // category -- so ch.7's own logic never sees them. Deny = the same ForceFail PAIR.
        void* LeashAct(void* a_this, void* a_control, apmf::cbt::Act_t a_orig, std::size_t a_idx);

        // PFP Phase 0 -- OBSERVE ONLY (see the PFP section above). Called from
        // ActThunk BEFORE the leafCat==0 early-return, since every movement leaf
        // IS category 0 (never classified for deny) and would otherwise never
        // reach any code below that gate. Never denies, never touches `orig`'s
        // return; a pure side-channel read + log. Also declared BEFORE ActThunk
        // for the same ordering reason as ResolveDeliberatingActor above.
        void PfpObserveMovementLeaf(std::uintptr_t vt, void* a_control) {
            const auto mit = g_movementLeaf.find(vt);
            if (mit == g_movementLeaf.end()) return;   // not a movement-shaped leaf -- nothing to report

            g_mvcbtAnchorHits.fetch_add(1, std::memory_order_relaxed);   // RULE C: the anchor is alive

            if (apmf::ControlMap::Get().ControlledCount() == 0)
                return;   // near-zero cost: nobody is claimed on anything right now

            const RE::FormID actorFid = ResolveDeliberatingActor(a_control);
            if (actorFid == 0) return;   // unresolvable -- degrade to silence, never a guess (#17)

            APMF_API::APMF_Param blockParam{};
            if (!apmf::ControlMap::Get().TryGetOwningClaim(actorFid, APMF_API::kIntent_MovementBlock, blockParam))
                return;   // this actor has no winning ch.1 claim -- out of scope for this question

            g_mvcbtCh1Hits.fetch_add(1, std::memory_order_relaxed);

            const char* leafName = mit->second;
            bool        emit     = false;
            {
                std::scoped_lock lock(g_mvcbtMx);
                auto&            last = g_mvcbtLastLeaf[actorFid];
                if (last != leafName) {   // RULE D: transition dedup, never a repeat, never a timer
                    last = leafName;
                    emit = true;
                }
            }
            if (!emit) return;

            const auto lineIdx = g_mvcbtLineCount.fetch_add(1, std::memory_order_relaxed);
            if (lineIdx < kMvcbtLineCap) {
                spdlog::info("[pfp] mvcbt A 0x{} leaf={} stage=MC2 block=1", apmf::log::Hex(actorFid), leafName);
            } else if (lineIdx == kMvcbtLineCap) {
                spdlog::warn("[pfp] mvcbt line cap ({}) reached -- further transition lines suppressed "
                             "this session (heartbeats keep printing, RULE C). Not a mask: the cap and "
                             "this trip are themselves logged (#7).", kMvcbtLineCap);
            }
        }

        // ====================================================================
        // RANGED-SELECT PROBE ([Probe] bRangedSelect, 2026-09-29) -- PHASE 1, PASSIVE.
        //
        // WHY. A melee-only follower whose ch.17 declaration owns Right+Left (swords) fought a
        // flying dragon: the combat AI kept SELECTING the Glass Bow (the ch.17 sink refused it
        // 114 times at EquipObject, path=CombatNode) and kept a RANGED plan (MaintainOptimalRange /
        // FindAttackLocation). Nothing in Harbinger refuses a Ranged item at SELECTION, so the
        // deny is incomplete at that layer (principle 2). Phase 2 would refuse it at the Ranged
        // CheckShouldEquip seat. Principle 5: this phase only OBSERVES, so the next field session
        // shows that seat and the engine's unreachable-target handling actually running.
        //
        // WHAT THE ENGINE DOES (measured on both unpacked executables, agentlog
        // apmf-ranged-select-probe.md):
        //   * SELECTION = CombatInventory's evaluate (AE 44899 0x8134C0 / SE 43666 0x7790A0).
        //     For every item of every category it tests slot occupancy and range, then calls the
        //     item's CheckShouldEquip (vfunc 0x0F) and, on YES, GetResource (0x10) and adds the
        //     item to the primary (+0x118) or secondary (+0x148) CombatEquipment set. The Melee,
        //     Ranged and Shield items do not override 0x0F: all three hold the base
        //     `return !IsFleeing(ctrl)` (AE 0x817FC0 / SE 0x77DC90). A bow is therefore refused at
        //     selection only while the actor flees. core/AiCastSeats.cpp observes that call on
        //     the Ranged vtable.
        //   * "path=CombatNode" in the equip-obs log is two LEAVES: CombatBehaviorEquipObject
        //     (act AE 47732 -> 48124, whose EquipObject call returns to 0x877F1B, the ret= of all
        //     114 bow refusals) and CombatBehaviorEquipRangedWeapon (act 47733 -> 48126: equips
        //     the item's ammo, then runs 48124). Both read the item from the CURRENT context:
        //     window = thread+0x128 {pointer to the data base, u32 offset at +0x130}, context =
        //     *window + offset, CombatInventoryItem* at context+8 (SE 46955/46957 read the same
        //     offsets). The probe reads those bytes BEFORE the leaf runs -- the same bytes the
        //     leaf reads unconditionally a few instructions later.
        //   * CombatBehaviorCheckUnreachableTarget (act = push 0x10 {path request, timer}; update
        //     AE 49240 / SE 48214): if its combat blackboard value is <= 0 it fails at once
        //     (SetFailed + Ascend, the leaf's ONLY SetFailed). Otherwise it periodically paths
        //     from the actor to its target: when the path reaches the target it writes 0 and
        //     ascends (success); when the path ends short it writes the gap distance and keeps
        //     running; a failed path writes nothing. So its outcome is the thread state at its
        //     pop() (the runner 47483 calls the node's pop() with the state untouched): 0 =
        //     REACHABLE, 1 = FAILED (gate <= 0), 2 = INTERRUPTED (its parent moved on while it
        //     was still running, i.e. the target was never proven reachable in that run).
        //
        // SCOPE: actors holding a winning ch.17 claim (ControlMap::TryGetEquipSet). Leaf counts
        // (the "which leaves run" summary) are kept only while that claim OWNS a hand
        // (Right or Left). Composite nodes (selectors, Sequence, Parallel, Repeat, the dynamic
        // conditional) are counted but left out of the summary line.
        //
        // COST: act() and pop() run once per node ENTRY, not per frame. With the flag on, a
        // leaf act() for any combat actor pays one hash lookup (vtable -> leaf index), the
        // ControlledCount() pre-gate, the actor handle resolve and one RCU claim read; a
        // claimed actor adds one short leaf lock. pop() adds one compare, except for the one
        // CheckUnreachableTarget vtable. No engine call, no form lookup, no allocation on the
        // unclaimed path. Lines are rate-limited per key (kRsLineMs) and capped per session.
        // ====================================================================
        std::atomic<bool> g_rsEnabled{ false };   // the leaf half armed
        std::atomic<bool> g_rsIniOn{ false };     // [Probe] bRangedSelect read as 1 (the heartbeat's gate)
        std::unordered_map<std::uintptr_t, std::uint8_t> g_rsLeafIdx;          // vtable -> kLeaves index (Install only)
        std::array<bool, apmf::cbt::kLeaves.size()>      g_rsComposite{};      // left out of the summary line
        std::uintptr_t g_rsEquipObjectVt = 0;    // Install only, then read-only
        std::uintptr_t g_rsEquipRangedVt = 0;
        std::uintptr_t g_rsUnreachableVt = 0;
        struct RsClassVt { const char* tag; std::uintptr_t vt; };
        std::array<RsClassVt, 4> g_rsClassVt{ { { "Melee", 0 }, { "Ranged", 0 }, { "Shield", 0 }, { "Torch", 0 } } };

        // Context window (CombatBehaviorThread) -- see the section comment for the evidence.
        constexpr std::size_t kThreadWindowPtr = 0x128;
        constexpr std::size_t kThreadWindowOff = 0x130;
        constexpr std::size_t kThreadState     = 0x148;   // 0 run / 1 failed / 2 interrupted
        constexpr std::size_t kEquipCtxItem    = 0x08;    // CombatInventoryItem* in the equip context

        constexpr std::uint64_t kRsLineMs         = 10000;   // per-key line cadence
        constexpr std::uint64_t kRsSummaryMs      = 15000;
        constexpr std::uint64_t kRsHeartbeatMs    = 30000;
        constexpr std::uint64_t kRsLineCap        = 6000;    // per session; the heartbeat keeps counting past it

        struct RsActor {
            std::array<std::uint32_t, apmf::cbt::kLeaves.size()> leafCount{};
            std::uint32_t owned        = 0;
            std::uint64_t unreachActMs = 0;
        };
        struct RsLine { std::uint64_t lastMs = 0; std::uint32_t suppressed = 0; };
        std::mutex                                  g_rsMx;       // leaf lock: no engine call, no log under it
        std::unordered_map<RE::FormID, RsActor>     g_rsActors;
        std::unordered_map<std::uint64_t, RsLine>   g_rsLines;
        std::atomic<std::uint64_t> g_rsActs{ 0 };            // leaf act()s by a ch.17 claimant
        std::atomic<std::uint64_t> g_rsEquipLeaf{ 0 };       // EquipObject / EquipRangedWeapon act()s by a claimant
        std::atomic<std::uint64_t> g_rsEquipWouldDeny{ 0 };  // ... whose item the sink would refuse
        std::atomic<std::uint64_t> g_rsUnreachSeen{ 0 };     // CheckUnreachableTarget act(), any actor (anchor)
        std::atomic<std::uint64_t> g_rsUnreachRuns{ 0 };     // ... by a claimant
        std::array<std::atomic<std::uint64_t>, 4> g_rsUnreachOut{};   // claimant pops by state 0/1/2/other
        std::atomic<std::uint64_t> g_rsLineCount{ 0 };
        std::uint64_t              g_rsLastSummaryMs   = 0;   // main thread only (the heartbeat)
        std::uint64_t              g_rsLastHeartbeatMs = 0;

        std::uint64_t RsKey(RE::FormID a_actor, std::uint32_t a_kind, std::uint32_t a_extra) {
            return (static_cast<std::uint64_t>(a_actor) << 32) ^ (static_cast<std::uint64_t>(a_kind) << 28) ^ a_extra;
        }
        // Rate limit one line key: due on its first sighting, then at most once per kRsLineMs;
        // `a_suppressed` is how many were skipped since the last printed one (never hidden).
        bool RsLineDue(std::uint64_t a_key, std::uint32_t& a_suppressed) {
            const auto       now = apmf::clock::MonotonicMs();
            std::scoped_lock lk(g_rsMx);
            auto&            l = g_rsLines[a_key];
            if (l.lastMs != 0 && now - l.lastMs < kRsLineMs) {
                ++l.suppressed;
                return false;
            }
            a_suppressed = l.suppressed;
            l            = { now, 0 };
            return true;
        }
        const char* RsClassOf(std::uintptr_t a_vt) {
            for (const auto& c : g_rsClassVt)
                if (c.vt && c.vt == a_vt) return c.tag;
            return "other";
        }
        const char* RsLeafName(std::size_t a_idx) {
            std::string_view n = apmf::cbt::kLeaves[a_idx].name;
            constexpr std::string_view kPrefix = "CombatBehavior";
            if (n.starts_with(kPrefix)) n.remove_prefix(kPrefix.size());
            return n.data();   // a suffix of a string literal: still NUL-terminated
        }

        // The EquipObject / EquipRangedWeapon leaf is about to equip the context's item.
        // REVIEW F1 (827f320): both equip leaves test the actor BEFORE they touch the context
        // window, and on that test they fail without reading it -- the probe must not read what
        // the engine skipped. Measured, both runtimes:
        //   AE 48124 0x877DDD `cmp dword [actor+0xC8],0x10000000; jae 0x877F57` (SetFailed+Ascend)
        //   AE 48126 0x878150 `cmp dword [actor+0xC8],0x10000000; jae 0x8781F5` (SetFailed+Ascend)
        //   SE 46955 0x7E0724 `test dword [actor+0xC0],0xF0000000; jne 0x7E085D`
        //   SE 46957 0x7E0AA0 `test dword [actor+0xC0],0xF0000000; jne 0x7E0B4A`
        // actor+0xC8 (AE) / +0xC0 (SE) = ActorState (Actor+0xC0 / +0xB8, CommonLib AsActorState)
        // + actorState1 (+0x08); bits 28-31 = meleeAttackState. So the leaf equips only while
        // GetAttackState() == kNone. The engine takes the actor from the controller at
        // [thread+0x158]+0x20 (a cached pointer or that controller's attackerHandle @0x28): the
        // probe resolves the same controller's handle and refuses to read on any doubt.
        bool RsEquipLeafWouldReadWindow(void* a_control) {
            auto* tc = reinterpret_cast<apmf::cbt::TreeControl*>(a_control);
            if (!tc || !tc->master_controller) return false;
            void* hop = *reinterpret_cast<void* const*>(reinterpret_cast<std::uintptr_t>(tc->master_controller) + 0x20);
            if (!hop) return false;
            auto actor = reinterpret_cast<apmf::cbt::ControllerMini*>(hop)->attackerHandle.get();
            if (!actor) return false;
            const auto* st = actor->AsActorState();
            return st && st->GetAttackState() == RE::ATTACK_STATE_ENUM::kNone;
        }
        static_assert(offsetof(RE::ActorState, actorState1) == 0x08,
                      "ActorState::actorState1 moved -- re-measure the equip leaves' attack-state test (F1)");

        void RangedProbeEquipLeaf(RE::FormID a_fid, std::size_t a_leafIdx, std::uint32_t a_kind, void* a_control) {
            if (!RsEquipLeafWouldReadWindow(a_control)) return;   // F1: the engine diverts before its read
            const auto thread = reinterpret_cast<std::uintptr_t>(a_control);
            auto* const winPtr = *reinterpret_cast<std::uintptr_t* const*>(thread + kThreadWindowPtr);
            if (!winPtr) return;   // the engine would fault here; the probe just stays silent
            const auto base = *winPtr;
            if (!base) return;
            // F1 bound: the window points at a data-stack header {base +0x00, capacity +0x08, top
            // +0x0C} (the push AE 33171 grows exactly that header; its out-pair is {header, oldTop},
            // which is what a context window stores). A live context lies below the top, so the
            // item slot must end at or below it.
            const auto off = *reinterpret_cast<const std::uint32_t*>(thread + kThreadWindowOff);
            const auto top = *reinterpret_cast<const std::uint32_t*>(reinterpret_cast<std::uintptr_t>(winPtr) + 0x0C);
            if (static_cast<std::uint64_t>(off) + kEquipCtxItem + sizeof(void*) > top) return;
            const auto ctx  = base + off;
            auto* item      = *reinterpret_cast<RE::CombatInventoryItem* const*>(ctx + kEquipCtxItem);
            if (!item) return;
            const auto itemVt = *reinterpret_cast<const std::uintptr_t*>(item);
            RE::TESForm* form = item->item;
            const auto   formId = form ? form->GetFormID() : 0;

            actiongate::RangedProbeView v{};
            if (!actiongate::RangedProbeClassify(a_fid, form, item->itemSlot.equipSlot, v)) return;
            g_rsEquipLeaf.fetch_add(1, std::memory_order_relaxed);
            if (v.wouldDeny) g_rsEquipWouldDeny.fetch_add(1, std::memory_order_relaxed);

            std::uint32_t suppressed = 0;
            if (!RsLineDue(RsKey(a_fid, a_kind, formId), suppressed)) return;
            if (!actiongate::RangedProbeLineBudget()) return;
            char owned[48], competes[48];
            spdlog::info("[ranged-probe] 0x{} EQUIP-LEAF leaf={} item=0x{} '{}' class={} owned={} competes={} "
                         "inSet={} sink={} (+{} since last)",
                         apmf::log::Hex(a_fid), RsLeafName(a_leafIdx), apmf::log::Hex(formId),
                         form && form->GetName() ? form->GetName() : "?", RsClassOf(itemVt),
                         apmf::equipsink::CategoryNames(v.owned, owned, sizeof(owned)),
                         apmf::equipsink::CategoryNames(v.competes, competes, sizeof(competes)), v.inSet ? 1 : 0,
                         v.verdict, suppressed);
        }

        // act() side: every leaf, for a ch.17 claimant. Before the leaf's own act() runs.
        void RangedProbeObserveAct(std::uintptr_t a_vt, void* a_control) {
            const auto lit = g_rsLeafIdx.find(a_vt);
            if (lit == g_rsLeafIdx.end()) return;
            const bool unreach = (a_vt == g_rsUnreachableVt);
            if (unreach) g_rsUnreachSeen.fetch_add(1, std::memory_order_relaxed);   // RULE C anchor, any actor
            if (apmf::ControlMap::Get().ControlledCount() == 0) return;
            const RE::FormID fid = ResolveDeliberatingActor(a_control);
            if (fid == 0) return;
            apmf::EquipSetView view{};
            if (!apmf::ControlMap::Get().TryGetEquipSet(fid, view)) return;   // not a ch.17 claimant

            g_rsActs.fetch_add(1, std::memory_order_relaxed);
            const std::size_t idx        = lit->second;
            const bool        handsOwned = (view.owned & (APMF_API::kEquipCat_Right | APMF_API::kEquipCat_Left)) != 0;
            {
                std::scoped_lock lk(g_rsMx);
                auto&            a = g_rsActors[fid];
                a.owned            = view.owned;
                if (handsOwned) ++a.leafCount[idx];
                if (unreach) a.unreachActMs = apmf::clock::MonotonicMs();
            }
            if (unreach) g_rsUnreachRuns.fetch_add(1, std::memory_order_relaxed);
            if (a_vt == g_rsEquipObjectVt) RangedProbeEquipLeaf(fid, idx, 1, a_control);
            else if (a_vt == g_rsEquipRangedVt) RangedProbeEquipLeaf(fid, idx, 2, a_control);
        }

        // pop() side: CheckUnreachableTarget only. The thread state is read BEFORE the node's
        // own pop() runs (the runner leaves it untouched between the leaf's last update and pop).
        void RangedProbeObserveUnreachablePop(void* a_control) {
            if (apmf::ControlMap::Get().ControlledCount() == 0) return;
            const RE::FormID fid = ResolveDeliberatingActor(a_control);
            if (fid == 0) return;
            apmf::EquipSetView view{};
            if (!apmf::ControlMap::Get().TryGetEquipSet(fid, view)) return;

            const auto state = *reinterpret_cast<const std::uint32_t*>(reinterpret_cast<std::uintptr_t>(a_control) +
                                                                        kThreadState);
            const std::size_t slot = state <= 2 ? state : 3;
            g_rsUnreachOut[slot].fetch_add(1, std::memory_order_relaxed);
            std::uint64_t ranMs = 0;
            {
                const auto       now = apmf::clock::MonotonicMs();
                std::scoped_lock lk(g_rsMx);
                auto&            a = g_rsActors[fid];
                if (a.unreachActMs) ranMs = now - a.unreachActMs;
                a.unreachActMs = 0;
            }
            static constexpr const char* kOutcome[4] = {
                "REACHABLE (its path reached the target: it wrote 0 and succeeded)",
                "FAILED (thread state 1: its blackboard gate was <= 0, the check did not run)",
                "INTERRUPTED (its parent moved on while it still ran: the target was never proven reachable)",
                "UNEXPECTED thread state (not 0/1/2 -- re-measure the runner)",
            };
            std::uint32_t suppressed = 0;
            if (!RsLineDue(RsKey(fid, 12, static_cast<std::uint32_t>(slot)), suppressed)) return;
            if (!actiongate::RangedProbeLineBudget()) return;
            char owned[48];
            spdlog::info("[ranged-probe] 0x{} UNREACHABLE-CHECK state={} {} ran={}ms owned={} (+{} since last)",
                         apmf::log::Hex(fid), state, kOutcome[slot], ranMs,
                         apmf::equipsink::CategoryNames(view.owned, owned, sizeof(owned)), suppressed);
        }

        void RangedProbeInstall();   // defined after Install(), same anonymous namespace

        void* ActThunkBody(void* a_this, void* a_control) {
            const auto vt  = *reinterpret_cast<std::uintptr_t*>(a_this);
            const auto oit = g_orig.find(vt);
            if (oit == g_orig.end()) return a_control;   // foreign vtable -- benign, touch nothing
            auto orig = reinterpret_cast<apmf::cbt::Act_t>(oit->second);

            // THE MOVEMENT HOLD: a Parallel entered again on the same thread rewrites its record (an earlier
            // record of this {thread, node} belongs to a thread that was destroyed without a pop). The hold
            // below adds it back when it holds again.
            if (vt == g_parallelVt && g_holdCount.load(std::memory_order_relaxed) != 0) HoldLookup(a_control, a_this, true);

            // castobs interrupt attribution (2026-10-06): the leaf a WATCHED actor's tree enters is noted by ActThunk
            // AFTER this body, with whether a deny held it (review F4 of 91c0e792). Observe only.

            // [Probe] bRangedSelect -- OBSERVE ONLY, before the leaf's own act() and before any
            // deny below (a denied leaf is still reported as chosen). Never alters the call.
            if (g_rsEnabled.load(std::memory_order_acquire)) RangedProbeObserveAct(vt, a_control);   // acquire: pairs with Install's release

            const auto cit    = g_category.find(vt);
            const auto leafCat = cit != g_category.end() ? cit->second : 0u;

            // PFP Phase 0 (marth 2026-09-06) -- OBSERVE ONLY, must run BEFORE the
            // leafCat==0 early-return below: every movement leaf IS category 0
            // (never classified for deny -- see the file header), so this is the
            // only point in the thunk that ever sees a movement leaf's act() call.
            // Never denies, never touches the return value. See the PFP section
            // above ActThunk for the full design.
            if (g_mvcbtEnabled.load(std::memory_order_relaxed)) PfpObserveMovementLeaf(vt, a_control);

            // THE COMBAT SUBSTRATE (S2a, channels/CombatSubstrate.cpp): while a substrate holds this actor,
            // every leaf but the three cast leaves, the spell-equip path (EquipSpell + the "Action"
            // AcquireResource<2>, read from `a_this`) and the structural nodes is force-failed with the SAME
            // ForceFail act()/pop() PAIR ch.7 uses. Before ch.23 and ch.7: the allow-list is whole. It reads
            // the substrate's lock-free slot table only; a holder whose real-combat stand-down fired reads as
            // "not a holder" and the tree runs as the engine built it.
            if (apmf::combatsubstrate::AnyLive()) {
                if (const auto lit = g_leafIdx.find(vt); lit != g_leafIdx.end()) {
                    const RE::FormID sf = ResolveDeliberatingActor(a_control);
                    if (sf == 0) ProbeUnresolvedAct(vt, lit->second, a_control);   // passive, first per window
                    const bool       mv = g_movementLeaf.contains(vt);
                    const auto verdict  = sf != 0 ? apmf::combatsubstrate::ForLeaf(sf, lit->second, mv, a_this)
                                                  : apmf::combatsubstrate::Leaf::kNotHolder;
                    // THE MOVEMENT HOLD (see "MOVEMENT HOLD" above): the Movement half's root runs, held, as an
                    // empty Parallel. ForLeaf answers kHold only for the "Movement Parallel" node of a held holder.
                    if (verdict == apmf::combatsubstrate::Leaf::kHold && vt == g_parallelVt && HoldAct(a_this, a_control, sf)) {
                        apmf::combatsubstrate::NoteHold(sf, apmf::combatsubstrate::HoldEvent::kHeld);
                        return a_control;   // do NOT call orig: its Enter would spawn the movement threads
                    }
                    if (verdict == apmf::combatsubstrate::Leaf::kDeny) {
                        if (const auto ff = g_forceFailAct.load(std::memory_order_relaxed)) {
                            t_pending = PendingPop{ a_this, a_control };
                            reinterpret_cast<apmf::cbt::Act_t>(ff)(a_this, a_control);
                            apmf::combatsubstrate::LeafDenied(sf, lit->second, mv);
                            return a_control;   // do NOT call orig -- this IS the deny
                        }
                    }
                }
            }

            // ch.23 PURSUIT LEASH (ABI v16): its own seat logic on its own intent. g_pursuitIdx
            // is filled only when the leash armed, and none of its leaves has a ch.7 category.
            if (const auto pit = g_pursuitIdx.find(vt); pit != g_pursuitIdx.end())
                return LeashAct(a_this, a_control, orig, pit->second);

            // ch.25 BYSTANDER HITS (kCastGuard_Bystanders): a guarded actor's weapon attack (bow, crossbow, melee
            // swing, attack from cover) is held while a bystander is in its line of fire or swing arc. BEFORE the
            // ch.7 category gate: AttackFromCover has no ch.7 category (leafCat 0) and must still be held. Same
            // deny mechanism as ch.7 (the ForceFail act()/pop() PAIR, armed in t_pending for PopThunk); g_weaponLeaf
            // holds PAIRED leaves only, so the node's own pop() is a thunk that sees the pending record.
            if (!g_weaponLeaf.empty()) {
                if (const auto wit = g_weaponLeaf.find(vt);
                    wit != g_weaponLeaf.end() && apmf::ControlMap::Get().ControlledCount() != 0) {
                    const RE::FormID wf = ResolveDeliberatingActor(a_control);
                    if (const auto ff = g_forceFailAct.load(std::memory_order_relaxed);
                        wf != 0 && ff && apmf::castguard::HoldWeaponAttack(wf, wit->second)) {
                        t_pending = PendingPop{ a_this, a_control };
                        reinterpret_cast<apmf::cbt::Act_t>(ff)(a_this, a_control);
                        return a_control;   // do NOT call orig -- this IS the hold
                    }
                }
            }

            // ch.8b CHARGE GUARD (bound-bow plan 2.3, marth 2026-12-15; the SCOPE amendment in the file header): while a
            // hand charges the driven form of a live, driving cast claim of a guarded shape (castseats::ChargeGuardHolds),
            // the actor's own MELEE attack leaves fail at entry: the melee kinds of g_weaponLeaf (Attack, AttackLow,
            // Bash, SpecialAttack, AttackFromCover) and BlockAttack, PAIRED leaves only, by the same ForceFail
            // act()/pop() pair (t_pending for PopThunk; BlockAttack's own pop() lowers a guard, so it is paired as STRICT
            // ORDER pairs it). AttackFromCover is held whole: its ranged half needs a bow or crossbow drawn, which fills
            // both hands, so it cannot run while a hand charges a spell. Never a cast leaf, so the claim's own cast is
            // never silenced. Ranked: the hold stands only while the cast claim outranks the Engine's tree. Idle cost:
            // one acquire load (armed) and the relaxed ControlledCount, then the g_weaponLeaf lookup ch.25 already pays.
            if (apmf::castseats::ChargeGuardArmed() && apmf::ControlMap::Get().ControlledCount() != 0) {
                const auto wit   = g_weaponLeaf.find(vt);
                const bool melee = (wit != g_weaponLeaf.end() && (wit->second & apmf::castguard::kWeaponMelee) != 0) ||
                                   (g_blockAttackVt != 0 && vt == g_blockAttackVt);
                const auto ff    = g_forceFailAct.load(std::memory_order_relaxed);
                if (melee && ff) {
                    RE::NiPointer<RE::Actor>         ga;
                    apmf::castseats::ChargeGuardHold cg{};
                    if (ResolveController(a_control, ga) && ga && apmf::castseats::ChargeGuardHolds(ga.get(), cg)) {
                        const RE::FormID gf   = ga->GetFormID();
                        const auto       li   = g_leafIdx.find(vt);
                        const char*      leaf = (li != g_leafIdx.end() && li->second < apmf::cbt::kLeaves.size())
                                                    ? apmf::cbt::kLeaves[li->second].name
                                                    : (vt == g_blockAttackVt ? "CombatBehaviorBlockAttack" : "?");
                        if (ClaimOutranksTree(cg.handle, gf, "ch.8b guard", 0x8Bu << 8)) {
                            apmf::castseats::ChargeGuardNote(gf, cg, leaf, /*held*/ true);
                            t_pending = PendingPop{ a_this, a_control };
                            reinterpret_cast<apmf::cbt::Act_t>(ff)(a_this, a_control);
                            return a_control;   // do NOT call orig -- this IS the guard's deny
                        }
                        apmf::castseats::ChargeGuardNote(gf, cg, leaf, /*held*/ false);
                    }
                }
            }

            // STRICT ORDER (core/MoveSuppress.cpp): no new melee attack while he travels or returns. The same pair; BlockAttack too.
            if (apmf::moveorder::AnyStrict()) {
                const auto wit = g_weaponLeaf.find(vt);
                const std::uint8_t kind = wit != g_weaponLeaf.end() ? wit->second : vt == g_blockAttackVt ? apmf::castguard::kWeaponMelee : 0;
                const auto ff = g_forceFailAct.load(std::memory_order_relaxed);
                if (kind != 0 && ff && apmf::moveorder::SuppressAttack(ResolveDeliberatingActor(a_control), kind)) {
                    t_pending = PendingPop{ a_this, a_control };
                    reinterpret_cast<apmf::cbt::Act_t>(ff)(a_this, a_control);
                    return a_control;   // do NOT call orig -- this IS the deny
                }
            }

            // ch.31 BLOCK HOLD (ABI v43, core/CombatMoveBlock.cpp): while Harbinger holds this actor's guard, his own
            // offense (every Offense leaf, casts included: any of them would drop the guard) and the engine's own
            // guard leaves (Block, BlockAttack: their pop() lowers it) fail at entry, by the SAME ForceFail
            // act()/pop() pair ch.7 uses. The client's rank against Engine was decided when the hold began
            // (RunBlock), so nothing is ranked per leaf. One relaxed load while no guard is held.
            if (apmf::combatmove::AnyBlockHeld()) {
                const bool guardLeaf = vt == g_blockVt || vt == g_blockAttackVt;
                if (guardLeaf || (leafCat & APMF_API::kCombatActionCat_Offense) != 0) {
                    const RE::FormID bf = ResolveDeliberatingActor(a_control);
                    if (const auto ff = g_forceFailAct.load(std::memory_order_relaxed);
                        bf != 0 && ff && apmf::combatmove::BlockHeld(bf)) {
                        apmf::combatmove::NoteHoldDeny(guardLeaf);
                        t_pending = PendingPop{ a_this, a_control };
                        reinterpret_cast<apmf::cbt::Act_t>(ff)(a_this, a_control);
                        return a_control;   // do NOT call orig -- this IS the hold's deny
                    }
                }
            }

            if (leafCat == 0) return orig(a_this, a_control);   // never a denyable leaf -- skip everything below

            if (apmf::ControlMap::Get().ControlledCount() == 0)
                return orig(a_this, a_control);   // near-zero cost: nothing claimed anywhere

            // Resolve the deliberating actor -- BOTH +0x158 hypotheses, exactly the
            // guard T1Probe field-proved (2026-09-03, 1.6.1170: hypothesis B, the
            // +0x20 hop, is the one that actually resolves on this runtime, but the
            // fallback to hypothesis A is kept -- never narrow to one alone, per the
            // probe's own fixed bug history, Docs/PROBE-ALLOWANCE.md). Shared with
            // the PFP probe path via ResolveDeliberatingActor() above.
            const RE::FormID actorFid = ResolveDeliberatingActor(a_control);
            if (actorFid == 0) return orig(a_this, a_control);   // unresolvable -- degrade to passthrough (#17)

            // ONE deny source (see the file header's RETIRED/SCOPE sections): a real
            // ch.7 kIntent_CombatAction claim's own ival bitmask. kIntent_Cast and the
            // retired ch.8 +ACT bit no longer contribute an implicit Cast deny -- a cast
            // claim is now DELIVERED BY the AI's own magic branch (core/CastSeats.cpp),
            // so denying that branch would silence the very cast being claimed. One
            // lock-free RCU snapshot read.
            std::uint32_t denyMask = 0;
            APMF_API::APMF_Param caClaim{};
            float                caBasis = 0.0f;
            APMF_API::Handle     caH     = APMF_API::kInvalidHandle;
            if (apmf::ControlMap::Get().TryGetOwningClaimBasis(actorFid, APMF_API::kIntent_CombatAction, caClaim,
                                                                caBasis, &caH))
                denyMask |= static_cast<std::uint32_t>(caClaim.ival);

            if (denyMask == 0)
                return orig(a_this, a_control);   // no claim on this actor -- nothing to own
            if ((denyMask & leafCat) == 0)
                return orig(a_this, a_control);   // claims don't name this leaf's category -- allow

            // ch.7 HOSTILE OFFENSE (ABI v40): a cast leaf reached by the Offense bit ALONE (the mask does not
            // name Cast) is denied only when the spell it is about to cast is hostile or undeclared. A
            // declared non-hostile cast (heal, buff, ward) is not Offense: it runs. The spell is read from the
            // leaf's own context, before the leaf's act (core/CastLeafNature.cpp); a leaf with no proven read
            // is not in g_castLeafKind and stays denied.
            if ((leafCat & APMF_API::kCombatActionCat_Cast) != 0 && (denyMask & APMF_API::kCombatActionCat_Cast) == 0) {
                if (const auto kit = g_castLeafKind.find(vt);
                    kit != g_castLeafKind.end() &&
                    apmf::castleafnature::PassesOffenseDeny(kit->second, a_control, actorFid, caH))
                    return orig(a_this, a_control);
            }

            const auto denyAct = g_forceFailAct.load(std::memory_order_relaxed);
            if (!denyAct) return orig(a_this, a_control);   // deny mechanism unresolved -- degrade, never crash

            // Harbinger 1b: the deny stands only when the claim outranks the Engine's tree.
            if (!ClaimOutranksTree(caH, actorFid, "ch.7", 7u << 8)) return orig(a_this, a_control);

            // Arm the paired pop FIRST (the runner will call this node's pop() for
            // this control right after we return -- PopThunk must already know), then
            // invoke ForceFail's own ORIGINAL act() -- "this" is the denied node's own
            // object (safe: ForceFail's act() body needs only `control`, never `this`:
            // push 4 bytes, SetFailed, Ascend -- see BehaviorTreeCatalog.h). Never a
            // hand-reconstructed SetFailed (T1Probe.cpp's file header, the field crash).
            t_pending = PendingPop{ a_this, a_control };
            reinterpret_cast<apmf::cbt::Act_t>(denyAct)(a_this, a_control);
            return a_control;   // do NOT call orig -- this IS the deny
        }

        // The act() thunk installed on the 70 leaves (and the substrate's parameterised nodes): ch.7's
        // body above, bracketed by the PASSIVE [Probe] bAttackSelect observer (core/AttackSelectProbe.h,
        // ClickUp 86e3bw775) for its watched attack-selection leaves. The observer reads before and after
        // and never touches the call; with the probe off this is one acquire load.
        void* ActThunkProbed(void* a_this, void* a_control) {
            if (apmf::atkprobe::Armed()) [[unlikely]] {
                const int leaf = apmf::atkprobe::LeafIndex(*reinterpret_cast<std::uintptr_t*>(a_this));
                if (leaf >= 0) {
                    apmf::atkprobe::ActPre pre{};
                    apmf::atkprobe::BeforeAct(leaf, a_control, pre);
                    void* const ret = ActThunkBody(a_this, a_control);
                    // A ForceFail deny (a ch.7 claim, a substrate holder or a ch.25 bystander hold) leaves its
                    // paired pop pending for exactly this {node, control}; nothing else sets it, and the runner
                    // has not popped yet.
                    const bool denied = t_pending.node == a_this && t_pending.control == a_control;
                    apmf::atkprobe::AfterAct(pre, a_this, a_control, denied);
                    return ret;
                }
            }
            return ActThunkBody(a_this, a_control);
        }

        // [Probe] bMoveProbe P1 / P3 -- OBSERVE ONLY (core/MoveProbe.h): after the act, when a force-fail is known (the
        // pending pop above). Who and which are read before it. One relaxed load while nothing is watched.
        // castobs interrupt attribution (2026-10-06), OBSERVE ONLY, moved here by review F4 of 91c0e792: the leaf a
        // WATCHED actor's tree enters, noted after the act with the same `denied` read as moveprobe::NoteAct (a ForceFail
        // deny left its paired pop pending), so a leaf a deny held (the ch.8b charge guard's Attack) is never attributed
        // as run. The entry time is read before the act. One relaxed load each while nothing is watched.
        void* ActThunk(void* a_this, void* a_control) {
            // ch.24's return-leaf tail (core/MoveOrder.cpp NoteReturnAct): a new run of the leaf ends it. One relaxed load while none is
            // open.
            if (apmf::combatapproach::AnyTail()) [[unlikely]] apmf::moveorder::NoteReturnAct(a_this, a_control);
            const bool moveWatch = apmf::moveprobe::Watching();
            const bool castWatch = apmf::castobserve::AnyWatched();
            const bool shotWatch = apmf::rangedprobe::On();   // [Probe] bRangedShot, OBSERVE ONLY
            if (!moveWatch && !castWatch && !shotWatch) [[likely]] return ActThunkProbed(a_this, a_control);
            const auto          vt   = *reinterpret_cast<std::uintptr_t*>(a_this);
            const auto          fid  = g_orig.contains(vt) ? ResolveDeliberatingActor(a_control) : 0;
            const std::uint64_t atMs = castWatch ? apmf::clock::MonotonicMs() : 0;
            void* const         ret  = ActThunkProbed(a_this, a_control);
            const bool          denied = t_pending.node == a_this && t_pending.control == a_control;
            if (moveWatch) apmf::moveprobe::NoteAct(vt, fid, denied);
            if (shotWatch) apmf::rangedprobe::NoteAct(vt, fid, a_control, denied);
            if (castWatch && fid != 0) apmf::castobserve::NoteLeafAct(fid, vt, denied, atMs);
            return ret;
        }

        void PopThunk(void* a_this, void* a_control) {
            // The paired half of a deny: this pop() belongs to the act() we just
            // ForceFail'd on this thread -> run ForceFail's ORIGINAL pop() (top -= 4)
            // instead of the node's own, so the data stack sees exactly ForceFail's
            // push/pop pair and the node's own state-teardown never runs over state
            // its act() never built.
            if (t_pending.node == a_this && t_pending.control == a_control) {
                t_pending = PendingPop{};
                if (const auto ffPop = g_forceFailPop.load(std::memory_order_relaxed)) {
                    if (apmf::moveprobe::Watching())   // OBSERVE ONLY
                        apmf::moveprobe::NotePop(*reinterpret_cast<std::uintptr_t*>(a_this), ResolveDeliberatingActor(a_control));
                    if (apmf::rangedprobe::On())
                        apmf::rangedprobe::NotePop(*reinterpret_cast<std::uintptr_t*>(a_this), ResolveDeliberatingActor(a_control), a_control);
                    reinterpret_cast<Pop_t>(ffPop)(a_this, a_control);
                    return;
                }
                // Unreachable by construction (a deny never fires unless BOTH halves
                // resolved at install) -- fall through to the node's own pop() rather
                // than skip a pop entirely.
            } else if (t_pending.node) {
                // A different node popped while a deny's pop was pending: impossible per
                // the runner's step protocol. Drop the stale record (a stale substitution
                // on a later legitimate pop would itself unbalance the stack) and count.
                t_pending = PendingPop{};
                g_popAnomalies.fetch_add(1, std::memory_order_relaxed);
                if (!g_popAnomalyLogged.exchange(true))
                    spdlog::warn("[ch.7] paired-pop protocol ANOMALY: a pop() arrived for a node other than the "
                                 "one just denied on this thread -- stale pending dropped. Counted; if this "
                                 "recurs the runner's act->pop pairing assumption needs re-verification "
                                 "(core/BehaviorTreeCatalog.h 'The node protocol').");
            }

            const auto vt  = *reinterpret_cast<std::uintptr_t*>(a_this);
            const auto oit = g_origPop.find(vt);
            if (oit == g_origPop.end()) return;   // foreign vtable -- no original to recover; touch nothing
            // THE MOVEMENT HOLD: a held node's record ends with its own pop. The pop itself is the Parallel's own
            // (below): the hold's act pushed exactly the Parallel's data (an empty Parallel), so it pops exactly that.
            if (vt == g_parallelVt && g_holdCount.load(std::memory_order_relaxed) != 0) HoldLookup(a_control, a_this, true);
            // [Probe] bRangedSelect -- OBSERVE ONLY: the CheckUnreachableTarget outcome, read from the
            // thread state before the node's own pop() (never on the denied-pair path above).
            if (g_rsEnabled.load(std::memory_order_acquire) && g_rsUnreachableVt != 0 && vt == g_rsUnreachableVt)
                RangedProbeObserveUnreachablePop(a_control);
            if (apmf::moveprobe::Watching()) apmf::moveprobe::NotePop(vt, ResolveDeliberatingActor(a_control));   // P1 / P3, OBSERVE ONLY
            if (apmf::rangedprobe::On()) apmf::rangedprobe::NotePop(vt, ResolveDeliberatingActor(a_control), a_control);   // OBSERVE ONLY
            reinterpret_cast<Pop_t>(oit->second)(a_this, a_control);
        }

        void* LeashAct(void* a_this, void* a_control, apmf::cbt::Act_t a_orig, std::size_t a_idx) {
            // RULE C anchor (principle 5): every leash-leaf act(), any actor. One relaxed increment.
            g_pSeen[a_idx].fetch_add(1, std::memory_order_relaxed);
            if (g_leashCount.load(std::memory_order_relaxed) == 0 || apmf::ControlMap::Get().ControlledCount() == 0)
                return a_orig(a_this, a_control);
            const RE::FormID actorFid = ResolveDeliberatingActor(a_control);
            if (actorFid == 0) return a_orig(a_this, a_control);   // unresolvable -- passthrough (#17)
            APMF_API::APMF_Param claim{};
            float                basis = 0.0f;
            APMF_API::Handle     h     = APMF_API::kInvalidHandle;
            if (!apmf::ControlMap::Get().TryGetOwningClaimBasis(actorFid, APMF_API::kIntent_PursuitLeash, claim, basis,
                                                                 &h))
                return a_orig(a_this, a_control);                  // not leashed -- the leaf runs natively
            float dS = 0.0f, dG = 0.0f, r = 0.0f;
            const bool search = g_leashLeaves[a_idx].goal == Goal::kSearchCentre;
            if (!PursuitDenies(a_control, actorFid, claim, h, g_leashLeaves[a_idx].goal, dS, dG, r)) {
                if (search) StampSearch(actorFid, false);   // ch.23 leash return: the actor is searching
                return a_orig(a_this, a_control);
            }
            const auto denyAct = g_forceFailAct.load(std::memory_order_relaxed);
            if (!denyAct) return a_orig(a_this, a_control);        // unreachable: the leash never arms without it
            // Harbinger 1b: the leash stands only when the claim outranks the Engine's tree.
            if (!ClaimOutranksTree(h, actorFid, "ch.23", 23u << 8)) return a_orig(a_this, a_control);
            if (search) StampSearch(actorFid, true);        // ch.23 leash return: a search was leash-denied
            g_pDenyAct[a_idx].fetch_add(1, std::memory_order_relaxed);
            LogPursuitDeny(actorFid, false, a_idx, dS, dG, r);
            // The ForceFail PAIR, exactly as ch.7's ActThunk does it (see there).
            t_pending = PendingPop{ a_this, a_control };
            reinterpret_cast<apmf::cbt::Act_t>(denyAct)(a_this, a_control);
            return a_control;
        }

        // ch.23, the update() half (slot 0x04, the 14 leash leaves only). A leash leaf
        // that is ALREADY RUNNING when the leash starts to hold -- it began inside the
        // radius and has since carried the actor out -- is ended through the engine's own
        // leaf-failure exit: SetFailed(thread, 1) + Ascend(thread), exactly what the leaf's
        // own update does when its path fails (core/BehaviorTreeCatalog.h). The runner then
        // calls that node's OWN pop(), which removes what its own act() pushed: no data-stack
        // imbalance is possible, because nothing here pushes or pops. Before ending it, the
        // runner state is checked to be exactly "this node is cur_node, phase 1 (update)";
        // anything else passes through to the original and is counted (never trusted).
        void UpdateThunk(void* a_this, void* a_control) {
            const auto vt  = *reinterpret_cast<std::uintptr_t*>(a_this);
            const auto oit = g_origUpdate.find(vt);
            if (oit == g_origUpdate.end()) return;   // foreign vtable -- no original to recover; touch nothing
            const auto orig = reinterpret_cast<apmf::cbt::Update_t>(oit->second);

            // Cheap exits first: this runs every frame for every actor on one of these leaves.
            if (!g_pursuitArmed.load(std::memory_order_relaxed) || g_leashCount.load(std::memory_order_relaxed) == 0 ||
                apmf::ControlMap::Get().ControlledCount() == 0)
                return orig(a_this, a_control);
            const auto pit = g_pursuitIdx.find(vt);
            if (pit == g_pursuitIdx.end()) return orig(a_this, a_control);
            const std::size_t idx = pit->second;

            RE::NiPointer<RE::Actor> self;
            if (!ResolveController(a_control, self) || !self) return orig(a_this, a_control);
            const RE::FormID     fid = self->GetFormID();
            APMF_API::APMF_Param claim{};
            float                basis = 0.0f;
            APMF_API::Handle     h     = APMF_API::kInvalidHandle;
            if (!apmf::ControlMap::Get().TryGetOwningClaimBasis(fid, APMF_API::kIntent_PursuitLeash, claim, basis, &h))
                return orig(a_this, a_control);   // this actor is not leashed -- the leaf runs natively

            float dS = 0.0f, dG = 0.0f, r = 0.0f;
            if (!PursuitDenies(a_control, fid, claim, h, g_leashLeaves[idx].goal, dS, dG, r))
                return orig(a_this, a_control);

            const auto thread = reinterpret_cast<std::uintptr_t>(a_control);
            if (*reinterpret_cast<void* const*>(thread + apmf::cbt::kThreadCurNode) != a_this ||
                *reinterpret_cast<const std::uint32_t*>(thread + apmf::cbt::kThreadPhase) != 1) {
                g_pUpdAnomaly.fetch_add(1, std::memory_order_relaxed);
                if (!g_pUpdAnomalyLogged.exchange(true))
                    spdlog::warn("[ch.23] leash update() ANOMALY: the node is not the thread's cur_node in phase 1 "
                                 "-- the leaf was NOT ended, it ran natively. Counted in the heartbeat; if this "
                                 "recurs the runner protocol in core/BehaviorTreeCatalog.h needs re-measuring.");
                return orig(a_this, a_control);
            }
            // Harbinger 1b: the leash end stands only when the claim outranks the Engine's tree.
            if (!ClaimOutranksTree(h, fid, "ch.23", 23u << 8)) return orig(a_this, a_control);

            reinterpret_cast<apmf::cbt::SetFailed_t>(g_setFailed.load(std::memory_order_relaxed))(a_control, true);
            reinterpret_cast<apmf::cbt::Ascend_t>(g_ascend.load(std::memory_order_relaxed))(a_control);
            g_pEndUpd[idx].fetch_add(1, std::memory_order_relaxed);
            if (g_leashLeaves[idx].goal == Goal::kSearchCentre) StampSearch(fid, true);   // ch.23 leash return
            LogPursuitDeny(fid, true, idx, dS, dG, r);
        }

        // A vtable is deniable only when BOTH halves of the pair were installed on
        // it (act at 0x02 AND pop at 0x03) -- a half-hooked node must never be
        // classified, or a deny would run ForceFail's act() against the node's own pop().
        bool Paired(std::uintptr_t vt) { return g_orig.contains(vt) && g_origPop.contains(vt); }

    }

    void Install() {
        if (REL::Module::IsVR()) {
            spdlog::warn("[ch.7] VR runtime -- the 70 leaf vtable indices are SE/AE-only verified; "
                         "combat-action allowance NOT installed.");
            return;
        }
        if (!allowance::RuntimeSupported()) {   // G1: exact build, never the 1.6 path by bucket
            spdlog::error("[ch.7] runtime {} is not exactly 1.6.1170, 1.6.1179, 1.5.97 or 1.7.104 -- the 70 leaf vtables and the "
                          "act()/pop() slots are verified on those four only; combat-action allowance NOT "
                          "installed (REFUSED).",
                          REL::Module::get().version().string("."));
            return;
        }
        if (g_installed.exchange(true)) return;

        std::array<REL::VariantID, 70> vtables{};
        for (std::size_t i = 0; i < apmf::cbt::kLeaves.size(); ++i) vtables[i] = apmf::cbt::kLeaves[i].vtbl;

        REL::Relocation<void*> expectedTD{ apmf::cbt::RTTI_CombatBehaviorTreeNode };
        const int n    = allowance::InstallOnVtables(vtables, 0x02, &ActThunk, expectedTD.get(), "ch.7", g_orig);
        const int nPop = allowance::InstallOnVtables(vtables, 0x03, &PopThunk, expectedTD.get(), "ch.7-pop", g_origPop);

        // ch.7 HOSTILE OFFENSE (ABI v40): prove the cast leaves' spell read on this runtime before classifying.
        apmf::castleafnature::Install();

        int classified = 0;
        for (const char* wanted : kOffenseLeafNames) {
            bool found = false;
            for (std::size_t i = 0; i < apmf::cbt::kLeaves.size(); ++i) {
                if (std::string_view(apmf::cbt::kLeaves[i].name) != wanted) continue;
                found = true;
                REL::Relocation<std::uintptr_t> vt{ apmf::cbt::kLeaves[i].vtbl };
                if (Paired(vt.address())) {
                    g_category[vt.address()] |= APMF_API::kCombatActionCat_Offense;
                    ++classified;
                }
                break;
            }
            if (!found)
                spdlog::info("[ch.7] '{}' has no leaf on this build's 70-leaf catalog -- not classified "
                             "(see ActionGate.cpp's file header).", wanted);
        }

        // ch.25 kCastGuard_Bystanders: the weapon attack leaves the bystander hold covers (bow / crossbow =
        // RangedAttack, melee = Attack, AttackLow, Bash, SpecialAttack, AttackFromCover = either (melee only while
        // its target is within castguard::kMeleeMaxReach): the cover
        // branch's leaf, held on the line OR the arc). Classified only if paired, like the ch.7 categories.
        // AttackFromCover gets NO ch.7 category: the hold runs before ActThunkBody's leafCat gate.
        using apmf::castguard::kWeaponMelee;
        using apmf::castguard::kWeaponRanged;
        for (const auto& [wanted, kind] : std::array<std::pair<const char*, std::uint8_t>, 6>{ {
                 { "CombatBehaviorAttack", kWeaponMelee }, { "CombatBehaviorAttackLow", kWeaponMelee },
                 { "CombatBehaviorBash", kWeaponMelee }, { "CombatBehaviorSpecialAttack", kWeaponMelee },
                 { "CombatBehaviorRangedAttack", kWeaponRanged },
                 { "CombatBehaviorAttackFromCover", static_cast<std::uint8_t>(kWeaponMelee | kWeaponRanged) } } }) {
            for (std::size_t i = 0; i < apmf::cbt::kLeaves.size(); ++i) {
                if (std::string_view(apmf::cbt::kLeaves[i].name) != wanted) continue;
                REL::Relocation<std::uintptr_t> vt{ apmf::cbt::kLeaves[i].vtbl };
                if (Paired(vt.address())) g_weaponLeaf[vt.address()] = kind;
                break;
            }
        }
        spdlog::info("[ch.25] {} of 6 weapon attack leaf(s) carry the bystander hold (kCastGuard_Bystanders).",
                     g_weaponLeaf.size());

        // ch.31 BLOCK HOLD (ABI v43): the two guard leaves, PAIRED only (their pop() must be our thunk).
        for (const auto& [wanted, slot] : std::array<std::pair<const char*, std::uintptr_t*>, 2>{ {
                 { "CombatBehaviorBlock", &g_blockVt }, { "CombatBehaviorBlockAttack", &g_blockAttackVt } } }) {
            for (std::size_t i = 0; i < apmf::cbt::kLeaves.size(); ++i) {
                if (std::string_view(apmf::cbt::kLeaves[i].name) != wanted) continue;
                REL::Relocation<std::uintptr_t> vt{ apmf::cbt::kLeaves[i].vtbl };
                if (Paired(vt.address())) *slot = vt.address();
                break;
            }
        }

        // ch.8b: OR the Cast bit onto the four cast leaves (already Offense-classified
        // above). A kIntent_Cast claim then denies exactly these, no attack/ranged.
        int castClassified = 0;
        for (const char* wanted : kCastLeafNames) {
            for (std::size_t i = 0; i < apmf::cbt::kLeaves.size(); ++i) {
                if (std::string_view(apmf::cbt::kLeaves[i].name) != wanted) continue;
                REL::Relocation<std::uintptr_t> vt{ apmf::cbt::kLeaves[i].vtbl };
                if (Paired(vt.address())) {
                    g_category[vt.address()] |= APMF_API::kCombatActionCat_Cast;
                    ++castClassified;
                    if (const auto kind = apmf::castleafnature::ProvenKind(wanted);
                        kind != apmf::castleafnature::LeafKind::kNone)
                        g_castLeafKind[vt.address()] = kind;
                }
                break;
            }
        }
        spdlog::info("[ch.7] {} cast leaf(s) also classified 'cast' -- a kIntent_CombatAction claim naming "
                     "kCombatActionCat_Cast denies exactly these (CastImmediateSpell/CastConcentrationSpell/"
                     "PrepareDualCast/CastShout), leaving attack/ranged/movement leaves firing. A kIntent_Cast "
                     "(ch.8b) claim NO LONGER denies them -- it is now delivered BY the AI's own cast branch "
                     "through the engine seats (core/CastSeats.cpp). ABI v40: on {} of them the Offense bit applies only to a "
                     "HOSTILE or undeclared spell (the hostile-offense line above names each).",
                     castClassified, g_castLeafKind.size());

        // NOT INSTALLED (feat/ai-cast-seats-impl): the magic CONTEXT-CREATION node
        // (apmf::cbt::kCastContextNodes). See this file's RETIRED header block --
        // denying the AI's magic context build would now suppress the very cast a
        // kIntent_Cast claim asks for, and that node's deny is the seat whose
        // act()-only form caused a months-live data-stack CTD. That node is no
        // longer catalogued (core/BehaviorTreeCatalog.h lists NodeObject* only); it is never hooked.

        // Resolve ForceFail's ORIGINAL act() AND pop() -- the deny mechanism is the
        // PAIR. Either half missing => refuse the deny entirely (an unpaired ForceFail
        // is the data-stack corruption this pass fixed; never ship half of it).
        const int ffIdx = apmf::cbt::ForceFailIndex();
        if (ffIdx >= 0) {
            REL::Relocation<std::uintptr_t> vt{ apmf::cbt::kLeaves[static_cast<std::size_t>(ffIdx)].vtbl };
            if (auto oit = g_orig.find(vt.address()); oit != g_orig.end())
                g_forceFailAct.store(oit->second, std::memory_order_relaxed);
            if (auto pit = g_origPop.find(vt.address()); pit != g_origPop.end())
                g_forceFailPop.store(pit->second, std::memory_order_relaxed);
        }
        if (!g_forceFailAct.load(std::memory_order_relaxed) || !g_forceFailPop.load(std::memory_order_relaxed)) {
            g_forceFailAct.store(0, std::memory_order_relaxed);
            g_forceFailPop.store(0, std::memory_order_relaxed);
            spdlog::warn("[ch.7] ForceFail::act()/pop() PAIR not fully resolved -- combat-action DENY unavailable "
                         "this session (leaves still fire natively; claims are arbitration-only until this "
                         "resolves on a future load). A half-resolved pair is refused on purpose.");
        }

        spdlog::info("[ch.7] combat-action allowance hooked on {} of 70 leaf vtables as an act/pop PAIR "
                     "(act {} / pop {}); {} leaf(s) classified 'offense'. A kIntent_CombatAction claim with "
                     "kCombatActionCat_Offense set in APMF_Param::ival denies exactly those leaves for its winning "
                     "actor; every other leaf is never looked up and never denied.", n, n, nPop, classified);

        // ch.31 BLOCK HOLD (ABI v43): armed only whole. The ForceFail pair, BOTH guard leaves paired, and at least
        // the melee Offense leaves classified (a hold that could not stop his own swing is not the facet).
        // core/CombatMove.cpp reads this at its Install and refuses kCombatMove_Block while it is false.
        g_blockHoldArmed.store(g_forceFailAct.load(std::memory_order_relaxed) != 0 && g_blockVt != 0 && g_blockAttackVt != 0 &&
                                   classified >= 3,
                               std::memory_order_release);
        spdlog::info("[ch.31] block hold deny {}: guard leaves Block {} / BlockAttack {}, {} Offense leaf(s), ForceFail pair {}.",
                     g_blockHoldArmed.load() ? "ARMED" : "NOT armed (kCombatMove_Block will be refused)",
                     g_blockVt ? "paired" : "MISSING", g_blockAttackVt ? "paired" : "MISSING", classified,
                     g_forceFailAct.load(std::memory_order_relaxed) ? "resolved" : "MISSING");

        // ================================================================
        // ch.23 PURSUIT LEASH (ABI v16). Arms ONLY when every half is there: the INI switch,
        // the ForceFail pair (the act() half), the verified SetFailed + Ascend rows (the
        // update() half's engine calls), and act + pop + update installed on ALL 14 leash
        // vtables (the ten pursuit leaves already carry ch.7's act/pop; the four search leaves
        // get theirs here, same thunks, same maps). Anything less is refused whole and logged:
        // a leash that denies a leaf's start but lets a running chase continue is exactly the
        // partial deny #18 forbids.
        // ================================================================
        {
            const char* why = nullptr;
            if (GetPrivateProfileIntA("PursuitLeash", "bPursuitLeash", 1, "Data/SKSE/Plugins/APMF.ini") == 0) {
                why = "[PursuitLeash] bPursuitLeash=0 in APMF.ini";
            } else if (!g_forceFailAct.load(std::memory_order_relaxed) ||
                       !g_forceFailPop.load(std::memory_order_relaxed)) {
                why = "the ForceFail act()/pop() pair did not resolve (the act() half of the leash)";
            } else {
                REL::Relocation<apmf::cbt::SetFailed_t> setFailed{ RELOCATION_ID(46240, 47496) };
                REL::Relocation<apmf::cbt::Ascend_t>    ascend{ RELOCATION_ID(46229, 47484) };
                const bool sfOk = allowance::SeatVerified(setFailed.address(), "ActionGate.Pursuit.SetFailed");
                const bool asOk = allowance::SeatVerified(ascend.address(), "ActionGate.Pursuit.Ascend");
                if (!sfOk || !asOk) {
                    why = "the address self-check refused SetFailed / Ascend (the update() half of the leash)";
                } else {
                    bool allNamed = true;
                    for (std::size_t p = 0; p < kPursuitLeafNames.size(); ++p) {
                        bool found = false;
                        for (const auto& leaf : apmf::cbt::kLeaves) {
                            if (std::string_view(leaf.name) != kPursuitLeafNames[p]) continue;
                            g_leashLeaves[p] = LeashLeaf{ leaf.name, leaf.vtbl, Goal::kTarget };
                            found            = true;
                            break;
                        }
                        if (!found) {
                            allNamed = false;
                            spdlog::warn("[ch.23] pursuit leaf '{}' has no entry in the 70-leaf catalog.",
                                         kPursuitLeafNames[p]);
                        }
                    }
                    for (std::size_t k = 0; k < apmf::cbt::kSearchLeaves.size(); ++k) {
                        const auto& leaf = apmf::cbt::kSearchLeaves[k];
                        g_leashLeaves[kPursuitLeafNames.size() + k] = LeashLeaf{ leaf.name, leaf.vtbl, Goal::kSearchCentre };
                    }
                    if (!allNamed) {
                        why = "a pursuit leaf is missing from the leaf catalog";
                    } else {
                        std::array<REL::VariantID, kPursuitN>                  pvt{};
                        std::array<REL::VariantID, apmf::cbt::kSearchLeaves.size()> svt{};
                        for (std::size_t p = 0; p < kPursuitN; ++p) pvt[p] = g_leashLeaves[p].vtbl;
                        for (std::size_t k = 0; k < svt.size(); ++k) svt[k] = apmf::cbt::kSearchLeaves[k].vtbl;
                        const int nSAct = allowance::InstallOnVtables(svt, 0x02, &ActThunk, expectedTD.get(),
                                                                      "ch.23-search", g_orig);
                        const int nSPop = allowance::InstallOnVtables(svt, 0x03, &PopThunk, expectedTD.get(),
                                                                      "ch.23-search-pop", g_origPop);
                        const int nUpd  = allowance::InstallOnVtables(pvt, 0x04, &UpdateThunk, expectedTD.get(),
                                                                      "ch.23-update", g_origUpdate);
                        std::size_t armed = 0;
                        for (std::size_t p = 0; p < kPursuitN; ++p) {
                            REL::Relocation<std::uintptr_t> vt{ pvt[p] };
                            if (Paired(vt.address()) && g_origUpdate.contains(vt.address()) &&
                                !g_category.contains(vt.address()))   // never a ch.7-classified leaf
                                ++armed;
                        }
                        if (armed != kPursuitN) {
                            why = "act + pop + update did not all install on every leash leaf";
                            spdlog::warn("[ch.23] leash: {} of {} leaves have act+pop+update (search act {} / pop {}, "
                                         "update {}) -- refusing the WHOLE leash.", armed, kPursuitN, nSAct, nSPop, nUpd);
                        } else {
                            for (std::size_t p = 0; p < kPursuitN; ++p) {
                                REL::Relocation<std::uintptr_t> vt{ pvt[p] };
                                g_pursuitIdx[vt.address()] = p;
                            }
                            g_setFailed.store(setFailed.address(), std::memory_order_relaxed);
                            g_ascend.store(ascend.address(), std::memory_order_relaxed);
                        }
                    }
                }
            }
            if (why) {
                g_pursuitNotArmedWhy.store(why, std::memory_order_release);
                spdlog::warn("[ch.23] PURSUIT LEASH NOT armed: {}. Every kIntent_PursuitLeash request is refused at "
                             "the call; ch.7 is unaffected.", why);
            } else {
                g_pursuitNotArmedWhy.store(nullptr, std::memory_order_release);
                g_pursuitArmed.store(true, std::memory_order_release);
                spdlog::info("[ch.23] PURSUIT LEASH armed on {} leaves (act+pop deny pair, update() ended through "
                             "SetFailed+Ascend). Goal = the combat target: Advance, Chase, FindAttackLocation, Flank, "
                             "FlankDistant, MaintainOptimalRange, PursueTarget, Reposition, Stalk, Surround. Goal = the "
                             "group's search centre: Search, SearchCenter, SearchLocation, SearchWander. A "
                             "kIntent_PursuitLeash claim (anchor = param.target, radius = param.fval) denies them only "
                             "while the move would take the actor farther from the anchor.",
                             kPursuitN);
            }
        }

        // ================================================================
        // PFP PHASE 0 -- movement-leaf classification (OBSERVE ONLY; see the
        // PFP section above kMovementLeafConfirmed/kMovementLeafHypothesis for
        // the design). Deliberately does NOT check Paired(vt) -- unlike the
        // offense/cast classification above, this table is never used to deny
        // anything, so it does not need the act()/pop() pair to be intact, only
        // for act() (already installed on all 70 leaves unconditionally) to run.
        // ================================================================
        int mvConfirmed = 0, mvHypothesis = 0;
        auto classifyMovement = [](const char* wanted, int& counter) {
            for (std::size_t i = 0; i < apmf::cbt::kLeaves.size(); ++i) {
                if (std::string_view(apmf::cbt::kLeaves[i].name) != wanted) continue;
                REL::Relocation<std::uintptr_t> vt{ apmf::cbt::kLeaves[i].vtbl };
                g_movementLeaf[vt.address()] = apmf::cbt::kLeaves[i].name;
                ++counter;
                return;
            }
            spdlog::info("[pfp] mvcbt '{}' has no leaf on this build's 70-leaf catalog -- not classified "
                         "(see ActionGate.cpp's PFP section).", wanted);
        };
        for (const char* wanted : kMovementLeafConfirmed)  classifyMovement(wanted, mvConfirmed);
        for (const char* wanted : kMovementLeafHypothesis) classifyMovement(wanted, mvHypothesis);

        g_mvcbtEnabled.store(GetPrivateProfileIntA("Probe.mvcbt", "Enable", 0,
                                                    "Data/SKSE/Plugins/APMF.ini") != 0,
                             std::memory_order_relaxed);
        spdlog::info("[pfp] mvcbt {} -- {} movement leaf(s) classified for OBSERVE-ONLY reporting "
                     "({} CPR-corroborated + {} hypothesis-by-naming, out of {} total leaves). Never denies; "
                     "reports leaf-fire transitions for actors holding a winning ch.1 (kIntent_MovementBlock) "
                     "claim, so a deck cycle can answer whether the full block holds against combat pathing. "
                     "[Probe.mvcbt] Enable=0 in Data/SKSE/Plugins/APMF.ini is the default (OFF).",
                     g_mvcbtEnabled.load(std::memory_order_relaxed) ? "ARMED" : "installed, disabled",
                     mvConfirmed + mvHypothesis, mvConfirmed, mvHypothesis, apmf::cbt::kLeaves.size());

        RangedProbeInstall();

        // THE COMBAT SUBSTRATE's leaf index: every catalog leaf, search leaf and PARAMETERISED node (review F1:
        // core/BehaviorTreeCatalog.h kParamLeaves, act + pop installed here only when [CombatSubstrate]
        // bCombatSubstrate=1) with act() AND pop() installed. channels/CombatSubstrate.cpp refuses below all 95.
        if (GetPrivateProfileIntA("CombatSubstrate", "bCombatSubstrate", 1, "Data/SKSE/Plugins/APMF.ini") != 0) {
            std::array<REL::VariantID, apmf::cbt::kParamLeaves.size()> pvt{};
            for (std::size_t k = 0; k < pvt.size(); ++k) pvt[k] = apmf::cbt::kParamLeaves[k].vtbl;
            allowance::InstallOnVtables(pvt, 0x02, &ActThunk, expectedTD.get(), "substrate-param", g_orig);
            allowance::InstallOnVtables(pvt, 0x03, &PopThunk, expectedTD.get(), "substrate-param-pop", g_origPop);
            for (std::size_t k = 0; k < pvt.size(); ++k) {
                REL::Relocation<std::uintptr_t> vt{ pvt[k] };
                if (Paired(vt.address()))
                    g_leafIdx[vt.address()] = static_cast<std::uint32_t>(apmf::cbt::kLeaves.size() +
                                                                         apmf::cbt::kSearchLeaves.size() + k);
            }
        }
        for (std::size_t i = 0; i < apmf::cbt::kLeaves.size(); ++i) {
            REL::Relocation<std::uintptr_t> vt{ apmf::cbt::kLeaves[i].vtbl };
            if (Paired(vt.address())) g_leafIdx[vt.address()] = static_cast<std::uint32_t>(i);
        }
        for (std::size_t k = 0; k < apmf::cbt::kSearchLeaves.size(); ++k) {
            REL::Relocation<std::uintptr_t> vt{ apmf::cbt::kSearchLeaves[k].vtbl };
            if (Paired(vt.address()))
                g_leafIdx[vt.address()] = static_cast<std::uint32_t>(apmf::cbt::kLeaves.size() + k);
        }

        // ================================================================
        // THE SUBSTRATE MOVEMENT HOLD (see "MOVEMENT HOLD" above). Arms only when every half is there: the
        // substrate switch and [CombatSubstrate] bSubstrateMovementHold, the Parallel vtable with act + pop
        // installed (the 70-leaf pair above), the verified SetFailed + Ascend rows (the release), the verified
        // data-push row, the Parallel act's own call to that push re-read (+0x11 on all three runtimes), and slot
        // 0x04 installed. Anything less is refused whole and logged; channels/CombatSubstrate.cpp then refuses the
        // substrate (no substrate cast is reachable without it) unless the hold is switched off by name.
        // ================================================================
        {
            const char* why = nullptr;
            constexpr const char* kIni = "Data/SKSE/Plugins/APMF.ini";
            if (GetPrivateProfileIntA("CombatSubstrate", "bCombatSubstrate", 1, kIni) == 0) {
                why = "[CombatSubstrate] bCombatSubstrate=0";
            } else if (GetPrivateProfileIntA("CombatSubstrate", "bSubstrateMovementHold", 1, kIni) == 0) {
                why = "[CombatSubstrate] bSubstrateMovementHold=0 in APMF.ini";
            } else {
                std::uintptr_t pvt = 0;
                REL::VariantID pid{};
                for (const auto& leaf : apmf::cbt::kLeaves) {
                    if (std::string_view(leaf.name) != "CombatBehaviorParallel") continue;
                    pid = leaf.vtbl;
                    pvt = REL::Relocation<std::uintptr_t>{ leaf.vtbl }.address();
                    break;
                }
                REL::Relocation<std::uintptr_t> setFailed{ RELOCATION_ID(46240, 47496) };
                REL::Relocation<std::uintptr_t> ascend{ RELOCATION_ID(46229, 47484) };
                const bool sfOk = allowance::SeatVerified(setFailed.address(), "ActionGate.Pursuit.SetFailed");
                const bool asOk = allowance::SeatVerified(ascend.address(), "ActionGate.Pursuit.Ascend");
                // 1.7.104: AE id 47532 has no row in the fork's MIT id table (a RELOCATION_ID miss is fatal there),
                // so the push is a raw-RVA row (0x874BC0, the generator re-proves it from the 1.6.1170 signature).
                const bool     on17 = allowance::IsRuntime1_7_104();
                std::uintptr_t push = 0;
                bool           puOk = false;
                if (on17) {
                    push = REL::Offset(0x874BC0).address();
                    puOk = allowance::SeatVerified(push, "ActionGate.Hold.ParallelDataPush.1_7_104");
                } else {
                    push = REL::Relocation<std::uintptr_t>{ RELOCATION_ID(46278, 47532) }.address();
                    puOk = allowance::SeatVerified(push, "ActionGate.Hold.ParallelDataPush");
                }
                if (!pvt || !Paired(pvt)) {
                    why = "the CombatBehaviorParallel vtable has no act()/pop() pair installed";
                } else if (!sfOk || !asOk || !puOk) {
                    why = "the address self-check refused SetFailed / Ascend / the Parallel's data push";
                } else {
                    // The ORIGINAL act (the address this file's slot-0x02 write replaced) must be the engine's own
                    // Parallel act: `push rbx; sub rsp,30h; mov rbx,rdx; lea rdx,[rsp+20h]; mov rcx,rbx; call push`,
                    // identical on 1.6.1170 (0x85FCD0), 1.5.97 (0x7C8650) and 1.7.104 (0x874F00). Another mod's
                    // hook in that slot, or a different body, refuses the hold (its first half is then unknown).
                    static constexpr std::array<std::uint8_t, 17> kActHead{ 0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0xDA,
                                                                            0x48, 0x8D, 0x54, 0x24, 0x20, 0x48, 0x8B, 0xCB };
                    const auto act = g_orig.at(pvt);
                    const auto* b  = reinterpret_cast<const std::uint8_t*>(act);
                    bool       ok  = std::equal(kActHead.begin(), kActHead.end(), b) && b[0x11] == 0xE8;
                    if (ok) {
                        std::int32_t rel = 0;
                        std::memcpy(&rel, b + 0x12, sizeof(rel));
                        ok = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(act) + 0x16 + rel) == push;
                    }
                    if (!ok) {
                        why = "the CombatBehaviorParallel act() is not the engine's own (its call at +0x11 is not the "
                              "verified data push)";
                    } else {
                        const std::array<REL::VariantID, 1> one{ pid };
                        const int nUpd = allowance::InstallOnVtables(one, 0x04, &HoldUpdateThunk, expectedTD.get(),
                                                                     "substrate-hold-update", g_holdOrigUpdate);
                        if (nUpd != 1 || !g_holdOrigUpdate.contains(pvt)) {
                            why = "slot 0x04 did not install on the CombatBehaviorParallel vtable";
                        } else {
                            g_parallelVt = pvt;
                            g_holdPush.store(push, std::memory_order_relaxed);
                            g_holdSetFailed.store(setFailed.address(), std::memory_order_relaxed);
                            g_holdAscend.store(ascend.address(), std::memory_order_relaxed);
                        }
                    }
                }
            }
            if (why) {
                g_holdNotArmedWhy.store(why, std::memory_order_release);
                spdlog::warn("[substrate] MOVEMENT HOLD NOT armed: {}.", why);
            } else {
                g_holdNotArmedWhy.store("", std::memory_order_release);
                g_holdArmed.store(true, std::memory_order_release);
                spdlog::info("[substrate] MOVEMENT HOLD armed: a held holder's \"Movement Parallel\" (the combat tree's "
                             "Movement half) is entered as an EMPTY Parallel through its own data push (0x{:X}) and "
                             "kept running by the Parallel slot-0x04 seat; released through SetFailed + Ascend.",
                             g_holdPush.load(std::memory_order_relaxed) - REL::Module::get().base());
            }
        }
    }

    bool MovementHoldArmed() { return g_holdArmed.load(std::memory_order_acquire); }

    bool BlockHoldDenyArmed() { return g_blockHoldArmed.load(std::memory_order_acquire); }

    const char* MovementHoldNotArmedReason() {
        const char* w = g_holdNotArmedWhy.load(std::memory_order_acquire);
        return w ? w : "";
    }

    void ForgetMovementHolds(RE::FormID a_actor) {
        std::uint32_t n = 0;
        {
            std::scoped_lock lk(g_holdMx);
            for (auto& r : g_holds) {
                if (!r.thread || (a_actor != 0 && r.actor != a_actor)) continue;
                r = HoldRecord{};
                ++n;
            }
            if (n) g_holdCount.fetch_sub(n, std::memory_order_relaxed);
        }
        if (n)
            spdlog::info("[substrate] MOVEMENT HOLD: {} record(s) of {} forgotten (their behaviour threads are gone).", n,
                         a_actor ? fmt::format("0x{}", apmf::log::Hex(a_actor)) : std::string("every actor"));
    }

    std::uint32_t SubstrateLeavesPaired() {
        if (!g_forceFailAct.load(std::memory_order_relaxed) || !g_forceFailPop.load(std::memory_order_relaxed)) return 0;
        return static_cast<std::uint32_t>(g_leafIdx.size());
    }

    namespace {
    // ---- [Probe] bRangedSelect (PASSIVE; see the RANGED-SELECT PROBE section) ----
    // Installed after the act/pop thunks above: it rides them and adds no seat of its own here.
    // Arms only when the INI flag is on AND act() is installed on the leaf table; each of the
    // three named leaves is armed only when its own act (and, for CheckUnreachableTarget, pop)
    // was installed, and says so when it was not.
    void RangedProbeInstall() {
        if (GetPrivateProfileIntA("Probe", "bRangedSelect", 0, "Data/SKSE/Plugins/APMF.ini") == 0) {
            spdlog::info("[ranged-probe] NOT armed -- [Probe] bRangedSelect=0.");
            return;
        }
        g_rsIniOn.store(true, std::memory_order_relaxed);   // the heartbeat also reports the 0x0F seat
        for (std::size_t i = 0; i < apmf::cbt::kLeaves.size(); ++i) {
            REL::Relocation<std::uintptr_t> vt{ apmf::cbt::kLeaves[i].vtbl };
            if (!g_orig.contains(vt.address())) continue;   // act() not installed on it: nothing to observe
            g_rsLeafIdx[vt.address()] = static_cast<std::uint8_t>(i);
            const std::string_view n  = apmf::cbt::kLeaves[i].name;
            g_rsComposite[i] = n.find("Selector") != std::string_view::npos || n == "CombatBehaviorSequence" ||
                               n == "CombatBehaviorParallel" || n == "CombatBehaviorRepeat" ||
                               n == "CombatBehaviorDynamicConditionalNode";
            if (n == "CombatBehaviorEquipObject") g_rsEquipObjectVt = vt.address();
            else if (n == "CombatBehaviorEquipRangedWeapon") g_rsEquipRangedVt = vt.address();
            else if (n == "CombatBehaviorCheckUnreachableTarget" && g_origPop.contains(vt.address()))
                g_rsUnreachableVt = vt.address();
        }
        if (g_rsLeafIdx.empty()) {
            spdlog::warn("[ranged-probe] NOT armed -- no leaf act() is installed (ch.7 install refused), so there "
                         "is nothing to observe. The Ranged 0x0F seat (core/AiCastSeats.cpp) is separate.");
            return;
        }
        // Item class names for the EQUIP-LEAF line: the four weapon-class vtables GROUP C resolves
        // (verified rows CombatInventoryItem<class>). A refused row prints "other" -- logging only.
        const REL::VariantID classIds[4] = { RE::VTABLE_CombatInventoryItemMelee[0], RE::VTABLE_CombatInventoryItemRanged[0],
                                             RE::VTABLE_CombatInventoryItemShield[0], RE::VTABLE_CombatInventoryItemTorch[0] };
        for (std::size_t i = 0; i < g_rsClassVt.size(); ++i) {
            REL::Relocation<std::uintptr_t> vt{ classIds[i] };
            if (allowance::SeatVerified(vt.address(), fmt::format("ActionGate.RangedProbe.Class.{}", g_rsClassVt[i].tag)))
                g_rsClassVt[i].vt = vt.address();
        }
        g_rsEnabled.store(true, std::memory_order_release);
        spdlog::info("[ranged-probe] ARMED (PASSIVE, [Probe] bRangedSelect=1) -- observing {} leaf act()s for "
                     "ch.17 claimants; EquipObject {}, EquipRangedWeapon {}, CheckUnreachableTarget outcome {}. "
                     "Never denies, never writes engine state. The Ranged CheckShouldEquip (0x0F) seat is "
                     "core/AiCastSeats.cpp's (see its own install line). Set bRangedSelect=0 before a release cut.",
                     g_rsLeafIdx.size(), g_rsEquipObjectVt ? "observed" : "NOT observed (act not installed)",
                     g_rsEquipRangedVt ? "observed" : "NOT observed (act not installed)",
                     g_rsUnreachableVt ? "observed" : "NOT observed (act/pop not installed)");
    }
    }   // namespace (anonymous)

    void PfpHeartbeat() {
        // RULE C -- prints ONCE per interval, INCLUDING ZERO counts, so silence
        // is never mistaken for "the anchor never fires." No CombatController
        // "episode" boundary is wired at this seat, so this uses a fixed ~30s
        // main-thread cadence as a documented approximation instead. Cheap when
        // disabled: one relaxed atomic-bool load, nothing else.
        if (!g_mvcbtEnabled.load(std::memory_order_relaxed)) return;

        const auto now  = apmf::clock::MonotonicMs();
        const auto last = g_mvcbtLastHeartbeatMs.load(std::memory_order_relaxed);
        if (now - last < kMvcbtHeartbeatMs) return;
        g_mvcbtLastHeartbeatMs.store(now, std::memory_order_relaxed);   // main-thread-only writer, no race

        const auto lineCount = g_mvcbtLineCount.load(std::memory_order_relaxed);
        const auto dropped   = lineCount > kMvcbtLineCap ? lineCount - kMvcbtLineCap : 0;
        spdlog::info("[pfp] mvcbt H stage=MC2-anchor hits={} drops={}",
                     g_mvcbtAnchorHits.load(std::memory_order_relaxed), dropped);
        spdlog::info("[pfp] mvcbt H stage=MC2-ch1 hits={}", g_mvcbtCh1Hits.load(std::memory_order_relaxed));
    }

    // ---- ch.23 PURSUIT LEASH (ABI v16): the leash table, written on the game thread only ----

    bool ActSeatOn(std::uintptr_t a_vtable) { return g_installed.load(std::memory_order_acquire) && g_orig.contains(a_vtable); }
    bool PursuitArmed() { return g_pursuitArmed.load(std::memory_order_acquire); }

    const char* PursuitNotArmedReason() {
        const char* r = g_pursuitNotArmedWhy.load(std::memory_order_acquire);
        return r ? r : "armed";
    }

    // ch.23 LEASH RETURN state (see LeashReturnPoll below).
    namespace {
        constexpr std::uint64_t kReturnPollMs  = 250;
        constexpr std::uint64_t kReturnStartMs = 1500;   // a search leash-denied this recently starts it
        constexpr std::uint64_t kReturnIdleMs  = 3000;   // no search leaf for this long ends it (12 selector periods)
        constexpr std::uint64_t kReturnStallMs = 3000;   // ch.24's stall floor: the area stopped carrying it
        constexpr std::uint64_t kReturnRetryMs = 10000;  // a released (not carried) return is not retried before this
        struct ReturnState {
            bool          active = false;
            bool          stallLogged = false;
            std::uint64_t sinceMs = 0;
            std::uint64_t retryAfterMs = 0;
        };
        std::unordered_map<RE::FormID, ReturnState> g_return;   // game thread only
        std::atomic<std::uint64_t> g_returnsStarted{ 0 }, g_returnsEnded{ 0 };
        int  g_returnIni = -1;   // [PursuitLeash] bLeashReturn, read once (game thread)

        void EndReturn(RE::FormID a_id, ReturnState& a_st, const char* a_why) {
            if (!a_st.active) return;
            apmf::combatapproach::InternalInfo info{};
            apmf::combatapproach::GetInternalInfo(a_id, info);
            apmf::combatapproach::ClearInternalBound(a_id);
            a_st.active = false;
            g_returnsEnded.fetch_add(1, std::memory_order_relaxed);
            spdlog::info("[ch.23] 0x{} leash return ended ({}): the actor's combat area carried it {} time(s); the "
                         "engine's own area answers again.",
                         apmf::log::Hex(a_id), a_why, info.applied);
        }
    }

    void SetLeash(RE::FormID a_id, const APMF_API::APMF_Param& a_param) {
        const char*     why = nullptr;
        RE::ActorHandle h{};
        if (!g_pursuitArmed.load(std::memory_order_acquire)) {
            why = PursuitNotArmedReason();
        } else if (a_param.target == 0) {
            why = "param.target is 0 (the pursuit leash needs the ANCHOR actor's FormID)";
        } else if (a_param.target == a_id) {
            why = "the anchor is the actor itself";
        } else if (!std::isfinite(a_param.fval) || !(a_param.fval > 0.0f)) {
            why = "param.fval (the radius) is not a positive number";
        } else if (auto* form = RE::TESForm::LookupByID(a_param.target); !form) {
            why = "no form has the anchor's FormID";
        } else if (auto* anchor = form->As<RE::Actor>(); !anchor) {
            why = "the anchor form is not an Actor";
        } else {
            h = anchor->GetHandle();
            if (!h) why = "the anchor actor has no reference handle (not loaded?)";
        }
        if (why) {
            ClearLeash(a_id);
            spdlog::warn("[ch.23] 0x{} pursuit leash NOT set: {}. The claim stands and denies nothing. Repoint "
                         "with a valid anchor + radius to arm it.",
                         apmf::log::Hex(a_id), why);
            return;
        }
        {
            std::unique_lock lk(g_leashMx);
            g_leash[a_id] = Leash{ a_param.target, h, a_param.fval };
            g_leashCount.store(g_leash.size(), std::memory_order_relaxed);
        }
        spdlog::info("[ch.23] 0x{} pursuit LEASH set: anchor 0x{}, radius {:.0f}. While the actor is farther than "
                     "the radius from the anchor, a leash leaf whose goal is farther still is denied at act() "
                     "and ended at update(); every other leaf and every other move runs natively.",
                     apmf::log::Hex(a_id), apmf::log::Hex(a_param.target), a_param.fval);
    }

    void ClearLeash(RE::FormID a_id) {
        bool erased = false;
        {
            std::unique_lock lk(g_leashMx);
            erased = g_leash.erase(a_id) != 0;
            g_leashCount.store(g_leash.size(), std::memory_order_relaxed);
        }
        {
            std::scoped_lock lk(g_pLogMx);
            g_pLastLogMs.erase(a_id);
        }
        {
            std::scoped_lock lk(g_searchMx);
            g_searchSeenMs.erase(a_id);
            g_searchDeniedMs.erase(a_id);
        }
        if (erased) spdlog::info("[ch.23] 0x{} pursuit leash cleared.", apmf::log::Hex(a_id));
    }

    void ResetLeash(const char* a_why) {
        std::size_t n = 0;
        {
            std::unique_lock lk(g_leashMx);
            n = g_leash.size();
            g_leash.clear();
            g_leashCount.store(0, std::memory_order_relaxed);
        }
        {
            std::scoped_lock lk(g_pLogMx);
            g_pLastLogMs.clear();
        }
        {
            std::scoped_lock lk(g_searchMx);
            g_searchSeenMs.clear();
            g_searchDeniedMs.clear();
        }
        // The world is replaced: no engine write (ch.24's own ResetAll drops the internal bounds).
        const auto r = static_cast<std::size_t>(
            std::count_if(g_return.begin(), g_return.end(), [](const auto& e) { return e.second.active; }));
        g_return.clear();
        if (n != 0 || r != 0)
            spdlog::info("[ch.23] {} -- dropped {} pursuit leash entr{} ({} leash return(s)).", a_why, n,
                         n == 1 ? "y" : "ies", r);
    }

    void PursuitHeartbeat() {
        // RULE C: while any leash is set, print every counter every ~30 s, zeros included, so
        // a leash that never bites is visible as such (and says which pass reason held it).
        if (!g_pursuitArmed.load(std::memory_order_relaxed) || g_leashCount.load(std::memory_order_relaxed) == 0)
            return;
        const auto now  = apmf::clock::MonotonicMs();
        const auto last = g_pLastHeartbeatMs.load(std::memory_order_relaxed);
        if (now - last < kPursuitHeartbeatMs) return;
        g_pLastHeartbeatMs.store(now, std::memory_order_relaxed);   // game-thread-only writer

        std::string perLeaf;
        for (std::size_t p = 0; p < kPursuitN; ++p) {
            std::string_view name = g_leashLeaves[p].name ? g_leashLeaves[p].name : "?";
            if (name.starts_with("CombatBehavior")) name.remove_prefix(14);
            perLeaf += fmt::format(" {}={}/{}/{}", name, g_pSeen[p].load(std::memory_order_relaxed),
                                   g_pDenyAct[p].load(std::memory_order_relaxed),
                                   g_pEndUpd[p].load(std::memory_order_relaxed));
        }
        spdlog::info("[ch.23] pursuit H leashes={} leaf=seen/denied-at-act/ended-at-update:{}",
                     g_leashCount.load(std::memory_order_relaxed), perLeaf);
        spdlog::info("[ch.23] pursuit H pass inside={} closer={} no-anchor={} other-space={} no-goal={} stale={} "
                     "held-engagement={} (leash outranked the engagement {}) update-anomaly={}; leash returns "
                     "started={} ended={}",
                     g_pPassInside.load(std::memory_order_relaxed), g_pPassCloser.load(std::memory_order_relaxed),
                     g_pPassNoAnchor.load(std::memory_order_relaxed), g_pPassOtherSpace.load(std::memory_order_relaxed),
                     g_pPassNoTarget.load(std::memory_order_relaxed), g_pPassStale.load(std::memory_order_relaxed),
                     g_pPassHeld.load(std::memory_order_relaxed), g_pHeldOutranked.load(std::memory_order_relaxed),
                     g_pUpdAnomaly.load(std::memory_order_relaxed),
                     g_returnsStarted.load(std::memory_order_relaxed), g_returnsEnded.load(std::memory_order_relaxed));
    }

    // ---- ch.23 LEASH RETURN (2026-10-12) ----------------------------------------------------------
    // The field (LoreRim 2026-10-12, APMF.log.1 15:33:31-15:34:15): a leashed follower OUTSIDE its
    // radius whose fight had only a LOST target searched; every search leaf that would take it farther
    // was denied, nothing brought it back, and it stood still for 45 s. The engine's own way back is its
    // movement selector's RETURN TO COMBAT AREA, which outranks SEARCH (channels/CombatApproach.cpp
    // header), so the leash expresses itself as the actor's combat area: while a leashed, UN-HELD actor
    // is searching and a search leaf was just leash-denied, its standard combat area carries "within
    // the radius of the anchor" (a Harbinger-internal ch.24 bound). The engine walks it back toward the
    // anchor, and its search moves are clamped inside the leash while the search lasts. It ends when the
    // actor stops searching (no search leaf for kReturnIdleMs), holds an engagement, leaves combat, or
    // loses its leash. A held engagement never gets one: its approach is exempt (PursuitDenies).
    namespace {
        std::uint64_t SearchAge(const std::unordered_map<RE::FormID, std::uint64_t>& a_map, RE::FormID a_id) {
            std::scoped_lock lk(g_searchMx);
            const auto it = a_map.find(a_id);
            if (it == a_map.end()) return ~0ull;
            const auto now = apmf::clock::MonotonicMs();
            return now >= it->second ? now - it->second : 0;
        }
    }
    std::uint64_t SearchDeniedAgeMs(RE::FormID a_id) { return SearchAge(g_searchDeniedMs, a_id); }
    std::uint64_t SearchSeenAgeMs(RE::FormID a_id) { return SearchAge(g_searchSeenMs, a_id); }

    void ForgetEngagement(RE::FormID a_id, const char* a_why) {
        {
            std::scoped_lock lk(g_searchMx);
            g_searchSeenMs.erase(a_id);
            g_searchDeniedMs.erase(a_id);
        }
        if (const auto it = g_return.find(a_id); it != g_return.end()) {
            EndReturn(a_id, it->second, a_why);
            g_return.erase(it);
        }
    }

    void LeashReturnPoll() {
        if (g_returnIni < 0)
            g_returnIni = GetPrivateProfileIntA("PursuitLeash", "bLeashReturn", 1, "Data/SKSE/Plugins/APMF.ini") != 0;
        if (g_returnIni == 0) return;
        if (g_leashCount.load(std::memory_order_relaxed) == 0 && g_return.empty()) return;
        static std::uint64_t s_last = 0;
        const std::uint64_t  now    = apmf::clock::MonotonicMs();
        if (now - s_last < kReturnPollMs) return;
        s_last = now;

        std::vector<std::pair<RE::FormID, Leash>> leashes;
        {
            std::shared_lock lk(g_leashMx);
            leashes.assign(g_leash.begin(), g_leash.end());
        }
        // Return states whose leash is gone.
        for (auto it = g_return.begin(); it != g_return.end();) {
            const bool live = std::any_of(leashes.begin(), leashes.end(), [&](const auto& l) { return l.first == it->first; });
            if (live) { ++it; continue; }
            EndReturn(it->first, it->second, "the leash was cleared");
            it = g_return.erase(it);
        }

        for (const auto& [id, l] : leashes) {
            auto&       st = g_return[id];
            std::uint64_t seen = 0, denied = 0;
            {
                std::scoped_lock lk(g_searchMx);
                if (const auto it = g_searchSeenMs.find(id); it != g_searchSeenMs.end()) seen = it->second;
                if (const auto it = g_searchDeniedMs.find(id); it != g_searchDeniedMs.end()) denied = it->second;
            }
            APMF_API::APMF_Param claim{};
            float                basis = 0.0f;
            APMF_API::Handle     h     = APMF_API::kInvalidHandle;
            const bool winner = apmf::ControlMap::Get().TryGetOwningClaimBasis(id, APMF_API::kIntent_PursuitLeash,
                                                                               claim, basis, &h) &&
                                claim.target == l.anchorFid;
            auto* actor  = RE::TESForm::LookupByID<RE::Actor>(id);
            auto  aptr   = l.anchor.get();
            auto* anchor = aptr.get();
            const bool inCombat = actor && actor->GetActorRuntimeData().combatController != nullptr;
            // Held: the actor holds an engagement. Its fight is that move-to, so it never gets a return to
            // the ANCHOR: a refused search for some other target makes the HOLD drive it to its held target
            // instead (channels/CombatEntry.cpp "search-elsewhere" drive, review F-6). Asked by actor only:
            // the controller is never dereferenced off its own combat thread (APMF-B26).
            const bool held = apmf::combatentry::hold::HoldsAny(id);
            const void* space  = anchor ? apmf::combatapproach::SpaceOfRef(anchor) : nullptr;
            const bool  usable = winner && actor && !actor->IsDead() && anchor && !anchor->IsDead() && space &&
                                space == apmf::combatapproach::SpaceOfRef(actor) && inCombat && !held;

            if (!st.active) {
                if (!usable || denied == 0 || now - denied > kReturnStartMs || now < st.retryAfterMs) continue;
                if (!apmf::combatapproach::SetInternalBound(id, anchor->GetPosition(), space, l.radius, h,
                                                            "leash return"))
                    continue;   // the ch.24 seats are not installed: nothing to carry it (the heartbeat says so)
                st.active      = true;
                st.stallLogged = false;
                st.sinceMs     = now;
                g_returnsStarted.fetch_add(1, std::memory_order_relaxed);
                spdlog::info("[ch.23] 0x{} LEASH RETURN: a search was leash-denied {:.0f}u from the anchor 0x{} (radius "
                             "{:.0f}) -- the actor's combat area is centred on the anchor, so the engine's own Return To "
                             "Combat Area walks it back and its search stays inside the leash.",
                             apmf::log::Hex(id), actor->GetPosition().GetDistance(anchor->GetPosition()),
                             apmf::log::Hex(l.anchorFid), l.radius);
                continue;
            }
            const char* why = !winner              ? "the leash claim is gone or re-pointed" :
                              !actor || actor->IsDead() ? "the actor is gone" :
                              !inCombat            ? "combat ended" :
                              held                 ? "the actor holds an engagement (its approach is exempt)" :
                              !anchor || anchor->IsDead() || !space ? "the anchor is gone" :
                              space != apmf::combatapproach::SpaceOfRef(actor) ? "the anchor is in another cell" :
                              now - (std::max)(seen, denied) > kReturnIdleMs ? "the actor stopped searching" : nullptr;
            if (why) {
                EndReturn(id, st, why);
                continue;
            }
            // Keep X on the anchor (it moves).
            apmf::combatapproach::SetInternalBound(id, anchor->GetPosition(), space, l.radius, h, "leash return");
            apmf::combatapproach::InternalInfo info{};
            if (apmf::combatapproach::GetInternalInfo(id, info) && !info.clientWins &&
                actor->GetPosition().GetDistance(anchor->GetPosition()) > l.radius && now - st.sinceMs > kReturnStallMs &&
                (info.msSinceApply == ~0ull || info.msSinceApply > kReturnStallMs)) {
                // Review F-6: never left on silently -- released, loud, not retried for a while.
                spdlog::warn("[ch.23] 0x{} leash return NOT CARRIED: the actor's standard combat area has not taken "
                             "the bound for {} ms (another area is current, it is disabled, or the engine's own path "
                             "back failed). RELEASED; not retried for {} s.",
                             apmf::log::Hex(id), info.msSinceApply == ~0ull ? now - st.sinceMs : info.msSinceApply,
                             kReturnRetryMs / 1000);
                EndReturn(id, st, "not carried");
                st.retryAfterMs = now + kReturnRetryMs;
            }
        }
    }

    // ---- [Probe] bRangedSelect: the public half (see ActionGate.h and the RANGED-SELECT PROBE section) ----

    bool RangedProbeClassify(RE::FormID a_actor, RE::TESForm* a_item, const RE::BGSEquipSlot* a_slot,
                             RangedProbeView& a_out) {
        apmf::EquipSetView set{};
        if (!apmf::ControlMap::Get().TryGetEquipSet(a_actor, set)) return false;   // not a ch.17 claimant
        const auto* obj    = a_item ? a_item->As<RE::TESBoundObject>() : nullptr;
        const auto  itemId = a_item ? a_item->GetFormID() : 0;
        a_out          = RangedProbeView{};
        a_out.owned    = set.owned;
        a_out.denied   = set.denied;
        a_out.competes = apmf::equipsink::Categorize(obj, a_slot);   // the sink's ONE category map
        for (std::uint32_t i = 0; i < set.count; ++i)
            if (itemId != 0 && set.forms[i] == itemId) { a_out.inSet = true; break; }
        // The sink's verdict steps 2-6 (core/EquipSink.cpp), in its order. Steps 0-1 (script /
        // player-menu exemptions) are caller exemptions that an AI decision never has.
        if ((a_out.competes & set.denied) != 0) {
            a_out.wouldDeny = true;
            a_out.verdict   = "WOULD-DENY (denied category)";
        } else if (apmf::equipsink::DeclaredSetVerdict(set, itemId, a_out.competes).itemDenied) {   // ABI v33
            a_out.wouldDeny = true;
            a_out.verdict   = "WOULD-DENY (denied item)";
        } else if ((a_out.competes & set.owned) != 0) {
            if (set.count == 0) {
                a_out.verdict = "pass (owned category, nothing declared yet)";
            } else if (a_out.inSet) {
                a_out.verdict = "pass (owned category, declared item)";
            } else {
                a_out.wouldDeny = true;
                a_out.verdict   = "WOULD-DENY (owned category, off the declared set)";
            }
        } else {
            a_out.verdict = "pass (competes for nothing the claim owns)";
        }
        return true;
    }

    bool RangedProbeLineBudget() {
        const auto n = g_rsLineCount.fetch_add(1, std::memory_order_relaxed);
        if (n < kRsLineCap) return true;
        if (n == kRsLineCap)
            spdlog::warn("[ranged-probe] line cap ({}) reached -- further probe lines are suppressed this session; "
                         "the ~30 s heartbeat keeps counting. Not a mask: the cap and this trip are logged (#7).",
                         kRsLineCap);
        return false;
    }

    void RangedProbeHeartbeat() {
        if (!g_rsIniOn.load(std::memory_order_relaxed)) return;   // flag off: one relaxed load per frame
        const auto now          = apmf::clock::MonotonicMs();
        const bool summaryDue   = now - g_rsLastSummaryMs >= kRsSummaryMs;
        const bool heartbeatDue = now - g_rsLastHeartbeatMs >= kRsHeartbeatMs;
        if (!summaryDue && !heartbeatDue) return;

        if (summaryDue) {
            g_rsLastSummaryMs = now;   // game-thread-only writer
            struct Pending { RE::FormID fid; std::uint32_t owned; std::string leaves; };
            std::vector<Pending> out;
            {
                std::scoped_lock lk(g_rsMx);   // copy out, log after the lock is released
                for (auto& [fid, a] : g_rsActors) {
                    std::vector<std::pair<std::uint32_t, std::size_t>> ranked;
                    for (std::size_t i = 0; i < a.leafCount.size(); ++i)
                        if (a.leafCount[i] != 0 && !g_rsComposite[i]) ranked.emplace_back(a.leafCount[i], i);
                    a.leafCount.fill(0);
                    if (ranked.empty()) continue;
                    std::sort(ranked.begin(), ranked.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
                    std::string leaves;
                    for (std::size_t k = 0; k < ranked.size() && k < 20; ++k)
                        leaves += fmt::format("{}{} x{}", k ? ", " : "", RsLeafName(ranked[k].second), ranked[k].first);
                    out.push_back({ fid, a.owned, std::move(leaves) });
                }
            }
            for (const auto& p : out) {
                char owned[48];
                spdlog::info("[ranged-probe] 0x{} LEAVES last ~{}s while the ch.17 claim owned a hand (owned={}): {}",
                             apmf::log::Hex(p.fid), kRsSummaryMs / 1000,
                             apmf::equipsink::CategoryNames(p.owned, owned, sizeof(owned)), p.leaves);
            }
        }

        if (heartbeatDue) {
            g_rsLastHeartbeatMs = now;
            const auto gate  = apmf::aicastseats::RangedGateProbeCounts();
            const auto lines = g_rsLineCount.load(std::memory_order_relaxed);
            spdlog::info("[ranged-probe] H gate0x0F armed={} seen={} claimed={} engineYes={} engineNo={} "
                         "wouldRefuse={} | leaves armed={} claimedActs={} equipLeaf={} equipWouldDeny={} | "
                         "unreachable seen={} claimedRuns={} out ok/failed/interrupted/other={}/{}/{}/{} | "
                         "lines={} dropped={}",
                         gate.armed ? 1 : 0, gate.seen, gate.claimed, gate.yes, gate.no, gate.wouldRefuse,
                         g_rsEnabled.load(std::memory_order_relaxed) ? 1 : 0,
                         g_rsActs.load(std::memory_order_relaxed), g_rsEquipLeaf.load(std::memory_order_relaxed),
                         g_rsEquipWouldDeny.load(std::memory_order_relaxed),
                         g_rsUnreachSeen.load(std::memory_order_relaxed), g_rsUnreachRuns.load(std::memory_order_relaxed),
                         g_rsUnreachOut[0].load(std::memory_order_relaxed), g_rsUnreachOut[1].load(std::memory_order_relaxed),
                         g_rsUnreachOut[2].load(std::memory_order_relaxed), g_rsUnreachOut[3].load(std::memory_order_relaxed),
                         std::min<std::uint64_t>(lines, kRsLineCap), lines > kRsLineCap ? lines - kRsLineCap : 0);
        }
    }

}
