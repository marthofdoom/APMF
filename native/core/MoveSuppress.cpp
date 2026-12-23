#include "PCH.h"
#include "core/Allowance.h"
#include "core/CastGuard.h"
#include "core/FacetAttribution.h"
#include "core/Log.h"
#include "core/MoveOrder.h"
#include "core/MoveSuppress.h"
#include "core/MoveSuppressLogic.h"
#include "channels/CombatApproach.h"

#include <array>
#include <atomic>
#include <unordered_map>

// ============================================================================
// NO NEW MELEE ATTACK WHILE A STRICT ORDER TRAVELS OR RETURNS (marth 2026-11-25: "they should travel before doing
// anything else"; field: a melee follower ordered to a point stayed in a chain of swings, whose root motion owns the
// body, and never arrived).
//
// WHERE. core/ActionGate.cpp's act() seat, beside ch.25's HoldWeaponAttack: the same ForceFail act() / pop() PAIR.
// Leaves: Attack, AttackLow, Bash, SpecialAttack, BlockAttack; AttackFromCover unless he holds a bow or a crossbow.
// RangedAttack and every cast leaf pass. Only an ENTRY is refused: a swing that runs is never cut (a cut leaves the
// graph attacking). ch.31's bash / power bash / power attack are refused by the same answer (core/CombatMove.cpp).
//
// THE SWING CHAIN (2026-12-22). A running swing can start the next one without any tree leaf: a combo framework (SCAR)
// listens for a clip event of the swing ("SCAR_ComboStart") and calls the engine's AIProcess::PlayIdle (AE 39256 / SE
// 38290) with an attack idle. Field: up to 11 swings after the order, 400 units of drift, every leaf refused. All those
// roads meet in ONE engine call: TESActionData::Process, vtable slot 5 (AE 41557 / SE 40551), called VIRTUALLY by PlayIdle's
// executor (1.6.1170 0x6F0790, 1.6.1179 0x6F29C0, 1.7.104 0x703360, 1.5.97 0x65D710: twice, a dry run first, and a "no"
// to the dry run makes PlayIdle answer false with nothing changed) and by StartAttack's thunk (AE 0x7F9470). ProcessThunk
// answers "no" there, before anything is played: the swing he is in runs to its end, the next one is never started.
// Which framework asked is not looked at: only what is asked (MeleeStart: the event is an attack of his own attack data,
// or the action is one of the attack default objects with a melee weapon or fists).
// NOT covered: an attack event sent straight to the graph by a mod (no engine action at all), and a combo that is one
// long clip (one swing for the engine).
//
// WHY IT CANNOT STRAND HIM. The answer is re-made at every movement pick (0.25 s), and it is "no" unless ALL hold:
//   released / dead / left combat / a load : the order's slot is gone (OrderOwner answers none, at once)
//   arrived          : the pick answered Stand with phase Standing
//   a wait           : the short-stop wait answers Stand, not travel (but the back-off of a FAILED path outside the leash
//                      is part of the way back: movelogic::HoldsBlocked, under the same two bounds)
//   not carried, yielded, essential down, flying, leaving water : the pick is the engine's
//   the engine stopped asking : the last pick is older than kFreshMs
//   blocked          : kStallMs without moving kStallMove, his body free to walk -> attacks allowed for kRestMs, then one more try
//   timeout          : kLegMs in one leg -> the same. Both bounds belong to the ACTOR, a re-point does not restart them
// and the strict claim outranks Engine on the CombatAction facet (the player's priorities), like ch.7 and ch.25.
//
// THREADING. One entry per actor, written by his combat thread (atomics), read there, by the game thread (ch.31) and by
// whatever thread asks for an action (the chain seat: an animation job for a clip event). That seat reads the entry's
// atomics, plus the action object it was handed and its actor's base, as the engine's own call right after it does.
// No lock, no form lookup. Log lines are rate limited (LineDue) and cannot throw into the tree.
// ============================================================================
namespace apmf::moveorder {

    namespace {
        using apmf::log::Hex;
        using namespace apmf::movelogic;
        static_assert(kLeafMelee == apmf::castguard::kWeaponMelee && kLeafRanged == apmf::castguard::kWeaponRanged);

        constexpr std::size_t   kEntries = 4 * APMF_API::kMoveMaxOrders;

        struct Entry {
            std::atomic<std::uint32_t> fid{ 0 };
            std::atomic<std::uint64_t> pickMs{ 0 };
            std::atomic<bool>          active{ false }, rangedWeapon{ false }, rightMelee{ true }, leftMelee{ false };
            std::atomic<std::uint32_t> refused{ 0 };   // since the last "resume" line
            SuppressClock              clock{};         // his combat thread only
        };
        std::array<Entry, kEntries> g_e{};
        std::atomic<std::uint64_t>  g_refused{ 0 }, g_moves{ 0 }, g_stalls{ 0 }, g_legs{ 0 }, g_stood{ 0 }, g_full{ 0 };
        std::atomic<std::uint64_t>  g_chain{ 0 }, g_asked{ 0 };   // the chain seat: starts refused / asked under a live strict order

        Entry* FindEntry(RE::FormID a_fid) {
            for (auto& e : g_e)
                if (e.fid.load(std::memory_order_acquire) == a_fid) return &e;
            return nullptr;
        }
        // `a_fid`'s own combat thread. An entry stays his for the process (never handed on: its clock is plain data);
        // a full table suppresses nobody new and is counted.
        Entry* TakeEntry(RE::FormID a_fid) {
            if (auto* e = FindEntry(a_fid)) return e;
            for (auto& e : g_e) {
                std::uint32_t none = 0;
                if (e.fid.compare_exchange_strong(none, a_fid, std::memory_order_acq_rel)) return &e;
            }
            g_full.fetch_add(1, std::memory_order_relaxed);
            return nullptr;
        }

        // Travelling under a live strict order that outranks Engine. `a_order` = its claim.
        Entry* Travelling(RE::FormID a_fid, APMF_API::Handle& a_order) {
            a_order = APMF_API::kInvalidHandle;
            if (a_fid == 0 || !AnyStrict()) return nullptr;
            Entry* const e = FindEntry(a_fid);
            if (!e || !e->active.load(std::memory_order_acquire)) return nullptr;
            const auto now = apmf::combatapproach::WorldMs(), last = e->pickMs.load(std::memory_order_relaxed);
            if (now > last && now - last > SuppressTuning::kFreshMs) return nullptr;
            a_order = OrderOwner(a_fid);
            return a_order != APMF_API::kInvalidHandle ? e : nullptr;
        }

        bool Outranks(RE::FormID a_fid, APMF_API::Handle a_order) {
            apmf::facetattr::Verdict v;
            try {
                v = apmf::facetattr::Decide(apmf::sources::Facet::kCombatAction, a_order, apmf::sources::kEngineSource, a_fid, "");
            } catch (...) {
                return true;   // the decision could not be recorded: the default-priority answer (ch.7's rule, APMF-B71)
            }
            if (v.enforce) return true;
            g_stood.fetch_add(1, std::memory_order_relaxed);
            try {
                if (apmf::facetattr::LineDue(apmf::sources::Facet::kCombatAction, a_fid, 24u << 8 | 2u))
                    spdlog::info("[move] 0x{} travels under strict order h={} and may attack: {} priority {} does not outrank Engine "
                                 "(priority {}) on the CombatAction facet (APMF_Sources.ini). At most once per 5 s per actor.",
                                 Hex(a_fid), a_order, apmf::facetattr::NameOr(v.client, "an internal claim"), v.claimPrio, v.srcPrio);
            } catch (...) {
            }
            return false;
        }
    }

    void NotePick(RE::FormID a_fid, RE::Actor* a_actor, bool a_travel, bool a_stood, std::uint64_t a_worldMs, bool a_busy) {
        if (a_fid == 0) return;
        Entry* const e = a_travel ? TakeEntry(a_fid) : FindEntry(a_fid);
        if (!e || (a_travel && !a_actor)) return;
        RE::NiPoint3 p{};
        if (a_actor) p = a_actor->data.location;
        if (a_travel) {
            const auto* obj  = a_actor->GetEquippedObject(false);
            const auto* weap = obj ? obj->As<RE::TESObjectWEAP>() : nullptr;
            const auto* objL = a_actor->GetEquippedObject(true);
            const auto* left = objL ? objL->As<RE::TESObjectWEAP>() : nullptr;
            e->rangedWeapon.store(weap && (weap->IsBow() || weap->IsCrossbow()), std::memory_order_relaxed);
            e->rightMelee.store(!obj || (weap && weap->IsMelee()), std::memory_order_relaxed);
            e->leftMelee.store(left && (left->IsOneHandedSword() || left->IsOneHandedDagger() || left->IsOneHandedAxe() ||
                                        left->IsOneHandedMace()), std::memory_order_relaxed);
        }
        SuppressEnd end = SuppressEnd::kNone;
        const bool  on  = e->clock.Pick(a_travel, a_stood, p.x, p.y, p.z, a_worldMs, end, a_busy);
        e->pickMs.store(a_worldMs, std::memory_order_relaxed);
        const bool was = e->active.exchange(on, std::memory_order_acq_rel);
        if (end == SuppressEnd::kStall) g_stalls.fetch_add(1, std::memory_order_relaxed);
        if (end == SuppressEnd::kLeg) g_legs.fetch_add(1, std::memory_order_relaxed);
        if (!was || on) return;
        const std::uint32_t n = e->refused.exchange(0, std::memory_order_relaxed);
        if (n == 0 && end == SuppressEnd::kNone) return;
        try {
            if (apmf::facetattr::LineDue(apmf::sources::Facet::kCombatAction, a_fid, 24u << 8 | (end == SuppressEnd::kNone ? 3u : 4u), 1000))
                spdlog::info("[move] 0x{} may attack again ({}): {} attack(s) were refused on this leg.", Hex(a_fid),
                             end == SuppressEnd::kStall ? "BLOCKED: he travels and does not move"
                             : end == SuppressEnd::kLeg ? "TIMEOUT: this leg is too long"
                             : a_stood                  ? "he stands"
                                                        : "he is not travelling any more",
                             n);
        } catch (...) {
        }
    }

    bool SuppressAttack(RE::FormID a_fid, std::uint8_t a_kind) {
        APMF_API::Handle h = APMF_API::kInvalidHandle;
        Entry* const     e = Travelling(a_fid, h);
        if (!e || !MeleeLeaf(a_kind, e->rangedWeapon.load(std::memory_order_relaxed)) || !Outranks(a_fid, h)) return false;
        e->refused.fetch_add(1, std::memory_order_relaxed);
        g_refused.fetch_add(1, std::memory_order_relaxed);
        try {
            if (apmf::facetattr::LineDue(apmf::sources::Facet::kCombatAction, a_fid, 24u << 8 | 5u))
                spdlog::info("[move] 0x{} attack REFUSED: he travels under strict order h={} (a running swing is not cut; attacks resume "
                             "when he stands). At most once per 5 s per actor.", Hex(a_fid), h);
        } catch (...) {
        }
        return true;
    }

    bool SuppressCombatMove(RE::FormID a_fid, APMF_API::Handle& a_order) {
        if (!Travelling(a_fid, a_order) || !Outranks(a_fid, a_order)) return false;
        g_moves.fetch_add(1, std::memory_order_relaxed);
        return true;
    }

    namespace {
        // ---- the swing-chain seat (file header "THE SWING CHAIN") ----
        using Process_t = bool (*)(RE::TESActionData*);
        std::uintptr_t                 g_origProcess = 0;   // stored before the write
        std::array<const RE::TESForm*, 6> g_attackAction{};  // right, right power, dual, dual power, left, left power
        std::atomic<bool>              g_chainOn{ false }, g_chainSeen{ false };

        AttackAction ActionOf(const RE::TESForm* a_f) {
            if (!a_f) return AttackAction::kOther;
            if (a_f == g_attackAction[0] || a_f == g_attackAction[1]) return AttackAction::kRight;
            if (a_f == g_attackAction[2] || a_f == g_attackAction[3]) return AttackAction::kDual;
            return a_f == g_attackAction[4] || a_f == g_attackAction[5] ? AttackAction::kLeft : AttackAction::kOther;
        }

        // The engine's own test of "this event is an attack" (AE 39541 0x6EE0C0 / SE 0x65B330, read on all four builds: source
        // +0x40 -> base +0x130, the attack data map), by the event string's identity (BSFixedString). Read only.
        ActionAsk AskOf(const RE::TESActionData* a_d, RE::Actor* a_actor) {
            ActionAsk a;
            a.action         = ActionOf(a_d->action);
            const char* ev   = a_d->animEvent.data();
            auto*       base = a_actor->GetActorBase();
            const auto* map  = base ? static_cast<RE::BGSAttackDataForm*>(base)->attackDataMap.get() : nullptr;
            if (!ev || !*ev || !map) return a;
            for (const auto& kv : map->attackDataMap) {
                if (kv.first.data() != ev) continue;
                a.inMap   = true;
                a.mapBash = kv.second && kv.second->data.flags.any(RE::AttackData::AttackFlag::kBashAttack);
                break;
            }
            return a;
        }

        bool RefuseStart(const RE::TESActionData* a_d) {
            auto* const actor = a_d->source ? a_d->source->As<RE::Actor>() : nullptr;
            if (!actor) return false;
            const RE::FormID fid = actor->GetFormID();
            if (OrderOwner(fid) == APMF_API::kInvalidHandle) return false;
            g_asked.fetch_add(1, std::memory_order_relaxed);
            if (!g_chainSeen.load(std::memory_order_relaxed) && !g_chainSeen.exchange(true)) {
                try {
                    spdlog::info("[move] seat OBSERVED: an action start (TESActionData::Process) of 0x{} was asked while his strict "
                                 "order is live (first of the session; principle 5).", Hex(fid));
                } catch (...) {
                }
            }
            APMF_API::Handle h = APMF_API::kInvalidHandle;
            Entry* const     e = Travelling(fid, h);
            if (!e) return false;
            const ActionAsk ask = AskOf(a_d, actor);
            const HandsNow  hands{ e->rangedWeapon.load(std::memory_order_relaxed), e->rightMelee.load(std::memory_order_relaxed),
                                   e->leftMelee.load(std::memory_order_relaxed) };
            if (!MeleeStart(ask, hands) || !Outranks(fid, h)) return false;
            e->refused.fetch_add(1, std::memory_order_relaxed);
            g_chain.fetch_add(1, std::memory_order_relaxed);
            try {
                if (apmf::facetattr::LineDue(apmf::sources::Facet::kCombatAction, fid, 24u << 8 | 6u)) {
                    const auto* st    = actor->AsActorState();
                    const auto  state = st ? static_cast<std::uint32_t>(st->GetAttackState()) : 0u;
                    const char* ev    = a_d->animEvent.data();
                    spdlog::info("[move] 0x{} NEXT SWING REFUSED at its start (event '{}', action 0x{}, attack state {}: {}): he travels "
                                 "under strict order h={}; nothing was played, the swing he is in is not cut. At most once per 5 s "
                                 "per actor.", Hex(fid), ev && *ev ? ev : "-", Hex(a_d->action ? a_d->action->GetFormID() : 0), state,
                                 state >= 1 && state <= 6 ? "a chain, he is in a swing" : "he is in no swing", h);
                }
            } catch (...) {
            }
            return true;
        }

        // Any thread. One relaxed load while no strict order is live. A refusal never asks the engine (asking IS the start);
        // everything else is the next layer's own answer, untouched.
        bool ProcessThunk(RE::TESActionData* a_d) {
            if (a_d && AnyStrict() && RefuseStart(a_d)) return false;
            return reinterpret_cast<Process_t>(g_origProcess)(a_d);
        }
    }

    void SuppressInstall() {
        if (g_chainOn.load(std::memory_order_relaxed)) return;
        const auto no = [](const char* a_why) {
            spdlog::error("[move] swing-chain seat NOT installed -- {}. Strict orders are served, but a swing chain that is already "
                          "running (a combo framework) goes on past them. Report this line.", a_why);
        };
        const std::uintptr_t vt = REL::Relocation<std::uintptr_t>{ RE::VTABLE_TESActionData[0] }.address();
        if (!allowance::SeatVerified(vt, "CombatMove.TESActionData (the swing-chain seat)") ||
            !allowance::SeatVerified(REL::Relocation<std::uintptr_t>{ RELOCATION_ID(10878, 13894) }.address(),
                                     "CombatMove.BGSDefaultObjectManager.GetSingleton (the swing-chain seat)"))
            return no("the address self-check refused a row (listed above)");
        // Slot 5 is the engine's `mov rdx,rcx; mov rcx,[mediator]; jmp` on 1.6.1170 (0x77AD30), 1.6.1179 (0x77CF60), 1.7.104
        // (0x78DB80) and 1.5.97 (0x6E6120). Another module's hook there is chained; the game's own code that does not start
        // like this is not the function that was read: refused.
        constexpr std::array<std::uint8_t, 6> kHead{ 0x48, 0x8B, 0xD1, 0x48, 0x8B, 0x0D };
        constexpr std::size_t                 kSlotProcess = 5;
        g_origProcess      = *reinterpret_cast<const std::uintptr_t*>(vt + sizeof(void*) * kSlotProcess);
        const auto text    = REL::Module::get().segment(REL::Segment::textx);
        const bool inGame  = g_origProcess >= text.address() && g_origProcess + 32 < text.address() + text.size();
        if (inGame && !std::equal(kHead.begin(), kHead.end(), reinterpret_cast<const std::uint8_t*>(g_origProcess)))
            return no("slot 5 of the TESActionData vtable does not hold the function that was read");
        auto* const dobj = RE::BGSDefaultObjectManager::GetSingleton();
        constexpr std::array<RE::DEFAULT_OBJECT, 6> kActions{
            RE::DEFAULT_OBJECT::kActionRightAttack,      RE::DEFAULT_OBJECT::kActionRightPowerAttack,
            RE::DEFAULT_OBJECT::kActionDualAttack,       RE::DEFAULT_OBJECT::kActionDualPowerAttack,
            RE::DEFAULT_OBJECT::kActionLeftAttack,       RE::DEFAULT_OBJECT::kActionLeftPowerAttack };
        for (std::size_t i = 0; i < kActions.size(); ++i) {
            RE::TESForm* const f = dobj ? dobj->GetObject(kActions[i]) : nullptr;
            g_attackAction[i]    = f ? f->As<RE::BGSAction>() : nullptr;
        }
        if (!g_attackAction[0]) return no("the Right Attack action default object did not resolve to a BGSAction");
        std::unordered_map<std::uintptr_t, std::uintptr_t> o;
        const std::array<REL::VariantID, 1>                one{ RE::VTABLE_TESActionData[0] };
        if (allowance::InstallOnVtables(one, kSlotProcess, &ProcessThunk, nullptr, "ch.7 swing chain (strict order)", o) != 1)
            return no("the vtable write was refused (listed above)");
        g_chainOn.store(true, std::memory_order_release);
        const auto base = REL::Module::get().base();
        spdlog::info("[move] swing-chain seat on TESActionData::Process (slot 5), vtable RVA 0x{:X}, chaining over 0x{:X}{}: while a "
                     "strict order travels, the next swing of a running chain is refused at its start; attack actions {} {} {} {} {} {}.",
                     vt - base, g_origProcess - base, inGame ? "" : " (not the game's own function: another module's hook, chained)",
                     g_attackAction[0] != nullptr, g_attackAction[1] != nullptr, g_attackAction[2] != nullptr,
                     g_attackAction[3] != nullptr, g_attackAction[4] != nullptr, g_attackAction[5] != nullptr);
    }

    void SuppressReset() {
        for (auto& e : g_e) e.active.store(false, std::memory_order_relaxed);
    }

    void SuppressHeartbeat() {
        spdlog::info("[move] heartbeat, attacks while travelling: leaves refused {}, swings refused at their start {} (chain seat {}, "
                     "asked {}), ch.31 moves refused {}, allowed again blocked {} / timeout {}, stood by priority {}, table full {}.",
                     g_refused.load(), g_chain.load(), g_chainOn.load() ? "on" : "ABSENT", g_asked.load(), g_moves.load(), g_stalls.load(), g_legs.load(),
                     g_stood.load(), g_full.load());
    }

}
