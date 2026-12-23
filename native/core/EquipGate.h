#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "core/FacetAttribution.h"
#include "core/ProductGrant.h"

namespace RE { class Actor; class TESBoundObject; class TESForm; }

// T2a -- CheckShouldEquip allowance (the per-item combat equip gate). See
// EquipGate.cpp for the design; Docs/ALLOWANCE-TEMPLATE.md §3/§7.
namespace apmf::equipgate {
    // Patch the 30 concrete spell/staff CombatInventoryItem vtables' slot 0x0F
    // (once). Call at kDataLoaded. VR-refused. Idempotent.
    void Install();

    // How many of the 15 staff item classes carry the 0x0F seat (0 before Install, on VR or a refused runtime). Main thread.
    inline constexpr int kStaffItemClasses = 15;
    int                  StaffSeats();

    // ABI v46 (APMF_API::kCastSeat_TypeEquip): the Stagger / Disarm / TargetEffect / Paralyze row equip
    // admission is armed (all 8 item vtables hooked and [CastSeats] EnableRowEquipAdmission on). Any thread.
    bool RowEquipAdmissionArmed();

    // ABI v50 (kCastSeat_CarrierRow): both SCRIPT item vtables (MagicScript / StaffScript) carry this 0x0F seat, so the
    // carrier admission and the carrier deny can run. Decided once at Install. Any thread.
    bool ScriptItemsHooked();

    // True when the per-hand DENY-COMPLETE refusal stands: all 30 vtables patched, the two hand
    // slots resolved, and [EquipGate] EnableEquipDenyComplete on. The combat substrate's spell
    // equip (channels/SubstrateEquip.cpp) refuses to open without it: the floored hand would
    // admit any spell. Any thread.
    bool DenyCompleteActive();

    // ---- ch.8b ITEMLESS REBUILD ASK (card 1dfcuabcr7c, slice H1) ----
    // The engine runs add-item (and so the skill gate, core/CastClassify.cpp) only inside CombatInventory::Rebuild,
    // which runs only when `CombatInventory::dirty` is set. The magic / staff 0x0F thunk above sets it, but it runs only
    // for an actor that already has a magic or staff item. This asks for the engine's own rebuild from the WEAPON 0x0F
    // seat (core/HandBlock.cpp, every fighter has the unarmed Melee item) while a driving cast claim's driven form has
    // no combat item. COMBAT THREAD (the 0x0F evaluate / pre-loop, inside CombatInventory::Update). Reads the claim
    // (RCU), the controller's own CombatInventory and writes only `dirty`. Records under a leaf lock. Never throws.
    // `a_cc` is a RE::CombatController*; void* here so this header stays host-includable (tools/itemless_rebuild).
    void AskRebuildForItemlessClaim(void* a_cc);

    // [CastSeats] EnableItemlessRebuild (default 1), read once at Install. Any thread.
    bool ItemlessRebuildOn();

    // The census CLOSE line (core/CasterTypeCensus.cpp, game thread): the ask record of (actor, driven form).
    // False when this seat never walked an inventory for that pair.
    bool ItemlessRebuildRecord(std::uint32_t a_actor, std::uint32_t a_driven, bool& a_itemSeen, std::uint32_t& a_asks);

    // ---- ch.8b THE CLAIM'S PRODUCT (card 1dfcuabcr7c, slice H2) ----
    // True when an effect of the spell `a_spell` (a claim's param.form) is a Bound Weapon effect whose associated form
    // is exactly `a_item`: the weapon the claimed spell conjures. The ONE reader of "the claim's product"; a later
    // product kind (a summoned item, a torch spell) is one more case in `pure::ProductOf`'s caller. A claim's proxy
    // (delivery flip or carrier copy) shares its source spell's Effect* (core/CastProxy.cpp), so the spell answers for
    // it. ANY THREAD: a spell -> product cache under a leaf lock; one TESForm::LookupByID per spell per load,
    // outside every APMF lock (the F1b read lock, MAP "FORM LOOKUP LOCK").
    bool IsClaimProduct(std::uint32_t a_spell, std::uint32_t a_item);

    // The product's name for the line (null when `a_item` is not a cached product of `a_spell`; else the item resolved by
    // FormID on use, outside the leaf lock: the cache holds FormIDs only) and the once-per-(actor, item) gate of that
    // line. Any thread, leaf lock.
    const char* ClaimProductName(std::uint32_t a_spell, std::uint32_t a_item);
    bool        ClaimProductFirstSighting(std::uint32_t a_actor, std::uint32_t a_item);

    // ---- bound-bow plan 1.3 (2026-12-15): THE PRODUCT AS THE CLIENT'S OWN DECLARED ITEM ----
    // The rule and the grant are core/ProductGrant.h (pure, host-tested). ProductAdmission is the ONE reader the four
    // call sites use (the ch.17 equip sink, the ch.17 and ch.15 0x0F answers, the ch.17 enforce pass):
    //   live case : a LIVE driving ch.8b claim on `a_actor` (ControlMap::LiveCastClaims, any hand, a dual claim
    //               included, deny-only floors excluded) whose spell's product is `a_item` (IsClaimProduct);
    //   grant case: only with `a_allowGrant`, a grant for (actor, item), honoured only while `a_heldNow` (the item is in
    //               one of the actor's hands at the caller's read); a read never erases one (review R2 of 188ad9ae). The
    //               grant is keyed by the base form, so it cannot itself tell instances apart: the sink's
    //               NoteProductEquip (every equip of the item while it is in neither hand) and ForgetProductGrant (a
    //               governed actor's non-live conjure) are what end it with its instance (reviews F1, R1).
    // `a_refusingClaim`: the claim whose refusal is in question (its client is compared with the cast claim's client).
    // `a_blacked`: that refusal is a denied category / per-item deny (never overridden). Any thread: one RCU read, the
    // product cache (one LookupByID per spell per load, outside every APMF lock), the client registry's shared lock and
    // the grant table's leaf lock. Never throws (a throw reads as "not a product").
    struct ProductWhy {
        bool          product     = false;   // a live claim's product, or a held grant
        bool          live        = false;   // from a live claim (else from a grant)
        bool          admit       = false;   // same client, not blacked: the refusal is overridden
        bool          blackedSame = false;   // same client, but the refusal is a denied category / item: it stands
        std::uint32_t castHandle  = 0;       // the cast claim (live) or the claim the grant was recorded for
        int           client      = -1;      // the cast claim's client (apmf::sources::SourceId; -1 = none)
        std::uint32_t spell       = 0;       // the cast claim's spell
    };
    ProductWhy ProductAdmission(std::uint32_t a_actor, std::uint32_t a_item, std::uint32_t a_refusingClaim, bool a_blacked,
                                bool a_allowGrant, bool a_heldNow);
    // The sink lets the engine's BoundItem equip of a LIVE claim's product through: record (actor, item) -> the cast
    // claim. No-op unless `a_live.live`. Called BEFORE the worker and again AFTER it (review R2 of 188ad9ae): the second
    // is the record, made with the item in the hand; the first covers a combat-thread 0x0F read between the worker
    // placing the item and the second, which would otherwise be refused if the claim ended in between. Any thread,
    // leaf lock, never throws.
    void RecordProductGrant(std::uint32_t a_actor, std::uint32_t a_item, const ProductWhy& a_live);
    // Review R1 of 188ad9ae: EVERY non-player equip entering the sink, before its early return for an actor nothing there
    // governs (a ch.15-only actor, or one with no claim at all). A grant for (actor, item) while the item is in neither
    // hand belongs to an earlier instance and is erased; a repeat equip of the still-held item keeps it. One relaxed load
    // while no grant exists anywhere; else two actor-local hand reads and the leaf lock. Any thread, never throws.
    void NoteProductEquip(RE::Actor* a_actor, const RE::TESBoundObject* a_item);
    // Review F1 of 91c0e792: a GOVERNED actor's conjure on the sink's BoundItem path that is NOT a live claim's product
    // erases the grant for (actor, item). With NoteProductEquip above, a grant never answers for a later uncontrolled
    // conjure of the same base WEAP into empty hands. Any thread, leaf lock, never throws.
    void ForgetProductGrant(std::uint32_t a_actor, std::uint32_t a_item);
    // ---- THE PRODUCT HOLD (2026-12-23; the rule: core/ProductGrant.h) ----
    // The ONE answer both hand seats use (the equip sink on every path, the weapon 0x0F selection): is `a_item`, competing for
    // `a_competes` (EquipCategory hand bits), refused because the hand holds a cast claim's product? `a_src`: who asks (kNoSource =
    // could not be named: the degrade rule, refused only under [UnknownSources] override). Off with [HandBlock]
    // bHandClaimBlocksEquip=0. Two actor-local hand reads, the grant leaf lock, the source registry's shared lock. No counter, no
    // log. Any thread, never throws (a throw refuses nothing).
    struct HoldAnswer {
        apmf::productgrant::HoldAsk ask = apmf::productgrant::HoldAsk::kNone;
        apmf::productgrant::Held    held{};      // the product at stake (`ask` not kNone)
        bool                        refuse = false;
        apmf::facetattr::Verdict    v{};         // the ranking (kRank)
    };
    HoldAnswer ProductHold(RE::Actor* a_actor, std::uint32_t a_item, std::uint32_t a_competes, apmf::sources::Facet a_facet,
                           apmf::sources::SourceId a_src, bool a_playerMenu);
    bool AnyProductGrant();   // one relaxed load
    bool HoldsProduct(RE::Actor* a_actor);   // any product in a hand (the sink's governed test); one relaxed load while no grant exists
    // A grant for (actor, item), held or not (the unequip observer: the item is out of the hand by then).
    bool ProductGrantOf(std::uint32_t a_actor, std::uint32_t a_item, apmf::productgrant::Grant& a_out);
    inline constexpr std::uint64_t kHoldLineMs = 1000;   // the hold's lines, per (actor, item)
    // "hand R+L holds 0x.. 'Bound Bow' (cast claim h=.., spell 0x.., client MFO, conjured 88 ms ago)"
    std::string HeldText(const apmf::productgrant::Held& a_held);
    void          NoteHoldRefused();   // the counter behind the enforce pass line's `product-hold-refused`
    std::uint64_t HoldRefusals();

    // The once-per-(actor, item, site) gate of the call sites' lines. Any thread, leaf lock.
    bool ProductSiteFirst(std::uint32_t a_actor, std::uint32_t a_item, std::uint32_t a_site);

    // ---- bound-bow plan 2.4: the spell facts the ch.8b charge guard's shape table reads ----
    // Read once per spell per load with the product cache above (the same lookup, the same lock). `known` is false only
    // when the read threw. Any thread.
    struct SpellShape {
        bool known         = false;
        bool weaponProduct = false;   // an effect is a Bound Weapon effect with an associated form
        bool bothHands     = false;   // its equip slot is ONE combat item for both hands (the engine's AddItem rule)
        bool concentration = false;   // its casting type is concentration
    };
    SpellShape SpellShapeOf(std::uint32_t a_spell);
    inline bool HasWeaponProduct(std::uint32_t a_spell) { return SpellShapeOf(a_spell).weaponProduct; }

    // Review F1 of 39df549: empties the spell -> product cache and the product line's once-gate, so no answer keyed by a
    // runtime-created (FF) spell id crosses a load. plugin.cpp calls it at kPreLoadGame and in the revert callback
    // (both on the main thread); takes g_productMx (leaf), no engine call. Bound-bow plan 1.3: also empties the product
    // grants and the call sites' once-gate.
    void ResetProducts(const char* a_why);

    // PURE LOGIC of the two slices above, no engine include (host test tools/itemless_rebuild/itemless_rebuild_test.cpp).
    namespace pure {
        // A floor between two asks for the same (actor, driven form, claim), never an expiry: each rebuild resets the
        // equip timer, so without it a form that can never get an item would rebuild on every controller update.
        inline constexpr std::uint64_t kItemlessRebuildRetryMs = 2000;

        struct RebuildRec {
            std::uint64_t claim       = 0;   // the claim's handle (a new claim starts a new record)
            std::uint64_t firstAskMs  = 0;
            std::uint64_t lastAskMs   = 0;
            std::uint32_t asks        = 0;
            bool          itemSeen    = false;
            bool          itemLogged  = false;   // the "item exists" line was due once
            bool          stillWarned = false;   // the STILL line was due once
        };

        struct RebuildStep {
            bool          ask           = false;   // write dirty now
            bool          logFirstAsk   = false;
            bool          logItemExists = false;
            bool          logStillNone  = false;
            std::uint64_t sinceFirstMs  = 0;
        };

        // One pass of the weapon 0x0F seat for one driven form. `a_itemFound`: the inventory holds an item for it.
        // `a_askConsumed`: our last ask was observed consumed (dirty read 0 after we set it: only Update clears it, after
        // Rebuild). The STILL line is due on the first pass after an ask that finds none and knows a rebuild ran
        // (consumed, or a whole floor elapsed).
        constexpr RebuildStep Step(RebuildRec& r, std::uint64_t a_claim, bool a_itemFound, bool a_askConsumed,
                                   std::uint64_t a_nowMs) {
            RebuildStep s{};
            if (r.claim != a_claim) r = RebuildRec{ a_claim };
            if (a_itemFound) {
                r.itemSeen = true;
                if (r.asks != 0 && !r.itemLogged) {
                    r.itemLogged    = true;
                    s.logItemExists = true;
                    s.sinceFirstMs  = a_nowMs - r.firstAskMs;
                }
                return s;
            }
            if (r.asks == 0) {
                r.asks = 1;
                r.firstAskMs = r.lastAskMs = a_nowMs;
                s.ask = s.logFirstAsk = true;
                return s;
            }
            const bool floorDone = a_nowMs - r.lastAskMs >= kItemlessRebuildRetryMs;
            if (!r.stillWarned && (a_askConsumed || floorDone)) {
                r.stillWarned  = true;
                s.logStillNone = true;
                s.sinceFirstMs = a_nowMs - r.firstAskMs;
            }
            if (floorDone) {
                ++r.asks;
                r.lastAskMs = a_nowMs;
                s.ask       = true;
            }
            return s;
        }

        // The product match on plain data: `a_boundWeapon[i]` says effect i is a Bound Weapon effect and
        // `a_assoc[i]` is its associated form. Matches the exact weapon only, never "any bound weapon".
        constexpr bool ProductOf(const bool* a_boundWeapon, const std::uint32_t* a_assoc, std::size_t a_n,
                                 std::uint32_t a_item) {
            if (a_item == 0) return false;
            for (std::size_t i = 0; i < a_n; ++i)
                if (a_boundWeapon[i] && a_assoc[i] == a_item) return true;
            return false;
        }
    }
}
