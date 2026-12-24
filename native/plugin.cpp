#include "PCH.h"
#include "core/Allowance.h"   // SeatVerified(): the mit-3.7 F1 self-check gate
#include "core/Log.h"
#include "core/Hook.h"
#include "core/Input.h"
#include "core/NativeBitProbe.h"
#include "core/Arbiter.h"
#include "core/ControlMap.h"
#include "core/AvLedger.h"
#include "core/MainThread.h"
#include "core/CastProxy.h"
#include "core/CombatOps.h"        // H1: the StopCombat ops (the engine's road)
#include "channels/Stance.h"         // ch.3 passive save / load probes (2026-11-15)
#include "core/CastSeats.h"
#include "core/ReanimateSeat.h"
#include "core/CastGate.h"
#include "core/EquipGate.h"
#include "core/HandBlock.h"
#include "core/ActionGate.h"
#include "core/AttackSelectProbe.h"
#include "core/MoveOrder.h"            // ch.24 strict movement order (ABI v48): Install
#include "core/MoveProbe.h"            // [Probe] bMoveProbe: Install
#include "core/RangedProbe.h"    // [Probe] bRangedShot (default 0)
#include "core/AttackSelect.h"         // ch.18 attack selection (ABI v34): Install, ResetAll
#include "core/ProjectileAim.h"        // ch.29 projectile aim (ABI v36): Install, ResetAll
#include "core/PotionAllowance.h"      // ch.30 potion allowance (ABI v37): Install, ResetAll
#include "core/Aversion.h"             // ch.32 aversion (ABI v41): Install, ResetAll
#include "core/CombatStyle.h"          // ch.33 combat style (ABI v45): Install, ResetAll
#include "core/CombatMove.h"           // ch.31 combat move (ABI v38): Install at kDataLoaded, ResetAll at revert / kPreLoadGame
#include "core/PackageGate.h"
#include "core/EquipSink.h"
#include "core/TorchSeat.h"      // ch.17 torch seat (2026-10-20): Install at kDataLoaded, after the sink
#include "core/OutfitSeat.h"     // the conjured weapon keeps the hand (2026-12-23): Install at kDataLoaded, after the sink
#include "core/NonAliasProbe.h"
#include "core/AiCastSeats.h"
#include "core/CastClassify.h"
#include "core/CasterTypeCensus.h"
#include "channels/Travel.h"
#include "channels/TargetPin.h"
#include "channels/CombatEntry.h"
#include "channels/Idle.h"
#include "channels/CombatReentryDeny.h"
#include "channels/CombatApproach.h"
#include "core/PositionCast.h"
#include "core/Place.h"            // ABI v28 kIntent_Place: Install at kDataLoaded, ResetAll at revert / kPreLoadGame
#include "core/SpaceQuery.h"
#include "core/Sightline.h"
#include "core/Awareness.h"
#include "core/CastGuard.h"        // ch.25 cast guard (ABI v21)
#include "channels/CombatSubstrate.h"   // S2a: Install, ResetAll, AfterLoad
#include "core/EquipPreference.h"   // ch.26 (ABI v22): ResetAll on revert
#include "core/Sources.h"          // Harbinger 1a: source registry, priorities, seat census
#include "core/PackageSources.h"   // Harbinger 1a: package capture + the 0x4A scene probe
#include "core/PapyrusCaller.h"    // ClickUp 86e3q082a step 1: Papyrus caller seat + passive equip probe
#include "core/SpectatorGate.h"    // the Package facet's seat for the engine's Spectator package (0xDC)
#include "core/ActorValueObserve.h"   // Harbinger 1b: the OBSERVE-ONLY actor-value seat (ActorValueOwner 0x04-0x06)
#include "core/HarbingerMenu.h"    // Harbinger 1a: the SKSE Menu Framework page
#include "core/CarrierProbe.h"     // [Probe] bCarrierProbe: the double proxy plan's passive probes (package P)

// ============================================================================
// APMF -- AI Package Management Framework. Entry point (thin).
//
//   core/    -- the extensible spine: the 0xAD arbiter hook, the multi-NPC
//               ControlMap, the channel Registry, the Arbiter (test surface +
//               per-frame drain), the input surface, the co-saved AV ledger, and
//               the real C-ABI client API (APMF_API.h / core/ClientAPI).
//   channels/ -- one small self-registering module per directable AI facet.
// See MAP.md for the module map and Docs/ARCHITECTURE.md for the design.
// ============================================================================

namespace {

    constexpr std::uint32_t kSerUniqueID = 'APMF';   // co-save owner tag

    // --- SKSE serialization: co-save the outstanding AV overrides so a
    // save-while-engaged is never stranded across a load (INVARIANTS #15). ---
    void OnSave(SKSE::SerializationInterface* intf) {
        // INVARIANTS #19: a save must never hold one of the cast facet's runtime 0xFF proxy
        // spells. The sweep that guarantees it runs in the kSaveGame MESSAGE (OnMessage below),
        // before the engine writes anything. This callback runs from SKSE64's Papyrus
        // global-data hook, AFTER the actor records are written -- the sweep used to live
        // here, which is how Save373 kept a proxy in a follower's hand (2026-11-15). What is
        // left here is the SECOND CHECK: it counts what the records just captured, WARNs
        // loudly if that is anything, and keys the swept active effects back to their proxy.
        const bool sweptLate = apmf::castproxy::SaveWrittenCheck();
        apmf::av::Save(intf);
        // ABI v11: record every live APMF XMarker (position casts + ch.19 position
        // legs) so the load of THIS save can delete the ones it captured.
        apmf::poscast::SaveMarkers(intf);
        apmf::stance::ResumeAfterSave("co-save callback");   // the actor records are written: ch.3's inputs may stand again
        // Only when no kSaveGame message came first (the check then swept late, and said so):
        // the re-teach that message would have posted.
        if (sweptLate) apmf::mainthread::Post([] { apmf::castproxy::ReteachLive(); });
    }
    void OnLoad(SKSE::SerializationInterface* intf) {
        std::uint32_t type = 0, version = 0, length = 0;
        while (intf->GetNextRecordInfo(type, version, length)) {
            if (type == apmf::av::kRecordType) apmf::av::Load(intf, version);
            else if (type == apmf::poscast::kMarkerRecordType) apmf::poscast::LoadMarkers(intf, version);
        }
    }
    void OnRevert(SKSE::SerializationInterface*) {
        // New game / pre-load wipe: drop all control WITHOUT restoring (actors are
        // being replaced) and clear the ledger; the co-save's pending set restores
        // the incoming save's overrides on kPostLoadGame.
        apmf::ControlMap::Get().Clear();
        // ControlMap::Clear() deliberately does NOT call channel->Release, so the
        // delivery-flip proxy pool would otherwise survive the wipe -- leaving its
        // slots owned by actors that no longer exist (every later ally heal declining
        // with "proxy pool overflow") and dead 0xFF proxy forms still holding the
        // source spells' borrowed Effect* into the load-time purge. ResetAll closes
        // both (INVARIANTS #19).
        apmf::castproxy::ResetAll();
        // Same reason, for ch.19: Clear() makes no channel->Release calls at all, so
        // the travel-leg table and its package slots would survive the world swap
        // owned by actors that no longer exist.
        apmf::travel::ResetAll("revert/new game");
        // Same reason, for ch.20: its per-actor pin entries (target handles resolved in
        // the outgoing world) must not survive the swap. The seat could not act on them
        // alone -- it also requires the published claim, which Clear() just wiped.
        apmf::targetpin::ResetAll("revert/new game");
        // ch.21: same, for the combat-entry entries (target handles of the outgoing world).
        // An entry task still queued is dropped by the Discard below; one that somehow ran
        // would find no entry and drop itself.
        apmf::combatentry::ResetAll("revert/new game");
        // The held engagement (2026-10-12): its per-actor tracks (the hold map itself is emptied by the
        // two ResetAll calls above).
        apmf::combatentry::hold::ResetAll("revert/new game");
        // ch.12 idle v2 (ABI v17): same, for the idle entries of the outgoing world.
        apmf::idle::ResetAll("revert/new game");
        // ch.22: same, for the re-entry deny entries of the outgoing world.
        apmf::reentrydeny::ResetAll("revert/new game");
        apmf::stance::ResetAll("revert/new game", false);   // ch.3 source write: memory only, the actors are being replaced
        apmf::castseats::ResetFireOnce("revert/new game");   // ABI v47: no fire record outlives its claims
        apmf::combatsubstrate::ResetAll("revert/new game");   // S2a: the outgoing world's substrates (no engine call)
        apmf::combatops::ResetAll("revert/new game");   // H1: queued StopCombats dropped unrun (completions: the Discard below)
        // ch.23 pursuit leash (ABI v16): same, for the leash entries (anchor handles of the outgoing world).
        apmf::actiongate::ResetLeash("revert/new game");
        // ch.24 combat approach (ABI v19): same, for its claim entries and the area records of the
        // outgoing world (no engine write: the areas belong to the world being replaced).
        apmf::combatapproach::ResetAll("revert/new game");
        // ABI v11 position cast: forget any marker still waiting for its one-frame
        // delete (its Retire task is dropped by the Discard below). The references
        // belong to the world being replaced, so none is touched.
        apmf::poscast::ResetAll("revert/new game");
        apmf::place::ResetAll("revert/new game");   // ABI v28: forget the placement records (a queued move drops itself)
        // ABI v18: same, for the line-of-sight pairs and the awareness noise baselines.
        apmf::sightline::ResetAll("revert/new game");
        apmf::awareness::ResetAll("revert/new game");
        apmf::castguard::ResetAll("revert/new game");   // ch.25: the line-of-fire measurements of the outgoing world
        apmf::equippref::ResetAll("revert/new game");   // ch.26: the outgoing world's declarations and per-actor state
        apmf::equipgate::ResetProducts("revert/new game");   // ch.8b H2: no spell -> product answer crosses the swap (FF ids)
        apmf::outfitseat::ResetAll("revert/new game");   // no owed outfit change crosses the swap (after the grants: nothing holds any more)
        apmf::attackselect::ResetAll("revert/new game");   // ch.18: attack mixes, windows and counters (claims drop too)
        apmf::projectileaim::ResetAll("revert/new game");  // ch.29: shot windows, pending shots and counters
        apmf::potionallowance::ResetAll("revert/new game");   // ch.30: declarations and counters (claims drop too)
        apmf::rangedprobe::Reset();   // [Probe] bRangedShot: the outgoing world's records
        apmf::combatmove::ResetAll("revert/new game");   // ch.31: forget the move records (a queued move drops itself)
        apmf::aversion::ResetAll("revert/new game");   // ch.32: claimant handles of the outgoing world (claims drop too)
        apmf::combatstyle::ResetAll("revert/new game");   // ch.33: style slots of the outgoing world (claims drop too)
        apmf::packagesources::ResetAll();
        apmf::spectatorgate::ResetAll();
        // ...and forget the outgoing world's marker LEDGER. This must precede the load
        // callback (which reads the incoming save's record); SKSE runs revert first.
        apmf::poscast::RevertMarkers();
        // Flush the confirmed-main task queue at the world boundary (see
        // core/MainThread.h's Discard() for why). Clear() posts nothing today -- it
        // makes no channel->Release calls by design -- but anything posted BEFORE the
        // revert must not survive into the new world either.
        if (const auto dropped = apmf::mainthread::Discard(); dropped != 0)
            spdlog::info("[mainthread] revert/new game -- dropped {} queued task(s) at the world boundary.",
                         dropped);
        // Same reason, for ch.9's redirect-log memory (F4-1): Clear() makes no
        // channel->Release calls, so PackageGate's per-actor ForgetRedirect never
        // fires for the claims it drops, and its thunk-side backstop needs a 0x49
        // consult that the replaced actors will never produce. Without this, the
        // first same-form dispatch in the NEW session is deduped SILENT and the
        // pass criterion reads failure while the redirect is working.
        apmf::packagegate::ForgetAllRedirects();
        apmf::av::Revert();
    }

    void OnMessage(SKSE::MessagingInterface::Message* a_msg) {
        switch (a_msg->type) {
        case SKSE::MessagingInterface::kPostLoad:
        case SKSE::MessagingInterface::kPostPostLoad:
        case SKSE::MessagingInterface::kInputLoaded:
            // Harbinger 1a: every load window the census can run in, so a hook another plugin
            // installed since the last one gets a Harbinger layer directly above it.
            apmf::sources::Census(a_msg->type == SKSE::MessagingInterface::kPostLoad       ? "kPostLoad"
                                  : a_msg->type == SKSE::MessagingInterface::kPostPostLoad ? "kPostPostLoad"
                                                                                           : "kInputLoaded");
            break;
        case SKSE::MessagingInterface::kDataLoaded:
            apmf::hook::Install();
            apmf::stance::Install();             // ch.3 sneak SOURCE WRITE: no seat of its own, steps of the 0xAD seat above
            apmf::castgate::Install();           // T2c CheckCast allowance (Docs/ALLOWANCE-TEMPLATE.md)
            apmf::castclassify::Install();       // ch.8b SEAT 0: classify a heal/buff-OTHER spell into
                                                  // the SAME table row a self-heal uses (CombatMagicItemData
                                                  // vfunc slot 1). AE-only; VR/SE-refused inside.
            apmf::castclassify::InstallSkillGate();   // ABI v46: a claimed spell passes the AI's minimum-skill item test
            apmf::equipgate::Install();          // T2a CheckShouldEquip allowance
            apmf::handblock::Install();          // hand-claim block (2026-10-06): 0x0F on the Melee/Ranged/
                                                  // Shield/Torch/OneHandedBlock item vtables. BEFORE aicastseats::Install, so
                                                  // each slot still holds the engine function it compares.
            apmf::moveorder::Install();          // ch.24 STRICT ORDER (ABI v48): seven write_vfunc seats: the movement
                                                  // selector (0x02 / 0x04), four of its child links (0x0A) and M3 on
                                                  // the Return To Combat Area leaf's update (0x04, H-M1 P-B). BEFORE
                                                  // actiongate::Install, which chains its own act() over the selector vtable:
                                                  // each slot still holds the engine function it compares. [MoveOrder]
                                                  // bStrictOrders (default 1). All or nothing; a refusal REFUSES
                                                  // kApproach_Strict claims only.
            apmf::actiongate::Install();         // T1 combat-action allowance (ch.7; VR-refused inside)
            apmf::atkprobe::Install();           // [Probe] bAttackSelect (default 0): PASSIVE attack-selection probe,
                                                  // rides ch.7's act() thunk + 2 context-node seats (ClickUp 86e3bw775)
            apmf::rangedprobe::Install();        // [Probe] bRangedShot (default 0): PASSIVE, on the ch.7 leaf seats, no seat of its own
            apmf::moveprobe::Install();          // [Probe] bMoveProbe (default 0): PASSIVE movement probes P1 / P2 / P3
            apmf::packagegate::Install();        // T3 package-offer allowance (ch.9; VR-refused inside)
            apmf::packagesources::Install();     // Harbinger 1a: 0x4A scene probe (OBSERVE-ONLY; the seat is unproven)
            apmf::spectatorgate::Install();      // Package facet: Character 0xDC InitiateSpectator. A winning ch.9
                                                  // offer that outranks the Engine keeps the facet (ClickUp 86e3m5feu)
            apmf::travel::Install();             // ch.19 TRAVEL (ABI v10): resolve Data/APMF.esl's
                                                  // travel packages + read [Travel]. Installs NO seat of
                                                  // its own -- its ONE internal claim is a ch.9 package
                                                  // offer (the implementation of travel, not a composed
                                                  // client intent), so it MUST come after
                                                  // packagegate::Install above. VR-refused inside; a
                                                  // failure REFUSES kIntent_Travel claims
                                                  // (ControlMap::EnqueueRequest) rather than accepting a
                                                  // claim that would do nothing.
            apmf::targetpin::Install();          // ch.20 TARGET PIN (ABI v13): SOURCE DENY on the combat
                                                  // target selectors (CombatTargetSelectorStandard / Fixed,
                                                  // vtable slot 6, chaining) -- the winning kIntent_TargetPin
                                                  // claim's target answers the engine's selection when the
                                                  // engine picked one and the target is in its group's
                                                  // targets -- plus an OBSERVE-ONLY Character::UpdateCombat
                                                  // (0xE4) hook. Exact 1.6.1170 / 1.5.97, VR-refused,
                                                  // [TargetPin] bTargetPin, SeatVerified on all three. A
                                                  // refusal REFUSES kIntent_TargetPin claims
                                                  // (ControlMap::EnqueueRequest).
            apmf::combatentry::Install();        // ch.21 COMBAT ENTRY (ABI v14): installs NO hook. Gates the
                                                  // one Actor::StartCombat call per engage (INVARIANTS #0 (g)):
                                                  // exact 1.6.1170 / 1.5.97, VR-refused, [CombatEntry]
                                                  // bCombatEntry, SeatVerified on StartCombat. A refusal
                                                  // REFUSES kIntent_CombatEntry claims.
            apmf::idle::Install();               // ch.12 IDLE v2 (ABI v17): installs NO hook. Gates the one
                                                  // AIProcess::PlayIdle call per engage (INVARIANTS #0 (c)):
                                                  // exact 1.6.1170 / 1.5.97, VR-refused, [Idle] bIdleV2,
                                                  // SeatVerified on SetupSpecialIdle. A refusal REFUSES kIntent_Idle claims
                                                  // that carry a form; the form-free v1 idle is not gated.
            apmf::combatops::Install();          // H1 (2026-11-16): the StopCombat ops, the engine's road (core/CombatOps.h).
                                                 // Needs no Harbinger seat (a call, not a hook). BEFORE the held
                                                 // engagement and the substrate: both ask combatops::Available().
            apmf::combatentry::hold::Install();  // THE HELD ENGAGEMENT (2026-10-12, INVARIANTS #0 (i)):
                                                  // [EngagementHold]; the two knowledge seats (write_call<5>
                                                  // post-call on CombatGroup::UpdateTargetDetection, exact
                                                  // 1.6.1170 / 1.5.97, SeatVerified on all three rows). A
                                                  // refusal leaves the hold contract on, without the seats.
            apmf::combatapproach::Install();     // ch.24 COMBAT APPROACH (ABI v19): CombatAreaStandard vtable
                                                  // slots 0x0B (Update: carries the bound), 0x05 (IsInside
                                                  // (WorldLocation): the engine's own area inside a deny bracket)
                                                  // and 0x06 (observe-only); deny brackets on
                                                  // CombatTargetSelectorStandard 0x06 and the ten invisibility /
                                                  // bound-item CheckShouldEquip 0x0F. All write_vfunc, chaining,
                                                  // either order with ch.20 / EquipGate on the shared slots.
                                                  // Exact 1.6.1170 / 1.5.97 / 1.7.104, VR-refused, [CombatApproach]
                                                  // bCombatApproach, SeatVerified on every vtable; all or nothing.
                                                  // A refusal REFUSES kIntent_CombatApproach claims.
            apmf::reentrydeny::Install();        // ch.22 COMBAT RE-ENTRY DENY (ABI v15): Character vtable slot
                                                  // 0x99 (IsDead), chaining, answering only at
                                                  // Actor::StartCombat's own self-check (INVARIANTS #0 (h)).
                                                  // Exact 1.6.1170 / 1.5.97, VR-refused, [CombatReentryDeny]
                                                  // bCombatReentryDeny, SeatVerified on the vtable and the
                                                  // call-site row. A refusal REFUSES kIntent_CombatReentryDeny
                                                  // claims.
            apmf::poscast::Install();            // ABI v11 POSITION CAST: runtime gate (1.6.1170 / 1.5.97,
                                                  // never VR) + [PositionCast] + the XMarker base. Installs NO
                                                  // hook. Refused -> kCastFlag_AtPosition requests are refused.
            apmf::spacequery::Install();         // ABI v11 SPACE QUERIES: runtime gate only (read-only calls).
            apmf::place::Install();              // ABI v28 PLACE (kIntent_Place): exact 1.6.1170 / 1.5.97 / 1.7.104,
                                                  // VR-refused, SeatVerified on MoveTo_Impl. Installs NO hook. Refused
                                                  // -> kIntent_Place requests are refused at the call.
            apmf::sightline::Install();          // ABI v18 OWN LINE OF SIGHT: exact-version gate, [Sightline]
                                                  // bOwnLineOfSight, SeatVerified on every address the ray uses.
                                                  // Installs NO hook (its pump rides Arbiter::OncePerFrame). Not
                                                  // armed -> GetLineOfSight UNSUPPORTED and the two own-LoS bits
                                                  // are refused at the request.
            apmf::awareness::Install();          // ABI v18 AWARENESS (SenseActor): needs the line-of-sight
                                                  // service armed (so AFTER it) + its own two rows. No hook.
            apmf::castguard::Install();          // ch.25 CAST GUARD (ABI v21): installs NO hook (it rides
                                                  // CastGate 0x0A and CastSeats 0x06, so AFTER castgate::Install
                                                  // and sightline::Install). Arms the line-of-fire measurement:
                                                  // exact 1.6.1170 / 1.5.97 / 1.7.104, VR-refused, SeatVerified on
                                                  // IsHostileToActor. Unarmed -> kCastGuard_LineOfFire claims are
                                                  // refused; no CheckCast gate -> every guard claim is refused.
            apmf::equipsink::Install();          // ch.17 ENGINE-EQUIP SINK: the ONE #17a call-site seat
                                                  // (ActorEquipManager worker, two internal E8 sites per
                                                  // runtime, byte-verified before any write; a mismatch
                                                  // refuses the whole seat). INI [EquipAuthority]
                                                  // bEquipAuthority (default 1) / bEquipObserveOnly
                                                  // (default 1: the first field build observes only).
                                                  // VR-refused inside. Docs/INVARIANTS.md #17a.
            apmf::torchseat::Install();          // ch.17 TORCH SEAT (2026-10-20, #17a amended): write_call<5> on
                                                  // the AI update's one call to the engine's torch updater
                                                  // (AE 39637+0x8B1 / SE 38606+0x798 / 1.7.104 same as AE).
                                                  // An actor whose ch.17 claim owns Light skips it. Exact
                                                  // 1.6.1170 / 1.5.97 / 1.7.104, VR-refused, [EquipAuthority]
                                                  // bTorchDeny (default 1), SeatVerified on both rows, E8
                                                  // re-read before the write.
            apmf::outfitseat::Install();          // THE OUTFIT SEAT (2026-12-23, #17a amended): write_call<5> on the 12
                                                  // callers of the engine's outfit routine. While a cast claim's
                                                  // conjured weapon is in the hand the call waits, then runs once.
                                                  // AFTER handblock::Install (the switch) and equipsink::Install (the
                                                  // grants). A site that fails its check is refused alone.
            apmf::attackselect::Install();       // ch.18 ATTACK SELECTION (ABI v34, #17a amended 2026-11-09):
                                                  // write_call<5> on StartAttack's weight call (AE 49170+0x28D /
                                                  // SE 48139+0x2AE / 1.7.104 raw 0x8B7D60+0x28D) through a
                                                  // context-forwarding stub. Exact runtimes, VR-refused,
                                                  // [AttackSelect] bAttackSelect (default 1), SeatVerified rows,
                                                  // every byte around the site re-read before the write.
            apmf::projectileaim::Install();      // ch.29 PROJECTILE AIM (ABI v36, card H5): write_call<5> on
                                                  // TESObjectWEAP::Fire's one Projectile::Launch call (AE 18102+0xE60 /
                                                  // SE 17693+0xE82 / 1.7.104 raw 0x28C450+0xE70). Exact runtimes,
                                                  // VR-refused, [ProjectileAim] bProjectileAim (default 1), six
                                                  // SeatVerified rows, the site and the solve's gravity read re-read
                                                  // before the write. Registers the TESHitEvent sink.
            apmf::potionallowance::Install();    // ch.30 POTION ALLOWANCE (ABI v37): write_vfunc 0x0F on the 15
                                                  // potion inventory-item vtables (AFTER ch.24, whose 0x0F bracket
                                                  // on two of them it chains to) and Character 0x10F DrinkPotion.
                                                  // Exactly 1.6.1170 / 1.5.97 (1.7.104 refused by name), VR-refused,
                                                  // [PotionAllowance] bPotionAllowance (default 1), every row checked
                                                  // before anything is written.
            apmf::combatmove::Install();         // ch.31 COMBAT MOVE (ABI v38, kIntent_CombatMove): a one-shot, never
                                                  // a claim. Exactly 1.6.1170 / 1.5.97 (1.7.104 refused by name),
                                                  // VR-refused, [CombatMove] bCombatMove (default 1), SeatVerified on
                                                  // the action data constructor and the TESActionData vtable. Installs
                                                  // NO hook; registers a TESHitEvent sink. Refused -> every
                                                  // kIntent_CombatMove request is refused at the call.
            apmf::combatstyle::Install();        // ch.33 COMBAT STYLE (ABI v45, kIntent_CombatStyle, MFO T2 batch M):
                                                  // two write_call<5> seats: Actor::GetCombatStyle's one call to the
                                                  // extra-data style read (+0xD) and CombatController::
                                                  // UpdateCombatStyle's call to Actor::GetCombatStyle. Exact
                                                  // runtimes, VR-refused, [CombatStyle] bCombatStyle (default 1),
                                                  // three address rows + byte windows; both install or neither.
            apmf::aversion::Install();           // ch.32 AVERSION (ABI v41, kIntent_Aversion, MFO card H2): three
                                                  // write_call<5> seats: the standard selector's one call to its
                                                  // scorer (slot 0x06 +0x68), the scorer's validity gate (1.6.1170 /
                                                  // 1.7.104) or scored-path handle lookup (1.5.97), and its
                                                  // fallback-list lookup. Exact runtimes, VR-refused, [Aversion]
                                                  // bAversion (default 1), eight SeatVerified rows and every site's
                                                  // bytes re-read before the write; all three install or none.
            apmf::nonaliasprobe::Install();      // OBSERVE-ONLY 0xDF hook + 0x49 assist + RTTI dumper
                                                  // (Docs/PROBE-NONALIAS-PACKAGE.md; VR-refused inside)
            apmf::aicastseats::Install();        // OBSERVE-ONLY: the 4 AI cast-decision seats
                                                  // (CalculateScore/CheckStartCast/GetMagicTarget/
                                                  // CheckStopCast, groups A/B) still config-gated OFF
                                                  // by default, PLUS GROUP C: weapon-class (Melee/
                                                  // Ranged/Shield/Torch) CalculateScore, default ON,
                                                  // + its own score-steer bias flag, default OFF.
                                                  // VR-refused inside; GROUP C also AE-only.
            apmf::castseats::Install();          // ch.8b ACTIVE engine cast seats (0x06/0x07/0x0A/
                                                  // 0x0D on the Restore caster vtable ONLY).
                                                  // DELIBERATELY INSTALLED AFTER the passive probe:
                                                  // write_vfunc chains newest-first, so these sit
                                                  // OUTSIDE it and the probe keeps logging the
                                                  // ENGINE's raw answer beneath them -- which is
                                                  // exactly what makes a deck run able to compare
                                                  // "what the AI wanted" against "what the claim
                                                  // answered". The 5th seat (0x0F CheckShouldEquip)
                                                  // lives in equipgate above. VR-refused inside.
            apmf::castclassify::ArmCarrier();    // ABI v50 CARRIER ROW: decided once, after seat 0, EquipGate's Script
                                                  // item seats and the Script caster seats above (no hook of its own).
            apmf::reanimateseat::Install();      // ch.8b REANIMATE CORPSE SEAT (ABI v42, kCastFlag_CorpseTarget,
                                                  // MFO card G7): 0x06 + 0x0D on the CombatMagicCasterReanimate
                                                  // vtable, which castseats never seats. Exact runtimes, VR
                                                  // refused, [CastSeats] EnableReanimateSeat (default 1). BEFORE
                                                  // the census so that still logs the whole chain's answer.
            apmf::castertypecensus::Install();   // PASSIVE caster-type census (2026-09-29): 0x06
                                                  // CheckStartCast + 0x0B NotifyStartCast observed on
                                                  // all 15 caster types, [Probe] bCasterTypeCensus
                                                  // (default 1 for the field, reset before release).
                                                  // AFTER castseats so it sits OUTSIDE the claim seats
                                                  // and logs the answer the whole chain gives.
                                                  // Exact-version gate + VR refusal inside.
            apmf::carrierprobe::Install();       // [Probe] bCarrierProbe (default 0, double proxy plan package P):
                                                  // PASSIVE; with the probe on, one pass-through seat on the Script
                                                  // caster's NotifyStopCast (0x0C, chained first, verified slot value
                                                  // per runtime). Exact runtimes, VR refused inside.
            apmf::combatsubstrate::Install();    // COMBAT SUBSTRATE (S2a, ABI v23, INVARIANTS #0 (j)): rides
                                                  // ch.22's slot-0x99 seat (its anchor-target site), ch.7's
                                                  // leaf act()/pop() pair (incl. ch.23's search leaves), the
                                                  // census 0x0B seat (the fire close) and the held
                                                  // engagement's detection seat, so it installs AFTER all of
                                                  // them. [CombatSubstrate] bCombatSubstrate (default 1, marth 2026-10-13: ships on).
            apmf::nativebitprobe::Install();     // native-bit probe (throwaway; no VR gate needed).
            apmf::avobserve::Install();          // Harbinger 1b: OBSERVE-ONLY actor-value seat (Character's
                                                  // ActorValueOwner vtable 0x04 / 0x05 / 0x06). Names outside
                                                  // writes to the AVs a winning claim holds; never denies.
                                                  // [ActorValueObserve] iActorValueSeat, SeatVerified per build.
            apmf::papyruscaller::Install("kDataLoaded");   // ClickUp 86e3q082a: write_vfunc slot 0x0F (Call) on
                                                  // every Papyrus native's own vtable (from the VM type table);
                                                  // the thunk only records the running native per thread.
                                                  // STEP 2: a Papyrus call reaching a seat ranks as the plugin
                                                  // that owns its script (ScriptSource). Exact 1.6.1170 / 1.5.97 /
                                                  // 1.7.104, VR-refused, SeatVerified, [Harbinger]
                                                  // bPapyrusAttribution (default 1); the probe line is
                                                  // [Probe] bPapyrusCaller (default 0).
            apmf::sources::RegisterLoadedPlugins();   // Harbinger 1b: pre-register every SKSE plugin DLL in the
                                                  // process (names only, read-only) for the menu.
            apmf::harbingermenu::Register();     // Harbinger 1a: the SMF page (or INI-only, loudly)
            apmf::sources::Census("kDataLoaded"); // baseline: every seat just installed
                                                  // CONFIG-GATED, default OFF -- it is the only probe that
                                                  // MUTATES a live actor, so it no-ops unless
                                                  // [Probe.NativeBit] Enable=1 in APMF.ini.
            // T4 (TESActionData::Process) REMOVED (2026-09-03): its call-site patch at
            // valhalla's known site collided with SCAR.dll's own hook on the same AI
            // attack-start path -> execute-AV CTD in live combat, not hotkey-gated (the
            // patch was live from install). NEVER a raw call-site patch again
            // (Docs/INVARIANTS.md #17: write_vfunc ONLY). See Docs/PROBE-ALLOWANCE.md
            // "T4 -- DEFERRED" for the crash record; T1 already covers combat body-
            // commands so this is not a coverage dead end.
            //
            // T1Probe/AliasPkgProbe/ProbeClaimSet (2026-09-03): REMOVED, graduated into
            // the real ch.7 (ActionGate) / ch.9 (PackageGate) channels above -- the
            // throwaway hotkey-driven claim set is superseded by real ControlMap claims,
            // never left installed alongside the real channels on the same vtables
            // (Docs/INVARIANTS.md #17).
            if (apmf::allowance::RuntimeSupported()) {   // G1: no drain seat off the exact pair -> no test surface
                // OPT-IN, default OFF: Register() adds no keyboard sink unless
                // [Input] EnableTestSurface=1 in Data/SKSE/Plugins/APMF.ini, so in a
                // shipped game no scancode can claim a channel or reach either probe
                // (CLAUDE.md: probes are fully passive, config-gated, default OFF).
                apmf::input::Register();
                apmf::input::LogHelp();          // no-op unless the surface actually armed
            } else {
                spdlog::warn("[input] runtime {} is not exactly 1.6.1170, 1.6.1179, 1.5.97 or 1.7.104 (VR included) -- hooks "
                             "refused, input test surface NOT armed.",
                             REL::Module::get().version().string("."));
            }
            break;
        case SKSE::MessagingInterface::kPreLoadGame:
            // ch.7/ch.9 need no bespoke ClearOnPreLoad -- ReleaseAll already drops
            // every channel's claims (including these) through the generic
            // ControlMap path; unlike the old probes, these are real channels.
            apmf::Arbiter::Get().ReleaseAll("kPreLoadGame");
            // APMF-B48 (2026-11-16): ReleaseAll's proxy Unrefs are posted and then Discard()ed unrun below, so
            // nothing would un-teach a proxy still taught when the load began. A persistent follower outside the
            // incoming save's process lists would carry the purged 0xFF form into the new world. Un-teach every
            // current AND earlier slot owner (and every process-list actor) HERE, synchronously, while the pool
            // still knows its forms and owners -- BEFORE ResetAll forgets them (INVARIANTS #19).
            apmf::castproxy::PreLoadUnteach();
            // ReleaseAll drops every cast claim (each posts its own proxy Unref, which
            // the Discard() below drops unrun); this resets the pool itself and nulls its 0xFF forms
            // after clearing their borrowed source Effect*, so the incoming load's form
            // purge can never free a live spell's effect array through a dead proxy
            // (INVARIANTS #19 -- MFO's Actuation_Direct.cpp lesson).
            apmf::castproxy::ResetAll();
            // ch.19: ReleaseAll drives this channel's own Release (so the internal
            // package offer goes), but the queued teardown it posts is about to be
            // Discard()ed -- which is what frees the package slots. Drop the table here
            // instead, or every slot stays owned by an actor from the outgoing world and
            // the first leg in the new one overflows.
            apmf::travel::ResetAll("kPreLoadGame");
            // ch.20: ReleaseAll above already drove this channel's Release for every
            // engaged actor; this drops anything left, so no pin entry crosses the load.
            apmf::targetpin::ResetAll("kPreLoadGame");
            // ch.21: same -- no entry crosses the load (the queued entry task, if any, is
            // flushed with the main-thread queue below).
            apmf::combatentry::ResetAll("kPreLoadGame");
            apmf::combatentry::hold::ResetAll("kPreLoadGame");   // the held engagement's tracks
            // ch.12 idle v2 (ABI v17): same -- no idle entry crosses the load.
            apmf::idle::ResetAll("kPreLoadGame");
            // ch.22: same -- no re-entry deny crosses the load.
            apmf::reentrydeny::ResetAll("kPreLoadGame");
            apmf::stance::ResetAll("kPreLoadGame", true);   // ch.3 source write: inputs put back while the actors still live
            apmf::castseats::ResetFireOnce("kPreLoadGame");   // ABI v47: no fire record crosses the load
            apmf::combatsubstrate::ResetAll("kPreLoadGame");   // S2a: forget every substrate (no co-save)
            apmf::combatops::ResetAll("kPreLoadGame");   // H1: queued StopCombats dropped unrun (completions: the Discard below)
            apmf::attackselect::ResetAll("kPreLoadGame");   // ch.18: no attack mix / window crosses the load
            apmf::projectileaim::ResetAll("kPreLoadGame");  // ch.29: no shot window / pending shot crosses the load
            apmf::potionallowance::ResetAll("kPreLoadGame");  // ch.30: no declaration / counter crosses the load
            apmf::combatmove::ResetAll("kPreLoadGame");   // ch.31: no move record crosses the load (queued ones drop themselves)
            apmf::aversion::ResetAll("kPreLoadGame");   // ch.32: no claimant handle crosses the load
            apmf::combatstyle::ResetAll("kPreLoadGame");   // ch.33: no style slot crosses the load
            apmf::atkprobe::ResetForLoad("kPreLoadGame");   // [Probe] bAttackSelect: per-actor counters (ids reused)
            // ch.23 pursuit leash (ABI v16): same -- no leash entry crosses the load.
            apmf::actiongate::ResetLeash("kPreLoadGame");
            // ch.24 combat approach (ABI v19): same -- no approach entry or area record crosses the load.
            apmf::combatapproach::ResetAll("kPreLoadGame");
            // ABI v11 position cast: same as the revert path -- forget, never touch.
            apmf::poscast::ResetAll("kPreLoadGame");
            apmf::place::ResetAll("kPreLoadGame");   // ABI v28: no placement crosses the load (queued ones drop themselves)
            // ABI v18: no line-of-sight pair or noise baseline crosses the load (FormIDs of the
            // outgoing world; a persistent NPC's id survives, its geometry does not).
            apmf::sightline::ResetAll("kPreLoadGame");
            apmf::rangedprobe::Reset();   // [Probe] bRangedShot
            apmf::awareness::ResetAll("kPreLoadGame");
            apmf::castguard::ResetAll("kPreLoadGame");   // ch.25: no line-of-fire measurement crosses the load
            apmf::equipgate::ResetProducts("kPreLoadGame");   // ch.8b H2: no spell -> product answer crosses the load (FF ids)
            apmf::outfitseat::ResetAll("kPreLoadGame");   // no owed outfit change crosses the load (after the grants)
            apmf::packagesources::ResetAll();
            apmf::spectatorgate::ResetAll();
            // Flush the confirmed-main task queue. NOTHING Pump()s between here and
            // the first player Update AFTER the load, so anything ReleaseAll just
            // posted (ch.9's release nudge; ch.8b's proxy teardown) would otherwise
            // run against the NEW world's actors -- a persistent NPC's ref survives
            // the swap, so the handle still resolves and the re-validation still
            // passes. Harmless for what is queued today (see core/MainThread.h), but
            // it is an unrequested engine write after a world swap and the hole is
            // general to every future teardown Post(). Must stay AFTER ReleaseAll and
            // castproxy::ResetAll, which are what do the posting.
            if (const auto dropped = apmf::mainthread::Discard(); dropped != 0)
                spdlog::info("[mainthread] kPreLoadGame -- dropped {} queued task(s) at the load boundary.",
                             dropped);
            break;
        case SKSE::MessagingInterface::kSaveGame: {
            // H1 (2026-11-16, core/CombatOps.h): FIRST, every StopCombat still pending (posted to the
            // engine's task queue and not yet run) is made here, inline, on this thread: a later free would miss the write. Then every restore
            // pass below runs inside a SyncScope, so a StopCombat it decides (a substrate close, the empty-fight
            // end, the anchor guard) runs inline too and the record the engine writes next has no controller.
            // The save call runs where the frame's job graph is idle (Main::Update AE 0x645F3A / 0x645F0E, after
            // the graph's events are reset at 0x645EDE and before the kick at 0x64613A; a menu save is paused);
            // the P0 probe samples it ([overlap] "save flush").
            //
            // BEFORE THAT (2026-11-16, fix/save-drain): the posted main-thread queue is run once, here, so no posted
            // engine write or completion is pending across the save (core/MainThread.h DrainForSave: one swap, the FIFO
            // prefix up to the first task that waits for the next Drain, never before the first pump of a loaded
            // world). In front of FlushForSave on purpose: a StopCombat a posted task asks for is queued and the flush
            // below runs it inline, and a completion a combat job posted (a substrate close in flight) is delivered
            // before RestoreBeforeSave reads that state. Outside the SyncScope: a posted task keeps its own rules (ch.21's
            // Enter still waits while a StopCombat for its actor is Pending).
            // F1: a completion can stay queued behind an after-drain task (strict FIFO). F2: a save from a menu (paused) now
            // runs the queued engine writes (MoveTo_Impl, StartCombat via Enter, EquipObject via Enforce, PlayIdle,
            // EvaluatePackage) inside the menu; before, they waited for it to close.
            if (apmf::hook::OnMainThread()) {
                const auto drained = apmf::mainthread::DrainForSave();
                if (drained.refused)
                    spdlog::info("[mainthread] kSaveGame: the posted queue was NOT run before the save: {}.", drained.refused);
                else if (drained.ran != 0 || drained.kept != 0)
                    spdlog::info("[mainthread] kSaveGame: ran {} posted task(s) before the engine writes the save; {} stay "
                                 "queued for the next frame (a task that waits for the next Drain, and what was posted "
                                 "behind it).",
                                 drained.ran, drained.kept);
                apmf::outfitseat::BeforeSave();   // an outfit change that is due is made before the write, never after it
            } else if (apmf::hook::RefusedReason() == nullptr) {
                // The seat exists but this is not its thread (or it has not run once yet): the queue is main-only, so it
                // is left alone, as before this change. With the seat refused nothing is ever pumped: nothing to say.
                spdlog::warn("[mainthread] kSaveGame did not arrive on the thread the player Update seat runs on (or that "
                             "seat has not run yet): the posted queue is not run before this save.");
            }
            apmf::combatops::FlushForSave();
            const apmf::combatops::SyncScope saveSync;
            // ch.24 (ABI v19): SKSE sends this BEFORE the game writes the save. Put the engine's own
            // geometry back into every combat area carrying a bound, so no claim is written into the
            // .ess (the standard area is saved with its fields). The next area update re-applies it.
            apmf::combatapproach::RestoreBeforeSave();
            // ch.27 (2026-11-15, the dangling-state audit): an open combat substrate is engine state the save
            // would write (the holder in combat with the anchor, the anchor beside him, Harbinger's music 0).
            // Every substrate is ended here; the load-side clean (AfterLoad) stays as the backstop. BEFORE the
            // proxy sweep: a close releases cast floors and may drop the last claim on a proxy.
            apmf::combatsubstrate::RestoreBeforeSave();
            // ch.3 source write: forceSneak is part of the saved actor. Cleared here, set again after the write (OnSave; the
            // pump task is the backstop for a save that never reached its co-save callback).
            apmf::stance::SweepForSave();
            apmf::mainthread::Post([] { apmf::stance::ResumeAfterSave("first pump after the save, no co-save callback came"); });
            apmf::stance::LogAtSave();   // ch.3 PASSIVE probe: who holds a Harbinger-started sneak as the save is written
            // INVARIANTS #19: no runtime proxy spell may be in any actor's hand, selected slot, spell
            // list, caster or active effect when the engine writes the actor records. Synchronous,
            // here, because this message is the only seat BEFORE the write (SKSE64 SaveGame_Hook:
            // Dispatch_Message(kMessage_SaveGame), then the original); the co-save callback is after it.
            apmf::castproxy::PreSaveSweep();
            // The sweep also un-taught the proxies of claims that are still LIVE, and only
            // castproxy::Acquire teaches -- a client heartbeating its claim with Repoint never calls
            // it again (review F1, 2026-10-05). Re-teach them one main-thread hop later: the next
            // Pump runs after the save call has returned (Arbiter::OncePerFrame, after Drain), and a
            // load that follows Discard()s it. ReteachLive teaches only what the owner does not know.
            apmf::mainthread::Post([] { apmf::castproxy::ReteachLive(); });
            break;
        }
        case SKSE::MessagingInterface::kPostLoadGame:
            // FIRST, before anything reads an actor: a save written before the kSaveGame sweep existed
            // can leave a hand / selected slot / spell list / caster pointing at a destroyed runtime
            // form (Save373: the first reader, 0.8 s after the load, crashed). SKSE64 sends this
            // message synchronously when the engine's load call returns, before the first frame of
            // the loaded game; the Save373 reader ran from the main loop. Posted once more for the
            // first pump (a form destroyed between here and there), and a live runtime form found
            // in a slot is watched on every pump after that (core/CastProxy.h RepairAfterLoad).
            apmf::castproxy::RepairAfterLoad("kPostLoadGame");
            apmf::mainthread::Post([] { apmf::castproxy::RepairAfterLoad("first pump after load"); });
            apmf::av::ApplyPending();             // restore any stranded AV overrides
            // ABI v11: delete the APMF XMarkers this save captured mid-leg / mid-cast.
            // NOT in the load callback (the loaded references are not there yet) and NOT
            // inside this message either (review F4): it is POSTED to the confirmed-main
            // pump, so it runs on the FIRST player-Update after the load, in the world
            // the game is actually running, on the same seat every other APMF world write
            // uses. No APMF leg or cast can be live before it: legs are never restored,
            // and a new request's marker has a fresh id (the sweep also skips any id it
            // finds live). A second load before that pump Discard()s the post at
            // kPreLoadGame and the revert callback clears the record it would have swept.
            apmf::mainthread::Post([] { apmf::poscast::SweepCarriedMarkers("first pump after load"); });
            // S2a: the anchor home, and a controller the save carries against the anchor cleaned (first pump).
            apmf::mainthread::Post([] { apmf::combatsubstrate::AfterLoad("first pump after load"); });
            // ch.3 PASSIVE probe (audit SEV-4): does a graph crouch come out of the save with nothing owning it?
            apmf::mainthread::Post([] { apmf::stance::LogAfterLoad("first pump after load"); });
            apmf::equipsink::ReinspectEntries("kPostLoadGame");   // a later plugin may have detoured EquipObject's entry
            apmf::papyruscaller::Install("kPostLoadGame");   // seat natives of script types loaded since
            apmf::sources::OnPostLoad("kPostLoadGame");   // Harbinger 1a census: late installers on every seat (Q13 re-hook)
            break;
        case SKSE::MessagingInterface::kNewGame:
            apmf::mainthread::Post([] { apmf::combatsubstrate::AfterLoad("first pump of a new game"); });
            apmf::equipsink::ReinspectEntries("kNewGame");
            apmf::papyruscaller::Install("kNewGame");
            apmf::sources::OnPostLoad("kNewGame");
            break;
        default:
            break;
        }
    }

}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse) {
    SKSE::Init(a_skse);
    apmf::log::Setup();

    const auto* plugin = SKSE::PluginDeclaration::GetSingleton();
    const auto  ver    = plugin->GetVersion();
    spdlog::info("=== APMF {}.{}.{} loading -- game {} ===",
                 ver.major(), ver.minor(), ver.patch(),
                 REL::Module::get().version().string());

    // Per-runtime placement state (CLAUDE.md rule 11; CONFIRMED address table,
    // 2026-09-15). The two seats that carry per-binary literals -- ch.8b seat 0
    // (core/CastClassify.cpp, the +0x10/+0x18/+0x4c CombatMagicItemData offsets),
    // AiCastSeats GROUP C (the slot-0x0C CalculateScore expected values) and the
    // ch.17 equip sink (core/EquipSink.cpp, two E8 sites + frame depths) --
    // open on exactly 1.6.1170 and 1.5.97 and refuse everything else. This is the
    // SAME two-version predicate those two Install()s evaluate (deliberately not
    // REL::Module::IsAE()/IsSE(): in 3.7.0 IsSE() is the `default:` arm, so
    // 1.7.104 would classify as SE with no address library behind it). "open"
    // here is the runtime gate only; each seat's own INI switch and RTTI/expected-
    // value checks still decide whether it actually installs, and log that.
    // F2b (2026-10-05): 1.7.104 is the third supported build (see core/Allowance.h).
    // G1 (2026-10-04): the same line names whether the runtime is SUPPORTED at all --
    // apmf::allowance::RuntimeSupported(), the exact-version predicate every runtime-
    // dependent Install() now asks. Off the pair, every such seat refuses by name.
    {
        const auto game     = REL::Module::get().version();
        const bool placed   = apmf::allowance::RuntimeSupported();
        if (placed) {
            spdlog::info("[runtime] {}: SUPPORTED (exactly 1.6.1170, 1.6.1179, 1.5.97 or 1.7.104) -- cast-classify open, "
                         "group-C open, equip-sink open{}",
                         game.string("."),
                         apmf::allowance::IsRuntime1_7_104() ? " (1.7.104: AE ids through the CommonLibSSE-NG fork's MIT id "
                                                               "table, each seat proven on this build)" : "");
        } else {
            spdlog::error("[runtime] {}: NOT SUPPORTED (only exactly 1.6.1170, 1.6.1179, 1.5.97 and 1.7.104 are) -- every "
                          "runtime-dependent seat is REFUSED; cast-classify gated, group-C gated, equip-sink gated",
                          game.string("."));
        }
    }
    // mit-3.7 F1: compare the loaded Address Library with our own table of every
    // hooked / called address (VerifiedAddresses.h). Every install asks
    // apmf::allowance::SeatVerified() and refuses a seat whose row failed.
    apmf::allowance::LogSelfCheck();

    // HARBINGER 1a. The source registry first, then UpdateCombat layer 0 at APMF's OWN plugin
    // load, as early as APMF can: 0xE4 hooks other plugins install later land above it, and the
    // census gives each one a Harbinger layer of its own (channels/TargetPin.cpp "THE 0xE4 LAYERS").
    apmf::sources::Init();
    apmf::targetpin::InstallLayer0();
    apmf::papyruscaller::Init();   // ClickUp 86e3q082a: SKSE Papyrus registration, only to learn the VM pointer

    SKSE::GetMessagingInterface()->RegisterListener(OnMessage);

    if (auto* ser = SKSE::GetSerializationInterface()) {
        ser->SetUniqueID(kSerUniqueID);
        ser->SetSaveCallback(OnSave);
        ser->SetLoadCallback(OnLoad);
        ser->SetRevertCallback(OnRevert);
    }

    spdlog::info("=== APMF loaded (multi-NPC control map + channel registry + C-ABI client API) ===");
    return true;
}
