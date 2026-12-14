# The substrate anchor and the selector mods (ClickUp 1dfcuabbu95, stage 2)

Date 2026-12-13. Branch `fix/anchor-selectable`. Builds on the stage 1 plan (`_agentlogs/apmf/anchor-hidden-plan.md`, which
holds the engine-pick disassembly) and adds the second, name-independent deny.

## What marth saw

2026-12-07, Deck, carrier self-test session: "the harbinger anchor still gets seen by the third person selectors on screen
info". Stage 1 (no FULL on NPC_ 0x808) was deployed that day: `APMF.log` of `carrier-1207c` and `carrier-1207d` print
`name at load: empty`. The log cannot say whether a sighting came before or after the name was gone, and the Deck was not
reachable during this round (ssh timeout), so no new field data was read.

## Who selects, and by what (sources)

Selector mods enabled in Tuxborn (`/mnt/gaming/modlists/Tuxborn/mods`): Better Third Person Selection (BTPS 0.8.9, the
widget and item info), moreHUD SE, Contextual Crosshair, TrueHUD, More Informative Console, SkyHUD. moreHUD and Contextual
Crosshair only display the crosshair reference. BTPS is the one that scans. Its source (GitLab Shrimperator/
skyrim-mod-betterthirdpersonselection, GPL-3, read only, nothing copied) `NearbyActorScanner::IsValid` drops a reference when
any of these holds:

| BTPS test | Anchor |
|---|---|
| `IsDisabled` / `IsMarkedForDeletion` | no |
| form type not in its list | actor is in the list |
| `!GetPlayable()` (`HasBlockingFlags`) | **was playable, now NOT playable (this change)** |
| `IsActivationBlocked()` (ExtraFlags) | not blocked (needs an id-based call to set: tier A) |
| no 3D / BSX editor marker | 3D loaded, alpha 0 does not matter |
| empty `GetDisplayFullName()` or empty activate text (`HasInvalidName`) | empty since stage 1 |
| name in the ignore list, filter presets | none |
| collision | skipped for actors |

Its second road is the engine's own crosshair result (hook in `CrosshairPickData::Pick`), which already refuses an empty name
(stage 1 plan section 1.3, all three runtimes).

## The new fact (disassembly, 1.6.1170 `SkyrimSE.unpacked.exe`)

`TESForm` vtable slot 25 is `GetPlayable` (RVA 0x141260: `mov eax,[rcx+0x10]; shr eax,2; not al; and al,1; ret`).
Neighbours confirm the numbering: slot 23 `GetKnown` (bit 6), slot 24 `GetRandomAnim` (bit 16). `TESObjectREFR` and
`Character` do NOT override slot 25 (same RVA in their vtables). So a reference whose form flag bit 2 is SET answers "not
playable", and BTPS's scan drops it whatever its name is. CommonLib's `TESForm::RecordFlags::kPlayable = 1 << 2` is
misnamed: a set bit means NOT playable. The ACHR record flag 0x4 is authored by the generator (`REC_NOT_PLAYABLE`) and
enforced at Install and after every load by a plain member write (no id-based call, no seat row).

## What it does not close (listed, not buried)

- The engine pick's `targetActor` (health-bar style consumers) through the anchor's collision: APMF-B96, needs real RE.
- `TESObjectREFR::SetActivationBlocked` (ExtraFlags `kBlockActivate`): an id-based `ExtraDataList::SetExtraFlags` call, so a
  VerifiedAddresses row (tier A). Not done here.
- True Directional Movement target lock (refused today on the Deck only by `bTargetLockHostileActorsOnly = 1`).
- A mod that hooks `GetDisplayFullName` to invent names (NPCs Names Distributor on LoreRim): the playable flag covers BTPS's
  scan even then, the engine pick would still need the name.
- Other readers of form flag bit 2 on this one ref are unknown (nothing in Harbinger or MFO reads it).

## Where the anchor stands, and whether it can be moved away

It stands 72 u behind the shortest-range holder, in the holder's cell, enabled, high process, alpha 0 (`PlaceAnchor`,
`CombatSubstrate.cpp`). StartCombat reads the target's actor state, so it must be a loaded actor near the holder (design
3.3). Keeping it out of the player's loaded area would change what the substrate needs, so it is not done (rejected, as
in the stage 1 plan, option 4).

## Field check (next Deck session)

`APMF.log` INSTALLED line must read `name at load: empty; selector state: ref form flags 0x...4xx, not playable (authored)`.
`ENFORCED` plus a WARN means `APMF.esl` was not deployed (deploy it with the DLL). Then third person near a casting follower:
no BTPS widget on the spot 72 u behind him, shift + wheel never lands on it.
