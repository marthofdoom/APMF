#include "PCH.h"
#include "core/Sources.h"   // Harbinger 1a: seat census
#include "core/Allowance.h"   // SeatVerified(): the mit-3.7 F1 self-check gate
#include "core/Log.h"
#include "core/Clock.h"
#include "core/ControlMap.h"
#include "core/CastClassify.h"
#include "core/FacetAttribution.h"   // Harbinger 1b: seat 0's claim-driven answers ranked on the Cast facet
#include "core/CarrierLogic.h"       // ABI v50: CarrierRowFor, CapacityVerdict
#include "core/EquipGate.h"          // ABI v50: ScriptItemsHooked (arming the carrier)
#include "core/CastSeats.h"          // ABI v50: CoverageMask (arming the carrier)

#include <cstring>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

// Win32 INI read for the one kill-switch below. Declared by hand, exactly like
// core/AiCastSeats.cpp / core/CastSeats.cpp / core/Hook.cpp do -- PCH does not
// pull in <Windows.h>, and this is the single Win32 call this file needs.
extern "C" __declspec(dllimport) unsigned long __stdcall GetPrivateProfileIntA(
    const char* a_appName, const char* a_keyName, long a_default, const char* a_fileName);

// ============================================================================
// See core/CastClassify.h for the design/why. This TU is the single
// CombatMagicItemData vfunc-slot-1 thunk.
// ============================================================================

namespace apmf::castclassify {

    // ---- PLACEMENT SPELLS (feat/apmf-buff-summon-seats, ClickUp 86e3dvkwm). A spell with a
    // SummonCreature (18) or Reanimate (22) effect. Their caster types choose WHERE the spell
    // lands themselves (the summon's own placement; Reanimate's own corpse search, which
    // overrides 0x0A/0x0D on all three builds), so a claim on one names no recipient: target 0 =
    // "the claimant casts it", resolved to the claimant's own handle by ControlMap::ApplyRequest.
    // Seat 0 never forces their self flag (see ClassifyThunk). Any thread: form data reads only.
    bool IsPlacementSpell(const RE::MagicItem* a_spell) {
        if (!a_spell) return false;
        for (const auto* eff : a_spell->effects) {
            if (!eff || !eff->baseEffect) continue;
            const auto arch = eff->baseEffect->GetArchetype();
            if (arch == RE::EffectArchetypes::ArchetypeID::kSummonCreature ||
                arch == RE::EffectArchetypes::ArchetypeID::kReanimate)
                return true;
        }
        return false;
    }

    // True when ANY effect of the spell is hostile. Seat 0's self-flag force is spell-level (the flag is
    // kept across a spell's effects), so a mixed-hostility spell (Holy Spirit: effect 0 non-hostile Script,
    // effects 1-3 hostile) must never have it forced by a non-hostile effect visited first. Any thread: form
    // data reads only.
    bool SpellHasHostileEffect(const RE::MagicItem* a_spell) {
        if (!a_spell) return false;
        for (const auto* eff : a_spell->effects) {
            if (eff && eff->baseEffect && eff->baseEffect->IsHostile()) return true;
        }
        return false;
    }

    // ABI v42 (kCastFlag_CorpseTarget): a spell with a Reanimate (22) effect, the only kind the
    // Reanimate caster serves. Any thread: form data reads only.
    bool IsReanimateSpell(const RE::MagicItem* a_spell) {
        if (!a_spell) return false;
        for (const auto* eff : a_spell->effects) {
            if (eff && eff->baseEffect &&
                eff->baseEffect->GetArchetype() == RE::EffectArchetypes::ArchetypeID::kReanimate)
                return true;
        }
        return false;
    }

    namespace {

        // ---- THE ONE VTABLE (RE notebook J7/J9). Not a CommonLib symbol -- see
        // the header banner for why. Triple order is REL::VariantID(seID, aeID,
        // vrOffset), verified against the ctor signature (the same order
        // core/BehaviorTreeCatalog.h uses for its VariantIDs). VR is refused before this is ever
        // resolved (Install()), so the VR offset is carried for documentation
        // completeness only, never dereferenced on a VR runtime.
        constexpr REL::VariantID kCombatMagicItemDataVtable(265000, 211955, 0x1709ce8);

        // Mangled RTTI name, read directly off the 1.6.1170 disassembly (J7:
        // "RTTI .?AVCombatMagicItemData@@"). The RE pass did not establish an
        // RTTI_CombatMagicItemData Address-Library ID (the pinned 3.7.0
        // Offsets_RTTI.h does carry one, `RTTI_CombatMagicItemData{687623,
        // 395938}` -- CONFIRMED table 2026-09-15, "CastClassify.h SEAT 0" row),
        // so install-time verification here is a STRING match on this name (walked off the
        // resolved vtable's own CompleteObjectLocator/TypeDescriptor, exactly
        // like core/AiCastSeats.cpp's ResolveTypeName) rather than
        // allowance::DerivesFrom's pointer-identity walk against a known base
        // TypeDescriptor. A mismatch refuses the install outright -- never a
        // blind vtable write.
        constexpr const char* kExpectedMangledName = ".?AVCombatMagicItemData@@";

        // ---- the three raw offsets this thunk reads. NOT static_assert'able --
        // CombatMagicItemData is not a CommonLib-declared type in this pinned
        // rev (no header exists to hold a member for offsetof() to check
        // against); the four guards here (RTTI-name match, per-call vtable
        // identity, an INI kill-switch, AE-only refusal) stand in exactly where
        // core/CastSeats.cpp's own `+0x30` aim-override offset explains they
        // must (Docs/INVARIANTS.md #20's "raw offset in a composed seat"
        // clause). AE 1.6.1170 disassembly-CERTAIN (J9). SE 1.5.97: CONFIRMED
        // (2026-09-15 pass, "CastClassify.h SEAT 0" slot-1 row) -- the ctor
        // (SE 0x780F5C) stores [this+0x10]=MagicItem, [this+0x18]=CombatController,
        // [this+0x4c]=sete(delivery check) byte-for-byte as on AE, and the slot-1
        // thunk (SE 0x7811F0, id 43931) reads [r13+0x4c] the same way; the
        // vtable resolves via the SE id 265000 (0x1686BF8). Both runtimes open
        // the gate below; any other binary is refused, not guessed.
        constexpr std::uintptr_t kSpellOffset    = 0x10;   // RE::MagicItem* -- the effect's owning spell
        constexpr std::uintptr_t kCtrlOffset     = 0x18;   // RE::CombatController* -- the deliberating actor's controller
        constexpr std::uintptr_t kSelfFlagOffset = 0x4c;   // std::uint8_t -- (spell->GetDelivery()==kSelf) at ctor time

        constexpr std::size_t kClassifySlot = 1;   // CombatMagicItemData vtable slot 1 -- the per-effect visitor

        // ---- UNCLASSED HEAL (marth 2026-09-30: "If we can detect it's a heal and that it's not
        // properly classed, go ahead and proxy it."). The visitor (AE 0x81D830 / SE 0x7811F0) keys
        // each effect into the engine's 23-row table and hands the matched row to KEEP-BEST
        // (AE 45325 0x81DBA0 / SE 43934 0x7815A0: `void(resolver, Effect*, row*, float weight)`,
        // weight 1.0 for the primary AV). CORRECTED 2026-10-05 (APMF-B59 (e)): the premise that a
        // PeakValueModifier heal (Mysticism's Restore Health, a34/av24) has NO row is WRONG -- the
        // lookup map also files every ValueModifier row under archetypes 4 / 5 / 32 / 34 (map builder
        // AE 0x81DCA0 / SE 0x7816C0 / 1.7.104 0x833190), so it keys the Restore row natively and the
        // serve below keeps the SAME row a second time (harmless; the +0x48 score sum doubles for the
        // claimed form only). A heal whose archetype is outside {0, 4, 5, 32, 34} still has no row.
        // For a CLAIMED driven form only, the thunk hands that effect to KEEP-BEST
        // with the engine's own Restore-Health row (table AE 382289 / SE 509694, row 10 =
        // {ValueModifier, Health, self, beneficial}). Disassembly (agentlog apmf-unclassed-heal):
        // the Restore creator/ctor (AE 0x824510 -> 0x81F710) and every Restore caster slot read
        // only the effect's PRIMARY AV (+0xC4 -> caster +0x28), never the archetype. The hand still
        // casts the spell exactly as authored.
        constexpr REL::VariantID kKeepBestRow(43934, 45325, 0);
        constexpr REL::VariantID kClassifyTable(509694, 382289, 0);
        constexpr std::size_t    kRowSize          = 48;
        constexpr std::size_t    kRestoreHealthRow = 10;

        using KeepBest_t = void (*)(void*, const RE::Effect*, const void*, float);
        KeepBest_t  g_keepBest   = nullptr;   // set once at Install, before the vtable write
        const void* g_restoreRow = nullptr;

        // EXPLAINED-ZERO capture (see CastClassify.h). Armed by the 0x0C score thunk around the engine's
        // original on THIS thread; the visitor thunk appends what it saw for the armed form. t_served
        // is set by the two substitutions below to the row index they handed KEEP-BEST.
        thread_local apmf::castclassify::ScoreCapture t_cap{};
        thread_local bool                             t_capArmed = false;
        thread_local std::int8_t                      t_served   = -1;

        std::mutex                     g_healLogMx;
        std::unordered_set<RE::FormID> g_healLogged;   // once per spell

        // ---- EXIT LOGS (apmf-restore-serve-exitlogs). Field: Close Greater Wounds never logged "served
        // as Restore" and ServeUnclassedHeal has silent early exits, so the log could not name the
        // rejecting check. Every exit now says so, once per (spell FormID, reason). LOGGING ONLY: no
        // exit, order or value below changed. Runs on the combat thread (ClassifyThunk is the engine's
        // CombatMagicItemData slot-1 visitor); dedup is the same leaf mutex + set pattern as g_healLogged
        // above (nothing is held across any other lock or engine call).
        enum class NoServe : std::uint8_t {
            NoKeepBest = 1, NoSpellOrController, NoEffect, NoBaseEffect, NotHealShaped, AlreadyClassed, NoAttacker,
            NoClaim, ClaimNoTarget
        };

        std::unordered_set<std::uint64_t> g_noServeLogged;   // (spell FormID << 8) | tag, guarded by g_healLogMx
        // Exits 8 and 9 dedup per (spell, actor, reason): an unclaimed NPC reaching NoClaim first must not
        // suppress the follower's own line. Separate set, so its key can never collide with the one above.
        std::set<std::tuple<RE::FormID, RE::FormID, std::uint8_t>> g_noServeActorLogged;   // guarded by g_healLogMx
        constexpr std::uint8_t kUnclaimedTag = 0x80;   // OR'd into the reason: "classified, but no live claim"

        // Loose heal shape for the unclaimed fallback: beneficial, Health, magnitude > 0, ANY archetype.
        // (The archetype test is part of `heal` below; a spell rejected by it is exactly what must stay visible.)
        bool LooseHealShaped(const RE::Effect* a_eff) {
            if (!a_eff || !a_eff->baseEffect) return false;
            const auto* m = a_eff->baseEffect;
            return !m->IsHostile() && !m->IsDetrimental() && m->data.primaryAV == RE::ActorValue::kHealth &&
                   a_eff->effectItem.magnitude > 0.0f;
        }

        // `a_needClaim`: for the exits that fire for EVERY spell the engine classifies, log only when a live
        // claim drives this spell on this actor -- otherwise the log would name every spell in the game.
        // EXCEPTION (`a_looseHeal`): a heal-shaped effect with NO live claim is logged once per spell under
        // a distinct reason tag, so "never classified" and "classified without a claim" can be told apart.
        // When the actor cannot be resolved the claim cannot be checked and the exit is logged.
        // `a_actorKey` != 0 keys the dedup by (spell, actor) instead of per spell.
        template <class Detail>
        void NotServed(RE::MagicItem* a_spell, RE::CombatController* a_cc, NoServe a_why, const char* a_reason,
                       bool a_needClaim, bool a_looseHeal, RE::FormID a_actorKey, Detail&& a_detail) {
            const RE::FormID spellForm = a_spell ? a_spell->GetFormID() : 0;
            bool             unclaimed = false;
            if (a_needClaim && a_spell && a_cc) {
                auto attPtr = a_cc->attackerHandle.get();
                if (auto* actor = attPtr.get()) {
                    apmf::CastSeatClaim seat{};
                    if (!apmf::ControlMap::Get().TryGetCastSeatClaimForForm(actor->GetFormID(), spellForm, seat)) {
                        if (!a_looseHeal) return;
                        unclaimed = true;
                    }
                }
            }
            const auto tag = static_cast<std::uint8_t>(static_cast<std::uint8_t>(a_why) | (unclaimed ? kUnclaimedTag : 0));
            {
                std::scoped_lock lk(g_healLogMx);
                const bool fresh = a_actorKey
                                       ? g_noServeActorLogged.emplace(spellForm, a_actorKey, tag).second
                                       : g_noServeLogged.insert((static_cast<std::uint64_t>(spellForm) << 8) | tag).second;
                if (!fresh) return;
            }
            const char* name = a_spell && a_spell->GetName() ? a_spell->GetName() : "?";
            if (unclaimed)
                spdlog::info("[restore-serve] {} ({:08X}) NOT served: {} (no live claim on this actor at classify time; {})",
                             name, spellForm, a_reason, a_detail());
            else
                spdlog::info("[restore-serve] {} ({:08X}) NOT served: {} ({})", name, spellForm, a_reason, a_detail());
        }

        // HARBINGER 1b (cast slice): seat 0's claim-driven answers (the self-flag force, the unclassed-heal
        // serve and the rowless serve) replace the classification of the chain below the seat on this
        // vtable (`a_prevFn`: the engine, or a module hooked inside it; facetattr::InsideSource). They are
        // given only when the matched claim outranks that source on the Cast facet; otherwise the engine
        // classifies alone. `a_count`: the force site records the decision (it is where a claim-driven
        // cast starts to exist); the two serves ask silently. A throw keeps the claim's answer (the
        // default-priority one). Combat thread; FormIDs and the registry only.
        bool ClaimOutranksClassify(RE::FormID a_fid, RE::FormID a_spell, std::uintptr_t a_prevFn, bool a_count) {
            try {
                const auto inside = apmf::facetattr::InsideSource(a_prevFn);
                const auto h      = apmf::facetattr::CastClaimHandle(a_fid);
                if (!a_count) return apmf::facetattr::Outranks(apmf::sources::Facet::kCast, h, inside);
                const auto v = apmf::facetattr::Decide(apmf::sources::Facet::kCast, h, inside, a_fid,
                                                       "ch.8b seat 0 (classify): the answer came through a hook "
                                                       "inside the seat that is in no module");
                if (!v.enforce) try {
                    if (apmf::facetattr::LineDue(apmf::sources::Facet::kCast, a_fid, 0x8B01u))
                        spdlog::info("[ch.8b seat 0] 0x{} spell 0x{}: {} -- NOT forced, the engine classifies alone.",
                                     apmf::log::Hex(a_fid), apmf::log::Hex(a_spell),
                                     apmf::facetattr::WhyStands(apmf::sources::Facet::kCast, v, h));
                } catch (...) {
                }
                return v.enforce;
            } catch (...) {
                return true;
            }
        }

        void ServeUnclassedHeal(void* a_this, void* a_effect, RE::MagicItem* a_spell, RE::CombatController* a_cc,
                                std::uint8_t a_selfFlag, std::uintptr_t a_prevFn) {
            if (!g_keepBest || !g_restoreRow || !a_spell || !a_cc) {
                if (a_spell && a_cc)
                    NotServed(a_spell, a_cc, NoServe::NoKeepBest, "KeepBest/Restore row not enabled at install", true,
                              LooseHealShaped(reinterpret_cast<const RE::Effect*>(a_effect)), 0,
                              [&] { return fmt::format("keepBest={} restoreRow={}", g_keepBest != nullptr, g_restoreRow != nullptr); });
                else
                    NotServed(a_spell, a_cc, NoServe::NoSpellOrController, "spell or combat controller null", false, false, 0,
                              [&] { return fmt::format("spell={} cc={}", a_spell != nullptr, a_cc != nullptr); });
                return;
            }
            const auto* eff = reinterpret_cast<const RE::Effect*>(a_effect);
            if (!eff) {
                NotServed(a_spell, a_cc, NoServe::NoEffect, "effect pointer null", true, false, 0, [&] { return std::string("effect=null"); });
                return;
            }
            if (!eff->baseEffect) {
                NotServed(a_spell, a_cc, NoServe::NoBaseEffect, "effect has no base effect", true, false, 0,
                          [&] { return std::string("baseEffect=null"); });
                return;
            }
            const auto* mgef = eff->baseEffect;
            const auto  arch = mgef->GetArchetype();
            // A heal: same shape as core/RestoreCensus.cpp RestoreShaped(), narrowed to Health.
            const bool heal = !mgef->IsHostile() && !mgef->IsDetrimental() &&
                              mgef->data.primaryAV == RE::ActorValue::kHealth && eff->effectItem.magnitude > 0.0f &&
                              (arch == RE::EffectArchetypes::ArchetypeID::kValueModifier ||
                               arch == RE::EffectArchetypes::ArchetypeID::kPeakValueModifier ||
                               arch == RE::EffectArchetypes::ArchetypeID::kDualValueModifier);
            if (!heal) {
                NotServed(a_spell, a_cc, NoServe::NotHealShaped, "effect is not heal-shaped", true, LooseHealShaped(eff), 0, [&] {
                    return fmt::format("effect {:08X} hostile={} detrimental={} primaryAV={} magnitude={} archetype={}",
                                       mgef->GetFormID(), mgef->IsHostile(), mgef->IsDetrimental(),
                                       static_cast<std::int32_t>(mgef->data.primaryAV), eff->effectItem.magnitude,
                                       static_cast<std::uint32_t>(arch));
                });
                return;
            }
            // Not properly classed: the only Restore-Health key is (ValueModifier, Health, self=1, beneficial).
            if (arch == RE::EffectArchetypes::ArchetypeID::kValueModifier && a_selfFlag == 1) {
                NotServed(a_spell, a_cc, NoServe::AlreadyClassed, "engine already classes it as Restore", true, true, 0, [&] {
                    return fmt::format("effect {:08X} archetype={} selfFlag={} (read after seat-0's own force)",
                                       mgef->GetFormID(), static_cast<std::uint32_t>(arch), a_selfFlag);
                });
                return;
            }
            auto  attPtr = a_cc->attackerHandle.get();
            auto* actor  = attPtr.get();
            if (!actor) {
                NotServed(a_spell, a_cc, NoServe::NoAttacker, "combat controller attacker handle did not resolve", false, false, 0,
                          [&] { return std::string("attackerHandle.get()=null"); });
                return;
            }
            const RE::FormID    fid       = actor->GetFormID();
            const RE::FormID    spellForm = a_spell->GetFormID();
            apmf::CastSeatClaim seat{};
            const bool          haveClaim = apmf::ControlMap::Get().TryGetCastSeatClaimForForm(fid, spellForm, seat);
            if (!haveClaim || !seat.targetHandle) {
                if (!haveClaim) {
                    NotServed(a_spell, a_cc, NoServe::NoClaim, "no live cast claim drives this spell on this actor", false, false, fid,
                              [&] { return fmt::format("actor {:08X} spell {:08X}", fid, spellForm); });
                } else {
                    NotServed(a_spell, a_cc, NoServe::ClaimNoTarget, "claim stands but has no target handle", false, false, fid, [&] {
                        return fmt::format("actor {:08X} claim spell {:08X} proxy {:08X} targetHandle=0", fid, seat.spell,
                                           seat.proxy);
                    });
                }
                return;
            }
            if (!ClaimOutranksClassify(fid, spellForm, a_prevFn, false)) return;   // Harbinger 1b: the engine's stands

            g_keepBest(a_this, eff, g_restoreRow, 1.0f);
            t_served = static_cast<std::int8_t>(kRestoreHealthRow);   // explained-zero capture

            std::scoped_lock lk(g_healLogMx);
            if (g_healLogged.insert(spellForm).second)
                spdlog::info("[ch.8b] heal {:08X} not Restore-classed by the engine -> served as Restore (effect "
                             "{:08X} archetype {} on Health has no Restore row; actor {:08X}, claimed spell {:08X})",
                             spellForm, mgef->GetFormID(), static_cast<std::uint32_t>(arch), fid, seat.spell);
        }

        // ==== ROWLESS ROW SUBSTITUTION (feat/apmf-buff-summon-seats) ====================================
        // A claimed spell NONE of whose effects keys a caster row (Muffle, fortify / resist ValueModifiers,
        // Night Eye, Detect Life, cures, Dispel, Calm / Frenzy / Fear / Courage, restore Stamina, damage
        // Magicka / Stamina) gets no CombatInventoryItem, so no caster, so it can never be cast by the AI.
        // For a CLAIMED driven form only, each of its effects is handed to KEEP-BEST with the engine's OWN
        // Script row of the same hostility: row 22 {Script, self, beneficial} or row 9 {Script, other,
        // hostile} -- the row the engine itself uses for effects it has no special logic for.
        //
        // Why Script (disassembly, all three builds, agentlog apmf-buff-summon-seats): its creator (AE
        // 0x824290 / SE 0x7879B0 / 1.7.104 0x839780) builds CombatInventoryItemMagicT<*, Script>, whose
        // CreateCaster (AE 0x827AE0) allocates a bare 0x20-byte CombatMagicCasterScript (ctor AE 0x837C80:
        // nothing past the CombatMagicCaster base). Its slots read nothing archetype-specific: 0x05 is a
        // range category, 0x06 the shared base start checks (AE 0x81E500 && 0x81E6C0), 0x07 the base
        // `return false`, 0x0A / 0x0D the shared base, 0x0C a blackboard restrict timer of the effect's OWN
        // aiDelayTimer (EffectSetting +0x150). The row scores the effect by its OWN aiScore (+0x14C, row
        // f4 AE 0x823260); KEEP-BEST's best score starts at -1.0 (resolver ctor AE 0x81D5A0), so a 0
        // aiScore is still kept. The hand casts the spell exactly as authored (its own effects, delivery,
        // magnitude): the row only decides which caster object answers the seats.
        // Restore (the heal road's row) is NOT used here: its 0x07 measures the effect's primary AV as a
        // restore percent (a Fortify skill would stop a channel at once) and its 0x0B/0x0C set the 15 s
        // MagicRestoreRestrictionTimer that gates the actor's own native self heals.
        //
        // "Keys a caster row" is the classifier's own lookup (AE 0x81D830): key = archetype<<16 |
        // avByte<<8 | hostile<<1 | self, avByte = the primary AV for the AV-keyed archetypes else 0xFF, then
        // the secondary AV for AV-keyed archetypes. The lookup map (built by AE 0x81DCA0 / SE 0x7816C0 /
        // 1.7.104 0x833190) holds the 23 table rows AND every ValueModifier row again under Absorb (4),
        // DualValueModifier (5), AccumulateMagnitude (32) and PeakValueModifier (34). A row with a null
        // creator (restore Stamina self, damage Magicka / Stamina) builds no item, so it counts as rowless.
        // g_rows is the LIVE table, read and checked against kExpectedRows at install.
        struct TableRow {
            std::int32_t arch;
            std::int32_t av;   // -1 = none
            std::uint8_t self;
            std::uint8_t hostile;
            bool         creator;   // non-null creator = the row builds an item
        };
        constexpr std::size_t kTableRows = 23;
        constexpr std::array<TableRow, kTableRows> kExpectedRows{ {
            { 0, 24, 0, 1, true },  { 0, 25, 0, 1, false }, { 0, 26, 0, 1, false }, { 33, -1, 0, 1, true },
            { 9, -1, 0, 1, true },  { 10, -1, 0, 1, true }, { 42, 1, 0, 1, true },  { 24, 1, 0, 1, true },
            { 21, 53, 0, 1, true }, { 1, -1, 0, 1, true },  { 0, 24, 1, 0, true },  { 0, 25, 1, 0, true },
            { 0, 26, 1, 0, false }, { 0, 63, 1, 0, true },  { 18, -1, 1, 0, true }, { 18, -1, 0, 0, true },
            { 35, -1, 1, 0, true }, { 12, -1, 1, 0, true }, { 11, 54, 1, 0, true }, { 17, -1, 1, 0, true },
            { 0, 39, 1, 0, true },  { 22, -1, 0, 0, true }, { 1, -1, 1, 0, true },
        } };
        constexpr std::size_t kScriptHostileRow    = 9;    // {Script, other, hostile}
        constexpr std::size_t kScriptBeneficialRow = 22;   // {Script, self, beneficial}
        // Archetypes whose info flag bit 1 is set (AE 0x1FD3028 / SE 0x1DB0028 / 1.7.104 0x2076028,
        // identical): the AV is part of the key.
        constexpr std::array<std::int32_t, 17> kAvKeyedArchetypes{ { 0, 4, 5, 6, 7, 8, 11, 14, 21, 24, 31, 32, 34,
                                                                     38, 39, 42, 45 } };
        // The map builder's ValueModifier aliases.
        constexpr std::array<std::int32_t, 4> kValueModAliases{ { 4, 5, 32, 34 } };

        bool        g_rowlessOk       = false;     // set once at Install, before the vtable write
        KeepBest_t  g_keepBestRowless = nullptr;   // KeepBestRow, verified separately from the heal road's
        const void* g_scriptRow[2]{};      // [0] beneficial (row 22), [1] hostile (row 9)

        // ABI v50 (carrier-probes-re.md 6.2): each table row's +0x10 is that row's MINIMUM CAST TIME GMST, the factor the
        // engine's capacity gate multiplies a Concentration spell's cost by. Read from the LIVE table at Install, each
        // checked by name; g_rowMinCastOk false -> every concentration capacity is "not judged".
        const RE::Setting* g_rowMinCast[kTableRows]{};
        bool               g_rowMinCastOk = false;

        // ABI v50 CARRIER ROW: armed once by ArmCarrier (main thread, after every seat installed), read relaxed.
        std::atomic<bool>        g_carrierOk{ false };
        std::atomic<const char*> g_carrierWhy{ "the carrier row is not armed yet (ArmCarrier has not run)" };
        std::set<std::pair<RE::FormID, RE::FormID>> g_carrierLogged;   // guarded by g_healLogMx

        std::set<std::tuple<RE::FormID, RE::FormID, std::uint8_t>> g_rowlessLogged;   // guarded by g_healLogMx

        bool AvKeyed(std::int32_t a_arch) {
            return std::find(kAvKeyedArchetypes.begin(), kAvKeyedArchetypes.end(), a_arch) != kAvKeyedArchetypes.end();
        }

        bool KeyHitsCasterRow(std::int32_t a_arch, std::uint8_t a_avByte, std::uint8_t a_self, std::uint8_t a_hostile) {
            const bool alias =
                std::find(kValueModAliases.begin(), kValueModAliases.end(), a_arch) != kValueModAliases.end();
            for (const auto& r : kExpectedRows) {   // equal to the live table: Install refuses otherwise
                if (!r.creator || r.self != a_self || r.hostile != a_hostile) continue;
                if (static_cast<std::uint8_t>(r.av & 0xFF) != a_avByte) continue;
                if (r.arch == a_arch || (alias && r.arch == 0)) return true;
            }
            return false;
        }

        // Does this effect, under the resolver's self flag, key a row that builds an item?
        bool EffectKeysCasterRow(const RE::Effect* a_eff, std::uint8_t a_self) {
            const auto* m    = a_eff->baseEffect;
            const auto  arch = static_cast<std::int32_t>(m->GetArchetype());
            const auto  host = static_cast<std::uint8_t>(m->IsHostile() ? 1 : 0);
            if (!AvKeyed(arch)) return KeyHitsCasterRow(arch, 0xFF, a_self, host);
            if (KeyHitsCasterRow(arch, static_cast<std::uint8_t>(static_cast<std::int32_t>(m->data.primaryAV) & 0xFF),
                                 a_self, host))
                return true;
            const auto sav = static_cast<std::int32_t>(m->data.secondaryAV);
            return sav != -1 && KeyHitsCasterRow(arch, static_cast<std::uint8_t>(sav & 0xFF), a_self, host);
        }

        enum class RowlessWhy : std::uint8_t { Served = 1, OtherEffectKeyed, HealShaped };

        // The whole spell: no effect keys a caster row, and none is heal-shaped (the heal road above owns
        // those, with the Restore row). `a_keyed` names the first effect that does key one.
        RowlessWhy SpellRowless(const RE::MagicItem* a_spell, std::uint8_t a_self, RE::FormID& a_keyed) {
            for (const auto* e : a_spell->effects) {
                if (!e || !e->baseEffect) continue;
                if (LooseHealShaped(e)) { a_keyed = e->baseEffect->GetFormID(); return RowlessWhy::HealShaped; }
                if (EffectKeysCasterRow(e, a_self)) { a_keyed = e->baseEffect->GetFormID(); return RowlessWhy::OtherEffectKeyed; }
            }
            return RowlessWhy::Served;
        }

        // COMBAT thread, after the chained visitor. Cheap path first: an effect that keys a caster row
        // (almost every effect the engine classifies) returns before any claim read.
        void ServeRowless(void* a_this, void* a_effect, RE::MagicItem* a_spell, RE::CombatController* a_cc,
                          std::uint8_t a_selfFlag, std::uintptr_t a_prevFn) {
            if (!g_rowlessOk || !g_keepBestRowless || !a_spell || !a_cc || !a_effect) return;
            const auto* eff = reinterpret_cast<const RE::Effect*>(a_effect);
            if (!eff->baseEffect || EffectKeysCasterRow(eff, a_selfFlag)) return;

            auto  attPtr = a_cc->attackerHandle.get();
            auto* actor  = attPtr.get();
            if (!actor) return;
            const RE::FormID    fid       = actor->GetFormID();
            const RE::FormID    spellForm = a_spell->GetFormID();
            apmf::CastSeatClaim seat{};
            if (!apmf::ControlMap::Get().TryGetCastSeatClaimForForm(fid, spellForm, seat) || !seat.targetHandle) return;
            if (!ClaimOutranksClassify(fid, spellForm, a_prevFn, false)) return;   // Harbinger 1b: the engine's stands

            RE::FormID keyed = 0;
            const auto why   = SpellRowless(a_spell, a_selfFlag, keyed);
            const bool hostile = eff->baseEffect->IsHostile();
            if (why == RowlessWhy::Served) {
                g_keepBestRowless(a_this, eff, g_scriptRow[hostile ? 1 : 0], 1.0f);
                t_served = static_cast<std::int8_t>(hostile ? kScriptHostileRow : kScriptBeneficialRow);   // explained-zero capture
            }

            {
                std::scoped_lock lk(g_healLogMx);
                if (!g_rowlessLogged.emplace(spellForm, fid, static_cast<std::uint8_t>(why)).second) return;
            }
            const char* name = a_spell->GetName() ? a_spell->GetName() : "?";
            if (why == RowlessWhy::Served)
                spdlog::info("[ch.8b seat 0] {} ({:08X}) has NO caster row (effect {:08X} archetype {} primaryAV {} "
                             "hostile={} selfFlag={}) -> served as Script (row {}); actor {:08X}, claimed spell {:08X}. "
                             "The hand casts the spell as authored; the Script caster answers the seats.",
                             name, spellForm, eff->baseEffect->GetFormID(),
                             static_cast<std::uint32_t>(eff->baseEffect->GetArchetype()),
                             static_cast<std::int32_t>(eff->baseEffect->data.primaryAV), hostile, a_selfFlag,
                             hostile ? kScriptHostileRow : kScriptBeneficialRow, fid, seat.spell);
            else
                spdlog::info("[ch.8b seat 0] {} ({:08X}) effect {:08X} has no caster row but is NOT substituted: {} "
                             "(effect {:08X}); actor {:08X}.",
                             name, spellForm, eff->baseEffect->GetFormID(),
                             why == RowlessWhy::HealShaped ? "the spell is heal-shaped (the heal road owns it)"
                                                           : "another effect of the spell keys its own caster row",
                             keyed, fid);
        }

        // ---- EXPLAINED-ZERO term model (CastClassify.h) ----
        // Each table row's score term, from the row's two function pointers (+0x20 "fn20" scales the
        // effect, +0x28 "fn28" finishes it). Disassembled on 1.6.1170, 1.5.97 and 1.7.104 (agentlog
        // candlelight-phase2): the partition below is identical on all three, and Install re-checks it
        // against the LIVE table (pointer equality classes) and the code bytes before enabling.
        //   fn20 A  `mov rcx,rdx; jmp Effect::GetMagnitude` (kNoMagnitude -> 0, else EffectItem magnitude)
        //   fn20 B  `movss xmm0,[rdx+0x18]; ret`             (Effect::cost)
        //   fn28 C  returns its input, times the target's resistance for a hostile effect with a target
        //   fn28 D  damage-Magicka / Stamina (rows 1, 2): not modelled, an effect keying it is unexplained
        //   fn28 E  `mov rax,[rdx+0x10]; movss xmm0,[rax+0x14C]; ret` (MGEF aiScore; fn20 discarded)
        // KEEP-BEST (AE 0x81DBA0) multiplies fn20 by its weight argument and a factor >= 1 (duration,
        // area), so for kinds A and B the term is zero exactly when fn20 (or the weight) is zero.
        enum class Term : std::uint8_t { kMagnitude, kCost, kAiScore, kUnmodelled };
        constexpr std::array<Term, kTableRows> kRowTerm{ {
            Term::kMagnitude, Term::kUnmodelled, Term::kUnmodelled, Term::kMagnitude, Term::kMagnitude,   // 0-4
            Term::kMagnitude, Term::kMagnitude,  Term::kMagnitude,  Term::kCost,      Term::kAiScore,     // 5-9
            Term::kMagnitude, Term::kMagnitude,  Term::kMagnitude,  Term::kMagnitude, Term::kCost,        // 10-14
            Term::kCost,      Term::kMagnitude,  Term::kMagnitude,  Term::kCost,      Term::kCost,        // 15-19
            Term::kMagnitude, Term::kMagnitude,  Term::kAiScore,                                          // 20-22
        } };
        const char* TermName(Term a_t) {
            switch (a_t) {
            case Term::kMagnitude: return "magnitude";
            case Term::kCost:      return "cost";
            case Term::kAiScore:   return "aiScore";
            default:               return "unmodelled";
            }
        }
        static_assert(offsetof(RE::Effect, baseEffect) == 0x10, "Effect::baseEffect moved (fn20 B / fn28 E read +0x10)");
        static_assert(offsetof(RE::Effect, cost) == 0x18, "Effect::cost moved (fn20 B reads +0x18)");
        static_assert(offsetof(RE::EffectSetting, data) == 0x68, "EffectSetting::data moved (GetMagnitude reads +0x68)");
        static_assert(offsetof(RE::EffectSetting::EffectSettingData, aiScore) == 0xE4,
                      "EffectSettingData::aiScore moved (fn28 E reads MGEF +0x14C)");

        std::atomic<bool> g_zeroModelOk{ false };

        // The table row index a key hits, any creator (a null-creator row still adds its term), else -1.
        int RowForKey(std::int32_t a_arch, std::uint8_t a_avByte, std::uint8_t a_self, std::uint8_t a_hostile) {
            const bool alias =
                std::find(kValueModAliases.begin(), kValueModAliases.end(), a_arch) != kValueModAliases.end();
            for (std::size_t i = 0; i < kTableRows; ++i) {
                const auto& r = kExpectedRows[i];
                if (r.self != a_self || r.hostile != a_hostile) continue;
                if (static_cast<std::uint8_t>(r.av & 0xFF) != a_avByte) continue;
                if (r.arch == a_arch || (alias && r.arch == 0)) return static_cast<int>(i);
            }
            return -1;
        }

        // One row term of one effect. `a_weight` is KEEP-BEST's weight argument (1.0 for the primary key
        // and for a substitution, the MGEF's secondAVWeight for the secondary key). Returns true when the
        // term is exactly zero by the effect's own data; false (with a_why) otherwise.
        bool TermIsZero(const RE::Effect* a_eff, int a_row, float a_weight, const char*& a_why) {
            const auto* m = a_eff->baseEffect;
            switch (kRowTerm[static_cast<std::size_t>(a_row)]) {
            case Term::kMagnitude: {
                if (a_weight == 0.0f) return true;
                const bool noMag = m->data.flags.all(RE::EffectSetting::EffectSettingData::Flag::kNoMagnitude);
                if (noMag || a_eff->effectItem.magnitude == 0.0f) return true;
                a_why = "an effect keyed a magnitude row with a non-zero magnitude (the zero came from outside the form)";
                return false;
            }
            case Term::kCost:
                if (a_weight == 0.0f || a_eff->cost == 0.0f) return true;
                a_why = "an effect keyed a cost row with a non-zero cost (the zero came from outside the form)";
                return false;
            case Term::kAiScore:
                if (m->data.aiScore == 0.0f) return true;
                a_why = "an effect keyed a Script row with a non-zero aiScore (the zero came from outside the form)";
                return false;
            default:
                a_why = "an effect keyed a damage Magicka / Stamina row (its term is not modelled)";
                return false;
            }
        }

        // Install-time proof of the term model on THIS runtime, through the live table only (no new
        // address id): rows equal kExpectedRows, fn20 / fn28 pointers fall into exactly the classes
        // kRowTerm assumes, and the pointed-to code is the disassembled bytes (identical on 1.6.1170,
        // 1.5.97 and 1.7.104; fn28 C compared outside its call rel32 and its one struct displacement,
        // which differs on 1.5.97). Returns "" on success, else what failed.
        std::string VerifyZeroModel(std::uintptr_t a_table) {
            if (a_table == 0) return "classify table resolved to 0";
            auto u64 = [](std::uintptr_t a) { return *reinterpret_cast<const std::uintptr_t*>(a); };
            auto same = [](std::uintptr_t a, const std::uint8_t* b, std::size_t n) {
                return std::memcmp(reinterpret_cast<const void*>(a), b, n) == 0;
            };
            std::array<std::uintptr_t, kTableRows> f20{}, f28{};
            for (std::size_t i = 0; i < kTableRows; ++i) {
                const auto  r  = a_table + i * kRowSize;
                const auto& ex = kExpectedRows[i];
                if (*reinterpret_cast<const std::int32_t*>(r) != ex.arch ||
                    *reinterpret_cast<const std::int32_t*>(r + 4) != ex.av ||
                    *reinterpret_cast<const std::uint8_t*>(r + 8) != ex.self ||
                    *reinterpret_cast<const std::uint8_t*>(r + 9) != ex.hostile || (u64(r + 0x18) != 0) != ex.creator)
                    return fmt::format("row {} differs from the expected table", i);
                f20[i] = u64(r + 0x20);
                f28[i] = u64(r + 0x28);
            }
            const std::uintptr_t A = f20[0], B = f20[8], C = f28[0], D = f28[1], E = f28[9];
            if (!A || !B || !C || !D || !E || A == B || C == D || C == E || D == E)
                return "the row functions are not the five distinct classes the model assumes";
            for (std::size_t i = 0; i < kTableRows; ++i) {
                const bool costScaled = kRowTerm[i] == Term::kCost || kRowTerm[i] == Term::kAiScore;
                if (f20[i] != (costScaled ? B : A)) return fmt::format("row {} fn+0x20 is not its class", i);
                const std::uintptr_t want28 = kRowTerm[i] == Term::kUnmodelled ? D : kRowTerm[i] == Term::kAiScore ? E : C;
                if (f28[i] != want28) return fmt::format("row {} fn+0x28 is not its class", i);
            }
            static constexpr std::uint8_t kA[]    = { 0x48, 0x8B, 0xCA, 0xE9 };   // mov rcx,rdx; jmp rel32
            static constexpr std::uint8_t kAMag[] = { 0x48, 0x8B, 0x41, 0x10, 0x8B, 0x50, 0x68, 0xC1, 0xEA, 0x0A, 0xF6, 0xC2,
                                                      0x01, 0x74, 0x04, 0x0F, 0x57, 0xC0, 0xC3, 0xF3, 0x0F, 0x10, 0x01, 0xC3 };
            static constexpr std::uint8_t kB[]    = { 0xF3, 0x0F, 0x10, 0x42, 0x18, 0xC3 };
            static constexpr std::uint8_t kE[]    = { 0x48, 0x8B, 0x42, 0x10, 0xF3, 0x0F, 0x10, 0x80, 0x4C, 0x01, 0x00, 0x00, 0xC3 };
            static constexpr std::uint8_t kCHead[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0xF9, 0x0F,
                                                       0x29, 0x74, 0x24, 0x20, 0x48, 0x8B, 0xCA, 0x0F, 0x28, 0xF3, 0x48, 0x8B, 0xDA };
            static constexpr std::uint8_t kCTail[] = { 0xF3, 0x0F, 0x59, 0xC6, 0x48, 0x8B, 0x5C, 0x24, 0x40, 0x0F, 0x28, 0x74, 0x24,
                                                       0x20, 0x48, 0x83, 0xC4, 0x30, 0x5F, 0xC3, 0x48, 0x8B, 0x5C, 0x24, 0x40, 0x0F,
                                                       0x28, 0xC6, 0x0F, 0x28, 0x74, 0x24, 0x20, 0x48, 0x83, 0xC4, 0x30, 0x5F, 0xC3 };
            if (!same(A, kA, sizeof(kA))) return "fn+0x20 A is not `mov rcx,rdx; jmp`";
            const auto magFn = A + 8 + static_cast<std::intptr_t>(*reinterpret_cast<const std::int32_t*>(A + 4));
            if (!same(magFn, kAMag, sizeof(kAMag))) return "fn+0x20 A's jump target is not the kNoMagnitude magnitude read";
            if (!same(B, kB, sizeof(kB))) return "fn+0x20 B is not the Effect::cost read";
            if (!same(E, kE, sizeof(kE))) return "fn+0x28 E is not the MGEF aiScore read";
            if (!same(C, kCHead, sizeof(kCHead)) || *reinterpret_cast<const std::uint8_t*>(C + 27) != 0xE8 ||
                !same(C + 78, kCTail, sizeof(kCTail)))
                return "fn+0x28 C is not the pass-through / resistance multiply";
            return {};
        }

        constexpr std::uint64_t kLogThrottleMs = 1500;   // matches every other seat's cadence in this codebase

        std::mutex                                       g_rlMx;
        std::unordered_map<std::uint64_t, std::uint64_t> g_lastLogMs;

        bool LogDue(RE::FormID a_actor, RE::FormID a_subject) {
            const auto now = apmf::clock::MonotonicMs();
            const auto key = (static_cast<std::uint64_t>(a_actor) << 32) | static_cast<std::uint64_t>(a_subject);
            std::scoped_lock lk(g_rlMx);
            auto& last = g_lastLogMs[key];
            if (now - last < kLogThrottleMs) return false;
            last = now;
            return true;
        }

        // Mirrors core/AiCastSeats.cpp's ResolveTypeName exactly (same
        // reasoning: raw MSVC-decorated name, no demangler exists anywhere in
        // this codebase or CommonLib, and hand-rolling one would itself be the
        // kind of fragile guess this whole file exists to avoid). Returns
        // nullptr (never guesses) if any link in the RTTI chain is absent.
        const char* ResolveMangledName(std::uintptr_t a_vtableAddr) {
            if (!a_vtableAddr) return nullptr;
            auto* colPtr = *reinterpret_cast<RE::RTTI::CompleteObjectLocator**>(a_vtableAddr - sizeof(void*));
            if (!colPtr) return nullptr;
            auto* td = colPtr->typeDescriptor.get();
            if (!td) return nullptr;
            return td->mangled_name();
        }

        // (CombatMagicItemData* this, RE::Effect* e) -> continue-visiting flag
        // (always 1 per J2/P3.3b). Scalar return -- categorically safe from the
        // hidden-sret-outslot bug class core/AiCastSeats.cpp's banner records for
        // GetMagicTarget (that bug only bites an aggregate return that does not
        // fit a register; a u32/int return never triggers it).
        using Classify_t = std::uint32_t (*)(void*, void*);
        std::unordered_map<std::uintptr_t, std::uintptr_t> g_orig;

        // ---- ZERO TIE -> THE MAIN EFFECT (field 2026-10-28b, LoreRim Candlelight) ----
        // KEEP-BEST (AE 0x81DBA0) replaces its kept row only on a STRICTLY higher term (`comiss; jbe`), so when
        // every effect of a spell scores 0 the FIRST effect's row is the item's caster type. Requiem's Candlelight
        // is {Script toggle (1 s), Light, Light}: a Script item, whose GetCategory (slot 0x0B, AE 0x827B50) is
        // `item+0x38 < 30.0 ? 0 : 4` (the fork names +0x38 tacticalDuration), so the 1 s toggle filed the spell
        // in category 0 (Offensive's list; Offensive 0x8341A0 returns 0, Restore 0x832580 1, Light 0x82E130 4)
        // and the substrate's buff equip never took it (agentlog candlelight-phase2 FIELD 10-28b).
        // For the driven form of a live claim whose keyed row terms are ALL zero (the explained-zero case; every
        // effect non-hostile), only the spell's MAIN effect is classified: the engine's own costliest effect
        // (GetCostliestEffectItem AE 0x14C470 / SE 0x101CC0 with no caster: its visitor AE 0x14CCB0 / SE 0x102040
        // keeps the strictly highest int(max(Effect::cost, 0)), skipping an MGEF with flag bit 24, first on a
        // tie; replicated below from form data, no engine call). The other effects get the visitor's own
        // "continue" answer without the engine's classification: the effect walk (AE 0x14C780, SE 0x1020F0,
        // 1.7.104 0x151D10) continues only on 1, and the original visitor returns 1 always (AE 0x81D9C1, SE
        // 0x781386, 1.7.104 0x832EB1). The score is unchanged (every term was 0) and the lift still explains it
        // from the main effect's term. The hand still casts the spell as authored, every effect included.
        const RE::Effect* MainEffect(const RE::MagicItem* a_spell) {
            const RE::Effect* best     = nullptr;
            int               bestCost = -1;
            for (const auto* e : a_spell->effects) {
                if (!e || !e->baseEffect) continue;
                if ((e->baseEffect->data.flags.underlying() & 0x01000000u) != 0) continue;   // `test [mgef+0x6B], 1`
                const int c = static_cast<int>(std::max(e->cost, 0.0f));
                if (c > bestCost) {
                    best     = e;
                    bestCost = c;
                }
            }
            return best;
        }

        // The main effect when the classification of `a_spell` under self flag `a_self` is a zero tie that would
        // keep a different row than the main effect's, else null. `a_mainRow` / `a_firstRow` name the two rows.
        const RE::Effect* ZeroTieMain(const RE::MagicItem* a_spell, std::uint8_t a_self, int& a_mainRow, int& a_firstRow) {
            a_mainRow = a_firstRow = -1;
            if (!g_zeroModelOk.load(std::memory_order_acquire) || a_spell->effects.size() < 2) return nullptr;
            const RE::Effect* main = MainEffect(a_spell);
            if (!main) return nullptr;
            int keyed = 0;
            for (const auto* e : a_spell->effects) {
                if (!e || !e->baseEffect) continue;
                const auto* m = e->baseEffect;
                if (m->IsHostile()) return nullptr;   // one self flag for every effect: beneficial spells only
                const auto  arch = static_cast<std::int32_t>(m->GetArchetype());
                const bool  avk  = AvKeyed(arch);
                const char* why  = "";
                auto        one  = [&](int a_row, float a_w) {
                    if (a_row < 0) return true;
                    ++keyed;
                    if (!TermIsZero(e, a_row, a_w, why)) return false;   // a real term: no tie, the engine decides
                    if (kExpectedRows[static_cast<std::size_t>(a_row)].creator) {
                        if (a_firstRow < 0) a_firstRow = a_row;
                        if (e == main && a_mainRow < 0) a_mainRow = a_row;
                    }
                    return true;
                };
                const auto pByte = avk ? static_cast<std::uint8_t>(static_cast<std::int32_t>(m->data.primaryAV) & 0xFF)
                                       : static_cast<std::uint8_t>(0xFF);
                if (!one(RowForKey(arch, pByte, a_self, 0), 1.0f)) return nullptr;
                const auto sav = static_cast<std::int32_t>(m->data.secondaryAV);
                if (avk && sav != -1 &&
                    !one(RowForKey(arch, static_cast<std::uint8_t>(sav & 0xFF), a_self, 0), m->data.secondAVWeight))
                    return nullptr;
            }
            if (keyed < 2 || a_mainRow < 0 || a_firstRow == a_mainRow) return nullptr;
            return main;
        }

        std::set<std::pair<RE::FormID, RE::FormID>> g_tieLogged;   // guarded by g_healLogMx

        std::uint32_t ClassifyThunk(void* a_this, void* a_effect) {
            const auto vt  = *reinterpret_cast<std::uintptr_t*>(a_this);
            const auto oit = g_orig.find(vt);
            if (oit == g_orig.end()) {
                // Structurally unreachable (this thunk is only ever entered
                // through the ONE slot Install() wrote) -- see
                // core/AiCastSeats.cpp's file banner for why a lookup miss
                // recovers a REAL live original instead of fabricating a
                // classification-continue result.
                spdlog::error("[ch.8b seat 0] ClassifyThunk: vtable 0x{} not in the recorded set -- "
                              "recovering the LIVE original instead of fabricating a result.",
                              apmf::log::Hex(vt, 16));
                auto live = *reinterpret_cast<Classify_t*>(vt + kClassifySlot * sizeof(void*));
                return live(a_this, a_effect);
            }
            const auto orig = reinterpret_cast<Classify_t>(oit->second);

            auto*      bytes    = reinterpret_cast<std::byte*>(a_this);
            auto*      spellPtr = *reinterpret_cast<RE::MagicItem**>(bytes + kSpellOffset);
            auto*      ccPtr    = *reinterpret_cast<RE::CombatController**>(bytes + kCtrlOffset);
            auto*      selfFlag = reinterpret_cast<std::uint8_t*>(bytes + kSelfFlagOffset);
            const auto before   = *selfFlag;

            // ---- ABI v50 CARRIER ROW (H-C1 plan 1.4) ----
            // The deliberating actor's live, outranking claim drives a CARRIER copy and this resolver classifies that
            // copy: hand EVERY effect to KEEP-BEST with the spell's ONE Script row (9 any hostile, 22 beneficial) and do
            // not ask the engine's own keying (the chain is not called; carrier-probes-re.md 6.1: the visitor writes
            // nothing but through KEEP-BEST). ServeRowless's own call without the chain: the engine's KEEP-BEST still
            // picks which effect the item keeps. The self flag is not touched. Read from the snapshot's `carrier`
            // field, never from the raw flag. When the claim does not outrank, the engine classifies the copy alone
            // (Harbinger 1b) and EquipGate's carrier deny keeps the claim off that native-row item.
            if (g_carrierOk.load(std::memory_order_relaxed) && spellPtr && ccPtr && a_effect &&
                apmf::ControlMap::Get().ControlledCount() != 0) {
                auto  attPtr = ccPtr->attackerHandle.get();
                auto* actor  = attPtr.get();
                if (actor) {
                    const RE::FormID    fid       = actor->GetFormID();
                    const RE::FormID    spellForm = spellPtr->GetFormID();
                    apmf::CastSeatClaim seat{};
                    if (apmf::ControlMap::Get().TryGetCastSeatClaimForForm(fid, spellForm, seat) && seat.targetHandle &&
                        seat.carrier && seat.proxy == spellForm && ClaimOutranksClassify(fid, spellForm, oit->second, true)) {
                        const auto* eff     = reinterpret_cast<const RE::Effect*>(a_effect);
                        const bool  hostile = SpellHasHostileEffect(spellPtr);
                        const auto  row     = apmf::carrier::CarrierRowFor(hostile);
                        if (eff->baseEffect) g_keepBestRowless(a_this, eff, g_scriptRow[hostile ? 1 : 0], 1.0f);
                        t_served = static_cast<std::int8_t>(row);
                        // Explained-zero capture, as after the chain below: the lift must still explain a 0 (trap T9).
                        if (t_capArmed && static_cast<const RE::TESForm*>(spellPtr) == t_cap.spell) {
                            if (t_cap.count < apmf::castclassify::ScoreCapture::kMax)
                                t_cap.e[t_cap.count++] = { eff, *selfFlag, t_served, true };   // carrier: served row only
                            else
                                t_cap.overflow = true;
                        }
                        bool say = false;
                        {
                            std::scoped_lock lk(g_healLogMx);
                            say = g_carrierLogged.emplace(fid, spellForm).second;
                        }
                        if (say) {
                            int native = -1;
                            if (const auto* main = MainEffect(spellPtr); main && main->baseEffect) {
                                const auto* m    = main->baseEffect;
                                const auto  arch = static_cast<std::int32_t>(m->GetArchetype());
                                native = RowForKey(arch,
                                                   AvKeyed(arch) ? static_cast<std::uint8_t>(static_cast<std::int32_t>(m->data.primaryAV) & 0xFF)
                                                                 : static_cast<std::uint8_t>(0xFF),
                                                   before, static_cast<std::uint8_t>(m->IsHostile() ? 1 : 0));
                            }
                            spdlog::info("[ch.8b seat 0] 0x{} CLASSIFY carrier copy 0x{} '{}' of spell 0x{}: served Script row {} "
                                         "(every effect handed with that row), the engine's own keying is not asked (its main "
                                         "effect's native row would have been {}).",
                                         apmf::log::Hex(fid), apmf::log::Hex(spellForm),
                                         spellPtr->GetName() ? spellPtr->GetName() : "?", apmf::log::Hex(seat.spell), row,
                                         native >= 0 ? std::to_string(native) : std::string("none"));
                        }
                        return 1;   // the visitor's own "continue" (AE 0x81D9C1: the original returns 1 always)
                    }
                }
            }

            // Only a spell the ctor did NOT already mark self-delivery is ever a
            // candidate here -- a genuine self-heal needs no help (J9: forcing
            // +0x4c changes classification and nothing else, so touching an
            // already-1 flag would be a no-op at best; skipped outright rather
            // than risk any interaction with the ctor's own concentration flag
            // at +0x4d, which this file never reads or writes).
            //
            // DELIBERATELY NOT RESTORED after the call (a difference from the RE
            // notebook's own first-draft Q4 phrasing, "flip it for the duration of
            // the call, restore after"). P3.7 confirms the SAME reasoning applies
            // either way for THIS spell's classification pass -- +0x4c is read
            // ONLY inside this visitor and nowhere downstream -- but a spell with
            // MULTIPLE effects re-enters this thunk once PER EFFECT on the SAME
            // resolver object (same `this`, same spell). Delivery is a property of
            // the SPELL, not of one effect, so once the first effect's call proves
            // this resolver's spell is the claim's driven form, every LATER effect
            // of that same spell should see the identical answer -- restoring to 0
            // between effects would silently un-force every effect but the first.
            // Leaving it set is therefore the MORE correct reading for a
            // multi-effect heal, not merely an equally-safe shortcut; the `before
            // == 0` guard above already makes this idempotent (a spell already
            // forced to 1 by an earlier effect in the same pass is simply left
            // alone on the next).
            if (before == 0 && spellPtr && ccPtr) {
                if (auto attPtr = ccPtr->attackerHandle.get()) {
                    if (auto* actor = attPtr.get()) {
                        const RE::FormID fid       = actor->GetFormID();
                        const RE::FormID spellForm = spellPtr->GetFormID();
                        // feat/per-hand-cast-claims: matched by DRIVEN FORM (this
                        // resolver's own spell), not "the actor-wide best-basis
                        // claim" -- up to two kIntent_Cast claims can be live at
                        // once now (one per hand). Picking the highest-basis claim
                        // overall here would classify against the WRONG hand's
                        // claim whenever the other hand happens to have the higher
                        // basis. See ControlMap::TryGetCastSeatClaimForForm.
                        apmf::CastSeatClaim seat{};
                        // ABI v50: a carrier copy's decision was made (and counted) by the carrier branch above; when
                        // it did not outrank, the engine classifies the copy alone, so the force never runs for it.
                        if (apmf::ControlMap::Get().TryGetCastSeatClaimForForm(fid, spellForm, seat) && seat.targetHandle &&
                            !seat.carrier && ClaimOutranksClassify(fid, spellForm, oit->second, true)) {
                            // HOSTILE GUARD (2026-09-06, offense-seat-scope). The rescue
                            // exists SOLELY because the 23-row table has no row for
                            // (Health, self=0, hostile=0) -- a HOSTILE claim (e.g.
                            // Firebolt) already keys into an EXISTING row via its own
                            // hostile=1 bit (archetype<<16 | av<<8 | hostile<<1 |
                            // isSelfDelivery, Docs/STATUS.md) and needs no help. Forcing
                            // isSelfDelivery=1 on it would instead misclassify it into a
                            // (archetype, av, hostile=1, isSelfDelivery=1) row vanilla data
                            // never populates -- a hostile spell is never self-cast -- which
                            // could silently break an offense cast that already works today.
                            // Read the SAME "hostile" component the classifier's own key
                            // uses, via `RE::Effect::IsHostile()` -- a real, ordinary
                            // CommonLib method on the argument's OWN documented type (unlike
                            // this file's three raw CombatMagicItemData offsets, which have
                            // no header to check against); not a guess. A delivery-flip
                            // proxy (Heal Other/Healing Hands) is always non-hostile by
                            // construction (core/CastProxy.h only flips kSelf-delivery
                            // BENEFICIAL spells), so this guard costs that path nothing.
                            // NOTE: `Effect::IsHostile()` forwards to `baseEffect->IsHostile()`
                            // UNCONDITIONALLY (no null check of its own, per its CommonLib
                            // implementation) -- so `baseEffect` is null-checked HERE first,
                            // never assumed, before it is ever called.
                            const auto* eff     = reinterpret_cast<const RE::Effect*>(a_effect);
                            const bool  effHostile = eff && eff->baseEffect && eff->IsHostile();
                            // SPELL-LEVEL (mixed-hostility fix): the self flag persists across the spell's
                            // effects, so ANY hostile effect anywhere in the spell blocks the force, even when
                            // this effect is non-hostile (Holy Spirit: effect 0 non-hostile would otherwise set
                            // self=1 for hostile effects 1-3, which then key no row).
                            const bool  hostile = effHostile || SpellHasHostileEffect(spellPtr);
                            // PLACEMENT SPELLS ARE NEVER FORCED (86e3dvkwm, spell-level). Reanimate has ONE
                            // row, {Reanimate, OTHER, beneficial} (row 21): forcing self=1 would key no row
                            // at all and the claimed spell would get no item. Summon keys the same creator
                            // from both rows 14 and 15, so leaving it native changes nothing and keeps the
                            // engine's own key exactly. Checked on the whole spell, so no later effect of a
                            // placement spell can flip the flag either.
                            const bool placement = IsPlacementSpell(spellPtr);
                            if (placement) {
                                if (LogDue(fid, spellForm))
                                    spdlog::info(
                                        "[ch.8b seat 0] 0x{} CLASSIFY spell=0x{} '{}' selfFlag {} -- matches the live "
                                        "cast claim's driven form, a SUMMON / REANIMATE spell: NOT forced (it keys "
                                        "its own Summon / Reanimate row natively).",
                                        apmf::log::Hex(fid), apmf::log::Hex(spellForm),
                                        spellPtr->GetName() ? spellPtr->GetName() : "?", before);
                            } else if (!hostile) {
                                *selfFlag = 1;   // SET BEFORE CHAINING -- orig() reads this field itself
                                if (LogDue(fid, spellForm))
                                    spdlog::info(
                                        "[ch.8b seat 0] 0x{} CLASSIFY spell=0x{} '{}' selfFlag {}->{} "
                                        "(matches the live cast claim's driven form{}) -- this effect now "
                                        "keys into the SAME table row a self-heal uses (Restore/Ward/etc., "
                                        "creator 0x824510-family); nothing else about the row, score or "
                                        "duration changes.",
                                        apmf::log::Hex(fid), apmf::log::Hex(spellForm),
                                        spellPtr->GetName() ? spellPtr->GetName() : "?", before, *selfFlag,
                                        seat.proxy ? " -- via delivery-flip proxy" : "");
                            } else if (LogDue(fid, spellForm)) {
                                spdlog::info(
                                    "[ch.8b seat 0] 0x{} CLASSIFY spell=0x{} '{}' selfFlag {} -- matches "
                                    "the live cast claim's driven form but the {} is HOSTILE; NOT "
                                    "forced (the classify rescue only widens the non-hostile heal/buff-"
                                    "OTHER row -- a hostile claim already classifies correctly on its own).",
                                    apmf::log::Hex(fid), apmf::log::Hex(spellForm),
                                    spellPtr->GetName() ? spellPtr->GetName() : "?", before,
                                    effHostile ? "EFFECT" : "SPELL (hostile effect in spell)");
                            }
                        } else if (!seat.carrier && LogDue(fid, spellForm)) {   // a carrier copy has its own line
                            // Diagnostic only (never decisional): TryGetCastSeatClaimForForm
                            // just said no LIVE claim on this actor drives THIS spell. Peek
                            // the actor-wide floor (any hand) purely to keep the field log's
                            // existing distinction -- "the claim never even reached this
                            // seat" vs "a claim stands, but for a different spell" -- feat/
                            // per-hand-cast-claims made the FORCE decision above hand-exact,
                            // but this fallback log deliberately stays "any hand" (it is
                            // informational, not a bug: with two hands potentially claimed,
                            // reporting either one's driven form here is equally useful).
                            apmf::CastSeatClaim anySeat{};
                            if (apmf::ControlMap::Get().TryGetCastSeatClaim(fid, anySeat) && anySeat.targetHandle) {
                                const RE::FormID otherDriven = anySeat.proxy ? anySeat.proxy : anySeat.spell;
                                if (otherDriven != 0) {
                                    spdlog::info(
                                        "[ch.8b seat 0] 0x{} CLASSIFY spell=0x{} '{}' selfFlag {} -- a live cast "
                                        "claim stands (driven=0x{}) but names a DIFFERENT spell; not forced.",
                                        apmf::log::Hex(fid), apmf::log::Hex(spellForm),
                                        spellPtr->GetName() ? spellPtr->GetName() : "?", before,
                                        apmf::log::Hex(otherDriven));
                                }
                            }
                        }
                    }
                }
            }

            // ZERO TIE -> THE MAIN EFFECT (see ZeroTieMain). Only a live claim's driven form (the flip proxy, or
            // the original on a self cast), only while the claim outranks the source beneath this seat.
            if (spellPtr && ccPtr && a_effect && spellPtr->effects.size() >= 2 &&
                apmf::ControlMap::Get().ControlledCount() != 0) {
                auto  attPtr = ccPtr->attackerHandle.get();
                auto* actor  = attPtr.get();
                apmf::CastSeatClaim seat{};
                const RE::FormID    spellForm = spellPtr->GetFormID();
                if (actor && apmf::ControlMap::Get().TryGetCastSeatClaimForForm(actor->GetFormID(), spellForm, seat) &&
                    seat.targetHandle) {
                    int mainRow = -1, firstRow = -1;
                    if (const auto* main = ZeroTieMain(spellPtr, *selfFlag, mainRow, firstRow);
                        main && main != reinterpret_cast<const RE::Effect*>(a_effect) &&
                        ClaimOutranksClassify(actor->GetFormID(), spellForm, oit->second, false)) {
                        bool say = false;
                        {
                            std::scoped_lock lk(g_healLogMx);
                            say = g_tieLogged.emplace(actor->GetFormID(), spellForm).second;
                        }
                        if (say)
                            spdlog::info("[ch.8b seat 0] 0x{} '{}' ({:08X}): every keyed row term is 0, so the engine would keep "
                                         "the first effect's row {} ({}); only the main (costliest) effect, MGEF {:08X} row {}, "
                                         "is classified for this claim. The hand casts the spell as authored.",
                                         apmf::log::Hex(actor->GetFormID()), spellPtr->GetName() ? spellPtr->GetName() : "?",
                                         spellForm, firstRow, TermName(kRowTerm[static_cast<std::size_t>(firstRow)]),
                                         main->baseEffect->GetFormID(), mainRow);
                        return 1;   // the visitor's own "continue" (the original returns 1 always); not classified
                    }
                }
            }

            const auto r = orig(a_this, a_effect);   // THE ENGINE'S OWN CLASSIFICATION LOGIC, SEEING WHATEVER WE SET ABOVE
            t_served = -1;
            ServeUnclassedHeal(a_this, a_effect, spellPtr, ccPtr, *selfFlag, oit->second);
            ServeRowless(a_this, a_effect, spellPtr, ccPtr, *selfFlag, oit->second);
            // Explained-zero capture (passive record, no decision here): only for the form the 0x0C thunk
            // armed on this thread, so classification passes outside a score call never record.
            if (t_capArmed && spellPtr && static_cast<const RE::TESForm*>(spellPtr) == t_cap.spell) {
                if (t_cap.count < apmf::castclassify::ScoreCapture::kMax)
                    t_cap.e[t_cap.count++] = { reinterpret_cast<const RE::Effect*>(a_effect), *selfFlag, t_served };
                else
                    t_cap.overflow = true;
            }
            return r;
        }

        bool ReadIniFlag(const char* a_key, long a_default) {
            return GetPrivateProfileIntA("CastSeats", a_key, a_default, "Data/SKSE/Plugins/APMF.ini") != 0;
        }

        std::atomic<bool> g_installed{ false };

        // ====================================================================
        // THE SKILL GATE (feat/seat-unseated-casters, ABI v46). CombatMagicItemSkillChecker.
        //
        // Before the engine classifies a spell for an NPC it runs three tests in CombatInventory's
        // add-item (AE 0x811CC0, the SPEL case at 0x812156): the spell type is kSpell or kPoison
        // (MagicItem vfunc 0x53), its equip slot is one the inventory carries (AE 0x810340), and THIS
        // visitor walks the spell's effects. For each effect whose MGEF names a skill (EffectSetting
        // +0x78, data.associatedSkill, not -1) it stores
        //     ok = actor->GetActorValue(skill) >= float(MGEF minimum skill, +0xA8)
        // in its +0x20 byte and stops the walk at the first failure (returns 0). A spell that fails gets
        // NO combat item: it is never classified, scored or equipped, so no claim seat downstream ever
        // sees it. Field 11-23 (MFO _evidence/deck-run-1123): Jesper's claimed Blur and its flip proxy
        // were never classified in 6 s while 393 other classify lines ran on him.
        //
        // The object (the same on the three builds; ctor AE 0x81DE50 / SE 0x781AF0 / 1.7.104 0x833340):
        //   +0x00 vtable   AE 0x18D5138 / SE 0x1686C10 / 1.7.104 0x1953700 (RTTI CombatMagicItemSkillChecker)
        //   +0x10 Actor*   the inventory's owner       +0x18 MagicItem*   the spell
        //   +0x20 bool     the result, 1 at construction
        // Slot 1, `uint32(this, Effect*)`, 1 = continue: AE 0x81DE80 / SE 0x781B20 / 1.7.104 0x833370.
        // The caller reads only +0x20 after the walk (AE 0x81DEF0).
        //
        // THE SEAT. The engine answers first. Only when it fails an effect (returns 0, +0x20 now 0) and a
        // live kIntent_Cast claim on this actor drives exactly this spell (its proxy, else its spell) and
        // outranks the source beneath the seat, the byte is set back to 1 and the walk continues. WHETHER
        // an NPC may use a spell it knows is the claim's to say; the minimum skill is the AI's own
        // opinion on that. Nothing else of the item changes: classification, score, equip and cast are
        // the same seats as for any claimed spell.
        // DENY (the hole this opens, closed in core/EquipGate.cpp): the item outlives the claim for
        // the rest of the fight (the engine's rebuild keeps it). While no claim drives it, an item whose spell the engine's own test
        // refuses is never admitted at 0x0F (SkillGateRefuses below, the same test from form data).
        // ====================================================================
        constexpr REL::VariantID kSkillCheckerVtable = RE::VTABLE_CombatMagicItemSkillChecker[0];
        constexpr const char*    kSkillCheckerName   = ".?AVCombatMagicItemSkillChecker@@";
        constexpr std::uintptr_t kSkillActorOffset   = 0x10;   // RE::Actor*
        constexpr std::uintptr_t kSkillSpellOffset   = 0x18;   // RE::MagicItem*
        constexpr std::uintptr_t kSkillOkOffset      = 0x20;   // bool
        constexpr std::size_t    kSkillVisitSlot     = 1;

        using SkillVisit_t = std::uint32_t (*)(void*, void*);
        std::atomic<std::uintptr_t> g_skillOrig{ 0 };
        std::atomic<bool>           g_skillInstalled{ false };
        std::atomic<std::uint32_t>  g_skillAdmits{ 0 };
        // Every (actor, spell) this seat ever admitted. core/EquipGate.cpp refuses such an item at 0x0F while
        // no claim drives it and the engine's test still refuses the spell (SkillAdmitted). Bounded: when it
        // is full a NEW pair is not admitted (logged once), so the deny stays complete. Never cleared: a stale
        // pair costs one form-data re-check and denies nothing the engine would itself admit.
        constexpr std::size_t kSkillAdmittedMax = 1024;
        std::mutex                                  g_skillMx;
        std::set<std::pair<RE::FormID, RE::FormID>> g_skillAdmitted;   // guarded by g_skillMx
        std::atomic<bool>                           g_skillFullLogged{ false };

        // card 1dfcuabcr7c (H1): the seat's silent refusals, said for a CLAIM'S OWN form only. When the engine refused a
        // spell and this seat kept the refusal, and that spell IS the driven form (proxy, else spell) of a live cast
        // claim on one of the actor's hands, one line names why: no live claim drives this form by the seat's own
        // read (a claim that lapsed between the two reads), outranked by a source inside the seat, or the
        // admitted-pair record is full. A caster's many other refused spells (and a flip proxy's original) add nothing. Rate limited per (actor, spell, reason), 10 s. Combat thread:
        // two RCU reads and a leaf lock (no engine call, no log under it).
        enum class SkillKept : std::uint8_t { kNoClaimForForm = 1, kOutranked = 2, kRecordFull = 3 };
        std::mutex                                     g_skillKeptMx;   // LEAF lock
        std::unordered_map<std::uint64_t, std::uint64_t> g_skillKeptMs;  // (actor << 32 | spell) ^ reason -> last line
        constexpr std::uint64_t                        kSkillKeptLineMs = 10000;

        void NoteSkillRefusalKept(RE::Actor* a_actor, RE::MagicItem* a_spell, SkillKept a_why) {
            try {
                const RE::FormID fid       = a_actor->GetFormID();
                const RE::FormID spellForm = a_spell->GetFormID();
                auto&            cm        = apmf::ControlMap::Get();
                RE::FormID       cSpell = 0, cProxy = 0;
                bool             named  = false;
                for (const auto hand : { apmf::CastHand::kRight, apmf::CastHand::kLeft }) {
                    RE::FormID sp = 0, px = 0;
                    if (!cm.TryGetCastClaimForHand(fid, hand, sp, px)) continue;
                    if ((px ? px : sp) == spellForm) { named = true; cSpell = sp; cProxy = px; break; }
                }
                if (!named) return;
                const auto now = apmf::clock::MonotonicMs();
                {
                    std::scoped_lock lk(g_skillKeptMx);
                    if (g_skillKeptMs.size() > 1024) g_skillKeptMs.clear();   // bounded; a re-log beats growth
                    auto& last = g_skillKeptMs[((static_cast<std::uint64_t>(fid) << 32) | spellForm) ^
                                               (static_cast<std::uint64_t>(a_why) << 62)];
                    if (last != 0 && now - last < kSkillKeptLineMs) return;
                    last = now;
                }
                const RE::FormID driven = cProxy ? cProxy : cSpell;
                spdlog::info("[ch.8b skill gate] 0x{} '{}' spell 0x{} '{}': the engine REFUSED it a combat item and the "
                             "seat KEEPS that refusal -- {}. (claim spell 0x{}, driven 0x{}; at most every {} s per "
                             "actor, spell and reason.)",
                             apmf::log::Hex(fid), a_actor->GetName() ? a_actor->GetName() : "?",
                             apmf::log::Hex(spellForm), a_spell->GetName() ? a_spell->GetName() : "?",
                             a_why == SkillKept::kOutranked
                                 ? "the claim does not outrank the source answering inside the seat (Harbinger 1b)"
                             : a_why == SkillKept::kRecordFull
                                 ? "the admitted-pair record is full (see the error line)"
                                 : "the seat's own read found no live claim driving this form (it lapsed between the reads)",
                             apmf::log::Hex(cSpell), apmf::log::Hex(driven), kSkillKeptLineMs / 1000);
            } catch (...) {
            }
        }

        std::uint32_t SkillVisitThunk(void* a_this, void* a_effect) {
            const auto origAddr = g_skillOrig.load(std::memory_order_acquire);
            const auto orig     = reinterpret_cast<SkillVisit_t>(origAddr);
            const std::uint32_t r = orig(a_this, a_effect);   // the engine answers first
            if (r != 0 || !a_this) return r;
            auto* bytes = reinterpret_cast<std::byte*>(a_this);
            auto* ok    = reinterpret_cast<std::uint8_t*>(bytes + kSkillOkOffset);
            if (*ok != 0) return r;   // not the failure this seat knows (a 0 return always comes with ok == 0)
            auto* actor = *reinterpret_cast<RE::Actor**>(bytes + kSkillActorOffset);
            auto* spell = *reinterpret_cast<RE::MagicItem**>(bytes + kSkillSpellOffset);
            if (!actor || !spell) return r;
            const RE::FormID fid       = actor->GetFormID();
            const RE::FormID spellForm = spell->GetFormID();
            apmf::CastSeatClaim seat{};
            if (!apmf::ControlMap::Get().TryGetCastSeatClaimForForm(fid, spellForm, seat)) {
                NoteSkillRefusalKept(actor, spell, SkillKept::kNoClaimForForm);
                return r;
            }
            if (!ClaimOutranksClassify(fid, spellForm, origAddr, false)) {
                NoteSkillRefusalKept(actor, spell, SkillKept::kOutranked);
                return r;
            }
            bool first = false, room = true;
            {
                std::scoped_lock lk(g_skillMx);
                if (!g_skillAdmitted.contains({ fid, spellForm })) {
                    room = g_skillAdmitted.size() < kSkillAdmittedMax;
                    if (room) first = g_skillAdmitted.emplace(fid, spellForm).second;
                }
            }
            if (!room) {
                if (!g_skillFullLogged.exchange(true))
                    spdlog::error("[ch.8b skill gate] the admitted-pair record is FULL ({} pairs): 0x{} spell 0x{} and "
                                  "every later new pair is NOT admitted this session (the engine's refusal stands), so "
                                  "the 0x0F deny for unclaimed admitted items stays complete.",
                                  kSkillAdmittedMax, apmf::log::Hex(fid), apmf::log::Hex(spellForm));
                NoteSkillRefusalKept(actor, spell, SkillKept::kRecordFull);
                return r;
            }
            *ok = 1;
            g_skillAdmits.fetch_add(1, std::memory_order_relaxed);
            if (first) {
                const auto* eff  = reinterpret_cast<const RE::Effect*>(a_effect);
                const auto* mgef = eff ? eff->baseEffect : nullptr;
                const auto  av   = mgef ? mgef->data.associatedSkill : RE::ActorValue::kNone;
                auto*       avo  = actor->AsActorValueOwner();
                const float have = av != RE::ActorValue::kNone && avo ? avo->GetActorValue(av) : 0.0f;
                spdlog::info("[ch.8b skill gate] 0x{} '{}' spell 0x{} '{}'{}: the engine REFUSED it a combat item (effect "
                             "0x{} needs skill AV {} >= {}, he has {:.0f}) -> ADMITTED, a live cast claim drives this "
                             "form. Classification, score, equip and cast are the usual seats. (First time for this "
                             "actor and spell; {} admission(s) since load.)",
                             apmf::log::Hex(fid), actor->GetName() ? actor->GetName() : "?", apmf::log::Hex(spellForm),
                             spell->GetName() ? spell->GetName() : "?", seat.proxy ? " (delivery-flip proxy)" : "",
                             apmf::log::Hex(mgef ? mgef->GetFormID() : 0), static_cast<std::int32_t>(av),
                             mgef ? mgef->data.minimumSkill : 0, have,
                             g_skillAdmits.load(std::memory_order_relaxed));
            }
            return 1;   // continue the walk: a later effect that fails comes back here
        }

    }

    bool SkillGateInstalled() { return g_skillInstalled.load(std::memory_order_acquire); }

    bool SkillAdmitted(RE::FormID a_actor, RE::FormID a_spell) {
        if (g_skillAdmits.load(std::memory_order_relaxed) == 0) return false;   // the common case: nothing ever admitted
        std::scoped_lock lk(g_skillMx);
        return g_skillAdmitted.contains({ a_actor, a_spell });
    }

    bool SkillGateRefuses(RE::Actor* a_actor, const RE::MagicItem* a_spell, SkillGateWhy* a_why) {
        if (!a_actor || !a_spell) return false;
        auto* avo = a_actor->AsActorValueOwner();
        if (!avo) return false;
        for (const auto* eff : a_spell->effects) {
            if (!eff || !eff->baseEffect) continue;
            const auto av = eff->baseEffect->data.associatedSkill;
            if (av == RE::ActorValue::kNone) continue;
            const float have = avo->GetActorValue(av);
            const auto  need = eff->baseEffect->data.minimumSkill;
            if (have >= static_cast<float>(need)) continue;
            if (a_why) {
                a_why->effect = eff->baseEffect->GetFormID();
                a_why->av     = static_cast<std::int32_t>(av);
                a_why->need   = need;
                a_why->have   = have;
            }
            return true;
        }
        return false;
    }

    namespace {
        // The engine's equip-slot test of add-item (AE 0x810340, `bool(CombatInventory*, BGSEquipSlot*)`), from form
        // data. The inventory's slot list (+0xE0) is a pointer to its owner's RACE equip slots (AE 0x810A97 /
        // 0x80F088: `[actor+0x1F8] + 0x410`, TESRace::equipSlots). A slot with parents asks each parent and
        // answers its "use all parents" flag unless a parent answers otherwise; a slot without parents is carried
        // when it is in the list. A null slot is not carried.
        bool SlotCarried(const RE::BSTArray<RE::BGSEquipSlot*>& a_slots, const RE::BGSEquipSlot* a_slot, int a_depth) {
            if (!a_slot || a_depth > 8) return false;
            if (!a_slot->parentSlots.empty()) {
                const bool all = a_slot->flags.any(RE::BGSEquipSlot::Flag::kUseAllParents);
                for (const auto* p : a_slot->parentSlots)
                    if (SlotCarried(a_slots, p, a_depth + 1) != all) return !all;
                return all;
            }
            for (const auto* s : a_slots)
                if (s == a_slot) return true;
            return false;
        }
    }

    std::string DescribeAdmission(RE::Actor* a_actor, const RE::MagicItem* a_spell) {
        if (!a_actor || !a_spell) return {};
        const auto  type = a_spell->GetSpellType();
        std::string s;
        if (type != RE::MagicSystem::SpellType::kSpell && type != RE::MagicSystem::SpellType::kPoison)
            s = fmt::format(" Engine item tests: spell type {} is not kSpell, so the combat AI gives it NO item (no seat "
                            "changes that).",
                            static_cast<std::int32_t>(type));
        if (const auto* spellItem = a_spell->As<RE::SpellItem>()) {
            const auto* race = a_actor->GetRace();
            const auto* slot = spellItem->GetEquipSlot();
            if (race && !SlotCarried(race->equipSlots, slot, 0))
                s += fmt::format(" Engine item tests: its equip slot 0x{} is NOT one his race carries, so the combat AI "
                                 "gives it NO item (no seat changes that).",
                                 apmf::log::Hex(slot ? slot->GetFormID() : 0));
        }
        SkillGateWhy why{};
        if (SkillGateRefuses(a_actor, a_spell, &why))
            s += fmt::format(" Engine item tests: the minimum-skill test REFUSES this spell (effect 0x{} needs skill AV "
                             "{} >= {}, he has {:.0f}); {}.",
                             apmf::log::Hex(why.effect), why.av, why.need, why.have,
                             SkillGateInstalled() ? "the skill-gate seat admits it while this claim drives it"
                                                  : "the skill-gate seat is NOT installed, so it gets no combat item");
        // ABI v50: the magicka capacity gate after classification (an engine call: game thread, see the header).
        CapacityWhy cap{};
        CapacityRefuses(a_actor, a_spell, &cap);
        s += CapacitySentence(cap, false);
        return s;
    }

    // ---- THE MAGICKA CAPACITY GATE (ABI v50) ----
    namespace {
        // The minimum cast time GMST of the row KEEP-BEST will keep for a CLAIMED `a_spell` (seat 0 keys it with the
        // delivery's self flag, forced to 1 for a beneficial non-placement claim), when every creator row its effects
        // can key carries the same GMST; null when they differ or the GMSTs were not found. A spell that keys no
        // creator row is served on a Script row (rowless) or the Restore row (heal): both carry the default.
        const RE::Setting* ClaimedMinCast(const RE::MagicItem* a_spell) {
            if (!g_rowMinCastOk || !a_spell) return nullptr;
            const bool         hostile = SpellHasHostileEffect(a_spell);
            const std::uint8_t self =
                (a_spell->GetDelivery() == RE::MagicSystem::Delivery::kSelf || (!hostile && !IsPlacementSpell(a_spell))) ? 1 : 0;
            const RE::Setting* found = nullptr;
            bool               mixed = false;
            auto take = [&](int a_row) {
                if (a_row < 0 || !kExpectedRows[static_cast<std::size_t>(a_row)].creator) return;
                const auto* s = g_rowMinCast[static_cast<std::size_t>(a_row)];
                if (!found) found = s;
                else if (found != s) mixed = true;
            };
            for (const auto* e : a_spell->effects) {
                if (!e || !e->baseEffect) continue;
                const auto* m    = e->baseEffect;
                const auto  arch = static_cast<std::int32_t>(m->GetArchetype());
                const auto  host = static_cast<std::uint8_t>(m->IsHostile() ? 1 : 0);
                const bool  avk  = AvKeyed(arch);
                take(RowForKey(arch, avk ? static_cast<std::uint8_t>(static_cast<std::int32_t>(m->data.primaryAV) & 0xFF)
                                         : static_cast<std::uint8_t>(0xFF),
                               self, host));
                const auto sav = static_cast<std::int32_t>(m->data.secondaryAV);
                if (avk && sav != -1) take(RowForKey(arch, static_cast<std::uint8_t>(sav & 0xFF), self, host));
            }
            if (mixed) return nullptr;
            return found ? found : g_rowMinCast[hostile ? kScriptHostileRow : kScriptBeneficialRow];
        }
    }

    bool CapacityRefuses(RE::Actor* a_actor, const RE::MagicItem* a_spell, CapacityWhy* a_why, bool a_scriptRow) {
        CapacityWhy w{};
        if (a_actor && a_spell) {
            const auto type = a_spell->GetSpellType();
            w.asked = type == RE::MagicSystem::SpellType::kSpell || type == RE::MagicSystem::SpellType::kLesserPower ||
                      type == RE::MagicSystem::SpellType::kPoison;   // the cost AV is Magicka (AE 0x5C6670)
            if (w.asked) {
                w.concentration = a_spell->GetCastingType() == RE::MagicSystem::CastingType::kConcentration;
                if (auto* avo = a_actor->AsActorValueOwner()) {
                    w.permanent = avo->GetPermanentActorValue(RE::ActorValue::kMagicka);
                    w.current   = avo->GetActorValue(RE::ActorValue::kMagicka);
                }
                // The one new id-based engine call of ABI v50, verified once (VerifiedAddresses row
                // CastClassify.MagicItem.CalculateCost). Refused -> "not read", never a guessed cost. Gated on
                // RuntimeSupported() first (review F8): the fork's Relocation makes an id miss FATAL, so it is never
                // constructed on a runtime outside the three proven builds.
                static const bool costOk = apmf::allowance::RuntimeSupported() && apmf::allowance::SeatVerified(
                    REL::Relocation<std::uintptr_t>{ RE::Offset::MagicItem::CalculateCost }.address(),
                    "CastClassify.MagicItem.CalculateCost");
                if (costOk) {
                    w.cost     = a_spell->CalculateMagickaCost(a_actor);
                    w.costRead = true;
                }
                if (w.concentration) {
                    const RE::Setting* f = a_scriptRow ? (g_rowMinCastOk ? g_rowMinCast[kScriptBeneficialRow] : nullptr)
                                                       : ClaimedMinCast(a_spell);
                    w.factorKnown = f != nullptr;
                    if (f) w.factor = f->GetFloat();
                }
            }
        }
        const auto v = !w.asked     ? apmf::carrier::Capacity::kNotAsked
                       : !w.costRead ? apmf::carrier::Capacity::kNotJudged
                                     : apmf::carrier::CapacityVerdict(true, w.cost, w.permanent, w.concentration,
                                                                      w.factorKnown, w.factor);
        w.verdict = static_cast<std::uint8_t>(v);
        if (a_why) *a_why = w;
        return v == apmf::carrier::Capacity::kRefuses;
    }

    std::string CapacitySentence(const CapacityWhy& a_why, bool a_carrier) {
        using apmf::carrier::Capacity;
        const auto v = static_cast<Capacity>(a_why.verdict);
        if (v == Capacity::kNotAsked) return {};
        const float real = apmf::carrier::CapacityCost(a_why.cost, a_why.concentration, a_why.factor);
        const std::string costText =
            a_why.concentration && a_why.factorKnown
                ? fmt::format("real cost {:.1f} ({:.1f} per second x the row's minimum cast time {:.2f})", real, a_why.cost, a_why.factor)
                : fmt::format("real cost {:.1f}", a_why.cost);
        if (v == Capacity::kNotJudged) {
            if (!a_why.costRead)
                return " Engine item tests: magicka capacity: real cost not read on this runtime (row refused), NOT judged.";
            return fmt::format(" Engine item tests: concentration: the engine multiplies the cost ({:.1f} per second) by a "
                               "factor this replica does not have (the effects key rows with different minimum cast times), "
                               "capacity NOT judged (permanent magicka {:.0f}).",
                               a_why.cost, a_why.permanent);
        }
        if (v == Capacity::kRefuses) {
            if (a_carrier)
                return fmt::format(" NO ITEM WILL BE BUILT (magicka capacity: permanent {:.0f} < {}). The carrier row does not "
                                   "change the capacity gate.",
                                   a_why.permanent, costText);
            return fmt::format(" Engine item tests: magicka capacity: permanent pool {:.0f} < {} (a temporary fortify or lend "
                               "does not count; current magicka {:.0f}), so the combat AI gives it NO item (no seat changes "
                               "that).",
                               a_why.permanent, costText, a_why.current);
        }
        // kPasses: nothing for DescribeAdmission, a short confirmation on the carrier line.
        return a_carrier ? fmt::format(" Magicka capacity: permanent {:.0f} >= {}, item expected.", a_why.permanent, costText)
                         : std::string{};
    }

    // ---- THE CARRIER ROW (ABI v50) ----
    bool SpellHealShaped(const RE::MagicItem* a_spell) {
        if (!a_spell) return false;
        for (const auto* e : a_spell->effects)
            if (LooseHealShaped(e)) return true;
        return false;
    }

    void ArmCarrier() {
        const char* why = nullptr;
        if (!ReadIniFlag("EnableCarrierRow", 1))
            why = "[CastSeats] EnableCarrierRow=0 (set in APMF.ini)";
        else if (g_orig.empty())
            why = "seat 0 (classify) is not installed on this runtime";
        else if (!g_rowlessOk)
            why = "the rowless Script row substitution is not enabled (KEEP-BEST self-check or the live classify table, see "
                  "the [ch.8b seat 0] lines)";
        else if (!apmf::equipgate::ScriptItemsHooked())
            why = "the Script item vtables do not both carry EquipGate's 0x0F seat";
        else if ((apmf::castseats::CoverageMask() & APMF_API::kCastSeat_Script) == 0)
            why = "the Script caster seats are not installed (kCastSeat_Script clear)";
        if (why) {
            g_carrierWhy.store(why, std::memory_order_release);
            spdlog::warn("[ch.8b carrier] NOT armed (ABI v50): {} -- a kCastFlag_CarrierRow request is refused and "
                         "kCastSeat_CarrierRow is not reported.",
                         why);
            return;
        }
        g_carrierWhy.store("", std::memory_order_release);
        g_carrierOk.store(true, std::memory_order_release);
        spdlog::info("[ch.8b carrier] armed (ABI v50): a kCastFlag_CarrierRow claim drives a pool copy keyed on Script row 9 "
                     "(hostile) / 22 (beneficial); the Script item is admitted on the claimed hand past the shared timer and "
                     "the foe tests. Explained-zero lift {}. Capacity replica: real cost {}, concentration factor {}.",
                     g_zeroModelOk.load(std::memory_order_acquire)
                         ? "verified"
                         : "NOT verified on this runtime: a carrier copy whose Script row term (aiScore) is 0 scores 0 and "
                           "may never be selected (no fallback)",
                     "read through the CastClassify.MagicItem.CalculateCost row (checked at the first use)",
                     g_rowMinCastOk ? "known (row GMSTs)" : "NOT known (concentration not judged)");
    }

    bool CarrierArmed() { return g_carrierOk.load(std::memory_order_acquire); }

    const char* CarrierNotArmedReason() { return g_carrierWhy.load(std::memory_order_acquire); }

    void InstallSkillGate() {
        if (REL::Module::IsVR()) return;
        const auto ver = REL::Module::get().version();
        if (!(ver == REL::Version{ 1, 6, 1170, 0 }) && !(ver == REL::Version{ 1, 5, 97, 0 }) &&
            !allowance::IsRuntime1_7_104()) {
            spdlog::warn("[ch.8b skill gate] runtime {} -- the CombatMagicItemSkillChecker layout (+0x10 / +0x18 / +0x20) "
                         "is read on 1.6.1170, 1.6.1179, 1.5.97 and 1.7.104 only. NOT installed: a claimed spell above the NPC's "
                         "minimum skill gets no combat item on this runtime.",
                         ver.string("."));
            return;
        }
        if (g_skillInstalled.load(std::memory_order_acquire)) return;
        if (!ReadIniFlag("EnableSkillGateSeat", 1)) {
            spdlog::info("[ch.8b skill gate] disabled by [CastSeats] EnableSkillGateSeat=0 -- a claimed spell whose "
                         "effect has a minimum skill above the NPC's gets no combat item, as in the unmodified engine.");
            return;
        }
        REL::Relocation<std::uintptr_t> vt{ kSkillCheckerVtable };
        if (vt.address() == 0 || !allowance::SeatVerified(vt.address(), "CastClassify.CombatMagicItemSkillChecker")) {
            spdlog::error("[ch.8b skill gate] NOT installed (self-check refused the CombatMagicItemSkillChecker vtable). "
                          "A claimed spell above the NPC's minimum skill gets no combat item.");
            return;
        }
        const char* name = ResolveMangledName(vt.address());
        if (!name || std::strcmp(name, kSkillCheckerName) != 0) {
            spdlog::error("[ch.8b skill gate] vtable 0x{} did NOT resolve to the RTTI name '{}' (got '{}') -- REFUSED, "
                          "not installed.",
                          apmf::log::Hex(vt.address(), 16), kSkillCheckerName, name ? name : "<unresolved>");
            return;
        }
        // The thunk reads g_skillOrig, so the slot's live value is stored BEFORE the slot is written (a
        // visit racing the write then still finds an original to call).
        const auto live = *reinterpret_cast<std::uintptr_t*>(vt.address() + kSkillVisitSlot * sizeof(void*));
        g_skillOrig.store(live, std::memory_order_release);
        const auto prev = vt.write_vfunc(kSkillVisitSlot, &SkillVisitThunk);
        if (prev != live) g_skillOrig.store(prev, std::memory_order_release);
        apmf::sources::NoteVfunc(apmf::sources::Facet::kCast, "CastClassify.CombatMagicItemSkillChecker.Visit",
                                 vt.address(), kSkillVisitSlot,
                                 SKSE::stl::unrestricted_cast<std::uintptr_t>(&SkillVisitThunk), prev);
        g_skillInstalled.store(true, std::memory_order_release);
        spdlog::info("[ch.8b skill gate] installed on CombatMagicItemSkillChecker (RTTI-name-verified, vtable 0x{}, slot "
                     "{}). The engine gives an NPC no combat item for a spell with an effect whose minimum skill is "
                     "above his; a live kIntent_Cast claim's driven form now passes that test. One line per (actor, "
                     "spell) the first time it does; without a claim such an item is refused at 0x0F.",
                     apmf::log::Hex(vt.address(), 16), kSkillVisitSlot);
    }

    void Install() {
        if (REL::Module::IsVR()) {
            spdlog::warn("[ch.8b seat 0] VR runtime -- the CombatMagicItemData vtable/offsets are AE-only "
                         "verified; SEAT 0 (classify) was NOT installed. A heal-OTHER spell will not get a "
                         "combat-AI item on this runtime; the direct-force degrade path is unaffected.");
            return;
        }
        // Exact-binary gate (CLAUDE.md rule 11). NOT REL::Module::IsAE()/IsSE():
        // in the pinned 3.7.0 Relocation.h:899-912 IsAE() is any 1.6.x and IsSE()
        // is the `default:` arm (1.7.104 lands there -- though it never reaches
        // this gate: with no address library CommonLib terminates at SKSE::Init
        // with the address-library dialog, src/SKSE/API.cpp:78-79). The gate is
        // for the binaries that DO load: the three offsets are disassembly-
        // confirmed on exactly 1.6.1170 and 1.5.97; any other 1.6.x/1.5.x is
        // refused by name, nothing is guessed. core/AiCastSeats.cpp's Group C
        // gate and plugin.cpp's `[runtime]` startup line apply this same
        // two-version predicate.
        // F2b (2026-10-05): 1.7.104 opens too -- the ctor (AE 0x81D5A0 / 1.7.104 0x832A90),
        // the slot-1 visitor (0x81D830 / 0x832D20) and KeepBestRow (45325) are instruction-
        // for-instruction identical with every displacement, and the classify table (382289)
        // holds the same 23 rows (Docs/VERIFIED-ADDRESSES.md "1.7.104 proof").
        const auto ver       = REL::Module::get().version();
        const bool onAE1170  = allowance::IsRuntimeAE1_6();   // 1.6.1170 or 1.6.1179
        const bool onSE597   = ver == REL::Version{ 1, 5, 97, 0 };
        const bool on17104   = allowance::IsRuntime1_7_104();
        if (!onAE1170 && !onSE597 && !on17104) {
            spdlog::warn("[ch.8b seat 0] runtime {} -- the +0x10/+0x18/+0x4c CombatMagicItemData offsets "
                         "this seat reads are disassembly-CONFIRMED on 1.6.1170, 1.6.1179, 1.5.97 and 1.7.104 only. "
                         "Refusing to install rather than guess a struct layout carries across runtimes "
                         "unchanged (CLAUDE.md rule 11). Heal-OTHER stays absent on this runtime; the "
                         "direct-force degrade path is unaffected.",
                         ver.string("."));
            return;
        }
        if (g_installed.exchange(true)) return;

        if (!ReadIniFlag("EnableSeat0Classify", 1)) {
            spdlog::info("[ch.8b seat 0] disabled by [CastSeats] EnableSeat0Classify=0 -- a heal-OTHER "
                         "spell will not get a combat-AI item; the direct-force degrade path is unaffected.");
            return;
        }

        REL::Relocation<std::uintptr_t> vt{ kCombatMagicItemDataVtable };
        // Belt-and-braces, UNREACHABLE by construction (Fable tier-3 on c70767c,
        // SEV-4): in the pinned 3.7.0 a VariantID does NOT resolve to null for a
        // missing id -- `VariantID::address()` (Relocation.h:1535) is zero only
        // when `id()` is zero, and `IDDatabase::id2offset` (:1069-1095)
        // `report_and_fail`s past the end and otherwise `lower_bound`s with NO
        // equality check off VR (a missing id silently yields the next id's
        // offset). A missing library FILE terminates the process in SKSE::Init
        // (src/SKSE/API.cpp:78-79) before this runs. The REAL guard against a
        // wrong-id resolve is the RTTI mangled-name compare just below. This zero
        // test only keeps ResolveMangledName from walking near null if CommonLib's
        // runtime enum ever returned something outside its three arms.
        if (vt.address() == 0) {
            spdlog::error("[ch.8b seat 0] CombatMagicItemData VariantID resolved to ZERO on {} -- REFUSED (not "
                          "installed; never a blind vtable read). Not the missing-id case (3.7.0 "
                          "report_and_fails or mis-resolves that one, never nulls it): REL::Module::"
                          "GetRuntime() returned no AE/SE/VR arm -- investigate CommonLib, not the library.",
                          ver.string("."));
            return;
        }
        if (!allowance::SeatVerified(vt.address(), "CastClassify.CombatMagicItemData")) {
            spdlog::error("[ch.8b seat 0] CLASSIFY NOT installed (self-check refused the CombatMagicItemData vtable).");
            return;
        }
        const char* name = ResolveMangledName(vt.address());
        if (!name || std::strcmp(name, kExpectedMangledName) != 0) {
            spdlog::error("[ch.8b seat 0] CombatMagicItemData vtable 0x{} did NOT resolve to the expected "
                          "RTTI name '{}' (got '{}') -- REFUSED (not installed; never a blind vtable write).",
                          apmf::log::Hex(vt.address(), 16), kExpectedMangledName, name ? name : "<unresolved>");
            return;
        }

        // Unclassed-heal serving (see ServeUnclassedHeal). Optional: if either piece fails its
        // check, seat 0 still installs and only this part is refused, loudly.
        {
            REL::Relocation<std::uintptr_t> kb{ kKeepBestRow };
            REL::Relocation<std::uintptr_t> tbl{ kClassifyTable };
            const auto row  = tbl.address() + kRestoreHealthRow * kRowSize;
            const auto next = row + kRowSize;   // row 11: ValueModifier / Magicka, the same Restore creator
            const bool rowOk =
                tbl.address() != 0 && *reinterpret_cast<const std::uint32_t*>(row) == 0 &&
                *reinterpret_cast<const std::int32_t*>(row + 4) == static_cast<std::int32_t>(RE::ActorValue::kHealth) &&
                *reinterpret_cast<const std::uint8_t*>(row + 8) == 1 && *reinterpret_cast<const std::uint8_t*>(row + 9) == 0 &&
                *reinterpret_cast<const float*>(row + 0xC) == 1.0f && *reinterpret_cast<const std::uintptr_t*>(row + 0x18) != 0 &&
                *reinterpret_cast<const std::int32_t*>(next + 4) == static_cast<std::int32_t>(RE::ActorValue::kMagicka) &&
                *reinterpret_cast<const std::uintptr_t*>(next + 0x18) == *reinterpret_cast<const std::uintptr_t*>(row + 0x18);
            if (!allowance::SeatVerified(kb.address(), "CastClassify.KeepBestRow")) {
                spdlog::error("[ch.8b seat 0] unclassed-heal serving NOT enabled (self-check refused KeepBestRow).");
            } else if (!rowOk) {
                spdlog::error("[ch.8b seat 0] unclassed-heal serving NOT enabled: classify table row {} at 0x{} is not "
                              "{{ValueModifier, Health, self, beneficial, weight 1, Restore creator}}.",
                              kRestoreHealthRow, apmf::log::Hex(row, 16));
            } else {
                g_keepBest   = reinterpret_cast<KeepBest_t>(kb.address());
                g_restoreRow = reinterpret_cast<const void*>(row);
                spdlog::info("[ch.8b seat 0] unclassed-heal serving enabled (KeepBestRow 0x{}, Restore-Health row 0x{}).",
                             apmf::log::Hex(kb.address(), 16), apmf::log::Hex(row, 16));
            }
        }

        // Rowless row substitution (see ServeRowless). Optional like the heal road: refused alone, loudly,
        // if KeepBestRow fails the self-check or the LIVE table differs from kExpectedRows in any row
        // (archetype, AV, self, hostile, creator null or not) -- the substitution decision is made from
        // kExpectedRows, so it is only sound while the engine's table is exactly that. Both Script rows
        // must carry the same non-null creator (the one Script item / caster family).
        {
            REL::Relocation<std::uintptr_t> kb{ kKeepBestRow };
            REL::Relocation<std::uintptr_t> tbl{ kClassifyTable };
            std::string                     bad;
            if (tbl.address() == 0) bad = "classify table resolved to 0";
            for (std::size_t i = 0; bad.empty() && i < kTableRows; ++i) {
                const auto  r  = tbl.address() + i * kRowSize;
                const auto& ex = kExpectedRows[i];
                const auto  arch = *reinterpret_cast<const std::int32_t*>(r);
                const auto  av   = *reinterpret_cast<const std::int32_t*>(r + 4);
                const auto  self = *reinterpret_cast<const std::uint8_t*>(r + 8);
                const auto  host = *reinterpret_cast<const std::uint8_t*>(r + 9);
                const bool  cr   = *reinterpret_cast<const std::uintptr_t*>(r + 0x18) != 0;
                if (arch != ex.arch || av != ex.av || self != ex.self || host != ex.hostile || cr != ex.creator)
                    bad = fmt::format("row {} is {{arch {}, av {}, self {}, hostile {}, creator {}}}, expected "
                                      "{{arch {}, av {}, self {}, hostile {}, creator {}}}",
                                      i, arch, av, self, host, cr, ex.arch, ex.av, ex.self, ex.hostile, ex.creator);
            }
            const auto rowB = tbl.address() + kScriptBeneficialRow * kRowSize;
            const auto rowH = tbl.address() + kScriptHostileRow * kRowSize;
            if (bad.empty() &&
                *reinterpret_cast<const std::uintptr_t*>(rowB + 0x18) != *reinterpret_cast<const std::uintptr_t*>(rowH + 0x18))
                bad = "the two Script rows (9, 22) do not share one creator";
            if (!allowance::SeatVerified(kb.address(), "CastClassify.KeepBestRow.Rowless")) {
                spdlog::error("[ch.8b seat 0] rowless row substitution NOT enabled (self-check refused KeepBestRow).");
            } else if (!bad.empty()) {
                spdlog::error("[ch.8b seat 0] rowless row substitution NOT enabled: classify table at 0x{}: {}. A claimed "
                              "spell with no caster row stays without an item (never a guessed row).",
                              apmf::log::Hex(tbl.address(), 16), bad);
            } else {
                g_keepBestRowless = reinterpret_cast<KeepBest_t>(kb.address());
                g_scriptRow[0]    = reinterpret_cast<const void*>(rowB);
                g_scriptRow[1]    = reinterpret_cast<const void*>(rowH);
                g_rowlessOk       = true;
                // ABI v50: the rows' minimum cast time GMSTs (the concentration cost factor). The two Script rows must be
                // fCombatMagicDefaultMinCastTime (DISASM on all three runtimes), every row an fCombatMagic*MinCastTime.
                std::string mcBad;
                for (std::size_t i = 0; i < kTableRows; ++i) {
                    const auto* s = *reinterpret_cast<const RE::Setting* const*>(tbl.address() + i * kRowSize + 0x10);
                    const std::string_view n = s ? std::string_view(s->GetName()) : std::string_view{};
                    const bool script = i == kScriptHostileRow || i == kScriptBeneficialRow;
                    if (!s || !n.starts_with("fCombatMagic") || !n.ends_with("MinCastTime") ||
                        (script && n != "fCombatMagicDefaultMinCastTime")) {
                        if (mcBad.empty()) mcBad = fmt::format("row {} +0x10 is {}", i, s ? fmt::format("'{}'", n) : "null");
                        continue;
                    }
                    g_rowMinCast[i] = s;
                }
                g_rowMinCastOk = mcBad.empty();
                if (g_rowMinCastOk)
                    spdlog::info("[ch.8b seat 0] capacity replica: every row's minimum cast time GMST found (the Script rows' "
                                 "fCombatMagicDefaultMinCastTime = {:.2f}).",
                                 g_rowMinCast[kScriptBeneficialRow]->GetFloat());
                else
                    spdlog::warn("[ch.8b seat 0] capacity replica: {}: a Concentration spell's capacity is NOT judged "
                                 "(never a guessed factor).",
                                 mcBad);
                spdlog::info("[ch.8b seat 0] rowless row substitution enabled (KeepBestRow 0x{}, Script rows 0x{} "
                             "beneficial / 0x{} hostile; all 23 table rows match).",
                             apmf::log::Hex(kb.address(), 16), apmf::log::Hex(rowB, 16), apmf::log::Hex(rowH, 16));
            }
        }

        // Explained-zero term model (ClickUp 1dfcuabbt0n / 1dfcuabbt0p). Refused alone, loudly: a claimed
        // spell the engine scores exactly 0 then stays at 0 (the D1 rule), never a guessed explanation.
        {
            REL::Relocation<std::uintptr_t> tbl{ kClassifyTable };
            const std::string bad = VerifyZeroModel(tbl.address());
            if (bad.empty()) {
                g_zeroModelOk.store(true, std::memory_order_release);
                spdlog::info("[ch.8b seat 0] explained-zero model VERIFIED on {} (classify table 0x{}: 23 rows, the "
                             "magnitude / cost / aiScore term classes and their code bytes match). A claimed spell the "
                             "engine scores exactly 0 for its own data reasons can be lifted (core/EquipPreference.cpp).",
                             ver.string("."), apmf::log::Hex(tbl.address(), 16));
            } else {
                spdlog::error("[ch.8b seat 0] explained-zero model NOT verified on {}: {}. A claimed spell the engine "
                              "scores exactly 0 stays at 0 on this runtime (never a guessed explanation).",
                              ver.string("."), bad);
            }
        }

        g_orig[vt.address()] = vt.write_vfunc(kClassifySlot, &ClassifyThunk);
        apmf::sources::NoteVfunc(apmf::sources::Facet::kCast, "CastClassify.CombatMagicItemData.Classify", vt.address(),
                                 kClassifySlot, SKSE::stl::unrestricted_cast<std::uintptr_t>(&ClassifyThunk), g_orig[vt.address()]);

        spdlog::info("[ch.8b seat 0] CLASSIFY installed on CombatMagicItemData (RTTI-name-verified, vtable "
                     "0x{}), slot {} -- while a kIntent_Cast claim stands, its driven spell's effects "
                     "classify into the SAME engine table row a self-heal uses, so the combat AI's own "
                     "Rebuild can mint a real CombatInventoryItem for a heal/buff-OTHER spell for the "
                     "first time. Seats 0x0F/0x06/0x0A/0x07/0x0D (core/EquipGate.cpp + core/CastSeats.cpp) "
                     "do everything downstream of that, unchanged.",
                     apmf::log::Hex(vt.address(), 16), kClassifySlot);
    }

    // ---- EXPLAINED-ZERO (see CastClassify.h) ----

    void BeginScoreCapture(const RE::TESForm* a_item) {
        t_cap        = ScoreCapture{};
        t_cap.spell  = a_item;
        t_capArmed   = a_item != nullptr;
    }

    void EndScoreCapture(ScoreCapture& a_out) {
        a_out      = t_cap;
        t_capArmed = false;
        t_cap      = ScoreCapture{};
    }

    bool ZeroModelVerified() { return g_zeroModelOk.load(std::memory_order_acquire); }

    bool ExplainZero(const ScoreCapture& a_cap, const RE::TESForm* a_spell, ZeroExplain& a_out) {
        a_out         = ZeroExplain{};
        a_out.effects = a_cap.count;
        auto refuse   = [&](const char* a_why) { a_out.why = a_why; return false; };
        if (!ZeroModelVerified()) return refuse("the term model is not verified on this runtime (see the install line)");
        if (!a_spell || a_cap.spell != a_spell) return refuse("no capture for this form in this score call");
        if (a_cap.overflow) return refuse("the spell has more effects than the capture holds (8)");
        if (a_cap.count == 0) return refuse("seat 0 saw no effect of this form during the score call");
        auto note = [&](int a_row, const RE::Effect* a_eff) {
            ++a_out.terms;
            if (a_out.row < 0) {
                a_out.row  = a_row;
                a_out.term = TermName(kRowTerm[static_cast<std::size_t>(a_row)]);
                a_out.mgef = a_eff->baseEffect->GetFormID();
            }
        };
        for (std::uint8_t i = 0; i < a_cap.count; ++i) {
            const auto& c = a_cap.e[i];
            if (!c.effect || !c.effect->baseEffect) return refuse("an effect without a base effect");
            const auto* m    = c.effect->baseEffect;
            const auto  arch = static_cast<std::int32_t>(m->GetArchetype());
            const auto  host = static_cast<std::uint8_t>(m->IsHostile() ? 1 : 0);
            const bool  avk  = AvKeyed(arch);
            const char* why  = "";
            // Which rows this entry keyed (review F1): a carrier entry keyed only the Script row seat 0 served, its
            // native keys were never computed (the chain was not asked), so they are not evaluated for it.
            const auto  keys = apmf::carrier::ZeroTermsFor(c.carrier, c.served);
            // The engine visitor's primary key (AE 0x81D830): the primary AV byte for AV-keyed archetypes.
            const auto pByte = avk ? static_cast<std::uint8_t>(static_cast<std::int32_t>(m->data.primaryAV) & 0xFF)
                                   : static_cast<std::uint8_t>(0xFF);
            if (const int r = keys.nativeKeys ? RowForKey(arch, pByte, c.self, host) : -1; r >= 0) {
                note(r, c.effect);
                if (!TermIsZero(c.effect, r, 1.0f, why)) return refuse(why);
            }
            // Its secondary key: AV-keyed archetypes with a secondary AV, weighted by secondAVWeight.
            const auto sav = static_cast<std::int32_t>(m->data.secondaryAV);
            if (keys.nativeKeys && avk && sav != -1) {
                if (const int r = RowForKey(arch, static_cast<std::uint8_t>(sav & 0xFF), c.self, host); r >= 0) {
                    note(r, c.effect);
                    if (!TermIsZero(c.effect, r, m->data.secondAVWeight, why)) return refuse(why);
                }
            }
            // A row this file served for it (KEEP-BEST weight 1.0). For a carrier entry this is the Script row, the
            // first and only row noted, so a_out.row names it.
            if (keys.served && static_cast<std::size_t>(c.served) < kTableRows) {
                note(c.served, c.effect);
                if (!TermIsZero(c.effect, c.served, 1.0f, why)) return refuse(why);
            }
        }
        if (a_out.terms == 0) return refuse("no effect keyed a row (the engine's 0 has no row term behind it)");
        a_out.explained = true;
        return true;
    }

}
