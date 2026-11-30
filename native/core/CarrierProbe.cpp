#include "PCH.h"
#include "core/CarrierProbe.h"

#include "core/Allowance.h"
#include "core/CarrierProbeLogic.h"
#include "core/CastSeats.h"   // EffectAlreadyOn: the engine's "already applied" test (0x81E400) from form data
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

        // ---- the one shared line budget (all [carrier ...] lines), dropped lines counted and printed ----
        std::atomic<std::uint64_t> g_budgetSec{ 0 };
        std::atomic<std::uint32_t> g_budgetUsed{ 0 };
        std::atomic<std::uint32_t> g_budgetDropped{ 0 };
        constexpr std::uint32_t    kLinesPerSecond = 20;
        // True when a line may print; a_dropped is the count dropped since the last printed line.
        bool Budget(std::uint32_t& a_dropped) {
            const auto sec = apmf::clock::MonotonicMs() / 1000;
            auto       cur = g_budgetSec.load(std::memory_order_relaxed);
            if (cur != sec && g_budgetSec.compare_exchange_strong(cur, sec)) g_budgetUsed.store(0, std::memory_order_relaxed);
            if (g_budgetUsed.fetch_add(1, std::memory_order_relaxed) >= kLinesPerSecond) {
                g_budgetDropped.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
            a_dropped = g_budgetDropped.exchange(0, std::memory_order_relaxed);
            return true;
        }
        std::string DroppedNote(std::uint32_t a_n) {
            return a_n ? fmt::format(" ({} earlier [carrier] line(s) dropped by the 20/s budget)", a_n) : std::string{};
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
        struct Stop {
            std::uint64_t ms     = 0;
            float         delay  = 0.0f;
            RE::FormID    spell  = 0;
            RE::FormID    mgef   = 0;
            std::uint32_t writes = 0;
            std::uint64_t logMs  = 0;
        };
        std::unordered_map<RE::FormID, Stop> g_stops;   // per actor: his ONE Script timer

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
            orig(a_this, a_cc);   // THE ENGINE'S WRITE, first and unchanged
            if (!g_on.load(std::memory_order_relaxed) || !a_this || !a_cc) return;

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
            const auto now = apmf::clock::MonotonicMs();
            Stop       before{};
            bool       log = false;
            std::uint32_t writes = 0;
            {
                std::scoped_lock lk(g_mx);
                if (g_stops.size() > 512 && !g_stops.contains(fid)) g_stops.clear();
                auto& s = g_stops[fid];
                before  = s;
                s.ms    = now;
                s.delay = delay;
                s.spell = spell;
                s.mgef  = mgef;
                writes  = ++s.writes;
                if (s.logMs == 0 || now - s.logMs >= 1000 || before.spell != spell) {
                    s.logMs = now;
                    log     = true;
                }
            }
            std::uint32_t dropped = 0;
            if (!log || !Budget(dropped)) return;
            const auto leftBefore = TimerLeftMs(before.ms, before.delay, now);
            spdlog::info("[carrier P1] Script timer: 0x{} spell 0x{} -- the Script caster's NotifyStopCast (0x0C) set "
                         "his ONE Script delay timer to {:.2f} s (effect 0x{}'s aiDelayTimer; write {} since load). Before "
                         "it: {}. Every Script item of his waits this long at its 0x0F.{}",
                         apmf::log::Hex(fid), apmf::log::Hex(spell), delay, apmf::log::Hex(mgef), writes,
                         before.ms == 0 ? std::string("never set by a Script stop this session")
                                        : fmt::format("set {} ms ago by spell 0x{} ({:.2f} s), {} ms left", now - before.ms,
                                                      apmf::log::Hex(before.spell), before.delay, leftBefore),
                         DroppedNote(dropped));
        }

        // ---- P1: Script item vtables (the gate breakdown) ----
        std::atomic<std::uintptr_t> g_scriptMagicVt{ 0 }, g_scriptStaffVt{ 0 };

        struct Gate {
            std::uint64_t                ms   = 0;
            std::uint8_t                 last = 0xFF;
            std::uint32_t                yes = 0, no = 0;
            std::array<std::uint32_t, 7> by{};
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
        std::atomic<std::uintptr_t> g_leafPrepareDual{ 0 }, g_leafImmediateDual{ 0 }, g_leafConcDual{ 0 },
            g_leafImmediate{ 0 }, g_leafConc{ 0 };

        std::unordered_map<std::string, std::uint32_t> g_startKeys;   // game thread only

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
            return fmt::format("{} ({} at {:+} ms)", best->type, best->fired ? "NotifyStartCast" : "CheckStartCast", rel);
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
                g_pending.store(!g_windows.empty() || !g_leafHits.empty(), std::memory_order_relaxed);
            }
            // While a window is open: read its hand's spell and both casters once (game thread).
            for (const auto& [actorId, hand] : open) {
                auto& c = g_captured[{ actorId, hand }];
                if (c.read) continue;
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(actorId);
                if (!actor) continue;
                auto* mc = actor->GetActorRuntimeData().magicCasters[hand];
                auto* cs = mc ? mc->currentSpell : nullptr;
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
                // Was the OTHER hand's window opened within 300 ms of this one (both hands began together)?
                bool both = false;
                {
                    std::scoped_lock lk(g_mx);
                    for (const auto& o : g_windows)
                        if (o.actor == w.actor && o.hand != w.hand && (o.openMs > w.openMs ? o.openMs - w.openMs : w.openMs - o.openMs) <= 300)
                            both = true;
                }
                for (const auto& o : done)
                    if (&o != &w && o.actor == w.actor && o.hand != w.hand &&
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
                if (!Budget(dropped)) continue;
                spdlog::info("[carrier P2] start 0x{} '{}' hand {}: spell {} ({}) | caster type {} | start tag {} | tags: {}{} | "
                             "casters at charge: {} | both hands began together: {} | this (spell, hand, caster, start tag, "
                             "both) seen {} time(s){}",
                             apmf::log::Hex(w.actor), actor->GetName() ? actor->GetName() : "", w.hand == 0 ? "L" : "R",
                             FormDesc(spell), SpellFacts(spell), caster, startTag, tags.empty() ? "none" : tags,
                             w.closed ? "" : " (window timed out)", c.read ? c.hands : std::string("not read (no spell seen in the hand)"),
                             both ? "YES" : "no", count, DroppedNote(dropped));
            }
            if (g_captured.size() > 256) g_captured.clear();
        }

        void DrainLeaves(std::uint64_t a_now) {
            std::vector<LeafHit> hits;
            {
                std::scoped_lock lk(g_mx);
                hits.swap(g_leafHits);
                g_pending.store(!g_windows.empty(), std::memory_order_relaxed);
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
                if (!Budget(dropped)) continue;
                spdlog::info("[carrier P3] dual road 0x{} '{}': the AI entered {} {} ms ago (its dual / both-hands start: "
                             "PrepareDualCast -> CastImmediateSpell<bool> / CastConcentrationSpell<bool> -> the actor's "
                             "dual start, same spell selected in both hands). Casters now: {}.{}",
                             apmf::log::Hex(h.actor), actor->GetName() ? actor->GetName() : "", LeafName(h.vt),
                             a_now - h.ms, hands, DroppedNote(dropped));
            }
            if (g_leafLogMs.size() > 256) g_leafLogMs.clear();
        }
    }

    bool Enabled() { return g_on.load(std::memory_order_relaxed); }

    void Install() {
        if (g_installed.exchange(true)) return;
        if (GetPrivateProfileIntA("Probe", "bCarrierProbe", 0, "Data/SKSE/Plugins/APMF.ini") == 0) {
            spdlog::info("[carrier probe] [Probe] bCarrierProbe=0 -- off (no seat installed, no line).");
            return;
        }
        if (REL::Module::IsVR() || !allowance::RuntimeSupported()) {
            spdlog::warn("[carrier probe] runtime {} -- read on 1.6.1170, 1.5.97 and 1.7.104 only; probe REFUSED.",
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

        // The Script caster's NotifyStopCast (slot 0x0C), per runtime (rule 11): it must still be the engine's own body
        // (read for package P: blackboard(controller+0x18).Set(timer key, {AI clock now, the item effect's aiDelayTimer})).
        // Anything else in the slot (another module, a different layout) refuses the timer seat by name.
        const std::uintptr_t want = REL::Module::IsExactly(SKSE::RUNTIME_SSE_1_6_1170) ? 0x823080 :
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
            } else {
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
            if (Budget(dropped)) {
                // GetCategory (slot 0x0B): a leaf read on every one of the 30 spell / staff item classes on all three
                // runtimes (no call, no store; the Script pair: 0 below fCombatMagicTacticalDuration, else 4).
                const auto cat = static_cast<std::uint32_t>(a_item->GetCategory());
                spdlog::info("[carrier P1] item 0x{} {}: the engine built a combat item for the claim's driven form (claim "
                             "spell 0x{}{}) -- row {} hand {} category {} tactical duration {:.1f} s cost {:.1f} range {:.0f}-{:.0f}; "
                             "item slot {} mask 0x{:X}; {}. Engine 0x0F: {}.{}",
                             apmf::log::Hex(a_actor), FormDesc(spell), apmf::log::Hex(a_claim.spell), a_claim.proxy ? " via its proxy" : "",
                             a_className ? a_className : "<unresolved>", a_hand, cat, mi->tacticalDuration, mi->currentAV,
                             mi->minRange, mi->maxRange, SlotDesc(slot), a_item->itemSlot.slot, SpellFacts(spell),
                             a_engineYes ? "YES" : "NO", DroppedNote(dropped));
            }
        }
        if (handsLine) {
            std::uint32_t dropped = 0;
            if (Budget(dropped))
                spdlog::info("[carrier P3] both-hands item 0x{} {}: ONE combat item for both hands (slot {}, mask 0x{:X}); its 0x0F "
                             "was asked on hand(s) {}{}{} (the item's own slot is neither hand, so the hand reads '?'); engine "
                             "0x0F now {}. The AI casts it through one hand's caster (CastImmediateSpell) or the dual start "
                             "(PrepareDualCast, left-hand context only, chance x fCombatMagicDualCastChance): see [carrier P3] "
                             "dual road and [carrier P2] lines.{}",
                             apmf::log::Hex(a_actor), FormDesc(spell), SlotDesc(slot), a_item->itemSlot.slot,
                             (handsMask & 1) ? "L " : "", (handsMask & 2) ? "R " : "", (handsMask & 4) ? "? " : "",
                             a_engineYes ? "YES" : "NO", DroppedNote(dropped));
        }

        // ---- the Script item's own conditions (P1) ----
        if (a_vt == 0 || (a_vt != g_scriptMagicVt.load(std::memory_order_relaxed) && a_vt != g_scriptStaffVt.load(std::memory_order_relaxed)))
            return;
        const bool fleeing = a_cc->state && a_cc->IsFleeing();
        Stop       stop{};
        {
            std::scoped_lock lk(g_mx);
            if (const auto it = g_stops.find(a_actor); it != g_stops.end()) stop = it->second;
        }
        const bool         timerSeen = g_timerSeat.load(std::memory_order_relaxed) && stop.ms != 0;
        const std::int64_t left      = timerSeen ? TimerLeftMs(stop.ms, stop.delay, now) : 0;
        // The target the engine asks: the attacker for a Self spell (its vfunc +0x2B8 = 0), else the combat target.
        const bool selfSpell = spell->GetDelivery() == RE::MagicSystem::Delivery::kSelf;
        auto       tgtPtr    = selfSpell ? a_cc->attackerHandle.get() : a_cc->targetHandle.get();
        float      cost = 0.0f, magicka = 0.0f;
        bool       broke = false;
        if (spell->Is(RE::FormType::Spell)) {
            const auto st = spell->GetSpellType();
            if (st == RE::MagicSystem::SpellType::kSpell || st == RE::MagicSystem::SpellType::kLesserPower ||
                st == RE::MagicSystem::SpellType::kPoison) {
                cost = mi->currentAV;
                auto att = a_cc->attackerHandle.get();
                if (auto* avo = att ? att->AsActorValueOwner() : nullptr) {
                    magicka = avo->GetActorValue(RE::ActorValue::kMagicka);
                    broke   = CannotAfford(cost, magicka);
                }
            }
        }
        const bool  applied = apmf::castseats::EffectAlreadyOn(tgtPtr.get(), spell);
        const auto  why     = FirstScriptNo(a_engineYes, fleeing, left, broke, applied);
        bool        log     = false;
        std::uint32_t yes = 0, no = 0;
        std::array<std::uint32_t, 7> by{};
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
        if (!log || !Budget(dropped)) return;
        spdlog::info("[carrier P1] Script 0x0F 0x{} {} hand {}: engine {} -- first replicated NO: {}. fleeing {}; timer {}; target "
                     "0x{} ({}); afford {} (cost {:.1f}, magicka {:.1f}); already on the target {}. Tally YES {} / NO {} (by reason: "
                     "fleeing {}, timer {}, afford {}, applied {}, applies by elimination {}, replica-wrong {}).{}",
                     apmf::log::Hex(a_actor), FormDesc(spell), a_hand, a_engineYes ? "YES" : "NO", ScriptNoName(why),
                     fleeing ? "yes" : "no",
                     !g_timerSeat.load(std::memory_order_relaxed) ? std::string("not observed (seat refused)")
                     : stop.ms == 0 ? std::string("not set by a Script stop this session")
                                    : fmt::format("{} ms left of {:.2f} s (set by spell 0x{} {} ms ago)", left, stop.delay,
                                                  apmf::log::Hex(stop.spell), now - stop.ms),
                     apmf::log::Hex(tgtPtr ? tgtPtr->GetFormID() : 0), selfSpell ? "the caster: Self spell" : "the combat target",
                     broke ? "NO" : "yes", cost, magicka, applied ? "YES" : "no", yes, no, by[1], by[2], by[3], by[4], by[5], by[6],
                     DroppedNote(dropped));
    }

    void NoteAnimTag(RE::FormID a_actor, std::string_view a_tag) {
        if (!g_on.load(std::memory_order_relaxed) || a_actor == 0 || a_tag.empty()) return;
        const auto now   = apmf::clock::MonotonicMs();
        const int  begin = BeginHand(a_tag);
        std::scoped_lock lk(g_mx);
        if (begin >= 0) {
            // A new start on this hand closes any window still open for it, then opens its own.
            for (auto& w : g_windows)
                if (w.actor == a_actor && w.hand == begin && !w.closed) w.closed = true;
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

    void NoteCaster(RE::FormID a_actor, const char* a_type, RE::FormID a_item, bool a_fired) {
        if (!g_on.load(std::memory_order_relaxed) || a_actor == 0) return;
        std::scoped_lock lk(g_mx);
        if (g_casters.size() > 256 && !g_casters.contains(a_actor)) {
            g_casters.clear();
            g_casterNext.clear();
        }
        auto& ring = g_casters[a_actor];
        auto& next = g_casterNext[a_actor];
        ring[next++ % ring.size()] = CasterRec{ a_type, a_item, apmf::clock::MonotonicMs(), a_fired };
    }

    void NoteLeaf(RE::FormID a_actor, std::uintptr_t a_leafVtable) {
        if (!g_on.load(std::memory_order_relaxed) || a_actor == 0 || !DualRoadLeaf(a_leafVtable)) return;
        std::scoped_lock lk(g_mx);
        if (g_leafHits.size() >= 32) return;
        g_leafHits.push_back({ a_actor, a_leafVtable, apmf::clock::MonotonicMs() });
        g_pending.store(true, std::memory_order_relaxed);
    }

    void Poll() {
        if (!g_on.load(std::memory_order_relaxed) || !g_pending.load(std::memory_order_relaxed)) return;
        const auto now = apmf::clock::MonotonicMs();
        DrainLeaves(now);
        DrainWindows(now);
    }
}
