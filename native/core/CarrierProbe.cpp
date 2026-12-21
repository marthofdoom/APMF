#include "PCH.h"
#include "core/CarrierProbe.h"

#include "core/Allowance.h"
#include "core/CarrierProbeLogic.h"
#include "core/CastSeats.h"   // EffectAlreadyOn: the engine's "already applied" test (0x81E400) from form data
#include "core/CastClassify.h"   // H-C1: CapacityRefuses (the capacity line's real cost, the one reader)
#include "core/CarrierLogic.h"   // H-C1: Capacity (the verdict names)
#include "core/ControlMap.h"     // H-C1: the claim's carrier field (the capacity line's factor)
#include "core/Clock.h"
#include "core/Log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

// Win32 INI read for the probe's one switch. Declared by hand, like core/CasterTypeCensus.cpp: PCH does not pull in
// <Windows.h>.
extern "C" __declspec(dllimport) unsigned long __stdcall GetPrivateProfileIntA(
    const char* a_appName, const char* a_keyName, long a_default, const char* a_fileName);

// [Probe] bCarrierProbe (see core/CarrierProbe.h). PASSIVE: every engine answer is returned unchanged, nothing is
// written to the engine, and the only seat this file installs (the Script caster's NotifyStopCast, slot 0x0C) chains
// the original first and only records what it wrote. Locks here are leaf locks: never held across a log or an engine
// call.

namespace apmf::carrierprobe {
    namespace {
        using namespace apmf::carrierlogic;

        std::atomic<bool> g_installed{ false };
        std::atomic<bool> g_on{ false };
        std::atomic<bool> g_timerSeat{ false };

        // ---- layout the Script timer read relies on (the engine's own 0x0C body, see Install) ----
        static_assert(offsetof(RE::CombatMagicCaster, inventoryItem) == 0x10);
        static_assert(offsetof(RE::CombatMagicCaster, magicItem) == 0x18);
        static_assert(offsetof(RE::CombatInventoryItemMagic, tacticalDuration) == 0x38);
        static_assert(offsetof(RE::CombatInventoryItemMagic, currentAV) == 0x40);
        static_assert(offsetof(RE::CombatInventoryItemMagic, effect) == 0x48);
        static_assert(offsetof(RE::Effect, baseEffect) == 0x10);
        static_assert(offsetof(RE::EffectSetting, data) + offsetof(RE::EffectSetting::EffectSettingData, aiDelayTimer) == 0x150);
        // ActorMagicCaster::flags bit 0 = dual casting (GetIsDualCasting, slot 0x16: 1.6.1170 0x5B41C0, 1.5.97
        // 0x545030, 1.7.104 0x5C2D00 all read [rcx+0xF8] & 1).
        static_assert(offsetof(RE::ActorMagicCaster, flags) == 0xF8);
        static_assert(offsetof(RE::BGSEquipSlot, parentSlots) == 0x20 && offsetof(RE::BGSEquipSlot, flags) == 0x38);
        // selectedSpells follow magicCasters[4] directly (1.6.1170 0x6C3E70 reads the casters at actor+0x1A8 and the
        // selected spells at +0x1C8 / +0x1D0; CommonLib's runtime-data block places them per runtime).
        static_assert(offsetof(RE::Actor::ACTOR_RUNTIME_DATA, selectedSpells) ==
                      offsetof(RE::Actor::ACTOR_RUNTIME_DATA, magicCasters) + 4 * sizeof(void*));

        // ---- line budgets, one per probe (F5): a busy probe drops its own lines, never another's. The one table of the
        // per-second limits; drops are counted per probe and printed on that probe's next line. ----
        enum class Lane : std::uint8_t { kP1Item, kP1Gate, kP2, kP3, kCount };
        constexpr std::array<std::uint32_t, static_cast<std::size_t>(Lane::kCount)> kLinesPerSecond{
            8,    // P1 item lines and the Script timer writes
            8,    // P1 Script 0x0F breakdowns (they re-print on a reason flip)
            10,   // P2 start windows and the discovery lines
            6,    // P3 both-hands items and the dual road
        };
        constexpr std::array<const char*, static_cast<std::size_t>(Lane::kCount)> kLaneName{ "P1 item", "P1 Script 0x0F", "P2",
                                                                                               "P3" };
        struct LaneBudget {
            std::atomic<std::uint64_t> sec{ 0 };
            std::atomic<std::uint32_t> used{ 0 };
            std::atomic<std::uint32_t> dropped{ 0 };
        };
        std::array<LaneBudget, static_cast<std::size_t>(Lane::kCount)> g_budget;
        // True when a line of this lane may print; a_dropped is the lane's count dropped since its last printed line.
        bool Budget(Lane a_lane, std::uint32_t& a_dropped) {
            auto&      b   = g_budget[static_cast<std::size_t>(a_lane)];
            const auto sec = apmf::clock::MonotonicMs() / 1000;
            auto       cur = b.sec.load(std::memory_order_relaxed);
            if (cur != sec && b.sec.compare_exchange_strong(cur, sec)) b.used.store(0, std::memory_order_relaxed);
            if (b.used.fetch_add(1, std::memory_order_relaxed) >= kLinesPerSecond[static_cast<std::size_t>(a_lane)]) {
                b.dropped.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
            a_dropped = b.dropped.exchange(0, std::memory_order_relaxed);
            return true;
        }
        std::string DroppedNote(Lane a_lane, std::uint32_t a_n) {
            return a_n ? fmt::format(" ({} earlier [carrier {}] line(s) dropped by its {}/s budget)", a_n,
                                     kLaneName[static_cast<std::size_t>(a_lane)], kLinesPerSecond[static_cast<std::size_t>(a_lane)])
                       : std::string{};
        }

        std::mutex g_mx;   // leaf lock over every table below

        // ---- names ----
        const char* SpellTypeName(RE::MagicSystem::SpellType a_t) {
            switch (a_t) {
            case RE::MagicSystem::SpellType::kSpell:            return "Spell";
            case RE::MagicSystem::SpellType::kDisease:          return "Disease";
            case RE::MagicSystem::SpellType::kPower:            return "Power";
            case RE::MagicSystem::SpellType::kLesserPower:      return "LesserPower";
            case RE::MagicSystem::SpellType::kAbility:          return "Ability";
            case RE::MagicSystem::SpellType::kPoison:           return "Poison";
            case RE::MagicSystem::SpellType::kEnchantment:      return "Enchantment";
            case RE::MagicSystem::SpellType::kPotion:           return "Potion";
            case RE::MagicSystem::SpellType::kVoicePower:       return "VoicePower";
            case RE::MagicSystem::SpellType::kStaffEnchantment: return "StaffEnchantment";
            case RE::MagicSystem::SpellType::kScroll:           return "Scroll";
            default:                                            return "other";
            }
        }
        const char* DeliveryName(RE::MagicSystem::Delivery a_d) {
            switch (a_d) {
            case RE::MagicSystem::Delivery::kSelf:           return "Self";
            case RE::MagicSystem::Delivery::kTouch:          return "Touch";
            case RE::MagicSystem::Delivery::kAimed:          return "Aimed";
            case RE::MagicSystem::Delivery::kTargetActor:    return "TargetActor";
            case RE::MagicSystem::Delivery::kTargetLocation: return "TargetLocation";
            default:                                         return "?";
            }
        }
        const char* CastingName(RE::MagicSystem::CastingType a_c) {
            switch (a_c) {
            case RE::MagicSystem::CastingType::kConstantEffect: return "ConstantEffect";
            case RE::MagicSystem::CastingType::kFireAndForget:  return "FireAndForget";
            case RE::MagicSystem::CastingType::kConcentration:  return "Concentration";
            case RE::MagicSystem::CastingType::kScroll:         return "Scroll";
            default:                                            return "?";
            }
        }
        // The four vanilla hand slots (Skyrim.esm, index 0 in every load order) by id, else the id.
        std::string SlotName(const RE::BGSEquipSlot* a_s) {
            if (!a_s) return "none";
            switch (a_s->GetFormID()) {
            case 0x00013F42: return "RightHand";
            case 0x00013F43: return "LeftHand";
            case 0x00013F44: return "EitherHand";
            case 0x00013F45: return "BothHands";
            case 0x00025BEE: return "Voice";
            default:         return "0x" + apmf::log::Hex(a_s->GetFormID());
            }
        }
        std::string SlotDesc(const RE::BGSEquipSlot* a_s) {
            if (!a_s) return "none";
            const auto parents = a_s->parentSlots.size();
            const bool all     = a_s->flags.any(RE::BGSEquipSlot::Flag::kUseAllParents);
            const auto shape   = ShapeOf(parents, all);
            return fmt::format("{} ({} parent(s){}; {})", SlotName(a_s), parents, all ? ", all-parents" : "",
                               shape == SlotShape::kOneItemBothHands ? "ONE combat item for both hands"
                               : shape == SlotShape::kSplitPerHand   ? "split into one combat item per hand"
                                                                     : "one hand");
        }
        // The engine's casting source for an item's equip slot (1.6.1170 0x14E150, 1.5.97 0x103C90, 1.7.104 0x1536E0): the
        // default objects LeftHand / RightHand / Voice -> 0 / 1 / 2, else the first parent's source, else 3. The one reader
        // of it here: the afford resource (F2) and the dual-chance source (F3) both call it. -1 = unresolved (no slot, the
        // default objects did not resolve, or a parent chain deeper than any vanilla slot).
        std::atomic<RE::BGSEquipSlot*> g_slotLeft{ nullptr }, g_slotRight{ nullptr }, g_slotVoice{ nullptr };
        int EngineCastingSource(const RE::BGSEquipSlot* a_s) {
            const auto* l = g_slotLeft.load(std::memory_order_acquire);
            const auto* r = g_slotRight.load(std::memory_order_acquire);
            const auto* v = g_slotVoice.load(std::memory_order_acquire);
            if (!l || !r || !v) return -1;
            for (int depth = 0; a_s && depth < 8; ++depth) {
                if (a_s == l) return 0;
                if (a_s == r) return 1;
                if (a_s == v) return 2;
                if (a_s->parentSlots.empty()) return 3;
                a_s = a_s->parentSlots[0];
            }
            return -1;
        }

        RE::BGSEquipSlot* SpellSlot(RE::MagicItem* a_mi) {
            auto* sp = a_mi ? a_mi->As<RE::SpellItem>() : nullptr;
            return sp ? static_cast<RE::BGSEquipType*>(sp)->equipSlot : nullptr;   // the member, not the vfunc
        }
        bool HasWardEffect(RE::MagicItem* a_mi) {
            if (!a_mi) return false;
            for (auto* e : a_mi->effects)
                if (e && e->baseEffect && e->baseEffect->data.primaryAV == RE::ActorValue::kWardPower) return true;
            return false;
        }
        std::string FormDesc(RE::MagicItem* a_mi) {
            if (!a_mi) return "0x00000000";
            const char* n = a_mi->GetName();
            return fmt::format("0x{} '{}'", apmf::log::Hex(a_mi->GetFormID()), n ? n : "");
        }
        std::string SpellFacts(RE::MagicItem* a_mi) {
            if (!a_mi) return "no spell";
            return fmt::format("type={} delivery={} casting={} slot={} ward-effect={}", SpellTypeName(a_mi->GetSpellType()),
                               DeliveryName(a_mi->GetDelivery()), CastingName(a_mi->GetCastingType()), SlotDesc(SpellSlot(a_mi)),
                               HasWardEffect(a_mi) ? "yes" : "no");
        }

        // ---- P1: the Script delay timer, Harbinger's record of the Script caster's own writes ----
        // The engine keeps the timer in the CombatController's blackboard (controller+0x18), stamped with its AI clock, so the
        // record is keyed by the controller and kept in AI-clock seconds (F1). A new controller (combat ended and began
        // again) has no stamp, exactly as its fresh blackboard has none.
        std::atomic<std::uintptr_t> g_aiClock{ 0 };   // the engine's AI clock (a float), from the 0x0C body; 0 = refused
        float AiClockNow() { return *reinterpret_cast<const volatile float*>(g_aiClock.load(std::memory_order_relaxed)); }

        struct Stop {
            float         stamp  = 0.0f;   // AI clock seconds, as the engine stored it
            float         delay  = 0.0f;
            RE::FormID    actor  = 0;      // the controller's attacker at the write
            RE::FormID    spell  = 0;
            RE::FormID    mgef   = 0;
            std::uint32_t writes = 0;
            std::uint64_t logMs  = 0;      // wall ms, the line's own rate limit only
        };
        std::unordered_map<std::uintptr_t, Stop> g_stops;   // per CombatController: the ONE Script timer on its blackboard

        // The record for this controller and actor, or none. A record whose actor differs (the controller's memory was
        // reused) or whose stamp is ahead of the clock (the AI clock went back: a load) is not this blackboard's: none.
        bool StopFor(std::uintptr_t a_cc, RE::FormID a_actor, float a_now, Stop& a_out) {
            const auto it = g_stops.find(a_cc);
            if (it == g_stops.end() || it->second.actor != a_actor || a_now < it->second.stamp) return false;
            a_out = it->second;
            return true;
        }

        using NotifyStop_t = void (*)(RE::CombatMagicCaster*, RE::CombatController*);
        std::unordered_map<std::uintptr_t, std::uintptr_t> g_stopOrig;   // filled at Install, read-only after
        constexpr std::size_t kNotifyStopCast = 0x0C;

        void NotifyStopCastThunk(RE::CombatMagicCaster* a_this, RE::CombatController* a_cc) {
            const auto vt = *reinterpret_cast<std::uintptr_t*>(a_this);
            const auto it = g_stopOrig.find(vt);
            // A miss is structurally unreachable (only the slot Install wrote leads here); if it happens the vtable was
            // not patched by this file, so its slot holds a real callable: call THAT, never skip the engine's write.
            const auto orig = it != g_stopOrig.end() ? reinterpret_cast<NotifyStop_t>(it->second)
                                                     : *reinterpret_cast<NotifyStop_t*>(vt + kNotifyStopCast * sizeof(void*));
            // The clock the engine is about to stamp with (a read only: the engine's own first instruction reads the same
            // float on this thread; the frame loop advances it between frames).
            const bool  clockOk = g_aiClock.load(std::memory_order_relaxed) != 0;
            const float stamp   = clockOk ? AiClockNow() : 0.0f;
            orig(a_this, a_cc);   // THE ENGINE'S WRITE, first and unchanged
            if (!g_on.load(std::memory_order_relaxed) || !clockOk || !a_this || !a_cc) return;

            // What the engine just wrote: {its AI clock now, inventoryItem->effect->baseEffect->data.aiDelayTimer}
            // (1.6.1170 0x823080, 1.5.97 0x786C30, 1.7.104 0x838570: [this+0x10] -> +0x48 -> +0x10 -> +0x150).
            float      delay = -1.0f;
            RE::FormID mgef  = 0;
            if (auto* item = a_this->inventoryItem.get(); item && item->effect && item->effect->baseEffect) {
                delay = item->effect->baseEffect->data.aiDelayTimer;
                mgef  = item->effect->baseEffect->GetFormID();
            }
            const RE::FormID spell = a_this->magicItem ? a_this->magicItem->GetFormID() : 0;
            auto             att   = a_cc->attackerHandle.get();
            const RE::FormID fid   = att ? att->GetFormID() : 0;
            if (fid == 0) return;
            const auto    ccKey = reinterpret_cast<std::uintptr_t>(a_cc);
            const auto    nowMs = apmf::clock::MonotonicMs();
            Stop          before{};
            bool          had = false, log = false;
            std::uint32_t writes = 0;
            {
                std::scoped_lock lk(g_mx);
                if (g_stops.size() > 512 && !g_stops.contains(ccKey)) g_stops.clear();
                had      = StopFor(ccKey, fid, stamp, before);
                auto& s  = g_stops[ccKey];
                if (!had) s = Stop{};
                s.stamp  = stamp;
                s.delay  = delay;
                s.actor  = fid;
                s.spell  = spell;
                s.mgef   = mgef;
                writes   = ++s.writes;
                if (s.logMs == 0 || nowMs - s.logMs >= 1000 || before.spell != spell) {
                    s.logMs = nowMs;
                    log     = true;
                }
            }
            std::uint32_t dropped = 0;
            if (!log || !Budget(Lane::kP1Item, dropped)) return;
            // H-C1 amendment 3: a NONZERO written delay is hole H1 of the carrier plan (it delays his NATIVE Script spells
            // by the kept effect's aiDelayTimer), so it is a WARN with its own prefix, never lost in a census.
            const auto msg = fmt::format(
                "[carrier P1] Script timer{}: 0x{} spell 0x{} controller {} -- the Script caster's NotifyStopCast (0x0C) "
                "set the ONE Script delay timer on this controller's blackboard to {:.2f} s (effect 0x{}'s aiDelayTimer; "
                "AI clock {:.2f} s; write {} on this controller). Before it: {}. Every Script item of his waits this "
                "long (in AI-clock time: menus and pause stop it) at its 0x0F.{}",
                delay > 0.0f ? " NONZERO (hole H1)" : "", apmf::log::Hex(fid), apmf::log::Hex(spell), static_cast<void*>(a_cc),
                delay, apmf::log::Hex(mgef), stamp, writes,
                !had ? std::string("never set on this controller")
                     : fmt::format("set {:.2f} s ago (AI clock) by spell 0x{} ({:.2f} s), {:.2f} s left", stamp - before.stamp,
                                   apmf::log::Hex(before.spell), before.delay,
                                   (std::max)(0.0f, TimerLeftSec(before.stamp, before.delay, stamp))),
                DroppedNote(Lane::kP1Item, dropped));
            if (delay > 0.0f) spdlog::warn("{}", msg);
            else spdlog::info("{}", msg);
        }

        // ---- P1: Script item vtables (the gate breakdown) ----
        std::atomic<std::uintptr_t> g_scriptMagicVt{ 0 }, g_scriptStaffVt{ 0 };

        struct Gate {
            std::uint64_t                ms   = 0;
            std::uint8_t                 last = 0xFF;
            std::uint32_t                yes = 0, no = 0;
            std::array<std::uint32_t, 8> by{};
        };
        std::map<std::tuple<RE::FormID, RE::FormID, char>, Gate> g_gate;
        std::unordered_map<std::uint64_t, std::uint64_t>         g_itemSeen;   // (actor, form, vt, hand) -> last line ms
        struct Hands {
            std::uint8_t  mask  = 0;   // 1 L, 2 R, 4 '?' (the item's own slot is neither hand)
            std::uint64_t logMs = 0;
        };
        std::map<std::pair<RE::FormID, RE::FormID>, Hands> g_hands;

        std::uint64_t ItemKey(RE::FormID a_actor, RE::FormID a_form, std::uintptr_t a_vt, char a_hand) {
            std::uint64_t h = 1469598103934665603ull;
            for (std::uint64_t v : { static_cast<std::uint64_t>(a_actor), static_cast<std::uint64_t>(a_form),
                                     static_cast<std::uint64_t>(a_vt), static_cast<std::uint64_t>(a_hand) }) {
                h ^= v;
                h *= 1099511628211ull;
            }
            return h;
        }

        // ---- P2 / P3 records ----
        struct CasterRec {
            const char*   type = nullptr;   // a string literal (the census' type name)
            RE::FormID    item = 0;
            std::uint64_t ms   = 0;
            bool          fired = false;
            std::int8_t   source = -1;      // the engine's casting source for the caster's item (F3), -1 unresolved
        };
        std::unordered_map<RE::FormID, std::array<CasterRec, 6>> g_casters;
        std::unordered_map<RE::FormID, std::uint32_t>            g_casterNext;

        struct TagRec {
            char          s[36]{};
            std::uint32_t at = 0;   // ms after the window opened
        };
        struct Window {
            RE::FormID                actor  = 0;
            int                       hand   = 0;
            std::uint64_t             openMs = 0;
            std::array<TagRec, 10>    tags{};
            std::uint8_t              n      = 0;
            bool                      closed = false;
        };
        std::vector<Window>       g_windows;   // open and complete windows, drained by Poll
        std::atomic<bool>         g_pending{ false };
        constexpr std::size_t     kMaxWindows  = 32;
        constexpr std::uint64_t   kWindowMaxMs = 4000;

        // Facts the game thread captured while a window was open (spell, both casters, the dual bit).
        struct Captured {
            RE::FormID    spell = 0;
            bool          read  = false;
            std::string   hands;
            bool          dual  = false;
        };
        std::map<std::pair<RE::FormID, int>, Captured> g_captured;   // (actor, hand), game thread only

        struct LeafHit {
            RE::FormID     actor = 0;
            std::uintptr_t vt    = 0;
            std::uint64_t  ms    = 0;
        };
        std::vector<LeafHit>                          g_leafHits;   // P3 dual road entries, drained by Poll
        std::unordered_map<RE::FormID, std::uint64_t> g_leafLogMs;  // game thread only
        // P3 dual road OUTCOME: one record per printed `dual road` line, kept whether or not castobserve still watches the actor (the 11-30 case: a
        // claim released 45 ms before the line, so the window and its dual bit were lost). Game thread only (DrainLeaves adds, DrainOutcomes reads),
        // sampled every frame until kOutcomeDelayMs, then one `dual road outcome` line.
        struct Outcome {
            RE::FormID    actor = 0;
            std::uint64_t ms    = 0;
            bool          sawDualL = false;   // the LEFT caster's kDualCasting bit seen set in any frame since the line
        };
        std::vector<Outcome>      g_outcomes;
        constexpr std::uint64_t   kOutcomeDelayMs = 400;
        constexpr std::size_t     kMaxOutcomes    = 32;
        std::atomic<std::uintptr_t> g_leafPrepareDual{ 0 }, g_leafImmediateDual{ 0 }, g_leafConcDual{ 0 },
            g_leafImmediate{ 0 }, g_leafConc{ 0 };

        std::unordered_map<std::string, std::uint32_t> g_startKeys;   // game thread only

        // F4 discovery: a dual / ritual-named tag that opens no window, once per distinct name (16 names a session).
        struct Discovered {
            RE::FormID actor = 0;
            std::string tag;
        };
        std::vector<std::string> g_discoveredNames;   // under g_mx
        std::vector<Discovered>  g_discoverQueue;     // under g_mx, drained by Poll
        constexpr std::size_t    kMaxDiscovered = 16;

        void DrainDiscovered() {
            std::vector<Discovered> q;
            {
                std::scoped_lock lk(g_mx);
                q.swap(g_discoverQueue);
            }
            for (const auto& d : q) {
                std::uint32_t dropped = 0;
                if (!Budget(Lane::kP2, dropped)) continue;
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(d.actor);
                spdlog::info("[carrier P2] unseen tag 0x{} '{}': the graph sent '{}' (it names a dual / ritual road but opens "
                             "no start window here: not BeginCastLeft / BeginCastRight, DualMagic_*Start, RitualSpell*Start or "
                             "IdleRitualSpellStart). Printed once per name.{}",
                             apmf::log::Hex(d.actor), actor && actor->GetName() ? actor->GetName() : "", d.tag,
                             DroppedNote(Lane::kP2, dropped));
            }
        }

        const char* LeafName(std::uintptr_t a_vt) {
            if (a_vt == 0) return "?";
            if (a_vt == g_leafPrepareDual.load(std::memory_order_relaxed)) return "PrepareDualCast";
            if (a_vt == g_leafImmediateDual.load(std::memory_order_relaxed)) return "CastImmediateSpell<bool> (dual)";
            if (a_vt == g_leafConcDual.load(std::memory_order_relaxed)) return "CastConcentrationSpell<bool> (dual)";
            if (a_vt == g_leafImmediate.load(std::memory_order_relaxed)) return "CastImmediateSpell";
            if (a_vt == g_leafConc.load(std::memory_order_relaxed)) return "CastConcentrationSpell";
            return nullptr;
        }
        bool DualRoadLeaf(std::uintptr_t a_vt) {
            return a_vt != 0 && (a_vt == g_leafPrepareDual.load(std::memory_order_relaxed) ||
                                 a_vt == g_leafImmediateDual.load(std::memory_order_relaxed) ||
                                 a_vt == g_leafConcDual.load(std::memory_order_relaxed));
        }

        // Game thread: both hands' casters, read from the slot (never Actor::GetMagicCaster, which allocates).
        std::string HandsDesc(RE::Actor* a_actor, bool& a_dual) {
            a_dual = false;
            std::string s;
            for (int i = 0; i < 2; ++i) {
                auto* mc = a_actor->GetActorRuntimeData().magicCasters[i];
                if (!s.empty()) s += ", ";
                if (!mc) {
                    s += fmt::format("{}=no caster", i == 0 ? "L" : "R");
                    continue;
                }
                const bool dual = mc->flags.any(RE::ActorMagicCaster::Flags::kDualCasting);
                a_dual |= dual;
                auto* cs = mc->currentSpell;
                s += fmt::format("{}=state {} spell 0x{}{}", i == 0 ? "L" : "R", static_cast<std::uint32_t>(mc->state.get()),
                                 apmf::log::Hex(cs ? cs->GetFormID() : 0), dual ? " DUAL" : "");
            }
            auto* sl = a_actor->GetActorRuntimeData().selectedSpells[0];
            auto* sr = a_actor->GetActorRuntimeData().selectedSpells[1];
            s += fmt::format("; selected L 0x{} R 0x{}{}", apmf::log::Hex(sl ? sl->GetFormID() : 0),
                             apmf::log::Hex(sr ? sr->GetFormID() : 0), (sl && sl == sr) ? " (same spell in both hands)" : "");
            return s;
        }

        // The CombatMagicCaster type the engine ran for this spell around the window's open: the latest record from 3 s
        // before it to the window's end. The type name comes first (it is part of the P2 dedupe key).
        std::string CasterFor(RE::FormID a_actor, RE::FormID a_spell, std::uint64_t a_openMs) {
            std::scoped_lock lk(g_mx);
            const auto it = g_casters.find(a_actor);
            if (it == g_casters.end()) return "none (no CombatMagicCaster seen for him)";
            const CasterRec* best = nullptr;
            for (const auto& r : it->second)
                if (r.type && r.item == a_spell && r.ms + 3000 >= a_openMs && r.ms <= a_openMs + kWindowMaxMs &&
                    (!best || r.ms > best->ms))
                    best = &r;
            if (!best) return "none (no CombatMagicCaster seen for this spell around the start)";
            const auto rel = static_cast<std::int64_t>(best->ms) - static_cast<std::int64_t>(a_openMs);
            return fmt::format("{} ({} at {:+} ms; its item's casting source {}{})", best->type,
                               best->fired ? "NotifyStartCast" : "CheckStartCast", rel, SourceName(best->source),
                               DualChancePossible(best->source) ? "" : ": the AI's dual chance is 0 for it");
        }

        void DrainWindows(std::uint64_t a_now) {
            std::vector<Window> done;
            std::vector<std::pair<RE::FormID, int>> open;
            {
                std::scoped_lock lk(g_mx);
                for (auto it = g_windows.begin(); it != g_windows.end();) {
                    if (it->closed || a_now - it->openMs > kWindowMaxMs) {
                        done.push_back(*it);
                        it = g_windows.erase(it);
                    } else {
                        open.emplace_back(it->actor, it->hand);
                        ++it;
                    }
                }
                g_pending.store(!g_windows.empty() || !g_leafHits.empty() || !g_discoverQueue.empty() || !g_outcomes.empty(),
                                std::memory_order_relaxed);
            }
            // While a window is open: read its hand's spell and both casters once (game thread).
            for (const auto& [actorId, hand] : open) {
                auto& c = g_captured[{ actorId, hand }];
                if (c.read) continue;
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorId);
                if (!actor) continue;
                // A both-hands window reads the left caster first (the dual start runs the LEFT caster), then the right.
                RE::MagicItem* cs = nullptr;
                for (const int h : hand == kBothHands ? std::array<int, 2>{ 0, 1 } : std::array<int, 2>{ hand, hand }) {
                    auto* mc = actor->GetActorRuntimeData().magicCasters[h];
                    if (mc && mc->currentSpell) {
                        cs = mc->currentSpell;
                        break;
                    }
                }
                if (!cs) continue;   // not charging yet: read again next frame
                c.spell = cs->GetFormID();
                c.read  = true;
                c.hands = HandsDesc(actor, c.dual);
            }
            for (const auto& w : done) {
                const auto key = std::make_pair(w.actor, w.hand);
                Captured   c   = g_captured[key];
                g_captured.erase(key);
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(w.actor);
                if (!actor) continue;
                auto* spell = c.spell ? RE::TESForm::LookupByID<RE::MagicItem>(c.spell) : nullptr;
                // Was the OTHER hand's window opened within 300 ms of this one (both hands began together)? A both-hands
                // start tag answers it by itself.
                bool both = w.hand == kBothHands;
                {
                    std::scoped_lock lk(g_mx);
                    for (const auto& o : g_windows)
                        if (o.actor == w.actor && o.hand != w.hand && o.hand != kBothHands && (o.openMs > w.openMs ? o.openMs - w.openMs : w.openMs - o.openMs) <= 300)
                            both = true;
                }
                for (const auto& o : done)
                    if (&o != &w && o.actor == w.actor && o.hand != w.hand && o.hand != kBothHands &&
                        (o.openMs > w.openMs ? o.openMs - w.openMs : w.openMs - o.openMs) <= 300)
                        both = true;
                std::string startTag = "none", tags;
                for (std::uint8_t i = 0; i < w.n; ++i) {
                    if (startTag == "none" && IsStartChoice(w.tags[i].s)) startTag = w.tags[i].s;
                    tags += fmt::format("{}{} +{}", i ? ", " : "", w.tags[i].s, w.tags[i].at);
                }
                const std::string caster = spell ? CasterFor(w.actor, c.spell, w.openMs) : std::string("? (no spell read)");
                const std::string ckey   = fmt::format("{:08X}|{}|{}|{}|{}", c.spell, w.hand, caster.substr(0, caster.find(' ')),
                                                       startTag, both ? 1 : 0);
                auto& count = g_startKeys[ckey];
                if (g_startKeys.size() > 1024) {
                    g_startKeys.clear();
                    continue;
                }
                ++count;
                if (!RepeatDue(count)) continue;
                std::uint32_t dropped = 0;
                if (!Budget(Lane::kP2, dropped)) continue;
                spdlog::info("[carrier P2] start 0x{} '{}' hand {}: spell {} ({}) | caster type {} | start tag {} | tags: {}{} | "
                             "casters at charge: {} | both hands began together: {} | this (spell, hand, caster, start tag, "
                             "both) seen {} time(s){}",
                             apmf::log::Hex(w.actor), actor->GetName() ? actor->GetName() : "",
                             w.hand == 0 ? "L" : w.hand == 1 ? "R" : "BOTH (a dual / ritual start tag opened it)",
                             FormDesc(spell), SpellFacts(spell), caster, startTag, tags.empty() ? "none" : tags,
                             w.closed ? "" : " (window timed out)", c.read ? c.hands : std::string("not read (no spell seen in the hand)"),
                             both ? "YES" : "no", count, DroppedNote(Lane::kP2, dropped));
            }
            if (g_captured.size() > 256) g_captured.clear();
        }

        void DrainLeaves(std::uint64_t a_now) {
            std::vector<LeafHit> hits;
            {
                std::scoped_lock lk(g_mx);
                hits.swap(g_leafHits);
                g_pending.store(!g_windows.empty() || !g_discoverQueue.empty() || !g_outcomes.empty(), std::memory_order_relaxed);
            }
            for (const auto& h : hits) {
                auto& last = g_leafLogMs[h.actor];
                if (last != 0 && a_now - last < 2000) continue;
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(h.actor);
                if (!actor) continue;
                last      = a_now;
                bool dual = false;
                const auto hands = HandsDesc(actor, dual);
                std::uint32_t dropped = 0;
                if (!Budget(Lane::kP3, dropped)) continue;
                spdlog::info("[carrier P3] dual road 0x{} '{}': the AI entered {} {} ms ago (its dual / both-hands start: "
                             "PrepareDualCast -> CastImmediateSpell<bool> / CastConcentrationSpell<bool> -> the actor's "
                             "dual start, same spell selected in both hands). Casters now: {}.{}",
                             apmf::log::Hex(h.actor), actor->GetName() ? actor->GetName() : "", LeafName(h.vt),
                             a_now - h.ms, hands, DroppedNote(Lane::kP3, dropped));
                if (g_outcomes.size() < kMaxOutcomes) {
                    auto* lc = actor->GetActorRuntimeData().magicCasters[0];
                    g_outcomes.push_back({ h.actor, a_now, lc && lc->flags.any(RE::ActorMagicCaster::Flags::kDualCasting) });
                    g_pending.store(true, std::memory_order_relaxed);
                }
            }
            if (g_leafLogMs.size() > 256) g_leafLogMs.clear();
        }

        // Game thread, every frame while a record is pending: sample the left caster's dual bit; kOutcomeDelayMs after the `dual road` line print the
        // outcome (the same reads as HandsDesc: both casters' state + spell, the spells selected in each hand), whatever castobserve watches.
        void DrainOutcomes(std::uint64_t a_now) {
            for (auto it = g_outcomes.begin(); it != g_outcomes.end();) {
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(it->actor);
                if (!actor) { it = g_outcomes.erase(it); continue; }
                auto* lc = actor->GetActorRuntimeData().magicCasters[0];
                const bool dualL = lc && lc->flags.any(RE::ActorMagicCaster::Flags::kDualCasting);
                it->sawDualL |= dualL;
                if (a_now - it->ms < kOutcomeDelayMs) { ++it; continue; }
                bool        anyDual = false;
                const auto  hands   = HandsDesc(actor, anyDual);
                std::uint32_t dropped = 0;
                if (Budget(Lane::kP3, dropped))
                    spdlog::info("[carrier P3] dual road outcome 0x{} '{}': dual bit L {} (ActorMagicCaster flags bit 0, now), seen set since the dual road line: {}; "
                                 "casters {}; started dual: {}{}",
                                 apmf::log::Hex(it->actor), actor->GetName() ? actor->GetName() : "", dualL ? 1 : 0, it->sawDualL ? "yes" : "no", hands,
                                 it->sawDualL ? "yes (the left caster's dual bit was set after the AI entered the road)"
                                              : "no (the dual bit was never set in the sampled frames)",
                                 DroppedNote(Lane::kP3, dropped));
                it = g_outcomes.erase(it);
            }
        }
    }

    bool Enabled() { return g_on.load(std::memory_order_relaxed); }

    namespace {
        // F1: the AI clock's address from the Script caster's own NotifyStopCast body (movss xmm0, [rip+disp] at fn+0x0D),
        // cross-checked against the address read per runtime (1.6.1170 0x319B05C, 1.6.1179 0x319C47C, 1.5.97 0x2F3A644, 1.7.104 0x324430C).
        // 0 = refused (logged by name).
        std::uintptr_t ReadStopCastClock(std::uintptr_t a_fn) {
            const auto     base   = REL::Module::get().base();
            const auto     insn   = a_fn + kStopCastClockLoadOffset;
            std::uint8_t   b[8]{};
            std::memcpy(b, reinterpret_cast<const void*>(insn), sizeof(b));
            const auto     clock  = static_cast<std::uintptr_t>(DecodeRipMovssLoad(b, insn));
            const std::uintptr_t want = REL::Module::IsExactly(SKSE::RUNTIME_SSE_1_6_1170) ? 0x319B05C :
                                        allowance::IsRuntime1_6_1179()                     ? 0x319C47C :
                                        REL::Module::IsExactly(SKSE::RUNTIME_SSE_1_5_97)   ? 0x2F3A644 :
                                        allowance::IsRuntime1_7_104()                      ? 0x324430C : 0;
            if (clock == 0) {
                spdlog::error("[carrier probe] NotifyStopCast+0x0D holds {:02X} {:02X} {:02X} {:02X}, not the engine's AI clock "
                              "load (movss xmm0, [rip+disp], F3 0F 10 05): the Script timer seat and its lines are REFUSED.",
                              b[0], b[1], b[2], b[3]);
                return 0;
            }
            if (want == 0 || clock != base + want) {
                spdlog::error("[carrier probe] NotifyStopCast loads its clock from 0x{:X}, not the AI clock read for this runtime "
                              "(0x{:X}): the Script timer seat and its lines are REFUSED.", clock - base, want);
                return 0;
            }
            return clock;
        }
    }

    void Install() {
        if (g_installed.exchange(true)) return;
        if (GetPrivateProfileIntA("Probe", "bCarrierProbe", 0, "Data/SKSE/Plugins/APMF.ini") == 0) {
            spdlog::info("[carrier probe] [Probe] bCarrierProbe=0 -- off (no seat installed, no line).");
            return;
        }
        if (REL::Module::IsVR() || !allowance::RuntimeSupported()) {
            spdlog::warn("[carrier probe] runtime {} -- read on 1.6.1170, 1.6.1179, 1.5.97 and 1.7.104 only; probe REFUSED.",
                         REL::Module::get().version().string("."));
            return;
        }
        // The leaf vtables the P3 dual road names (the catalog's ids; a refused row leaves its name unknown, never guessed).
        const auto leaf = [](std::atomic<std::uintptr_t>& a_out, REL::VariantID a_id, const char* a_name) {
            REL::Relocation<std::uintptr_t> vt{ a_id };
            if (allowance::SeatVerified(vt.address(), fmt::format("[carrier probe] leaf {}", a_name))) a_out.store(vt.address());
        };
        leaf(g_leafPrepareDual, REL::VariantID(266703, 213705, 0), "CombatBehaviorPrepareDualCast");
        leaf(g_leafImmediateDual, REL::VariantID(266704, 213718, 0), "CombatBehaviorCastImmediateSpell<bool>");
        leaf(g_leafConcDual, REL::VariantID(266706, 213733, 0), "CombatBehaviorCastConcentrationSpell<bool>");
        leaf(g_leafImmediate, REL::VariantID(266705, 213720, 0), "CombatBehaviorCastImmediateSpell");
        leaf(g_leafConc, REL::VariantID(266707, 213735, 0), "CombatBehaviorCastConcentrationSpell");
        {
            REL::Relocation<std::uintptr_t> m{ RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemMagic_CombatMagicCasterScript_[0] };
            REL::Relocation<std::uintptr_t> s{ RE::VTABLE_CombatInventoryItemMagicT_CombatInventoryItemStaff_CombatMagicCasterScript_[0] };
            if (allowance::SeatVerified(m.address(), "[carrier probe] Script magic item vtable")) g_scriptMagicVt.store(m.address());
            if (allowance::SeatVerified(s.address(), "[carrier probe] Script staff item vtable")) g_scriptStaffVt.store(s.address());
        }

        // The engine's three casting-source slots (the same default objects its 0x14E150 compares; indices 19 / 20 / 22 sit
        // below every 1.7.104 insertion). A miss leaves the source "unresolved" and the afford "not replicated", never a guess.
        if (auto* dobj = RE::BGSDefaultObjectManager::GetSingleton()) {
            const auto slot = [&](RE::DEFAULT_OBJECT a_i) {
                auto* f = dobj->GetObject(a_i);
                return f ? f->As<RE::BGSEquipSlot>() : nullptr;
            };
            g_slotLeft.store(slot(RE::DEFAULT_OBJECT::kLeftHandEquip), std::memory_order_release);
            g_slotRight.store(slot(RE::DEFAULT_OBJECT::kRightHandEquip), std::memory_order_release);
            g_slotVoice.store(slot(RE::DEFAULT_OBJECT::kVoiceEquip), std::memory_order_release);
        }
        if (!g_slotLeft.load() || !g_slotRight.load() || !g_slotVoice.load())
            spdlog::error("[carrier probe] the LeftHand / RightHand / Voice default objects did not all resolve: casting sources "
                          "read 'unresolved' and the Script afford is 'not replicated'.");

        // The Script caster's NotifyStopCast (slot 0x0C), per runtime (rule 11): it must still be the engine's own body
        // (read for package P: blackboard(controller+0x18).Set(timer key, {AI clock now, the item effect's aiDelayTimer})).
        // Anything else in the slot (another module, a different layout) refuses the timer seat by name.
        const std::uintptr_t want = REL::Module::IsExactly(SKSE::RUNTIME_SSE_1_6_1170) ? 0x823080 :
                                    allowance::IsRuntime1_6_1179()                     ? 0x825300 :
                                    REL::Module::IsExactly(SKSE::RUNTIME_SSE_1_5_97)   ? 0x786C30 :
                                    allowance::IsRuntime1_7_104()                      ? 0x838570 : 0;
        REL::Relocation<std::uintptr_t> casterVt{ RE::VTABLE_CombatMagicCasterScript[0] };
        const auto base = REL::Module::get().base();
        if (want == 0 || !allowance::SeatVerified(casterVt.address(), "[carrier probe] CombatMagicCasterScript vtable")) {
            spdlog::error("[carrier probe] the Script timer seat is REFUSED (no verified Script caster vtable on this runtime): "
                          "the Script 0x0F lines will read the timer as 'not observed'.");
        } else {
            const auto cur = *reinterpret_cast<const std::uintptr_t*>(casterVt.address() + kNotifyStopCast * sizeof(void*));
            if (cur != base + want) {
                spdlog::error("[carrier probe] CombatMagicCasterScript slot 0x0C holds 0x{:X}, not the engine's NotifyStopCast "
                              "0x{:X} (another module patched it, or this layout differs): the Script timer seat is REFUSED and "
                              "the Script 0x0F lines read the timer as 'not observed'.", cur - base, want);
            } else if (const auto clock = ReadStopCastClock(base + want); clock == 0) {
                // (F1) The timer is stamped and tested in the engine's AI clock; without its address the replica cannot
                // compare in the engine's own time, so the timer lines are refused rather than read against wall time.
            } else {
                g_aiClock.store(clock, std::memory_order_relaxed);
                REL::Relocation<void*> casterTD{ RE::RTTI_CombatMagicCaster };
                const int n = allowance::InstallOnVtables(std::span<const REL::VariantID>(&RE::VTABLE_CombatMagicCasterScript[0], 1),
                                                          kNotifyStopCast, &NotifyStopCastThunk, casterTD.get(),
                                                          "carrier-probe-0x0C", g_stopOrig);
                g_timerSeat.store(n == 1, std::memory_order_relaxed);
                if (n != 1)
                    spdlog::error("[carrier probe] the Script timer seat did not install (RTTI or self-check refused it).");
            }
        }
        g_on.store(true, std::memory_order_relaxed);
        spdlog::info("[carrier probe] ON ([Probe] bCarrierProbe=1, OBSERVE ONLY, 20 lines/s): P1 item + Script 0x0F lines for a "
                     "claim's driven form, Script timer seat {}, P2 start tags, P3 both-hands / dual road. Leaves named: "
                     "PrepareDualCast {}, CastImmediateSpell<bool> {}, CastConcentrationSpell<bool> {}.",
                     g_timerSeat.load() ? "IN (slot 0x0C pass-through)" : "REFUSED", g_leafPrepareDual.load() ? "yes" : "NO",
                     g_leafImmediateDual.load() ? "yes" : "NO", g_leafConcDual.load() ? "yes" : "NO");
    }

    void NoteShouldEquip(RE::FormID a_actor, RE::CombatInventoryItem* a_item, RE::CombatController* a_cc, std::uintptr_t a_vt,
                         const char* a_className, char a_hand, bool a_engineYes, const apmf::CastSeatClaim& a_claim) {
        if (!g_on.load(std::memory_order_relaxed) || !a_item || !a_cc || a_actor == 0) return;
        auto* spell = a_item->item ? a_item->item->As<RE::MagicItem>() : nullptr;
        if (!spell) return;
        // The 0x0F thunk is installed only on the CombatInventoryItemMagicT spell / staff vtables, all of which derive
        // CombatInventoryItemMagic (CombatInventoryItemStaff : CombatInventoryItemMagic).
        auto*      mi   = static_cast<RE::CombatInventoryItemMagic*>(a_item);
        const auto now  = apmf::clock::MonotonicMs();
        const auto form = spell->GetFormID();
        auto*      slot = a_item->itemSlot.equipSlot;
        const bool both = slot && ShapeOf(slot->parentSlots.size(), slot->flags.any(RE::BGSEquipSlot::Flag::kUseAllParents)) ==
                                      SlotShape::kOneItemBothHands;

        bool itemLine = false, handsLine = false;
        std::uint8_t handsMask = 0;
        {
            std::scoped_lock lk(g_mx);
            if (g_itemSeen.size() > 4096) g_itemSeen.clear();
            auto& seen = g_itemSeen[ItemKey(a_actor, form, a_vt, a_hand)];
            if (seen == 0 || now - seen >= 60000) {
                seen     = now;
                itemLine = true;
            }
            if (g_hands.size() > 1024) g_hands.clear();
            auto& h = g_hands[{ a_actor, form }];
            h.mask |= a_hand == 'L' ? 1 : a_hand == 'R' ? 2 : 4;
            handsMask = h.mask;
            if (both && (h.logMs == 0 || now - h.logMs >= 30000)) {
                h.logMs   = now;
                handsLine = true;
            }
        }
        if (itemLine) {
            std::uint32_t dropped = 0;
            if (Budget(Lane::kP1Item, dropped)) {
                // GetCategory (slot 0x0B): a leaf read on every one of the 30 spell / staff item classes on all three
                // runtimes (no call, no store; the Script pair: 0 below fCombatMagicTacticalDuration, else 4).
                const auto cat = static_cast<std::uint32_t>(a_item->GetCategory());
                spdlog::info("[carrier P1] item 0x{} {}: the engine built a combat item for the claim's driven form (claim "
                             "spell 0x{}{}) -- row {} hand {} category {} tactical duration {:.1f} s cost {:.1f} range {:.0f}-{:.0f}; "
                             "item slot {} mask 0x{:X}; {}. Engine 0x0F: {}.{}",
                             apmf::log::Hex(a_actor), FormDesc(spell), apmf::log::Hex(a_claim.spell), a_claim.proxy ? " via its proxy" : "",
                             a_className ? a_className : "<unresolved>", a_hand, cat, mi->tacticalDuration, mi->currentAV,
                             mi->minRange, mi->maxRange, SlotDesc(slot), a_item->itemSlot.slot, SpellFacts(spell),
                             a_engineYes ? "YES" : "NO", DroppedNote(Lane::kP1Item, dropped));
            }
        }
        if (handsLine) {
            // F3: the casting source the engine's magic context takes for this item (its equip slot through 0x14E150);
            // the AI's dual chance is 0 unless it is the left hand.
            const int src = EngineCastingSource(slot);
            std::uint32_t dropped = 0;
            if (Budget(Lane::kP3, dropped))
                spdlog::info("[carrier P3] both-hands item 0x{} {}: ONE combat item for both hands (slot {}, mask 0x{:X}); its 0x0F "
                             "was asked on hand(s) {}{}{} (the item's own slot is neither hand, so the hand reads '?'); engine "
                             "0x0F now {}. Its casting source (the engine's slot -> source map, which picks the magic "
                             "context's caster): {} -- {}. The AI casts it through that caster (CastImmediateSpell) or the "
                             "dual start (PrepareDualCast, chance x fCombatMagicDualCastChance): see [carrier P3] dual road and "
                             "[carrier P2] lines.{}",
                             apmf::log::Hex(a_actor), FormDesc(spell), SlotDesc(slot), a_item->itemSlot.slot,
                             (handsMask & 1) ? "L " : "", (handsMask & 2) ? "R " : "", (handsMask & 4) ? "? " : "",
                             a_engineYes ? "YES" : "NO", SourceName(src),
                             src < 0                   ? "unresolved, the dual chance cannot be read"
                             : DualChancePossible(src) ? "the left hand: the dual chance can be above 0"
                                                       : "not the left hand: the AI's dual chance (0x89F7A0) is 0 for this item",
                             DroppedNote(Lane::kP3, dropped));
        }

        // ---- the Script item's own conditions (P1) ----
        if (a_vt == 0 || (a_vt != g_scriptMagicVt.load(std::memory_order_relaxed) && a_vt != g_scriptStaffVt.load(std::memory_order_relaxed)))
            return;
        const bool fleeing = a_cc->state && a_cc->IsFleeing();
        // F1: the timer in the engine's own clock, from this controller's record (none = the engine's {0, 0}).
        const bool  timerKnown = g_timerSeat.load(std::memory_order_relaxed) && g_aiClock.load(std::memory_order_relaxed) != 0;
        const float clockNow   = timerKnown ? AiClockNow() : 0.0f;
        Stop        stop{};
        bool        stopSet = false;
        if (timerKnown) {
            std::scoped_lock lk(g_mx);
            stopSet = StopFor(reinterpret_cast<std::uintptr_t>(a_cc), a_actor, clockNow, stop);
        }
        const bool timerRuns =
            timerKnown && (stopSet ? TimerRuns(stop.stamp, stop.delay, clockNow) : TimerRuns(0.0f, 0.0f, clockNow));
        // The target the engine asks: the attacker for a Self spell (its vfunc +0x2B8 = 0), else the combat target.
        const bool selfSpell = spell->GetDelivery() == RE::MagicSystem::Delivery::kSelf;
        auto       tgtPtr    = selfSpell ? a_cc->attackerHandle.get() : a_cc->targetHandle.get();
        // F2: the engine's afford (0x81E170): cost = the item's +0x40, paid from the actor value 0x5C6670 names for the
        // spell type and the item's casting source (Magicka, or the hand's charge for a staff). A charge item whose source
        // does not resolve is NOT REPLICATED, and its NO is then never put on the applies test by elimination.
        const float    cost       = mi->currentAV;
        const int      src        = EngineCastingSource(slot);
        const auto     stype      = static_cast<std::uint32_t>(spell->GetSpellType());
        const bool     cnst       = spell->GetCastingType() == RE::MagicSystem::CastingType::kConstantEffect;
        const Resource res        = ResourceFor(stype, cnst, src);
        const bool     chargeItem = res == Resource::kLeftItemCharge || res == Resource::kRightItemCharge;
        float          have       = 0.0f;
        bool           broke      = false;
        bool           affordRead = cost <= 0.0f || res == Resource::kNone;   // the engine's first tests: affordable
        if (!affordRead && !(chargeItem && src < 0)) {
            auto att = a_cc->attackerHandle.get();
            if (auto* avo = att ? att->AsActorValueOwner() : nullptr) {
                have       = avo->GetActorValue(res == Resource::kMagicka        ? RE::ActorValue::kMagicka :
                                                res == Resource::kLeftItemCharge ? RE::ActorValue::kLeftItemCharge :
                                                                                   RE::ActorValue::kRightItemCharge);
                broke      = CannotAfford(cost, have);
                affordRead = true;
            }
        }
        const bool  applied = apmf::castseats::EffectAlreadyOn(tgtPtr.get(), spell);
        auto        why     = FirstScriptNo(a_engineYes, fleeing, timerRuns, broke, applied);
        // A NO the replica cannot fully read (the timer not observed, the afford not read) is never put on the applies
        // test by elimination.
        if ((!timerKnown || !affordRead) && why == ScriptNo::kAppliesByElimination) why = ScriptNo::kUnreplicated;
        bool        log     = false;
        std::uint32_t yes = 0, no = 0;
        std::array<std::uint32_t, 8> by{};
        {
            std::scoped_lock lk(g_mx);
            if (g_gate.size() > 1024) g_gate.clear();
            auto& g = g_gate[{ a_actor, form, a_hand }];
            ++(a_engineYes ? g.yes : g.no);
            ++g.by[static_cast<std::size_t>(why)];
            const auto w = static_cast<std::uint8_t>(why);
            if (g.ms == 0 || now - g.ms >= (g.last == w ? 10000u : 250u)) {
                g.ms   = now;
                g.last = w;
                log    = true;
            }
            yes = g.yes;
            no  = g.no;
            by  = g.by;
        }
        std::uint32_t dropped = 0;
        if (!log || !Budget(Lane::kP1Gate, dropped)) return;
        spdlog::info("[carrier P1] Script 0x0F 0x{} {} hand {}: engine {} -- first replicated NO: {}. fleeing {}; timer {}; target "
                     "0x{} ({}); afford {} (cost {:.1f} from {}, has {:.1f}; casting source {}); already on the target {}. Tally "
                     "YES {} / NO {} (by reason: fleeing {}, timer {}, afford {}, applied {}, applies by elimination {}, "
                     "replica-wrong {}, not replicated {}).{}",
                     apmf::log::Hex(a_actor), FormDesc(spell), a_hand, a_engineYes ? "YES" : "NO", ScriptNoName(why),
                     fleeing ? "yes" : "no",
                     !timerKnown ? std::string("not observed (seat or clock refused)")
                     : !stopSet  ? fmt::format("not set on this controller {} (AI clock {:.2f} s)", static_cast<void*>(a_cc), clockNow)
                                 : fmt::format("{} ({:.2f} s left of {:.2f} s, AI clock; set by spell 0x{} {:.2f} s ago)",
                                               timerRuns ? "RUNS" : "run out",
                                               (std::max)(0.0f, TimerLeftSec(stop.stamp, stop.delay, clockNow)), stop.delay,
                                               apmf::log::Hex(stop.spell), clockNow - stop.stamp),
                     apmf::log::Hex(tgtPtr ? tgtPtr->GetFormID() : 0), selfSpell ? "the caster: Self spell" : "the combat target",
                     !affordRead ? "NOT REPLICATED" : broke ? "NO" : "yes", cost, ResourceName(res), have, SourceName(src),
                     applied ? "YES" : "no", yes, no, by[1], by[2], by[3], by[4], by[5], by[6], by[7],
                     DroppedNote(Lane::kP1Gate, dropped));
    }

    void NoteAnimTag(RE::FormID a_actor, std::string_view a_tag) {
        if (!g_on.load(std::memory_order_relaxed) || a_actor == 0 || a_tag.empty()) return;
        const auto now   = apmf::clock::MonotonicMs();
        const int  begin = StartHand(a_tag);
        std::scoped_lock lk(g_mx);
        if (begin < 0 && DiscoveryTag(a_tag) && g_discoveredNames.size() < kMaxDiscovered &&
            std::find(g_discoveredNames.begin(), g_discoveredNames.end(), a_tag) == g_discoveredNames.end()) {
            g_discoveredNames.emplace_back(a_tag);
            g_discoverQueue.push_back({ a_actor, std::string(a_tag) });
            g_pending.store(true, std::memory_order_relaxed);
        }
        if (begin >= 0) {
            // A new start on this hand closes any window still open for it, then opens its own. A both-hands start tag
            // that arrives inside an open one-hand window is ALSO recorded in it (the dual start may follow BeginCastLeft).
            for (auto& w : g_windows) {
                if (w.actor != a_actor || w.closed) continue;
                if (w.hand == begin) {
                    w.closed = true;
                } else if (begin == kBothHands && w.n < w.tags.size()) {
                    auto& t = w.tags[w.n++];
                    std::memcpy(t.s, a_tag.data(), (std::min)(a_tag.size(), sizeof(t.s) - 1));
                    t.at = static_cast<std::uint32_t>(now - w.openMs);
                }
            }
            if (g_windows.size() >= kMaxWindows) return;
            Window w{};
            w.actor  = a_actor;
            w.hand   = begin;
            w.openMs = now;
            std::memcpy(w.tags[0].s, a_tag.data(), (std::min)(a_tag.size(), sizeof(w.tags[0].s) - 1));
            w.n = 1;
            g_windows.push_back(w);
            g_pending.store(true, std::memory_order_relaxed);
            return;
        }
        for (auto& w : g_windows) {
            if (w.actor != a_actor || w.closed || !TagForHand(a_tag, w.hand)) continue;
            if (w.n < w.tags.size()) {
                auto& t = w.tags[w.n++];
                std::memcpy(t.s, a_tag.data(), (std::min)(a_tag.size(), sizeof(t.s) - 1));
                t.at = static_cast<std::uint32_t>(now - w.openMs);
            }
            if (ClosesWindow(a_tag, w.hand) || w.n >= w.tags.size()) w.closed = true;
        }
    }

    void NoteCaster(RE::FormID a_actor, const char* a_type, RE::FormID a_item, bool a_fired, const RE::BGSEquipSlot* a_itemSlot) {
        if (!g_on.load(std::memory_order_relaxed) || a_actor == 0) return;
        const auto source = static_cast<std::int8_t>(EngineCastingSource(a_itemSlot));
        std::scoped_lock lk(g_mx);
        if (g_casters.size() > 256 && !g_casters.contains(a_actor)) {
            g_casters.clear();
            g_casterNext.clear();
        }
        auto& ring = g_casters[a_actor];
        auto& next = g_casterNext[a_actor];
        ring[next++ % ring.size()] = CasterRec{ a_type, a_item, apmf::clock::MonotonicMs(), a_fired, source };
    }

    void NoteLeaf(RE::FormID a_actor, std::uintptr_t a_leafVtable) {
        if (!g_on.load(std::memory_order_relaxed) || a_actor == 0 || !DualRoadLeaf(a_leafVtable)) return;
        std::scoped_lock lk(g_mx);
        if (g_leafHits.size() >= 32) return;
        g_leafHits.push_back({ a_actor, a_leafVtable, apmf::clock::MonotonicMs() });
        g_pending.store(true, std::memory_order_relaxed);
    }

    void NoteCensusOpen(RE::FormID a_actor, RE::FormID a_driven) {
        if (!g_on.load(std::memory_order_relaxed) || a_actor == 0) return;
        auto* actor = RE::TESForm::LookupByID<RE::Actor>(a_actor);
        auto* avo   = actor ? actor->AsActorValueOwner() : nullptr;
        if (!avo) return;
        auto* sp = a_driven ? RE::TESForm::LookupByID<RE::SpellItem>(a_driven) : nullptr;
        std::uint32_t dropped = 0;
        if (!Budget(Lane::kP1Item, dropped)) return;
        // The real cost and the verdict through the ONE capacity reader (castclassify::CapacityRefuses, game thread: the
        // census Poll runs on the pump). A carrier copy is kept on a Script row, so its concentration factor is that row's.
        CastSeatClaim seat{};
        const bool isCarrier = ControlMap::Get().TryGetCastSeatClaimForForm(a_actor, a_driven, seat) && seat.carrier;
        castclassify::CapacityWhy cap{};
        castclassify::CapacityRefuses(actor, sp, &cap, isCarrier);
        using carrier::Capacity;
        const auto        v = static_cast<Capacity>(cap.verdict);
        const std::string real =
            !cap.asked      ? std::string("not asked (the cost AV is not Magicka)")
            : !cap.costRead ? std::string("not read on this runtime (row refused)")
                            : fmt::format("{:.1f}{}", cap.cost,
                                          cap.concentration ? (cap.factorKnown ? fmt::format(" per second x min cast time {:.2f}", cap.factor)
                                                                               : std::string(" per second x an unknown factor"))
                                                            : std::string());
        spdlog::info("[carrier P1] capacity 0x{} '{}' form 0x{} '{}'{}: real cost {} (MagicItem::CalculateCost for him), record cost {} ({}), "
                     "permanent magicka {:.0f} (base + permanent modifier {:.0f}), temporary modifier {:.0f}, damage {:.0f}, current {:.0f} "
                     "-> item expected: {}{}",
                     apmf::log::Hex(a_actor), actor->GetName() ? actor->GetName() : "", apmf::log::Hex(a_driven), sp && sp->GetName() ? sp->GetName() : "?",
                     isCarrier ? " (carrier copy)" : "", real, sp ? static_cast<int>(sp->data.costOverride) : -1,
                     sp ? (sp->data.flags.any(RE::SpellItem::SpellFlag::kCostOverride) ? "override" : "auto") : "not a spell",
                     avo->GetPermanentActorValue(RE::ActorValue::kMagicka),
                     actor->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kPermanent, RE::ActorValue::kMagicka),
                     actor->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, RE::ActorValue::kMagicka),
                     actor->GetActorValueModifier(RE::ACTOR_VALUE_MODIFIER::kDamage, RE::ActorValue::kMagicka),
                     avo->GetActorValue(RE::ActorValue::kMagicka),
                     v == Capacity::kRefuses   ? "NO"
                     : v == Capacity::kPasses  ? "yes"
                     : v == Capacity::kNotAsked ? "yes (the gate is not asked)"
                     : cap.costRead            ? "not judged (concentration)"
                                               : "not judged (cost not read)",
                     DroppedNote(Lane::kP1Item, dropped));
    }

    void Poll() {
        if (!g_on.load(std::memory_order_relaxed) || !g_pending.load(std::memory_order_relaxed)) return;
        const auto now = apmf::clock::MonotonicMs();
        DrainLeaves(now);
        DrainWindows(now);
        DrainOutcomes(now);
        DrainDiscovered();
    }
}
