#include "PCH.h"
#include "core/Allowance.h"   // SeatVerified(): the mit-3.7 F1 self-check gate
#include "core/Log.h"
#include "core/Clock.h"
#include "core/ControlMap.h"
#include "core/EquipSink.h"
#include "core/HandBlock.h"     // the hand-claim block step (marth 2026-10-06)
#include "core/EquipGate.h"     // bound-bow plan 1.3: ProductAdmission / RecordProductGrant (the cast claim's product)
#include "core/ProductGrant.h"  // productgrant::SinkEntry (the thunk's entry order, host-tested)
#include "core/CastObserve.h"   // NoteEquip: castobs interrupt attribution (passive)
#include "core/Sources.h"       // Harbinger 1a: equip sources, the degrade rule, the census
#include "core/FacetAttribution.h"   // D2 (2026-10-12): every deny here is ranked by the Equip facet priority
#include "core/EquipPreference.h"    // ch.26 (ABI v22): kEquipPref_Force, the forced preference refusal
#include "core/PapyrusCaller.h"      // ClickUp 86e3q082a: the Papyrus-caller attribution (step 2) and its probe (step 1)

#include <intrin.h>      // _ReturnAddress / _AddressOfReturnAddress (core/EquipGate.cpp precedent)
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <unordered_set>

// Win32 INI read for the three switches below. Declared by hand, exactly like
// core/EquipGate.cpp / core/CastClassify.cpp do -- PCH does not pull in
// <Windows.h>. The two module queries name the DLL an EXTERNAL equip caller
// lives in (diagnosis only; the verdict never depends on the name).
extern "C" __declspec(dllimport) unsigned long __stdcall GetPrivateProfileIntA(
    const char* a_appName, const char* a_keyName, long a_default, const char* a_fileName);
extern "C" __declspec(dllimport) int __stdcall GetModuleHandleExA(
    unsigned long a_flags, const char* a_moduleName, void** a_outModule);
// Harbinger 1a: the stack-scan caller recovery (kernel32 export, forwarded to ntdll).
extern "C" __declspec(dllimport) unsigned short __stdcall RtlCaptureStackBackTrace(
    unsigned long a_framesToSkip, unsigned long a_framesToCapture, void** a_backTrace, unsigned long* a_backTraceHash);
extern "C" __declspec(dllimport) unsigned long __stdcall GetModuleFileNameA(
    void* a_module, char* a_buf, unsigned long a_size);

// ============================================================================
// See core/EquipSink.h for the design and Docs/INVARIANTS.md #17a for the
// licence. This TU is the single sink thunk plus its install-time byte-verify.
// ============================================================================

namespace apmf::equipsink {

    namespace {

        constexpr const char* kIni = "Data/SKSE/Plugins/APMF.ini";

        // ---- The worker's 4th argument, as the two call sites build it on the
        // stack (AE EquipObject +0x113..+0x15d at rsp+0x28; SE +0x87..+0xd3; the
        // list sibling at rsp+0x20 with the dword 0x00010001 = queue/force/
        // sounds/applyNow). Natural layout reproduces the measured offsets; the
        // static_asserts pin them. Read-only here: the thunk never writes it. ----
        struct EquipData {
            RE::ExtraDataList*      extra;      // +0x00  EquipObject's a_extraData
            std::uint32_t           count;      // +0x08  a_count
            const RE::BGSEquipSlot* slot;       // +0x10  a_slot, or the default slot resolved by 38911/37955 (0x6cab20/0x638c30)
            std::uint64_t           zero;       // +0x18  always 0 at both sites
            bool                    queue;      // +0x20  a_queueEquip
            bool                    force;      // +0x21  a_forceEquip
            bool                    sounds;     // +0x22  a_playSounds
            bool                    applyNow;   // +0x23  a_applyNow
            bool                    tail;       // +0x24  always 0 at both sites
        };
        static_assert(offsetof(EquipData, extra)    == 0x00);
        static_assert(offsetof(EquipData, count)    == 0x08);
        static_assert(offsetof(EquipData, slot)     == 0x10);
        static_assert(offsetof(EquipData, zero)     == 0x18);
        static_assert(offsetof(EquipData, queue)    == 0x20);
        static_assert(offsetof(EquipData, force)    == 0x21);
        static_assert(offsetof(EquipData, sounds)   == 0x22);
        static_assert(offsetof(EquipData, applyNow) == 0x23);
        static_assert(offsetof(EquipData, tail)     == 0x24);

        // The worker: (ActorEquipManager*, Actor*, TESBoundObject*, EquipData*).
        // Four register args, no stack args read (prologue verified on both
        // binaries), return value UNUSED by both callers (AE +0x175 nop/lfence
        // then a call that overwrites eax; the sibling restores registers and
        // returns) -- so returning without calling it is ABI-clean.
        using Worker_t = void (*)(RE::ActorEquipManager*, RE::Actor*, RE::TESBoundObject*, EquipData*);

        // ---- Per-runtime site table (Docs/INVARIANTS.md #17a condition 3: from
        // the disassembly of THAT runtime, never a CommonLib declaration).
        // `depth` = byte offset from THIS thunk's own return-address slot to
        // EquipObject's CALLER's return-address slot, measured from the bytes:
        //   AE 38894 EquipObject : push rdi,r12,r13,r14,r15 + sub rsp,0x50 -> 8 + 0x50 + 5*8 = 0x80
        //   AE 38893 list sibling: push r12,r14,r15          + sub rsp,0x50 -> 8 + 0x50 + 3*8 = 0x70
        //   SE 37938 EquipObject : push rdi                  + sub rsp,0x50 -> 8 + 0x50 + 1*8 = 0x60
        //   SE 37937 list sibling: push r12,r14,r15          + sub rsp,0x50 -> 8 + 0x50 + 3*8 = 0x70
        // The 8 is this thunk's own return slot (the E8 at the site pushed it).
        struct SiteSpec {
            std::uint64_t id;      // Address-Library id of the function holding the site
            std::uint32_t off;     // byte offset of the E8 inside that function
            std::uint32_t depth;   // see above
            const char*   name;
        };
        constexpr SiteSpec kSitesAE[] = {
            { 38894, 0x170, 0x80, "EquipObject" },
            { 38893, 0x0BC, 0x70, "EquipObjectList" },
        };
        constexpr SiteSpec kSitesSE[] = {
            { 37938, 0x0E5, 0x60, "EquipObject" },
            { 37937, 0x0BC, 0x70, "EquipObjectList" },
        };
        constexpr std::uint64_t kWorkerAE = 38929;   // 1.6.1170 RVA 0x6CBE30
        constexpr std::uint64_t kWorkerSE = 37974;   // 1.5.97   RVA 0x639E20

        // ---- Caller path table (per runtime). An engine caller of EquipObject /
        // the list sibling whose id is not here logs as Unknown(<id>); a return
        // address outside SkyrimSE.exe logs as External(<module>). ----
        // kPlayerMenu (ABI v8): the player's own equips on the actor through the
        // trade/gift/follower-inventory menu -- ALLOWED by default (player agency,
        // marth 2026-09-15) unless the claim carries kEquipAuth_DenyPlayerMenu.
        enum class PathKind : std::uint8_t { kEngine, kScript, kConsole, kPlayerMenu };
        struct PathSpec {
            std::uint64_t id;
            const char*   name;
            PathKind      kind;
        };
        constexpr PathSpec kPathsAE[] = {
            { 418622, "OutfitApply",       PathKind::kEngine },
            { 19692,  "AddWornOutfit",     PathKind::kEngine },
            { 39649,  "AiCommand",         PathKind::kEngine },
            { 39650,  "AiCommand",         PathKind::kEngine },
            { 37797,  "RemoveItemReequip", PathKind::kEngine },
            { 19689,  "RemoveItemReequip", PathKind::kEngine },
            { 16059,  "RemoveItemReequip", PathKind::kEngine },
            { 48126,  "CombatNode",        PathKind::kEngine },
            { 48124,  "CombatNode",        PathKind::kEngine },
            { 54661,  "Script",            PathKind::kScript },
            { 22351,  "Console",           PathKind::kConsole },
            { 29383,  "PlayerMenu",        PathKind::kPlayerMenu },
            { 29346,  "PlayerMenu",        PathKind::kPlayerMenu },
            { 38907,  "PlayerMenu",        PathKind::kPlayerMenu },
            { 38913,  "WorkerReentry",     PathKind::kEngine },   // the worker family's own re-entry (2nd copy / dual wield)
            // The DEFERRED APPLY of a queued equip (Fable tier-3 on d1aa66b, SEV-3 #1):
            // EquipObject(queue=1) -> worker +0x272 -> 37684 -> 39821 (AIProcess enqueue)
            // -> vtable task 34227 (its ONLY caller) -> 38906 -> EquipObject(queue=0) per
            // entry at 38906+0xFD. So APMF's OWN queued equips re-enter the seat from
            // here, one actor-update later, with tls=0. 39814 (+0xCB -> EquipObject) is
            // the other AIProcess-family caller (<- 39089/41381).
            { 38906,  "QueuedApply",       PathKind::kEngine },
            { 39814,  "QueuedApply",       PathKind::kEngine },
            // ---- Tier-C round after the first v8 deck log (2026-09-16): the one
            // criterion-3 failure was `Unknown(39637)` -- the AI equip-command
            // DISPATCHER itself (the switch over cmd 0..0x36) calls EquipObject
            // directly at +0xF47 (ret +0xF4C = 0x6F2FEC, the field line), not only
            // through its executors 39649/39650. Verified by an E8 scan of the
            // unpacked 1.6.1170 image against the address library; the same pass
            // swept every other engine caller of EquipObject / the sibling and
            // named what it could PROVE (caller chains + RTTI vtable membership):
            { 39637,  "AiCommand",         PathKind::kEngine },   // dispatcher: +0xF47 -> EquipObject; sole caller 39108
            { 39948,  "TorchUpdate",       PathKind::kEngine },   // the engine's torch updater (2026-10-20, was AiCommand): +0x199 -> EquipObject; called ONLY from 39637+0x8B1; core/TorchSeat.cpp seats that call
            { 39655,  "AiCommand",         PathKind::kEngine },   // +0x868 -> sibling;     called ONLY from 39637+0x195C
            { 39645,  "AiCommand",         PathKind::kEngine },   // +0x250 -> sibling; from 39108 (the dispatcher's caller) + 39209 (<- 39108)
            { 37510,  "AiCommand",         PathKind::kEngine },   // +0x226 -> sibling; every LIVE caller is the 39108 family (39223, 39653 <- 39637, 39654); 40087/40088 are orphans
            { 37520,  "DropObject",        PathKind::kEngine },   // +0x345 -> sibling; Actor vtable slot 0xCB (RTTI-read), Actor::DropObject in the pinned header
            { 37521,  "PickUpObject",      PathKind::kEngine },   // +0x437 -> sibling; Actor vtable slot 0xCC, Actor::PickUpObject
            { 38898,  "BoundItem",         PathKind::kEngine },   // +0x25F -> EquipObject; a conjured bound weapon equipping itself. Two E8 callers on 1.6.1170: 0x5B4F7E in BoundItemEffect vtable slot 4 (34229, ActiveEffect::Update) and 0x5B52DE; two on 1.7.104 (0x5C3ABE, 0x5C3E1E); one on 1.5.97 (0x54603A, of the SE twin 37942)
            { 28422,  "ProcedureEat",      PathKind::kEngine },   // +0x17E -> sibling; from BGSProcedureEat vtable slot 0xC (28411) + 28417: the Eat package procedure equipping food (ALCH, ungoverned under v8)
            { 41244,  "InventoryReequip",  PathKind::kEngine },   // +0x150 -> EquipObject (+0x257 UnequipObject); from PlayerCharacter::UseAmmo (41243, slot 0xD2), PlayerCharacter::PickUpObject (40533, slot 0xCC) and InventoryChanges 16066
            { 38561,  "StartCombat",       PathKind::kEngine },   // +0x2BD -> sibling; Actor::StartCombat (alandtse binding 37608/38561, cross-checked: called from Actor vfunc 0x96 (37289), the 39652 executor, 37496/39695/40079/40814/41407)
            // NOT named, deliberately: 16104 (+0xCD -> EquipObject) is reached from
            // PlayerCharacter::ServePrisonTime (40657, slot 0xBA; player-only, never
            // seated) AND from 40702 <- 37925 <- console/script-range callers
            // (22338/22546/23008/54758) that could not be pinned -- a name would
            // misattribute route B. 52410 (+0x6F -> EquipObject) has NO reference
            // in .text/.rdata/.data (no E8/E9/lea/pointer): an orphan like 38919.
        };
        constexpr PathSpec kPathsSE[] = {
            { 24234,  "OutfitApply",       PathKind::kEngine },
            { 19266,  "AddWornOutfit",     PathKind::kEngine },
            { 38618,  "AiCommand",         PathKind::kEngine },
            { 38619,  "AiCommand",         PathKind::kEngine },
            { 36781,  "RemoveItemReequip", PathKind::kEngine },
            { 19263,  "RemoveItemReequip", PathKind::kEngine },
            { 15821,  "RemoveItemReequip", PathKind::kEngine },
            { 46957,  "CombatNode",        PathKind::kEngine },
            { 46955,  "CombatNode",        PathKind::kEngine },
            { 53861,  "Script",            PathKind::kScript },
            { 21869,  "Console",           PathKind::kConsole },
            { 28629,  "PlayerMenu",        PathKind::kPlayerMenu },
            { 28593,  "PlayerMenu",        PathKind::kPlayerMenu },
            { 37951,  "PlayerMenu",        PathKind::kPlayerMenu },
            { 37957,  "WorkerReentry",     PathKind::kEngine },
            { 37950,  "QueuedApply",       PathKind::kEngine },   // <- 33449 (its only caller); -> EquipObject at +0xF1
            { 38789,  "QueuedApply",       PathKind::kEngine },   // <- 38133/40367; -> EquipObject at +0xD1
            // ---- Tier-C round (2026-09-16): the 1.5.97 counterparts, each E8
            // verified on the unpacked 1.5.97 image with the SAME caller shape as
            // the AE row (RTTI vtable slots identical; see the AE table for the chains).
            { 38606,  "AiCommand",         PathKind::kEngine },   // dispatcher: +0xCCD -> EquipObject (ret 0x65FD12); sole caller 38150
            { 38902,  "TorchUpdate",       PathKind::kEngine },   // the torch updater (2026-10-20, was AiCommand): +0x1A0 -> EquipObject; called ONLY from 38606+0x798
            { 38624,  "AiCommand",         PathKind::kEngine },   // +0x857 -> sibling;     called ONLY from 38606+0x152F
            { 38614,  "AiCommand",         PathKind::kEngine },   // +0x250 -> sibling; from 38150 (the dispatcher's caller), 38227, 38249
            { 36510,  "AiCommand",         PathKind::kEngine },   // +0x226 -> sibling; callers 38263, 38622, 38623, 39020, 39021 (the 38150 family)
            { 36520,  "DropObject",        PathKind::kEngine },   // +0x345 -> sibling; Actor vtable slot 0xCB
            { 36521,  "PickUpObject",      PathKind::kEngine },   // +0x432 -> sibling; Actor vtable slot 0xCC
            { 37942,  "BoundItem",         PathKind::kEngine },   // +0x20A -> EquipObject; <- 33455 <- BoundItemEffect vtable slot 4 (33451)
            { 27700,  "ProcedureEat",      PathKind::kEngine },   // +0x16E -> sibling; <- BGSProcedureEat vtable slot 0xC (27689) + 27695
            { 40241,  "InventoryReequip",  PathKind::kEngine },   // +0x14D -> EquipObject; <- PlayerCharacter slots 0xD2 (40240) / 0xCC (39456) + InventoryChanges 15827
            { 37608,  "StartCombat",       PathKind::kEngine },   // +0x2C3 -> sibling; Actor::StartCombat (<- Actor vfunc 0x96 = 36299, 38621, 36496, 38667, 39012, 39712, 40393)
            // NOT named: 15864 (+0xCD -> EquipObject; <- PlayerCharacter::ServePrisonTime 39571 + 39616) and 51535 (+0x6F, no reference anywhere) -- same reasons as AE 16104 / 52410.
        };

        // ---- runtime state (written at Install on the main thread, read from any
        // thread afterwards; the atomics publish the install) ----
        struct InstalledSite {
            std::uintptr_t addr  = 0;   // absolute address of the E8
            std::uint32_t  depth = 0;
            std::uint64_t  id    = 0;
            std::uint32_t  off   = 0;
            const char*    name  = "";
        };
        std::atomic<bool>  g_installed{ false };
        // WHY the seat is not installed (ABI v8, MFO wiring review SEV-2 F1): read by
        // ControlMap::EnqueueRequest from any thread to REFUSE a ch.17 claim while the
        // seat is down. Always a string literal (never freed); cleared to "" on success.
        std::atomic<const char*> g_notInstalledReason{ "not yet installed (Install runs at kDataLoaded)" };
        // [EquipAuthority] bEquipObserveOnly. Default 0 since 2026-10-13 (marth: "The default equip
        // state should block all the incorrect options this must be leftover from the weighting"):
        // every declared category is ENFORCED. 1 is an explicit opt-in to observe-only, logged once
        // at Install. The armor-only switch (bEquipEnforceArmor, 2026-10-06) is retired: with
        // enforcement the default there is nothing left for it to carve out.
        std::atomic<bool>  g_observeOnly{ false };
        Worker_t           g_worker = nullptr;
        InstalledSite      g_sites[2]{};
        std::uintptr_t     g_base = 0, g_textBegin = 0, g_textEnd = 0;
        const PathSpec*    g_paths     = nullptr;
        std::size_t        g_pathCount = 0;
        // Sorted (offset -> id) copy of the Address Library, built once at
        // Install and immutable afterwards (concurrent readers are fine). NEVER
        // call its operator(): that is lower_bound + report_and_fail on a miss;
        // classification uses the public iterators with upper_bound - 1 instead.
        std::unique_ptr<REL::IDDatabase::Offset2ID> g_offset2id;

        thread_local int t_apmfDepth = 0;

        // Harbinger 1a stack scan: enough frames for the thunk, up to three interposer
        // thunks/stubs, EquipObject and its caller.
        constexpr unsigned long kScanFrames = 16;
        std::atomic<bool> g_scanMismatchLogged{ false };

        // ---- logging discipline: dedupe per (actor,item,path) for 2 s, global
        // cap 100 lines/s with a per-minute drop count (CLAUDE.md principle 8:
        // volume is not importance -- one dropped-count line beats a flood) ----
        constexpr std::uint64_t kDedupeMs   = 2000;
        constexpr std::uint32_t kCapPerSec  = 100;
        constexpr std::size_t   kDedupeMax  = 2048;
        std::mutex                                       g_logMx;
        std::unordered_map<std::uint64_t, std::uint64_t> g_lastLogMs;   // key -> ms
        std::uint64_t g_secStart = 0, g_minStart = 0;
        std::uint32_t g_secCount = 0, g_minDropped = 0;

        // Returns true if this line may be logged now; also emits the per-minute
        // drop report when one is due. `pending` receives the drop count to report
        // (0 == none) so the report itself is logged OUTSIDE the lock.
        bool AdmitLog(std::uint64_t key, std::uint64_t nowMs, std::uint32_t& pendingDrops) {
            pendingDrops = 0;
            std::scoped_lock lock(g_logMx);
            if (g_minStart == 0) g_minStart = nowMs;
            if (nowMs - g_minStart >= 60000) {
                pendingDrops = g_minDropped;
                g_minDropped = 0;
                g_minStart   = nowMs;
            }
            if (auto it = g_lastLogMs.find(key); it != g_lastLogMs.end() && nowMs - it->second < kDedupeMs)
                return false;   // dedupe: same (actor,item,path) inside the window -- not a drop
            if (nowMs - g_secStart >= 1000) { g_secStart = nowMs; g_secCount = 0; }
            if (g_secCount >= kCapPerSec) { ++g_minDropped; return false; }
            ++g_secCount;
            if (g_lastLogMs.size() >= kDedupeMax) {
                for (auto it = g_lastLogMs.begin(); it != g_lastLogMs.end();)
                    it = (nowMs - it->second >= kDedupeMs) ? g_lastLogMs.erase(it) : std::next(it);
                if (g_lastLogMs.size() >= kDedupeMax) g_lastLogMs.clear();   // still full: reset, never grow unbounded
            }
            g_lastLogMs[key] = nowMs;
            return true;
        }

        // ---- LOOP TRIPWIRE (D1, 2026-12-22): the combat AI asking again and again for an item this seat refuses.
        // The refusal must land at SELECTION (CheckShouldEquip, 0x0F). When it does not, the AI plans around the item,
        // is refused here, and plans it again every 2 s: a follower who stands still (field 12-22, a denied staff, 399
        // refusals). Log only: no verdict reads it. A deny that changes in the middle of a plan refuses once, below the
        // threshold. Leaf lock, taken only for a refusal from the CombatNode path; bounded.
        constexpr std::uint64_t kLoopWindowMs = 10000;   // more than 3 refusals inside this window is a loop
        constexpr std::uint64_t kLoopLineMs   = 60000;   // one line per (actor, item) in this long
        constexpr std::size_t   kLoopMax      = 256;
        struct LoopWatch {
            std::array<std::uint64_t, 4> at{};           // the last four refusals (ring)
            std::uint32_t                n      = 0;     // refusals since the last line
            std::uint32_t                next   = 0;
            std::uint64_t                lineMs = 0;     // the last line (0 = none)
        };
        std::mutex                                   g_loopMx;
        std::unordered_map<std::uint64_t, LoopWatch> g_loops;

        // One more refusal. 0 = no line due, else the refusals since the last line.
        std::uint32_t NoteLoop(RE::FormID a_actor, RE::FormID a_item, std::uint64_t a_nowMs) {
            std::scoped_lock lk(g_loopMx);
            if (g_loops.size() > kLoopMax) g_loops.clear();   // bounded; a restarted count beats growth
            auto& w = g_loops[(static_cast<std::uint64_t>(a_actor) << 32) | a_item];
            w.at[w.next] = a_nowMs;
            w.next       = (w.next + 1) % static_cast<std::uint32_t>(w.at.size());
            ++w.n;
            const std::uint64_t first = w.at[w.next];         // the oldest of the last four, this one included (0 = fewer)
            if (first == 0 || a_nowMs - first > kLoopWindowMs) return 0;
            if (w.lineMs != 0 && a_nowMs - w.lineMs < kLoopLineMs) return 0;
            w.lineMs = a_nowMs;
            return std::exchange(w.n, 0u);
        }

        // The CombatInventoryItem class whose equip leaf brings this form here (Docs/HOOK-SITE-COVERAGE.md 1b). Named
        // from the form: the sink is not given the combat item.
        const char* CombatItemClassOf(const RE::TESBoundObject* a_obj) {
            switch (a_obj->GetFormType()) {
            case RE::FormType::Weapon: {
                const auto* w = a_obj->As<RE::TESObjectWEAP>();
                return !w ? "Melee" : w->IsStaff() ? "Staff" : (w->IsBow() || w->IsCrossbow()) ? "Ranged" : "Melee";
            }
            case RE::FormType::Armor:  return "Shield";
            case RE::FormType::Light:  return "Torch";
            case RE::FormType::Ammo:   return "Ranged, its ammo";
            case RE::FormType::Scroll: return "Scroll";
            default:                   return "?";
            }
        }

        // ---- who asked? ----
        struct Caller {
            const char*    name  = "Unknown";
            PathKind       kind  = PathKind::kEngine;
            std::uint64_t  id    = 0;
            std::uintptr_t rva   = 0;      // inside the exe: the return address' RVA
            bool           known = false;  // true iff `name` came from the path table
            bool           external = false;
            char           ext[64]{};      // External: the module's base name
        };

        Caller Classify(std::uintptr_t ret) {
            Caller c;
            if (ret >= g_textBegin && ret < g_textEnd) {
                c.rva = ret - g_base;
                if (g_offset2id) {
                    // Greatest library offset <= rva == the function containing the
                    // return address. upper_bound on the sorted-by-offset table, then
                    // step back one (never operator(): it report_and_fails on a miss).
                    auto it = std::upper_bound(g_offset2id->begin(), g_offset2id->end(), c.rva,
                                               [](std::uintptr_t a, const auto& m) { return a < m.offset; });
                    if (it != g_offset2id->begin()) c.id = std::prev(it)->id;
                }
                for (std::size_t i = 0; i < g_pathCount; ++i) {
                    if (g_paths[i].id == c.id) { c.name = g_paths[i].name; c.kind = g_paths[i].kind; c.known = true; return c; }
                }
                return c;   // Unknown(<id>)
            }
            c.external = true;
            c.name     = "External";
            void* mod  = nullptr;
            // GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS (0x4) | UNCHANGED_REFCOUNT (0x2)
            if (GetModuleHandleExA(0x6, reinterpret_cast<const char*>(ret), &mod) && mod) {
                char path[260]{};
                const auto n = GetModuleFileNameA(mod, path, sizeof(path));
                if (n > 0 && n < sizeof(path)) {
                    const char* baseName = path;
                    for (const char* p = path; *p; ++p) if (*p == '\\' || *p == '/') baseName = p + 1;
                    std::strncpy(c.ext, baseName, sizeof(c.ext) - 1);
                    // SKSE's own Papyrus natives (EquipItemEx/EquipItemById) live in
                    // skse64_*.dll: a script path in every sense that matters.
                    if (std::strncmp(c.ext, "skse64", 6) == 0) c.kind = PathKind::kScript;
                }
            }
            if (c.ext[0] == '\0') std::strncpy(c.ext, "?", sizeof(c.ext) - 1);
            return c;
        }

        // ---- ENTRY-DETOUR INSPECTION (Fable tier-3 on d1aa66b SEV-3 #2; round 2
        // SEV-4: re-run after load events). The internal sites are byte-verified,
        // but a third party that inline-detours the PUBLIC entry of EquipObject /
        // the list sibling (the standard "intercept every equip" target) changes
        // what sits in the caller's return slot: it becomes the DETOUR's return, so
        // every caller classifies as External(<that dll>) -> kEngine -> the Script
        // exemption is silently unavailable and the probe cannot attribute
        // anything. The seat still installs (the deny at the worker is unaffected);
        // it says so, loudly, and only when the verdict CHANGES (first sight of a
        // detour, a different detour, or a detour gone). Main thread only, outside
        // any engine frame (kDataLoaded / kPostLoadGame / kNewGame). ----
        std::uintptr_t g_entrySites[2]{};
        std::uint64_t  g_entrySiteIds[2]{};
        const char*    g_entrySiteNames[2]{ "", "" };
        std::string    g_entryVerdict[2];   // "" == not yet inspected; "none" == clean; else "<dll>|<shape>"

        void InspectEntryDetours(const char* why) {
            for (int i = 0; i < 2; ++i) {
                const std::uintptr_t entry = g_entrySites[i];
                if (!entry) continue;
                std::uint8_t e[16]{};
                std::memcpy(e, reinterpret_cast<const void*>(entry), sizeof(e));
                std::uintptr_t target = 0;
                const char*    shape  = nullptr;
                if (e[0] == 0xE9) {                                   // jmp rel32
                    std::int32_t rel = 0; std::memcpy(&rel, e + 1, 4);
                    target = entry + 5 + static_cast<std::intptr_t>(rel); shape = "E9 jmp rel32";
                } else if (e[0] == 0xFF && e[1] == 0x25) {            // jmp [rip+disp32]
                    std::int32_t disp = 0; std::memcpy(&disp, e + 2, 4);
                    std::memcpy(&target, reinterpret_cast<const void*>(entry + 6 + static_cast<std::intptr_t>(disp)), sizeof(target));
                    shape = "FF 25 jmp [rip]";
                } else if (e[0] == 0x48 && e[1] == 0xB8) {            // mov rax, imm64 (; jmp rax)
                    std::memcpy(&target, e + 2, sizeof(target)); shape = "48 B8 mov rax,imm64";
                } else if (e[0] == 0xE8) {                            // call rel32 at entry -- not the engine's shape
                    std::int32_t rel = 0; std::memcpy(&rel, e + 1, 4);
                    target = entry + 5 + static_cast<std::intptr_t>(rel); shape = "E8 call rel32";
                }
                std::string verdict = "none";
                char module[64] = "?";
                if (shape) {
                    void* mod = nullptr;
                    if (target && GetModuleHandleExA(0x6, reinterpret_cast<const char*>(target), &mod) && mod) {
                        char path[260]{};
                        const auto n = GetModuleFileNameA(mod, path, sizeof(path));
                        if (n > 0 && n < sizeof(path)) {
                            const char* baseName = path;
                            for (const char* p = path; *p; ++p) if (*p == '\\' || *p == '/') baseName = p + 1;
                            std::strncpy(module, baseName, sizeof(module) - 1);
                        }
                    }
                    verdict = std::string(module) + "|" + shape;
                }
                if (verdict == g_entryVerdict[i]) continue;   // unchanged since the last inspection
                const bool first = g_entryVerdict[i].empty();
                g_entryVerdict[i] = verdict;
                if (!shape) {
                    if (!first)
                        spdlog::info("[apmf][equip-sink] entry {} ({}) no longer detoured (at {}): attribution restored.",
                                     g_entrySiteIds[i], g_entrySiteNames[i], why);
                    continue;
                }
                spdlog::warn("[apmf][equip-sink] entry {} ({}) detoured by {} ({} -> 0x{}, seen at {}): attribution degraded, "
                             "every caller will classify as External({}); the Script/Console exemption is unavailable "
                             "and the probe criteria cannot attribute engine ids. The seat still installs (the deny "
                             "sits below the detour). A '?' module means the target is a trampoline page; the DLL "
                             "behind it is not resolved (REVIEW-BACKLOG APMF-B3).",
                             g_entrySiteIds[i], g_entrySiteNames[i], module, shape, apmf::log::Hex(target, 0), why, module);
            }
        }

        // ---- THE GOVERNED TYPES (ABI v8). The worker is the sink for EVERY
        // EquipObject, and EquipObject is also how a potion is drunk, food eaten,
        // a scroll read, an ingredient tasted, a book read (Actor::DrinkPotion and
        // the AI's own potion use end here too). Those are not the worn set, so
        // only ARMO / WEAP / AMMO / LIGH (torch) are governed; every other form
        // type passes the seat untouched -- logged once per (actor, formType) at
        // debug level, never per event. A plain member read on the engine's
        // thread, no lookup (INVARIANTS #12/#13). channels/EquipAuthority.cpp
        // mirrors this set on the equip side. ----
        bool IsGovernedType(RE::FormType t) {
            return t == RE::FormType::Armor || t == RE::FormType::Weapon ||
                   t == RE::FormType::Ammo  || t == RE::FormType::Light;
        }
        constexpr std::size_t kUngovernedSeenMax = 1024;
        std::unordered_set<std::uint64_t> g_ungovernedSeen;   // (actor << 8 | formType), under g_logMx
        // True the FIRST time this (actor, formType) pair is seen; bounded.
        bool FirstUngovernedSight(RE::FormID actor, RE::FormType t) {
            const std::uint64_t key = (static_cast<std::uint64_t>(actor) << 8) | (static_cast<std::uint64_t>(t) & 0xFF);
            std::scoped_lock lock(g_logMx);
            if (g_ungovernedSeen.size() >= kUngovernedSeenMax) g_ungovernedSeen.clear();   // never unbounded; a re-log beats growth
            return g_ungovernedSeen.insert(key).second;
        }

        // ---- D2 (marth 2026-10-12): "equip denies rank by PRIORITY like every other facet." ----
        // The would-be deny of claim `a_claim` against the equip's source `a_src` (kNoSource = the
        // caller could not be named): Decide's rule (core/FacetAttribution.h) WITHOUT its hit, because
        // this seat already counted the hit when it named the caller. Enforce only when the claim's
        // client priority on the Equip facet is STRICTLY above the source's; a source that IS the
        // claim's own client ranks at the claim's priority (its own equip stands); an unnamed source is
        // the degrade rule (never denied) unless APMF_Sources.ini [UnknownSources] Equip=override.
        // Any thread, lock-free but ClaimPriority's shared lock.
        // `a_facet` (menu/Equip split 2026-10-18): the item's Equip facet (FacetForEquipCats of its
        // Categorize mask): weapons, shields, torches and ammo rank on EquipWeapon, armor on EquipArmor.
        // `a_bindsOwner` (ch.17 ONLY, marth 2026-10-13: "Yes, a claim binds its owner"): the claim's
        // own client does NOT tie with its claim -- its own direct equip of an item its declaration
        // refuses is refused too (`a_ownerBound` says that is why). Every other caller passes false
        // and keeps the facet rule (the own client ranks at the claim's priority, its equip stands).
        // `a_rankUnknown` (2026-10-13 review F1, marth: "The trade menu should allow the item to be
        // traded, but the NPC should never equip it"): for an item in a DENIED category the degrade rule
        // does not apply -- an unattributed caller is RANKED as the Unattributed source (its priority on
        // the Equip facet, 20 by default), so the user's sliders still decide, but the default refuses.
        apmf::facetattr::Verdict RankEquipDeny(apmf::sources::Facet a_facet, APMF_API::Handle a_claim,
                                               apmf::sources::SourceId a_src, bool a_bindsOwner, bool& a_ownerBound,
                                               bool a_rankUnknown = false) {
            a_ownerBound = false;
            namespace src = apmf::sources;
            apmf::facetattr::Verdict v;
            v.claimPrio = src::ClaimPriority(a_claim, a_facet, &v.client);
            if (a_src == src::kNoSource) {
                v.unknown = true;
                v.src     = src::kUnattributedSource;
                if (!a_rankUnknown && !src::OverrideUnknown(a_facet)) return v;   // Q4: allowed, never denied
                v.srcPrio = src::Priority(src::kUnattributedSource, a_facet);
            } else {
                v.src     = a_src;
                v.srcPrio = a_src == v.client ? v.claimPrio : src::Priority(a_src, a_facet);
                if (a_bindsOwner && v.client != src::kNoSource && a_src == v.client) {
                    v.enforce    = true;   // the claim binds its owner: no tie with its own client
                    a_ownerBound = true;
                    return v;
                }
            }
            v.enforce = v.claimPrio > v.srcPrio;
            return v;
        }

        // ---- WHO PUT A DENIED-CATEGORY ITEM ON (2026-10-13 review F1). When the sink lets an equip of an
        // item in a DENIED category through because its source OUTRANKS the claim (the user's sliders),
        // the source is recorded per (actor, item), so the enforce pass's unequip (WornDeniedRefused)
        // does not strip what the sink just allowed. Any equip thread writes, the main thread reads;
        // a leaf mutex, bounded (a full map is cleared: a lost record falls back to the Engine rule).
        // LIFETIME (re-review R1): each record carries the ch.17 claim HANDLE it was made under and is
        // used only while that same claim is the winning one. Handles come from ControlMap::m_nextHandle,
        // monotonic for the process and never reset, and every claim drops at kPreLoadGame / revert
        // (ReleaseAll), so a record from an earlier claim or an earlier save can never match again. ----
        constexpr std::size_t kStoodMax = 1024;
        struct Stood {
            apmf::sources::SourceId src    = apmf::sources::kNoSource;
            APMF_API::Handle        handle = APMF_API::kInvalidHandle;
        };
        std::mutex                              g_stoodMx;
        std::unordered_map<std::uint64_t, Stood> g_stoodSrc;
        std::uint64_t StoodKey(RE::FormID a_actor, RE::FormID a_item) {
            return (static_cast<std::uint64_t>(a_actor) << 32) | a_item;
        }
        void RecordStood(RE::FormID a_actor, RE::FormID a_item, apmf::sources::SourceId a_src, APMF_API::Handle a_claim) {
            std::scoped_lock lk(g_stoodMx);
            if (g_stoodSrc.size() >= kStoodMax) g_stoodSrc.clear();
            g_stoodSrc[StoodKey(a_actor, a_item)] = Stood{ a_src, a_claim };
        }
        void ForgetStood(RE::FormID a_actor, RE::FormID a_item) {
            std::scoped_lock lk(g_stoodMx);
            g_stoodSrc.erase(StoodKey(a_actor, a_item));
        }

        // ---- RANK ONCE AS REQUESTER (marth 2026-10-18, ClickUp 86e3t1gfh). A QUEUED equip (q=1) passes
        // this seat TWICE: leg 1 from its requester, then -- when the worker queued it (worker +0x272 ->
        // 37684/36702 -> the AIProcess enqueue) -- leg 2 from QueuedApply (AE 38906/39814, SE 37950/38789),
        // EquipObject(queue=0) with the queued node's object, extra list, count and slot (AE 39814+0x93..
        // +0xCB / SE 38789+0x92..+0xD1 read node+0x08 obj, +0x10 extra, +0x18 count, +0x20 slot). Leg 2
        // used to be ranked as Engine (20), so a client's own queued equip that STOOD on leg 1 was DENIED
        // by the same claim on leg 2 (field 2026-10-18: MFO's Orcish Heavy Bow, counted passed AND
        // blocked, never worn). Leg 1, when the engine went on to the worker with queue=1, records
        // WHO asked; leg 2 consumes that record and is ranked as that requester (same source, same
        // self/unattributed state, same path kind for the script/console/player-menu exemptions). Its
        // hit and its "stood" were counted on leg 1, so leg 2 adds neither (an applied deny still counts).
        // TTL: a FLOOR sized from the measured leg-1 -> leg-2 gap (field 2026-10-18, 1994 QueuedApply
        // lines: p99 305 ms, max 1.7 s) -- 5 s is ~3x the worst seen. A record past it is no longer
        // matched and leg 2 falls back to today's Engine ranking, logged (principle 7: never masked).
        // Pairing: the NEWEST live record for (actor, item), preferring one with the same extra list
        // (the node carries leg 1's post-worker `data->extra`). Newest, because a leg 1 the engine
        // applied at once (37684's immediate branch -> 38001) leaves a record no leg 2 will ever
        // consume, and the newest request is the one the queue still holds. Leaf mutex, bounded,
        // consumed on match; every caller wraps it in try/catch (nothing unwinds into the engine).
        constexpr std::uint64_t kQueuedTtlMs = 5000;
        constexpr std::size_t   kQueuedMax   = 128;
        struct QueuedReq {
            RE::FormID              actor      = 0;
            RE::FormID              item       = 0;
            const void*             extra      = nullptr;   // identity only, never dereferenced
            apmf::sources::SourceId src        = apmf::sources::kNoSource;
            APMF_API::Handle        claim      = APMF_API::kInvalidHandle;   // the ch.17 claim at leg 1 (log)
            std::uint64_t           atMs       = 0;
            PathKind                kind       = PathKind::kEngine;
            bool                    self       = false;
            bool                    attributed = false;
        };
        // Age that never underflows: a record stamped by another thread after this caller read the clock is age 0.
        constexpr std::uint64_t QueuedAge(std::uint64_t a_now, std::uint64_t a_at) { return a_now > a_at ? a_now - a_at : 0; }
        std::mutex             g_queuedMx;
        std::vector<QueuedReq> g_queued;   // small; linear scans (equips are rare events)
        std::unordered_set<std::uint64_t> g_queuedMissSeen;   // (actor,item) of an unmatched leg 2, logged once

        void RecordQueued(const QueuedReq& a_req) {
            std::scoped_lock lk(g_queuedMx);
            const std::uint64_t now = a_req.atMs;
            std::erase_if(g_queued, [now](const QueuedReq& r) { return QueuedAge(now, r.atMs) > kQueuedTtlMs; });
            if (g_queued.size() >= kQueuedMax) g_queued.erase(g_queued.begin());   // oldest first (append order)
            g_queued.push_back(a_req);
        }
        bool ConsumeQueued(RE::FormID a_actor, RE::FormID a_item, const void* a_extra, std::uint64_t a_now,
                           QueuedReq& a_out) {
            std::scoped_lock lk(g_queuedMx);
            std::ptrdiff_t best = -1;
            bool           bestExtra = false;
            for (std::ptrdiff_t i = static_cast<std::ptrdiff_t>(g_queued.size()) - 1; i >= 0; --i) {   // newest first
                const auto& r = g_queued[static_cast<std::size_t>(i)];
                if (r.actor != a_actor || r.item != a_item || QueuedAge(a_now, r.atMs) > kQueuedTtlMs) continue;
                const bool sameExtra = r.extra == a_extra;
                if (best < 0 || (sameExtra && !bestExtra)) { best = i; bestExtra = sameExtra; }
                if (bestExtra) break;
            }
            if (best < 0) return false;
            a_out = g_queued[static_cast<std::size_t>(best)];
            g_queued.erase(g_queued.begin() + best);
            return true;
        }
        bool FirstQueuedMiss(RE::FormID a_actor, RE::FormID a_item) {
            std::scoped_lock lk(g_queuedMx);
            if (g_queuedMissSeen.size() >= 512) g_queuedMissSeen.clear();
            return g_queuedMissSeen.insert(StoodKey(a_actor, a_item)).second;
        }

        // ---- A CONJURED WEAPON LEFT THE HAND: who took it out? (2026-12-23) ----
        // No seat covers an unequip. The engine tells its own equip event synchronously from inside the unequip, so the stack of the
        // listener names the caller. PASSIVE: reads the event and the stack, one line per event, nothing is changed. Verified by
        // disassembly: the holder's TESEquipEvent source at +0x478 and the event's actor +0x00 / form +0x08 / equipped +0x12 at the
        // sends AE 0x69D2AE, SE 0x60995D, 1.7.104 0x6AFE3E (1.6.1179: the same source offset at 0x69F4DE).
        class UnequipWatch final : public RE::BSTEventSink<RE::TESEquipEvent> {
        public:
            static UnequipWatch* Get() {
                static UnequipWatch s;
                return &s;
            }
            RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* a_e, RE::BSTEventSource<RE::TESEquipEvent>*) override {
                try {
                    if (!a_e || a_e->equipped || !a_e->actor || a_e->actor->IsPlayerRef()) return RE::BSEventNotifyControl::kContinue;
                    const RE::FormID          id = a_e->actor->GetFormID();
                    apmf::productgrant::Grant g{};
                    if (!apmf::equipgate::ProductGrantOf(id, a_e->baseObject, g)) return RE::BSEventNotifyControl::kContinue;
                    void*       frames[kScanFrames]{};
                    const auto  n = RtlCaptureStackBackTrace(0, kScanFrames, frames, nullptr);
                    std::string chain;
                    int         shown = 0;
                    for (int i = 0; i < n && shown < 8; ++i) {
                        const auto a = reinterpret_cast<std::uintptr_t>(frames[i]);
                        if (apmf::sources::IsSelf(a)) continue;
                        const Caller c = Classify(a);
                        chain += (shown++ ? " < " : "") + (c.external ? std::string(c.ext)
                                                           : c.known  ? fmt::format("{} (0x{})", c.name, apmf::log::Hex(c.rva, 0))
                                                                      : fmt::format("0x{} (id {})", apmf::log::Hex(c.rva, 0), c.id));
                    }
                    const auto* f = RE::TESForm::LookupByID(a_e->baseObject);
                    spdlog::info("[product hold] 0x{} '{}': the conjured 0x{} '{}' LEFT his hand {} ms after it was conjured (cast claim h={}, "
                                 "spell 0x{}, client {}). Taken out by: {}. When the spell simply ends, that is the engine's own effect code.",
                                 apmf::log::Hex(id), a_e->actor->GetName() ? a_e->actor->GetName() : "?", apmf::log::Hex(a_e->baseObject),
                                 f && f->GetName() ? f->GetName() : "?", QueuedAge(apmf::clock::MonotonicMs(), g.atMs), g.castHandle,
                                 apmf::log::Hex(g.spell), apmf::facetattr::NameOr(g.client, "none"), chain);
                } catch (...) {   // nothing may unwind into the engine's unequip
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };
        void WatchUnequips() {
            if (apmf::allowance::SeatVerified(REL::Relocation<std::uintptr_t>{ RELOCATION_ID(14108, 14298) }.address(),
                                              "Travel.ScriptEventSourceHolder.GetSingleton (the conjured weapon's unequip line)")) {
                if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
                    holder->AddEventSink<RE::TESEquipEvent>(UnequipWatch::Get());
                    return;
                }
            }
            spdlog::warn("[product hold] the engine's equip event could not be listened to: an unequip of a conjured weapon is not logged. "
                         "The hold itself is unaffected.");
        }

        // ---- THE THUNK. Same signature as the worker; the two patched E8s land
        // here through one shared trampoline stub. ----
        void SinkThunk(RE::ActorEquipManager* mgr, RE::Actor* actor, RE::TESBoundObject* obj, EquipData* data) {
            // Captured FIRST, before anything else (core/EquipGate.cpp precedent):
            // the genuine site (the E8 is 5 bytes before where it returns to) and
            // this frame's own return slot, from which the caller's slot is a fixed
            // per-site distance.
            const std::uintptr_t site      = reinterpret_cast<std::uintptr_t>(_ReturnAddress()) - 5;
            const auto           myRetSlot = reinterpret_cast<std::uint8_t*>(_AddressOfReturnAddress());

            // #17a condition 5: the player and any unclaimed actor pass through
            // untouched and unlogged. Cheapest checks first.
            if (!actor || !obj || !data || actor->IsPlayerRef()) { g_worker(mgr, actor, obj, data); return; }
            const RE::FormID actorId = actor->GetFormID();
            EquipSetView set;
            // HAND-CLAIM BLOCK (marth 2026-10-06, INVARIANTS #17a condition 5 as amended):
            // an actor with no ch.17 claim is governed here ONLY while a live kIntent_Cast
            // claim holds one of its hands, and then only for an equip competing for that
            // hand (below). No ch.17 claim: the ch.17 masks must say nothing, so the view is
            // emptied (owned=0) and every non-hand verdict is "allow".
            const bool equipClaimed = ControlMap::Get().TryGetEquipSet(actorId, set);
            // ABI v22 (ch.26, marth D4): a FORCED equip preference governs the actor's preferred hands
            // too (core/EquipPreference.h). One relaxed load when no preference is declared anywhere.
            apmf::equippref::ForceView force{};
            const bool forced = apmf::equippref::AnyDeclared() && apmf::equippref::ForcedFor(actorId, force);
            // Review R1 of 188ad9ae: the bound-bow product grant's instance check runs for EVERY actor, before the early
            // return below (a ch.15 claim does not govern here, so a ch.15-only actor leaves at it). The order is the
            // host-tested productgrant::SinkEntry; one relaxed load while no grant exists.
            const bool governed = apmf::productgrant::SinkEntry(
                equipClaimed, forced, [&] { apmf::equipgate::NoteProductEquip(actor, obj); },
                // The product hold (2026-12-23) governs too: a conjured weapon outlives the cast claim that held the hand.
                [&] { return apmf::handblock::AnyHandHeld(actorId) || apmf::equipgate::HoldsProduct(actor); });
            if (!equipClaimed) {
                if (!governed) { g_worker(mgr, actor, obj, data); return; }
                set       = EquipSetView{};
                set.owned = 0;
            }

            // A claimed actor. A non-governed form type (a potion, food, a scroll,
            // an ingredient, a book) passes: the worn set is ARMO/WEAP/AMMO/LIGH
            // only. Logged once per (actor, formType) at debug, not per event.
            const RE::FormType formType = obj->GetFormType();
            if (!IsGovernedType(formType)) {
                if (!equipClaimed) { g_worker(mgr, actor, obj, data); return; }   // not a hand item: not the block's business
                try {
                    if (FirstUngovernedSight(actorId, formType))
                        spdlog::debug("[apmf][equip-obs] actor={} formType=0x{} verdict=allow (not a governed type: "
                                      "ARMO/WEAP/AMMO/LIGH only; first sight, logged once per actor and type) item={} name='{}'",
                                      apmf::log::Hex(actorId), apmf::log::Hex(static_cast<std::uint32_t>(formType), 2),
                                      apmf::log::Hex(obj->GetFormID()), obj->GetName() ? obj->GetName() : "");
                } catch (...) {
                }
                g_worker(mgr, actor, obj, data);
                return;
            }

            // Everything from here is logged (deduped/capped).
            const RE::FormID itemId = obj->GetFormID();
            const int        tls    = t_apmfDepth;
            // ABI v9: what this item competes for, with the slot the engine resolved for it (data->slot: the
            // caller's a_slot or the default slot 38911/37955 picked). ONE map, shared with the enforce pass
            // (Categorize). Computed BEFORE the caller recovery (menu/Equip split 2026-10-18) because the item's
            // Equip FACET (weapon / shield / torch / ammo = EquipWeapon, armor = EquipArmor) keys every counter
            // and ranking below. Pure member reads, so the order changes nothing else.
            const std::uint32_t competes = Categorize(obj, data->slot);
            const apmf::sources::Facet eqFacet = apmf::sources::FacetForEquipCats(competes);

            // HARBINGER 1a: WHO ASKED, recovered by a STACK SCAN (plan "RECOGNITION", LoreRim
            // diag 2026-10-10: UAPNG.dll and EquipmentDurabilitySystem-NG.dll re-patch both E8s
            // AFTER our kDataLoaded verify, so this thunk is reached from THEIR stub: the old
            // `_ReturnAddress()-5` site test missed, the fixed-depth caller read was skipped, and
            // 81 equips were refused as path=Unknown(0)). The frame whose return address is
            // exactly one of our two sites + 5 is EquipObject's (the interposer's own E8 sits at
            // the same address); the frame after it is EquipObject's caller. Frames in between
            // that belong to another module are the INTERPOSERS (a Harbinger source each).
            // The fixed per-site depth survives only as a cross-check on the direct path.
            const InstalledSite* siteSpec = nullptr;
            Caller caller;
            bool   attributed = false;
            apmf::sources::SourceId interposers[4]{ -1, -1, -1, -1 };
            int    nInterposers = 0;
            // D2: the source a deny here is ranked against (kNoSource = not named), and whether the
            // caller is APMF itself (its own enforce equip: never ranked, it is no outside source).
            apmf::sources::SourceId eqSrc      = apmf::sources::kNoSource;
            bool                    selfPath = false;
            // Menu 2026-10-18: the CLIENT of a claim on this actor writing the equip is that claim's OWN client,
            // not an outside write: its hit is deferred (counted below only if a ranking then decides against it
            // for a DIFFERENT client's claim) and its own-claim outcomes go to the separate "own" counter.
            bool                    hitDeferred = false;
            // Rank once as requester (marth 2026-10-18): this call is the QueuedApply leg of a queued equip whose
            // leg 1 was recorded here (`queuedLeg`, `queuedReq`), or a QueuedApply leg with no live record
            // (`queuedMiss`: ranked as Engine, as before).
            bool                    queuedLeg  = false;
            bool                    queuedMiss = false;
            QueuedReq               queuedReq{};
            const auto isOwnClient = [&](apmf::sources::SourceId a_s) -> bool {
                if (a_s == apmf::sources::kNoSource) return false;
                try {
                    if (equipClaimed && set.handle != APMF_API::kInvalidHandle &&
                        apmf::sources::ClientForHandle(set.handle) == a_s) return true;
                    if (forced && apmf::sources::ClientForHandle(force.handle) == a_s) return true;
                    if (apmf::handblock::AnyHandHeld(actorId)) {
                        const auto ch = apmf::facetattr::CastClaimHandle(actorId);
                        if (ch != APMF_API::kInvalidHandle && apmf::sources::ClientForHandle(ch) == a_s) return true;
                    }
                } catch (...) {
                }
                return false;
            };
            const auto noteSrcHit = [&](apmf::sources::SourceId a_s) {
                if (isOwnClient(a_s)) hitDeferred = true;
                else apmf::sources::NoteHit(a_s, eqFacet);
            };
            try {   // nothing may unwind into the engine's equip frame (a failure = unattributed = allowed)
                void* frames[kScanFrames]{};
                const unsigned short n = RtlCaptureStackBackTrace(0, kScanFrames, frames, nullptr);
                int at = -1;
                for (int i = 0; i < n && at < 0; ++i) {
                    const auto f = reinterpret_cast<std::uintptr_t>(frames[i]);
                    for (const auto& s : g_sites) {
                        if (s.addr && f == s.addr + 5) { siteSpec = &s; at = i; break; }
                    }
                }
                if (at >= 0 && at + 1 < n) {
                    caller     = Classify(reinterpret_cast<std::uintptr_t>(frames[at + 1]));
                    // Positively identified: a named path, an engine id, or a NAMED external module.
                    attributed = caller.known || caller.id != 0 ||
                                 (caller.external && caller.ext[0] != '\0' && std::strcmp(caller.ext, "?") != 0);
                    // interposers: frames between this thunk's own frame and EquipObject's
                    for (int i = 1; i < at && nInterposers < 4; ++i) {
                        const auto src = apmf::sources::ForAddress(reinterpret_cast<std::uintptr_t>(frames[i]),
                                                                   apmf::sources::Kind::kInterposer);
                        if (src >= 0 && src != apmf::sources::kEngineSource) {
                            bool dup = false;
                            for (int k = 0; k < nInterposers; ++k) dup = dup || interposers[k] == src;
                            if (!dup) interposers[nInterposers++] = src;
                        }
                    }
                    // Cross-check (direct path only): the old fixed-depth read must name the same caller.
                    if (siteSpec && site == siteSpec->addr && siteSpec->depth) {
                        std::uintptr_t ret = 0;
                        std::memcpy(&ret, myRetSlot + siteSpec->depth, sizeof(ret));
                        if (ret != reinterpret_cast<std::uintptr_t>(frames[at + 1]) &&
                            !g_scanMismatchLogged.exchange(true, std::memory_order_relaxed)) {
                            spdlog::warn("[apmf][equip-sink] stack-scan caller 0x{} differs from the fixed-depth read "
                                         "0x{} at {}+0x{} (logged once). The stack scan is used.",
                                         apmf::log::Hex(reinterpret_cast<std::uintptr_t>(frames[at + 1]) - g_base, 0),
                                         apmf::log::Hex(ret - g_base, 0), siteSpec->id, apmf::log::Hex(siteSpec->off, 0));
                        }
                    }
                }
                for (int k = 0; k < nInterposers; ++k)
                    apmf::sources::NoteHit(interposers[k], eqFacet);
                // ClickUp 86e3q082a STEP 2: a Papyrus equip ranks as the PLUGIN that owns the calling script
                // (core/PapyrusCaller.h ScriptSource) when an equip native (Actor.EquipItem / EquipItemEx /
                // EquipItemById) runs on this thread; DirectCalls when it cannot be attributed. The console is
                // not a native and stays DirectCalls.
                const auto callerAddr = (at >= 0 && at + 1 < n) ? reinterpret_cast<std::uintptr_t>(frames[at + 1]) : 0;
                if (caller.external && caller.kind == PathKind::kScript) {
                    eqSrc = apmf::facetattr::PapyrusOwnerOr(apmf::sources::kDirectSource, eqFacet, callerAddr, actorId, itemId);
                    noteSrcHit(eqSrc);
                } else if (caller.external && apmf::sources::IsSelf(reinterpret_cast<std::uintptr_t>(frames[at + 1]))) {
                    // APMF's own enforce equip (channels/EquipAuthority.cpp): not an outside source.
                    selfPath = true;
                } else if (caller.external && attributed) {
                    // STEP 2: an equip native running on this thread sees THROUGH an entry detour on
                    // EquipObject (FollowerEquipControl.dll, the SOS report): the script's plugin, not the DLL.
                    if (const auto ps = apmf::papyruscaller::ScriptSource(eqFacet, callerAddr, actorId, itemId); ps != apmf::sources::kNoSource) {
                        eqSrc = ps;
                        noteSrcHit(eqSrc);
                    } else if (const auto ext = apmf::sources::Register(caller.ext, apmf::sources::Kind::kPlugin); ext >= 0) {
                        eqSrc = ext;
                        noteSrcHit(eqSrc);
                    }
                } else if (attributed && caller.known && std::strcmp(caller.name, "QueuedApply") == 0 &&
                           ConsumeQueued(actorId, itemId, data->extra, apmf::clock::MonotonicMs(), queuedReq)) {
                    // The deferred apply of a queued equip whose leg 1 this seat saw: ranked as THAT requester
                    // (its source, its self / unattributed state, its path kind), never as Engine. Its hit was
                    // counted on leg 1.
                    queuedLeg   = true;
                    eqSrc       = queuedReq.src;
                    selfPath    = queuedReq.self;
                    attributed  = queuedReq.attributed;
                    caller.kind = queuedReq.kind;
                } else if (attributed) {
                    // A named engine path (the player's own menu included, which stays exempt below)
                    // ranks as "Engine"; the console as DirectCalls; Papyrus (the Script path, Actor.EquipItem's
                    // native body) as the plugin that owns the calling script (step 2), else DirectCalls.
                    // A QueuedApply leg with no live leg-1 record lands here too (ranked as Engine, logged).
                    queuedMiss = caller.known && std::strcmp(caller.name, "QueuedApply") == 0;
                    eqSrc = caller.kind == PathKind::kScript
                              ? apmf::facetattr::PapyrusOwnerOr(apmf::sources::kDirectSource, eqFacet, callerAddr, actorId, itemId)
                          : caller.kind == PathKind::kConsole ? apmf::sources::kDirectSource
                                                              : apmf::sources::kEngineSource;
                    noteSrcHit(eqSrc);
                }
            } catch (...) {
                attributed = false;
                siteSpec   = nullptr;
                caller     = Caller{};
                eqSrc        = apmf::sources::kNoSource;
                selfPath   = false;
                queuedLeg  = false;
                queuedMiss = false;
            }
            // ClickUp 86e3q082a, the PASSIVE Papyrus-caller probe ([Probe] bPapyrusCaller, core/PapyrusCaller.h):
            // logs the script, its owner and the owning file next to what this equip ranks as here (ranked-as,
            // since step 2 the script's plugin when it is attributed). The probe line changes nothing. APMF's own
            // equip and the deferred leg of a queued equip (no native is running then) are skipped.
            if (apmf::papyruscaller::Installed() && !selfPath && !queuedLeg) {
                try {
                    const std::string rankedAs = eqSrc != apmf::sources::kNoSource ? std::string(apmf::sources::Name(eqSrc))
                                                 : attributed                      ? std::string("(not ranked)")
                                                                                   : std::string("Unattributed");
                    apmf::papyruscaller::ProbeEquip(actorId, itemId, caller.external ? caller.ext : caller.name,
                                                    caller.kind == PathKind::kScript, rankedAs.c_str());
                } catch (...) {
                }
            }
            // Leg 1 of a QUEUED equip (q=1) that reaches the worker: remember who asked, so the QueuedApply leg
            // is ranked as this requester (above). Called AFTER the worker, because the worker may null
            // `data->extra` (an empty list, AE 38929+0x25C) before it queues, and the node carries what it
            // queued. Only when the worker ran (a refused equip queues nothing). Never throws into the frame.
            const auto recordIfQueued = [&]() {
                if (!data->queue || queuedLeg) return;
                try {
                    QueuedReq r;
                    r.actor      = actorId;
                    r.item       = itemId;
                    r.extra      = data->extra;
                    r.src        = eqSrc;
                    r.claim      = set.handle;
                    r.atMs       = apmf::clock::MonotonicMs();
                    r.kind       = caller.kind;
                    r.self       = selfPath;
                    r.attributed = attributed;
                    RecordQueued(r);
                } catch (...) {
                }
            };

            // The claim's owned/denied masks came out of the SAME snapshot read as the
            // set, so the two can never be from different generations.
            // THE shared ch.17 verdict (DeclaredSetVerdict): the same function the 0x0F selection
            // seat (core/HandBlock.cpp) and the enforce pass's unequip call, so they cannot disagree.
            // An actor here only through the hand block / force has an emptied view (owned=0,
            // denied=0): refuse is false.
            // ABI v25: for a form the set declares ONLY by instance (uid), the in-set test needs the
            // instance this equip names: EquipObject's a_extraData (EquipData+0x00; null = names none).
            // Read only then (the list's read lock, which EquipObject took on this thread just before).
            EquipInstance inst{};
            if (equipClaimed && InstanceOnly(set, itemId)) {
                try {
                    inst.named = data->extra != nullptr;
                    inst.uid   = inst.named ? ExtraUid(data->extra) : 0;
                } catch (...) {
                    inst = EquipInstance{};   // never unwind into the engine's frame; names nothing -> off-set
                }
            }
            const DeclaredVerdict dv       = DeclaredSetVerdict(set, itemId, competes, inst);
            const bool            blacked  = dv.blacked;
            const bool            ownedCat = dv.ownedCat;

            // The hand-claim block: which hand(s) this equip competes for are held by a
            // live cast claim (a deny-only floor included), the claim's own spell/proxy
            // excepted. One RCU read per hand. An actor reached here only through the
            // block (no ch.17 claim) whose equip does not touch a held hand leaves exactly
            // as before: untouched and unlogged. A spells-only floor (ABI v20,
            // kCastFlag_FloorSpellsOnly) holds its hand here only against a staff (the one
            // spell-like governed type; a spell or scroll never reaches this worker), so a
            // one-hander, shield or torch into it passes. A two-hander, a bow or a no-hand
            // item competes for the other hand too and is still refused by a claim there.
            apmf::handblock::HandHold hold{};
            const bool handHeld = apmf::handblock::HeldFor(actorId, competes, itemId,
                                                           apmf::handblock::SpellLike(obj), hold);
            // ch.26 force: the preferred hands this item competes for without being preferred there.
            const std::uint32_t forceMask = forced ? apmf::equippref::ForceRefusal(force, itemId, competes) : 0u;

            // BOUND-BOW PLAN 1.3 (2026-12-15): THE PRODUCT OF A LIVE CAST CLAIM. On the engine's BoundItem path ONLY
            // (a conjured bound weapon equipping itself, AE 38898 / SE 37942; 38898 is MAPPED on 1.7.104), an item
            // that is the product of a LIVE driving ch.8b claim's spell on this actor (equipgate::ProductAdmission,
            // live case only here) is that client's own declared outcome. The ch.17 declared set of the SAME client
            // does not refuse it (step 5 below, never a denied category or item: `blacked` stands). Another client's
            // product is attributed to THAT client (the source that caused it), not Engine, and ranked as usual, at the
            // ch.17 step ONLY (`ch17Src`, review F2 of 91c0e792): the hand-claim block and the ch.26 force step keep
            // ranking the equip's own source (`eqSrc`) exactly as before the batch (plan 1.3 scope).
            // Every let-through of a live product on this path records the grant the 0x0F seats and the enforce
            // pass read while the item stays in a hand, the pass-through just below included (an actor with a ch.15
            // claim and no ch.17 claim: the hand-claim block already lets the product through).
            // `!queuedLeg` loses nothing (review F6 of 91c0e792, disassembly 2026-12-15): the BoundItem caller passes
            // queue = 0 on every runtime, so its equip never has a QueuedApply leg. 1.6.1170 38898+0x25F (0x6C9D7F ->
            // EquipObject 38894 0x6C9820), 1.5.97 37942+0x20A (0x637EEA -> 37938 0x637A80) and 1.7.104 0x6DC610+0x25F
            // (0x6DC86F -> 0x6DC310) all set [rsp+0x30] (a_queueEquip) = 0, [rsp+0x38] force = 1, [rsp+0x40] sounds = 1,
            // [rsp+0x48] applyNow = 1, count 1, extra null; EquipObject copies a_queueEquip into EquipData+0x20 verbatim
            // (1.6.1170 0x6C9820: movzx [rsp+0xb0] -> [rsp+0x48] of the EquipData at rsp+0x28), so `data->queue` is 0 and
            // recordIfQueued records nothing for it.
            apmf::equipgate::ProductWhy product{};
            apmf::sources::SourceId     ch17Src = eqSrc;   // the source the ch.17 declared-set step is ranked against
            const bool boundPath = attributed && !selfPath && !queuedLeg && caller.known && !caller.external &&
                                   std::strcmp(caller.name, "BoundItem") == 0;
            if (boundPath) {
                product = apmf::equipgate::ProductAdmission(actorId, itemId, equipClaimed ? set.handle : APMF_API::kInvalidHandle,
                                                            dv.blacked, /*allowGrant*/ false, /*heldNow*/ false);
                // Review F1 of 91c0e792: a conjure here that is NOT a live claim's product (the AI's own cast of the same
                // base WEAP, or the claim already gone) ends any grant for (actor, item) from an earlier instance. An
                // actor nothing here governs never reaches this line: NoteProductEquip at the thunk's entry covers it
                // (review R1 of 188ad9ae). A live let-through below records its own grant. Never throws.
                if (!product.live) apmf::equipgate::ForgetProductGrant(actorId, itemId);
                if (product.product && !product.admit && product.client != apmf::sources::kNoSource)
                    ch17Src = product.client;   // the source that caused this equip, ranked like any other (ch.17 step only)
            } else if (obj->GetFormType() == RE::FormType::Weapon) {
                // EVERY OTHER PATH asks the same reader the 0x0F seats ask, with the grant (2026-12-23): the combat AI's own equip of
                // the conjured bow was refused here after its selection seat had said yes (Deck 2026-12-22, the LOOP line). Only
                // `admit` is used (step 5); a live one is recorded below like the BoundItem equip, so the hold covers a re-equip.
                const bool heldNow = actor->GetEquippedObject(/*left*/ false) == obj || actor->GetEquippedObject(/*left*/ true) == obj;
                product = apmf::equipgate::ProductAdmission(actorId, itemId, equipClaimed ? set.handle : APMF_API::kInvalidHandle,
                                                            dv.blacked, /*allowGrant*/ true, heldNow);
            }
            // THE PRODUCT HOLD (2026-12-23, core/ProductGrant.h): the hand holds the weapon a cast claim conjured; `holdStake` = and this
            // item competes for that hand. A conjured weapon equipping itself asks as the client that conjured it; APMF's own enforce equip as the client
            // of the declaration it enforces (it skips a hand with its own client's product, so only a DENIED product or another
            // client's gets here). Two hand reads, only for an item that competes for a hand.
            const apmf::sources::SourceId holdSrc = boundPath && product.product && product.client != apmf::sources::kNoSource ? product.client
                                                    : selfPath ? apmf::sources::ClientForHandle(set.handle) : eqSrc;
            const auto pHold = apmf::equipgate::ProductHold(actor, itemId, competes, eqFacet, holdSrc, caller.kind == PathKind::kPlayerMenu);
            const bool holdStake = pHold.ask != apmf::productgrant::HoldAsk::kNone;

            if (!equipClaimed && !handHeld && !forceMask && !holdStake) {
                // Recorded before AND after the worker, as on the claimed path below (review R2 of 188ad9ae).
                if (product.live) apmf::equipgate::RecordProductGrant(actorId, itemId, product);   // never throws
                g_worker(mgr, actor, obj, data);
                recordIfQueued();
                if (product.live) apmf::equipgate::RecordProductGrant(actorId, itemId, product);   // never throws
                return;
            }

            const bool observe    = dv.observe;   // every category alike (no armor-only carve-out since 2026-10-13)
            // ClickUp 86e3q082a STEP 2 (marth 2026-10-27 ruling 3): no script exemption. A Papyrus equip ranks as
            // its script's plugin and a console equip as DirectCalls, on every step below, like any source.
            // [EquipAuthority] bEquipDenyScript is retired and kEquipAuth_DenyScript adds nothing any more.
            // ABI v8: the player's own equips on the actor (the trade/gift menu)
            // pass by default -- player agency; a client wanting the strict form
            // sets kEquipAuth_DenyPlayerMenu on its claim. No INI twin.
            const bool denyPlayerMenu = (set.flags & APMF_API::kEquipAuth_DenyPlayerMenu) != 0;
            const bool playerMenuPath = (caller.kind == PathKind::kPlayerMenu);

            // The verdict (ABI v9). Order matters and is the whole policy:
            //   0. (retired by step 2, ClickUp 86e3q082a: script/console equips are ranked like any source)
            //   1. a PlayerMenu equip without DenyPlayerMenu            -> allow (player agency; above both masks)
            //   1a. competes for a hand a live CAST claim holds         -> deny, even if in-set (the hand-claim
            //       block, marth 2026-10-06: "harbinger taking a hand for an action means other actions on that
            //       hand are blocked for the duration"). Enforced whatever ch.17's observe-only says: it is the
            //       cast claim's rule, not the declared set's. [HandBlock] bHandClaimBlocksEquip=0 turns it off.
            //   1b. competes for a hand holding a cast claim's PRODUCT  -> deny, ranked as 1a with the client that
            //       conjured it, even if in-set (the product hold). Not the player's menu, not that client itself.
            //   2. competes for a DENIED category                       -> deny, even if in-set
            //   3. competes for an OWNED category, no declaration yet   -> allow (declare->enforce)
            //   4. competes for an OWNED category, a declared item      -> allow
            //   5. competes for an OWNED category, off-set              -> deny
            //   6. competes for nothing the claim holds                 -> allow (owned=0)
            // Observe-only (INI or the claim's bit) turns each deny into `would-deny`.
            // Default scope {All, 0} makes 2 unreachable and 6 unreachable, so a
            // v7/v8 client sees exactly the v8 verdict table.
            // `tls` is a LOG FIELD ONLY, never a bypass (Fable tier-3 on d1aa66b,
            // SEV-4 #4): APMF's own Enforce equips are in-set by construction, so
            // they pass on the in-set test. The worker family's 38913/37957 re-entry
            // beneath one of them re-equips the DISPLACED item into the other hand
            // with a NULL extra list: in-set by base form as before, but since ABI
            // v25 refused for a form declared only by uid (it names no copy), which
            // is correct (only the named copy may go on). Letting tls>0 bypass the set would have let a second
            // copy of a DISPLACED off-set item ride back in on that re-entry, and
            // made probe criterion 2 ("zero would-deny with tls>0") vacuous.
            // D2 (marth 2026-10-12): EVERY deny below is RANKED: it stands only while the claim
            // behind it outranks the equip's source on the Equip facet (RankEquipDeny). A source that
            // outranks the claim keeps its equip (logged `STANDS`, counted stood). APMF's own enforce
            // equip is not an outside source and is not ranked. The exemptions keep their places: an
            // unattributed equip is the degrade rule (allowed) unless [UnknownSources] Equip=override,
            // the player's own menu equip is player agency (allowed, force included). A script equip is
            // ranked as its script's plugin and a console equip as DirectCalls (step 2: no exemption).
            // The ch.26 FORCE step (ABI v22) is ranked too; a forced refusal the sliders
            // do not allow is a FORCE ANOMALY (marth D4): not applied, logged at warn, counted.
            const char*        verdict    = "allow";
            bool               callWorker = true;
            bool               refuse     = false;
            bool               handBlock  = false;
            bool               prodHold   = false;
            bool               forceDeny  = false;
            bool               anomaly    = false;
            bool               ownClient  = false;   // F1: the forced preference's own client made this equip
            bool               ownerBound = false;   // ch.17: the claim's own client's equip, refused (binds its owner)
            bool               deniedRoute = false;  // review F1: a denied-category refusal on a route that is otherwise exempt
            bool               productAdmit = false; // bound-bow plan 1.3: step 5 overridden for the client's own product
            apmf::facetattr::Verdict lastV{};          // the verdict of the most recent ranking
            const char*        standsWhat = nullptr;   // the deny the sliders did not allow (log + counters)
            apmf::facetattr::Verdict standsV{};
            APMF_API::Handle   standsH    = APMF_API::kInvalidHandle;
            apmf::facetattr::Verdict denyV{};          // the verdict of the deny that is applied (counters)
            const bool unknownRanked = !attributed && apmf::sources::OverrideUnknown(eqFacet);
            // `a_src`: the source ranked against the claim. Every step passes `eqSrc` except the ch.17 declared-set step,
            // which passes `ch17Src` (a cast claim's product attributed to its client, bound-bow plan 1.3 / review F2).
            auto ranked = [&](APMF_API::Handle a_h, const char* a_what, apmf::sources::SourceId a_src, bool a_bindsOwner = false,
                              bool a_rankUnknown = false) {
                if (selfPath) return true;   // APMF's own equip: unranked, exactly as before
                apmf::facetattr::Verdict v{};
                bool                     bound = false;
                try {
                    v = RankEquipDeny(eqFacet, a_h, a_src, a_bindsOwner, bound, a_rankUnknown);
                } catch (...) {
                    v     = apmf::facetattr::Verdict{};   // a registry throw never denies (the degrade direction)
                    bound = false;
                }
                if (a_bindsOwner) ownerBound = bound;
                lastV = v;
                if (v.enforce) { denyV = v; return true; }
                if (!standsWhat) { standsWhat = a_what; standsV = v; standsH = a_h; }
                return false;
            };
            // DENIED CATEGORY, EVERY ROUTE (2026-10-13 review F1, marth: "The trade menu should allow the
            // item to be traded, but the NPC should never equip it"). An item competing for a category the
            // ch.17 claim DENIES is refused from the player's menu (as if kEquipAuth_DenyPlayerMenu), from
            // Papyrus / console (ranked like any source since step 2) and from an unattributed caller (ranked as
            // the Unattributed source instead of the degrade rule). It is still RANKED: a source the user
            // raised above the claim keeps its equip. Inventory moves are not equips and are never touched.
            // An off-set item in an OWNED, not denied, category keeps every exemption exactly as before.
            const bool degradeAllow = !attributed && !unknownRanked;
            const bool playerAgency = playerMenuPath && !denyPlayerMenu;
            if (degradeAllow && !dv.blacked) {
                // THE DEGRADE RULE (Harbinger 1a, Q4): the caller could not be recovered, so this
                // equip is NEVER denied -- it may be a script, console or player-menu equip.
                verdict = "allow (unattributed: caller not recovered)";
            } else if (playerAgency && !dv.blacked) {
                verdict = handHeld ? "allow (player agency; hand held by a cast claim)" : "allow (player agency)";
            } else {
                // Reached only because the item is in a denied category: the hand block and the force step
                // keep the exemption that would have applied, only the ch.17 denied-category step runs.
                const bool onlyForDenied = degradeAllow || playerAgency;   // implies dv.blacked here
                if (handHeld && !onlyForDenied)
                    handBlock = ranked(apmf::facetattr::CastClaimHandle(actorId), "the hand-claim block", eqSrc);
                if (!handBlock && !onlyForDenied && pHold.ask == apmf::productgrant::HoldAsk::kRank) {
                    prodHold = pHold.refuse;
                    lastV    = pHold.v;
                    if (prodHold) denyV = pHold.v;
                    else if (!standsWhat) { standsWhat = "the product hold"; standsV = pHold.v; standsH = pHold.held.grant.castHandle; }
                }
                if (handBlock || prodHold) {
                    // refused already: the ch.17 step has nothing to add
                } else if (dv.refuse && product.admit && !dv.blacked) {
                    productAdmit = true;   // bound-bow plan 1.3: the client's own cast's product, no ranking
                } else if (dv.refuse) {
                    refuse = ranked(set.handle, "the ch.17 declared set", ch17Src, /*bindsOwner*/ true, /*rankUnknown*/ dv.blacked);
                    deniedRoute = refuse && dv.blacked && onlyForDenied;
                }
                if (!handBlock && !prodHold && !refuse && forceMask && !selfPath && !onlyForDenied) {
                    forceDeny = ranked(force.handle, "the FORCED equip preference", eqSrc);
                    // F1 (review of 7cda290): the claim's OWN client equipping into its own forced hand ties
                    // with its claim and stands by the facet rule. That is not a slider violation: a separate
                    // verdict, counted apart and logged at info, never a FORCE ANOMALY.
                    ownClient = !forceDeny && lastV.src != apmf::sources::kNoSource && lastV.src == lastV.client;
                    anomaly   = !forceDeny && !ownClient;
                }
                if (!handBlock && !prodHold && !refuse && !forceDeny)
                    verdict = anomaly      ? "allow (FORCE ANOMALY: the source outranks the forced preference)"
                            : ownClient    ? "allow (own client: the forced preference's own client equipped it)"
                            : productAdmit ? "allow (the product of the client's own cast claim)"
                            : standsWhat   ? "allow (the source outranks the claim: its equip stands)"
                                         : "allow";   // owned=0 / in-set: nothing the claims hold is at stake
            }
            if (forceDeny) {
                verdict    = "deny (forced equip preference: not preferred for this hand)";
                callWorker = false;
            }
            if (handBlock) {
                // Says WHAT holds the hand (a driving claim, a deny-only floor, or a
                // spells-only floor refusing a staff). `verdict` is stored as a pointer by
                // castobserve::NoteEquip, so every text here is a string literal.
                const bool r = (hold.held & APMF_API::kEquipCat_Right) != 0;
                const bool l = (hold.held & APMF_API::kEquipCat_Left) != 0;
                const bool spellsOnly = (!r || hold.spellsOnlyR) && (!l || hold.spellsOnlyL);
                const bool floorOnly  = (!r || hold.denyOnlyR) && (!l || hold.denyOnlyL);
                // A MIXED hold (e.g. R on a spells-only floor, L under a driving claim) matches
                // neither floor label, so it reads "a cast claim" for the whole pair (APMF-B67
                // F6: label only, the refusal is right). The label names the claim, not each hand.
                if (r && l)
                    verdict = spellsOnly ? "deny (hands R+L held by a spells-only floor: a staff)"
                            : floorOnly  ? "deny (hands R+L held by a deny-only floor)"
                                         : "deny (hands R+L held by a cast claim)";
                else if (r)
                    verdict = spellsOnly ? "deny (hand R held by a spells-only floor: a staff)"
                            : floorOnly  ? "deny (hand R held by a deny-only floor)"
                                         : "deny (hand R held by a cast claim)";
                else
                    verdict = spellsOnly ? "deny (hand L held by a spells-only floor: a staff)"
                            : floorOnly  ? "deny (hand L held by a deny-only floor)"
                                         : "deny (hand L held by a cast claim)";
                callWorker = false;
            } else if (prodHold) {
                verdict    = "deny (hand held by the product of a cast claim)";
                callWorker = false;
                apmf::equipgate::NoteHoldRefused();
            } else if (refuse) {
                // Which deny: the item list, or the category mask (ABI v33's `itemDenied`).
                const bool byItem = dv.itemDenied;
                if (observe) verdict = ownerBound  ? "would-deny (the claim binds its own client)"
                                     : deniedRoute ? (byItem ? "would-deny (on the item deny list: no route is exempt)"
                                                             : "would-deny (denied category: no route is exempt)")
                                     : byItem      ? "would-deny (on the item deny list)"
                                     : dv.blacked  ? "would-deny (a denied category)"
                                                   : "would-deny";
                else {
                    verdict    = ownerBound  ? "deny (the claim binds its own client)"
                               : deniedRoute ? (playerMenuPath ? (byItem ? "deny (on the item deny list: the player's menu may trade it, the NPC never equips it)"
                                                                         : "deny (denied category: the player's menu may trade it, the NPC never equips it)")
                                                               : (byItem ? "deny (on the item deny list: no route is exempt)"
                                                                         : "deny (denied category: no route is exempt)"))
                               : byItem      ? "deny (on the item deny list)"
                               : dv.blacked  ? "deny (a denied category)"
                                             : "deny";
                    callWorker = false;
                }
            }
            // Review F1: a denied-category item the sink lets ON (its source outranks the claim) is recorded
            // with that source, so the enforce pass does not strip it (WornDeniedRefused). Wrapped: nothing
            // may unwind into the engine's equip frame.
            try {
                if (equipClaimed && dv.blacked && !selfPath) {
                    if (callWorker && !refuse)
                        RecordStood(actorId, itemId, ch17Src != apmf::sources::kNoSource ? ch17Src : apmf::sources::kUnattributedSource,
                                    set.handle);
                    else if (!callWorker)
                        ForgetStood(actorId, itemId);
                }
            } catch (...) {
            }
            // Bound-bow plan 1.3: a live product let through on the BoundItem path is granted while it stays in a hand,
            // whatever let it through. One line per (actor, item, site) with the claim and spell. Wrapped.
            // This first record covers a combat-thread 0x0F read that sees the item in the hand before the record after
            // the worker (end of this function) when the claim ends in that window: the live case is gone there and
            // without a grant the held bow would be refused. A read before the worker placed the item answers no and
            // erases nothing (review R2 of 188ad9ae).
            try {
                if (product.live && callWorker) apmf::equipgate::RecordProductGrant(actorId, itemId, product);
                if (product.product && apmf::equipgate::ProductSiteFirst(actorId, itemId, boundPath ? 0x17u : 0x1717u))
                    spdlog::info("[apmf][equip-obs] actor={} item={} path={}: the product of the {} cast claim h={} "
                                 "(spell 0x{}, client {}) -> {}{}. Logged once per (actor, item).",
                                 apmf::log::Hex(actorId), apmf::log::Hex(itemId),
                                 caller.external ? caller.ext : caller.known ? caller.name : "Unknown",
                                 product.live ? "live" : "held (its grant)", product.castHandle,
                                 apmf::log::Hex(product.spell), apmf::facetattr::NameOr(product.client, "none"), verdict,
                                 productAdmit           ? " (the ch.17 declared set of the same client admits it)"
                                 : product.blackedSame  ? " (the client DENIES a category or item its own cast's product "
                                                          "needs: an explicit deny is not overridden)"
                                 : product.client != apmf::sources::kNoSource && equipClaimed && !product.admit
                                     ? " (another client's claim: attributed to the cast claim's client and ranked)"
                                     : "");
            } catch (...) {
            }
            // WHO WANTED THE HAND A CONJURED WEAPON IS IN: one line for every equip at stake, refused or let through. Wrapped.
            try {
                if (holdStake && apmf::facetattr::LineDue(eqFacet, actorId, itemId ^ 0x5000u, apmf::equipgate::kHoldLineMs)) {
                    using apmf::productgrant::HoldAsk;
                    const std::string by = !attributed ? std::string("a caller not recovered")
                                           : fmt::format("{}{} (ret 0x{}, asks as {})", caller.external ? caller.ext : caller.known ? caller.name : "Unknown",
                                                         queuedLeg ? " of a queued equip" : "", apmf::log::Hex(caller.rva, 0),
                                                         apmf::facetattr::NameOr(holdSrc, "nobody"));
                    const std::string why = prodHold ? fmt::format("REFUSED (priority {} over {})", pHold.v.claimPrio, pHold.v.srcPrio)
                                            : !callWorker ? std::string("refused by another rule")
                                            : pHold.ask == HoldAsk::kPlayerMenu ? std::string("let through: the player's own menu")
                                            : pHold.ask == HoldAsk::kOwnClient  ? std::string("let through: the client that conjured it replaces it")
                                            : pHold.v.unknown ? std::string("let through: the caller has no name (the degrade rule)")
                                                              : fmt::format("let through: priority {} does not outrank {}", pHold.v.claimPrio, pHold.v.srcPrio);
                    spdlog::info("[product hold] 0x{} '{}': {} wants 0x{} '{}' in it, {}. {}. verdict={}", apmf::log::Hex(actorId),
                                 actor->GetName() ? actor->GetName() : "?", apmf::equipgate::HeldText(pHold.held), apmf::log::Hex(itemId),
                                 obj->GetName() ? obj->GetName() : "", by, why, verdict);
                }
            } catch (...) {
            }
            // D2 counters + the STANDS / FORCE ANOMALY lines. Wrapped: nothing may unwind into the
            // engine's equip frame. The source's hit was counted when the caller was named.
            try {
                namespace src_ = apmf::sources;
                // The source's deferred hit (isOwnClient above), counted once and only against a claim that is not
                // the source's own.
                const auto flushHit = [&]() {
                    if (hitDeferred && eqSrc != src_::kNoSource) src_::NoteHit(eqSrc, eqFacet);
                    hitDeferred = false;
                };
                bool ownCounted = false;   // an Own site below already counted this equip (never twice)
                if (!callWorker && !selfPath && denyV.src != src_::kNoSource) {
                    if (denyV.src == denyV.client) {
                        ownCounted = true;
                        src_::NoteOwn(denyV.src, eqFacet);   // the claim binds its OWN client: not Blocked, not Served
                    } else {
                        flushHit();
                        src_::NoteOverruled(denyV.src, eqFacet);
                        src_::NoteServed(denyV.client, eqFacet);   // ch.17: a foreign equip refused for the claim
                    }
                }
                if (forceDeny) apmf::equippref::NoteForceDeny(actorId);
                // A QueuedApply leg ranked as its requester (queuedLeg) repeats leg 1's outcome: a STANDS / own-client
                // / anomaly verdict was counted on leg 1, so it is not counted twice (rank once). An applied deny
                // above still counts: the claim changed between the legs.
                if (ownClient && !queuedLeg) {
                    apmf::equippref::NoteForceOwnClient(actorId);
                    ownCounted = true;
                    src_::NoteOwn(lastV.src, eqFacet);
                    if (apmf::facetattr::LineDue(eqFacet, actorId, itemId ^ 0x2600u))
                        spdlog::info("[apmf][equip-obs] actor={} item={} own client: the forced equip preference's "
                                     "own client ({}) equipped an item it does not prefer for that hand; its own "
                                     "equip stands (a tie with its own claim), not counted as a force anomaly.",
                                     apmf::log::Hex(actorId), apmf::log::Hex(itemId),
                                     apmf::facetattr::NameOr(lastV.client, "?"));
                }
                if (standsWhat && !(ownClient && standsH == force.handle) && !queuedLeg) {
                    if (standsV.src != src_::kNoSource) {
                        if (standsV.src == standsV.client) {
                            ownCounted = true;
                            src_::NoteOwn(standsV.src, eqFacet);   // the source IS the claim's client: a tie with its own claim
                        } else {
                            flushHit();
                            src_::NoteStood(standsV.src, eqFacet);
                        }
                    }
                    if (anomaly) apmf::equippref::NoteForceAnomaly(actorId);
                    if (apmf::facetattr::LineDue(eqFacet, actorId, itemId ^ (anomaly ? 0x26u : 0x17u))) {
                        const auto line = fmt::format(
                            "[apmf][equip-obs] actor={} item={} {}: {} would refuse this equip -- {}, so it STANDS{}.",
                            apmf::log::Hex(actorId), apmf::log::Hex(itemId), anomaly ? "FORCE ANOMALY" : "ranked",
                            standsWhat, apmf::facetattr::WhyStands(eqFacet, standsV, standsH),
                            anomaly ? " (marth D4: a forced escalation must not override a source that outranks "
                                      "it; investigate)" : "");
                        if (anomaly) spdlog::warn("{}", line);
                        else spdlog::info("{}", line);
                    }
                }
                // The leak (menu honest labels, 2026-11-01): a deferred hit that nothing foreign denied or stood was never
                // flushed, so an uncontested equip by the claim's own client counted nowhere. It is the client acting on
                // its own claim: count it as Own (never a Hit, same as every other Own site). Once per equip, and not on a
                // QueuedApply leg 2 (leg 1 counted it).
                if (hitDeferred && eqSrc != src_::kNoSource && !ownCounted && !queuedLeg)
                    src_::NoteOwn(eqSrc, eqFacet);
                hitDeferred = false;
            } catch (...) {
            }

            // Log line (Docs/INTEGRATION.md's probe criteria parse these fields).
            // Wrapped: nothing in the logging path may unwind into the engine's
            // equip frame (a bad_alloc here must cost a log line, never a CTD).
            try {
                // castobs interrupt attribution (passive): "any equip in the last 100 ms". Inside
                // the try (review F7): its map insert may allocate, and nothing may unwind into
                // the engine's equip frame.
                if (!attributed && !queuedLeg)   // a queued leg of an unattributed leg 1 was counted there
                    apmf::sources::Unattributed(eqFacet, actorId,
                                                "an engine equip reached the equip sink with no recoverable caller");
                apmf::castobserve::NoteEquip(actorId, itemId,
                                             queuedLeg ? "QueuedApply" : !attributed ? "Unattributed" : caller.external ? "External" : (caller.known ? caller.name : "Unknown"),
                                             verdict);
                const auto     nowMs = apmf::clock::MonotonicMs();
                if (!callWorker && !queuedLeg && !caller.external && caller.known && std::strcmp(caller.name, "CombatNode") == 0) {
                    if (const auto times = NoteLoop(actorId, itemId, nowMs))
                        spdlog::warn("[equip sink] LOOP 0x{} item=0x{} '{}' refused {}x in 10 s from the combat AI: either no "
                                     "selection seat asks this deny for the class ({}), or the deny keeps coming and going. verdict={}, {} refusal(s) since the last such "
                                     "line (one a minute per actor and item)",
                                     apmf::log::Hex(actorId), apmf::log::Hex(itemId), obj->GetName() ? obj->GetName() : "",
                                     std::tuple_size_v<decltype(LoopWatch::at)>, CombatItemClassOf(obj), verdict, times);
                }
                const std::uint64_t pathKey = caller.external
                    ? (0x8000000000000000ull ^ std::hash<std::string_view>{}(caller.ext))
                    : caller.id;
                const std::uint64_t key = ((static_cast<std::uint64_t>(actorId) << 32) | itemId) ^ (pathKey * 0x9E3779B97F4A7C15ull);
                std::uint32_t drops = 0;
                const bool admit = AdmitLog(key, nowMs, drops);
                if (queuedMiss && FirstQueuedMiss(actorId, itemId))
                    spdlog::info("[apmf][equip-obs] actor={} item={} QueuedApply leg with no live leg-1 record (none within "
                                 "{} ms, or leg 1 was not seen here): ranked as Engine, as before rank-once. Logged once "
                                 "per actor and item.", apmf::log::Hex(actorId), apmf::log::Hex(itemId), kQueuedTtlMs);
                if (drops)
                    spdlog::warn("[apmf][equip-obs] dropped {} line(s) in the last minute (cap {}/s).", drops, kCapPerSec);
                if (admit) {
                    std::string path;
                    if (queuedLeg)           path = "QueuedApply";   // ranked as its leg-1 requester: see req=
                    else if (!attributed)    path = "Unattributed";
                    else if (caller.external) path = std::string("External(") + caller.ext + ")";
                    else if (!caller.known)  path = "Unknown(" + std::to_string(caller.id) + ")";
                    else                     path = caller.name;
                    const char* itemName = obj->GetName();
                    // ABI v9 fields, after tls=: the categories the item competes
                    // for, whether any is owned / denied by the claim, and the
                    // engine's resolved slot: `none` for a null slot, R/L for the
                    // two hand EQUPs, E for EitherHand (Skyrim.esm 0x13F44,
                    // Docs/ADDRESS-TABLE-2026-09-15.md -- a LOG LABEL only; the
                    // verdict treats it as "not a hand", both hands competed),
                    // else the slot's FormID (a body slot or a foreign one).
                    char catBuf[48];
                    std::string eslot;
                    if (!data->slot) eslot = "none";
                    else {
                        constexpr RE::FormID kEitherHandEquipSlotLogOnly = 0x00013F44;
                        const RE::FormID slotId = data->slot->GetFormID();
                        if (slotId == kRightHandEquipSlot)              eslot = "R";
                        else if (slotId == kLeftHandEquipSlot)          eslot = "L";
                        else if (slotId == kEitherHandEquipSlotLogOnly) eslot = "E";
                        else                                            eslot = apmf::log::Hex(slotId);
                    }
                    // ABI v25: `inst=` only when the form is declared by instance: none (no extra list),
                    // nouid (a list without an ExtraUniqueID), or the uid it names.
                    std::string instField;
                    if (dv.byInstance)
                        instField = !inst.named ? std::string(" inst=none")
                                  : inst.uid == 0 ? std::string(" inst=nouid")
                                                  : " inst=uid:0x" + apmf::log::Hex(inst.uid, 4);
                    // Rank once as requester: `req=` names the leg-1 requester a QueuedApply leg was ranked as
                    // (`self` = APMF's own equip, `unattributed` = leg 1 had no recoverable caller), or `none`
                    // when no live leg-1 record matched (ranked as Engine, as before).
                    std::string reqField;
                    if (queuedLeg)
                        reqField = " req=" + (queuedReq.self ? std::string("self")
                                             : !queuedReq.attributed ? std::string("unattributed")
                                             : apmf::facetattr::NameOr(queuedReq.src, "?"));
                    else if (queuedMiss)
                        reqField = " req=none";
                    spdlog::info("[apmf][equip-obs] actor={} item={} op=equip path={} site={}+0x{} ret={} q={} f={} s={} a={} tls={} cat={} owned={} black={} eslot={}{}{} verdict={} name='{}'",
                                 apmf::log::Hex(actorId), apmf::log::Hex(itemId), path,
                                 siteSpec ? siteSpec->id : 0, apmf::log::Hex(siteSpec ? siteSpec->off : 0, 0),
                                 caller.external ? std::string("ext") : apmf::log::Hex(caller.rva, 0),
                                 data->queue ? 1 : 0, data->force ? 1 : 0, data->sounds ? 1 : 0, data->applyNow ? 1 : 0,
                                 tls, CategoryNames(competes, catBuf, sizeof(catBuf)), ownedCat ? 1 : 0, blacked ? 1 : 0, eslot,
                                 instField, reqField, verdict, itemName ? itemName : "");
                }
            } catch (...) {
            }

            if (callWorker) {
                g_worker(mgr, actor, obj, data);
                recordIfQueued();
                // Review R2 of 188ad9ae: THE record, made with the item equipped, whatever another equip of the same
                // (actor, item) did to the grant while the worker ran. Never throws.
                if (product.live) apmf::equipgate::RecordProductGrant(actorId, itemId, product);
            }
            // deny: return without calling -- nothing queued, no re-entry, and the
            // caller's own lock/epilogue runs exactly as if the worker had returned.
        }

    }   // namespace

    // ABI v9: THE category map (declared in EquipSink.h with its table). Called by
    // the thunk on the engine's equip thread with the engine's resolved slot, and
    // by channels/EquipAuthority.cpp on the main thread with the declared hand.
    // Member reads only: GetFormType (TESForm), GetSlotMask (BGSBipedObjectForm,
    // pinned CommonLib 3.7.0 BGSBipedObjectForm.h:78), the WEAP animation-type
    // predicates (TESObjectWEAP.h:250-254) and the slot's FormID. No lookup.
    std::uint32_t Categorize(const RE::TESBoundObject* obj, const RE::BGSEquipSlot* slot) {
        using namespace APMF_API;
        if (!obj) return 0;
        switch (obj->GetFormType()) {
        case RE::FormType::Armor: {
            const auto* armo = obj->As<RE::TESObjectARMO>();
            if (!armo) return kEquipCat_Armor;   // a malformed ARMO is still armor, never a hand
            const auto mask   = static_cast<std::uint32_t>(armo->GetSlotMask());
            const auto kShield = static_cast<std::uint32_t>(RE::BGSBipedObjectForm::BipedObjectSlot::kShield);
            const bool shield = (mask & kShield) != 0;
            // Both kinds of bits -> both categories (Fable on 3d5cab8, SEV-3 F1): a
            // modded "shield on back" piece carries kShield AND a body/back bit; as
            // Shield|Left only it would land under an Armor-only scope and displace
            // the declared body piece. An ARMO with NO biped bits at all is Armor.
            const bool armor  = (mask & ~kShield) != 0 || mask == 0;
            return (shield ? (kEquipCat_Shield | kEquipCat_Left) : 0u) | (armor ? kEquipCat_Armor : 0u);
        }
        case RE::FormType::Weapon: {
            const auto* weap = obj->As<RE::TESObjectWEAP>();
            if (!weap) return kEquipCat_Right | kEquipCat_Left;   // unknown shape: both hands (conservative)
            if (TwoHanded(weap))
                return kEquipCat_Right | kEquipCat_Left;
            // One-handed, including a staff: the slot names the hand. EitherHand,
            // a foreign slot, or no slot at all -> the engine has not picked yet,
            // so the item competes for BOTH hands (conservative on purpose).
            if (slot) {
                const RE::FormID slotId = slot->GetFormID();
                if (slotId == kLeftHandEquipSlot)  return kEquipCat_Left;
                if (slotId == kRightHandEquipSlot) return kEquipCat_Right;
            }
            return kEquipCat_Right | kEquipCat_Left;
        }
        case RE::FormType::Ammo:  return kEquipCat_Ammo;
        case RE::FormType::Light: return kEquipCat_Light | kEquipCat_Left;
        default:                  return 0;   // not a governed type
        }
    }

    bool TwoHanded(const RE::TESObjectWEAP* a_weap) {
        return a_weap && (a_weap->IsTwoHandedSword() || a_weap->IsTwoHandedAxe() || a_weap->IsBow() || a_weap->IsCrossbow());
    }

    const char* CategoryNames(std::uint32_t mask, char* buf, std::size_t size) {
        if (!buf || size == 0) return "";
        buf[0] = '\0';
        if (mask == 0) {
            const char*       none = "none";
            const std::size_t len  = std::min(std::strlen(none), size - 1);
            std::memcpy(buf, none, len);
            buf[len] = '\0';
            return buf;
        }
        static constexpr struct { std::uint32_t bit; const char* name; } kNames[] = {
            { APMF_API::kEquipCat_Armor,  "Armor"  }, { APMF_API::kEquipCat_Shield, "Shield" },
            { APMF_API::kEquipCat_Right,  "Right"  }, { APMF_API::kEquipCat_Left,   "Left"   },
            { APMF_API::kEquipCat_Ammo,   "Ammo"   }, { APMF_API::kEquipCat_Light,  "Light"  },
        };
        std::size_t n = 0;
        for (const auto& e : kNames) {
            if (!(mask & e.bit)) continue;
            const std::size_t len = std::strlen(e.name);
            if (n + (n ? 1 : 0) + len + 1 > size) break;   // never overrun; a truncated list beats a fault
            if (n) buf[n++] = '+';
            std::memcpy(buf + n, e.name, len);
            n += len;
            buf[n] = '\0';
        }
        if (mask & ~APMF_API::kEquipCat_All) {
            const char* extra = "+?";
            const std::size_t len = std::strlen(extra);
            if (n + len + 1 <= size) { std::memcpy(buf + n, extra, len); n += len; buf[n] = '\0'; }
        }
        return buf;
    }

    std::uint32_t EquipCountFor(RE::Actor* actor, RE::TESBoundObject* obj) {
        if (!actor || !obj || obj->GetFormType() != RE::FormType::Ammo) return 1;
        const auto inv = actor->GetInventory([obj](RE::TESBoundObject& o) { return &o == obj; });
        const auto it  = inv.find(obj);
        return it != inv.end() && it->second.first > 1 ? static_cast<std::uint32_t>(it->second.first) : 1u;
    }

    ApmfEquipScope::ApmfEquipScope()  { ++t_apmfDepth; }
    ApmfEquipScope::~ApmfEquipScope() { --t_apmfDepth; }
    int  ApmfDepth()   { return t_apmfDepth; }
    void ReinspectEntries(const char* why) {
        if (!g_installed.load(std::memory_order_acquire)) return;
        InspectEntryDetours(why ? why : "?");
    }
    bool Installed()   { return g_installed.load(std::memory_order_acquire); }
    const char* NotInstalledReason() { return g_notInstalledReason.load(std::memory_order_acquire); }
    // Enforcing (ABI v8 IsEquipAuthorityEnforced): the seat is installed and the INI is not the
    // observe-only opt-in. Every category is enforced alike (the armor-only switch is retired,
    // 2026-10-13). Clients gate their "a declared piece is not worn: re-send it" on this (MFO-B63):
    // an OutfitApply strips the worn body piece BEFORE equipping the (now refused) outfit, so
    // without the re-send the follower stands bare (field 1006f, Jesper's Master Robes, 2026-10-06).
    bool Enforcing()   { return Installed() && !g_observeOnly.load(std::memory_order_relaxed); }

    DeclaredVerdict DeclaredSetVerdict(const apmf::EquipSetView& a_set, RE::FormID a_item, std::uint32_t a_competes) {
        DeclaredVerdict v;
        for (std::uint32_t i = 0; i < a_set.count && i < APMF_API::kMaxEquipSet; ++i)
            if (a_item != 0 && a_set.forms[i] == a_item) { v.inSet = true; break; }
        // ABI v33: a form on the per-item deny list is blacked whatever categories it competes for.
        for (std::uint32_t i = 0; i < a_set.denyCount && i < APMF_API::kMaxEquipDeny; ++i)
            if (a_item != 0 && a_set.denyForms[i] == a_item) { v.itemDenied = true; break; }
        v.blacked  = (a_competes & a_set.denied) != 0 || v.itemDenied;
        v.ownedCat = (a_competes & a_set.owned) != 0;
        // The ABI v9 verdict rules 2-6 (the sink's banner): denied -> refuse even if in-set; owned
        // with a declaration and off-set -> refuse; owned with no declaration yet (count 0) ->
        // allow (declare -> enforce); nothing owned at stake -> allow.
        v.refuse   = v.blacked || (v.ownedCat && a_set.count != 0 && !v.inSet);
        v.observe  = g_observeOnly.load(std::memory_order_relaxed) ||
                     (a_set.flags & APMF_API::kEquipAuth_ObserveOnly) != 0;
        return v;
    }

    DeclaredVerdict DeclaredSetVerdict(const apmf::EquipSetView& a_set, RE::FormID a_item, std::uint32_t a_competes,
                                       const EquipInstance& a_inst) {
        DeclaredVerdict v = DeclaredSetVerdict(a_set, a_item, a_competes);   // the scope rules and observe
        if (!v.inSet) return v;   // the form is not declared at all: no instance can change that
        // ABI v25: the in-set test per entry. A plain entry admits the form (v8); an entry with a
        // uid admits only the instance it names, and with no instance named only a candidate whose
        // hand already holds the form (the 0x0F seat's `held`; the sink never sets it).
        bool in = false, anyPlain = false;
        for (std::uint32_t i = 0; i < a_set.count && i < APMF_API::kMaxEquipSet; ++i) {
            if (a_set.forms[i] != a_item) continue;
            const std::uint16_t want = a_set.uids[i];
            if (want == 0) { anyPlain = true; in = true; break; }
            if (a_inst.named ? (a_inst.uid != 0 && a_inst.uid == want) : a_inst.held) { in = true; break; }
        }
        v.byInstance = !anyPlain;
        v.inSet      = in;
        v.refuse     = v.blacked || (v.ownedCat && a_set.count != 0 && !v.inSet);
        return v;
    }

    bool InstanceOnly(const apmf::EquipSetView& a_set, RE::FormID a_item) {
        if (a_item == 0) return false;
        bool any = false;
        for (std::uint32_t i = 0; i < a_set.count && i < APMF_API::kMaxEquipSet; ++i) {
            if (a_set.forms[i] != a_item) continue;
            if (a_set.uids[i] == 0) return false;   // a plain entry admits the form whatever the instance
            any = true;
        }
        return any;
    }

    std::uint16_t ExtraUid(const RE::ExtraDataList* a_extra) {
        if (!a_extra) return 0;
        // ExtraUniqueID (type 0x9F): uniqueID u16 at +0x14 (the class's own IsNotEqual, AE 0x185B90 /
        // SE 0x13DF00 / 1.7.104 0x18B1C0). GetByType takes the list's read lock at the per-runtime
        // offset CommonLib's GetLock computes (+0x18 on 1.6.629+ and 1.7.104, +0x10 on 1.5.97).
        const auto* uid = a_extra->GetByType<RE::ExtraUniqueID>();
        return uid ? uid->uniqueID : std::uint16_t{ 0 };
    }

    bool WornDeniedRefused(const apmf::EquipSetView& a_set, RE::FormID a_actor, RE::FormID a_item,
                           std::uint32_t a_competes, apmf::sources::SourceId& a_src, bool& a_known) {
        a_src   = apmf::sources::kEngineSource;
        a_known = false;
        if (!DeclaredSetVerdict(a_set, a_item, a_competes).blacked) return false;
        {
            std::scoped_lock lk(g_stoodMx);
            if (const auto it = g_stoodSrc.find(StoodKey(a_actor, a_item)); it != g_stoodSrc.end()) {
                if (it->second.handle == a_set.handle && a_set.handle != APMF_API::kInvalidHandle) {
                    a_src   = it->second.src;
                    a_known = true;
                } else {
                    g_stoodSrc.erase(it);   // made under an earlier claim (or an earlier save): stale
                }
            }
        }
        bool bound = false;
        try {
            // The sink's own ch.17 ranking for a denied category: binds the owner, ranks an unknown source.
            return RankEquipDeny(apmf::sources::FacetForEquipCats(a_competes), a_set.handle, a_src, /*bindsOwner*/ true, bound,
                                 /*rankUnknown*/ true).enforce;
        } catch (...) {
            return false;   // a registry throw never strips (the degrade direction)
        }
    }
    bool ObserveOnly() { return g_observeOnly.load(std::memory_order_relaxed); }

    void Install() {
        if (REL::Module::IsVR()) {
            g_notInstalledReason.store("VR runtime", std::memory_order_release);
            spdlog::warn("[apmf][equip-sink] VR runtime -- sites are SE/AE-only verified; seat NOT installed.");
            return;
        }
        static std::atomic<bool> s_once{ false };
        if (s_once.exchange(true)) return;

        const bool enabled = GetPrivateProfileIntA("EquipAuthority", "bEquipAuthority", 1, kIni) != 0;
        g_observeOnly.store(GetPrivateProfileIntA("EquipAuthority", "bEquipObserveOnly", 0, kIni) != 0,
                            std::memory_order_relaxed);
        // Logged ONCE here (Install is once): an installed INI from an older build may still say
        // bEquipObserveOnly=1 -- honoured as an explicit opt-in -- and may still carry the retired
        // bEquipEnforceArmor key, which is read by nothing now (-1 = the key is absent).
        if (g_observeOnly.load(std::memory_order_relaxed))
            spdlog::warn("[apmf][equip-sink] [EquipAuthority] bEquipObserveOnly=1 in APMF.ini -- OBSERVE-ONLY by "
                         "explicit opt-in: every ch.17 refusal (sink, CheckShouldEquip selection, worn-item unequip) "
                         "is logged `would-deny` and NOT applied. The default is 0 (enforce every declared category).");
        if (static_cast<long>(GetPrivateProfileIntA("EquipAuthority", "bEquipDenyScript", -1, kIni)) != -1)
            spdlog::info("[apmf][equip-sink] [EquipAuthority] bEquipDenyScript is RETIRED (ClickUp 86e3q082a step 2) "
                         "and ignored: a Papyrus equip ranks as the plugin that owns its script and a console equip "
                         "as DirectCalls, like any source ([Harbinger] bPapyrusAttribution).");
        if (static_cast<long>(GetPrivateProfileIntA("EquipAuthority", "bEquipEnforceArmor", -1, kIni)) != -1)
            spdlog::info("[apmf][equip-sink] [EquipAuthority] bEquipEnforceArmor is RETIRED (2026-10-13) and ignored: "
                         "every declared category is enforced unless bEquipObserveOnly=1.");
        if (!enabled) {
            g_notInstalledReason.store("[EquipAuthority] bEquipAuthority=0", std::memory_order_release);
            spdlog::warn("[apmf][equip-sink] [EquipAuthority] bEquipAuthority=0 -- seat NOT installed; "
                         "kIntent_EquipAuthority claims are REFUSED (kInvalidHandle) so a client keeps its own equips.");
            return;
        }

        // EXACT-VERSION gate, the same two-version predicate core/CastClassify.cpp,
        // core/AiCastSeats.cpp Group C and plugin.cpp's `[runtime]` line evaluate
        // (deliberately NOT REL::Module::IsAE()/IsSE(): in 3.7.0 IsSE() is the
        // `default:` arm, so an unknown build would classify as SE and be byte-
        // verified against SE ids it does not have). The sites, offsets and frame
        // depths are disassembly-verified on 1.6.1170 and 1.5.97 ONLY (rule 11);
        // any other build is GATED here, by name -- not a site-verify failure.
        // F2b (2026-10-05): 1.7.104 reads the AE tables. EquipObject (38894, 117 insns),
        // the list sibling (38893) and the worker (38929) are identical there, both E8s
        // sit at +0x170 / +0xBC and land on the worker, so the depths hold; every one of
        // the 39 EquipObject/sibling call sites lies in the same AE path function at the
        // same offset (Docs/VERIFIED-ADDRESSES.md "1.7.104 proof"). The caller table on
        // 1.7.104 is the fork's MIT id table, which maps fewer ids than an Address Library:
        // the 37 path call sites still classify to their own path id, and the two unnamed
        // callers (AE 16104 / 52410 twins, absent from that table) classify to a different
        // Unknown(<id>) than on 1.6.1170 -- a log id only, kEngine either way.
        const auto ver      = REL::Module::get().version();
        const bool onAE1170 = allowance::IsRuntimeAE1_6();   // 1.6.1170 or 1.6.1179
        const bool onSE597  = ver == REL::Version{ 1, 5, 97, 0 };
        const bool on17104  = allowance::IsRuntime1_7_104();
        if (!onAE1170 && !onSE597 && !on17104) {
            g_notInstalledReason.store("runtime gated (not 1.6.1170 / 1.6.1179 / 1.5.97 / 1.7.104)", std::memory_order_release);
            spdlog::warn("[apmf][equip-sink] runtime {} gated -- the two worker call sites and their frame "
                         "depths are disassembly-verified on 1.6.1170, 1.6.1179, 1.5.97 and 1.7.104 only; seat NOT installed "
                         "(kIntent_EquipAuthority claims are REFUSED on this runtime: seat not installed).",
                         ver.string("."));
            return;
        }
        const bool ae = onAE1170 || on17104;
        const SiteSpec* sites = ae ? kSitesAE : kSitesSE;
        g_paths     = ae ? kPathsAE : kPathsSE;
        g_pathCount = ae ? std::size(kPathsAE) : std::size(kPathsSE);

        const auto& mod  = REL::Module::get();
        g_base           = mod.base();
        const auto text  = mod.segment(REL::Segment::textx);
        g_textBegin      = text.address();
        g_textEnd        = text.address() + text.size();

        const std::uintptr_t worker = REL::ID(ae ? kWorkerAE : kWorkerSE).address();
        g_worker = reinterpret_cast<Worker_t>(worker);

        // mit-3.7 F1: the worker and both call sites must be verified addresses
        // (VerifiedAddresses.h rows EquipSink.Worker / EquipSink.Site.*, whose site rows
        // also check the E8 byte). Any refusal refuses the whole seat, like the byte
        // check below, which stays as it was.
        {
            bool verified = allowance::SeatVerified(worker, "EquipSink.Worker");
            for (int i = 0; i < 2; ++i) {
                const std::uintptr_t addr = REL::ID(sites[i].id).address() + sites[i].off;
                verified = allowance::SeatVerified(addr, fmt::format("EquipSink.Site.{}", sites[i].name)) && verified;
            }
            if (!verified) {
                g_notInstalledReason.store("self-check refused the worker or a call site", std::memory_order_release);
                spdlog::error("[apmf][equip-sink] seat NOT installed (self-check refused an address).");
                return;
            }
        }

        // #17a condition 2: byte-verify EVERY site before writing ANY. Any mismatch
        // refuses the whole seat -- a SCAR-class collision becomes a refusal.
        bool ok = true;
        for (int i = 0; i < 2; ++i) {
            const auto& s = sites[i];
            const std::uintptr_t addr = REL::ID(s.id).address() + s.off;
            std::uint8_t b[5]{};
            std::memcpy(b, reinterpret_cast<const void*>(addr), sizeof(b));
            std::int32_t rel = 0;
            std::memcpy(&rel, b + 1, sizeof(rel));
            const std::uintptr_t target = addr + 5 + static_cast<std::intptr_t>(rel);
            if (b[0] != 0xE8 || target != worker) {
                spdlog::error("[apmf][equip-sink] site-verify FAILED {}+0x{} ({}) got {} {} {} {} {} (target 0x{}, expected E8->0x{}) -- seat NOT installed",
                              s.id, apmf::log::Hex(s.off, 0), s.name,
                              apmf::log::Hex(b[0], 2), apmf::log::Hex(b[1], 2), apmf::log::Hex(b[2], 2),
                              apmf::log::Hex(b[3], 2), apmf::log::Hex(b[4], 2),
                              apmf::log::Hex(target - g_base, 0), apmf::log::Hex(worker - g_base, 0));
                ok = false;
                continue;
            }
            g_sites[i] = InstalledSite{ addr, s.depth, s.id, s.off, s.name };
            spdlog::info("[apmf][equip-sink] site {}+0x{} ({}) verified E8->0x{} (caller-ret depth 0x{})",
                         s.id, apmf::log::Hex(s.off, 0), s.name, apmf::log::Hex(worker - g_base, 0),
                         apmf::log::Hex(s.depth, 0));
        }
        if (!ok) {
            g_sites[0] = g_sites[1] = InstalledSite{};
            g_notInstalledReason.store("site-verify refused (another patcher at a worker call site)", std::memory_order_release);
            return;
        }

        // ENTRY-DETOUR INSPECTION, first pass (see InspectEntryDetours above; it is
        // re-run at kPostLoadGame / kNewGame from plugin.cpp because a plugin
        // later in load order may detour the entry after our kDataLoaded).
        g_entrySites[0] = REL::ID(sites[0].id).address(); g_entrySiteIds[0] = sites[0].id; g_entrySiteNames[0] = sites[0].name;
        g_entrySites[1] = REL::ID(sites[1].id).address(); g_entrySiteIds[1] = sites[1].id; g_entrySiteNames[1] = sites[1].name;
        InspectEntryDetours("kDataLoaded");

        // The caller classifier's table: a sorted copy of the Address Library
        // (one-time, ~0.4M AE / ~0.8M SE entries). Built BEFORE the patch so the
        // thunk never runs against a half-built table.
        {
            const auto t0 = apmf::clock::MonotonicMs();
            g_offset2id = std::make_unique<REL::IDDatabase::Offset2ID>();
            spdlog::info("[apmf][equip-sink] caller table: {} address-library entries sorted in {} ms.",
                         g_offset2id->size(), apmf::clock::MonotonicMs() - t0);
        }

        // Both sites share one 14-byte stub (write_5branch keys the stub by
        // destination). 64 leaves headroom; nothing else in APMF uses the trampoline.
        SKSE::AllocTrampoline(64);
        auto& tr = SKSE::GetTrampoline();
        for (const auto& s : g_sites) {
            const std::uintptr_t prev = tr.write_call<5>(s.addr, &SinkThunk);
            // Harbinger 1a census: the two E8s are call-site seats (re-read at kPostLoadGame /
            // kNewGame / every 60 s; an interposer patched on top is named there).
            apmf::sources::RegisterCallSeat(apmf::sources::Facet::kEquipWeapon, fmt::format("EquipSink.Site.{}", s.name),
                                            s.addr, prev);
        }

        WatchUnequips();
        spdlog::info("[product hold] {}: the hand with a conjured weapon is closed to every other equip while the weapon is in it, ranked as the "
                     "client whose cast conjured it ([HandBlock] bHandClaimBlocksEquip). Not to the player's menu, nor to that client.",
                     apmf::handblock::Enabled() ? "ON" : "OFF");
        g_notInstalledReason.store("", std::memory_order_release);
        g_installed.store(true, std::memory_order_release);
        const bool entriesClean = (g_entryVerdict[0] == "none" && g_entryVerdict[1] == "none");
        spdlog::info("[apmf][equip-sink] INSTALLED on {} ({} sites -> worker {}); observe-only={} "
                     "entries={}. Deny = the worker is not called; the player and unclaimed actors pass untouched "
                     "(INVARIANTS #17a).",
                     ae ? "AE" : "SE", 2, ae ? kWorkerAE : kWorkerSE,
                     g_observeOnly.load(std::memory_order_relaxed) ? 1 : 0,
                     entriesClean ? "clean" : "DETOURED");
    }

}
