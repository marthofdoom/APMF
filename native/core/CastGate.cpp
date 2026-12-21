#include "PCH.h"
#include "core/Log.h"
#include "core/Clock.h"
#include "core/Allowance.h"
#include "core/CastGate.h"
#include "core/CastObserve.h"   // NoteCheckCast (castobs channel end / interrupt attribution)
#include "core/CastGuard.h"     // ch.25 kIntent_CastGuard (ABI v21): line of fire + channel bound
#include "core/WeaponEnchant.h" // a weapon's on-hit enchantment is not a cast (IsOnHit)
#include "core/FacetAttribution.h"   // Harbinger 1b: the refusal ranked against the answer's source

// ============================================================================
// T2c -- CheckCast, the HARD pre-charge cast gate. Docs/ALLOWANCE-TEMPLATE.md
// §3/§7: the primary cast allowance, and the first template instance built --
// "solves the 3-cycle cast saga as the first template instance".
//
// Hooks MagicCaster::CheckCast (vtable slot 0x0A) on VTABLE_ActorMagicCaster[0]
// ONLY. ActorMagicCaster's other two vtable entries ([1] the
// SimpleAnimationGraphManagerHolder sub-object, [2] the
// BSTEventSink<BSAnimationGraphEvent> sub-object) are BASE-SUBOBJECT vtables of
// the SAME class at different sub-offsets, not separate casters -- patching them
// would clobber unrelated engine vtables. This is the identical symbol and the
// identical lesson MFO's own CasterConsent.cpp already documents (a caster
// deliberates through ALL its concrete CombatMagicCaster* categories, but
// CheckCast itself is declared once on MagicCaster and every caster resolves it
// through this one vtable slot 0).
//
// CheckCast fires BOTH in and out of combat (unlike the advisory
// CombatMagicCaster::CheckStartCast) and is, per field evidence (MFO
// CasterConsent.cpp / marth's deck), the gate that actually stops a spell from
// charging -- CheckStartCast alone leaks (a denied spell still fired). It is
// the ONE mechanism every ch.8 casting-select claim now rides: a follower with
// a live claim may only charge the claimed spell -- every other spell is
// denied at the gate, so the AI's own deliberation converges on the claim with
// no re-assert, no force, full animation. See channels/CastingSelect.cpp: ch.8
// itself still makes no engine write (still arbitration-only, the client
// selects+fires); THIS hook is what makes that claim a real allowance.
//
// PER-HAND (2026-09-0x, INVARIANTS #18): `a_this` is already a per-hand object
// (RE::Actor stores one MagicCaster per RE::MagicSystem::CastingSource), so this
// is the ONE T2 seat that can resolve a real hand for free via
// MagicCaster::GetCastingSource() (vtable slot 0x15, publicly declared on
// MagicCaster -- RE/M/MagicCaster.h). See Allowance::AllowedCastForHand.
// ============================================================================

namespace apmf::castgate {

    namespace {

        using CheckCast_t = bool (*)(RE::MagicCaster*, RE::MagicItem*, bool, float*,
                                     RE::MagicSystem::CannotCastReason*, bool);

        // Originals keyed by vtable runtime address -- one entry today
        // (ActorMagicCaster[0]), but the map (not a single pointer) keeps this
        // symmetric with EquipGate.cpp / the template's general shape.
        std::unordered_map<std::uintptr_t, std::uintptr_t> g_orig;
        std::atomic<bool> g_installed{ false };
        std::atomic<bool> g_hooked{ false };   // the thunk is written on >= 1 vtable (Installed())

        // ---- F6 (2026-09-06): MAKE THE CAST DENY OBSERVABLE -------------------
        // This gate had NO per-decision log at all -- only the install line -- so
        // the completeness of the cast deny could not be observed from APMF.log.
        // The 2026-09-06 deny audit had to record its own P1 row as "DENIED (code)
        // / UNOBSERVED (log)": correct by reading, never once seen executing. That
        // is precisely the trap CLAUDE.md principle 5 exists for (five seats were
        // built on a caster the engine never runs), so the deny now says so.
        //
        // Throttled, not per-frame: the SAME idiom core/CastClassify.cpp uses --
        // one leaf mutex, a (actor << 32 | subject) key, and the 1500 ms cadence
        // every other seat in this codebase logs at. Keying on the pair means a
        // burst that denies several DIFFERENT spells for one actor reports each of
        // them once, while the same spell re-deliberated inside the window is
        // suppressed. Combat-thread traffic; the lock is never held across a call
        // into the engine.
        constexpr std::uint64_t kLogThrottleMs = 1500;

        std::mutex                                       g_rlMx;
        std::unordered_map<std::uint64_t, std::uint64_t> g_lastDenyLogMs;

        // The instant-caster ADMIT line (INVARIANTS #18 amendment, 2026-09-29) keeps its own
        // table on the same lock, so a deny and an admit for one (actor, spell) never
        // suppress each other.
        std::unordered_map<std::uint64_t, std::uint64_t> g_lastAdmitLogMs;

        bool LogDue(std::unordered_map<std::uint64_t, std::uint64_t>& a_table, RE::FormID a_actor,
                    RE::FormID a_subject) {
            const auto now = apmf::clock::MonotonicMs();
            const auto key = (static_cast<std::uint64_t>(a_actor) << 32) | static_cast<std::uint64_t>(a_subject);
            std::scoped_lock lk(g_rlMx);
            auto& last = a_table[key];
            if (now - last < kLogThrottleMs) return false;
            last = now;
            return true;
        }

        bool DenyLogDue(RE::FormID a_actor, RE::FormID a_subject) {
            return LogDue(g_lastDenyLogMs, a_actor, a_subject);
        }

        bool AdmitLogDue(RE::FormID a_actor, RE::FormID a_subject) {
            return LogDue(g_lastAdmitLogMs, a_actor, a_subject);
        }

        const char* SourceName(RE::MagicSystem::CastingSource a_src) {
            switch (a_src) {
                case RE::MagicSystem::CastingSource::kLeftHand:  return "left";
                case RE::MagicSystem::CastingSource::kRightHand: return "right";
                case RE::MagicSystem::CastingSource::kOther:     return "other";
                case RE::MagicSystem::CastingSource::kInstant:   return "instant";
                default:                                         return "unknown";
            }
        }

        // ---- WEAPON ENCHANTMENTS (2026-11-24, plan 7(a)) ---------------------------------
        // The engine's own read of an equipped entry's enchantment (base form, else the FIRST extra
        // list: the instance enchantments, the FF ids), called with the entry the on-hit road itself
        // is using. Disassembled, not declared: AE 0x2249A0 / SE 0x1D7F10 / 1.7.104 0x22A290, rcx =
        // entry, returns the form, reads only. nullptr = the self-check refused it (Install logs it).
        using GetEnchantment_t = RE::EnchantmentItem* (*)(const RE::InventoryEntryData*);
        std::atomic<GetEnchantment_t> g_getEnchantment{ nullptr };
        std::atomic<std::uint64_t>    g_enchPassed{ 0 };   // passes since load, all actors
        std::unordered_map<std::uint64_t, std::uint64_t> g_lastEnchLogMs;   // under g_rlMx

        // The process reads below are the engine's equipped-form getters (process +0xF0 left / +0xF8 right: AE
        // 0x6D88F0, 0x6D8900 / SE 0x645E60, 0x645E70 / 1.7.104 0x6EB4A0, 0x6EB4B0), its equipped-entry getter
        // (AE 0x70DB20 / SE 0x67A3E0 / 1.7.104 0x720660, byte-identical) and its weapon-type byte (WEAP + 0x19D on all three).
        static_assert(offsetof(RE::AIProcess, middleHigh) == 0x08);
        static_assert(offsetof(RE::AIProcess, equippedObjects) == 0xF0);
        static_assert(offsetof(RE::MiddleHighProcessData, leftHand) == 0x220);
        static_assert(offsetof(RE::MiddleHighProcessData, rightHand) == 0x260);
        static_assert(offsetof(RE::InventoryEntryData, object) == 0x00);
        static_assert(offsetof(RE::TESObjectWEAP, weaponData) + offsetof(RE::TESObjectWEAP::Data, animationType) == 0x19D);

        bool IsWeaponOnHit(RE::Actor* a_actor, const RE::MagicItem* a_form, allowance::Hand a_hand) {
            if (!a_form || a_hand == allowance::Hand::kUnknown || a_form->GetFormType() != RE::FormType::Enchantment)
                return false;
            const auto getEnch = g_getEnchantment.load(std::memory_order_acquire);
            if (!getEnch) return false;
            // The hand's FORM first (a form is never freed): a staff cast asks this slot too, on a thread that does
            // not own the entry, so a staff (or no weapon) is answered without touching the entry.
            const bool left = a_hand == allowance::Hand::kLeft;
            auto*      obj  = a_actor->GetEquippedObject(left);
            weaponenchant::Hand h;
            h.handCaster = true;
            h.isEnchant  = true;
            h.isWeapon   = obj && obj->GetFormType() == RE::FormType::Weapon;
            h.isStaff    = h.isWeapon && static_cast<const RE::TESObjectWEAP*>(obj)->IsStaff();
            h.form       = reinterpret_cast<std::uintptr_t>(a_form);
            if (!weaponenchant::NeedsEntry(h)) return false;
            const auto* entry = a_actor->GetEquippedEntryData(left);
            if (!entry || entry->object != obj) return false;   // the entry must hold the weapon just tested
            h.weaponEnch = reinterpret_cast<std::uintptr_t>(static_cast<RE::MagicItem*>(getEnch(entry)));
            return weaponenchant::IsOnHit(h);
        }

        bool CheckCastThunk(RE::MagicCaster* a_this, RE::MagicItem* a_spell, bool a_dual,
                            float* a_cost, RE::MagicSystem::CannotCastReason* a_reason,
                            bool a_useBase) {
            // Recover the original for THIS vtable. A foreign object (this
            // thunk reached on a vtable we never installed on) gets the benign
            // default: allow, and touch nothing else on `a_this`.
            const auto vt  = *reinterpret_cast<std::uintptr_t*>(a_this);
            const auto oit = g_orig.find(vt);
            if (oit == g_orig.end()) return true;
            const auto orig = reinterpret_cast<CheckCast_t>(oit->second);

            // Let the engine answer FIRST -- the template's core rule. If the
            // engine itself already says no, there is nothing to own.
            const bool engineSays = orig(a_this, a_spell, a_dual, a_cost, a_reason, a_useBase);
            if (!engineSays) {
                // castobs channel end / interrupt attribution (2026-10-06): the engine's own NO
                // on a WATCHED actor (a running channel is re-checked here every tick and
                // interrupted on NO, INVARIANTS #18). Observe only; the answer is the engine's.
                if (apmf::castobserve::AnyWatched()) {
                    if (auto* who = a_this->GetCasterAsActor())
                        apmf::castobserve::NoteCheckCast(who->GetFormID(), static_cast<int>(a_this->GetCastingSource()),
                                                         a_spell ? a_spell->GetFormID() : 0,
                                                         a_reason ? static_cast<std::uint32_t>(*a_reason) : 0xFFu, false);
                }
                return false;
            }

            // Resolve the deliberating actor via the object's OWN (unhooked)
            // vtable slot 0x0C (MagicCaster::GetCasterAsActor) -- an ordinary
            // virtual call, safe because only slot 0x0A was patched.
            auto* actor = a_this->GetCasterAsActor();
            if (!actor) return engineSays;
            const auto fid         = actor->GetFormID();
            const auto subjectForm = a_spell ? a_spell->GetFormID() : 0;

            // Per-hand deny (INVARIANTS #18): `a_this` IS the hand-specific caster --
            // RE::Actor keeps a SEPARATE MagicCaster per casting source (left/right/
            // other/instant), and MagicCaster::GetCastingSource() (vtable slot 0x15,
            // declared on MagicCaster itself, an ordinary unhooked virtual call, same
            // safety as GetCasterAsActor above) reports exactly which one THIS
            // deliberation is for. kOther (the voice caster) and kInstant are the two
            // NON-HAND casters and resolve to kUnknown.
            const auto src = a_this->GetCastingSource();
            const auto callerHand =
                (src == RE::MagicSystem::CastingSource::kLeftHand)  ? allowance::Hand::kLeft  :
                (src == RE::MagicSystem::CastingSource::kRightHand) ? allowance::Hand::kRight :
                                                                       allowance::Hand::kUnknown;
            const bool handCaster    = (callerHand != allowance::Hand::kUnknown);
            const bool instantCaster = (src == RE::MagicSystem::CastingSource::kInstant);

            // ---- ch.25 CAST GUARD (ABI v21, core/CastGuard.h) -- HAND casters only, and AHEAD of
            // the H1 positive override below, so a claim-driven offensive cast is held by the line of
            // fire too (the channel bound admits a claim-named spell itself). Consulted here at the
            // start (RequestCastImpl), the release (StartCastImpl) and every channel tick (UpdateImpl).
            // A WEAPON HIT'S ENCHANTMENT IS SKIPPED (onHit): nothing is launched, so a line of fire answers
            // nothing, and the hit has already landed. Read ONCE for the guard and the allow-list below.
            const bool onHit = handCaster && IsWeaponOnHit(actor, a_spell, callerHand);
            if (handCaster && !onHit && apmf::castguard::DenyCheckCast(actor, fid, a_spell, callerHand, a_dual)) {
                if (a_reason) *a_reason = RE::MagicSystem::CannotCastReason::kMultipleCast;
                apmf::castobserve::NoteCheckCast(fid, static_cast<int>(src), subjectForm,
                                                 static_cast<std::uint32_t>(RE::MagicSystem::CannotCastReason::kMultipleCast),
                                                 true);
                return false;
            }

            // ---- H1 (2026-09-05 drive-chain review): APMF's OWN driven form
            // OVERRIDES the ch.8 narrow, it is not co-required with it. ----
            //
            // The blocker this fixes: a ch.8 kIntent_SelectSpell claim carries
            // `claim.form == the ORIGINAL spell`. As soon as APMF's own executor
            // mints a delivery-flip PROXY (a heal-an-ally cast, where the source
            // spell's delivery is kSelf), the caster deliberates on the PROXY
            // FormID -- a form the ch.8 claim never names -- so the ch.8 test below
            // returned FALSE and, because the two were AND-ed, vetoed the ch.8b
            // allowance that was correctly permitting spell||proxy all along.
            // (Historically that denied APMF's OWN driven cast with kMultipleCast, so
            // every PROXIED cast could never charge while un-proxied ones animated
            // fine -- the exact asymmetry the field saw. The drive is retired, but the
            // rule outlives it: with the engine seats, the AI ITSELF charges the proxy
            // through this same hook, so admitting the claim's proxy here is now what
            // lets the NPC's own cast get off the ground at all.)
            //
            // The override is deliberately NARROW: `CastClaimNamesForHand` is the
            // strict POSITIVE form (a kIntent_Cast claim must actually STAND, on
            // THIS hand, naming THIS exact spell-or-proxy). It never fires when
            // there is no cast claim, when the claim is degenerate, when it belongs
            // to the other hand, or for any other form -- so ch.8 keeps denying
            // everything it denied before. And this still only ever lets the
            // ENGINE's own answer stand (`engineSays`); APMF never invents a YES.
            //
            // Read the ch.8b answer ONCE and reuse it below (it was previously
            // evaluated twice, once in each branch). Same predicate, same inputs;
            // one read also means both branches necessarily agree with each other
            // and with the deny line's own report of why.
            //
            // ---- THE INSTANT CASTER IS NOT GOVERNED BY ch.8b (INVARIANTS #18 amendment,
            // 2026-09-29, fix/apmf-cast-instant-caster). A kIntent_Cast claim (driving or
            // deny-only) occupies a HAND; the hand casters read it per hand. The INSTANT
            // caster is decoupled from the hands (CheckCast AE 34145 / SE 33364 lets an
            // instant cast block a hand only through kMultipleCast for the Invisibility
            // archetype), so no cast claim governs it: it answers to the ch.8 allow-list
            // alone (below). Before this amendment it fell through to the ACTOR-WIDE ch.8b
            // floor, so a claim on ONE hand refused the claimant's own direct casts, the
            // AI's potions, and a running instant-caster concentration channel (the engine
            // re-runs CheckCast on every channel tick and interrupts on NO: AE 34407 / SE
            // 33629) -- the 2026-09-21 and 2026-09-28 `hand=?` denies.
            // The VOICE caster (kOther: shouts, powers) STAYS on the actor-wide floor
            // (review F1, DECIDED): it is interlocked with the hands. While it holds a
            // spell, CheckCast on a HAND caster returns kCastWhileShouting (the busy mask
            // over magicCasters[0..3], AE 0x6C3D60), so an unclaimed shout blocks the
            // claimed hand from STARTING -- a real path into the claimed facet, closed by
            // denying it here. Docs/DENY-COMPLETENESS-AUDIT.md "Non-hand casters".
            const bool castAllows = instantCaster ? true : allowance::AllowedCastForHand(fid, subjectForm, callerHand);
            if (castAllows && allowance::CastClaimNamesForHand(fid, subjectForm, callerHand))
                return engineSays;

            // ch.8 (cast-select exclusivity) AND ch.8b (cast-execution exclusivity)
            // must BOTH pass (design.md §3.5). ch.8 narrows the AI to its selected
            // spell; ch.8b narrows it to the client's executed cast spell/proxy while
            // a kIntent_Cast claim stands -- scoped to the claim's own hand (above),
            // so a single-hand cast claim leaves the OTHER hand's charge decision
            // untouched. Either narrowing to NO denies the charge.
            const bool selectAllows = allowance::Allowed(fid, APMF_API::kIntent_SelectSpell, subjectForm);
            if (selectAllows && castAllows) {
                // Principle 5: make the amendment OBSERVABLE. When the pre-amendment
                // actor-wide read would have refused this instant-caster cast, say that it
                // was admitted and why. Read only on this (already-allowed, instant) path.
                if (instantCaster && !allowance::AllowedCastForHand(fid, subjectForm, allowance::Hand::kUnknown) &&
                    AdmitLogDue(fid, subjectForm)) {
                    spdlog::info("[t2c] 0x{} '{}' CheckCast ADMITTED spell=0x{} '{}' on the {} caster -- a ch.8b "
                                 "cast claim holds a HAND and does not govern the instant caster (INVARIANTS #18 "
                                 "amendment); ch.8 select ALLOW. Before the amendment this was a hand=? deny.",
                                 apmf::log::Hex(fid), actor->GetName() ? actor->GetName() : "?",
                                 apmf::log::Hex(subjectForm),
                                 a_spell && a_spell->GetName() ? a_spell->GetName() : "?", SourceName(src));
                }
                return engineSays;
            }

            // A WEAPON HIT APPLYING ITS ENCHANTMENT IS NOT A CAST. The on-hit road asks the weapon hand's
            // caster this same slot with the enchantment as the form (core/WeaponEnchant.h), so without this
            // every follower with a cast allow-list lost his weapon enchantments. A staff's enchantment is a
            // cast and stays governed. Used only where a claim is about to refuse, so it is never a served
            // claim and it changes no other allow-list answer; the line is its own.
            if (onHit) {
                const auto n = g_enchPassed.fetch_add(1, std::memory_order_relaxed) + 1;
                if (LogDue(g_lastEnchLogMs, fid, subjectForm))
                    spdlog::info("[t2c ench] 0x{} '{}' weapon enchantment 0x{} '{}' hand={} PASSED: a weapon hit, not a "
                                 "cast (ch.8 select {}, ch.8b cast {}); {} passed since load.",
                                 apmf::log::Hex(fid), actor->GetName() ? actor->GetName() : "?",
                                 apmf::log::Hex(subjectForm), a_spell->GetName() ? a_spell->GetName() : "?",
                                 callerHand == allowance::Hand::kLeft ? "L" : "R", selectAllows ? "ALLOW" : "DENY",
                                 castAllows ? "ALLOW" : "DENY", n);
                return engineSays;
            }

            // HARBINGER 1b (cast slice): the YES this would refuse is the answer of the chain below the
            // seat -- the engine, or a module hooked inside 0x0A on this vtable (InsideSource). The
            // refusal stands only when the refusing claim outranks that source on the Cast facet; with
            // both narrowings refusing, the higher-priority claim decides. A source that cannot be
            // named is the degrade rule (allowed + alerted; [UnknownSources] Cast=override restores it).
            // Everything below is inside the try: a throw keeps the claim's answer (the refusal), which is
            // also the default-priority answer.
            bool stands = false;
            try {
                const auto       inside = apmf::facetattr::InsideSource(oit->second);
                APMF_API::Handle h      = APMF_API::kInvalidHandle;
                if (!castAllows) h = apmf::facetattr::CastClaimHandle(fid);
                if (!selectAllows) {
                    const auto sh = apmf::facetattr::SelectClaimHandle(fid);
                    if (castAllows || apmf::sources::ClaimPriority(sh, apmf::sources::Facet::kCast) >
                                          apmf::sources::ClaimPriority(h, apmf::sources::Facet::kCast))
                        h = sh;
                }
                const auto v = apmf::facetattr::Decide(apmf::sources::Facet::kCast, h, inside, fid,
                                                       "CheckCast (0x0A): the answer came through a hook inside the "
                                                       "seat that is in no module");
                stands = !v.enforce;
                if (stands) try {
                    if (apmf::facetattr::LineDue(apmf::sources::Facet::kCast, fid, 0x0A00u | (subjectForm & 0xFFu)))
                        spdlog::info("[t2c] 0x{} CheckCast would deny spell=0x{} (ch.8 select {}, ch.8b cast {}) but "
                                     "{} -- the engine's YES STANDS.",
                                     apmf::log::Hex(fid), apmf::log::Hex(subjectForm), selectAllows ? "ALLOW" : "DENY",
                                     castAllows ? "ALLOW" : "DENY",
                                     apmf::facetattr::WhyStands(apmf::sources::Facet::kCast, v, h));
                } catch (...) {
                }
            } catch (...) {
                stands = false;
            }
            if (stands) return engineSays;

            if (a_reason) *a_reason = RE::MagicSystem::CannotCastReason::kMultipleCast;

            // F6: the deny, observed. Names the actor, the spell it refused, the
            // hand this caster instance is for, and WHICH narrowing said no -- so a
            // log can distinguish "ch.8 select claim" from "ch.8b cast claim (this
            // hand)" without re-deriving it from the claim traffic. Throttled per
            // (actor, spell); nothing else about the decision changes.
            if (DenyLogDue(fid, subjectForm)) {
                // A non-hand caster keeps the literal `hand=?` (existing greps) and names
                // its source; the instant caster's ch.8b column reads n/a because no cast
                // claim governs it (the voice caster's is the actor-wide floor's answer).
                spdlog::info("[t2c] 0x{} '{}' CheckCast DENIED spell=0x{} '{}' hand={}{} (ch.8 select {}, "
                             "ch.8b cast {}) -- engine had said YES; returned kMultipleCast so the AI "
                             "re-deliberates instead of charging this spell.",
                             apmf::log::Hex(fid), actor->GetName() ? actor->GetName() : "?",
                             apmf::log::Hex(subjectForm),
                             a_spell && a_spell->GetName() ? a_spell->GetName() : "?",
                             callerHand == allowance::Hand::kLeft  ? "L" :
                             callerHand == allowance::Hand::kRight ? "R" : "?",
                             handCaster ? "" : (src == RE::MagicSystem::CastingSource::kInstant ? "(instant)" :
                                                src == RE::MagicSystem::CastingSource::kOther   ? "(other)"   :
                                                                                                  "(unknown)"),
                             selectAllows ? "ALLOW" : "DENY",
                             instantCaster ? "n/a (instant caster)" : castAllows ? "ALLOW" : "DENY");
            }
            apmf::castobserve::NoteCheckCast(fid, static_cast<int>(src), subjectForm,
                                             static_cast<std::uint32_t>(RE::MagicSystem::CannotCastReason::kMultipleCast), true);
            return false;
        }

    }

    void Install() {
        if (REL::Module::IsVR()) {
            spdlog::warn("[t2c] VR runtime -- the ActorMagicCaster vtable index is SE/AE-only "
                         "verified; CheckCast allowance NOT installed.");
            return;
        }
        if (!allowance::RuntimeSupported()) {   // G1: exact build, never the 1.6 path by bucket
            spdlog::error("[t2c] runtime {} is not exactly 1.6.1170, 1.6.1179, 1.5.97 or 1.7.104 -- the ActorMagicCaster CheckCast "
                          "slot is verified on those four only; CheckCast allowance NOT installed (REFUSED).",
                          REL::Module::get().version().string("."));
            return;
        }
        if (g_installed.exchange(true)) return;

        // Expected RTTI base: MagicCaster (CheckCast is declared there; every
        // concrete caster, including ActorMagicCaster, derives it).
        REL::Relocation<void*> expectedTD{ RE::RTTI_MagicCaster };

        const REL::VariantID  kVtables[] = { RE::VTABLE_ActorMagicCaster[0] };
        constexpr std::size_t kCheckCast = 0x0A;

        const int n = allowance::InstallOnVtables(kVtables, kCheckCast, &CheckCastThunk,
                                                   expectedTD.get(), "t2c", g_orig);
        g_hooked.store(n > 0, std::memory_order_release);

        // The weapon enchantment rule's one call by address. Refused row = the rule is off and SAYS so.
        const REL::Relocation<GetEnchantment_t> getEnch{ RELOCATION_ID(15788, 16026) };
        if (allowance::SeatVerified(getEnch.address(), "CastGate.GetEnchantment"))
            g_getEnchantment.store(getEnch.get(), std::memory_order_release);
        else
            spdlog::error("[t2c ench] the self-check refused InventoryEntryData::GetEnchantment: a weapon enchantment can "
                          "NOT be told from a cast, so a cast allow-list keeps DENYING weapon enchantments on this install.");
        spdlog::info("[t2c] CheckCast allowance hooked on {} vtable(s) (ActorMagicCaster[0], "
                     "hard pre-charge gate) -- ch.8 casting-select claims now enforced here. ch.8b cast "
                     "claims are read per hand on the LEFT/RIGHT casters and actor-wide on the voice caster; "
                     "the instant caster answers to the ch.8 allow-list alone (INVARIANTS #18 amendment "
                     "2026-09-29).", n);
    }

    bool Installed() { return g_hooked.load(std::memory_order_acquire); }

}
