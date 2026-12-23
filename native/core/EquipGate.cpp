#include "PCH.h"
#include "core/Log.h"
#include "core/Clock.h"
#include "core/Allowance.h"
#include "core/ControlMap.h"
#include "core/EquipGate.h"
#include "core/FacetAttribution.h"   // Harbinger 1b: the cast-hand paths ranked on the Cast facet
#include "core/CastClassify.h"      // ABI v46: SkillAdmitted / SkillGateRefuses (the skill-gate deny)
#include "core/RowEquipLogic.h"     // the row admission's decision
#include "core/CastSeats.h"         // ABI v46: EffectAlreadyOn (the row equip admission)
#include "core/Sources.h"            // RegisterCallSeat: the Light darkness seat in the source census
#include "core/CarrierProbe.h"         // [Probe] bCarrierProbe: P1 item / Script 0x0F lines, P3 both-hands item
#include "core/CarrierLogic.h"         // ABI v50: the carrier admission's decision
#include "core/CarrierProbeLogic.h"    // bound-bow plan 2.4: ShapeOf (a spell's both-hands slot, the charge guard's shape)
#include "core/ProductGrant.h"         // bound-bow plan 1.3: the product admission's rule and grant table
#include "core/EquipSink.h"            // the product hold: Categorize's two-handed rule, category names
#include "core/HandBlock.h"            // D1: SelectionDenied (the ch.17 answer for a staff item)
#include "core/CastProxy.h"            // ABI v50: IsCarrierForm (the carrier deny, any thread)
#include "core/MainThread.h"           // card 1dfcuabcr7c: the STILL-no-item diagnosis runs on the game thread

#include <atomic>
#include <cstring>
#include <intrin.h>
#include <map>
#include <mutex>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

// Win32 INI read for the one log-gate flag this file adds below. Declared by
// hand, exactly like core/AiCastSeats.cpp / core/CastSeats.cpp / core/Hook.cpp
// do -- PCH does not pull in <Windows.h>, and this is the single Win32 call
// this file needs.
extern "C" __declspec(dllimport) unsigned long __stdcall GetPrivateProfileIntA(
    const char* a_appName, const char* a_keyName, long a_default, const char* a_fileName);

// ============================================================================
// T2a -- CheckShouldEquip, the combat AI's per-item "should I put this in my
// hands?" permission bit. Docs/ALLOWANCE-TEMPLATE.md §3/§7.
//
// Hooks CombatInventoryItem::CheckShouldEquip (vtable slot 0x0F) on the 30
// concrete spell/staff CombatInventoryItemMagicT<item,caster> instantiations --
// the SAME set MFO's own CombatStyle.cpp equip gate patches, for the SAME
// reason: CombatInventoryItemMagic/...Staff are themselves ABSTRACT (pure
// CreateCaster; no live object ever dispatches through their own vtable), so
// only the concrete per-caster-category instantiations carry a real vtable to
// hook -- the same 14-way caster-category split CastGate/CasterConsent rides,
// times {Magic, Staff}, plus Armor (mage-armor spells are exactly what a
// caster re-arms; this concrete instantiation genuinely derives
// CombatInventoryItemMagic in the pinned headers, unlike the BARE
// VTABLE_CombatMagicCasterArmor symbol the §0.28 lesson excludes elsewhere).
//
// DELIBERATELY NOT the design doc's aspirational 87/"Melee-Ranged-Shield-Torch"
// count (Docs/ALLOWANCE-TEMPLATE.md §3/§4 table). Verified 2026-09-02 against
// the pinned upstream (CharmedBaryon/CommonLibSSE-NG): the CombatInventoryItem
// TYPE enum lists kMelee/kRanged/kShield/kTorch, but NO CONCRETE C++ CLASS for
// any of them exists in the headers -- there is no `CombatInventoryItemMelee.h`
// etc., so no `RE::VTABLE_CombatInventoryItemMelee` symbol exists to hook or
// RTTI-verify. This is the EXACT same finding MFO's own CombatStyle.cpp already
// records ("weapon items (Melee/Ranged) are absent too: their classes are NOT
// in the pinned headers"). Potion/Scroll/Shout DO have concrete header classes,
// but are deliberately excluded on GAMEPLAY grounds MFO's CombatStyle.cpp
// already proved out: a claimed SPELL's FormID never equals a potion's, so
// hooking potion/scroll/shout here would only ever be a false-positive block on
// combat drinking/shouting (the v1.0.32 lesson) -- never a true exclusivity
// check for a spell-select claim. Widen only on new header evidence + a
// deliberate new intent for weapon/shout selection (T1/future work).
//
// This replicates MFO's proven gate (CombatStyle.cpp's own CheckShouldEquip
// hook), but APMF-side and MUTEX-FREE: Allowed() is the lock-free RCU
// ControlMap read, never a mutex (contrast MFO CombatStyle.cpp:276, which
// takes one) -- exactly the threading discipline §5 requires of every T2
// thunk (all run on combat threads).
//
// SECOND FACET (2026-09-03): also honors a ch.15 kIntent_Equipment claim --
// the weapon-order side of MFO CombatStyle.cpp's SAME gate (its g_owned[..]
// .equipOrder path, CombatStyle.cpp:286-317). MFO holds a follower's hands to
// a chosen weapon by RequestEx'ing kIntent_Equipment with param.form = that
// weapon's FormID; while the claim stands, every spell/staff item this hook
// sees (subjectForm) is, by construction, never equal to a weapon FormID, so
// Allowed(kIntent_Equipment, subjectForm) denies ALL of them -- exactly
// CombatStyle.cpp's "every vtable this gate patches is hand-competing magic
// by construction" rule, without per-item-type dispatch.
//
// The one exemption MFO's gate carries (its WantedSpell check, line 305) is
// the off-hand loan: a gambit spell the follower is ALSO allowed to cast
// stays equippable even while the weapon order holds the stance. Ported
// here as: if `subjectForm` IS the actor's own actively-claimed ch.8
// kIntent_SelectSpell form, it is exempt from the ch.15 deny outright (and,
// as before, the ch.8 exclusivity check never denies its own claimed spell).
// This is what lets MFO retire its own g_owned/equipOrder/WantedSpell gate
// entirely in favor of two independent APMF claims (ch.8 + ch.15) whose
// deny decisions this ONE hook now combines.
//
// ch.8b SEAT 0x0F (feat/ai-cast-seats-impl, 2026-09-05) -- this file now hosts
// the FIRST of the five engine cast seats (the other four live in
// core/CastSeats.cpp, which explains the whole set). While a `kIntent_Cast` claim
// stands, the claimed heal's Restore item is answered ELIGIBLE here WITHOUT
// chaining, because the Restore templates' own `CheckShouldEquip` IS the vanilla
// self/foe health gate (`0x81f7c0`, which reads its target straight off the
// CombatController and can therefore never be redirected). That is the one
// non-chaining answer in this codebase; see the SEAT 0x0F block in the thunk and
// Docs/INVARIANTS.md #20. Every other path through this thunk is unchanged and
// still strictly engine-answer-first.
//
// PER-HAND (2026-09-0x, INVARIANTS #18): a `CombatInventoryItem` instance
// carries its OWN `itemSlot.equipSlot` (a real member, static_assert'd offset
// below) -- the AI sets this to the vanilla Left/Right Hand BGSEquipSlot when
// it builds the item for that hand. Comparing it against
// `BGSDefaultObjectManager`'s own Left/Right Hand default objects resolves
// which hand THIS CheckShouldEquip call is about, so the ch.8b cast-execution
// narrowing (`Allowance::AllowedCastForHand`) can be scoped to the claimed
// hand only, leaving the OTHER hand's re-arm decision fully AI-governed.
// ============================================================================

namespace apmf::equipgate {

    namespace {

        // Same layout guard MFO's CombatStyle.cpp/CasterConsent.cpp already
        // carry -- the combat thread may only read a CombatController member
        // BELOW 0x68 (the AE +8 layout bug, ENGINE_NOTES §0.29). CONFIRMED table
        // (2026-09-15) "MFO layout facts" CombatController row confirms 0x28/
        // 0x2C/0x38 by direct read on 1.6.1170, 1.5.97 and 1.7.104. `inventory`
        // @0x10 is NOT in that row: it is CommonLib-declared (`RE::CombatController`,
        // pinned 3.7.0) and sits < 0x68, i.e. in the unshifted region per
        // ENGINE_NOTES §0.29 -- that, not the table, is its evidence. This file
        // reads nothing above 0x68.
        static_assert(offsetof(RE::CombatController, attackerHandle) == 0x28,
                      "CombatController::attackerHandle moved -- re-verify the "
                      "SE/AE layout split (ENGINE_NOTES §0.29) before shipping");
        static_assert(offsetof(RE::CombatController, attackerHandle) < 0x68,
                      "attackerHandle is past the AE layout divergence point "
                      "(0x68) -- its compiled offset is WRONG on AE runtimes");
        static_assert(offsetof(RE::CombatInventoryItem, item) == 0x10,
                      "CombatInventoryItem::item moved -- re-verify against the "
                      "pinned header before shipping");
        static_assert(offsetof(RE::CombatInventoryItem, itemSlot) == 0x20,
                      "CombatInventoryItem::itemSlot moved -- re-verify against the "
                      "pinned header before shipping (per-hand deny reads "
                      "itemSlot.equipSlot, INVARIANTS #18)");
        // ch.8b SEAT 0 REBUILD TRIGGER (RE notebook J7/J9): both plain CommonLib-
        // declared members (clib/include/RE/C/CombatController.h /
        // CombatInventory.h per the RE pass) -- no raw offset invented here, just
        // guarded exactly as #7 asks. `inventory` sits at 0x10, well below the AE
        // +0x68 divergence point, so it is layout-identical on SE and AE.
        static_assert(offsetof(RE::CombatController, inventory) == 0x10,
                      "CombatController::inventory moved -- re-verify against the "
                      "pinned header before shipping (SEAT 0 rebuild trigger)");
        static_assert(offsetof(RE::CombatInventory, dirty) == 0x1C4,
                      "CombatInventory::dirty moved -- re-verify against the pinned "
                      "header before shipping (SEAT 0 rebuild trigger)");

        using CheckShouldEquip_t = bool (*)(RE::CombatInventoryItem*, RE::CombatController*);

        std::unordered_map<std::uintptr_t, std::uintptr_t> g_orig;

        // card 1dfcuabcr7c (H1): [CastSeats] EnableItemlessRebuild. Written once at Install (kDataLoaded, before any
        // combat), read relaxed on the combat thread by AskRebuildForItemlessClaim (bottom of this file).
        std::atomic<bool> g_itemlessOn{ false };

        // ---- ch.8b / t2a PER-CALL LOG (2026-09-05): 0x0F previously had NO
        // per-call log at all -- the field session that produced the RE notebook's
        // J5 finding could not show whether this seat was ever reached for a
        // Restore item. Rate-limited (per actor+subject, matching every other
        // seat's cadence in this codebase) and INI-gated ([EquipGate]
        // EnableEquipGateLog, default 0 -- this hook is called for up to 30
        // vtables x every known spell/staff item, every rescore pass, so it can
        // be noisy; the SEAT 0x0F force/deny decisions below log unconditionally
        // at the same throttle regardless of this flag, since those are rare,
        // load-bearing decisions rather than routine traffic). ----
        std::atomic<bool> g_logEnabled{ false };
        std::mutex                                       g_rlMx;
        std::unordered_map<std::uint64_t, std::uint64_t> g_lastLogMs;

        // feat/equip-deny-complete (2026-09-05), own kill-switch, independent of
        // [CastSeats] EnableSeat0Classify (CastClassify.cpp:209) which that flag
        // keeps governing unchanged: this one only controls whether the NEW
        // deny-complete branch below fires, so a field session can isolate
        // classification from the completeness deny if either needs to be
        // ruled out separately. Default ON.
        std::atomic<bool> g_denyCompleteEnabled{ true };

        bool LogDue(RE::FormID a_actor, RE::FormID a_subject) {
            const auto now = apmf::clock::MonotonicMs();
            const auto key = (static_cast<std::uint64_t>(a_actor) << 32) | static_cast<std::uint64_t>(a_subject);
            std::scoped_lock lk(g_rlMx);
            auto& last = g_lastLogMs[key];
            if (now - last < 1500) return false;
            last = now;
            return true;
        }

        // ---- LIGHT DARKNESS OVERRIDE (marth 2026-10-28, Option A; field 10-28c, agentlog candlelight-phase3) ----
        // The Light item's CheckShouldEquip (CombatInventoryItemMagicT<Magic, Light> slot 0x0F: AE 0x82E200 / SE
        // 0x7962C0) is the shared base check AND the Light check (AE 45403 0x821260 / SE 44010 0x784EC0), whose
        // conditions run in order: two controller-state tests, the caster can pay for it (AE 0x81E170), the CASTER
        // does not already carry this spell's effect (AE 0x81E400), and LAST the darkness test on the CASTER (AE
        // 37567 0x67E590 / SE 36566 0x5EC230: min(light level, 100) minus a night-eye allowance below 40.0). Light is
        // the AI's own "light myself in the dark" item, so in a lit place it answers NO whoever the claim targets.
        // For a live cast claim's DRIVEN form on its own hand, the claim having already decided to cast, ONLY that
        // last test is answered "dark": the engine still runs every other condition itself (the darkness call is
        // reached only when they all passed). The seat is the one call site to the darkness test inside the Light
        // check (write_call<5>, VerifiedAddresses rows EquipGate.Light.Site.Check / EquipGate.Light.Darkness),
        // armed per call on this thread by the 0x0F thunk below, so every other caller of the darkness test (and the
        // Light check reached any other way) sees the engine's answer. 1.7.104: neither id is in the fork's MIT
        // table, so the seat is refused there (loud). Rides [AiCastSeats] EnableScoreSteer (default 1), the switch
        // of the lift it completes.
        using Darkness_t = bool (*)(RE::Actor*);
        std::atomic<Darkness_t>     g_darkOrig{ nullptr };   // the VERIFIED darkness test, stored before the patch
        std::atomic<std::uintptr_t> g_lightItemVt{ 0 };      // CombatInventoryItemMagicT<Magic, Light>, when hooked here

        // ---- ROW EQUIP ADMISSION (feat/seat-unseated-casters, ABI v46) ----------------------------------
        // The Stagger / Disarm / TargetEffect / Paralyze ITEM's CheckShouldEquip is `true && the row's own
        // condition` (Magic kind, AE / SE / 1.7.104 slot 0x0F: Stagger 0x830AD0 / 0x796480 / 0x845FC0, Disarm
        // 0x82FE30 / 0x796220 / 0x845320, TargetEffect 0x82AA10 / 0x796500 / 0x83FF00, Paralyze 0x828A70 /
        // 0x796340 / 0x83DF60). The conditions (AE: Disarm 0x820860, TargetEffect 0x821F50, Paralyze 0x822AE0;
        // Stagger's is only the fleeing test):
        //   every row   !cc->state->isFleeing (0x559490)
        //   Disarm      a per-item cooldown, the target holds a weapon, afford (0x81E170), the effect applies
        //               to the target (0x81E290), target within fCombatMagicDisarmDistance
        //   TargetEffect afford, the target does not already carry this spell's effect (!0x81E400, skipped
        //               for a concentration spell), the effect applies to the target (0x81E290: the MGEF's
        //               conditions and the target's own acceptance)
        //   Paralyze    cooldown, afford, not already applied, applies, target within
        //               fCombatMagicParalyzeDistance
        // Field 11-23 (MFO _evidence/deck-run-1123): Jesper's claimed Turn Lesser Undead on a Draugr Deathlord
        // won its category score in every pass and was never equipped; the claimed form's 0x0F answer was the
        // engine's (this thunk kept it and logged it only under the verbose flag).
        // THE ADMISSION: for a live claim's DRIVEN form on its own hand, on one of these eight item vtables
        // (spell and staff), while the claim outranks the source beneath the seat, an engine NO becomes YES.
        // WHETHER and AT WHOM is the claim's. Two engine reasons are kept, read here from the same state the
        // engine reads: the actor is fleeing, and the spell's effect is already on the claim's target (the
        // 0x06 seat would refuse the cast for the same reason, so equipping would only hold the hand).
        // Review round 1 on 55f7a60:
        //   S1  an item vtable is admitted only while ITS ROW's caster seats are installed (the row's
        //       CastSeatCoverage bit in castseats::CoverageMask(), read at the call): without 0x06 / 0x0A the
        //       admitted spell would be started and aimed by the engine's own answers.
        //   S2  "cannot afford" is the third engine NO that is kept, for a SPELL item: the engine's test (AE
        //       0x81E170) is `item cost (+0x40, the item's own) <= 0, or the resource AV > cost`, and the
        //       resource of a kSpell / lesser power / poison is Magicka (AE 0x5C6670 returns 0x19). A STAFF's
        //       resource is its hand's item charge, picked by a hand argument this seat does not have: for a
        //       staff the afford test is not asked (the cast itself enforces the charge). For comparison the
        //       Offensive row's 0x0F (AE 0x834270) is `true && !fleeing` and nothing else: the engine equips an
        //       unaffordable Offensive spell too and refuses it at the cast.
        // One line per decision, 10 s per actor and form. [CastSeats] EnableRowEquipAdmission (default 1).
        // CLIENT CONTRACT (what the claim now answers for, Docs/FACETS.md ch.8b "Cast seat coverage"): the
        // row's KEYED effect must be able to land on the claimed target (its conditions, the level cap a Turn
        // Undead magnitude is), a Disarm needs a target holding a weapon, and the row's distance (Stagger /
        // Disarm 256, Paralyze 384 by the GMSTs) and cooldown are no longer asked.
        std::unordered_map<std::uintptr_t, std::uint32_t> g_rowItemVts;   // item vtable -> its row's CastSeatCoverage bit; written once at Install
        // 2026-11-25: WARD and BOUND ITEM (H-F2). Their 0x0F judges the fight, which is the claim's: the ward's threat test on
        // the foe (AE 0x856200; the engine said NO 753 of 753 times to a claimed ward), the bound weapon's DPS, distance
        // and area tests (AE 0x821710). Kept: fleeing, already applied (both engine tests ask the CASTER, 0x81E400), afford,
        // and the ward's magicka floor (AE 0x81ED48, SE 0x782AA0, 1.7.104 0x8341B0: Magicka current / permanent must be ABOVE the GMST below).
        // Armed apart from the eight above: one of these missing never disarms those.
        RE::Setting*            g_wardEquipLimit = nullptr;   // fCombatMagicWardMagickaEquipLimit; read by name at Install
        std::uint32_t RowBit(std::uintptr_t a_vt) {
            const auto it = g_rowItemVts.find(a_vt);
            return it != g_rowItemVts.end() ? it->second : 0u;
        }
        std::atomic<bool>                  g_rowEquipOn{ false };     // the hostile eight
        std::atomic<bool>                  g_ownRowEquipOn{ false };  // Ward, Bound Item
        std::atomic<std::uint32_t>         g_rowEquipFlips{ 0 };
        std::atomic<std::uint32_t>         g_skillDenies{ 0 };

        // ABI v50 CARRIER ROW (H-C1). The two SCRIPT item vtables (MagicScript / StaffScript), resolved once at Install
        // from the vtables this Install hooked. Kept apart from g_rowItemVts on purpose (that map also gates the
        // bRowVerdict probe and the g_rowEquipOn arm): a missing Script vtable never disarms another row.
        std::atomic<std::uintptr_t>        g_scriptItemVt[2]{};
        std::atomic<bool>                  g_carrierEquipOn{ false };   // both Script item vtables carry the seat
        std::atomic<std::uint32_t>         g_carrierFlips{ 0 };
        std::atomic<std::uint32_t>         g_carrierDenies{ 0 };
        std::set<std::pair<RE::FormID, RE::FormID>> g_carrierNativeLogged;   // guarded by g_rlMx
        bool IsScriptItemVt(std::uintptr_t a_vt) {
            return a_vt != 0 && (a_vt == g_scriptItemVt[0].load(std::memory_order_relaxed) ||
                                 a_vt == g_scriptItemVt[1].load(std::memory_order_relaxed));
        }

        // The engine's afford test for a spell item (the row admission's S2, carrier-probes-re.md section 3 (4)): a
        // Magicka-cost spell type whose item cost (CombatInventoryItemMagic::currentAV) is > 0 must be BELOW current
        // Magicka. A staff is not asked (the cast enforces the charge). The ONE reader for both admissions.
        bool SpellItemBroke(RE::CombatInventoryItem* a_this, RE::CombatController* a_cc, const RE::MagicItem* a_spell,
                            float& a_cost, float& a_magicka) {
            a_cost = a_magicka = 0.0f;
            if (!a_spell || !a_spell->Is(RE::FormType::Spell)) return false;
            const auto st = a_spell->GetSpellType();
            if (st != RE::MagicSystem::SpellType::kSpell && st != RE::MagicSystem::SpellType::kLesserPower &&
                st != RE::MagicSystem::SpellType::kPoison)
                return false;
            a_cost = static_cast<RE::CombatInventoryItemMagic*>(a_this)->currentAV;
            if (!(a_cost > 0.0f)) return false;
            auto attPtr = a_cc->attackerHandle.get();
            auto* avo   = attPtr ? attPtr->AsActorValueOwner() : nullptr;
            if (!avo) return false;
            a_magicka = avo->GetActorValue(RE::ActorValue::kMagicka);
            return !(a_magicka > a_cost);
        }
        thread_local bool           t_darkArmed   = false;
        thread_local bool           t_darkFlipped = false;
        std::atomic<std::uint64_t>  g_darkFlips{ 0 };
        std::unordered_map<std::uint64_t, std::uint64_t> g_darkLineMs;   // guarded by g_rlMx

        // SEARCH-STATE OVERRIDE (marth 2026-10-28, field 10-28d): the Light check's FIRST condition is
        // `combatGroup->searchState > 0` (AE 33233 0x5594A0 / SE 32486 0x4FDE20, called at AE 45403 +0x2C / SE 44010
        // +0x2A): the engine lights up only while its group SEARCHES for a lost foe. A substrate holder's group is not
        // searching, so the check stopped there before the darkness test was ever asked. Same pattern, same per-call
        // flag: answered "searching" only while armed. Its second condition (the actor is not fleeing), the cost test
        // and the caster-already-lit test stay the engine's.
        using SearchState_t = bool (*)(RE::CombatController*);
        std::atomic<SearchState_t> g_searchOrig{ nullptr };   // the VERIFIED search-state test, stored before the patch
        thread_local bool          t_searchFlipped = false;
        std::atomic<std::uint64_t> g_searchFlips{ 0 };

        bool SearchStateThunk(RE::CombatController* a_cc) {
            const bool engine = g_searchOrig.load(std::memory_order_acquire)(a_cc);   // ENGINE ANSWERS FIRST
            if (engine || !t_darkArmed) return engine;
            t_searchFlipped = true;
            return true;   // "searching": the claim already chose to cast; its group need not be hunting a lost foe
        }

        bool DarknessThunk(RE::Actor* a_actor) {
            const bool engine = g_darkOrig.load(std::memory_order_acquire)(a_actor);   // ENGINE ANSWERS FIRST
            if (engine || !t_darkArmed) return engine;
            t_darkFlipped = true;
            return true;   // "dark": the claim's driven Light spell is equipped wherever the caster stands
        }

        bool DarkLineDue(RE::FormID a_actor, RE::FormID a_subject) {
            const auto now = apmf::clock::MonotonicMs();
            const auto key = (static_cast<std::uint64_t>(a_actor) << 32) | static_cast<std::uint64_t>(a_subject);
            std::scoped_lock lk(g_rlMx);
            auto& last = g_darkLineMs[key];
            if (last != 0 && now - last < 10000) return false;
            last = now;
            return true;
        }

        // [Probe] bRowVerdict: per (actor, form, hand, row vtable), the engine's answers counted; due when the answer changed (at most
        // every 250 ms) or 10 s passed. Under g_rlMx, released before any log call.
        struct RowVerdict { std::uint64_t ms = 0; std::uint32_t yes = 0, no = 0; bool last = false; };
        std::map<std::tuple<RE::FormID, RE::FormID, int, std::uintptr_t>, RowVerdict> g_rowVerdict;
        std::atomic<bool>                             g_rowVerdictProbe{ false };
        bool RowVerdictDue(RE::FormID a_actor, RE::FormID a_form, int a_hand, std::uintptr_t a_vt, bool a_yes,
                           std::uint32_t& a_outYes, std::uint32_t& a_outNo) {
            const auto now = apmf::clock::MonotonicMs();
            const auto key = std::make_tuple(a_actor, a_form, a_hand, a_vt);
            std::scoped_lock lk(g_rlMx);
            auto& v = g_rowVerdict[key];
            ++(a_yes ? v.yes : v.no);
            a_outYes = v.yes;
            a_outNo  = v.no;
            if (v.ms != 0 && now - v.ms < (v.last == a_yes ? 10000u : 250u)) return false;
            v.ms   = now;
            v.last = a_yes;
            return true;
        }

        // Per runtime (rule 11): 1.6.1170 and 1.5.97 each have their own ids and site offset (VerifiedAddresses rows
        // EquipGate.Light.Site.Check / EquipGate.Light.Darkness). 1.7.104 (site 0x836750 +0xC6 -> 0x691050, found by
        // disassembly) has no MIT table row for either id, and a RELOCATION_ID miss is fatal there, so no REL::ID is
        // built on it: the seat is refused by name.
        constexpr std::uint64_t  kLightCheckAE = 45403, kLightCheckSE = 44010;
        constexpr std::uint64_t  kDarknessAE   = 37567, kDarknessSE   = 36566;
        constexpr std::uintptr_t kDarkSiteOffAE = 0xC6, kDarkSiteOffSE = 0xE2;
        constexpr std::uint64_t  kSearchAE      = 33233, kSearchSE      = 32486;
        constexpr std::uintptr_t kSearchSiteOffAE = 0x2C, kSearchSiteOffSE = 0x2A;

        // The site's bytes NOW (another DLL may have patched it since the self-check): E8 -> the verified target.
        bool SiteCalls(std::uintptr_t a_site, std::uintptr_t a_fn) {
            const auto*  b   = reinterpret_cast<const std::uint8_t*>(a_site);
            std::int32_t rel = 0;
            std::memcpy(&rel, b + 1, sizeof(rel));
            return b[0] == 0xE8 && a_site + 5 + static_cast<std::intptr_t>(rel) == a_fn;
        }

        void InstallLightDarknessSeat() {
            const char* why = nullptr;
            REL::Relocation<std::uintptr_t> lv{
                RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterLight_[0] };
            const bool ae = allowance::IsRuntimeAE1_6();
            const bool se = REL::Module::IsExactly(SKSE::RUNTIME_SSE_1_5_97);
            if (!ae && !se) {
                why = allowance::IsRuntime1_7_104()
                          ? "1.7.104: the Light check and the darkness test have no row in the fork's MIT id table (refused "
                            "by design, the call site is known: 0x836750 +0xC6)"
                          : "the runtime is not exactly 1.6.1170, 1.6.1179 or 1.5.97";
            } else if (GetPrivateProfileIntA("AiCastSeats", "EnableScoreSteer", 1, "Data/SKSE/Plugins/APMF.ini") == 0) {
                why = "[AiCastSeats] EnableScoreSteer=0 (the switch of the claimed-spell lift this completes)";
            } else if (!g_orig.contains(lv.address())) {
                why = "the Light item's CheckShouldEquip (0x0F) is not hooked by this seat";
            }
            // Both seats or neither: the Light check asks the search state first and the darkness last, so one
            // override without the other leaves the claimed Light spell refused all the same.
            std::uintptr_t site = 0, fn = 0, sSite = 0, sFn = 0;
            if (!why) {
                const auto check = REL::ID(se ? kLightCheckSE : kLightCheckAE).address();
                site  = check + (se ? kDarkSiteOffSE : kDarkSiteOffAE);
                fn    = REL::ID(se ? kDarknessSE : kDarknessAE).address();
                sSite = check + (se ? kSearchSiteOffSE : kSearchSiteOffAE);
                sFn   = REL::ID(se ? kSearchSE : kSearchAE).address();
                bool ok = allowance::SeatVerified(fn, "EquipGate.Light.Darkness");
                ok      = allowance::SeatVerified(site, "EquipGate.Light.Site.Check") && ok;
                ok      = allowance::SeatVerified(sFn, "EquipGate.Light.SearchState") && ok;
                ok      = allowance::SeatVerified(sSite, "EquipGate.Light.Site.Search") && ok;
                if (!ok) why = "the address self-check refused a row (listed above)";
            }
            if (!why && !SiteCalls(site, fn))
                why = "the Light check's call site no longer calls the darkness test (another patcher got there first)";
            if (!why && !SiteCalls(sSite, sFn))
                why = "the Light check's call site no longer calls the search-state test (another patcher got there first)";
            if (why) {
                spdlog::warn("[t2a] Light darkness + search-state override NOT installed -- {}. A claimed Light spell is "
                             "equipped only while the caster's group searches, in darkness (the engine's own Light rule).",
                             why);
                return;
            }
            static auto* s_tr = new SKSE::Trampoline("APMF.LightDarkness");
            void* mem = nullptr;
            if (const auto* intfc = SKSE::GetTrampolineInterface()) mem = intfc->AllocateFromBranchPool(64);
            if (mem) s_tr->set_trampoline(mem, 64);
            else s_tr->create(64);
            // Each original is stored BEFORE its site is patched, and it is the VERIFIED target.
            g_darkOrig.store(reinterpret_cast<Darkness_t>(fn), std::memory_order_release);
            g_searchOrig.store(reinterpret_cast<SearchState_t>(sFn), std::memory_order_release);
            const std::uintptr_t prev  = s_tr->write_call<5>(site, &DarknessThunk);
            const std::uintptr_t sPrev = s_tr->write_call<5>(sSite, &SearchStateThunk);
            if (prev != fn || sPrev != sFn)
                spdlog::error("[t2a] Light seats: a previous call target changed between the check and the patch "
                              "(darkness 0x{:X} expected 0x{:X}, search 0x{:X} expected 0x{:X}); the verified tests are called.",
                              prev, fn, sPrev, sFn);
            apmf::sources::RegisterCallSeat(apmf::sources::Facet::kCast, "EquipGate.Light.Site.Check", site, prev);
            apmf::sources::RegisterCallSeat(apmf::sources::Facet::kCast, "EquipGate.Light.Site.Search", sSite, sPrev);
            g_lightItemVt.store(lv.address(), std::memory_order_release);
            spdlog::info("[t2a] Light darkness + search-state override INSTALLED (sites 0x{:X} -> darkness 0x{:X}, 0x{:X} -> "
                         "search state 0x{:X}): a live cast claim's driven Light spell is equipped wherever the caster "
                         "stands and whatever its group is doing; the flee, cost and already-lit conditions still apply.",
                         site, fn, sSite, sFn);
        }

        // Mirrors core/AiCastSeats.cpp's ResolveTypeName exactly (raw
        // MSVC-decorated name; no demangler exists anywhere in this codebase or
        // CommonLib). Never guesses -- returns nullptr on any missing RTTI link.
        const char* ResolveTypeName(std::uintptr_t a_vtableAddr) {
            if (!a_vtableAddr) return nullptr;
            auto* colPtr = *reinterpret_cast<RE::RTTI::CompleteObjectLocator**>(a_vtableAddr - sizeof(void*));
            if (!colPtr) return nullptr;
            auto* td = colPtr->typeDescriptor.get();
            if (!td) return nullptr;
            return td->mangled_name();
        }

        // feat/0x0f-callsite-log: friendly name for the caller RVA captured below.
        // Known 0x0F call sites on 1.6.1170 ONLY (this session's disassembly):
        // 0x80fcd0 (pre-loop, invoked at 0x813643) and 0x813af2/0x813d38/
        // 0x814270/0x8144b2 (selector). Log-label only, nothing gates on it.
        // PER-RUNTIME (CLAUDE.md rule 11): the label table is consulted on
        // 1.6.1170 alone. The 1.5.97 pass (CONFIRMED table, 2026-09-15) did not
        // derive SE call sites for 0x0F, so on any other binary the live RVA is
        // still printed (it is that runtime's own return address, not an AE
        // number) but labelled "unlabelled" rather than "unknown" -- a match of
        // an SE address against an AE literal would be a coincidence, never a
        // fact, so the table is not even consulted there.
        // F2b (2026-10-05): a 1.7.104 table, the same five addresses there (44868 0x824BB0 and
        // 44899 0x8283A0 are identical to 1.6.1170's, so every offset holds; VerifiedAddresses
        // raw-RVA rows EquipGate.CallSiteName.*).
        const char* CallSiteName(std::uintptr_t a_rva) {
            static const bool onAE1170 = REL::Module::get().version() == REL::Version{ 1, 6, 1170, 0 };
            static const bool on17104  = allowance::IsRuntime1_7_104();
            if (on17104) {
                switch (a_rva) {
                    case 0x824bb0: return "pre-loop";
                    case 0x8289d2:
                    case 0x828c18:
                    case 0x829150:
                    case 0x829392: return "selector";
                    default:       return "unknown";
                }
            }
            if (allowance::IsRuntime1_6_1179()) {   // GOG: 44868 (0x811F00) and 44899 (0x8156F0) are the same bodies, moved
                switch (a_rva) {
                    case 0x811f00: return "pre-loop";
                    case 0x815d22:
                    case 0x815f68:
                    case 0x8164a0:
                    case 0x8166e2: return "selector";
                    default:       return "unknown";
                }
            }
            if (!onAE1170) return "unlabelled (call-site table is 1.6.1170 / 1.6.1179 / 1.7.104 only)";
            switch (a_rva) {
                case 0x80fcd0: return "pre-loop";
                case 0x813af2:
                case 0x813d38:
                case 0x814270:
                case 0x8144b2: return "selector";
                default:       return "unknown";
            }
        }
        // ch.8b SEAT 0x0F (feat/ai-cast-seats-impl): which of the 30 patched item
        // vtables are the RESTORE templates. Recorded at install from the two NAMED
        // symbols (never inferred) so the seat's non-chaining force is scoped to
        // exactly the vtables whose CheckShouldEquip IS the vanilla self/foe health
        // gate -- see the SEAT 0x0F block in the thunk below.
        std::unordered_set<std::uintptr_t> g_restoreVtables;
        std::atomic<bool> g_installed{ false };
        // The number of the 30 spell/staff vtables actually patched (channels/SubstrateEquip.cpp asks, F3 of a0112b24).
        std::atomic<int>  g_hooked{ 0 };
        constexpr int     kSpellStaffVtables = 30;
        int               g_staffSeats = 0;   // of the 15 staff vtables, how many carry the thunk (main thread, Install)

        // Per-hand deny (INVARIANTS #18): the vanilla Left/Right Hand BGSEquipSlot
        // forms, resolved ONCE at install through CommonLib's own version-robust
        // singleton (RE::BGSDefaultObjectManager -- the SAME table the engine
        // itself uses to look these up; no hardcoded FormID). A concrete
        // CombatInventoryItem instance's OWN `itemSlot.equipSlot` (set by the AI
        // when IT builds that item for a specific hand) is compared against these
        // to resolve which hand THIS CheckShouldEquip call is deliberating for.
        std::atomic<RE::BGSEquipSlot*> g_leftHandSlot{ nullptr };
        std::atomic<RE::BGSEquipSlot*> g_rightHandSlot{ nullptr };

        // Resolve one Left/Right/Voice default-object slot through the mit-3.7 fork's
        // BGSDefaultObjectManager::GetObject (exact-build init-flag offset + index
        // translation). HISTORY: until F2b this read objects[idx] directly, because the
        // pinned upstream 3.7.0 IsObjectInitialized read its flag through a wrong AE
        // offset (2026-09-06 field diagnosis, root cause of "left-hand slot 0x0"); the
        // fork's F1 fixed that accessor. The result is still validated with the
        // RTTI-checked As<T>(). Returns nullptr (and logs loudly) rather than silently
        // degrading to any-hand on a bad resolution (principle 7 -- never mask a failure).
        RE::BGSEquipSlot* ResolveHandSlot(RE::BGSDefaultObjectManager* dobj, RE::DEFAULT_OBJECT idx,
                                          const char* which) {
            // F2b (2026-10-05): through the fork's accessor, no longer objects[] directly. The
            // mit-3.7 fork fixed the init-flag offset this function was written around (1.6.1170
            // +0xB90, 1.5.97 +0xB80, 1.7.104 +0xBC0) and translates the 1.5.97-numbered index
            // to the running build's (1.7.104 inserts an entry at 188 and five at 263; hand
            // slots 19/20 sit below both, so the index is unchanged on all three builds).
            const auto        i   = static_cast<std::size_t>(idx);
            RE::TESForm* const raw = dobj->GetObject(idx);
            auto* const        slot = raw ? raw->As<RE::BGSEquipSlot>() : nullptr;
            if (!slot) {
                spdlog::error("[t2a] BGSDefaultObjectManager::GetObject({}) did not resolve to a "
                              "BGSEquipSlot for the {} hand (raw = {}) -- per-hand deny REFUSED for "
                              "that hand, not silently degraded to any-hand.",
                              i, which, static_cast<void*>(raw));
            }
            return slot;
        }

        // `callSiteRva`: the engine's 0x0F call site, captured by the registered thunk (EquipGateThunk, below).
        bool EquipGateBody(RE::CombatInventoryItem* a_this, RE::CombatController* a_cc, const std::uintptr_t callSiteRva) {
            const auto vt  = *reinterpret_cast<std::uintptr_t*>(a_this);
            const auto oit = g_orig.find(vt);
            // Foreign object -> "don't equip" is the benign default here,
            // exactly as MFO's CombatStyle.cpp gate treats it (the base impl
            // itself returns false for a fleeing combatant).
            if (oit == g_orig.end()) return false;
            const auto original = reinterpret_cast<CheckShouldEquip_t>(oit->second);

            // Resolve the deliberating actor, the subject form and the hand BEFORE the
            // engine call. The DENY half below still runs engine-answer-first (nothing
            // resolved here is acted on until after `original`); the ch.8b SEAT 0x0F
            // block is the one branch that must decide WITHOUT chaining, and it can
            // only do so if it has these three facts in hand first. See the seat's own
            // block for why chaining is structurally impossible there.
            RE::FormID           fid          = 0;
            RE::FormID           subjectForm  = 0;
            allowance::Hand      callerHand   = allowance::Hand::kUnknown;
            if (a_cc) {
                auto  attPtr = a_cc->attackerHandle.get();   // NiPointer<Actor>
                if (auto* actor = attPtr.get()) fid = actor->GetFormID();

                auto* item  = a_this->item;
                subjectForm = item ? item->GetFormID() : 0;

                // Per-hand deny (INVARIANTS #18): resolve which hand THIS item instance
                // is for from its own itemSlot.equipSlot -- a real struct member (see
                // the static_assert above), not an invented offset. Neither vanilla
                // hand slot (kEitherHandEquip, a null slot, or the singleton table not
                // yet resolved) degrades to kUnknown -- AllowedCastForHand then falls
                // back to the actor-wide floor, never a guess.
                auto*      slot = a_this->itemSlot.equipSlot;
                const auto lh   = g_leftHandSlot.load(std::memory_order_acquire);
                const auto rh   = g_rightHandSlot.load(std::memory_order_acquire);
                callerHand =
                    (slot && slot == lh) ? allowance::Hand::kLeft  :
                    (slot && slot == rh) ? allowance::Hand::kRight :
                                            allowance::Hand::kUnknown;
            }

            // ================================================================
            // ch.8b SEAT 0x0F -- WHICH ITEM ENTERS THE HANDS. THE ONE NON-CHAINING
            // ANSWER IN THIS CODEBASE. (feat/ai-cast-seats-impl; Docs/INVARIANTS.md
            // #20 states the exception and its three conditions.)
            //
            // WHY IT CANNOT CHAIN. The five concrete Restore ITEM templates OVERRIDE
            // CheckShouldEquip with `CombatInventoryItemMagic::CheckShouldEquip
            // (return true) && 0x81f7c0(ctrl, item)`. That static pre-check has NO
            // caster object -- it takes its target DIRECTLY off the CombatController
            // (`spell delivery == kSelf ? ctrl.attacker : ctrl.TARGET`) and runs
            // `ShouldRestore` on it. So the ORIGINAL's answer for a HEALTHY follower
            // fighting a HEALTHY foe is always NO, there is no seat between it and
            // the fields it reads, and `engineSays == false` above would return
            // before anything downstream ran. Chaining here cannot express "heal the
            // ally": the equipment set never admits the heal, the magic context is
            // never built, and seats 0x06/0x0A/0x07/0x0D are NEVER CALLED. This is
            // THE seat that unblocks the whole facet, and it is answered from the
            // claim.
            //
            // WHY THAT IS STILL NOT "MANUFACTURING A DECISION" (#0). APMF does not
            // perform the equip, choose the hand, time it, or animate it: this only
            // says "this heal is ELIGIBLE for your equipment set." The AI's own
            // selection loop still scores it, still applies its slot-mask/range/
            // blackboard/resource gates, still runs its own `Equip magic` leaf with
            // its own animation, and is free not to pick it. And it is the engine's
            // OWN eligibility signal, one level up -- exactly what the engine emits
            // for a vanilla self-heal.
            //
            // SCOPE, three ways, all required simultaneously:
            //   * only the RESTORE item templates (recorded at install; every other
            //     magic/staff template still chains unconditionally, as before);
            //   * only the DRIVEN FORM of a live kIntent_Cast claim on THIS actor
            //     -- proxy-when-one-exists, else spell, so the original kSelf form is
            //     never forced (it would land on the caster, not the ally); and
            //   * only the claim's OWN HAND when this call resolves to one.
            // ================================================================
            // ch.8b SEAT 0 REBUILD TRIGGER (RE notebook J9): ONE lock-free RCU
            // read, resolved here (regardless of which of the 30 vtables `vt` is)
            // and reused by both the SEAT 0x0F block below and the completeness
            // fix. While a live cast claim stands on this actor, re-arm
            // `CombatInventory::dirty` every tick this hook runs for ANY of the
            // actor's items -- the proper, engine-native trigger for the NEXT
            // `CombatInventory::Rebuild` to re-run SEAT 0's classification
            // (core/CastClassify.cpp) for the claim's driven spell, rather than
            // relying solely on MFO's own combat-style-swap side effect (J7's
            // original, still-standing mechanism -- this is additive, never a
            // replacement). `a_cc` is the SAME engine-supplied CombatController*
            // this thunk already reads fid/subjectForm from; no NEW Actor->
            // CombatController resolution is introduced anywhere (there is no
            // CommonLib accessor for that on this pinned rev -- Docs/PROBE-
            // NONALIAS-PACKAGE.md already documents the neighbouring
            // `combatController` field as accessor-less). One bool write,
            // idempotent, no engine call. Scope note: this only fires while THIS
            // hook is already being called for the actor, i.e. the actor must
            // have at least one OTHER existing magic/staff CombatInventoryItem
            // (0x0F's own precondition) -- a follower with literally no other
            // known spell/staff still depends on MFO's pre-existing trigger for
            // the very FIRST rebuild after a claim engages; documented, not
            // silent (see the PR notes).
            apmf::CastSeatClaim seat{};
            bool hasLiveSeat = false;
            if (fid != 0) {
                hasLiveSeat = apmf::ControlMap::Get().TryGetCastSeatClaim(fid, seat) && seat.targetHandle;
                if (hasLiveSeat && a_cc && a_cc->inventory) a_cc->inventory->dirty = true;
            }

            // feat/per-hand-cast-claims: a SECOND concurrent kIntent_Cast claim can
            // now stand on the OTHER hand at the same time. `seat` above (the
            // actor-wide best-basis claim) is deliberately kept ONLY for the
            // rebuild-trigger dirty-mark just above (which wants "is ANY claim live
            // on this actor", regardless of hand) -- every decision below that is
            // scoped to THIS item's own hand must instead read the claim that
            // actually OCCUPIES `callerHand` (a kCastFlag_DualCast claim occupies
            // both). Reading `seat` for those decisions would let the OTHER hand's
            // claim mask or falsely license this hand's own -- the exact
            // self-deny-across-hands bug class this pass exists to close.
            const auto castHand = (callerHand == allowance::Hand::kLeft)    ? apmf::CastHand::kLeft  :
                                   (callerHand == allowance::Hand::kRight)  ? apmf::CastHand::kRight :
                                                                              apmf::CastHand::kUnknown;
            apmf::CastSeatClaim handSeat{};
            const bool haveHandClaim =
                fid != 0 && apmf::ControlMap::Get().TryGetCastSeatClaimForHand(fid, castHand, handSeat);
            const bool hasHandSeat = haveHandClaim && handSeat.targetHandle;
            // kCastFlag_DenyHandOnly (2026-09-06): a claim taken purely to CLOSE this
            // hand. It drives nothing, so it deliberately carries no spell, no proxy
            // and no target -- which means `hasHandSeat` above is false for it (the
            // targetHandle test) and the SEAT block below correctly never seats it.
            // Only the DENY-COMPLETE branch further down cares that it is standing.
            const bool handDenyOnly =
                haveHandClaim && (handSeat.flags & APMF_API::kCastFlag_DenyHandOnly) != 0;

            // HARBINGER 1b (cast slice): every CLAIM-driven answer below -- the Restore seat's YES, the
            // N4 and deny-complete refusals, and the engine-first ch.8 / ch.8b refusals -- replaces the
            // answer of the chain below this seat (the engine, or a module hooked inside 0x0F on this
            // vtable: InsideSource). It stands only when the claim outranks that source on the Cast
            // facet; otherwise this call falls through to the engine's own answer. One counted decision
            // per claim kind per call, asked only where a claim-driven answer is about to be given.
            // NOT ranked (no claim gives it): the completeness fix (an APMF safety rule for a non-self
            // Restore item). The ch.15 kIntent_Equipment refusal is ranked on the EQUIP facet since D2
            // (2026-10-12), below.
            const std::uintptr_t prevFn = oit->second;
            int        castVerdict = -1, selectVerdict = -1;   // -1 not asked, 0 the source stands, 1 the claim wins
            // Everything a decision does (the claim handle, the source, the registry, the line) runs inside
            // the try; a throw keeps the claim's answer (the default-priority answer).
            auto       claimWins   = [&](int& a_verdict, bool a_select, const char* a_what) {
                if (a_verdict < 0) {
                    a_verdict = 1;
                    try {
                        const APMF_API::Handle h = a_select ? apmf::facetattr::SelectClaimHandle(fid)
                                                            : apmf::facetattr::CastClaimHandle(fid);
                        const auto v = apmf::facetattr::Decide(apmf::sources::Facet::kCast, h,
                                                               apmf::facetattr::InsideSource(prevFn), fid,
                                                               "CheckShouldEquip (0x0F): the answer came through a "
                                                               "hook inside the seat that is in no module");
                        a_verdict = v.enforce ? 1 : 0;
                        if (!v.enforce) try {
                            if (apmf::facetattr::LineDue(apmf::sources::Facet::kCast, fid, 0x0F00u))
                                spdlog::info("[t2a] 0x{} CheckShouldEquip item=0x{}: {} -- {}, so the engine's own "
                                             "answer STANDS.",
                                             apmf::log::Hex(fid), apmf::log::Hex(subjectForm), a_what,
                                             apmf::facetattr::WhyStands(apmf::sources::Facet::kCast, v, h));
                        } catch (...) {
                        }
                    } catch (...) {
                        a_verdict = 1;
                    }
                }
                return a_verdict == 1;
            };
            auto castWins   = [&](const char* a_what) { return claimWins(castVerdict, false, a_what); };
            auto selectWins = [&](const char* a_what) { return claimWins(selectVerdict, true, a_what); };

            if (fid != 0 && subjectForm != 0 && g_restoreVtables.contains(vt)) {
                // Hand-scoping (kCastFlag_DualCast included) is already baked into
                // `hasHandSeat`/`handSeat` above -- no separate handOk re-check needed.
                const RE::FormID driven = hasHandSeat ? (handSeat.proxy ? handSeat.proxy : handSeat.spell) : 0;

                // ABI v50: never for a CARRIER copy. Its Restore item would be a NATIVE-row item (trap T1); it falls
                // through to the carrier deny below, which refuses it loudly.
                if (hasHandSeat && driven != 0 && subjectForm == driven && !handSeat.carrier &&
                    castWins("the Restore seat's non-chaining YES for the claim's driven form")) {
                    if (LogDue(fid, subjectForm)) {
                        // feat/0x0f-callsite-log: slot 0x0B GetCategory via the vtable
                        // directly (no new hook) -- confirms category 1 == Restore.
                        using GetCategory_t = std::uint32_t (*)(RE::MagicItem*);
                        std::int64_t category = -1;
                        if (auto* mi = a_this->item ? skyrim_cast<RE::MagicItem*>(a_this->item) : nullptr) {
                            const auto miVt = *reinterpret_cast<std::uintptr_t*>(mi);
                            const auto fn   = *reinterpret_cast<GetCategory_t*>(miVt + 0x0B * sizeof(void*));
                            category        = fn(mi);
                        }
                        spdlog::info("[t2a seat 0x0F] 0x{} CheckShouldEquip item=0x{} -> YES (non-chaining; "
                                     "claim spell 0x{}{} target 0x{}; callsite RVA=0x{} [{}]; category={}) -- "
                                     "ELIGIBLE for the equipment set; the AI's own scoring/slot/range/resource "
                                     "gates still decide whether it is actually equipped.",
                                     apmf::log::Hex(fid), apmf::log::Hex(subjectForm), apmf::log::Hex(handSeat.spell),
                                     handSeat.proxy ? " via delivery-flip proxy" : "", apmf::log::Hex(handSeat.target),
                                     apmf::log::Hex(callSiteRva), CallSiteName(callSiteRva), category);
                    }
                    return true;   // THE non-chaining answer
                }
                if (hasHandSeat && handSeat.proxy != 0 && subjectForm == handSeat.spell &&
                    castWins("the N4 refusal of the original kSelf spell")) {
                    // N4 exactness: while a delivery-flip proxy is being driven, the
                    // ORIGINAL kSelf spell's own Restore item must NOT be allowed to
                    // take the hand instead -- the AI would cast it and silently heal
                    // the CASTER. `AllowedCastForHand` permits spell||proxy, so it
                    // would let this through; deny it explicitly here.
                    if (LogDue(fid, subjectForm))
                        spdlog::info("[t2a seat 0x0F] 0x{} CheckShouldEquip item=0x{} -> NO (N4: the original "
                                     "kSelf spell while its delivery-flip proxy 0x{} is being driven -- would "
                                     "silently heal the caster instead of the claimed ally).",
                                     apmf::log::Hex(fid), apmf::log::Hex(subjectForm), apmf::log::Hex(handSeat.proxy));
                    return false;
                }

                // ch.8b SEAT 0x0F COMPLETENESS FIX (RE notebook J9, Docs/INVARIANTS.md
                // #18): by this point subjectForm is definitely NOT the live claim's
                // driven form (the match above would have returned already) -- so ANY
                // Restore item whose spell delivery is NOT kSelf must be denied
                // outright, whether or not a claim currently stands. Vanilla data
                // never produces one at all (J3: the classifier's key requires
                // delivery==kSelf for every Restore-typed effect), so this changes
                // NOTHING today; it closes the one path a heal-OTHER item could
                // otherwise reach the hands after its claim releases, on the wrong
                // hand, or from a future/foreign source -- 0x81f7c0 aims a non-self
                // Restore item at `ctrl.TARGET`, i.e. the FOE.
                // `item` is a TESForm*; GetDelivery() lives on MagicItem (the same type
                // CastClassify.cpp reads at +0x10). RTTI-checked cast: a non-MagicItem
                // item (or a null one) simply falls through to the normal path below.
                auto* mi = a_this->item ? skyrim_cast<RE::MagicItem*>(a_this->item) : nullptr;
                if (mi && mi->GetDelivery() != RE::MagicSystem::Delivery::kSelf) {
                    if (LogDue(fid, subjectForm))
                        spdlog::info("[t2a seat 0x0F] 0x{} CheckShouldEquip item=0x{} -> NO (completeness fix: "
                                     "non-self-delivery Restore item, {}).",
                                     apmf::log::Hex(fid), apmf::log::Hex(subjectForm),
                                     hasHandSeat && driven != 0 && subjectForm == driven && castVerdict == 0
                                         ? "the live claim's driven form, but its claim LOST priority on the Cast "
                                           "facet (Harbinger 1b), so it is not seated"
                                         : "not the live claim's driven form");
                    return false;
                }
            }

            // ================================================================
            // ch.8b SEAT 0x0F DENY-COMPLETENESS (feat/equip-deny-complete,
            // 2026-09-05 -- CLAUDE.md principle 2, "for every facet a client can
            // claim there must be a COMPLETE deny"). Disassembly (0x813af2)
            // showed 0x0F is only a hard ADMISSION filter: passing it just means
            // an item was not dropped, it still has to WIN the score compare at
            // 0x815050 against every other item that also survived 0x0F, and
            // only the winner occupies the equip slot the behavior thread reads
            // to mint the next CombatBehaviorContextMagic (and, for Restore,
            // the caster the four other seats need). The YES block above only
            // governs the two Restore vtables (its non-chaining bypass is a
            // Restore-ONLY exception, INVARIANTS #20); THIS block is not vtable-
            // scoped at all -- the `subjectForm == driven` exemption immediately
            // below applies IDENTICALLY on all 30 hooked spell/staff templates
            // (Offensive included, now that core/CastSeats.cpp's four caster
            // seats also install there), so a claimed OFFENSE spell's own item
            // is exempted here exactly like a claimed heal's -- it closes the
            // gap for the 28 non-Restore vtables (and the residual Restore case
            // the block above doesn't already return on: a self-delivery Restore
            // item that is neither the driven form nor the N4 original-spell
            // case).
            //
            // Scope, all required and enforced by the guards already in effect
            // at this point in the function: ONLY this actor (fid != 0, read off
            // THIS call's own CombatController -- never a client actor list,
            // #4); ONLY while `hasHandSeat` is true, i.e. exactly for the
            // duration ControlMap reports a live kIntent_Cast claim occupying
            // THIS ITEM'S OWN HAND (TryGetCastSeatClaimForHand above, feat/
            // per-hand-cast-claims -- the same hand-scoped read the YES branch
            // uses; a claim standing only on the OTHER hand leaves `hasHandSeat`
            // false here, so it never fires for a hand that has no claim of its
            // own, no latched/cached state, lifts the instant the claim releases
            // or its TTL expires); ONLY on the 30 hooked spell/staff vtables
            // (this thunk is never reached for anything else -- line ~191
            // already returned false for a foreign vtable).
            //
            // PER-SET NARROWING (2026-09-06 field fix -- v0.9.1 shipped this
            // block actor-wide/both-hands and it disarmed a follower's ENTIRE
            // spell kit for the life of ANY cast claim, heal or offense: 552
            // denies vs 13 allows on the deck, follower unable to fight while a
            // heal claim stood). Disassembly now CONFIRMS the equip slot is not
            // one actor-wide contest: there are TWO independent CombatEquipment
            // sets (`r15+0x118`/mask `+0x130` and `r15+0x148`/mask `+0x160`),
            // each filled by its own ordered `CombatEquipment::AddItem` (0x80e490)
            // pass keyed on the ITEM's OWN equip-slot bitmask (`item->+0x28`),
            // first-come-first-served -- and the tail (0x814783-0x814887) never
            // cross-picks a winner between the two sets. An item resolved to the
            // OTHER hand is therefore not competing for the claimed item's slot
            // AT ALL, and denying it was strictly more than this seat's one job
            // ("win the claimed item's own slot") ever required.
            //
            // `callerHand` (resolved above, same per-hand read AllowedCastForHand
            // uses) narrows the deny to items on the CLAIM's OWN hand (its
            // CastFlags hand hint, default right; kCastFlag_DualCast occupies
            // both) ONLY -- `TryGetCastSeatClaimForHand` folds all of that
            // matching in, so `hasHandSeat`/`handSeat` already ARE "the claim (if
            // any) for this item's hand". kUnknown (a call this hook cannot
            // resolve to a hand -- an instant/kOther caster's item) keeps the
            // former actor-wide floor (that overload forwards to the unscoped,
            // any-hand read): we cannot prove which set an unresolvable item
            // lands in, so the conservative choice stands there, exactly as it
            // always has. The claimed item's OWN slot is still guaranteed: every
            // OTHER item competing for that SAME hand is still denied,
            // unconditionally, for as long as that hand's claim stands -- and,
            // feat/per-hand-cast-claims, a SECOND concurrent claim on the OTHER
            // hand is equally guaranteed its OWN slot, independently -- nothing
            // here weakens why heals started working, and nothing here lets one
            // hand's claim suppress the other's.
            //
            // TWO KNOWN HOLES -- documented, not fixed here (see the brief):
            //   (1) weapon/fist item classes have no concrete header class to
            //       hook (same finding as the file banner above) and can still
            //       out-score us on the SAME hand;
            //   (2) Actor::StartCombat's direct ActorEquipManager equip path
            //       (0x6b6bb5..0x6b6c02) bypasses this selector entirely.
            // ================================================================
            // feat/per-hand-cast-claims: narrowed to `hasHandSeat` (the claim that
            // occupies THIS item's own hand, kCastFlag_DualCast already folded in by
            // TryGetCastSeatClaimForHand) rather than `hasLiveSeat`/`seat` (any hand).
            // With two concurrent claims possible, `hasLiveSeat` being true no longer
            // means THIS hand is claimed -- it could be the OTHER hand's claim making
            // it true while THIS hand has none at all, which would have wrongly
            // denied every item on an UNCLAIMED hand (a self-deny-across-hands bug:
            // the follower's own free hand would lose the ability to equip anything
            // for as long as the OTHER hand held a claim).
            // A DENY-ONLY claim (kCastFlag_DenyHandOnly) arms this same branch: it is
            // a standing claim on this hand whose driven form is NONE, so `driven`
            // below is 0 and every spell/staff item on the hand is denied -- one
            // deny path, not a second mechanism. The difference from a driving claim
            // is only that nothing survives the deny, which is exactly what the
            // client declared (APMF_API.h, kCastFlag_DenyHandOnly).
            if (g_denyCompleteEnabled.load(std::memory_order_relaxed) &&
                (hasHandSeat || handDenyOnly) && fid != 0 && subjectForm != 0) {
                const RE::FormID driven = handSeat.proxy ? handSeat.proxy : handSeat.spell;
                if ((driven == 0 || subjectForm != driven) && castWins("the deny-complete refusal")) {
                    if (LogDue(fid, subjectForm))
                        spdlog::info("[t2a seat 0x0F] 0x{} CheckShouldEquip item=0x{} -> NO (deny-complete: "
                                     "a {} stands on this actor's hand [claim spell 0x{}{}] -- every other "
                                     "spell/staff item competing for the CLAIM'S OWN equip-slot set is denied "
                                     "so the claimed form is the sole survivor of that set's score compare; "
                                     "the OTHER hand's own claim (if any) and items are untouched).",
                                     apmf::log::Hex(fid), apmf::log::Hex(subjectForm),
                                     handDenyOnly ? "DENY-ONLY hand claim (drives nothing, admits nothing)"
                                                  : "cast claim",
                                     apmf::log::Hex(handSeat.spell), handSeat.proxy ? " via delivery-flip proxy" : "");
                    return false;
                }
            }

            // ---- From here down: UNCHANGED, engine-answer-first DENY (#17). The
            // engine gets the first word and APMF only ever flips its YES to NO. ----
            // LIGHT DARKNESS OVERRIDE (see DarknessThunk): armed only for the claim's DRIVEN form on its own hand,
            // on the Light item, while the claim outranks the source beneath this seat.
            bool darkArm = false;
            if (fid != 0 && subjectForm != 0 && hasHandSeat && vt == g_lightItemVt.load(std::memory_order_relaxed)) {
                const RE::FormID driven = handSeat.proxy ? handSeat.proxy : handSeat.spell;
                darkArm = driven != 0 && subjectForm == driven && castWins("the Light darkness override");
            }
            t_darkArmed   = darkArm;
            t_darkFlipped   = false;
            t_searchFlipped = false;
            bool engineSays = original(a_this, a_cc);
            t_darkArmed = false;
            if (t_searchFlipped) g_searchFlips.fetch_add(1, std::memory_order_relaxed);
            if (t_darkFlipped) g_darkFlips.fetch_add(1, std::memory_order_relaxed);
            if (darkArm && DarkLineDue(fid, subjectForm))
                spdlog::info("[t2a] 0x{} CheckShouldEquip item=0x{} (Light, the driven form of the cast claim on hand {}, "
                             "claim spell 0x{}{}): search-state veto {}, darkness veto {} -> engine answer {} (flips since "
                             "load: search {}, darkness {}).",
                             apmf::log::Hex(fid), apmf::log::Hex(subjectForm),
                             callerHand == allowance::Hand::kLeft ? "L" : callerHand == allowance::Hand::kRight ? "R" : "?",
                             apmf::log::Hex(handSeat.spell), handSeat.proxy ? " via delivery-flip proxy" : "",
                             t_searchFlipped ? "OVERRIDDEN" : "not raised",
                             t_darkFlipped ? "OVERRIDDEN" : "not reached or not raised",
                             engineSays ? "YES" : "NO (a later condition: fleeing, cost, or the caster already lit)",
                             g_searchFlips.load(std::memory_order_relaxed), g_darkFlips.load(std::memory_order_relaxed));
            if (g_logEnabled.load(std::memory_order_relaxed) && fid != 0 && LogDue(fid, subjectForm)) {
                const char* cls = ResolveTypeName(vt);
                spdlog::info("[t2a] 0x{} CheckShouldEquip item=0x{} class={} hand={} engineSays={}",
                             apmf::log::Hex(fid), apmf::log::Hex(subjectForm), cls ? cls : "<unresolved>",
                             callerHand == allowance::Hand::kLeft    ? "L" :
                             callerHand == allowance::Hand::kRight   ? "R" : "?",
                             engineSays ? "YES" : "NO");
            }
            // [Probe] bRowVerdict (default 0, OBSERVE ONLY; plan 7(b) step 1): the engine's own 0x0F answer for a live
            // claim's driven form on a row with NO admission below (Ward, Summon, BoundItem, Armor, Cloak, Invisibility,
            // Script, Offensive, Reanimate, and Light with its veto override). Logged at each change of the answer, and
            // every 10 s while it stays.
            if (g_rowVerdictProbe.load(std::memory_order_relaxed) && fid != 0 && subjectForm != 0 && hasHandSeat &&
                (!g_rowItemVts.contains(vt) || rowequip::OwnRow(RowBit(vt)))) {
                const RE::FormID driven = handSeat.proxy ? handSeat.proxy : handSeat.spell;
                if (driven != 0 && subjectForm == driven) {
                    std::uint32_t yes = 0, no = 0;
                    if (RowVerdictDue(fid, subjectForm, static_cast<int>(callerHand), vt, engineSays, yes, no)) {
                        const char* cls = ResolveTypeName(vt);
                        spdlog::info("[t2a row verdict] 0x{} CheckShouldEquip item=0x{} '{}' class={} hand={} (the driven form "
                                     "of the cast claim, claim spell 0x{}{}, target 0x{}): the ENGINE's 0x0F says {}; {} "
                                     "admission on this row. Answers so far: YES {} / NO {}; fleeing {}.",
                                     apmf::log::Hex(fid), apmf::log::Hex(subjectForm),
                                     a_this->item && a_this->item->GetName() ? a_this->item->GetName() : "?",
                                     cls ? cls : "<unresolved>",
                                     callerHand == allowance::Hand::kLeft ? "L" : callerHand == allowance::Hand::kRight ? "R" : "?",
                                     apmf::log::Hex(handSeat.spell), handSeat.proxy ? " via delivery-flip proxy" : "",
                                     apmf::log::Hex(handSeat.target), engineSays ? "YES" : "NO", RowBit(vt) != 0 ? "an" : "no", yes, no,
                                     a_cc && a_cc->state ? (a_cc->IsFleeing() ? "yes" : "no") : "?");
                    }
                }
            }
            // [Probe] bCarrierProbe (default 0, OBSERVE ONLY; double proxy plan package P, core/CarrierProbe.h): P1 the
            // item the engine built for the claim's driven form and, on the Script item, which of its own conditions said
            // NO; P3 a both-hands item. Reads the ENGINE's answer, before any admission below; changes nothing.
            if (apmf::carrierprobe::Enabled() && fid != 0 && subjectForm != 0 && hasHandSeat) {
                const RE::FormID driven = handSeat.proxy ? handSeat.proxy : handSeat.spell;
                if (driven != 0 && subjectForm == driven)
                    apmf::carrierprobe::NoteShouldEquip(fid, a_this, a_cc, vt, ResolveTypeName(vt),
                                                        callerHand == allowance::Hand::kLeft    ? 'L' :
                                                        callerHand == allowance::Hand::kRight   ? 'R' : '?',
                                                        engineSays, handSeat);
            }
            // ROW EQUIP ADMISSION (ABI v46, see g_rowItemVts): the claim's driven form on its own hand.
            if (!engineSays && a_cc && fid != 0 && subjectForm != 0 && hasHandSeat &&
                (rowequip::OwnRow(RowBit(vt)) ? g_ownRowEquipOn : g_rowEquipOn).load(std::memory_order_relaxed) &&
                (apmf::castseats::CoverageMask() & RowBit(vt)) != 0) {   // S1: this row's caster is seated
                const RE::FormID driven = handSeat.proxy ? handSeat.proxy : handSeat.spell;
                if (driven != 0 && subjectForm == driven && castWins("the row equip admission")) {
                    const bool  fleeing = a_cc->state && a_cc->IsFleeing();
                    auto        tgtPtr  = handSeat.targetHandle.get();
                    auto*       spell   = a_this->item ? a_this->item->As<RE::MagicItem>() : nullptr;
                    const std::uint32_t row = RowBit(vt);
                    const bool  own     = rowequip::OwnRow(row);
                    auto        selfPtr = own ? a_cc->attackerHandle.get() : RE::NiPointer<RE::Actor>{};
                    const bool  onTarget = !fleeing && spell && apmf::castseats::EffectAlreadyOn(tgtPtr.get(), spell);
                    const bool  onCaster = !fleeing && spell && apmf::castseats::EffectAlreadyOn(selfPtr.get(), spell);
                    const bool  applied  = onTarget || onCaster;
                    bool  wardLow = false;   // the ward's own floor, as the engine asks it
                    float share   = 1.0f;
                    if (row == APMF_API::kCastSeat_Ward) {
                        auto* avo = selfPtr ? selfPtr->AsActorValueOwner() : nullptr;
                        if (avo) share = rowequip::MagickaShare(avo->GetActorValue(RE::ActorValue::kMagicka),
                                                                avo->GetPermanentActorValue(RE::ActorValue::kMagicka));
                        wardLow = !avo || rowequip::WardTooLow(share, g_wardEquipLimit->GetFloat());
                    }
                    // S2: the engine's afford test for a spell item (see the banner). The cost is the item's own.
                    float cost = 0.0f, magicka = 0.0f;
                    const bool broke = !fleeing && !applied && SpellItemBroke(a_this, a_cc, spell, cost, magicka);
                    const char* cls     = ResolveTypeName(vt);
                    const auto keep = rowequip::Decide(row, fleeing, onTarget, onCaster, wardLow, broke);
                    if (keep == rowequip::Keep::kAdmit) {
                        engineSays = true;
                        g_rowEquipFlips.fetch_add(1, std::memory_order_relaxed);
                    }
                    if (DarkLineDue(fid, subjectForm ^ 0x20000000u))
                        spdlog::info("[t2a row equip] 0x{} CheckShouldEquip item=0x{} class={} hand={} (the driven form of "
                                     "the cast claim, claim spell 0x{}{}, target 0x{}): the engine's own row condition "
                                     "said NO -> {} ({} admission(s) since load).",
                                     apmf::log::Hex(fid), apmf::log::Hex(subjectForm), cls ? cls : "<unresolved>",
                                     callerHand == allowance::Hand::kLeft ? "L" : callerHand == allowance::Hand::kRight ? "R" : "?",
                                     apmf::log::Hex(handSeat.spell), handSeat.proxy ? " via delivery-flip proxy" : "",
                                     apmf::log::Hex(handSeat.target),
                                     fleeing   ? std::string("NO kept: the actor is fleeing")
                                     : applied ? std::string(own ? "NO kept: the spell's effect is already on the caster or the claim's target"
                                                                 : "NO kept: the spell's effect is already on the claim's target")
                                     : keep == rowequip::Keep::kWardFloor ? fmt::format("NO kept: his Magicka is at {:.0f}% of full, not above the engine's ward floor", share * 100.0f)
                                     : broke   ? fmt::format("NO kept: he cannot afford it (Magicka {:.0f}, the item's cost "
                                                             "{:.0f})", magicka, cost)
                                               : std::string("ADMITTED: WHETHER and AT WHOM are the claim's (not fleeing, "
                                                             "effect not on the target, affordable or a staff; the engine's "
                                                             "cooldown / distance / applies-to-target tests are not asked)"),
                                     g_rowEquipFlips.load(std::memory_order_relaxed));
                }
            }
            // CARRIER ADMISSION (ABI v50, H-C1): the claim's CARRIER copy on its own hand, on the Script item. Overrides
            // the Script item's shared timer, "applies to the target" and "already applied" asked of the foe
            // (carrier-probes-re.md section 3: 2, 6, 5). Kept: fleeing, already applied on the CLAIM's target, afford.
            if (!engineSays && a_cc && fid != 0 && subjectForm != 0 && hasHandSeat && handSeat.carrier &&
                subjectForm == handSeat.proxy && g_carrierEquipOn.load(std::memory_order_relaxed) && IsScriptItemVt(vt) &&
                (apmf::castseats::CoverageMask() & APMF_API::kCastSeat_Script) != 0 && castWins("the carrier admission")) {
                const bool  fleeing  = a_cc->state && a_cc->IsFleeing();
                auto        tgtPtr   = handSeat.targetHandle.get();
                auto*       spell    = a_this->item ? a_this->item->As<RE::MagicItem>() : nullptr;
                const bool  onTarget = !fleeing && spell && apmf::castseats::EffectAlreadyOn(tgtPtr.get(), spell);
                float       cost = 0.0f, magicka = 0.0f;
                const bool  broke = !fleeing && !onTarget && SpellItemBroke(a_this, a_cc, spell, cost, magicka);
                const auto  keep  = apmf::carrier::Decide(fleeing, onTarget, broke);
                if (keep == apmf::carrier::Keep::kAdmit) {
                    engineSays = true;
                    g_carrierFlips.fetch_add(1, std::memory_order_relaxed);
                }
                if (DarkLineDue(fid, subjectForm ^ 0x04000000u)) {
                    const char* cls = ResolveTypeName(vt);
                    spdlog::info("[t2a carrier equip] 0x{} CheckShouldEquip item=0x{} class={} hand={} (the carrier copy of "
                                 "the cast claim, claim spell 0x{}, target 0x{}): the engine's Script item said NO -> {} ({} "
                                 "admission(s) since load).",
                                 apmf::log::Hex(fid), apmf::log::Hex(subjectForm), cls ? cls : "<unresolved>",
                                 callerHand == allowance::Hand::kLeft ? "L" : callerHand == allowance::Hand::kRight ? "R" : "?",
                                 apmf::log::Hex(handSeat.spell), apmf::log::Hex(handSeat.target),
                                 keep == apmf::carrier::Keep::kFleeing ? std::string("NO kept: the actor is fleeing")
                                 : keep == apmf::carrier::Keep::kApplied
                                     ? std::string("NO kept: the spell's effect is already on the claim's target")
                                 : keep == apmf::carrier::Keep::kBroke
                                     ? fmt::format("NO kept: he cannot afford it (Magicka {:.0f}, the item's cost {:.0f})", magicka, cost)
                                     : std::string("ADMITTED: WHETHER and AT WHOM are the claim's (the shared Script timer, "
                                                   "applies-to-target and already-applied on the foe are not asked)"),
                                 g_carrierFlips.load(std::memory_order_relaxed));
                }
            }
            if (!engineSays) return false;   // the AI already declined -- nothing to own
            if (!a_cc || fid == 0) return engineSays;

            // CARRIER DENY (ABI v50, H-C1). A carrier copy is equipped only while a live outranking claim drives it on
            // THIS hand, and only as the Script item its claim asked for. Unranked on purpose (it withdraws only what
            // Harbinger itself created: the one-hop gap after a claim ends, a basis loser, an item that outlived its
            // claim, another actor's stale item of a re-pointed slot). No dirty write (the skill-gate deny's rule:
            // the rebuild is incremental). Runs before the skill-gate deny.
            if (subjectForm != 0 && apmf::castproxy::IsCarrierForm(subjectForm)) {
                const bool drives = hasHandSeat && handSeat.carrier && handSeat.proxy == subjectForm &&
                                    castWins("the carrier deny exemption");
                if (!drives) {
                    g_carrierDenies.fetch_add(1, std::memory_order_relaxed);
                    if (DarkLineDue(fid, subjectForm ^ 0x08000000u))
                        spdlog::info("[t2a carrier] 0x{} CheckShouldEquip item=0x{} -> NO: a carrier copy that no live "
                                     "outranking claim drives on this hand. {} such refusal(s) since load.",
                                     apmf::log::Hex(fid), apmf::log::Hex(subjectForm),
                                     g_carrierDenies.load(std::memory_order_relaxed));
                    return false;
                }
                if (!IsScriptItemVt(vt)) {   // trap T1: never let a carrier claim run on the row it asked to avoid
                    bool say = false;
                    {
                        std::scoped_lock lk(g_rlMx);
                        say = g_carrierNativeLogged.emplace(fid, subjectForm).second;
                    }
                    if (say) {
                        const char* cls = ResolveTypeName(vt);
                        spdlog::error("[t2a carrier] 0x{} CheckShouldEquip item=0x{}: the carrier copy's item was built on "
                                      "a NATIVE row (class {}): it was classified while no claim was visible. NOT admitted, "
                                      "the claim will not fire on a wrong row.",
                                      apmf::log::Hex(fid), apmf::log::Hex(subjectForm), cls ? cls : "<unresolved>");
                    }
                    return false;
                }
            }

            // SKILL-GATE DENY (ABI v46, core/CastClassify.cpp THE SKILL GATE). An item that exists only because
            // a claim's driven form was admitted past the engine's minimum-skill test outlives that claim for
            // the rest of the fight (the engine's rebuild keeps it). While NO live claim drives the form and the engine's test still refuses
            // the spell for this actor, it is never admitted here: the admission gives the engine's own AI
            // nothing it did not have. Unranked on purpose (it withdraws what Harbinger itself let in).
            if (subjectForm != 0 && apmf::castclassify::SkillAdmitted(fid, subjectForm)) {
                // Review S4: "a claim drives it" is the SAME hand-scoped, ranked test every other claim answer in
                // this thunk uses (the claim on THIS item's hand names this form and outranks the seat's source).
                // A claim on the other hand, or one the engine's answers stand against, does not exempt the item.
                const RE::FormID drivenHere = hasHandSeat ? (handSeat.proxy ? handSeat.proxy : handSeat.spell) : 0;
                if (!(drivenHere != 0 && drivenHere == subjectForm && castWins("the skill-gate deny exemption"))) {
                    auto  attPtr = a_cc->attackerHandle.get();
                    auto* spell  = a_this->item ? a_this->item->As<RE::MagicItem>() : nullptr;
                    apmf::castclassify::SkillGateWhy why{};
                    if (attPtr && spell && apmf::castclassify::SkillGateRefuses(attPtr.get(), spell, &why)) {
                        g_skillDenies.fetch_add(1, std::memory_order_relaxed);
                        // No rebuild is asked for (re-check R1): the engine's rebuild is incremental (AE 0x811030), keeps
                        // the item of every spell the actor still knows and never re-runs the skill test for it, so a
                        // dirty write would drop nothing and repeat for the rest of the fight. This refusal is the deny.
                        if (DarkLineDue(fid, subjectForm ^ 0x10000000u))
                            spdlog::info("[t2a skill gate] 0x{} CheckShouldEquip item=0x{} -> NO: this item exists only "
                                         "through a cast claim's skill-gate admission, no claim drives it now and the "
                                         "engine's minimum-skill test still refuses it (effect 0x{} needs skill AV {} >= "
                                         "{}, he has {:.0f}). {} such refusal(s) since load.",
                                         apmf::log::Hex(fid), apmf::log::Hex(subjectForm), apmf::log::Hex(why.effect),
                                         why.av, why.need, why.have, g_skillDenies.load(std::memory_order_relaxed));
                        return false;
                    }
                }
            }

            // Off-hand loan exemption (mirrors MFO CombatStyle.cpp's WantedSpell
            // rule): if this item IS the actor's own actively-claimed ch.8 spell,
            // it is equippable no matter what a ch.15 weapon-order claim says --
            // resolved directly off the SAME winning claim the ch.8 exclusivity
            // check below reads, so both branches necessarily agree with it.
            APMF_API::APMF_Param castClaim{};
            const bool isClaimedSpell =
                subjectForm != 0 &&
                apmf::ControlMap::Get().TryGetOwningClaim(fid, APMF_API::kIntent_SelectSpell, castClaim) &&
                castClaim.form == subjectForm;
            if (isClaimedSpell) return engineSays;

            // Same exemption, one level deeper -- the claim's DELIVERY-FLIP PROXY
            // (H1, the 2026-09-05 drive-chain review; the rule outlived the drive
            // that exposed it). The exemption directly above only recognises the
            // ch.8 claim's literal `param.form`; when a ch.8b claim carries a
            // delivery-flip PROXY, that proxy is a form the ch.8 claim never names,
            // so the ch.8 narrow below would deny the very item the AI is being asked
            // to equip for the claimed cast. `CastClaimNamesForHand` is the
            // strict positive test (a kIntent_Cast claim standing on THIS hand
            // naming THIS spell-or-proxy), so this widens nothing else: it admits
            // exactly the spell/proxy pair the ch.8b claim already admits, and
            // still lets the ENGINE have the final word. Applied here for the same
            // reason as in CastGate -- a claim keyed on a FormID must admit the
            // substitute form at EVERY gate that keys on that FormID.
            if (allowance::CastClaimNamesForHand(fid, subjectForm, callerHand))
                return engineSays;

            // ch.8 -- cast-select exclusivity (unchanged: deny any OTHER spell
            // while a SelectSpell claim names one).
            if (!allowance::Allowed(fid, APMF_API::kIntent_SelectSpell, subjectForm) &&
                selectWins("the ch.8 select refusal"))
                return false;

            // ch.15 -- weapon-order claim: deny any spell/staff re-arm while a
            // kIntent_Equipment claim holds this actor's hands (its param.form,
            // a weapon FormID, never matches a spell/staff subjectForm, so a
            // held claim denies every item this hook sees -- the exemption
            // above already let the claimed cast spell through).
            // D2 (marth 2026-10-12): ranked like every other equip deny -- it stands only while the
            // ch.15 claim outranks the source beneath this seat (InsideSource) on the EQUIP facet. A
            // registry throw keeps the claim's answer (the default-priority answer, claimWins' rule).
            if (!allowance::Allowed(fid, APMF_API::kIntent_Equipment, subjectForm)) {
                bool enforce = true;
                try {
                    APMF_API::APMF_Param p15{};
                    float                b15 = 0.0f;
                    APMF_API::Handle     h15 = APMF_API::kInvalidHandle;
                    apmf::ControlMap::Get().TryGetOwningClaimBasis(fid, APMF_API::kIntent_Equipment, p15, b15, &h15);
                    const auto v = apmf::facetattr::Decide(apmf::sources::Facet::kEquipWeapon, h15,
                                                           apmf::facetattr::InsideSource(prevFn), fid,
                                                           "CheckShouldEquip (0x0F): the answer came through a "
                                                           "hook inside the seat that is in no module");
                    enforce = v.enforce;
                    if (!enforce) try {
                        if (apmf::facetattr::LineDue(apmf::sources::Facet::kEquipWeapon, fid, 0x0F15u))
                            spdlog::info("[t2a] 0x{} CheckShouldEquip item=0x{}: the ch.15 refusal -- {}, so the "
                                         "engine's own answer STANDS.",
                                         apmf::log::Hex(fid), apmf::log::Hex(subjectForm),
                                         apmf::facetattr::WhyStands(apmf::sources::Facet::kEquipWeapon, v, h15));
                    } catch (...) {
                    }
                } catch (...) {
                    enforce = true;
                }
                if (enforce) return false;
            }

            // ch.8b -- cast-execution claim: while a kIntent_Cast claim stands the AI
            // may not re-arm THE CLAIMED HAND with any spell/staff OTHER than the
            // claimed cast spell/proxy (the freeze-free equivalent of "the package
            // holds the spell in hand"). AllowedCastForHand permits exactly claim
            // spell + proxy on the claim's own hand, denies every other subjectForm
            // on that hand, and -- per-hand deny, INVARIANTS #18 -- leaves the OTHER
            // hand's re-arm decision untouched (callerHand resolved above); an actor
            // with no cast claim, or a call this hook cannot resolve to a hand, is
            // unaffected / degrades to the actor-wide floor.
            if (!allowance::AllowedCastForHand(fid, subjectForm, callerHand) && castWins("the ch.8b cast refusal"))
                return false;

            return engineSays;
        }

        // THE REGISTERED THUNK (its address goes in the 30 vtables). D1 (2026-12-22): the ch.17 declaration answers
        // before everything, so before the engine's original, the Restore seat's non-chaining YES and every other YES in
        // the body. A refused item never reaches them.
        bool EquipGateThunk(RE::CombatInventoryItem* a_this, RE::CombatController* a_cc) {
            // feat/0x0f-callsite-log: captured FIRST, before any other call, so it
            // is the genuine caller, not a frame this thunk itself pushed.
            const auto callSiteRva =
                reinterpret_cast<std::uintptr_t>(_ReturnAddress()) - REL::Module::get().base();
            const auto it = g_orig.find(*reinterpret_cast<std::uintptr_t*>(a_this));
            if (it != g_orig.end() && apmf::handblock::SelectionDenied(a_this, a_cc, it->second, callSiteRva, "Staff"))
                return false;
            return EquipGateBody(a_this, a_cc, callSiteRva);
        }

    }

    void Install() {
        if (REL::Module::IsVR()) {
            spdlog::warn("[t2a] VR runtime -- CombatInventoryItem vtable indices are SE/AE-only "
                         "verified; CheckShouldEquip allowance NOT installed.");
            return;
        }
        if (!allowance::RuntimeSupported()) {   // G1: exact build, never the 1.6 path by bucket
            spdlog::error("[t2a] runtime {} is not exactly 1.6.1170, 1.6.1179, 1.5.97 or 1.7.104 -- the CombatInventoryItem "
                          "CheckShouldEquip slot and the objects[] read are verified on those four only; "
                          "CheckShouldEquip allowance NOT installed (REFUSED).",
                          REL::Module::get().version().string("."));
            return;
        }
        if (g_installed.exchange(true)) return;

        g_logEnabled.store(GetPrivateProfileIntA("EquipGate", "EnableEquipGateLog", 0,
                                                  "Data/SKSE/Plugins/APMF.ini") != 0,
                           std::memory_order_relaxed);
        g_denyCompleteEnabled.store(GetPrivateProfileIntA("EquipGate", "EnableEquipDenyComplete", 1,
                                                           "Data/SKSE/Plugins/APMF.ini") != 0,
                                    std::memory_order_relaxed);
        // card 1dfcuabcr7c (H1): the itemless rebuild ask at the WEAPON 0x0F seat (core/HandBlock.cpp calls it).
        g_itemlessOn.store(GetPrivateProfileIntA("CastSeats", "EnableItemlessRebuild", 1, "Data/SKSE/Plugins/APMF.ini") != 0,
                           std::memory_order_release);
        spdlog::info("[ch.8b rebuild] itemless rebuild ask {} ([CastSeats] EnableItemlessRebuild): while a driving cast "
                     "claim's driven form has no combat item, the weapon 0x0F seat (evaluate sites) sets the actor's "
                     "CombatInventory::dirty so the engine runs its own rebuild (add-item, the skill gate), at most once "
                     "per {} ms per (actor, form, claim).",
                     g_itemlessOn.load(std::memory_order_relaxed) ? "ON" : "OFF", pure::kItemlessRebuildRetryMs);

        // Per-hand deny (INVARIANTS #18): resolve the vanilla Left/Right Hand
        // BGSEquipSlot forms ONCE, through CommonLib's own version-robust
        // BGSDefaultObjectManager singleton (the same table the engine consults) --
        // never a hardcoded FormID. A null result (a runtime that somehow has no
        // default-object table populated yet) just means every item resolves to
        // Hand::kUnknown below and this gate degrades to its pre-existing
        // actor-wide floor -- never a crash, never a guess.
        if (auto* dobj = RE::BGSDefaultObjectManager::GetSingleton()) {
            g_leftHandSlot.store(ResolveHandSlot(dobj, RE::DEFAULT_OBJECT::kLeftHandEquip, "left"),
                                 std::memory_order_release);
            g_rightHandSlot.store(ResolveHandSlot(dobj, RE::DEFAULT_OBJECT::kRightHandEquip, "right"),
                                  std::memory_order_release);
        }

        // Expected RTTI base: CombatInventoryItem (CheckShouldEquip is declared
        // there; every concrete spell/staff instantiation derives it).
        REL::Relocation<void*> expectedTD{ RE::RTTI_CombatInventoryItem };

        // All 30 VariantIDs below (28 + the two _CombatMagicCasterArmor_ rows)
        // decode to RTTI-verified vtables on 1.6.1170 and 1.5.97, slot 0x0F a
        // 0x42-byte per-instantiation function on both -- CONFIRMED table
        // (2026-09-15) "28 (really 30) CombatInventoryItemMagicT combos".
        const REL::VariantID kVtables[] = {
            // spells in hand
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterOffensive_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterRestore_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterWard_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterSummon_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterStagger_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterDisarm_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterCloak_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterLight_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterInvisibility_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterBoundItem_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterTargetEffect_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterParalyze_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterScript_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterReanimate_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterArmor_[0],
            // staves in hand (a staff strips the forced weapon exactly like a
            // spell does, and EquipWeapon counts a staff as NEITHER category)
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterOffensive_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterRestore_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterWard_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterSummon_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterStagger_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterDisarm_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterCloak_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterLight_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterInvisibility_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterBoundItem_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterTargetEffect_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterParalyze_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterScript_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterReanimate_[0],
            RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterArmor_[0],
        };
        constexpr std::size_t kCheckShouldEquip = 0x0F;

        const int n = allowance::InstallOnVtables(kVtables, kCheckShouldEquip, &EquipGateThunk,
                                                   expectedTD.get(), "t2a", g_orig);
        static_assert(sizeof(kVtables) / sizeof(kVtables[0]) == kSpellStaffVtables);
        static_assert(kSpellStaffVtables == 2 * kStaffItemClasses);   // the staves are the second half of the list
        for (std::size_t i = kStaffItemClasses; i < std::size(kVtables); ++i)
            if (g_orig.contains(REL::Relocation<std::uintptr_t>{ kVtables[i] }.address())) ++g_staffSeats;
        g_hooked.store(n, std::memory_order_release);

        // ch.8b SEAT 0x0F scope (feat/ai-cast-seats-impl): record WHICH of the vtables
        // just patched are the RESTORE templates, from the two NAMED symbols -- never
        // inferred from a class name at runtime. Only these two may ever take the
        // seat's non-chaining branch; the other 28 keep chaining unconditionally.
        // A symbol InstallOnVtables SKIPPED (failed RTTI derivation) is simply absent
        // from g_orig, so the thunk never runs for it and this set is harmless.
        for (const auto& id : { RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterRestore_[0],
                                RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterRestore_[0] }) {
            REL::Relocation<std::uintptr_t> vt{ id };
            if (g_orig.contains(vt.address())) g_restoreVtables.insert(vt.address());
        }
        InstallLightDarknessSeat();
        // ABI v46: the row equip admission (see g_rowItemVts). Only vtables this Install() hooked.
        {
            const std::pair<REL::VariantID, std::uint32_t> rowItems[] = {
                { RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterStagger_[0], APMF_API::kCastSeat_Stagger },
                { RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterDisarm_[0], APMF_API::kCastSeat_Disarm },
                { RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterTargetEffect_[0], APMF_API::kCastSeat_TargetEffect },
                { RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterParalyze_[0], APMF_API::kCastSeat_Paralyze },
                { RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterStagger_[0], APMF_API::kCastSeat_Stagger },
                { RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterDisarm_[0], APMF_API::kCastSeat_Disarm },
                { RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterTargetEffect_[0], APMF_API::kCastSeat_TargetEffect },
                { RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterParalyze_[0], APMF_API::kCastSeat_Paralyze },
            };
            for (const auto& [id, bit] : rowItems) {
                REL::Relocation<std::uintptr_t> vt{ id };
                if (g_orig.contains(vt.address())) g_rowItemVts.emplace(vt.address(), bit);
            }
        }
        const std::size_t hostileN = g_rowItemVts.size();
        {   // ABI v50: the two Script item vtables, for the carrier admission and the carrier deny (both or neither).
            const REL::Relocation<std::uintptr_t> ms{ RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterScript_[0] };
            const REL::Relocation<std::uintptr_t> ss{ RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterScript_[0] };
            const bool both = g_orig.contains(ms.address()) && g_orig.contains(ss.address());
            if (both) {
                g_scriptItemVt[0].store(ms.address(), std::memory_order_relaxed);
                g_scriptItemVt[1].store(ss.address(), std::memory_order_relaxed);
            }
            g_carrierEquipOn.store(both, std::memory_order_release);
            if (!both)
                spdlog::error("[t2a carrier] the Script item vtables do not both carry the 0x0F seat: the carrier row "
                              "(ABI v50) cannot be armed.");
        }
        {   // Ward and Bound Item: all four item vtables and the GMST, or neither row.
            const std::pair<REL::VariantID, std::uint32_t> ownItems[] = {
                { RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterWard_[0], APMF_API::kCastSeat_Ward },
                { RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterWard_[0], APMF_API::kCastSeat_Ward },
                { RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterBoundItem_[0], APMF_API::kCastSeat_BoundItem },
                { RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterBoundItem_[0], APMF_API::kCastSeat_BoundItem },
            };
            if (auto* gsc = RE::GameSettingCollection::GetSingleton()) g_wardEquipLimit = gsc->GetSetting("fCombatMagicWardMagickaEquipLimit");
            bool all = g_wardEquipLimit != nullptr;
            for (const auto& [id, bit] : ownItems) all = all && g_orig.contains(REL::Relocation<std::uintptr_t>{ id }.address());
            if (all)
                for (const auto& [id, bit] : ownItems) g_rowItemVts.emplace(REL::Relocation<std::uintptr_t>{ id }.address(), bit);
            const bool on = all && GetPrivateProfileIntA("CastSeats", "EnableRowEquipAdmission", 1, "Data/SKSE/Plugins/APMF.ini") != 0;
            g_ownRowEquipOn.store(on, std::memory_order_release);
            if (!all)
                spdlog::error("[t2a row equip] Ward / Bound Item NOT armed: {}. The engine's own row condition decides there.",
                              g_wardEquipLimit ? "an item vtable does not carry the 0x0F seat" : "GMST fCombatMagicWardMagickaEquipLimit not found");
            else
                spdlog::info("[t2a row equip] Ward / Bound Item {}: a claim's driven form on its own hand passes the engine's own "
                             "opinion of the fight; fleeing, already applied, afford and the ward's magicka floor ({:.2f}) stay.",
                             on ? "armed" : "disabled by [CastSeats] EnableRowEquipAdmission=0", g_wardEquipLimit->GetFloat());
        }
        g_rowVerdictProbe.store(GetPrivateProfileIntA("Probe", "bRowVerdict", 0, "Data/SKSE/Plugins/APMF.ini") != 0,
                                std::memory_order_relaxed);
        spdlog::info("[t2a row verdict] probe {} ([Probe] bRowVerdict): the engine's 0x0F answer for a claim's driven form on "
                     "a row without an admission.", g_rowVerdictProbe.load(std::memory_order_relaxed) ? "ON" : "off");
        const bool rowOn = GetPrivateProfileIntA("CastSeats", "EnableRowEquipAdmission", 1, "Data/SKSE/Plugins/APMF.ini") != 0;
        g_rowEquipOn.store(rowOn && hostileN == 8, std::memory_order_release);
        if (!rowOn)
            spdlog::info("[t2a row equip] disabled by [CastSeats] EnableRowEquipAdmission=0 -- a claimed Stagger / Disarm / "
                         "TargetEffect / Paralyze spell is equipped only when the engine's own row condition allows it.");
        else if (hostileN != 8)
            spdlog::error("[t2a row equip] NOT armed: only {} of the 8 Stagger / Disarm / TargetEffect / Paralyze item "
                          "vtables (spell and staff) carry the 0x0F seat. The engine's own row condition decides.",
                          hostileN);
        else
            spdlog::info("[t2a row equip] armed on the 8 Stagger / Disarm / TargetEffect / Paralyze item vtables (spell and "
                         "staff): a live cast claim's driven form on its own hand is admitted when the engine's row "
                         "condition says NO, unless the actor is fleeing, the effect is already on the claim's target or "
                         "(a spell) he cannot afford it. Each item only while its row's caster seats are installed "
                         "(core/CastSeats.cpp runs later at kDataLoaded; the row bit is read at each call).");
        spdlog::info("[t2a] CheckShouldEquip allowance hooked on {} spell/staff inventory-item "
                     "vtable(s) -- ch.8 casting-select and ch.15 equipment (weapon-order) "
                     "claims now enforced here too; ch.8b is per-hand-scoped via "
                     "itemSlot.equipSlot (left-hand slot {}, right-hand slot {}). ch.8b SEAT 0x0F's "
                     "non-chaining YES bypass is armed on the Restore templates ONLY (INVARIANTS #20); "
                     "the SEAT 0 rebuild trigger and the 0x0F completeness fix (non-self Restore item "
                     "denied unless it is the live claim's driven form) run on every patched vtable, "
                     "and so does the deny-complete exemption for the claim's OWN driven form (it was "
                     "never Restore-scoped -- an offense claim's own spell is exempted identically). "
                     "Deny-complete (every OTHER spell/staff item competing for the CLAIM'S OWN hand "
                     "denied while a cast claim stands; the other hand is untouched -- 2026-09-06, "
                     "narrowed from actor-wide after it left a follower unable to equip anything for "
                     "the life of a claim): {} ([EquipGate] EnableEquipDenyComplete). Per-call trace "
                     "log: {} ([EquipGate] EnableEquipGateLog).",
                     n, static_cast<void*>(g_leftHandSlot.load(std::memory_order_relaxed)),
                     static_cast<void*>(g_rightHandSlot.load(std::memory_order_relaxed)),
                     g_denyCompleteEnabled.load(std::memory_order_relaxed) ? "ON (default)" : "OFF",
                     g_logEnabled.load(std::memory_order_relaxed) ? "ON" : "OFF (default)");
    }

    int StaffSeats() { return g_staffSeats; }

    bool RowEquipAdmissionArmed() { return g_rowEquipOn.load(std::memory_order_acquire); }

    bool ScriptItemsHooked() { return g_carrierEquipOn.load(std::memory_order_acquire); }

    bool DenyCompleteActive() {
        return g_hooked.load(std::memory_order_acquire) == kSpellStaffVtables &&
               g_denyCompleteEnabled.load(std::memory_order_relaxed) &&
               g_leftHandSlot.load(std::memory_order_acquire) != nullptr &&
               g_rightHandSlot.load(std::memory_order_acquire) != nullptr;
    }

    // ============================================================================
    // ch.8b ITEMLESS REBUILD ASK (card 1dfcuabcr7c, slice H1) and THE CLAIM'S PRODUCT (slice H2).
    // Docs/research/2026-12/boundbow-plan.md. Declared and explained in EquipGate.h.
    //
    // H1, WHY. The skill gate (core/CastClassify.cpp SkillVisitThunk) answers only inside the engine's add-item, which
    // only CombatInventory::Rebuild runs (AE 0x811030, from Update 0x80F380 when `dirty` +0x1C4 is set). The engine sets
    // `dirty` itself on a combat style change and in AddSpell; Harbinger's only other write is the magic / staff 0x0F
    // thunk above, which never runs for an actor with no magic or staff item. Field Deck 12-07 (carrier-1207d): a melee
    // follower's style claim made the engine rebuild 274 ms BEFORE the cast claim existed, and nothing asked again.
    // THREAD: the combat thread that runs CombatInventory::Update (called from the weapon 0x0F thunk at an evaluate
    // site only, core/HandBlock.cpp, the same rule as its ScanCarried walk). The claim is ONE RCU read per hand and one
    // per driven form; the inventory is the engine-supplied controller's own, cross-checked by `parentController`; the
    // only write is `dirty = true`, the same idempotent bool the magic thunk writes. The record map is under a leaf
    // mutex (no engine call, no log, no form lookup under it). The 2000 ms floor is a compile-time constant
    // (pure::kItemlessRebuildRetryMs); the per-record last-ask time lives in the record, under that mutex.
    // ============================================================================
    namespace {
        std::mutex                                           g_rebuildMx;   // LEAF lock
        std::unordered_map<std::uint64_t, pure::RebuildRec>  g_rebuild;     // (actor << 32 | driven form); g_rebuildMx
        constexpr std::size_t                                kRebuildRecMax = 512;   // full: cleared (a live claim re-creates)
        std::atomic<bool>                                    g_rebuildXcheckLogged{ false };

        constexpr std::uint64_t PairKey(std::uint32_t a_hi, std::uint32_t a_lo) {
            return (static_cast<std::uint64_t>(a_hi) << 32) | a_lo;
        }

        // The inventory walk of core/HandBlock.cpp ScanCarried (the seven arrays, layout static_asserted there and at the
        // top of this file). Counts the items the magic / staff 0x0F thunk would see, for the line.
        struct Walk {
            bool          found = false;
            std::uint32_t magic = 0;
        };
        Walk WalkFor(RE::CombatInventory* a_inv, RE::FormID a_form) {
            Walk w{};
            for (const auto& arr : a_inv->inventoryItems) {
                for (const auto& p : arr) {
                    const auto* it = p.get();
                    const auto* f  = it ? it->item : nullptr;
                    if (!f) continue;
                    if (f->GetFormID() == a_form) w.found = true;
                    if (f->Is(RE::FormType::Spell)) ++w.magic;
                    else if (const auto* wp = f->As<RE::TESObjectWEAP>(); wp && wp->IsStaff()) ++w.magic;
                }
            }
            return w;
        }

        // STILL no item: what is left. Game thread (form lookups, DescribeAdmission's engine call, HasSpell).
        void PostStillNone(RE::FormID a_actor, RE::FormID a_driven, RE::FormID a_spell, bool a_proxy, bool a_carrier,
                           std::uint32_t a_asks, std::uint64_t a_sinceMs, bool a_consumed, std::uint32_t a_magic) {
            apmf::mainthread::Post([=] {
                try {
                    auto*       actor = RE::TESForm::LookupByID<RE::Actor>(a_actor);
                    auto*       form  = RE::TESForm::LookupByID(a_driven);
                    auto*       mi    = form ? form->As<RE::MagicItem>() : nullptr;
                    auto*       sp    = form ? form->As<RE::SpellItem>() : nullptr;
                    std::string left;
                    if (actor && sp && !actor->HasSpell(sp))
                        left += " It is NOT in his spell list (the engine's rebuild walks his spells, so it never sees it).";
                    if (actor && mi) left += apmf::castclassify::DescribeAdmission(actor, mi);
                    if (left.empty())
                        left = actor && mi ? " No engine item test refuses it by form data (spell type, equip slot, minimum "
                                             "skill, magicka): the rebuild did not run add-item for it, or the skill gate's "
                                             "own line says why it refused."
                                           : " The actor or the form does not resolve now.";
                    spdlog::warn("[ch.8b rebuild] 0x{} '{}' STILL no item for driven 0x{} '{}' (claim spell 0x{}{}) after a "
                                 "rebuild under this claim ({} ms after the first ask, {} ask(s), {}; {} magic / staff "
                                 "item(s)).{}",
                                 apmf::log::Hex(a_actor), actor && actor->GetName() ? actor->GetName() : "?",
                                 apmf::log::Hex(a_driven), form && form->GetName() ? form->GetName() : "?",
                                 apmf::log::Hex(a_spell),
                                 a_carrier ? ", carrier copy" : a_proxy ? ", delivery-flip proxy" : "", a_sinceMs, a_asks,
                                 a_consumed ? "the engine consumed the ask" : "a whole retry floor elapsed", a_magic, left);
                } catch (...) {
                }
            });
        }

        // ---- H2: the spell -> product cache ----
        struct Products {
            static constexpr std::size_t kMax = 16;
            bool          bound[kMax]{};
            std::uint32_t assoc[kMax]{};   // FormIDs only: no form pointer or name is cached (review F1, an FF form
                                           // can be freed or its id reused across a load); ClaimProductName resolves
            std::size_t   n = 0;
            // Bound-bow plan 2.4 (the charge guard's shape facts, read in the same one lookup): the spell's equip slot
            // is ONE combat item for both hands (carrierlogic::ShapeOf, the engine's own AddItem rule, never a slot
            // id), and its casting type is concentration.
            bool          bothHands     = false;
            bool          concentration = false;
        };
        std::mutex                                  g_productMx;   // LEAF lock: no lookup, no engine call, no log
        std::unordered_map<std::uint32_t, Products> g_products;    // spell -> its effects' bound weapons; g_productMx;
                                                                   // emptied at kPreLoadGame / revert (ResetProducts)
        constexpr std::size_t                       kProductMax = 256;
        std::uint64_t                               g_productGen = 0;   // bumped by ResetProducts; g_productMx: a read
                                                                        // begun before a reset is not cached after it
        std::set<std::uint64_t>                     g_productLogged;   // (actor << 32 | item) the line named; g_productMx

        Products ReadProducts(std::uint32_t a_spell) {
            Products p{};
            auto* f  = RE::TESForm::LookupByID(a_spell);   // outside every APMF lock (F1b read lock)
            auto* mi = f ? f->As<RE::MagicItem>() : nullptr;
            if (!mi) return p;
            p.concentration = mi->GetCastingType() == RE::MagicSystem::CastingType::kConcentration;
            if (const auto* si = mi->As<RE::SpellItem>()) {
                if (const auto* slot = si->GetEquipSlot())
                    p.bothHands = apmf::carrierlogic::ShapeOf(slot->parentSlots.size(),
                                                              slot->flags.any(RE::BGSEquipSlot::Flag::kUseAllParents)) ==
                                  apmf::carrierlogic::SlotShape::kOneItemBothHands;
            }
            for (const auto* e : mi->effects) {
                if (p.n >= Products::kMax) break;
                const auto* m = e ? e->baseEffect : nullptr;
                if (!m) continue;
                p.bound[p.n] = m->HasArchetype(RE::EffectSetting::Archetype::kBoundWeapon);
                p.assoc[p.n] = m->data.associatedForm ? m->data.associatedForm->GetFormID() : 0;
                ++p.n;
            }
            return p;
        }
    }

    bool ItemlessRebuildOn() { return g_itemlessOn.load(std::memory_order_relaxed); }

    void AskRebuildForItemlessClaim(void* a_ccRaw) {
        if (!a_ccRaw || !g_itemlessOn.load(std::memory_order_relaxed)) return;
        try {
            auto&       cm = apmf::ControlMap::Get();
            if (cm.ControlledCount() == 0) return;
            auto*       cc       = static_cast<RE::CombatController*>(a_ccRaw);
            auto        actorPtr = cc->attackerHandle.get();
            auto*       actor    = actorPtr.get();
            if (!actor) return;
            const RE::FormID fid = actor->GetFormID();

            // The driven forms of the DRIVING claims on his hands (a deny-only floor has no target: it drives nothing,
            // the predicate of the magic thunk's write). Driven = proxy, else spell: the form the 0x0F seat, the skill
            // gate and add-item all see (a carrier copy is its proxy).
            RE::FormID driven[2]{};
            std::size_t nd = 0;
            for (const auto hand : { apmf::CastHand::kRight, apmf::CastHand::kLeft }) {
                apmf::CastSeatClaim c{};
                if (!cm.TryGetCastSeatClaimForHand(fid, hand, c) || !c.targetHandle) continue;
                const RE::FormID d = c.proxy ? c.proxy : c.spell;
                if (d == 0 || (nd == 1 && driven[0] == d)) continue;   // a dual-cast claim occupies both hands
                driven[nd++] = d;
            }
            if (nd == 0) return;

            auto* inv = cc->inventory;
            if (!inv) return;
            if (inv->parentController != cc) {
                if (!g_rebuildXcheckLogged.exchange(true))
                    spdlog::error("[ch.8b rebuild] 0x{} CombatInventory::parentController is not this controller (layout "
                                  "cross-check failed): NO itemless rebuild ask, for him and anyone else this happens to "
                                  "(logged once).",
                                  apmf::log::Hex(fid));
                return;
            }

            for (std::size_t i = 0; i < nd; ++i) {
                const RE::FormID d = driven[i];
                apmf::CastSeatClaim claim{};
                if (!cm.TryGetCastSeatClaimForForm(fid, d, claim)) continue;   // lapsed between the two reads
                const Walk          w        = WalkFor(inv, d);
                const bool          dirtyNow = inv->dirty;
                const std::uint64_t now      = apmf::clock::MonotonicMs();
                pure::RebuildStep   step{};
                std::uint32_t       asks     = 0;
                bool                consumed = false;
                {
                    std::scoped_lock lk(g_rebuildMx);
                    const auto key = PairKey(fid, d);
                    if (g_rebuild.size() >= kRebuildRecMax && !g_rebuild.contains(key)) g_rebuild.clear();
                    auto& r  = g_rebuild[key];
                    consumed = r.claim == claim.handle && r.asks != 0 && !dirtyNow;
                    step     = pure::Step(r, claim.handle, w.found, consumed, now);
                    asks     = r.asks;
                }
                if (step.ask) inv->dirty = true;   // the engine's own rebuild on its next Update
                const char* how = claim.carrier ? ", carrier copy" : claim.proxy ? ", delivery-flip proxy" : "";
                if (step.logFirstAsk)
                    spdlog::info("[ch.8b rebuild] 0x{} '{}' claim (spell 0x{}{}) drives 0x{} and his combat inventory has no "
                                 "item for it ({} magic / staff item(s)): asked the engine for a rebuild "
                                 "(CombatInventory::dirty; again at most every {} ms while none).",
                                 apmf::log::Hex(fid), actor->GetName() ? actor->GetName() : "?", apmf::log::Hex(claim.spell),
                                 how, apmf::log::Hex(d), w.magic, pure::kItemlessRebuildRetryMs);
                if (step.logItemExists)
                    spdlog::info("[ch.8b rebuild] 0x{} '{}' driven 0x{}: the combat inventory has an item for it {} ms "
                                 "after the first ask ({} ask(s)).",
                                 apmf::log::Hex(fid), actor->GetName() ? actor->GetName() : "?", apmf::log::Hex(d),
                                 step.sinceFirstMs, asks);
                if (step.logStillNone)
                    PostStillNone(fid, d, claim.spell, claim.proxy != 0, claim.carrier, asks, step.sinceFirstMs, consumed,
                                  w.magic);
            }
        } catch (...) {
        }
    }

    bool ItemlessRebuildRecord(std::uint32_t a_actor, std::uint32_t a_driven, bool& a_itemSeen, std::uint32_t& a_asks) {
        a_itemSeen = false;
        a_asks     = 0;
        std::scoped_lock lk(g_rebuildMx);
        const auto it = g_rebuild.find(PairKey(a_actor, a_driven));
        if (it == g_rebuild.end()) return false;
        a_itemSeen = it->second.itemSeen;
        a_asks     = it->second.asks;
        return true;
    }

    namespace {
        // The spell's cached facts (one LookupByID per spell per load, outside g_productMx). May throw (the lock).
        Products CachedProducts(std::uint32_t a_spell) {
            bool cached = false;
            Products p{};
            std::uint64_t gen = 0;
            {
                std::scoped_lock lk(g_productMx);
                if (const auto it = g_products.find(a_spell); it != g_products.end()) { p = it->second; cached = true; }
                gen = g_productGen;
            }
            if (!cached) {
                p = ReadProducts(a_spell);
                std::scoped_lock lk(g_productMx);
                if (gen == g_productGen) {   // no load / revert between the read and here
                    if (g_products.size() >= kProductMax) g_products.clear();   // bounded; per-load data
                    g_products.emplace(a_spell, p);
                }
            }
            return p;
        }
    }

    bool IsClaimProduct(std::uint32_t a_spell, std::uint32_t a_item) {
        if (a_spell == 0 || a_item == 0 || a_spell == a_item) return false;
        try {
            const Products p = CachedProducts(a_spell);
            return pure::ProductOf(p.bound, p.assoc, p.n, a_item);
        } catch (...) {
            return false;
        }
    }

    SpellShape SpellShapeOf(std::uint32_t a_spell) {
        SpellShape s{};
        if (a_spell == 0) return s;
        try {
            const Products p = CachedProducts(a_spell);
            for (std::size_t i = 0; i < p.n && !s.weaponProduct; ++i) s.weaponProduct = p.bound[i] && p.assoc[i] != 0;
            s.bothHands     = p.bothHands;
            s.concentration = p.concentration;
            s.known         = true;
        } catch (...) {
        }
        return s;
    }

    // ---- bound-bow plan 1.3: the product admission and its grants (core/ProductGrant.h) ----
    namespace {
        static_assert(apmf::productgrant::kNoSource == apmf::sources::kNoSource);
        static_assert(std::is_same_v<apmf::productgrant::SourceId, apmf::sources::SourceId>);
        static_assert(std::is_same_v<apmf::productgrant::Handle, APMF_API::Handle>);
        static_assert(apmf::productgrant::kHandR == APMF_API::kEquipCat_Right && apmf::productgrant::kHandL == APMF_API::kEquipCat_Left);
        std::atomic<std::uint64_t>   g_holdRefused{ 0 };
        std::mutex                   g_grantMx;   // LEAF lock: no lookup, no engine call, no log under it
        apmf::productgrant::Table    g_grants;    // g_grantMx; emptied by ResetProducts
        std::atomic<std::size_t>     g_grantCount{ 0 };   // g_grants.Size(), stored under g_grantMx after every change;
                                                          // read relaxed as NoteProductEquip's gate
        std::set<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>> g_productSiteLogged;   // g_grantMx

        // Bounded copy-out: an actor carries at most a couple of live cast claims (one per hand, or one dual claim).
        constexpr std::size_t kLiveClaimsMax = 8;
    }

    ProductWhy ProductAdmission(std::uint32_t a_actor, std::uint32_t a_item, std::uint32_t a_refusingClaim, bool a_blacked,
                                bool a_allowGrant, bool a_heldNow) {
        ProductWhy w{};
        if (a_actor == 0 || a_item == 0) return w;
        try {
            // Live case. The RCU copy-out returns before any product read (IsClaimProduct may look a spell up).
            apmf::CastSeatClaim claims[kLiveClaimsMax];
            const std::size_t   n = apmf::ControlMap::Get().LiveCastClaims(a_actor, claims, kLiveClaimsMax);
            for (std::size_t i = 0; i < n && !w.product; ++i) {
                if (!IsClaimProduct(claims[i].spell, a_item)) continue;
                w.product    = true;
                w.live       = true;
                w.castHandle = claims[i].handle;
                w.spell      = claims[i].spell;
            }
            if (w.product) {
                w.client = apmf::sources::ClientForHandle(w.castHandle);
            } else if (a_allowGrant) {
                apmf::productgrant::Grant g{};
                bool                      found = false;
                {
                    std::scoped_lock lk(g_grantMx);
                    found = g_grants.Honour(a_actor, a_item, a_heldNow, g);
                }
                if (!found) return w;
                w.product    = true;
                w.castHandle = g.castHandle;
                w.client     = g.client;
                w.spell      = g.spell;
            } else {
                return w;
            }
            const auto refusing = a_refusingClaim != APMF_API::kInvalidHandle ? apmf::sources::ClientForHandle(a_refusingClaim)
                                                                              : apmf::sources::kNoSource;
            const auto v = apmf::productgrant::Decide(true, w.client, refusing, a_blacked);
            w.admit       = v == apmf::productgrant::Verdict::kAdmit;
            w.blackedSame = v == apmf::productgrant::Verdict::kBlacked;
        } catch (...) {
            return ProductWhy{};
        }
        return w;
    }

    void RecordProductGrant(std::uint32_t a_actor, std::uint32_t a_item, const ProductWhy& a_live) {
        if (!a_live.live || a_actor == 0 || a_item == 0) return;
        try {
            std::scoped_lock lk(g_grantMx);
            g_grants.Record(a_actor, a_item, apmf::productgrant::Grant{ a_live.client, a_live.spell, a_live.castHandle, apmf::clock::MonotonicMs() });
            g_grantCount.store(g_grants.Size(), std::memory_order_relaxed);
        } catch (...) {
        }
    }

    void NoteProductEquip(RE::Actor* a_actor, const RE::TESBoundObject* a_item) {
        if (g_grantCount.load(std::memory_order_relaxed) == 0 || !a_actor || !a_item) return;
        try {
            // The plain actor-local read the 0x0F seats make (core/HandBlock.cpp), before the leaf lock.
            const bool heldNow = a_actor->GetEquippedObject(/*left*/ false) == a_item ||
                                 a_actor->GetEquippedObject(/*left*/ true) == a_item;
            std::scoped_lock lk(g_grantMx);
            g_grants.NoteEquip(a_actor->GetFormID(), a_item->GetFormID(), heldNow);
            g_grantCount.store(g_grants.Size(), std::memory_order_relaxed);
        } catch (...) {
        }
    }

    void ForgetProductGrant(std::uint32_t a_actor, std::uint32_t a_item) {
        if (a_actor == 0 || a_item == 0) return;
        try {
            std::scoped_lock lk(g_grantMx);
            g_grants.Forget(a_actor, a_item);
            g_grantCount.store(g_grants.Size(), std::memory_order_relaxed);
        } catch (...) {
        }
    }

    namespace {
        std::size_t HeldProducts(RE::Actor* a_actor, apmf::productgrant::Held (&a_out)[2]) {
            if (g_grantCount.load(std::memory_order_relaxed) == 0 || !a_actor || !apmf::handblock::Enabled()) return 0;
            // The plain actor-local reads NoteProductEquip makes, before the leaf lock.
            const auto* r = a_actor->GetEquippedObject(/*left*/ false);
            const auto* l = a_actor->GetEquippedObject(/*left*/ true);
            const auto both = [](const RE::TESForm* a_f) { return a_f && apmf::equipsink::TwoHanded(a_f->As<RE::TESObjectWEAP>()); };
            const bool rBoth = both(r), lBoth = both(l);
            std::scoped_lock lk(g_grantMx);
            return g_grants.HeldNow(a_actor->GetFormID(), r ? r->GetFormID() : 0, rBoth, l ? l->GetFormID() : 0, lBoth, a_out);
        }
    }

    bool AnyProductGrant() { return g_grantCount.load(std::memory_order_relaxed) != 0; }

    bool HoldsProduct(RE::Actor* a_actor) {
        try {
            apmf::productgrant::Held held[2]{};
            return HeldProducts(a_actor, held) != 0;
        } catch (...) {
            return false;
        }
    }

    HoldAnswer ProductHold(RE::Actor* a_actor, std::uint32_t a_item, std::uint32_t a_competes, apmf::sources::Facet a_facet,
                           apmf::sources::SourceId a_src, bool a_playerMenu) {
        namespace src = apmf::sources;
        using apmf::productgrant::HoldAsk;
        HoldAnswer out{};
        try {
            apmf::productgrant::Held held[2]{};
            const std::size_t        n = HeldProducts(a_actor, held);
            for (std::size_t i = 0; i < n && !out.refuse; ++i) {   // a different product in each hand: the first that refuses
                const auto ask = apmf::productgrant::AskHold(held[i], a_item, a_competes, a_src, a_playerMenu);
                if (ask == HoldAsk::kNone) continue;
                HoldAnswer a{};
                a.ask  = ask;
                a.held = held[i];
                if (ask == HoldAsk::kRank) {
                    // The grant carries the client: the claim itself may have ended (the bow outlives it).
                    const src::SourceId client = held[i].grant.client;
                    a.v.client    = client;
                    a.v.claimPrio = client != src::kNoSource ? src::Priority(client, a_facet) : src::ClaimPriority(APMF_API::kInvalidHandle, a_facet);
                    a.v.unknown   = a_src == src::kNoSource;
                    a.v.src       = a.v.unknown ? src::kUnattributedSource : a_src;
                    a.v.srcPrio   = src::Priority(a.v.src, a_facet);
                    a.v.enforce   = a.v.claimPrio > a.v.srcPrio && (!a.v.unknown || src::OverrideUnknown(a_facet));
                    a.refuse      = a.v.enforce;
                }
                if (a.refuse || out.ask == HoldAsk::kNone) out = a;
            }
        } catch (...) {
            return HoldAnswer{};
        }
        return out;
    }

    bool ProductGrantOf(std::uint32_t a_actor, std::uint32_t a_item, apmf::productgrant::Grant& a_out) {
        if (g_grantCount.load(std::memory_order_relaxed) == 0 || a_actor == 0 || a_item == 0) return false;
        try {
            std::scoped_lock lk(g_grantMx);
            return g_grants.Honour(a_actor, a_item, /*heldNow*/ true, a_out);
        } catch (...) {
            return false;
        }
    }

    std::string HeldText(const apmf::productgrant::Held& a_held) {
        char        buf[48];
        const auto* f   = RE::TESForm::LookupByID(a_held.item);
        const auto  now = apmf::clock::MonotonicMs();
        return fmt::format("hand {} holds 0x{} '{}' (cast claim h={}, spell 0x{}, client {}, conjured {} ms ago)",
                           apmf::equipsink::CategoryNames(a_held.hands, buf, sizeof(buf)), apmf::log::Hex(a_held.item),
                           f && f->GetName() ? f->GetName() : "?", a_held.grant.castHandle, apmf::log::Hex(a_held.grant.spell),
                           apmf::facetattr::NameOr(a_held.grant.client, "none"), now - (std::min)(now, a_held.grant.atMs));
    }

    void          NoteHoldRefused() { g_holdRefused.fetch_add(1, std::memory_order_relaxed); }
    std::uint64_t HoldRefusals() { return g_holdRefused.load(std::memory_order_relaxed); }

    bool ProductSiteFirst(std::uint32_t a_actor, std::uint32_t a_item, std::uint32_t a_site) {
        try {
            std::scoped_lock lk(g_grantMx);
            if (g_productSiteLogged.size() >= 4096) g_productSiteLogged.clear();   // bounded; a re-log beats growth
            return g_productSiteLogged.emplace(a_actor, a_item, a_site).second;
        } catch (...) {
            return false;
        }
    }

    const char* ClaimProductName(std::uint32_t a_spell, std::uint32_t a_item) {
        bool product = false;
        {
            std::scoped_lock lk(g_productMx);
            const auto it = g_products.find(a_spell);
            if (it == g_products.end()) return nullptr;
            for (std::size_t i = 0; i < it->second.n && !product; ++i)
                product = it->second.bound[i] && it->second.assoc[i] == a_item;
        }
        if (!product) return nullptr;
        try {
            // Resolved on use, outside g_productMx (the F1b read lock, as ReadProducts): the cache holds no pointer.
            const auto* f = RE::TESForm::LookupByID(a_item);
            return f ? f->GetName() : nullptr;
        } catch (...) {
            return nullptr;
        }
    }

    void ResetProducts(const char* a_why) {
        std::size_t n = 0;
        {
            std::scoped_lock lk(g_productMx);
            n = g_products.size();
            g_products.clear();
            ++g_productGen;
            g_productLogged.clear();
        }
        std::size_t grants = 0;
        {
            std::scoped_lock lk(g_grantMx);
            grants = g_grants.Size();
            g_grants.Clear();
            g_grantCount.store(0, std::memory_order_relaxed);
            g_productSiteLogged.clear();
        }
        if (n || grants)
            spdlog::info("[ch.8b product] {} cached spell(s) and {} product grant(s) dropped ({}).", n, grants, a_why);
    }

    bool ClaimProductFirstSighting(std::uint32_t a_actor, std::uint32_t a_item) {
        std::scoped_lock lk(g_productMx);
        if (g_productLogged.size() >= 4096) g_productLogged.clear();   // bounded; a re-log beats growth
        return g_productLogged.insert(PairKey(a_actor, a_item)).second;
    }
}
