#include "PCH.h"
#include "core/Log.h"
#include "core/ActionGate.h"           // ActSeatOn: the act seat that closes ch.24's return-leaf tail
#include "core/Allowance.h"
#include "core/BehaviorTreeCatalog.h"
#include "core/Hook.h"
#include "core/MoveOrder.h"
#include "core/FacetAttribution.h"
#include "core/MoveProbeEvents.h"     // ReadFailed (always on)
#include "core/MoveSuppress.h"
#include "core/MoveSuppressLogic.h"   // HoldsBlocked
#include "channels/CombatApproach.h"
#include "channels/Travel.h"           // NavmeshText

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <string_view>
#include <unordered_map>
#include <utility>

// Win32 INI read -- the same hand-declared extern every INI-gated file in this project uses.
extern "C" __declspec(dllimport) unsigned long __stdcall GetPrivateProfileIntA(
    const char* a_appName, const char* a_keyName, long a_default, const char* a_fileName);

// ============================================================================
// THE STRICT MOVEMENT ORDER (H-M1 pieces P-A and P-B; MFO Docs/research/2026-11/hm1-seat-brief.md).
//
// The Movement Selector is ONE node shared by every fighter. Every 0.25 s, and at enter, it asks its ten child links in
// order for a value (vfunc 0x0A) and takes the first non-zero one (pick AE 0x85AEE0 / SE 0x7C4080 / 1.7.104 0x870110).
// While an order stands on an actor Harbinger answers four of those questions, for that actor only:
//   V0 child 0 (Essential Down, a native 10000 s wait): YES to stand.
//   V2 child 2 (Flee), V3 child 3 (Hide): NO. Also on EVERY pick whose area does not carry the order (kDenyOnly: nothing
//     else is answered; movelogic::Uncarried): a new order or re-point before the area carries it, a flee that began before
//     the order and switched his area off (the selector drops Flee at its next re-pick), a Flight / Exit Water yes (Exit
//     Water, child 5, comes after Flee and Hide, so their engine yes would otherwise win). Only an order not in force (a
//     higher-priority area current, a passed pick included; or Harbinger 1b stood the claim down, movelogic::Rank::kStood)
//     lets the engine's Flee / Hide through. A NEW order refuses from its first pick: before S1's first verdict the rank is
//     kUnjudged, which refuses (marth 2026-12-08).
//   V4 child 4 (Return To Combat Area, the native go-to-centre): YES to travel.
// Under kMove_Free (H-M1 P-C) only the Flee / Hide refusal holds (marth 2026-12-08: "Not the engines, yes to sentient AI or
// Gambits"), on carried and uncarried picks alike: V0 and V4 return the engine's own value, so the engine's own movement
// fights inside the leash.
// Every other answer is the engine's own. Nothing is failed and no child is entered by Harbinger (no act / pop is
// touched): the selector starts and interrupts its children exactly as it does for its own reasons. The point is the
// centre of the actor's standard combat area, carried there by ch.24's S1 (channels/CombatApproach.cpp): travel is
// answered ONLY while his current area carries exactly the order's target, else the engine answers (NotCarried).
//
// B1 / B2 bracket the selector's act (0x02) and update (0x04), where the pick runs, and note thread and node in
// thread-local storage; the value seats get only `this` and answer only inside a bracket on THE node, whose identity is
// structural (IsMovementSelector), never the shared vtable or the name.
//
// WHAT THE BUILDER MAKES (read on all three, builder AE 0x8AD390 / SE 0x8166E0 / 1.7.104 0x8C2900): link +0x28 of child 0
// is the Idle<float> node itself (+0x28 = 10000.0f); link +0x28 of child 4 is a CombatBehaviorTreeLinkNode whose +0x28
// is the tree name "ReturnToCombatArea": its act finds that tree and descends to its leaf.
//
// P-B, A STAND THAT SURVIVES A FAILED PATH. M3 chains on the Return To Combat Area leaf's update (0x04, the slot the
// probe's P2 also takes). When the engine's return path for a strict actor fails (status 5) the leaf switches his
// standard area off; ch.24 then never sees the area again and ended the claim as EngineDropped 3 s later. M3 puts the
// byte back when the area is the one ch.24 carries for him and records a BLOCK (movelogic::Block): he stands 1 s, then
// travels again; a block while his body is busy (melee attack, stagger, knock, scripted move) is excused and never
// counted; three counted blocks inside 10 s with under 32 units of progress make the order Unreachable, and ch.24's
// Poll ends the claim as kApproachState_Unreachable. A path that ENDS (status 0 / 4) is the short stop's signal; a
// short stop outside the leash is a ShortPath block (Step).
//
// P-C, ORDERS CHANGED IN PLACE (SetMoveOrder: Stand, GoTo, Kite). The order is stored on the ch.24 entry (game thread,
// combatapproach::StoreOrder) under a new order sequence; Poll publishes it (Publish: the slot's chain is kept);
// the actor's combat thread starts it at its next pick (Begin + movelogic::Renew): only radii / flags / mode changed and he
// stood -> he keeps standing inside the new leash; the point moved while our Travel ran -> ONE Stand pick interrupts the path
// to the old centre (the return leaf reads its goal at enter), then travel. A pick whose standard area is current, active
// and enabled but does not carry the target yet carries it on the spot (combatapproach::CarryNow: S1's own steps, its 1b
// ranking and its write + record, shared g_entryMx then unique g_areaMx) and tests again. Kite is GoTo with the engine's aim
// kept: no extra mechanism.
//
// THREADING. The seats run on the actor's own combat thread. They read the slot table (seqlock, game-thread writer) and
// write the slot's runtime block (atomics; one actor, one job). No lock, no allocation, no form lookup; the engine
// calls are the attacker handle lookup and the two value questions put to Flight and Exit Water (the engine's own next
// calls). No log except one-time lines. Locks: none in the pick except CarryNow's (P-C: shared g_entryMx then unique
// g_areaMx, only while the area does not carry the target) and, in M3, RepairActive's shared g_areaMx (P-B, status 5 only).
// Everything else is game thread.
// ============================================================================

namespace apmf::moveorder {

    namespace {

        using apmf::log::Hex;
        using namespace apmf::movelogic;
        constexpr const char* kIni = "Data/SKSE/Plugins/APMF.ini";

        constexpr std::size_t   kMaxSlots    = APMF_API::kMoveMaxOrders;
        constexpr std::uint64_t kQuarantineMs = 2000;   // a cleared slot is not given to another actor sooner
        constexpr std::size_t   kPhases      = 9;

        constexpr std::uint32_t kChildren = 10;
        enum Child : std::size_t { kEssentialDown = 0, kFlight = 1, kFlee = 2, kHide = 3, kReturn = 4, kExitWater = 5, kIdN = 6 };
        constexpr std::array<std::size_t, 4> kValueSeats{ kEssentialDown, kFlee, kHide, kReturn };
        constexpr std::array<const char*, kIdN> kChildName{ "Essential Down", "Flight", "Flee", "Hide", "Return To Combat Area",
                                                            "Exit Water" };
        // Children asked through their own nodes before any answer is forced: an engine YES there passes.
        struct Ask { std::size_t child; std::uint32_t bit; };
        constexpr std::array<Ask, 2> kAskChildren{ { { kFlight, APMF_API::kMovePass_Flight },
                                                     { kExitWater, APMF_API::kMovePass_ExitWater } } };

        // ---- node layout (Docs/VERIFIED-ADDRESSES.md "MoveOrder reads") ----
        constexpr std::size_t kNodeName     = 0x08;
        constexpr std::size_t kSelChildren  = 0x18;
        constexpr std::size_t kSelCount     = 0x20;
        constexpr std::size_t kLinkChild    = 0x28;
        constexpr std::size_t kIdleSeconds  = 0x28;
        constexpr std::size_t kLinkNodeTree = 0x28;
        constexpr std::size_t kSlotValue    = 0x0A;

        using Value_t = std::uint32_t (*)(void*);

        template <class T>
        T At(const void* a_p, std::size_t a_off) {
            T v;
            std::memcpy(&v, static_cast<const std::byte*>(a_p) + a_off, sizeof(T));
            return v;
        }
        std::uintptr_t Vt(const void* a_p) { return a_p ? At<std::uintptr_t>(a_p, 0) : 0; }

        std::atomic<bool>        g_installed{ false };
        std::atomic<const char*> g_why{ "before kDataLoaded (the seats install there)" };
        // Written once in Install, before g_installed.
        std::uintptr_t                   g_vtSel = 0, g_vtIdle = 0, g_vtLinkNode = 0;
        std::array<std::uintptr_t, kIdN> g_vtLink{};
        std::uintptr_t                   g_origAct = 0, g_origUpdate = 0;
        std::array<std::uintptr_t, kIdN> g_origValue{};

        std::atomic<void*>         g_moveSel{ nullptr };      // THE node
        std::atomic<std::uint32_t> g_selSeen{ 0 };            // identifications (a second one replaces the cache)
        std::atomic<bool>          g_selRefused{ false };     // a same-named node failed the test and none passed
        std::atomic<std::uint32_t> g_strictLive{ 0 };
        std::array<std::atomic<bool>, kIdN> g_obsForced{};

        // RULE C, printed even at zero.
        std::atomic<std::uint64_t> t_brackets{ 0 }, t_stand{ 0 }, t_travel{ 0 }, t_orig{ 0 }, t_flee{ 0 }, t_hide{ 0 },
            t_foreign{ 0 }, t_readBusy{ 0 }, t_denyOnly{ 0 };
        // M3 (H-M1 P-B), RULE C: return-leaf updates while an order is live (any actor), ended paths and failed paths of a
        // strict actor, areas re-activated, excused blocks, failures that were not ours to repair, frame offset changes,
        // areas put back whose failed path was not our Travel's (no block counted).
        std::atomic<std::uint64_t> t_m3Calls{ 0 }, t_m3Done{ 0 }, t_m3Fail{ 0 }, t_m3Repaired{ 0 }, t_m3Excused{ 0 },
            t_m3NotOurs{ 0 }, t_m3Anomaly{ 0 }, t_m3Untravelled{ 0 };
        // H-M1 P-C, RULE C: areas CarryNow wrote inside a pick, writes that still did not carry the slot's target (the entry
        // and the slot disagreed for one pick), orders accepted by SetMoveOrder, one-pick interrupts of a path to the old point.
        std::atomic<std::uint64_t> t_carryNow{ 0 }, t_carryMiss{ 0 }, t_setOk{ 0 }, t_interrupt{ 0 };
        std::atomic<bool>          g_carrySeen{ false }, g_interruptSeen{ false };
        std::atomic<bool>          g_m3Seen{ false }, g_m3RepairSeen{ false };
        std::uintptr_t             g_vtReturnLeaf = 0;   // written once in Install
        std::uintptr_t             g_origReturn  = 0;   // written once in Install, BEFORE the seat (a combat thread may call it at once)

        // ---- the slot table ----
        struct Run {   // combat thread (the actor's own) writes; any thread reads
            std::atomic<std::uint32_t> seenSerial{ 0 };
            std::atomic<std::uint32_t> phase{ APMF_API::kMovePhase_Pending };
            std::atomic<float>         dist{ -1.0f };
            std::atomic<std::uint64_t> phaseSinceMs{ 0 }, lastPickMs{ 0 };
            std::atomic<std::uint32_t> passed{ 0 }, arrived{ 0 }, displaced{ 0 };
            std::atomic<std::uint32_t> stand{ 0 }, travel{ 0 }, orig{ 0 }, flee{ 0 }, hide{ 0 }, down{ 0 };
            std::array<std::atomic<std::uint64_t>, kPhases> phaseMs{};
            std::atomic<float>         maxStand{ 0.0f }, arriveDist{ -1.0f };
            std::atomic<std::uint64_t> walkBackMs{ 0 }, walkOpenMs{ 0 };   // movelogic::WalkBack
            std::atomic<std::uint32_t> walkBacks{ 0 };
            std::atomic<bool>          hurried{ false };                   // the area was asked for an early look
            std::atomic<std::uint32_t> lastPick{ 0 };   // a Pick
            std::atomic<std::uint32_t> denyOnly{ 0 };
            std::atomic<std::uint32_t> shortEnds{ 0 }, shortStops{ 0 }, shortHolds{ 0 };
            std::atomic<float>         refDist{ 0.0f }, stopError{ 0.0f };
            // H-M1 P-B: blocks (movelogic::Block; written by the pick AND by M3, both on the actor's own combat thread)
            std::atomic<std::uint64_t> retryAtMs{ 0 };
            std::atomic<std::uint32_t> blocked{ 0 }, excused{ 0 }, lastWhy{ 0 }, blockN{ 0 };
            std::array<std::atomic<std::uint64_t>, MoveTuning::kBlocksToUnreachable> blockMs{};
            std::array<std::atomic<float>, MoveTuning::kBlocksToUnreachable>         blockDist{};
            std::atomic<std::uint32_t> returnDone{ 0 }, returnSeen{ 0 };   // M3: his return paths that ended (status 0 / 4); the pick's copy
            std::atomic<std::int32_t>  lastPrev{ 0 };      // the last M3 block: the path's status at its update's entry
            std::atomic<std::uint32_t> lastBody{ 0 };      // the last block: movelogic::BodyBits
            std::atomic<float>         lastBlockDist{ -1.0f };
            std::array<std::atomic<float>, 6> failAt{};     // the last failed path back: from x, y, z, to x, y, z
            std::atomic<std::uint32_t> failN{ 0 };          // ... how many (written after failAt)
            // H-M1 P-C: the order this runtime runs replaced its predecessor in place (movelogic::Renew, set by Begin), the
            // one-pick interrupts, and the target the last pick decided against (Begin compares the next order's with it).
            std::atomic<std::uint32_t> renew{ 0 }, renewKind{ 0 }, interrupts{ 0 };
            std::atomic<std::uint32_t> seenChain{ 0 };   // the chain (Snapshot::chain) of the order this block runs
            std::atomic<std::uint32_t> seenMode{ 0 };    // its mode (Begin: a successor of a kMove_Free order, Renew's a_prevFree)
            std::array<std::atomic<float>, 3> tgt{};
            // The last uncarried pick's reason (movelogic::NotWhy) and what it read (movelogic::AreaFacts): the pick writes, Poll prints.
            std::atomic<std::uint32_t> notWhy{ 0 }, areaKind{ 0 }, areaOwn{ 0 }, areaActive{ 0 }, areaEnabled{ 0 };
            std::atomic<std::int32_t>  areaPrio{ 0 };
            std::atomic<std::uint64_t> deadSinceMs{ 0 };   // movelogic::DeadRun
            std::atomic<std::uint64_t> refusedMs{ 0 };     // NoteRepairRefused; never reset (RepairRefused: only one of THIS run of dead picks counts)
            std::atomic<std::uint32_t> deadPicks{ 0 }, picks{ 0 };   // picks: every pick under this order
        };
        struct Book {   // GAME THREAD only
            Snapshot      snap{};
            std::uint64_t publishedMs = 0, clearedMs = 0, lineMs = 0, changeMs = 0;
            std::uint32_t phase = APMF_API::kMovePhase_None, arrived = 0, displaced = 0;
            std::uint32_t blocked = 0, excused = 0;   // the BLOCKED lines said so far
            std::uint64_t excusedMs = 0;
            bool          silentSaid = false;
            bool          renewSaid  = false;   // H-M1 P-C: the in-place replacement line
            std::uint32_t interrupts = 0;       // the interrupt lines said so far
            std::uint32_t prevGen    = 0;       // the order this one replaced in place (0 = none)
            std::uint32_t failN      = 0;       // the failed paths whose navmesh line is out
            std::uint64_t failMs     = 0;
        };
        std::array<Slot, kMaxSlots> g_slots{};
        std::array<Run, kMaxSlots>  g_run{};
        std::array<Book, kMaxSlots> g_book{};
        // GAME THREAD writes (ch.24 Poll, NoteAnimDriven), the actor's combat thread reads: his graph said bAnimationDriven
        // at the last sweep (the graph read is never made on a combat thread).
        std::array<std::atomic<bool>, kMaxSlots> g_anim{};
        std::atomic<std::uint32_t>  g_hi{ 0 };   // one past the highest slot used since the last reset
        std::atomic<std::uint32_t>  g_gen{ 0 };
        std::uint32_t               g_serial = 0;   // GAME THREAD only
        struct Gate { std::uint64_t ms = 0; std::uint32_t skipped = 0; bool open = true; };
        std::unordered_map<RE::FormID, Gate> g_gate;   // GAME THREAD only: the PUBLISHED / re-point lines, per actor

        int FindSlot(RE::FormID a_fid) {
            if (a_fid == 0) return -1;
            const std::uint32_t hi = g_hi.load(std::memory_order_acquire);
            for (std::uint32_t i = 0; i < hi; ++i)
                if (g_slots[i].Fid() == a_fid) return static_cast<int>(i);
            return -1;
        }

        const char* PhaseName(std::uint32_t a_p) {
            switch (a_p) {
            case APMF_API::kMovePhase_None:        return "none";
            case APMF_API::kMovePhase_Pending:     return "PENDING";
            case APMF_API::kMovePhase_Travelling:  return "TRAVELLING";
            case APMF_API::kMovePhase_Standing:    return "STANDING";
            case APMF_API::kMovePhase_Returning:   return "RETURNING";
            case APMF_API::kMovePhase_Blocked:     return "BLOCKED";
            case APMF_API::kMovePhase_Yielded:     return "YIELDED";
            case APMF_API::kMovePhase_NotCarried:  return "NOT CARRIED";
            case APMF_API::kMovePhase_Unreachable: return "UNREACHABLE";
            default:                               return "?";
            }
        }
        const char* WhyName(std::uint32_t a_w) {
            switch (a_w) {
            case APMF_API::kMoveBlock_None:       return "none";
            case APMF_API::kMoveBlock_PathBuild:  return "PathBuild";
            case APMF_API::kMoveBlock_PathFollow: return "PathFollow";
            case APMF_API::kMoveBlock_ShortPath:  return "ShortPath";
            default:                              return "?";
            }
        }
        // Why his area did not carry the order at the last uncarried pick (movelogic::WhyNot), with what the pick read.
        std::string NotCarriedText(const Run& a_r, std::uint64_t a_silentMs = 0) {
            if (a_silentMs > MoveTuning::kStaleMs)
                return fmt::format("the engine has not asked for his movement for {} ms; its last answer: {}", a_silentMs, NotCarriedText(a_r));
            const auto        why  = static_cast<NotWhy>(a_r.notWhy.load(std::memory_order_relaxed));
            const auto        kind = static_cast<AreaKind>(a_r.areaKind.load(std::memory_order_relaxed));
            const char* const text = why == NotWhy::kNoArea      ? "he has NO standard combat area of his own"
                                     : why == NotWhy::kOtherArea ? "another area is current"
                                     : why == NotWhy::kOff       ? "his standard area is switched OFF"
                                     : why == NotWhy::kDisabled  ? "the engine disabled his standard area (fleeing, or not high process)"
                                     : why == NotWhy::kWaiting   ? "his standard area is on and waits for its next update"
                                     : why == NotWhy::kStoodDown ? "the claim does not outrank the area's source (APMF_Sources.ini)"
                                                                 : "not judged (carried, or the engine was passed)";
            const std::string cur  = kind == AreaKind::kNone ? std::string{ "none" }
                                                             : fmt::format("{}, priority {}", kind == AreaKind::kHisStandard ? "standard" : "another area",
                                                                           a_r.areaPrio.load(std::memory_order_relaxed));
            return fmt::format("{}; current area {}; his own standard area {}", text, cur,
                               a_r.areaOwn.load(std::memory_order_relaxed) == 0
                                   ? std::string{ "not found" }
                                   : fmt::format("active={} enabled={}", a_r.areaActive.load(std::memory_order_relaxed),
                                                 a_r.areaEnabled.load(std::memory_order_relaxed)));
        }
        std::string BodyText(std::uint32_t a_b) {
            if (a_b == 0) return "free";
            std::string t;
            for (const auto& [bit, name] : { std::pair{ kBodyAttack, "melee attack" }, std::pair{ kBodyKnock, "knocked" },
                                             std::pair{ kBodyStagger, "staggered" }, std::pair{ kBodyScripted, "scripted move" } })
                if (a_b & bit) t += t.empty() ? name : std::string(" + ") + name;
            return t;
        }
        const char* ModeName(std::uint32_t a_m) {
            constexpr const char* n[] = { "Free", "Stand", "GoTo", "Kite", "Disengage", "Path" };
            return a_m < std::size(n) ? n[a_m] : "?";
        }

        // ---- which node is THE Movement Selector ----
        void* ChildOf(const void* a_node, std::size_t a_i) {
            auto* const arr = At<void* const*>(a_node, kSelChildren);
            return arr ? arr[a_i] : nullptr;
        }
        bool Structural(const void* a_node) {
            if (Vt(a_node) != g_vtSel || At<std::uint32_t>(a_node, kSelCount) != kChildren) return false;
            for (std::size_t i = 0; i < kIdN; ++i) {
                const void* link = ChildOf(a_node, i);
                if (!link || Vt(link) != g_vtLink[i]) return false;
            }
            const void* wait = At<const void*>(ChildOf(a_node, kEssentialDown), kLinkChild);
            if (Vt(wait) != g_vtIdle || At<float>(wait, kIdleSeconds) != 10000.0f) return false;
            const void* ret = At<const void*>(ChildOf(a_node, kReturn), kLinkChild);
            if (Vt(ret) != g_vtLinkNode) return false;
            const char* tree = reinterpret_cast<const RE::BSFixedString*>(static_cast<const std::byte*>(ret) + kLinkNodeTree)->c_str();
            return tree && std::string_view(tree) == "ReturnToCombatArea";
        }
        bool IsMovementSelector(const void* a_node, void* a_thread) {
            if (a_node == g_moveSel.load(std::memory_order_acquire)) return true;
            if (!Structural(a_node)) {
                if (!g_moveSel.load(std::memory_order_relaxed) && !g_selRefused.load(std::memory_order_relaxed) &&
                    Vt(a_node) == g_vtSel && At<std::uint32_t>(a_node, kSelCount) == kChildren) {
                    const char* nm = reinterpret_cast<const RE::BSFixedString*>(static_cast<const std::byte*>(a_node) + kNodeName)->c_str();
                    if (nm && std::string_view(nm) == "Movement Selector" && !g_selRefused.exchange(true)) {
                        try {
                            spdlog::error("[move] a 10-child node named 'Movement Selector' is NOT the engine's (a child link or "
                                          "its node has a foreign class): another mod rebuilt the movement tree. Strict orders "
                                          "are not carried while no engine node is seen. (Logged once.)");
                        } catch (...) {
                        }
                    }
                }
                return false;
            }
            if (g_moveSel.exchange(const_cast<void*>(a_node), std::memory_order_acq_rel) == a_node) return true;
            const std::uint32_t n = g_selSeen.fetch_add(1, std::memory_order_relaxed) + 1;
            if (n <= 5) {
                RE::NiPointer<RE::Actor> actor;
                apmf::cbt::ResolveController(a_thread, actor);
                try {
                    spdlog::info("[move] Movement Selector identified (#{}): node {:p}, 10 children, first seen on actor 0x{} "
                                 "(principle 5).", n, a_node, Hex(actor ? actor->GetFormID() : 0));
                } catch (...) {
                }
            }
            return true;
        }

        // ---- the pick bracket ----
        struct Sel {
            void*      thread  = nullptr;
            void*      node    = nullptr;
            bool       ours    = false;
            bool       act     = false;   // the selector's act (it is entered), not its update
            bool       found   = false;   // Find ran
            bool       decided = false;
            Pick       pick    = Pick::kOrig;
            int        slot    = -1;
            RE::FormID fid     = 0;
        };
        thread_local Sel t_sel;

        struct Who {
            RE::CombatController*    ctl = nullptr;
            RE::NiPointer<RE::Actor> actor;
        };
        // The selector thread's own controller, [[thread+0x158]+0x20] (the read every leaf makes), and its attacker.
        Who WhoIs(void* a_thread) {
            Who   w;
            auto* ctl = apmf::cbt::ResolveController(a_thread, w.actor);
            void* own = a_thread ? reinterpret_cast<apmf::cbt::TreeControl*>(a_thread)->master_controller : nullptr;
            if (!ctl || !own || At<void*>(own, 0x20) != static_cast<void*>(ctl)) w.actor.reset();   // not a CombatController
            else w.ctl = reinterpret_cast<RE::CombatController*>(ctl);
            return w;
        }

        void Reset(Run& a_r, std::uint32_t a_serial, std::uint64_t a_now) {
            a_r.phase.store(APMF_API::kMovePhase_Pending, std::memory_order_relaxed);
            a_r.dist.store(-1.0f, std::memory_order_relaxed);
            a_r.phaseSinceMs.store(a_now, std::memory_order_relaxed);
            a_r.lastPickMs.store(a_now, std::memory_order_relaxed);
            for (auto* c : { &a_r.passed, &a_r.arrived, &a_r.displaced, &a_r.stand, &a_r.travel, &a_r.orig, &a_r.flee, &a_r.hide,
                             &a_r.down, &a_r.walkBacks, &a_r.lastPick, &a_r.denyOnly, &a_r.shortEnds, &a_r.shortStops, &a_r.shortHolds,
                             &a_r.blocked, &a_r.excused, &a_r.lastWhy, &a_r.blockN, &a_r.returnDone, &a_r.returnSeen, &a_r.lastBody,
                             &a_r.renew, &a_r.renewKind, &a_r.interrupts, &a_r.seenChain, &a_r.notWhy, &a_r.areaKind, &a_r.areaOwn, &a_r.areaActive,
                             &a_r.areaEnabled, &a_r.deadPicks, &a_r.picks })
                c->store(0, std::memory_order_relaxed);
            for (auto& m : a_r.blockMs) m.store(0, std::memory_order_relaxed);
            for (auto& d : a_r.blockDist) d.store(0.0f, std::memory_order_relaxed);
            a_r.retryAtMs.store(0, std::memory_order_relaxed);
            a_r.deadSinceMs.store(0, std::memory_order_relaxed);
            a_r.lastPrev.store(0, std::memory_order_relaxed);
            a_r.lastBlockDist.store(-1.0f, std::memory_order_relaxed);
            for (auto& p : a_r.phaseMs) p.store(0, std::memory_order_relaxed);
            a_r.maxStand.store(0.0f, std::memory_order_relaxed);
            a_r.arriveDist.store(-1.0f, std::memory_order_relaxed);
            a_r.walkBackMs.store(0, std::memory_order_relaxed);
            a_r.walkOpenMs.store(0, std::memory_order_relaxed);
            a_r.hurried.store(false, std::memory_order_relaxed);
            a_r.refDist.store(0.0f, std::memory_order_relaxed);
            a_r.stopError.store(0.0f, std::memory_order_relaxed);
            a_r.seenSerial.store(a_serial, std::memory_order_release);
        }

        // The actor's own combat thread (the pick, M3, the Essential Down seat): the runtime block belongs to `a_s`'s order from
        // here on. A new serial starts it over (Reset). H-M1 P-C: when `a_s` replaced in place an order of the same chain as
        // the one this block ran (SetMoveOrder, one or more times since this thread last looked: same slot, same actor, the
        // slot never cleared in between), movelogic::Renew decides from the old phase, the old last pick and whether the point
        // moved how the new one starts (kept Standing, or ONE Stand pick that interrupts a path to the old point). The decision
        // is read before Reset clears it.
        constexpr std::uint32_t kRenewKindFree = 4;   // Run::renewKind: a kMove_Free order took over in place (PollLines' line)
        void Begin(Run& a_r, const Snapshot& a_s, std::uint64_t a_now) {
            const std::uint32_t seen = a_r.seenSerial.load(std::memory_order_relaxed);
            if (seen == a_s.serial) return;
            const bool          inPlace  = a_s.chain != 0 && a_r.seenChain.load(std::memory_order_relaxed) == a_s.chain;
            const std::uint32_t prevPhase = a_r.phase.load(std::memory_order_relaxed);
            const std::uint32_t prevPick  = a_r.lastPick.load(std::memory_order_relaxed);
            const float         old[3]    = { a_r.tgt[0].load(std::memory_order_relaxed), a_r.tgt[1].load(std::memory_order_relaxed),
                                              a_r.tgt[2].load(std::memory_order_relaxed) };
            const bool          samePoint = std::memcmp(old, a_s.points[0].data(), sizeof(old)) == 0;
            const bool          prevFree  = a_r.seenMode.load(std::memory_order_relaxed) == APMF_API::kMove_Free;
            const bool          isFree    = a_s.mode == APMF_API::kMove_Free;   // nothing of ours runs under Free: no renewal
            const std::uint32_t rn        = isFree ? static_cast<std::uint32_t>(kRenewFresh) : Renew(inPlace, prevPhase, prevPick, samePoint, prevFree);
            Reset(a_r, a_s.serial, a_now);
            a_r.seenChain.store(a_s.chain, std::memory_order_relaxed);
            a_r.seenMode.store(a_s.mode, std::memory_order_relaxed);
            for (std::size_t k = 0; k < 3; ++k) a_r.tgt[k].store(a_s.points[0][k], std::memory_order_relaxed);
            a_r.renew.store(rn, std::memory_order_relaxed);
            // 0 = not in place; else Renewal + 1, or kRenewKindFree (the line)
            a_r.renewKind.store(!inPlace ? 0u : isFree ? kRenewKindFree : rn + 1, std::memory_order_relaxed);
        }

        // Book the time since the last pick to the phase it ran in, then move to `a_phase`.
        void Account(Run& a_r, std::uint32_t a_phase, std::uint64_t a_now) {
            const std::uint32_t was = a_r.phase.load(std::memory_order_relaxed);
            const std::uint64_t gap = std::min(a_now - std::min(a_now, a_r.lastPickMs.load(std::memory_order_relaxed)), MoveTuning::kPickGapMs);
            if (was < kPhases) a_r.phaseMs[was].fetch_add(gap, std::memory_order_relaxed);
            WalkBack w{ a_r.walkOpenMs.load(std::memory_order_relaxed), a_r.walkBackMs.load(std::memory_order_relaxed),
                        a_r.walkBacks.load(std::memory_order_relaxed) };
            w.Book(was, a_phase, gap);
            a_r.walkOpenMs.store(w.openMs, std::memory_order_relaxed);
            a_r.walkBackMs.store(w.doneMs, std::memory_order_relaxed);
            a_r.walkBacks.store(w.done, std::memory_order_relaxed);
            a_r.lastPickMs.store(a_now, std::memory_order_relaxed);
            if (was == a_phase) return;
            a_r.phase.store(a_phase, std::memory_order_relaxed);
            a_r.phaseSinceMs.store(a_now, std::memory_order_relaxed);
        }

        // The pure core's copy of the runtime block, and back (the actor's own combat thread: the pick and M3).
        Runtime LoadRt(const Run& a_r) {
            Runtime rt;
            rt.phase          = a_r.phase.load(std::memory_order_relaxed);
            rt.arrivedCount   = a_r.arrived.load(std::memory_order_relaxed);
            rt.displacedCount = a_r.displaced.load(std::memory_order_relaxed);
            rt.phaseSinceMs   = a_r.phaseSinceMs.load(std::memory_order_relaxed);
            rt.shortEnds      = a_r.shortEnds.load(std::memory_order_relaxed);
            rt.refDist        = a_r.refDist.load(std::memory_order_relaxed);
            rt.stopError      = a_r.stopError.load(std::memory_order_relaxed);
            rt.shortStops     = a_r.shortStops.load(std::memory_order_relaxed);
            rt.shortHolds     = a_r.shortHolds.load(std::memory_order_relaxed);
            rt.retryAtMs      = a_r.retryAtMs.load(std::memory_order_relaxed);
            rt.blockedCount   = a_r.blocked.load(std::memory_order_relaxed);
            rt.excusedBlocks  = a_r.excused.load(std::memory_order_relaxed);
            rt.lastBlockWhy   = a_r.lastWhy.load(std::memory_order_relaxed);
            rt.blockN         = std::min(a_r.blockN.load(std::memory_order_relaxed), MoveTuning::kBlocksToUnreachable);
            rt.renew          = a_r.renew.load(std::memory_order_relaxed);
            rt.interrupts     = a_r.interrupts.load(std::memory_order_relaxed);
            for (std::size_t i = 0; i < rt.blockMs.size(); ++i) {
                rt.blockMs[i]   = a_r.blockMs[i].load(std::memory_order_relaxed);
                rt.blockDist[i] = a_r.blockDist[i].load(std::memory_order_relaxed);
            }
            return rt;
        }
        // Everything but the phase (Account moves it, with the time booked to the old one).
        void StoreRt(Run& a_r, const Runtime& a_rt) {
            a_r.arrived.store(a_rt.arrivedCount, std::memory_order_relaxed);
            a_r.displaced.store(a_rt.displacedCount, std::memory_order_relaxed);
            a_r.shortEnds.store(a_rt.shortEnds, std::memory_order_relaxed);
            a_r.refDist.store(a_rt.refDist, std::memory_order_relaxed);
            a_r.stopError.store(a_rt.stopError, std::memory_order_relaxed);
            a_r.shortStops.store(a_rt.shortStops, std::memory_order_relaxed);
            a_r.shortHolds.store(a_rt.shortHolds, std::memory_order_relaxed);
            a_r.retryAtMs.store(a_rt.retryAtMs, std::memory_order_relaxed);
            a_r.excused.store(a_rt.excusedBlocks, std::memory_order_relaxed);
            a_r.lastWhy.store(a_rt.lastBlockWhy, std::memory_order_relaxed);
            a_r.blockN.store(a_rt.blockN, std::memory_order_relaxed);
            a_r.renew.store(a_rt.renew, std::memory_order_relaxed);
            a_r.interrupts.store(a_rt.interrupts, std::memory_order_relaxed);
            for (std::size_t i = 0; i < a_rt.blockMs.size(); ++i) {
                a_r.blockMs[i].store(a_rt.blockMs[i], std::memory_order_relaxed);
                a_r.blockDist[i].store(a_rt.blockDist[i], std::memory_order_relaxed);
            }
            a_r.blocked.store(a_rt.blockedCount, std::memory_order_release);   // last: the game thread's line trigger
        }

        // His body right now (the excuse of a block). The actor's own combat thread: ActorState reads plus the game thread's
        // bAnimationDriven mirror.
        std::uint32_t BodyNow(const RE::Actor* a_actor, std::size_t a_slot) {
            const auto* st = a_actor ? a_actor->AsActorState() : nullptr;
            return BodyBits(st ? static_cast<std::uint32_t>(st->GetAttackState()) : 0u,
                            st ? static_cast<std::uint32_t>(st->GetKnockState()) : 0u, st && st->actorState2.staggered,
                            g_anim[a_slot].load(std::memory_order_relaxed));
        }

        // Find the order of the actor this bracket belongs to (once per bracket).
        bool Find(Who* a_who) {
            if (!t_sel.found) {
                t_sel.found   = true;
                const Who w   = WhoIs(t_sel.thread);
                t_sel.fid     = w.actor ? w.actor->GetFormID() : 0;
                t_sel.slot    = w.ctl ? FindSlot(t_sel.fid) : -1;
                if (a_who) *a_who = w;
            } else if (a_who && t_sel.slot >= 0) {
                *a_who = WhoIs(t_sel.thread);
            }
            return t_sel.slot >= 0;
        }

        void NoteDead(Run& a_r, NotWhy a_why, std::uint64_t a_now) {
            DeadRun d{ a_r.deadSinceMs.load(std::memory_order_relaxed), a_r.deadPicks.load(std::memory_order_relaxed) };
            d.Pick(a_why, a_now);
            a_r.deadSinceMs.store(d.sinceMs, std::memory_order_relaxed);
            a_r.deadPicks.store(d.picks, std::memory_order_release);
        }

        // One uncarried pick's reason, from his areas as they are now (reads only; his own combat thread). A pick the engine was
        // passed is not judged: the order never overrides those children.
        void NoteWhyNot(Run& a_r, bool a_passed, RE::CombatController* a_ctl, apmf::movelogic::Rank a_rank, std::uint64_t a_now) {
            const AreaFacts f   = a_passed ? AreaFacts{} : apmf::combatapproach::FactsOf(a_ctl);
            const NotWhy    why = a_passed ? NotWhy::kNone : WhyNot(f, a_rank);
            a_r.areaKind.store(static_cast<std::uint32_t>(f.current), std::memory_order_relaxed);
            a_r.areaPrio.store(f.priority, std::memory_order_relaxed);
            a_r.areaOwn.store(f.own ? 1u : 0u, std::memory_order_relaxed);
            a_r.areaActive.store(f.ownActive, std::memory_order_relaxed);
            a_r.areaEnabled.store(f.ownEnabled, std::memory_order_relaxed);
            NoteDead(a_r, why, a_now);   // before the reason: whoever reads the reason (GetState) sees its run's start
            a_r.notWhy.store(static_cast<std::uint32_t>(why), std::memory_order_release);
        }

        Pick DecideNow() {
            Who who;
            if (!Find(&who) || !who.ctl || !who.actor) return Pick::kOrig;
            Snapshot s;
            if (!g_slots[static_cast<std::size_t>(t_sel.slot)].Read(t_sel.fid, s)) {
                NotePick(t_sel.fid, nullptr, false, false, apmf::combatapproach::WorldMs());
                t_readBusy.fetch_add(1, std::memory_order_relaxed);
                return Pick::kOrig;
            }
            // H-M1 P-C: kMove_Free (marth 2026-12-08: "Free at the new spot") answers the engine's own value at every seat but
            // Flee and Hide, which it refuses as a strict order does (marth 2026-12-08: "Not the engines, yes to sentient AI or
            // Gambits"; carried: Pick::kDenyOnly, uncarried: Uncarried as the strict modes, so no pick lets them through while
            // the order is in force). It runs Begin and keeps the phase
            // (movelogic::FreeStep), so GetMoveOrderState says where he is against the leash and a later order knows it
            // followed a Free one.
            const bool isFree = s.mode == APMF_API::kMove_Free;
            if (!Strict(s.mode) && !isFree) return Pick::kOrig;
            Run&                r   = g_run[static_cast<std::size_t>(t_sel.slot)];
            const std::uint64_t now = apmf::combatapproach::WorldMs();
            Begin(r, s, now);
            r.picks.fetch_add(1, std::memory_order_relaxed);

            // The engine's own answers that an order never overrides (asked through their own nodes, so hooks compose).
            std::uint32_t passed = 0;
            for (const auto& a : kAskChildren) {
                void* const link = ChildOf(t_sel.node, a.child);
                const auto  fn   = reinterpret_cast<Value_t>((*reinterpret_cast<std::uintptr_t**>(link))[kSlotValue]);
                if (fn(link) != 0) passed |= a.bit;
            }
            r.passed.store(passed, std::memory_order_relaxed);

            // Travel is the engine's path to ITS CURRENT area's centre: only while that is this order's target.
            const auto& tgt = s.points[0];   // Path's waypoint is P-D
            for (std::size_t k = 0; k < 3; ++k) r.tgt[k].store(tgt[k], std::memory_order_relaxed);   // a ch.23 clamp moves it in the order
            using apmf::combatapproach::Carry;
            // CarryOf is a pure read, made on a passed pick too: a higher-priority area current under a passed Flight / Exit
            // Water stays kOutranked, so the "not in force" gate below sees it on every pick (review free-flee-hole F2).
            Carry carry = apmf::movelogic::PickCarry(apmf::combatapproach::CarryOf(who.ctl, tgt.data(), s.leashR), passed != 0);
            // H-M1 P-C (hm1-seat-brief 4.2 step 4): his standard area is current, active and enabled but does not carry the
            // target yet (a new order, a re-point, the first pick before S1's next update): carry it NOW, S1's own steps
            // without the engine update (CarryNow), and test again. Never travel on an area that does not carry exactly the
            // target: the return leaf would path to another centre.
            // Free never travels: it waits for S1 (HurryArea below), as any plain ch.24 area.
            if (carry == Carry::kNot && !passed && !isFree && apmf::combatapproach::CarryNow(who.ctl, who.actor.get())) {
                t_carryNow.fetch_add(1, std::memory_order_relaxed);
                carry = apmf::combatapproach::CarryOf(who.ctl, tgt.data(), s.leashR);
                if (carry != Carry::kCarried) t_carryMiss.fetch_add(1, std::memory_order_relaxed);
                else if (!g_carrySeen.load(std::memory_order_relaxed) && !g_carrySeen.exchange(true)) {
                    try {
                        spdlog::info("[move] seat OBSERVED: CarryNow put the order's point on 0x{}'s current area inside the pick "
                                     "(first of the session; principle 5).", Hex(t_sel.fid));
                    } catch (...) {
                    }
                }
            }
            if (carry != Carry::kCarried) {
                NotePick(t_sel.fid, nullptr, false, false, now);
                NoteWhyNot(r, passed != 0, who.ctl, static_cast<apmf::movelogic::Rank>(s.rank), now);
                if (carry == Carry::kNot && !passed && !r.hurried.load(std::memory_order_relaxed) && apmf::combatapproach::HurryArea(who.ctl))
                    r.hurried.store(true, std::memory_order_relaxed);
                Account(r, passed || carry == Carry::kOutranked ? APMF_API::kMovePhase_Yielded : APMF_API::kMovePhase_NotCarried, now);
                r.orig.fetch_add(1, std::memory_order_relaxed);
                t_orig.fetch_add(1, std::memory_order_relaxed);
                // Every mode, Free included (marth 2026-12-08: "Not the engines"): the engine's Flee / Hide are refused on this
                // pick whatever made it uncarried (a passed Flight / Exit Water included: Exit Water is asked after them), unless
                // the order is not in force (a higher-priority area, or Harbinger 1b stood the claim down). A NEW order is
                // refused from its first pick: before S1's first verdict the rank is kUnjudged, which refuses (marth 2026-12-08).
                const Pick  none = Uncarried(carry == Carry::kOutranked, static_cast<apmf::movelogic::Rank>(s.rank));
                if (none == Pick::kDenyOnly) {
                    r.denyOnly.fetch_add(1, std::memory_order_relaxed);
                    t_denyOnly.fetch_add(1, std::memory_order_relaxed);
                }
                r.lastPick.store(static_cast<std::uint32_t>(none), std::memory_order_relaxed);
                return none;
            }

            NoteDead(r, NotWhy::kNone, now);   // carried
            const auto& p  = who.actor->data.location;
            const float dx = p.x - tgt[0], dy = p.y - tgt[1], dz = p.z - tgt[2];
            const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            Runtime             rt  = LoadRt(r);
            if (isFree) {   // carried: where he is against the leash; nothing of ours moves him; Flee and Hide refused
                const Pick free = FreeStep(Order{ s.mode, s.flags, s.leashR, s.arriveR }, rt, dist, now);
                r.lastPick.store(static_cast<std::uint32_t>(free), std::memory_order_relaxed);
                StoreRt(r, rt);
                r.dist.store(dist, std::memory_order_relaxed);
                Account(r, rt.phase, now);
                NotePick(t_sel.fid, nullptr, false, false, now);
                r.orig.fetch_add(1, std::memory_order_relaxed);
                t_orig.fetch_add(1, std::memory_order_relaxed);
                return free;
            }
            const std::uint32_t was = rt.phase;
            // H-M1 P-B: a return path that ENDED (status 0 / 4) since the last pick, as M3 saw it. A failed one is a block,
            // never an end (P-A asked the selector's act, which a failure re-enters too). Only after our Travel pick
            // (ReturnEnded): an end M3 counted during an uncarried stretch was the engine's own path, and the copy catches up
            // here either way (review F1 of c476a91). THREADING: the actor's own combat thread reads lastPick / returnDone and
            // exchanges returnSeen; M3 (returnDone) and the picks (lastPick) run on that same thread.
            const std::uint32_t done  = r.returnDone.load(std::memory_order_relaxed);
            const std::uint32_t seen  = r.returnSeen.exchange(done, std::memory_order_relaxed);
            const bool          ended = ReturnEnded(seen, done, r.lastPick.load(std::memory_order_relaxed));
            const std::uint32_t body  = BodyNow(who.actor.get(), static_cast<std::size_t>(t_sel.slot));
            const std::uint32_t blockedBefore = rt.blockedCount + rt.excusedBlocks;
            const std::uint32_t interruptsBefore = rt.interrupts;
            const Pick          pick  = Step(Order{ s.mode, s.flags, s.leashR, s.arriveR }, rt, dist, now, ended, body != 0);
            r.lastPick.store(static_cast<std::uint32_t>(pick), std::memory_order_relaxed);
            if (rt.interrupts != interruptsBefore) {   // H-M1 P-C: the one Stand pick of a re-point in flight
                t_interrupt.fetch_add(1, std::memory_order_relaxed);
                if (!g_interruptSeen.load(std::memory_order_relaxed) && !g_interruptSeen.exchange(true)) {
                    try {
                        spdlog::info("[move] seat OBSERVED: a re-point in flight answered Stand for ONE pick for 0x{} (it interrupts "
                                     "the path to the old point; the next pick travels; first of the session).", Hex(t_sel.fid));
                    } catch (...) {
                    }
                }
            }
            if (rt.blockedCount + rt.excusedBlocks != blockedBefore) {   // a short path outside the leash
                r.lastPrev.store(4, std::memory_order_relaxed);
                r.lastBody.store(body, std::memory_order_relaxed);
                r.lastBlockDist.store(dist, std::memory_order_relaxed);
            }
            StoreRt(r, rt);
            r.dist.store(dist, std::memory_order_relaxed);
            if (was == APMF_API::kMovePhase_Standing) r.maxStand.store(std::max(r.maxStand.load(std::memory_order_relaxed), dist), std::memory_order_relaxed);
            if (was != APMF_API::kMovePhase_Standing && rt.phase == APMF_API::kMovePhase_Standing) r.arriveDist.store(dist, std::memory_order_relaxed);
            Account(r, rt.phase, now);
            NotePick(t_sel.fid, who.actor.get(),
                     pick == Pick::kTravel || HoldsBlocked(rt.phase == APMF_API::kMovePhase_Blocked, dist, s.leashR),
                     rt.phase == APMF_API::kMovePhase_Standing, now, FinishingSwing(body));
            switch (pick) {
            case Pick::kStand:  r.stand.fetch_add(1, std::memory_order_relaxed);  t_stand.fetch_add(1, std::memory_order_relaxed);  break;
            case Pick::kTravel: r.travel.fetch_add(1, std::memory_order_relaxed); t_travel.fetch_add(1, std::memory_order_relaxed); break;
            default:            r.orig.fetch_add(1, std::memory_order_relaxed);   t_orig.fetch_add(1, std::memory_order_relaxed);   break;
            }
            return pick;
        }
        Pick Decide() {
            if (!t_sel.decided) {
                t_sel.decided = true;   // first: the questions DecideNow puts to other children are never re-entered
                t_sel.pick    = DecideNow();
            }
            return t_sel.pick;
        }

        void Forced(std::size_t a_child, const char* a_what) {
            if (g_obsForced[a_child].load(std::memory_order_relaxed) || g_obsForced[a_child].exchange(true)) return;
            try {
                spdlog::info("[move] seat OBSERVED: child {} ({}) forced {} for 0x{} (first of the session; principle 5).", a_child,
                             kChildName[a_child], a_what, Hex(t_sel.fid));
            } catch (...) {
            }
        }

        template <std::size_t I>
        std::uint32_t ValueThunk(void* a_link) {
            if (!a_link || Vt(a_link) != g_vtLink[I]) {   // foreign object: the benign default (#17)
                t_foreign.fetch_add(1, std::memory_order_relaxed);
                return 0;
            }
            const std::uint32_t a = reinterpret_cast<Value_t>(g_origValue[I])(a_link);
            if (!t_sel.ours || a_link != ChildOf(t_sel.node, I)) return a;
            if constexpr (I == kEssentialDown) {
                if (a != 0) {   // really down: the engine's own wait
                    if (Find(nullptr)) {
                        Run&       r   = g_run[static_cast<std::size_t>(t_sel.slot)];
                        const auto now = apmf::combatapproach::WorldMs();
                        Snapshot   s;
                        if (!g_slots[static_cast<std::size_t>(t_sel.slot)].Read(t_sel.fid, s)) return a;
                        Begin(r, s, now);
                        r.passed.store(APMF_API::kMovePass_EssentialDown, std::memory_order_relaxed);
                        r.down.fetch_add(1, std::memory_order_relaxed);
                        NotePick(t_sel.fid, nullptr, false, false, now);
                        Account(r, APMF_API::kMovePhase_Yielded, now);
                        r.lastPick.store(static_cast<std::uint32_t>(Pick::kOrig), std::memory_order_relaxed);
                    }
                    return a;
                }
                if (Decide() != Pick::kStand) return 0;
                Forced(I, "YES (stand)");
                return 1;
            } else if constexpr (I == kReturn) {
                if (Decide() != Pick::kTravel) return a;
                Forced(I, "YES (travel)");
                return 1;
            } else {
                const std::uint32_t ans = FleeHideAnswer(Decide(), a);
                if (ans == a) return a;   // kOrig, or the engine said no anyway
                Run& r = g_run[static_cast<std::size_t>(t_sel.slot)];   // refused: the engine said yes
                (I == kFlee ? r.flee : r.hide).fetch_add(1, std::memory_order_relaxed);
                (I == kFlee ? t_flee : t_hide).fetch_add(1, std::memory_order_relaxed);
                Forced(I, "NO (the order beats it)");
                return ans;
            }
        }

        template <class F>
        void Bracket(void* a_node, void* a_thread, bool a_act, F a_call) {
            const Sel saved = t_sel;
            t_sel           = Sel{};
            t_sel.thread    = a_thread;
            t_sel.node      = a_node;
            t_sel.act       = a_act;
            t_sel.ours      = a_thread && IsMovementSelector(a_node, a_thread);
            if (t_sel.ours) t_brackets.fetch_add(1, std::memory_order_relaxed);
            a_call();
            t_sel = saved;
        }
        void* SelActThunk(void* a_node, void* a_thread) {
            const auto orig = reinterpret_cast<apmf::cbt::Act_t>(g_origAct);
            if (Vt(a_node) != g_vtSel) {   // foreign object: no original to recover
                t_foreign.fetch_add(1, std::memory_order_relaxed);
                return a_thread;
            }
            if (g_strictLive.load(std::memory_order_relaxed) == 0) return orig(a_node, a_thread);
            void* ret = nullptr;
            Bracket(a_node, a_thread, true, [&] { ret = orig(a_node, a_thread); });
            return ret;
        }
        void SelUpdateThunk(void* a_node, void* a_thread) {
            const auto orig = reinterpret_cast<apmf::cbt::Update_t>(g_origUpdate);
            if (Vt(a_node) != g_vtSel) {
                t_foreign.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            if (g_strictLive.load(std::memory_order_relaxed) == 0) return orig(a_node, a_thread);
            Bracket(a_node, a_thread, false, [&] { orig(a_node, a_thread); });
        }

        // Move the phase outside a pick (M3): no time is booked (the next pick books its gap to the new phase), and a return
        // that ends here is unfinished (movelogic::WalkBack keeps no open time for it).
        void PhaseNoPick(Run& a_r, std::uint32_t a_phase, std::uint64_t a_now) {
            const std::uint32_t was = a_r.phase.load(std::memory_order_relaxed);
            if (was == a_phase) return;
            if (was == APMF_API::kMovePhase_Returning) a_r.walkOpenMs.store(0, std::memory_order_relaxed);
            a_r.phase.store(a_phase, std::memory_order_relaxed);
            a_r.phaseSinceMs.store(a_now, std::memory_order_relaxed);
        }

        // ---- M3 (H-M1 P-B): the Return To Combat Area leaf's update (0x04), CHAINING over whatever holds the slot ----
        // Offsets (core/MoveProbe.cpp P2, read on all three builds): the leaf's frame = [thread+0x00] + dword [thread+0x120],
        // frame +0x00 CombatPath*, +0x08 the area; path +0x14 status, +0x18 the status its last update entered with. After
        // the leaf's own update: status 0 / 4 = his path ENDED (the short stop reads it), status 5 = it FAILED and the leaf
        // switched the area off (`mov byte [area+0x2C],0`, AE 0x8AD2F2 / SE 0x81040A / 1.7.104 0x8C2862), then SetFailed and
        // Ascend (thread words only: the frame is still there). On a strict actor's area that ch.24 carries this write is a
        // competing source on the claimed facet: M3 puts the byte back (the deny, on the actor's own thread, the only one that
        // writes an area), and the failure becomes a BLOCK of the order (movelogic::Block: back-off, excused, Unreachable).
        // Nothing else is touched: the leaf still fails, the selector re-picks by its own rules.
        // THE TAIL (2026-12-22): the same write by a leaf that set out for a bound whose claim is over since is denied too
        // (combatapproach::TailEnded), after the strict order's own handling, which records the block. Also under a NEW order whose
        // area was not carried yet: the leaf of the old one is still running then.
        // THREADING: the actor's own combat thread. Slot seqlock read, runtime block atomics (one actor, one job), and only on
        // a status 5 of a strict actor the shared g_areaMx inside combatapproach::RepairActive. No log but two one-time lines.
        // One failed path back, from M3 (his own combat thread): the engine's reason and both ends, one line per actor per
        // MoveTuning::kFailLineMs, and the ends kept for the game thread's navmesh line (PollLines).
        void NoteFailedPath(RE::Actor* a_actor, RE::FormID a_fid, const void* a_path, std::int32_t a_prev, float a_dist, std::uint32_t a_body,
                            Run& a_r) {
            const auto f  = apmf::moveprobe::events::ReadFailed(a_actor, a_path);
            const auto p  = a_actor->GetPosition();
            const std::array<float, 6> at{ p.x, p.y, p.z, f.request ? f.goal.x : a_r.tgt[0].load(), f.request ? f.goal.y : a_r.tgt[1].load(),
                                           f.request ? f.goal.z : a_r.tgt[2].load() };
            for (std::size_t i = 0; i < at.size(); ++i) a_r.failAt[i].store(at[i], std::memory_order_relaxed);
            a_r.failN.fetch_add(1, std::memory_order_release);
            try {
                if (!apmf::facetattr::LineDue(apmf::sources::Facet::kCombatAction, a_fid, 24u << 8 | 7u, MoveTuning::kFailLineMs)) return;
                const auto end = [](const auto& a_v, std::uint16_t a_tri) {
                    return fmt::format("{:.0f},{:.0f},{:.0f} ({})", a_v.x, a_v.y, a_v.z,
                                       a_tri == 0xFFFF ? std::string{ "no navmesh triangle named" } : fmt::format("navmesh triangle {}", a_tri));
                };
                spdlog::info("[move] 0x{} PATH BACK FAILED: {} (status 5, entered as {}); the engine: {}; {}; he is at {:.0f},{:.0f},{:.0f}, "
                             "{:.0f} from the point, body {}. At most once per {} s per actor.", Hex(a_fid),
                             a_prev == 1   ? "the path he was on was asked for again and none came"
                             : a_prev == 2 || a_prev == 3 ? "a path he was walking was lost"
                             : a_prev == 6 ? "the first path could not be built"
                                           : "an entry status that was never seen",
                             a_prev, f.answer,
                             f.request ? fmt::format("asked from {} to {}", end(f.start, f.startTri), end(f.goal, f.goalTri))
                                       : std::string{ "the path holds no request to read" },
                             p.x, p.y, p.z, a_dist, BodyText(a_body), MoveTuning::kFailLineMs / 1000);
            } catch (...) {
            }
        }

        void ReturnUpdateThunk(void* a_this, void* a_thread) {
            if (Vt(a_this) != g_vtReturnLeaf) {   // foreign object: no original to recover
                t_foreign.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            const auto orig = reinterpret_cast<apmf::cbt::Update_t>(g_origReturn);
            // The tail is opened before the order's slot is cleared (channels/CombatApproach.cpp OpenTail; Clear releases, this acquires).
            const bool strictLive = g_strictLive.load(std::memory_order_acquire) != 0;
            if ((!strictLive && !apmf::combatapproach::AnyTail()) || !a_thread) return orig(a_this, a_thread);
            const std::uint32_t frameOff = At<std::uint32_t>(a_thread, 0x120);
            const std::byte*    data     = At<const std::byte*>(a_thread, 0x00);
            void* const         area     = data ? At<void*>(data + frameOff, 0x08) : nullptr;
            const int           wasActive = apmf::combatapproach::ActiveByte(area);   // -1: not a standard area, nothing read

            orig(a_this, a_thread);

            if (strictLive) t_m3Calls.fetch_add(1, std::memory_order_relaxed);
            if (!data) return;
            if (At<std::uint32_t>(a_thread, 0x120) != frameOff || At<const std::byte*>(a_thread, 0x00) != data) {
                t_m3Anomaly.fetch_add(1, std::memory_order_relaxed);   // the probe's rule: a moved frame is not read
                return;
            }
            const void* path = At<const void*>(data + frameOff, 0x00);
            if (!path) return;
            const auto status = At<std::int32_t>(path, 0x14);
            if (status != 0 && status != 4 && status != 5) return;   // still requested / following / waiting
            const Who who = WhoIs(a_thread);
            if (!who.ctl || !who.actor) return;
            const RE::FormID fid = who.actor->GetFormID();
            const int        i   = FindSlot(fid);
            Snapshot         s;
            const auto       tail = [&] { return apmf::combatapproach::TailEnded(who.ctl, area, fid, status, wasActive); };
            if (i < 0 || !g_slots[static_cast<std::size_t>(i)].Read(fid, s) || !Strict(s.mode)) {
                if (!tail() && status == 5 && strictLive) t_m3NotOurs.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            const auto k   = static_cast<std::size_t>(i);
            Run&       r   = g_run[k];
            const auto now = apmf::combatapproach::WorldMs();
            Begin(r, s, now);
            if (!g_m3Seen.load(std::memory_order_relaxed) && !g_m3Seen.exchange(true)) {
                try {
                    spdlog::info("[move] seat OBSERVED: M3 (Return To Combat Area update) saw a path of 0x{} end with status {} under "
                                 "a live order (first of the session; principle 5).", Hex(fid), status);
                } catch (...) {
                }
            }
            if (status != 5) {
                tail();   // the leaf is over
                r.returnDone.fetch_add(1, std::memory_order_relaxed);
                t_m3Done.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            t_m3Fail.fetch_add(1, std::memory_order_relaxed);
            // Ours only when THIS update switched off the area ch.24 carries for him (wasActive 1, now 0, S1's record).
            if (wasActive != 1 || apmf::combatapproach::ActiveByte(area) != 0 || !apmf::combatapproach::RepairActive(area, fid)) {
                if (!tail()) t_m3NotOurs.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            tail();   // the leaf is over (the byte is back already: nothing more to write)
            t_m3Repaired.fetch_add(1, std::memory_order_relaxed);
            // The deny above stands for any failure on the area ch.24 carries; the BLOCK is the order's only when the failed
            // path was our Travel's (TravelOwned, review F1 of c476a91). THREADING: lastPick is written by the picks on this
            // same combat thread.
            if (!TravelOwned(r.lastPick.load(std::memory_order_relaxed))) {
                t_m3Untravelled.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            const auto&  tgt  = s.points[0];
            const auto&  p    = who.actor->data.location;
            const float  dx = p.x - tgt[0], dy = p.y - tgt[1], dz = p.z - tgt[2];
            const float  dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            const auto   prev = At<std::int32_t>(path, 0x18);
            const std::uint32_t body = BodyNow(who.actor.get(), k);
            Runtime rt = LoadRt(r);
            Block(rt, dist, now, FailWhy(prev), body != 0);
            if (body != 0) t_m3Excused.fetch_add(1, std::memory_order_relaxed);
            r.lastPrev.store(prev, std::memory_order_relaxed);
            r.lastBody.store(body, std::memory_order_relaxed);
            r.lastBlockDist.store(dist, std::memory_order_relaxed);
            r.dist.store(dist, std::memory_order_relaxed);
            PhaseNoPick(r, rt.phase, now);
            StoreRt(r, rt);
            NoteFailedPath(who.actor.get(), fid, path, prev, dist, body, r);
            if (!g_m3RepairSeen.load(std::memory_order_relaxed) && !g_m3RepairSeen.exchange(true)) {
                try {
                    spdlog::info("[move] seat OBSERVED: M3 put back the combat area the engine's failed return path switched off, "
                                 "for 0x{} (path status 5 entered as {}; first of the session; principle 5).", Hex(fid), prev);
                } catch (...) {
                }
            }
        }

        // ---- install guards ----
        constexpr std::uint8_t kActAE[]    = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57,
                                               0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0xFA, 0x48, 0x8B, 0xD9 };
        constexpr std::uint8_t kActSE[]    = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0xDA, 0x4C, 0x8D, 0x41, 0x28, 0x48, 0x8B, 0xCB };
        constexpr std::uint8_t kUpdateAE[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0x0D };
        constexpr std::uint8_t kUpdateSE[] = { 0x8B, 0x8A, 0x20, 0x01, 0x00, 0x00, 0x48, 0x03, 0x0A, 0xE9 };
        constexpr std::uint8_t kForward[]  = { 0x48, 0x8B, 0x49, 0x28, 0x48, 0x8B, 0x01, 0x48, 0xFF, 0x60, 0x10 };

        // The slot's CURRENT target is in the game's code and starts with these bytes: the engine's own function, not
        // replaced by anybody (a replaced slot refuses the facet, it is never chained blind).
        bool EngineTarget(std::uintptr_t a_vt, std::size_t a_slot, std::span<const std::uint8_t> a_head, const char* a_what) {
            const auto t    = *reinterpret_cast<const std::uintptr_t*>(a_vt + sizeof(void*) * a_slot);
            const auto text = REL::Module::get().segment(REL::Segment::textx);
            const bool in   = t >= text.address() && t + 32 < text.address() + text.size();
            if (in && std::equal(a_head.begin(), a_head.end(), reinterpret_cast<const std::uint8_t*>(t))) return true;
            spdlog::error("[move] {} slot 0x{:X} does not hold the engine's own function ({}): refused.", a_what, a_slot,
                          in ? "its first bytes differ" : "another module replaced it");
            return false;
        }

        void Refuse(const char* a_why, bool a_error) {
            g_why.store(a_why, std::memory_order_release);
            spdlog::log(a_error ? spdlog::level::err : spdlog::level::warn,
                        "[move] strict movement orders NOT SERVED -- {}. kApproach_Strict claims are REFUSED (plain ch.24 claims "
                        "are not affected).", a_why);
        }

        template <std::size_t I>
        bool InstallValue(REL::VariantID a_id, const void* a_td) {
            std::unordered_map<std::uintptr_t, std::uintptr_t> o;
            // The original is stored BEFORE the write: another thread may ask the link the instant it lands.
            g_origValue[I] = *reinterpret_cast<const std::uintptr_t*>(g_vtLink[I] + sizeof(void*) * kSlotValue);
            const std::array<REL::VariantID, 1> one{ a_id };
            return allowance::InstallOnVtables(one, kSlotValue, &ValueThunk<I>, a_td, "moveorder-value", o) == 1;
        }

    }

    void Install() {
        if (REL::Module::IsVR()) return Refuse("VR runtime (the seats are verified on 1.6.1170, 1.6.1179, 1.5.97 and 1.7.104 only)", false);
        if (!allowance::RuntimeSupported())
            return Refuse("runtime is not exactly 1.6.1170, 1.6.1179, 1.5.97 or 1.7.104 (the seats are verified on those four only)", false);
        if (GetPrivateProfileIntA("MoveOrder", "bStrictOrders", 1, kIni) == 0)
            return Refuse("[MoveOrder] bStrictOrders=0 in Data/SKSE/Plugins/APMF.ini", false);

        // SE id, AE id (1.7.104 resolves the AE id through the fork's table; the pinned fork 961e880a carries all).
        const std::array<REL::VariantID, kIdN> linkId{ {
            REL::VariantID(266897, 213963, 0), REL::VariantID(266898, 213965, 0), REL::VariantID(266899, 213967, 0),
            REL::VariantID(266656, 213655, 0), REL::VariantID(266900, 213969, 0), REL::VariantID(266901, 213971, 0) } };
        REL::VariantID selId{}, idleId{}, returnLeafId{};
        for (const auto& l : apmf::cbt::kLeaves)
            if (std::string_view(l.name) == "CombatBehaviorReturnToCombatArea") returnLeafId = l.vtbl;
        for (const auto& l : apmf::cbt::kParamLeaves) {
            if (std::string_view(l.name) == "CombatBehaviorDynamicSelector_ConditionalChildSelector<float>") selId = l.vtbl;
            if (std::string_view(l.name) == "CombatBehaviorIdle<float>") idleId = l.vtbl;
        }
        static_assert(apmf::combatapproach::kPointCoordBound == kCoordBound);

        // VERIFY EVERYTHING BEFORE WRITING ANYTHING.
        REL::Relocation<void*> td{ apmf::cbt::RTTI_CombatBehaviorTreeNode };
        bool ok = allowance::SeatVerified(reinterpret_cast<std::uintptr_t>(td.get()), "MoveOrder RTTI base");
        auto row = [&](const REL::VariantID& a_id, std::uintptr_t& a_out, const char* a_name) {
            a_out = REL::Relocation<std::uintptr_t>{ a_id }.address();
            if (!allowance::SeatVerified(a_out, a_name)) { ok = false; return; }
            if (!allowance::DerivesFrom(a_out, td.get())) {
                spdlog::error("[move] {} does not derive CombatBehaviorTreeNode: refused.", a_name);
                ok = false;
            }
        };
        row(selId, g_vtSel, "MoveOrder.Selector (0x02 / 0x04)");
        row(idleId, g_vtIdle, "MoveOrder.Idle<float> (identity)");
        row(RE::VTABLE_CombatBehaviorTreeLinkNode[0], g_vtLinkNode, "MoveOrder.LinkNode (identity)");
        // M3 (P-B): the leaf's vtable row is the one core/MoveProbe.cpp's P2 seat verifies (slot 0x04 already listed). No
        // byte guard: M3 chains over whatever holds the slot, its guards are the row, the RTTI walk, the frame-offset check
        // and the standard-area vtable before any area byte is read or written.
        row(returnLeafId, g_vtReturnLeaf, "MoveOrder.M3 ReturnToCombatArea.Update(0x04)");
        constexpr std::array<const char*, kIdN> rowName{ "MoveOrder.Link.EssentialDown", "MoveOrder.Link.Flight (identity)",
                                                         "MoveOrder.Link.Flee", "MoveOrder.Link.Hide", "MoveOrder.Link.Return",
                                                         "MoveOrder.Link.ExitWater (identity)" };
        for (std::size_t i = 0; i < kIdN; ++i) row(linkId[i], g_vtLink[i], rowName[i]);
        if (!ok) return Refuse("the address self-check refused a row (listed above)", true);

        const bool se = REL::Module::IsExactly(SKSE::RUNTIME_SSE_1_5_97);
        ok = EngineTarget(g_vtSel, 0x02, se ? std::span<const std::uint8_t>(kActSE) : std::span<const std::uint8_t>(kActAE), "the selector vtable");
        ok = EngineTarget(g_vtSel, 0x04, se ? std::span<const std::uint8_t>(kUpdateSE) : std::span<const std::uint8_t>(kUpdateAE), "the selector vtable") && ok;
        for (const auto i : kValueSeats) {
            ok = EngineTarget(g_vtLink[i], 0x02, kForward, kChildName[i]) && ok;     // link +0x28 is the child
            ok = EngineTarget(g_vtLink[i], kSlotValue, {}, kChildName[i]) && ok;     // in the game's own code
        }
        if (!ok) return Refuse("a byte guard failed (listed above)", true);

        std::unordered_map<std::uintptr_t, std::uintptr_t> oAct, oUpd;
        const std::array<REL::VariantID, 1> sel{ selId };
        g_origAct    = *reinterpret_cast<const std::uintptr_t*>(g_vtSel + sizeof(void*) * 0x02);
        g_origUpdate = *reinterpret_cast<const std::uintptr_t*>(g_vtSel + sizeof(void*) * 0x04);
        ok = InstallValue<kEssentialDown>(linkId[kEssentialDown], td.get());
        ok = InstallValue<kFlee>(linkId[kFlee], td.get()) && ok;
        ok = InstallValue<kHide>(linkId[kHide], td.get()) && ok;
        ok = InstallValue<kReturn>(linkId[kReturn], td.get()) && ok;
        ok = allowance::InstallOnVtables(sel, 0x02, &SelActThunk, td.get(), "moveorder-act", oAct) == 1 && ok;
        ok = allowance::InstallOnVtables(sel, 0x04, &SelUpdateThunk, td.get(), "moveorder-update", oUpd) == 1 && ok;
        {   // M3: the original is stored BEFORE the write (a combat thread may run the leaf the instant it lands).
            std::unordered_map<std::uintptr_t, std::uintptr_t> oRet;
            const std::array<REL::VariantID, 1>                 ret{ returnLeafId };
            g_origReturn = *reinterpret_cast<const std::uintptr_t*>(g_vtReturnLeaf + sizeof(void*) * 0x04);
            ok = allowance::InstallOnVtables(ret, 0x04, &ReturnUpdateThunk, td.get(), "moveorder-m3", oRet) == 1 && ok;
        }
        // Unreachable after the checks above. A partial install stays inert (every thunk chains: no order can go live).
        if (!ok) return Refuse("a seat did not install after it verified (listed above)", true);

        const auto base = REL::Module::get().base();
        spdlog::info("[move] B1 / B2 selector act / update brackets on vtable RVA 0x{:X} (act 0x{:X}, update 0x{:X}).", g_vtSel - base,
                     g_origAct - base, g_origUpdate - base);
        for (const auto i : kValueSeats)
            spdlog::info("[move] value seat child {} ({}) on vtable RVA 0x{:X} (engine value 0x{:X}).", i, kChildName[i], g_vtLink[i] - base,
                         g_origValue[i] - base);
        spdlog::info("[move] M3 on the Return To Combat Area leaf update (0x04), vtable RVA 0x{:X}, chaining over 0x{:X}{}: a failed "
                     "return path of a strict order is a BLOCK, the area it switched off is put back.", g_vtReturnLeaf - base,
                     g_origReturn - base, [] {
                         const auto text = REL::Module::get().segment(REL::Segment::textx);
                         return g_origReturn >= text.address() && g_origReturn < text.address() + text.size();
                     }() ? "" : " (not the game's own function: another module's hook, chained)");
        apmf::moveprobe::events::InstallReads();   // the engine's reason of a failed path back (M3's line)
        SuppressInstall();   // the swing-chain seat (core/MoveSuppress.cpp): its own refusal, strict orders are served either way
        g_installed.store(true, std::memory_order_release);
        spdlog::info("[move] 7 seats installed, strict orders SERVED while ch.24 is (ABI v48 pieces P-A + P-B: Stand, M3 repair, "
                     "Blocked back-off {} ms, Unreachable after {} counted blocks in {} s). ch.7's categories name attack and cast "
                     "leaves only: the wait (Idle<float>) and the Return To Combat Area leaf are in none, so no ch.7 deny can fail a "
                     "child the selector starts here.", MoveTuning::kBlockBackoffMs, MoveTuning::kBlocksToUnreachable,
                     MoveTuning::kBlockWindowMs / 1000);
    }

    bool Served() { return g_installed.load(std::memory_order_acquire) && apmf::combatapproach::Installed(); }
    const char* NotServedReason() {
        if (!g_installed.load(std::memory_order_acquire)) return g_why.load(std::memory_order_acquire);
        return apmf::combatapproach::NotInstalledReason();
    }
    std::uint32_t Caps() { return Served() ? static_cast<std::uint32_t>(APMF_API::kMoveCaps_Strict) : 0u; }
    std::uint32_t NextGen() { return g_gen.fetch_add(1, std::memory_order_relaxed) + 1; }

    bool TailSeated() { return Served() && apmf::actiongate::ActSeatOn(g_vtReturnLeaf); }

    void NoteReturnAct(void* a_node, void* a_thread) {
        if (!a_thread || g_vtReturnLeaf == 0 || Vt(a_node) != g_vtReturnLeaf) return;
        if (const Who who = WhoIs(a_thread); who.ctl && who.actor) apmf::combatapproach::TailActed(who.ctl, who.actor->GetFormID());
    }

    bool HasRoom(RE::FormID a_fid) {
        return g_strictLive.load(std::memory_order_relaxed) < kMaxSlots || FindSlot(a_fid) >= 0;
    }

    namespace {
        // The SUMMARY of the order `a_b` (its Book as published), from its runtime block `a_r`. GAME THREAD. Before the slot
        // shows a successor's serial the block is still this order's (only the combat thread resets it, on the new serial).
        void SummaryLine(RE::FormID a_fid, const Book& b, const Run& r, const char* a_why, std::uint64_t a_worldMs) {
            const auto ms = [&](std::size_t p) { return r.phaseMs[p].load(std::memory_order_relaxed); };
            const std::uint32_t wb = r.walkBacks.load(std::memory_order_relaxed);
            spdlog::info("[move] 0x{} order #{} SUMMARY ({}): {} for {} ms; travelling {} / standing {} / returning {} / yielded {} / not "
                         "carried {} ms{}; picks stand {} / travel {} / engine {}; max dist while standing {:.0f}, last arrival at {:.0f}; "
                         "displaced {}, walked back {} (mean {} ms, {} ms in an unfinished return); Flee denied {}, Hide denied {}, essential down {}; "
                         "short stops accepted {} (last at {:.0f}), short-path blocks {}, uncarried deny-only picks {}; blocks {} counted / {} excused "
                         "(last why {}); re-point interrupts {}{}.",
                         Hex(a_fid), b.snap.gen, a_why, ModeName(b.snap.mode), a_worldMs - b.publishedMs, ms(APMF_API::kMovePhase_Travelling),
                         ms(APMF_API::kMovePhase_Standing), ms(APMF_API::kMovePhase_Returning), ms(APMF_API::kMovePhase_Yielded),
                         ms(APMF_API::kMovePhase_NotCarried),
                         r.notWhy.load() != 0 ? fmt::format(" (last reason: {})", NotCarriedText(r)) : std::string{}, r.stand.load(),
                         r.travel.load(), r.orig.load(), r.maxStand.load(),
                         r.arriveDist.load(), r.displaced.load(), wb, WalkBack{ 0, r.walkBackMs.load(), wb }.MeanMs(), r.walkOpenMs.load(), r.flee.load(), r.hide.load(),
                         r.down.load(), r.shortStops.load(), r.stopError.load(), r.shortHolds.load(), r.denyOnly.load(), r.blocked.load(),
                         r.excused.load(), WhyName(r.lastWhy.load()), r.interrupts.load(),
                         r.phase.load() == APMF_API::kMovePhase_Unreachable ? "; ended UNREACHABLE" : "");
        }

        // The line of an order that ends: its SUMMARY, or that the engine never asked under it. `a_repoint` = a successor
        // follows at once: said only when the order lived a full line period and its PUBLISHED line was logged (the
        // per-actor gate), so a client that re-points every 0.3 s does not flood the log.
        void EndLine(RE::FormID a_fid, const Book& b, const Run& r, const char* a_why, std::uint64_t a_worldMs, bool a_repoint) {
            if (a_repoint) {
                const auto g = g_gate.find(a_fid);
                if (g != g_gate.end() && (!g->second.open || a_worldMs - std::min(a_worldMs, g->second.ms) < MoveTuning::kRepointLineMs)) return;
            }
            if (r.seenSerial.load(std::memory_order_acquire) != b.snap.serial) {
                spdlog::info("[move] 0x{} order #{} CLEARED ({}): the engine never asked for his movement under it.", Hex(a_fid), b.snap.gen, a_why);
                return;
            }
            SummaryLine(a_fid, b, r, a_why, a_worldMs);
        }
    }

    bool Publish(Snapshot a_s, std::uint64_t a_worldMs) {
        int           i       = FindSlot(a_s.fid);
        std::uint32_t prevGen = 0;
        if (i >= 0) {
            Book&      b         = g_book[static_cast<std::size_t>(i)];
            const bool sameOrder = b.snap.gen == a_s.gen;
            // H-M1 P-C: a new gen on a live slot is SetMoveOrder's in-place replacement (ch.24 Apply clears the slot before a
            // re-filed declaration publishes): it keeps the chain, so the combat thread knows its runtime block ran the
            // predecessor (however many replacements it missed between two picks).
            a_s.chain  = b.snap.chain;
            a_s.serial = sameOrder ? b.snap.serial : g_serial + 1;
            if (a_s == b.snap) return true;
            if (sameOrder) {   // the carried point moved (a ch.23 leash clamp): the same order
                b.snap = a_s;
                g_slots[static_cast<std::size_t>(i)].Write(a_s);
                return true;
            }
            ++g_serial;
            // The replaced order's line first: its runtime block is its own until a combat thread sees the new serial.
            EndLine(a_s.fid, b, g_run[static_cast<std::size_t>(i)], "replaced by SetMoveOrder", a_worldMs, true);
            prevGen = b.snap.gen;
            b.snap  = a_s;
            g_slots[static_cast<std::size_t>(i)].Write(a_s);
        } else {
            for (std::size_t k = 0; k < kMaxSlots && i < 0; ++k)
                if (g_book[k].snap.fid == 0 && (g_book[k].clearedMs == 0 || a_worldMs - g_book[k].clearedMs >= kQuarantineMs))
                    i = static_cast<int>(k);
            for (std::size_t k = 0; k < kMaxSlots && i < 0; ++k)
                if (g_book[k].snap.fid == 0) i = static_cast<int>(k);
            if (i < 0) return false;
            a_s.serial = ++g_serial;
            a_s.chain  = a_s.serial;   // a fresh publication starts a chain: nothing before it is renewed
            g_book[static_cast<std::size_t>(i)]      = Book{};
            g_book[static_cast<std::size_t>(i)].snap = a_s;
            g_anim[static_cast<std::size_t>(i)].store(false, std::memory_order_relaxed);
            g_slots[static_cast<std::size_t>(i)].Write(a_s);
            if (g_hi.load(std::memory_order_relaxed) < static_cast<std::uint32_t>(i) + 1)
                g_hi.store(static_cast<std::uint32_t>(i) + 1, std::memory_order_release);
            g_strictLive.fetch_add(1, std::memory_order_relaxed);
        }
        Book& b       = g_book[static_cast<std::size_t>(i)];
        b.publishedMs = a_worldMs;
        b.lineMs      = a_worldMs;
        b.phase       = APMF_API::kMovePhase_Pending;
        b.arrived = b.displaced = 0;
        b.blocked = b.excused = 0;
        b.excusedMs  = 0;
        b.changeMs   = 0;
        b.silentSaid = false;
        b.renewSaid  = false;
        b.interrupts = 0;
        b.prevGen    = prevGen;
        Gate& gate = g_gate[a_s.fid];
        gate.open  = gate.ms == 0 || a_worldMs - std::min(a_worldMs, gate.ms) >= MoveTuning::kRepointLineMs;
        if (!gate.open) {
            ++gate.skipped;
            return true;
        }
        gate.ms = a_worldMs;
        if (gate.skipped != 0)
            spdlog::info("[move] 0x{} {} order(s) since the last PUBLISHED line were not logged (re-pointed faster than one per {} ms).",
                         Hex(a_s.fid), std::exchange(gate.skipped, 0u), MoveTuning::kRepointLineMs);
        spdlog::info("[move] 0x{} order #{} PUBLISHED: {} at {:.0f},{:.0f},{:.0f}, leash {:.0f}, arrive {:.0f} (claim h={}, slot {}){}.",
                     Hex(a_s.fid), a_s.gen, ModeName(a_s.mode), a_s.points[0][0], a_s.points[0][1], a_s.points[0][2], a_s.leashR,
                     a_s.arriveR, a_s.owner, i, prevGen != 0 ? fmt::format(", replacing order #{} in place", prevGen) : std::string{});
        return true;
    }

    void Clear(RE::FormID a_fid, const char* a_why, std::uint64_t a_worldMs, bool a_repoint) {
        const int i = FindSlot(a_fid);
        if (i < 0) return;
        const auto k = static_cast<std::size_t>(i);
        const Book b = g_book[k];
        g_slots[k].Write(Snapshot{});
        g_book[k]           = Book{};
        g_book[k].clearedMs = a_worldMs;
        g_strictLive.fetch_sub(1, std::memory_order_release);   // M3 acquires it: the tail opened before this call is visible
        EndLine(a_fid, b, g_run[k], a_why, a_worldMs, a_repoint);
    }

    void NoteAnimDriven(RE::FormID a_fid, bool a_animDriven) {
        const int i = FindSlot(a_fid);
        if (i >= 0) g_anim[static_cast<std::size_t>(i)].store(a_animDriven, std::memory_order_relaxed);
    }

    void ResetAll(const char* a_why) {
        std::size_t n = 0;
        for (std::size_t k = 0; k < kMaxSlots; ++k) {
            if (g_book[k].snap.fid == 0) { g_book[k].clearedMs = 0; continue; }
            ++n;
            g_slots[k].Write(Snapshot{});
            g_book[k] = Book{};
        }
        g_strictLive.store(0, std::memory_order_relaxed);
        SuppressReset();
        g_gate.clear();
        g_hi.store(0, std::memory_order_release);
        if (n != 0) spdlog::info("[move] {} -- dropped {} strict order(s).", a_why, n);
    }

    void PollLines(RE::FormID a_fid, std::uint64_t a_worldMs) {
        const int i = FindSlot(a_fid);
        if (i < 0) return;
        Book&      b = g_book[static_cast<std::size_t>(i)];
        const Run& r = g_run[static_cast<std::size_t>(i)];
        if (r.seenSerial.load(std::memory_order_acquire) != b.snap.serial) {
            if (!b.silentSaid && a_worldMs - b.publishedMs > MoveTuning::kSilentMs) {
                b.silentSaid = true;
                spdlog::error("[move] 0x{} order #{} is {} s old and the selector was never bracketed for him (brackets this session {}, "
                              "node {}): the order does NOTHING.", Hex(a_fid), b.snap.gen, MoveTuning::kSilentMs / 1000, t_brackets.load(),
                              g_moveSel.load() ? "identified" : "never identified");
            }
            return;
        }
        // H-M1 P-C: how an order that replaced another in place (SetMoveOrder) started, once per order; the one-pick interrupt.
        if (const std::uint32_t kind = r.renewKind.load(std::memory_order_relaxed); !b.renewSaid && kind != 0) {
            b.renewSaid = true;
            spdlog::info("[move] 0x{} order #{} took over from order #{} in place: {}.", Hex(a_fid), b.snap.gen, b.prevGen,
                         kind == kRenewKindFree ? "FREE: the engine's own movement fights inside the claim's R around the last order's point "
                                                  "(nothing of ours stands or travels him; the engine's Flee and Hide are refused)"
                         : kind == kRenewKeepStanding + 1 ? "same point and he was STANDING, so he keeps standing if he is inside the new leash "
                                                          "(no travel answer, the wait is not interrupted)"
                         : kind == kRenewInterrupt + 1 ? "the point MOVED while he travelled to the old one (or fought free around it, when the "
                                                         "old order was Free): ONE stand pick interrupts any path to the old point, then he "
                                                         "travels to the new point"
                                                       : "decided by distance (travel, or stand when already inside arriveR)");
        }
        if (const std::uint32_t n = r.interrupts.load(std::memory_order_relaxed); n != b.interrupts) {
            b.interrupts = n;
            spdlog::info("[move] 0x{} RE-POINT IN FLIGHT: the path to the old point was interrupted by one stand pick; next pick travels to "
                         "{:.0f},{:.0f},{:.0f} (dist {:.0f}).", Hex(a_fid), b.snap.points[0][0], b.snap.points[0][1], b.snap.points[0][2],
                         r.dist.load(std::memory_order_relaxed));
        }
        const std::uint64_t lastPick = r.lastPickMs.load(std::memory_order_relaxed);
        const std::uint64_t silent   = a_worldMs - std::min(a_worldMs, lastPick);
        if (silent <= MoveTuning::kStaleMs) {
            b.silentSaid = false;
        } else if (!b.silentSaid && silent > MoveTuning::kSilentMs) {
            b.silentSaid = true;
            spdlog::error("[move] 0x{} order #{}: the engine stopped asking for his movement {} s ago (last phase {}, engine passed 0x{:X}, brackets "
                          "this session {}): the order does NOTHING while that lasts.", Hex(a_fid), b.snap.gen, silent / 1000,
                          PhaseName(r.phase.load(std::memory_order_relaxed)), r.passed.load(std::memory_order_relaxed), t_brackets.load());
        }
        const std::uint32_t phase = PhaseNow(r.phase.load(std::memory_order_relaxed), r.passed.load(std::memory_order_relaxed), silent),
                            arrived = r.arrived.load(std::memory_order_relaxed), disp = r.displaced.load(std::memory_order_relaxed);
        const float dist = r.dist.load(std::memory_order_relaxed);
        const bool due = (disp != b.displaced || phase != b.phase) && a_worldMs - std::min(a_worldMs, b.changeMs) >= MoveTuning::kChangeLineMs;
        if (due) b.changeMs = a_worldMs;
        const bool isFree = b.snap.mode == APMF_API::kMove_Free;
        if (due && disp != b.displaced) {
            b.displaced = disp;
            spdlog::info("[move] 0x{} DISPLACED (#{}): {:.0f} from the point, past the leash {:.0f}; {}.", Hex(a_fid), disp, dist, b.snap.leashR,
                         isFree ? "FREE: the engine's own return walks him back" : "walking back");
        }
        if (due && phase != b.phase) {
            const bool back = b.phase == APMF_API::kMovePhase_Returning;
            if (isFree) {
                spdlog::info("[move] 0x{} FREE {} -> {} (dist {:.0f}, leash {:.0f}: {}; engine passed 0x{:X}).", Hex(a_fid), PhaseName(b.phase),
                             PhaseName(phase), dist, b.snap.leashR,
                             phase == APMF_API::kMovePhase_Standing    ? "inside the leash, fighting free"
                             : phase == APMF_API::kMovePhase_Returning ? "outside it, the engine's own return"
                                                                       : "the area does not carry the point",
                             r.passed.load(std::memory_order_relaxed));
            } else if (phase == APMF_API::kMovePhase_Standing) {
                const float err = r.stopError.load(std::memory_order_relaxed);
                spdlog::info("[move] 0x{} {}: {:.0f} from the point, {} ms since the order went live{}.", Hex(a_fid), back ? "RETURNED" : "ARRIVED",
                             dist, a_worldMs - b.publishedMs,
                             err > 0.0f ? fmt::format(" (SHORT STOP: the engine's path ends at {:.0f})", err) : std::string{});
            } else {
                spdlog::info("[move] 0x{} {} -> {} (dist {:.0f}, engine passed 0x{:X}){}.", Hex(a_fid), PhaseName(b.phase), PhaseName(phase), dist,
                             r.passed.load(std::memory_order_relaxed),
                             phase == APMF_API::kMovePhase_NotCarried || phase == APMF_API::kMovePhase_Yielded ? ": " + NotCarriedText(r, silent) : std::string{});
            }
            b.phase = phase;
        }
        b.arrived = arrived;
        // H-M1 P-B: every counted block (at most kBlocksToUnreachable per leg run), excused ones at most one line per kChangeLineMs.
        const std::uint32_t blocked = r.blocked.load(std::memory_order_acquire), excused = r.excused.load(std::memory_order_relaxed);
        const bool          newCounted = blocked != b.blocked;
        if (newCounted || (excused != b.excused && a_worldMs - std::min(a_worldMs, b.excusedMs) >= MoveTuning::kChangeLineMs)) {
            const std::uint32_t why = r.lastWhy.load(std::memory_order_relaxed);
            const std::int32_t  prev = r.lastPrev.load(std::memory_order_relaxed);
            const std::string   what = why == APMF_API::kMoveBlock_ShortPath
                                           ? std::string{ "the engine's path ended outside the leash" }
                                           : fmt::format("the return path FAILED (status 5, entered as {}) and M3 put back the area it switched off", prev);
            if (newCounted)
                spdlog::info("[move] 0x{} BLOCKED (#{} counted, {} excused): {} ({}), {:.0f} from the point, body {}; he stands {} ms, then "
                             "travels again ({} counted inside {} s with under {:.0f} units of progress end the order).", Hex(a_fid), blocked,
                             excused, what, WhyName(why), r.lastBlockDist.load(std::memory_order_relaxed),
                             BodyText(r.lastBody.load(std::memory_order_relaxed)), MoveTuning::kBlockBackoffMs, MoveTuning::kBlocksToUnreachable,
                             MoveTuning::kBlockWindowMs / 1000, MoveTuning::kBlockProgress);
            else
                spdlog::info("[move] 0x{} EXCUSED block (#{} excused, {} since the last line): {} ({}), {:.0f} from the point, body {}; not counted, "
                             "he travels again at the next pick.", Hex(a_fid), excused, excused - b.excused, what, WhyName(why),
                             r.lastBlockDist.load(std::memory_order_relaxed), BodyText(r.lastBody.load(std::memory_order_relaxed)));
            if (!newCounted) b.excusedMs = a_worldMs;
            b.blocked = blocked;
            b.excused = excused;
        }
        // The failed path back, the other half of the reason (this thread may read the navmesh): do its two ends lie on it?
        const std::uint32_t failN = r.failN.load(std::memory_order_acquire);
        if (failN != b.failN && (b.failMs == 0 || a_worldMs - std::min(a_worldMs, b.failMs) >= MoveTuning::kFailMeshMs)) {
            b.failMs = a_worldMs;
            const auto at = [&](std::size_t i) { return r.failAt[i].load(std::memory_order_relaxed); };
            const RE::NiPoint3 from{ at(0), at(1), at(2) }, to{ at(3), at(4), at(5) };
            if (auto* const actor = RE::TESForm::LookupByID<RE::Actor>(a_fid))
                spdlog::info("[move] 0x{} PATH BACK FAILED, the navmesh ({} since the last such line): from {:.0f},{:.0f},{:.0f} = {}; to "
                             "{:.0f},{:.0f},{:.0f} = {}.", Hex(a_fid), failN - b.failN, from.x, from.y, from.z,
                             apmf::travel::NavmeshText(actor, from), to.x, to.y, to.z, apmf::travel::NavmeshText(actor, to));
            b.failN = failN;
        }
        if (a_worldMs - b.lineMs < MoveTuning::kLineMs) return;
        b.lineMs = a_worldMs;
        spdlog::info("[move] 0x{} {} {}{}: dist {:.0f} of {:.0f},{:.0f},{:.0f}, leash {:.0f}, arrive {:.0f}; picks stand {} / travel {} / engine "
                     "{}; Flee denied {}, Hide denied {}, displaced {}, short stops {} / short-path blocks {}, uncarried deny-only picks {}, blocks {} counted / {} "
                     "excused.", Hex(a_fid), ModeName(b.snap.mode), PhaseName(phase),
                     phase == APMF_API::kMovePhase_NotCarried ? " (" + NotCarriedText(r, silent) + ")" : std::string{}, dist,
                     b.snap.points[0][0], b.snap.points[0][1], b.snap.points[0][2], b.snap.leashR, b.snap.arriveR, r.stand.load(), r.travel.load(),
                     r.orig.load(), r.flee.load(), r.hide.load(), disp, r.shortStops.load(), r.shortHolds.load(), r.denyOnly.load(), blocked, excused);
    }

    void HeartbeatLine() {
        if (!g_installed.load(std::memory_order_relaxed)) return;
        spdlog::info("[move] heartbeat: {} live order(s); selector brackets {}, identified {} time(s){}; answers stand {} / travel {} / engine {}; "
                     "Flee denied {}, Hide denied {}, uncarried deny-only picks {}; foreign objects {}, busy slot reads {}.", g_strictLive.load(), t_brackets.load(),
                     g_selSeen.load(), g_selRefused.load() ? " (a foreign 'Movement Selector' was refused)" : "", t_stand.load(), t_travel.load(),
                     t_orig.load(), t_flee.load(), t_hide.load(), t_denyOnly.load(), t_foreign.load(), t_readBusy.load());
        spdlog::info("[move] heartbeat M3: return-leaf updates under a live order {}; strict paths ended {}, failed {}; areas put back {} "
                     "(excused {}, not after our Travel so no block {}); failures not ours to repair {}; moved frames {}.", t_m3Calls.load(),
                     t_m3Done.load(), t_m3Fail.load(), t_m3Repaired.load(), t_m3Excused.load(), t_m3Untravelled.load(), t_m3NotOurs.load(),
                     t_m3Anomaly.load());
        spdlog::info("[move] heartbeat P-C: SetMoveOrder accepted {}; areas carried inside a pick (CarryNow) {}, still not carrying the "
                     "slot's target after it {}; re-point interrupts {}.", t_setOk.load(), t_carryNow.load(), t_carryMiss.load(),
                     t_interrupt.load());
        SuppressHeartbeat();
    }

    bool             AnyStrict() { return g_strictLive.load(std::memory_order_relaxed) != 0; }
    APMF_API::Handle OrderOwner(RE::FormID a_fid) {
        Snapshot  s;
        const int i = FindSlot(a_fid);
        return i >= 0 && g_slots[static_cast<std::size_t>(i)].Read(a_fid, s) && Strict(s.mode) ? s.owner : APMF_API::kInvalidHandle;
    }

    namespace {
        // His runtime block when it runs the order published for him now, else nullptr. GAME THREAD.
        const Run* RunOf(RE::FormID a_fid) {
            const int i = FindSlot(a_fid);
            if (i < 0) return nullptr;
            const Run& r = g_run[static_cast<std::size_t>(i)];
            return r.seenSerial.load(std::memory_order_acquire) == g_book[static_cast<std::size_t>(i)].snap.serial ? &r : nullptr;
        }
    }
    PickFacts PicksOf(RE::FormID a_fid) {
        PickFacts f;
        if (const Run* r = RunOf(a_fid)) {
            f.picks        = r->picks.load(std::memory_order_relaxed);
            f.lastPickMs   = r->lastPickMs.load(std::memory_order_relaxed);
            f.dead.picks   = r->deadPicks.load(std::memory_order_acquire);
            f.dead.sinceMs = r->deadSinceMs.load(std::memory_order_relaxed);
        }
        return f;
    }
    void NoteRepairRefused(RE::FormID a_fid, std::uint64_t a_worldMs) {
        if (const int i = FindSlot(a_fid); i >= 0) g_run[static_cast<std::size_t>(i)].refusedMs.store(a_worldMs, std::memory_order_relaxed);
    }
    std::string NotCarriedTextOf(RE::FormID a_fid) {
        const Run* r = RunOf(a_fid);
        return r ? NotCarriedText(*r) : std::string{ "his movement was never picked under this order" };
    }

    std::uint32_t PhaseOf(RE::FormID a_fid) { return GetState(a_fid, nullptr); }

    std::uint32_t GetState(RE::FormID a_fid, APMF_API::APMF_MoveOrderInfo* a_out) {
        APMF_API::APMF_MoveOrderInfo info{};
        info.size = sizeof(info);
        info.dist = -1.0f;
        Snapshot  s;
        const int i = FindSlot(a_fid);
        if (i >= 0 && g_slots[static_cast<std::size_t>(i)].Read(a_fid, s)) {
            const Run& r     = g_run[static_cast<std::size_t>(i)];
            info.mode        = s.mode;
            info.flags       = s.flags;
            info.ownerHandle = s.owner;
            info.gen         = s.gen;
            if (r.seenSerial.load(std::memory_order_acquire) != s.serial) {
                info.phase = g_selRefused.load(std::memory_order_relaxed) && !g_moveSel.load(std::memory_order_relaxed)
                                 ? APMF_API::kMovePhase_NotCarried : APMF_API::kMovePhase_Pending;
                if (info.phase == APMF_API::kMovePhase_NotCarried) info.notCarriedWhy = APMF_API::kMoveNotCarried_NotAsked;
            } else {
                const auto now      = apmf::combatapproach::WorldMs();
                const auto lastPick = r.lastPickMs.load(std::memory_order_relaxed);
                const auto was      = r.phase.load(std::memory_order_relaxed);
                info.phase          = PhaseNow(was, r.passed.load(std::memory_order_relaxed), now - std::min(now, lastPick));
                const auto since    = info.phase == was ? r.phaseSinceMs.load(std::memory_order_relaxed) : lastPick;
                info.stopError      = r.stopError.load(std::memory_order_relaxed);
                info.dist           = r.dist.load(std::memory_order_relaxed);
                info.sinceMs        = static_cast<std::uint32_t>(now - std::min(now, since));
                info.passedThrough  = r.passed.load(std::memory_order_relaxed);
                info.arrivedCount   = r.arrived.load(std::memory_order_relaxed);
                info.displacedCount = r.displaced.load(std::memory_order_relaxed);
                info.blockedCount    = r.blocked.load(std::memory_order_relaxed);
                info.lastBlockWhy    = r.lastWhy.load(std::memory_order_relaxed);
                info.displacedBlocks = r.excused.load(std::memory_order_relaxed);
                const auto why       = static_cast<NotWhy>(r.notWhy.load(std::memory_order_acquire));
                info.notCarriedWhy   = static_cast<std::uint32_t>(ReportedWhy(info.phase, why, now - std::min(now, lastPick),
                                                                              RepairRefused(r.refusedMs.load(std::memory_order_relaxed),
                                                                                            r.deadSinceMs.load(std::memory_order_relaxed))));
            }
        }
        if (a_out && InfoBytes(a_out->size) != 0) {
            const std::uint32_t callerSize = a_out->size;
            std::memcpy(a_out, &info, InfoBytes(callerSize));   // ABI v51: a v48 client's 64 bytes, or all 68
            a_out->size = callerSize;
        }
        return info.phase;
    }

    namespace {
        // A refused SetMoveOrder is said (never masked), at most once per result code per kRefuseLineMs: a client that keeps
        // asking for an unserved mode must not flood the log. Any thread (WrongThread is answered off the main thread).
        constexpr std::uint64_t kRefuseLineMs = 2000;
        std::array<std::atomic<std::uint64_t>, 16> g_refusedMs{};
        std::uint32_t Refused(std::uint32_t a_code, APMF_API::Handle a_claim, std::uint32_t a_mode, const char* a_why) {
            const std::uint64_t now  = apmf::combatapproach::WorldMs();
            auto&               last = g_refusedMs[a_code & 15u];
            std::uint64_t       was  = last.load(std::memory_order_relaxed);
            if ((was == 0 || now - std::min(now, was) >= kRefuseLineMs) && last.compare_exchange_strong(was, now)) {
                try {
                    spdlog::warn("[move] SetMoveOrder REFUSED (result {}): claim h={}, mode {} -- {}. (At most one line per result per {} ms.)",
                                 a_code, a_claim, ModeName(a_mode), a_why, kRefuseLineMs);
                } catch (...) {
                }
            }
            return a_code;
        }
        const char* ValidateWhy(std::uint32_t a_v) {
            switch (a_v) {
            case APMF_API::kMoveOrder_BadSize:       return "null order, or size below 64";
            case APMF_API::kMoveOrder_BadMode:       return "unknown mode";
            case APMF_API::kMoveOrder_ModeNotServed: return "this build does not serve the mode (Disengage until H-M3, Path until P-D)";
            case APMF_API::kMoveOrder_BadFlags:      return "an unknown, reserved or unserved flag, or a non-zero faceTarget / reserved word";
            case APMF_API::kMoveOrder_BadRadii:      return "radii not finite, arriveR below 8, leashR below arriveR, or a radius on Free (Free uses the claim's R)";
            case APMF_API::kMoveOrder_BadPoint:      return "the point is not finite or lies beyond 4,000,000 units";
            case APMF_API::kMoveOrder_BadWaypoint:   return "waypoint index / count out of range, or not 0 outside Path";
            default:                                 return "?";
            }
        }
    }

    // GAME THREAD (APMF_API_v48::SetMoveOrder). H-M1 P-C: Free, Stand, GoTo and Kite are served. Free (marth 2026-12-08: "Free at
    // the new spot"): the engine fights free inside the claim's R around the LAST order's point (the claim's own point when no
    // order was set; movelogic::NextOrderAt, FreeStep); its pos is not read and a radius on it is refused (BadRadii). The order replaces the claim's
    // current one IN PLACE: no re-file, no arbitration pass (the claim keeps its ControlMap entry and its rank). It is stored
    // on the ch.24 entry under a new order sequence (combatapproach::StoreOrder); ch.24's Poll publishes it at its next sweep
    // (the one slot writer, Publish), and the actor's combat thread starts it at its next pick (Begin: kept standing when only
    // radii / flags / mode changed, one Stand pick that interrupts a path to the old point when it moved in flight). Kite is
    // GoTo with the engine's own aim kept: nothing extra is done for it here (H-M3 releases the aim for GoTo, never for Kite).
    std::uint32_t SetOrder(APMF_API::Handle a_claim, const APMF_API::APMF_MoveOrder* a_order) {
        using namespace APMF_API;
        const std::uint32_t mode = a_order && a_order->size >= kMoveOrderV48Size ? a_order->mode : 0u;
        if (!apmf::hook::OnMainThread()) return Refused(kMoveOrder_WrongThread, a_claim, mode, "not called on the game's main thread");
        if (!Served()) return Refused(kMoveOrder_NotInstalled, a_claim, mode, NotServedReason());
        std::uint32_t flags = 0;
        float         r     = 0.0f;
        if (!apmf::combatapproach::FindClaim(a_claim, flags, r))
            return Refused(kMoveOrder_BadHandle, a_claim, mode, "not a ch.24 claim that is still live (found from its first sweep on)");
        if ((flags & kApproach_Strict) == 0) return Refused(kMoveOrder_NotStrict, a_claim, mode, "the claim was filed without kApproach_Strict");
        Order o;
        if (const std::uint32_t v = Validate(a_order, r, Caps(), o); v != kMoveOrder_Ok) return Refused(v, a_claim, mode, ValidateWhy(v));
        // Served through SetMoveOrder in this build: Free (at the last order's point, the claim's R) and the three point modes.
        if (o.mode != kMove_Free && o.mode != kMove_Stand && o.mode != kMove_GoTo && o.mode != kMove_Kite)
            return Refused(kMoveOrder_ModeNotServed, a_claim, o.mode, "this build serves Free, Stand, GoTo and Kite through SetMoveOrder");
        const std::uint32_t gen = NextGen();
        if (!apmf::combatapproach::StoreOrder(a_claim, o.mode, o.flags, o.leashR, o.arriveR, a_order->pos, gen))
            return Refused(kMoveOrder_BadHandle, a_claim, o.mode, "the claim ended or stopped being strict before the order was stored");
        t_setOk.fetch_add(1, std::memory_order_relaxed);
        return kMoveOrder_Ok;
    }
}
