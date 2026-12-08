#pragma once

#include <cstddef>
#include <cstdint>

// T2a -- CheckShouldEquip allowance (the per-item combat equip gate). See
// EquipGate.cpp for the design; Docs/ALLOWANCE-TEMPLATE.md §3/§7.
namespace apmf::equipgate {
    // Patch the 30 concrete spell/staff CombatInventoryItem vtables' slot 0x0F
    // (once). Call at kDataLoaded. VR-refused. Idempotent.
    void Install();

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

    // Review F1 of 39df549: empties the spell -> product cache and the product line's once-gate, so no answer keyed by a
    // runtime-created (FF) spell id crosses a load. plugin.cpp calls it at kPreLoadGame and in the revert callback
    // (both on the main thread); takes g_productMx (leaf), no engine call.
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
