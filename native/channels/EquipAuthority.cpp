#include "PCH.h"
#include "core/Log.h"
#include "core/Registry.h"
#include "core/ControlMap.h"
#include "core/MainThread.h"
#include "core/EquipSink.h"
#include "core/EquipGate.h"   // bound-bow plan 1.3: ProductAdmission (the same client's cast product in a hand)
#include "core/Clock.h"
#include "core/Sources.h"

#include <algorithm>

// ============================================================================
// Channel 17 -- EQUIP AUTHORITY (kIntent_EquipAuthority, ABI v7). The ENGINE-
// EQUIP facet taken WHOLE (marth 2026-09-15: "a command is sent to APMF with what
// to equip and that is enforced until overridden"; Docs/INVARIANTS.md #17a).
//
// THE SHAPE. A claim here is a STANDING authority over what the actor wears: no
// TTL, ended only by Release (or the losing side of arbitration). The claim
// alone changes nothing. The client then DECLARES the worn set with
// APMF_API_v7::SetEquipSet (base FormIDs, bounded by kMaxEquipSet) or, from ABI
// v8, APMF_API_v8::SetEquipSetEx (the same forms, each with a HAND: an
// APMF_API::EquipSlot; v7's call is v8's with every slot Default), and from
// that declaration on the facet has two halves:
//   DENY   -- core/EquipSink.cpp, the #17a call-site seat at the one worker every
//             engine equip funnels through, refuses every engine equip of an
//             off-set item on this actor (observe-only logs `would-deny`
//             instead; Papyrus/console are ranked like any source since
//             ClickUp 86e3q082a step 2).
//   EQUIP  -- THIS file: on each applied declaration for the OWNING claim, one
//             main-thread pass equips every declared item the actor is not
//             already wearing, through ActorEquipManager::EquipObject (queued,
//             not forced, sounds on) inside the seat's TLS bracket so the seat
//             lets it through and logs it as APMF's own (`tls=1`).
// The engine's own worker displaces whatever occupies a declared item's slot, the
// ordinary way. No re-assert loop follows (INVARIANTS #0): the seat is what keeps
// the engine from undoing the set.
//
// THE ONE UNEQUIP (2026-10-13, ClickUp 86e3pyhxv; marth on a worn item in a denied
// category: "Yes, unequip it"; this REPLACES the old "APMF never unequips" contract).
// An item the actor is WEARING that competes for a category the claim DENIES
// (equipsink::DeclaredSetVerdict's `blacked`, the same verdict the seat applies) is
// removed by this same pass, through ActorEquipManager::UnequipObject (queued, not
// forced, main thread, never a 3D reset). Field 2026-10-13: Jesper loaded already
// wearing a shield his client had denied, and the seat only refuses NEW equips, so it
// stayed on his arm. Only DENIED categories: an off-set item in an OWNED category is
// displaced by the declared item's own equip, as before. Observe-only (INI opt-in or
// the claim's bit) logs `would-unequip` and removes nothing. Each removal is logged.
// It runs on every declaration event (a scope change included), in or out of combat,
// and with or without a declared set (a deny-only scope with count 0 still unequips).
//
// THE HAND (ABI v8, 2026-09-15). A slot-less EquipObject of a one-hander lands
// in the RIGHT hand and evicts the main-hand weapon (MFO measured it), so the
// v7 form could never dual-wield and a declared off-hand dagger displaced the
// declared sword. A v8 entry names the hand: kEquipSlot_Right / kEquipSlot_Left
// are handed to EquipObject as the engine's own RightHand / LeftHand
// BGSEquipSlot (Skyrim.esm EQUP 0x00013F42 / 0x00013F43, resolved by FormID --
// NOT via BGSDefaultObjectManager::GetObject, whose CommonLib 3.7.0
// IsObjectInitialized reads +0xB80 as a bool* and is broken on 1.6.1170 and a
// fault on 1.5.97; MFO's Loadout.cpp + Docs/ADDRESS-TABLE-2026-09-15.md). "Not
// worn" for a handed entry is "not in THAT hand" (Actor::GetEquippedObject(left)
// compare), so a right-hand sword declared Left is re-equipped left. The same
// form may be declared once per hand (two identical daggers): the pass counts
// the instances it needs per form against the inventory count and skips (logs)
// what the actor does not own enough copies of. kEquipSlot_Default is v7's
// behaviour verbatim: no slot, IsWorn() as the worn test.
//
// THE INSTANCE (ABI v25, 2026-10-14). An entry may name ONE inventory instance by
// its ExtraUniqueID uniqueID (APMF_API::kEquipEntry_HasUid): a gem-socketed ring
// rather than a plain copy of the same base form. For such an entry this pass
// finds the actor's extra data list carrying that uid (in the inventory snapshot;
// the list pointers are the engine's own, CommonLib's GetInventory copies only the
// list of pointers) and hands THAT list to EquipObject as a_extraData, so the
// engine equips exactly that copy and the seat sees it named (in-set). "Not worn"
// is that list not worn: no ExtraWorn / ExtraWornLeft for a Default entry, no
// ExtraWorn (right) / ExtraWornLeft (left) for a handed one. An instance the actor
// does not carry is skipped and logged (`instance-missing`), never substituted by
// another copy. An instance worn in the OTHER hand is skipped and logged
// (`instance-other-hand`): EquipObject returns before its worker for a list that
// is already worn (AE 38894 / 1.7.104 +0x42..+0x56, SE 37938 +0x3b..+0x4f), so
// re-issuing it would do nothing. Entries without a uid are exactly v8 (and count
// copies only among themselves). The DENIED-category unequip does not read the set.
//
// THE GOVERNED TYPES (ABI v8). The seat governs ARMO / WEAP / AMMO / LIGH only;
// every other form type passes it (a potion, food, a scroll, an ingredient, a
// book -- DrinkPotion and the AI's own potion use are never refused). This pass
// applies the SAME set on the equip side: a declared item of any other type is
// skipped and logged, because equipping a potion is drinking it, and a
// re-declaring client would drink one per pass.
//
// THE SCOPE (ABI v9, 2026-09-16). The claim carries two APMF_API::EquipCategory
// masks (SetEquipScope; default {All, 0} == v8): OWNED categories are where the
// declared set is authoritative, DENIED categories are where the actor must not
// equip at all. This pass equips a declared item only when EVERY category it
// competes for is owned and NONE is denied; the rest are skipped and counted
// (`skipped-unowned` / `skipped-denied` on the pass line, the items named once
// per actor and set signature). The category map is ONE function shared with
// the seat -- apmf::equipsink::Categorize -- called here with the DECLARED
// hand's EQUP (nullptr for Default), so a Default-declared one-hander competes
// for both hands and needs both owned. A scope CHANGE on the owner is a
// declaration event (ControlMap fires OnOwnerChanged); an unchanged re-send is
// not. Nothing else changes: still queued, still bracketed (the one unequip, for a
// DENIED category, is described above).
//
// NOT A LOOP, EVEN FROM A TICKING CLIENT (Fable tier-3 on d1aa66b, SEV-3 #3).
// ControlMap fires OnOwnerChanged on EVERY applied declaration (a re-issued
// identical set is the sanctioned "give it back"), so a client that re-sends
// its set every tick (MFO's 133 ms ServiceFollower would) could otherwise turn
// this pass into a #0 re-assert loop built out of client ticks: a full
// GetInventory() walk per tick, and a queued-but-not-yet-applied item reading
// "not worn" on the next pass and being queued AGAIN. Two guards, per actor,
// main-thread state -- the INVENTORY WALK is the real dedupe and ALWAYS runs,
// so a "give it back" re-declaration issued right after a script unequip is
// honoured (Fable round 2 on 123d50e, SEV-3: the 1 s coalesce this had in
// round 1 dropped exactly that case, and any signature-based guard short of
// the walk does the same -- there is none now). The one bound: an item this
// channel issued that still reads not-worn is held for kPendingMaxMs from its
// ORIGINAL issue time (carried across every pass inside that window, then
// retried). What a ticking client gets is one inventory walk per tick and, at
// most, one re-issue per item per 3 s -- logged (the pass line marks an
// identical re-declaration), bounded, never a queue pile-up; not free, and
// INTEGRATION.md says so. A set
// that cannot be worn simultaneously (a two-hander AND a shield) is the client's
// error: the engine displaces one with the other on every pass and the log
// shows it -- declare a wearable set, do not tick.
//
// WHY THIS IS LAWFUL UNDER #0 / #17. #17a condition 4 licenses exactly this
// pair: "the client's declared set is what APMF equips, and the seat is what
// keeps the engine from undoing it". The equip is the client's DECLARED input
// re-issued verbatim (declare->enforce, CLAUDE.md principle 4), never a
// selection APMF made; the deny is engine-answer-first in the only form a sink
// allows (do not call the worker). Release relinquishes (#5a): nothing to undo.
//
// ORDERING (INVARIANTS #20's publish-first rule, on the ENGAGE side). The
// declaration is applied inside ControlMap::Drain on the writer's private copy;
// ControlMap::ApplySetEquipSet calls OnOwnerChanged below while that copy is
// still unpublished. So this channel never equips from inside the callback: it
// posts ONE mainthread hop. Arbiter::OncePerFrame pumps mainthread strictly
// after Drain() returns, i.e. after Publish(), so by the time Enforce() runs the
// seat already reads the NEW set and TryGetEquipSet hands back exactly what the
// engine will be held to. Same thread, same frame, one hop later.
//
// SAVE-SAFETY (INVARIANTS #15). The equips persist in the .ess like any equip;
// the claim and its declaration are RAM-only and drop on kPreLoadGame
// (ReleaseAll). A client re-declares after a load. Nothing here is co-saved,
// nothing is stranded: an actor left wearing the declared set is exactly what
// the client asked for.
// ============================================================================

namespace {

    // Loud, bounded diagnostics: a declaration the framework could not carry out
    // is logged, never masked (CLAUDE.md principle 7). Per-cause counters so a
    // persistent condition logs once, then a count on every 100th recurrence.
    std::atomic<std::uint32_t> g_seatMissing{ 0 };
    std::atomic<std::uint32_t> g_notLoaded{ 0 };

    bool Every100(std::atomic<std::uint32_t>& counter) {
        const auto n = counter.fetch_add(1, std::memory_order_relaxed);
        return n == 0 || (n % 100) == 0;
    }

    // ---- per-actor enforcement memory (MAIN THREAD ONLY: written by Enforce,
    // erased by Release; both run on the writer/main thread). ----
    constexpr std::uint64_t kPendingMaxMs = 3000;   // an issued-not-applied item is held this long from its issue
    struct Issued {
        RE::FormID    form     = 0;
        std::uint8_t  slot     = 0;   // ABI v8: the hand it was issued for (APMF_API::EquipSlot); a hold is per (form, slot, uid)
        std::uint64_t issuedMs = 0;   // the ORIGINAL issue time; carried, never refreshed by a hold
        std::uint16_t uid      = 0;   // ABI v25: the instance it was issued for (0 = none named)
    };
    struct ActorMemory {
        std::uint64_t lastPassMs  = 0;
        std::uint64_t lastSig     = 0;      // FNV-1a over (count, forms+slots in order, owned, denied)
        std::uint64_t lastSkipSig = 0;      // ABI v9: the signature the unowned/denied skip list was last warned for
        std::uint32_t passes      = 0;
        std::vector<Issued> issued;         // forms this channel EquipObject'd and has not yet seen worn
        std::vector<Issued> unequipIssued;  // 2026-10-13: denied-category items this channel UnequipObject'd, not yet seen off
        bool          reservedWarned = false;   // kEquipAuth_DenyUnequip warned once per actor
    };
    std::unordered_map<RE::FormID, ActorMemory> g_memory;

    std::uint64_t SetSignature(const apmf::EquipSetView& set) {
        std::uint64_t h = 1469598103934665603ull;
        auto mix = [&](std::uint32_t v) { h ^= v; h *= 1099511628211ull; };
        mix(set.count);
        for (std::uint32_t i = 0; i < set.count; ++i) { mix(set.forms[i]); mix(set.slots[i]); mix(set.uids[i]); }
        mix(set.owned); mix(set.denied);   // ABI v9: a scope change is a new signature
        mix(set.denyCount);                // ABI v33: so is a per-item deny list change
        for (std::uint32_t i = 0; i < set.denyCount && i < APMF_API::kMaxEquipDeny; ++i) mix(set.denyForms[i]);
        return h;
    }

    // The vanilla hand EQUP FormIDs live in core/EquipSink.h (ONE definition,
    // shared with the seat's category map): 0x13F42 RightHand / 0x13F43 LeftHand.
    using apmf::equipsink::kRightHandEquipSlot;
    using apmf::equipsink::kLeftHandEquipSlot;

    // The seat's governed set, mirrored here (core/EquipSink.cpp IsGovernedType):
    // ARMO / WEAP / AMMO / LIGH. Everything else is not a wearable and is never
    // equipped by this pass (equipping a potion is drinking it).
    bool IsGovernedType(RE::FormType t) {
        return t == RE::FormType::Armor || t == RE::FormType::Weapon ||
               t == RE::FormType::Ammo  || t == RE::FormType::Light;
    }

    const char* SlotName(std::uint8_t slot) {
        switch (slot) {
        case APMF_API::kEquipSlot_Right: return "right";
        case APMF_API::kEquipSlot_Left:  return "left";
        default:                         return "default";
        }
    }

    // PASSIVE READBACK (marth 2026-10-12, LoreRim torch: equipped=1, gone within 0.5 s, nobody could say
    // who removed it). ~kReadbackMs after a handed equip was queued, log whether that hand still holds the
    // item and what it holds now. Observe only: it reads GetEquippedObject and changes nothing. It re-posts
    // itself one frame at a time until due (mainthread::Post is the only road; bounded, one lambda per
    // handed equip for ~1 s), and looks the actor up by id so a freed actor is just "unresolved".
    constexpr std::uint64_t kReadbackMs = 1000;
    void PostReadback(RE::FormID id, RE::FormID form, std::uint8_t slot, std::uint64_t issuedMs) {
        apmf::mainthread::Post([id, form, slot, issuedMs] {
            if (apmf::clock::MonotonicMs() - issuedMs < kReadbackMs) {
                PostReadback(id, form, slot, issuedMs);
                return;
            }
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(id);
            if (!actor || !actor->Is3DLoaded()) {
                spdlog::info("[apmf][equip-auth] readback actor=0x{} {} hand 0x{}: actor not loaded any more, not "
                             "read.", apmf::log::Hex(id), SlotName(slot), apmf::log::Hex(form));
                return;
            }
            const auto* now = actor->GetEquippedObject(/*left*/ slot == APMF_API::kEquipSlot_Left);
            const bool  yes = now && now->GetFormID() == form;
            spdlog::info("[apmf][equip-auth] readback actor=0x{} {} hand, {} ms after the queued equip of 0x{}: "
                         "still in hand: {} (now: {}). Who removed it, if anyone, is not observed yet "
                         "(unequips are not watched in this build).",
                         apmf::log::Hex(id), SlotName(slot), apmf::clock::MonotonicMs() - issuedMs,
                         apmf::log::Hex(form), yes ? "yes" : "no",
                         now ? fmt::format("0x{} '{}'", apmf::log::Hex(now->GetFormID()),
                                           now->GetName() ? now->GetName() : "")
                             : std::string("empty"));
        });
    }

    // THE ONE UNEQUIP (see the banner). MAIN THREAD, inside Enforce, after the seat and the
    // actor checks. Removes every worn item in a category the claim DENIES; returns how many
    // were issued. The candidates: what each HAND holds (a weapon, a shield, a torch; the
    // category read with that hand's EQUP, exactly as the seat reads an equip into it) and
    // every other worn ARMO / AMMO / LIGH in the inventory (no slot, as Categorize reads it).
    // A removal this channel already issued is held kPendingMaxMs (the equip side's guard b).
    std::uint32_t UnequipDenied(RE::FormID id, RE::Actor* actor, RE::ActorEquipManager* mgr,
                                const apmf::EquipSetView& set, ActorMemory& mem, std::uint64_t nowMs,
                                std::uint32_t& wouldUnequip, std::uint32_t& unequipHeld) {
        wouldUnequip = 0;
        unequipHeld  = 0;
        std::erase_if(mem.unequipIssued, [&](const Issued& e) { return nowMs - e.issuedMs >= kPendingMaxMs; });
        // Nothing denied (no category, ABI v33: no item) -> nothing to strip. The player is never touched.
        if ((set.denied == 0 && set.denyCount == 0) || actor->IsPlayerRef()) return 0;

        struct Cand {
            RE::TESBoundObject*     obj;
            const RE::BGSEquipSlot* slot;    // the hand's EQUP for a hand item, nullptr otherwise
            std::uint8_t            hand;    // APMF_API::EquipSlot (Default for a non-hand item)
            std::uint32_t           count;   // how many to unequip (ammo: the worn stack)
        };
        std::vector<Cand> cands;
        const RE::BGSEquipSlot* right = RE::TESForm::LookupByID<RE::BGSEquipSlot>(kRightHandEquipSlot);
        const RE::BGSEquipSlot* left  = RE::TESForm::LookupByID<RE::BGSEquipSlot>(kLeftHandEquipSlot);
        for (const bool isLeft : { false, true }) {
            auto* f = actor->GetEquippedObject(isLeft);
            if (!f || !IsGovernedType(f->GetFormType())) continue;   // a spell in a hand is not this facet
            auto* obj = f->As<RE::TESBoundObject>();
            const RE::BGSEquipSlot* hs = isLeft ? left : right;
            if (!obj || !hs) continue;   // an unresolved hand EQUP: never categorized slot-less
            cands.push_back(Cand{ obj, hs, isLeft ? APMF_API::kEquipSlot_Left : APMF_API::kEquipSlot_Right, 1 });
        }
        auto inv = actor->GetInventory();
        for (auto& [invObj, data] : inv) {
            RE::TESBoundObject* const obj = invObj;   // a plain local: the lambda below captures it
            if (!obj || !data.second || !data.second->IsWorn()) continue;
            const auto t = obj->GetFormType();
            if (t != RE::FormType::Armor && t != RE::FormType::Ammo && t != RE::FormType::Light) continue;   // WEAP: by hand above
            const bool inHandAlready = std::any_of(cands.begin(), cands.end(), [&](const Cand& c) { return c.obj == obj; });
            if (inHandAlready) continue;   // a shield / torch already read with its hand
            const std::uint32_t n = (t == RE::FormType::Ammo && data.first > 0) ? static_cast<std::uint32_t>(data.first) : 1u;
            cands.push_back(Cand{ obj, nullptr, APMF_API::kEquipSlot_Default, n });
        }

        std::uint32_t unequipped = 0;
        std::vector<Issued> held;
        for (const auto& c : cands) {
            const RE::FormID          form     = c.obj->GetFormID();
            const std::uint32_t       competes = apmf::equipsink::Categorize(c.obj, c.slot);
            const auto                dv       = apmf::equipsink::DeclaredSetVerdict(set, form, competes);
            if (!dv.blacked) continue;
            char catBuf[48];
            // Review F1: strip only what the sink would refuse NOW from the source that put it on (the
            // sink's record of a denied-category equip it let STAND), or, with no record, from the
            // Engine. A source the user's sliders rank above the claim keeps its item on.
            apmf::sources::SourceId putOnBy = apmf::sources::kEngineSource;
            bool                    known   = false;
            if (!apmf::equipsink::WornDeniedRefused(set, id, form, competes, putOnBy, known)) {
                spdlog::info("[apmf][equip-auth] actor=0x{} worn 0x{} '{}' ({}) cat={} {} but STAYS: "
                             "the source that put it on ({}{}) outranks the claim on the Equip facet, so the sink let "
                             "that equip stand and the pass does not strip it.",
                             apmf::log::Hex(id), apmf::log::Hex(form), c.obj->GetName() ? c.obj->GetName() : "",
                             SlotName(c.hand), apmf::equipsink::CategoryNames(competes, catBuf, sizeof(catBuf)),
                             dv.itemDenied ? "is a DENIED item (the claim's per-item deny list)" : "is in a DENIED category",
                             apmf::sources::Name(putOnBy), known ? "" : ", assumed: no record");
                continue;
            }
            if (dv.observe) {
                ++wouldUnequip;
                spdlog::info("[apmf][equip-auth] actor=0x{} worn 0x{} '{}' ({}) cat={} {} (denied=0x{}) "
                             "-- would-unequip (observe-only: INI bEquipObserveOnly=1 or the claim's kEquipAuth_ObserveOnly).",
                             apmf::log::Hex(id), apmf::log::Hex(form), c.obj->GetName() ? c.obj->GetName() : "",
                             SlotName(c.hand), apmf::equipsink::CategoryNames(competes, catBuf, sizeof(catBuf)),
                             dv.itemDenied ? "is a DENIED item (the claim's per-item deny list)" : "is in a DENIED category",
                             apmf::log::Hex(set.denied, 2));
                continue;
            }
            if (auto h = std::find_if(mem.unequipIssued.begin(), mem.unequipIssued.end(),
                                      [&](const Issued& e) { return e.form == form && e.slot == c.hand; });
                h != mem.unequipIssued.end()) {
                ++unequipHeld;      // queued inside its hold window and still worn: not issued twice
                held.push_back(*h);
                continue;
            }
            mgr->UnequipObject(actor, c.obj, nullptr, c.count, c.slot, /*queue*/ true, /*force*/ false,
                               /*sounds*/ true, /*applyNow*/ false);
            ++unequipped;
            // Menu "Served": the unequip is the claim's client being served on that item's Equip facet.
            apmf::sources::NoteServedClaim(set.handle, apmf::sources::FacetForEquipCats(competes));
            held.push_back(Issued{ form, c.hand, nowMs });
            spdlog::info("[apmf][equip-auth] actor=0x{} UNEQUIP worn 0x{} '{}' ({}, count {}) cat={}: {} "
                         "(denied=0x{}). Queued through ActorEquipManager::UnequipObject; the item stays in the "
                         "inventory and the seat refuses it coming back.",
                         apmf::log::Hex(id), apmf::log::Hex(form), c.obj->GetName() ? c.obj->GetName() : "",
                         SlotName(c.hand), c.count, apmf::equipsink::CategoryNames(competes, catBuf, sizeof(catBuf)),
                         dv.itemDenied ? "an item the claim DENIES (its per-item deny list)" : "a category the claim DENIES",
                         apmf::log::Hex(set.denied, 2));
        }
        mem.unequipIssued = std::move(held);
        return unequipped;
    }

    // MAIN THREAD, strictly after the publishing Drain (see the banner). Reads the
    // PUBLISHED winning declaration for `id` and equips each declared item the
    // actor is not already wearing. A claim released between the post and the
    // pump simply reads back as "no claim" and enforces nothing.
    void Enforce(RE::FormID id) {
        apmf::EquipSetView set;
        if (!apmf::ControlMap::Get().TryGetEquipSet(id, set)) return;   // claim gone, or lost arbitration
        // No declaration (or cleared) AND nothing denied: nothing to equip, nothing to unequip.
        // A deny-only scope with no declared set still runs the denied-category unequip below.
        if (set.count == 0 && set.denied == 0 && set.denyCount == 0) return;   // ABI v33: a deny list alone runs the unequip

        if (!apmf::equipsink::Installed()) {
            // Without the seat the engine would undo the equip on its next pass;
            // equipping anyway would only LOOK like it worked. Record, do nothing.
            if (Every100(g_seatMissing))
                spdlog::error("[apmf][equip-auth] actor=0x{} declaration of {} item(s) NOT enforced -- the equip "
                              "sink is not installed ([EquipAuthority] bEquipAuthority=0, VR, or site-verify "
                              "refused; see the [apmf][equip-sink] install lines). Recurrence #{}.",
                              apmf::log::Hex(id), set.count, g_seatMissing.load(std::memory_order_relaxed));
            return;
        }

        // NO time-based or signature-based coalescing (Fable round 2 on 123d50e,
        // SEV-3): every declaration WALKS the inventory, because the walk is the
        // only dedupe that sees what the actor actually wears -- an identical set
        // re-issued right after a script unequip must be honoured, and any guard
        // short of the walk (a 1 s window, "same set while issues are in flight")
        // drops exactly that case. The only bound is guard (b) below: an item
        // this channel already queued is not queued again inside its hold window.
        const auto nowMs = apmf::clock::MonotonicMs();
        auto&      mem   = g_memory[id];
        const auto sig   = SetSignature(set);
        // Drop issues past their hold window first, so "held" means fresh.
        std::erase_if(mem.issued, [&](const Issued& e) { return nowMs - e.issuedMs >= kPendingMaxMs; });
        const bool identical = (mem.passes > 0 && sig == mem.lastSig);

        auto* actor = RE::TESForm::LookupByID<RE::Actor>(id);
        if (!actor || !actor->Is3DLoaded()) {
            if (Every100(g_notLoaded))
                spdlog::warn("[apmf][equip-auth] actor=0x{} not loaded (actor {}, 3D {}) -- declaration of {} "
                             "item(s) recorded, equip pass skipped. Re-declare once the actor is loaded. Recurrence #{}.",
                             apmf::log::Hex(id), actor ? "resolved" : "null",
                             (actor && actor->Is3DLoaded()) ? "loaded" : "absent", set.count,
                             g_notLoaded.load(std::memory_order_relaxed));
            return;
        }
        auto* mgr = RE::ActorEquipManager::GetSingleton();
        if (!mgr) {
            spdlog::error("[apmf][equip-auth] actor=0x{} ActorEquipManager singleton is null -- equip pass skipped.",
                          apmf::log::Hex(id));
            return;
        }

        // 2026-10-13: the worn items in a DENIED category come off first (the one unequip).
        std::uint32_t wouldUnequip = 0, unequipHeld = 0;
        const std::uint32_t unequipped = UnequipDenied(id, actor, mgr, set, mem, nowMs, wouldUnequip, unequipHeld);
        if (set.count == 0) {
            spdlog::info("[apmf][equip-auth] actor=0x{} deny-only pass (no declared set): denied=0x{} denied-items={} "
                         "unequipped={} held-in-flight={} would-unequip={}",
                         apmf::log::Hex(id), apmf::log::Hex(set.denied, 2), set.denyCount, unequipped, unequipHeld,
                         wouldUnequip);
            return;
        }

        // The two hand slots, resolved ONCE per pass by FormID (main thread; see
        // the banner for why not BGSDefaultObjectManager::GetObject). Resolved
        // lazily: a Default-only set never looks them up.
        const RE::BGSEquipSlot* handSlot[3] = { nullptr, nullptr, nullptr };   // indexed by APMF_API::EquipSlot
        bool handSlotsResolved = false;
        auto resolveHandSlots = [&] {
            if (handSlotsResolved) return;
            handSlotsResolved = true;
            handSlot[APMF_API::kEquipSlot_Right] = RE::TESForm::LookupByID<RE::BGSEquipSlot>(kRightHandEquipSlot);
            handSlot[APMF_API::kEquipSlot_Left]  = RE::TESForm::LookupByID<RE::BGSEquipSlot>(kLeftHandEquipSlot);
            if (!handSlot[APMF_API::kEquipSlot_Right] || !handSlot[APMF_API::kEquipSlot_Left])
                spdlog::error("[apmf][equip-auth] actor=0x{} the hand EQUP forms did not resolve (RightHand 0x{} -> {}, "
                              "LeftHand 0x{} -> {}) -- every handed entry in this pass is skipped, never equipped slot-less.",
                              apmf::log::Hex(id), apmf::log::Hex(kRightHandEquipSlot),
                              handSlot[APMF_API::kEquipSlot_Right] ? "ok" : "null",
                              apmf::log::Hex(kLeftHandEquipSlot), handSlot[APMF_API::kEquipSlot_Left] ? "ok" : "null");
        };
        // What the actor holds in each hand right now, read once (the pass issues
        // QUEUED equips, so nothing here changes while it runs).
        const RE::TESForm* inHand[3] = { nullptr, actor->GetEquippedObject(/*left*/ false), actor->GetEquippedObject(/*left*/ true) };

        // One inventory snapshot for the whole pass (main thread; the map is a
        // local copy, nothing aliased into the engine).
        auto inv = actor->GetInventory();
        // Guard (b): what this channel issued and has not yet seen worn, each
        // with its ORIGINAL issue time (stale ones were dropped above). A held
        // item is CARRIED into `issuedNow` with that time, so the hold is a real
        // kPendingMaxMs window, not one pass.
        std::vector<Issued> issuedNow;
        std::uint32_t equippedWeapon = 0, equippedArmor = 0;   // per Equip facet, for the menu's Served
        std::uint32_t equipped = 0, worn = 0, missing = 0, unresolved = 0, pending = 0, notGoverned = 0;
        std::uint32_t instMissing = 0, instOtherHand = 0;   // ABI v25: a named instance not carried / worn in the other hand
        std::uint32_t productSkipped = 0;   // bound-bow plan 1.3: the hand holds the same client's cast product
        // ABI v9: declared items this pass will not touch because a category they
        // compete for is not owned, or is denied. Named once per (actor, set
        // signature) below; counted on every pass line.
        std::uint32_t skippedUnowned = 0, skippedDenied = 0;
        std::string   skipNames;
        for (std::uint32_t i = 0; i < set.count; ++i) {
            const RE::FormID   form = set.forms[i];
            const std::uint8_t slot = (set.slots[i] <= APMF_API::kEquipSlot_Left) ? set.slots[i] : APMF_API::kEquipSlot_Default;
            const std::uint16_t uid = set.uids[i];   // ABI v25: the named instance (0 = none)
            if (form == 0) continue;
            // ABI v8: the same form may be declared once per hand. This entry is
            // instance #k of its form (0-based) -- it needs k+1 copies in inventory.
            // ABI v25: only entries naming NO instance count (a named one is its own copy).
            std::uint32_t instance = 0;
            for (std::uint32_t j = 0; j < i; ++j) if (set.forms[j] == form && set.uids[j] == 0) ++instance;
            auto* obj = RE::TESForm::LookupByID<RE::TESBoundObject>(form);
            if (!obj) {
                ++unresolved;
                spdlog::warn("[apmf][equip-auth] actor=0x{} declared 0x{} is not a bound object (unknown form or not "
                             "equippable) -- skipped.", apmf::log::Hex(id), apmf::log::Hex(form));
                continue;
            }
            if (!IsGovernedType(obj->GetFormType())) {
                ++notGoverned;
                spdlog::warn("[apmf][equip-auth] actor=0x{} declared 0x{} '{}' is form type 0x{}, not a governed equip "
                             "type (ARMO/WEAP/AMMO/LIGH) -- skipped (the seat passes this type through; equipping it "
                             "would consume it).",
                             apmf::log::Hex(id), apmf::log::Hex(form), obj->GetName() ? obj->GetName() : "",
                             apmf::log::Hex(static_cast<std::uint32_t>(obj->GetFormType()), 2));
                continue;
            }
            // ABI v9: the categories this entry competes for, with the DECLARED
            // hand's EQUP (the same map the seat runs with the engine's slot). A
            // handed entry needs the EQUP resolved first; if the forms did not
            // resolve the entry is unresolved (logged once above), never
            // categorized slot-less and never equipped slot-less.
            const RE::BGSEquipSlot* declaredSlot = nullptr;
            if (slot != APMF_API::kEquipSlot_Default) {
                resolveHandSlots();
                declaredSlot = handSlot[slot];
                if (!declaredSlot) { ++unresolved; continue; }
            }
            const std::uint32_t competes = apmf::equipsink::Categorize(obj, declaredSlot);
            // ABI v33: a declared item that is also on the per-item deny list is skipped as denied (the deny
            // wins, the shared verdict's `blacked`).
            const bool itemDenied = apmf::equipsink::DeclaredSetVerdict(set, form, competes).itemDenied;
            if ((competes & set.denied) != 0 || itemDenied || (competes & ~set.owned) != 0) {
                const bool denied = (competes & set.denied) != 0 || itemDenied;
                if (denied) ++skippedDenied; else ++skippedUnowned;
                char catBuf[48];
                skipNames += (skipNames.empty() ? "" : ", ");
                skipNames += "0x" + apmf::log::Hex(form) + " '" + (obj->GetName() ? obj->GetName() : "") + "' " +
                             SlotName(slot) + " cat=" + apmf::equipsink::CategoryNames(competes, catBuf, sizeof(catBuf)) +
                             (denied ? " (denied)" : " (unowned)");
                continue;
            }
            auto it = inv.find(obj);
            const std::int32_t invCount = (it == inv.end()) ? 0 : it->second.first;
            if (invCount <= 0) {
                ++missing;
                spdlog::warn("[apmf][equip-auth] actor=0x{} declared 0x{} '{}' is not in the actor's inventory -- "
                             "skipped (APMF never adds items; the seat still holds the declaration).",
                             apmf::log::Hex(id), apmf::log::Hex(form), obj->GetName() ? obj->GetName() : "");
                continue;
            }
            if (uid == 0 && static_cast<std::int32_t>(instance) >= invCount) {
                ++missing;
                spdlog::warn("[apmf][equip-auth] actor=0x{} declared 0x{} '{}' ({} hand) is instance #{} of that form but "
                             "the actor owns {} -- skipped (APMF never adds items).",
                             apmf::log::Hex(id), apmf::log::Hex(form), obj->GetName() ? obj->GetName() : "",
                             SlotName(slot), instance + 1, invCount);
                continue;
            }
            const auto& entry = it->second.second;
            // ABI v25: the named instance's extra data list (the engine's own pointer).
            RE::ExtraDataList* xList = nullptr;
            if (uid != 0) {
                if (entry && entry->extraLists) {
                    for (auto* xl : *entry->extraLists) {
                        if (!xl) continue;
                        const auto* u = xl->GetByType<RE::ExtraUniqueID>();
                        if (u && u->uniqueID == uid) { xList = xl; break; }
                    }
                }
                if (!xList) {
                    ++instMissing;
                    spdlog::warn("[apmf][equip-auth] actor=0x{} declared 0x{} '{}' ({} hand) instance uid 0x{} is not in the "
                                 "actor's inventory ({} cop{} of the form carried, none with that ExtraUniqueID) -- skipped, "
                                 "no other copy substituted (APMF never adds items; the seat still holds the declaration).",
                                 apmf::log::Hex(id), apmf::log::Hex(form), obj->GetName() ? obj->GetName() : "",
                                 SlotName(slot), apmf::log::Hex(uid, 4), invCount, invCount == 1 ? "y" : "ies");
                    continue;
                }
            }
            // Worn test. Default: any worn instance (v7 verbatim). A handed entry:
            // THAT hand holds this form -- the engine's own per-hand read, so a
            // right-hand sword declared Left reads not-worn and is moved.
            // ABI v25, a named instance: THAT list is worn (Default: ExtraWorn or
            // ExtraWornLeft; Right: ExtraWorn; Left: ExtraWornLeft).
            bool isWorn = false;
            if (xList) {
                const bool wornR = xList->HasType(RE::ExtraDataType::kWorn);
                const bool wornL = xList->HasType(RE::ExtraDataType::kWornLeft);
                isWorn = slot == APMF_API::kEquipSlot_Default ? (wornR || wornL)
                       : slot == APMF_API::kEquipSlot_Right   ? wornR
                                                              : wornL;
                if (!isWorn && (wornR || wornL)) {
                    // Worn, in the other hand: EquipObject would return before its worker for a
                    // worn list (see the banner), so issuing it changes nothing. Logged, not issued.
                    ++instOtherHand;
                    spdlog::warn("[apmf][equip-auth] actor=0x{} declared 0x{} '{}' instance uid 0x{} for the {} hand is worn "
                                 "in the {} hand -- not issued (the engine ignores an equip of an already-worn copy). "
                                 "Declare it for the hand it is in, or have it unequipped first.",
                                 apmf::log::Hex(id), apmf::log::Hex(form), obj->GetName() ? obj->GetName() : "",
                                 apmf::log::Hex(uid, 4), SlotName(slot), wornR ? "right" : "left");
                    continue;
                }
            } else {
                isWorn = (slot == APMF_API::kEquipSlot_Default) ? (entry && entry->IsWorn()) : (inHand[slot] == obj);
            }
            if (isWorn) { ++worn; continue; }
            // BOUND-BOW PLAN 1.3: a declared entry of ANY governed type that competes for a hand holding the product of
            // the SAME client's cast claim (live, or its grant while held) is skipped this pass: the client's own conjured
            // weapon is its declared outcome, and this pass is a competing source on that hand too (an equip here puts
            // the sword, shield or torch back and the bound weapon is destroyed). ONE rule (review F3 of 91c0e792: a
            // declared Left shield or torch competes for the Left hand a both-hands bound bow fills, the same reason).
            // `competes` carries a hand bit only for an entry that competes for a hand (a weapon, a shield, a torch),
            // so armor and ammo never reach the test. Not when the product's category or the product itself is denied.
            // Counted, one line per (actor, item).
            if (competes & (APMF_API::kEquipCat_Right | APMF_API::kEquipCat_Left)) {
                const RE::TESForm* productHeld = nullptr;
                apmf::equipgate::ProductWhy pw{};
                for (const std::uint8_t h : { std::uint8_t{ APMF_API::kEquipSlot_Right }, std::uint8_t{ APMF_API::kEquipSlot_Left } }) {
                    const std::uint32_t handCat = h == APMF_API::kEquipSlot_Right ? APMF_API::kEquipCat_Right : APMF_API::kEquipCat_Left;
                    const RE::TESForm*  in      = inHand[h];
                    if (!(competes & handCat) || !in || in == obj) continue;
                    const auto* inObj = in->As<RE::TESBoundObject>();
                    const bool  black = inObj && apmf::equipsink::DeclaredSetVerdict(set, in->GetFormID(),
                                                                                      apmf::equipsink::Categorize(inObj, nullptr)).blacked;
                    pw = apmf::equipgate::ProductAdmission(id, in->GetFormID(), set.handle, black, /*allowGrant*/ true,
                                                           /*heldNow*/ true);
                    if (pw.admit) { productHeld = in; break; }
                }
                if (productHeld) {
                    ++productSkipped;
                    if (apmf::equipgate::ProductSiteFirst(id, productHeld->GetFormID(), 0x17E0u))
                        spdlog::info("[apmf][equip-auth] actor=0x{} declared 0x{} '{}' ({} hand) NOT equipped this pass: the "
                                     "hand holds 0x{} '{}', the product of the same client's cast claim h={} (spell 0x{}, {}). "
                                     "Logged once per (actor, item).",
                                     apmf::log::Hex(id), apmf::log::Hex(form), obj->GetName() ? obj->GetName() : "",
                                     SlotName(slot), apmf::log::Hex(productHeld->GetFormID()),
                                     productHeld->GetName() ? productHeld->GetName() : "", pw.castHandle,
                                     apmf::log::Hex(pw.spell), pw.live ? "live" : "held grant");
                    continue;
                }
            }
            if (auto held = std::find_if(mem.issued.begin(), mem.issued.end(),
                                         [&](const Issued& e) { return e.form == form && e.slot == slot && e.uid == uid; });
                held != mem.issued.end()) {
                // Issued inside the hold window and not yet worn: do not queue a
                // second copy. Carried with its original time; retried once the
                // window elapses.
                ++pending;
                issuedNow.push_back(*held);
                continue;
            }
            // The hand EQUP for the equip call: resolved and null-checked above
            // for a handed entry (never degraded to slot-less); nullptr for Default.
            const RE::BGSEquipSlot* equipSlot = declaredSlot;
            const std::uint32_t     count     = apmf::equipsink::EquipCountFor(actor, obj);   // ammo: the carried stack

            {
                // The bracket is what the seat recognises as "APMF-issued": this
                // equip, and every engine re-entry beneath it, passes with tls>0.
                apmf::equipsink::ApmfEquipScope scope;
                // ABI v25: xList names the declared instance (nullptr for an entry naming none,
                // the v8 call). The seat sees it as EquipData's extra and admits that copy only.
                mgr->EquipObject(actor, obj, xList, count, equipSlot, /*queue*/ true, /*force*/ false,
                                 /*sounds*/ true, /*applyNow*/ false);
            }
            ++equipped;
            ++(apmf::sources::FacetForEquipCats(competes) == apmf::sources::Facet::kEquipArmor ? equippedArmor : equippedWeapon);
            issuedNow.push_back(Issued{ form, slot, nowMs, uid });
            if (slot != APMF_API::kEquipSlot_Default) PostReadback(id, form, slot, nowMs);
            spdlog::info("[apmf][equip-auth] actor=0x{} set={} items -> equip 0x{} '{}' hand={} count={}{}",
                         apmf::log::Hex(id), set.count, apmf::log::Hex(form), obj->GetName() ? obj->GetName() : "",
                         SlotName(slot), count, uid ? " instance uid 0x" + apmf::log::Hex(uid, 4) : std::string());
        }
        mem.lastPassMs = nowMs;
        mem.lastSig    = sig;
        ++mem.passes;
        mem.issued     = std::move(issuedNow);
        // ABI v9: name the skipped entries ONCE per (actor, set signature) -- the
        // channel never sees the handle (it sees the actor and the param), and
        // the signature covers forms, hands AND scope, so a new declaration or a
        // new scope re-names them, an identical re-send does not.
        if ((skippedUnowned || skippedDenied) && sig != mem.lastSkipSig) {
            mem.lastSkipSig = sig;
            spdlog::warn("[apmf][equip-auth] actor=0x{} scope owned=0x{} denied=0x{}: {} declared item(s) NOT equipped "
                         "by this pass -- a category they compete for is unowned ({}) or denied ({}). The seat still "
                         "holds the set in the owned categories; declare the hand with SetEquipSetEx, or widen the "
                         "scope, if these were meant to be worn. Items: {}",
                         apmf::log::Hex(id), apmf::log::Hex(set.owned, 2), apmf::log::Hex(set.denied, 2),
                         skippedUnowned + skippedDenied, skippedUnowned, skippedDenied, skipNames);
        }
        spdlog::info("[apmf][equip-auth] actor=0x{} enforce pass #{}{}: set={} owned=0x{} denied=0x{} equipped={} already-worn={} "
                     "held-in-flight={} not-in-inventory={} instance-missing={} instance-other-hand={} unresolved={} "
                     "not-governed={} skipped-unowned={} skipped-denied={} unequipped-denied={} unequip-held={} would-unequip={} "
                     "skipped-own-product={} product-hold-refused={} (every actor, since the game started)",
                     apmf::log::Hex(id), mem.passes, identical ? " (identical re-declaration)" : "",
                     set.count, apmf::log::Hex(set.owned, 2), apmf::log::Hex(set.denied, 2),
                     equipped, worn, pending, missing, instMissing, instOtherHand, unresolved, notGoverned, skippedUnowned,
                     skippedDenied, unequipped, unequipHeld, wouldUnequip, productSkipped, apmf::equipgate::HoldRefusals());
        // Menu "Served": the claim's client had >0 items equipped for it by this pass, credited to the Equip
        // facet each item belongs to (weapons / shields / torches / ammo: EquipWeapon; armor: EquipArmor).
        if (equippedWeapon > 0) apmf::sources::NoteServedClaim(set.handle, apmf::sources::Facet::kEquipWeapon);
        if (equippedArmor > 0) apmf::sources::NoteServedClaim(set.handle, apmf::sources::Facet::kEquipArmor);
    }

    void PostEnforce(RE::FormID id) {
        apmf::mainthread::Post([id] { Enforce(id); });
    }

    // Once per actor (the channel sees the actor and the param, never the handle;
    // SEV-5 #11): a declaration-per-tick client would otherwise print this on
    // every pass. Reset by Release, so a fresh claim after a release warns again.
    void RefuseReservedBits(RE::FormID id, const APMF_API::APMF_Param& param) {
        const auto flags = static_cast<std::uint32_t>(param.ival);
        if (!(flags & APMF_API::kEquipAuth_DenyUnequip)) return;
        auto& mem = g_memory[id];
        if (mem.reservedWarned) return;
        mem.reservedWarned = true;
        spdlog::warn("[ch.17] 0x{} claim carries kEquipAuth_DenyUnequip -- RESERVED in this ABI, refused and "
                     "ignored: unequips are not seated. The rest of the claim stands. (Logged once per actor.)",
                     apmf::log::Hex(id));
    }

    class EquipAuthorityChannel final : public apmf::Channel {
    public:
        const char*      Name() const override { return "equip-authority"; }
        int              ChannelNo() const override { return 17; }
        APMF_API::Intent ServesIntent() const override { return APMF_API::kIntent_EquipAuthority; }
        // No test hotkey: a claim with no declaration does nothing, and the test
        // surface has no way to declare a set. The client API is the only path.

        void Engage(RE::FormID id, RE::Actor* /*actor*/, const APMF_API::APMF_Param& param) override {
            RefuseReservedBits(id, param);
            spdlog::info("[ch.17] 0x{} equip authority CLAIMED (flags 0x{}) -- standing, no TTL. Nothing is "
                         "enforced until the client declares a worn set (SetEquipSet, ABI v7).",
                         apmf::log::Hex(id), apmf::log::Hex(static_cast<std::uint32_t>(param.ival), 0));
            // A fresh claim has no declaration; the hop below is a no-op today but
            // keeps Engage and OnOwnerChanged symmetric (a re-request after Release
            // that somehow carried state would be enforced, never silently held).
            PostEnforce(id);
        }

        // Fired by ControlMap for: a new winner on this channel (its own declared
        // set becomes the effective one), a Repoint of the owner (flags changed),
        // and EVERY applied SetEquipSet on the owning claim (ApplySetEquipSet).
        // Each is a declaration event -> one enforcement hop after Publish.
        void OnOwnerChanged(RE::FormID id, RE::Actor* /*actor*/, const APMF_API::APMF_Param& param) override {
            RefuseReservedBits(id, param);
            spdlog::info("[ch.17] 0x{} equip authority declaration/owner changed (flags 0x{}) -- enforcement hop posted.",
                         apmf::log::Hex(id), apmf::log::Hex(static_cast<std::uint32_t>(param.ival), 0));
            PostEnforce(id);
        }

        void Release(RE::FormID id, RE::Actor* /*actor*/) override {
            // Relinquish (INVARIANTS #5a): the seat stops refusing the instant the
            // cleared claim publishes. Nothing is unequipped here and nothing is undone:
            // an item taken off for a DENIED category stays in the inventory, and the
            // engine re-arms the actor its own way once no claim refuses it.
            spdlog::info("[ch.17] 0x{} equip authority released -- the engine owns the worn set again; "
                         "nothing is unequipped or re-equipped by the release.", apmf::log::Hex(id));
            g_memory.erase(id);   // main thread (Release runs inside Drain/ReleaseAll)
        }
        // No Tick: the deny lives entirely in the seat (INVARIANTS #1), the equip
        // fires once per declaration (#0: no re-assert loop).
    };

}

APMF_REGISTER_CHANNEL(EquipAuthorityChannel);
