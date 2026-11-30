#pragma once

#include "core/ControlMap.h"

#include <cstdint>
#include <string_view>

// ============================================================================
// [Probe] bCarrierProbe -- the double proxy plan's package P (MFO Docs/research/2026-11/double-proxy-plan.md
// sections 2, 7, 8, 12). PASSIVE: no answer changed, no engine write, no hotkey; default 0, rate limited.
//
//   P1  the item's life for a claimed form. For a live cast claim's driven form, at the engine's 0x0F
//       (CheckShouldEquip, core/EquipGate.cpp): `[carrier P1] item` once per (actor, form, item class, hand) --
//       the row (item class), its category (slot 0x0B), tactical duration, cost, the item's slot and hand mask.
//       On the two Script item classes, `[carrier P1] Script 0x0F`: the engine's answer and the first of its own
//       conditions that says NO, replicated in the engine's order (fleeing, the Script delay timer, afford,
//       already applied; a NO none of them explains is the applies-to-target test, BY ELIMINATION). The timer is
//       Harbinger's record of the Script caster's own NotifyStopCast (slot 0x0C, a pass-through seat installed only
//       with the probe on): `[carrier P1] Script timer` before / after each write. The add-item tests (spell type,
//       slot, minimum skill) are the existing `[ch.8b] cast-execution CLAIMED` line (castclassify::DescribeAdmission).
//   P2  what picks the start animation. For an actor castobserve watches (a live cast claim), the graph's tags from
//       BeginCastLeft / BeginCastRight to that hand's SpellFire (or a stop): `[carrier P2] start` per distinct
//       (spell, hand, caster type, start tag, both-hands) with the spell's delivery, casting type, equip slot, spell
//       type and ward effect, the CombatMagicCaster type the engine ran for it, both hands' casters and the dual bit.
//   P3  hands. `[carrier P3]`: a claimed form whose slot is one item for both hands (BothHands), the hands its item
//       was asked on, and every entry of the AI's dual-cast road (PrepareDualCast, CastImmediateSpell<bool>,
//       CastConcentrationSpell<bool>) on a watched actor with both casters and the dual bit.
// ============================================================================
namespace apmf::carrierprobe {

    // kDataLoaded, after castertypecensus::Install (reads [Probe] bCarrierProbe; installs the Script 0x0C pass-through
    // on the exact runtimes only, refusing loudly on a slot that is not the verified engine function).
    void Install();
    // Relaxed, any thread.
    bool Enabled();

    // P1 / P3. Combat thread, from the 0x0F thunk, for a live claim's driven form on its hand. a_engineYes is the
    // engine's answer before any Harbinger admission.
    void NoteShouldEquip(RE::FormID a_actor, RE::CombatInventoryItem* a_item, RE::CombatController* a_cc,
                         std::uintptr_t a_vt, const char* a_className, char a_hand, bool a_engineYes,
                         const apmf::CastSeatClaim& a_claim);

    // P2 / P3 feeds (each a no-op when the probe is off). Called only for actors castobserve watches.
    void NoteAnimTag(RE::FormID a_actor, std::string_view a_tag);                                   // anim sink thread
    // a_itemSlot: the caster's item's equip slot (its casting source is read from it, F3).
    void NoteCaster(RE::FormID a_actor, const char* a_type, RE::FormID a_item, bool a_fired,
                    const RE::BGSEquipSlot* a_itemSlot);                                            // combat thread
    void NoteLeaf(RE::FormID a_actor, std::uintptr_t a_leafVtable);                                 // combat thread

    // P1 capacity. Game thread, from the [ctcensus] OPEN line of a claimed form (Poll of CasterTypeCensus): ONE passive line with the
    // actor's permanent magicka (base + permanent modifier, what the engine's combat-item admission compares to the spell's cost, MFO
    // disasm 12-01), his temporary modifier and damage, and the record's own cost fields. The spell's REAL cost (MagicItem::CalculateCost) is
    // NOT read: it has no row in VerifiedAddresses.h (needs one: ids 11213 SE / 11321 AE).
    void NoteCensusOpen(RE::FormID a_actor, RE::FormID a_driven);

    // Game thread, every frame (from castobserve::Poll). One relaxed load when idle.
    void Poll();
}
