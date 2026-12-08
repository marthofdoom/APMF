# Bound bow claim never casts: cause and fix plan

Fable plan, 2026-12-08. Card 1dfcuabcr7c (Harbinger, tier A). Related: MFO 86e3t1gfx (class card G17).
Branch `fix/boundbow-skill-gate` from `origin/main` d234335. No code in this commit. An Opus agent codes it, another Opus reviews.
All file:line references are `origin/main` d234335 (Harbinger) and MFO `main` a497de5b. Engine addresses are RVAs read from
`marth-follower-overhaul/binaries/<ver>/` with capstone on 2026-12-08.

## 1. The failure

### What the field run showed (Deck 12-07, `_evidence/carrier-1207d`)

Self-test `bound_bow.fires` on Adelinda (00015D09). She is a melee follower. The only spell she knows is the lent Bound Bow.

| time | line | meaning |
|---|---|---|
| 19:38:15.427 | MFO fixtures: taught Bound Bow, magicka lent, Mudcrab spawned, StartCombat | combat starts with the spell known and no claim |
| 19:38:26.229 | `[ch.33] the engine refreshed his controller's cached combat style 0x3D -> 0xFE06690F` | the engine marks its own combat inventory dirty here |
| 19:38:26.503 | `[ch.8b] cast-execution CLAIMED (spell 0x000211ED)... minimum-skill test REFUSES (Conj 15 < 50). the skill-gate seat admits it` | the cast claim is live 274 ms AFTER the dirty mark |
| 19:38:27.257, 29.326, 31.357 | `[handblock 0x0F]` and `[equipauth 0x0F]`, class Melee only | three equip passes ran. Every item is a Melee item. No magic item exists |
| 19:38:29.540 | `[ctcensus] ZERO +3 s ... NO caster was built` | |
| 19:38:33.029 | MFO `NEVER FIRED ... claim RELEASED` | MFO is correct. No direct fallback |

No `[ch.8b skill gate]`, no `[ch.8b seat 0] CLASSIFY`, no `[t2a row equip]` line for her in the whole window.

### What the code does (proven)

Engine, 1.6.1170:

- `CombatInventory::Update` 0x80F380: `if (dirty [+0x1C4]) { Rebuild 0x811030. dirty = 0. timer [+0x198] = -1 }`, then the equip selection (which calls every item's 0x0F).
- `Rebuild` 0x811030 collects the forms that already have an item, then walks the container, the actor's spells (visitor at 0x811409) and the base list, and calls add-item 0x811CC0 only for a form with NO item yet (0x8112C5, 0x811484, 0x811511).
- add-item, SPEL case 0x812156: spell type, equip slot test 0x810340, then `CombatMagicItemSkillChecker` (0x81DE50 / 0x81DEF0). A failure means no item.
- The engine writes `dirty = 1` in two places only: the cached style change (0x559C57 inside 0x559BD0) and the setter 0x559D90, called from `Actor::AddSpell` (id 38716, 0x6C13F6), its three neighbours (38717 to 38719) and four inventory functions (37521, 37525, 37797, 38002).

Harbinger:

- The skill gate (`core/CastClassify.cpp:1035` `SkillVisitThunk`) can act only when the engine runs add-item for the spell while the claim is readable. It logs only on an admission. Its two early returns at `:1049` and `:1050` are silent.
- Harbinger's ONLY rebuild trigger is `core/EquipGate.cpp:635` (`a_cc->inventory->dirty = true`), inside the magic / staff 0x0F thunk. Its own comment at `:625-631` says it: the actor needs at least one OTHER magic or staff item, else the first rebuild depends on MFO's combat style swap.
- That swap is now the ch.33 claim. `core/CombatStyle.cpp:48`: Harbinger writes nothing there and the engine marks dirty itself, at the moment the style changes.

### Why it never acts

1. At combat start the engine built the inventory. Bound Bow failed the skill test with no claim. No item.
2. MFO engaged the style claim. The engine marked dirty and rebuilt on its next update, still with no cast claim. No item.
3. The cast claim went live 274 ms later. From then on nothing marks dirty: the style no longer changes, no spell is added, and the magic 0x0F thunk never runs because she has no magic or staff item at all.
4. No rebuild means no add-item, so the skill checker is never visited under the claim. The seat is installed and correct. It is never called.

The skill gate itself is field proven on followers who own other spells (`deck-g0b-1124` 14:46:49 Blur, 14:47:14 Greater Healing, `deck-strict-1125` two more). It has never run for a follower with no other magic item.

Not proven by the log alone: that the rebuild of step 2 ran before 26.503 and not after. If it had run after, one of the two silent returns in `SkillVisitThunk` would have to be the cause. Slice H1 adds the line that separates these, so the next run settles it either way.

### What is NOT the cause (the card's question, answered from disassembly)

The card asks whether the engine refuses bound bows for ammo or weapon type. It does, but one seat later, and Harbinger already answers it:

- Bound item 0x0F is `0x8199A0 && 0x821710`. 0x821710: not fleeing, afford (0x81E170), effect not already on (0x81E400), conditions (0x81E290), the MGEF `associatedForm` (+0x70) must be a weapon. For a bow or crossbow (`[weap+0x19D]` 7 or 9) the ammo is the first AMMO form in `inv+0xC8` (0x810270). The score is 0x8100B0, and for a bow with NO ammo it is 0 (0x818A50 to 0x818A69). Then `score - fCombatBoundWeaponDPSBonus (100000) > best category 0 score`, a distance test (`fCombatMagicBoundItemDistance` 1024) and the area test 0x55B6D0.
- So the unmodified engine never equips a bound bow spell for an NPC with no arrows. This is what LoreRim 10-17 showed for followers who did have the item.
- Since 2026-11-25 the own-row admission (`core/EquipGate.cpp:955-1008`, rows Ward and BoundItem, armed at `:1324-1342`) turns that NO into YES for a claim's driven form on its own hand. Kept: fleeing, already applied, afford.
- The bound item caster's 0x06 (0x821910) has no ammo test.

No BoundItem caster has ever been seen built under a claim in any evidence folder. Everything after the item exists is a path read, not a path observed.

### A second hole on the same road (code proven, not yet reached)

`core/HandBlock.cpp:864`: `if (a_item == spell || a_item == proxy) continue; // the claim's own action`.
The bound WEAPON is neither. When the claimed Bound Bow fires, `BoundItemEffect` equips the bow through the equip sink
(`core/EquipSink.cpp:156` path BoundItem, AE 38898, SE 37942). A bow competes for both hands. The claim still holds the left hand
(MFO releases a lap later at the earliest). `EquipSink.cpp:824` then finds the hand held and `:924` ranks the cast claim
(50) over the Engine source (20): the bow the claim just cast is refused by the claim's own hand block. The same test at the 0x0F
seat (`HandBlock.cpp:759`) refuses the bow's Ranged item for as long as the claim stands.

## 2. The fix (Harbinger)

No new engine address. No new seat. Both slices use seats that are already verified on 1.6.1170, 1.5.97 and 1.7.104.

### H1. A rebuild trigger that does not need a magic item

Mechanism: the weapon 0x0F thunk runs for every fighter (the unarmed item 0x1F4 is always a Melee item). While a driving cast
claim's driven form has no combat item, ask the engine for its own rebuild there.

- `core/EquipGate.cpp`, next to the existing write at `:612-635`: one new function, declared in the header HandBlock already
  includes or in `EquipGate`'s own. Working name `AskRebuildForItemlessClaim(RE::CombatController*, RE::FormID actor)`.
  Combat thread only.
  1. For each hand, `ControlMap::TryGetCastSeatClaimForHand`. Skip a claim with no `targetHandle` (a deny-only floor drives
     nothing, the same predicate as `:634`). Driven form = the one the 0x0F seat matches (`:959`: proxy before spell. Check in `ControlMap.h` how a carrier copy is carried).
  2. `inv = a_cc->inventory`. Require `inv->parentController == a_cc` (the cross-check `HandBlock.cpp:497` uses).
  3. Walk `inv->inventoryItems` (the loop of `HandBlock.cpp:501-506`). Item for the driven form found: note it, return.
  4. Not found: `inv->dirty = true`, at most once per `kItemlessRebuildRetryMs` per (actor, driven form). One named constant,
     2000 ms, a floor between asks and not an expiry. Without it a form that can never get an item would rebuild on every
     controller update, because each rebuild resets the equip timer and the next pass asks again.
- `core/HandBlock.cpp:725-727`: call it right after `orig()` and BEFORE `if (!engine) return false;`, guarded by `a_cc` and
  `ControlledCount() != 0`.
- The existing write at `EquipGate.cpp:635` stays exactly as it is.
- Switch: `[CastSeats] EnableItemlessRebuild` (default 1), read once at Install. Row in `Docs/INI-REFERENCE.md`.
- If the weapon seat is not installed (`HandBlock.cpp:908-930`, all three of its switches off), log one warn line at Install
  that this trigger is absent.

Log lines (never mask a failure):

- `[ch.8b rebuild] 0x<actor> claim drives 0x<form> '<name>' and his combat inventory has no item for it (<n> magic / staff items): asked the engine for a rebuild.` First ask per claim.
- `[ch.8b rebuild] ... item exists <ms> ms after the first ask.` Once.
- `[ch.8b rebuild] ... STILL no item after a rebuild under this claim` at warn, once per claim, on the first pass after an ask that still finds none. It names what is left: spell type, equip slot (0x810340, a slot of his race), the skill gate's answer, or the spell is not in his spell list.
- `core/CastClassify.cpp:1049-1050`: when the refused spell IS the driven form of a claim on the actor and the thunk still returns the refusal, one rate limited line with the reason (no claim on a hand for this form, outranked by a source inside the seat, record full). Only for the claim's own form, so a caster with many refused spells adds no noise.
- `core/CasterTypeCensus.cpp:752` CLOSE line with verdict NOT BUILT: append `item yes/no, rebuild asks n`.

Per runtime: the only raw facts are `CombatInventory::dirty` at +0x1C4 (static_assert at `EquipGate.cpp:144`) and the item
arrays. The dirty check in Update is at the same offset on all three: AE 0x80F3A2, SE 0x7754D6, 1.7.104 0x824282. The style
writer is AE 0x559C57, SE 0x4FE651, 1.7.104 0x561AC7. The setter is AE 0x559D90, SE 0x4FE7B0, 1.7.104 0x561C00. VR and
unverified builds get nothing, because the weapon seat is refused there already.

### H2. The claim's product is the claim's own action

- One shared reader, for example `apmf::castseats::IsClaimProduct(RE::FormID spellOrProxy, RE::FormID item)`: true when an
  effect of that spell has `baseEffect->data.archetype == kBoundWeapon` and `data.associatedForm` is the item. Form data only,
  safe on both threads that call `HeldFor`.
- `core/HandBlock.cpp:864`: extend the exemption to `IsClaimProduct(spell, a_item) || IsClaimProduct(proxy, a_item)`. `HeldFor`
  serves the 0x0F seat and the sink, so the two cannot disagree.
- Log once per actor and item at the sink: `[handblock] ... 'Bound Bow' is the product of the claim's own spell 0x...: not held`.
- A later product kind (a summoned item, a torch spell) is one more case in that reader. Say so in MAP.md.

### Docs in the same change

`MAP.md` entries at 990 (skill gate), 1750 (EquipGate), 2733 (HandBlock), each with "to add X, edit Y". `Docs/STATUS.md`.
`Docs/CHANNEL-MAP.md` row 8b and `Docs/DENY-COMPLETENESS-AUDIT.md` row 8b (one sentence each: the rebuild ask opens nothing,
the product exemption admits only the weapon the claimed spell conjures). `Docs/FACETS.md` ch.8b log line list.
`Docs/INI-REFERENCE.md`. `CHANGELOG.md`. A unit test for the pure parts under `tools/` in the `row_equip` style (the retry
floor decision and the product predicate on plain structs).

## 3. MFO side

Nothing in the request changes. MFO already sends the right claim and already fails loudly. An older Harbinger behaves as today.

- M1 (tier B, `native/selftest/Tests.cpp:264-330`): the `bound_bow.fires` verdict text adds how many spells the follower knows
  besides the lent one (`cold inventory yes/no`). A PASS on a cold follower is what proves H1. A PASS on a caster proves the
  skill gate, the own-row admission and H2 only, and the line must say so.
- M2 (no code now): the G17 remainder (a bound weapon counts as the weapon for equip authority and the Sorcerer go-in rule)
  stays on class card G17. For Adelinda the hands are not owned by ch.17 (`declare ... owned=Armor`), so the bow passes
  undeclared (`logistics/EquipAuthority.cpp:1251-1275`, rule 1b).
- Trap for later MFO work: never rely on the order "style claim, then cast claim" to get a rebuild. It is the order that failed.

## 4. The proof on the Deck (no manual steps)

The row exists: `bound_bow.fires` (`native/selftest/Tests.cpp:641`). It teaches the Skyrim.esm Bound Bow resolved at runtime,
lends magicka, spawns its own foe, and passes only on an arrow hit by a bound bow from this follower.

Deploy both DLLs together. Deck INI for the run: `[Probe] bRowVerdict=1`. marth boots and loads. The coordinator pulls the logs.

Expected, in order, for the tested follower:

1. `[ch.8b] cast-execution CLAIMED (spell 0x000211ED)`
2. `[ch.8b rebuild] ... asked the engine for a rebuild` (cold follower only)
3. `[ch.8b skill gate] ... ADMITTED`
4. `[ch.8b rebuild] ... item exists`
5. `[t2a row equip] ... class=...CombatMagicCasterBoundItem... ADMITTED`
6. `[ch.8b seats] FIRST claim answer on the BoundItem caster`, then `[ctcensus] CLOSE ... built / fired`
7. the sink line for the bow with `allow`, or the H2 product line. No `deny` with the hand-claim block as the reason
8. MFO `[selftest] PASS bound_bow.fires ... an ARROW hit by bound bow`

Each missing step names its own next question. 2 missing: the weapon seat did not run. 3 missing with 2 present: the new
CastClassify line gives the reason. 5 missing: `bRowVerdict` shows the engine's answer. 6 missing: the BoundItem caster path,
which has never been observed, is the new unknown and goes to an Opus diagnosis. 8 missing after 7: the bow left the hands or
had no arrows, which is MFO and G17 ground.

This run observes 1.6.1170 only. 1.5.97 and 1.7.104 rest on the equal offsets above. There is no install of either to test on.

## 5. ABI

None. `native/APMF_API.h` is not touched. md5 `4e33117d0817357ab1993a026cb73cd7` in both repos today, ABI v50. No new flag,
no coverage bit: the client asks for nothing new. Patch version bump only at release.

## 6. Traps, slices, briefs

### Traps

- Put the H1 call before `if (!engine) return false;` in the weapon thunk. After it, a pass where the engine refuses every weapon never asks.
- The retry floor is required. See H1 step 4.
- Do not make the existing magic thunk write need-based in this change. It rebuilds on every update for a claim's whole life,
  which is worth a backlog entry, and it is field proven as it is.
- Read the claim on the combat thread inside the thunk only. Do not resolve a controller from the writer thread.
- `IsClaimProduct` must match on the weapon form, never on "any bound weapon". Another spell's bound weapon into a held hand stays refused.
- After the claim ends the item outlives it. The existing skill gate deny at 0x0F (`EquipGate.cpp`, `[t2a skill gate]`) already covers that. Do not add a second one.
- The vanilla Bound Bow adds its arrows from a script on the effect. A list's bound bow that adds none will be dropped by the
  engine's own weapon choice after the cast. That is data, resolved at runtime, and not this card.
- `SkillVisitThunk` must still return 1 only with `+0x20` set back to 1 (MAP.md 990 "What breaks").

### Slices

| slice | repo | tier | content |
|---|---|---|---|
| H1 | Harbinger | A | the itemless rebuild ask, its switch, its log lines, the CastClassify reason line, the census field |
| H2 | Harbinger | A | `IsClaimProduct` and the `HeldFor` exemption |
| H-docs | Harbinger | C | the docs listed in section 2, in the same branch |
| M1 | MFO | B | the `bound_bow.fires` verdict text |

H1 and H2 are one branch and one Opus coder (same files, one review). M1 is a Sonnet coder on its own MFO branch.

### Opus coder brief outline (H1 + H2)

- Worktree `/mnt/gaming/modlists/Projects/_tuning/wt-boundbow`, branch `fix/boundbow-skill-gate`. Read this plan first, then
  the MAP.md entries at 990, 1750, 2733 and INVARIANTS #20.
- File boundary: `native/core/EquipGate.cpp` (+ its header), `HandBlock.cpp`, `CastClassify.cpp`, `CasterTypeCensus.cpp`,
  `CastSeats.{h,cpp}` only if the product reader lives there, one new `tools/<name>/` unit test, the docs listed. Nothing else.
- Verify every symbol in `_commonlib/mit-3.7-fork` (`CombatInventory`, `inventoryItems`, `parentController`,
  `EffectSetting::Archetype::kBoundWeapon`, `data.associatedForm`) and the `ControlMap` calls in the repo before use.
- No APMF_API.h change. No new address row. No new vtable write.
- Disk log `_agentlogs/apmf/boundbow-code.md`, WIP pushes, a HANDOFF at the end. Local MSVC build green on the final SHA. No merge, tag or force-push.
- Name 1 to 5 uncertain spots for the reviewer.

### Review focus (Opus, tier 3)

- The dirty write: thread, object ownership, the cross-check, and that it cannot loop per update.
- The predicate uses exactly the driven form the 0x0F seat and the skill gate match (proxy, carrier copy, spell).
- H2 admits the product weapon only, on both callers of `HeldFor`, and changes nothing for any other item.
- Scope: diffstat against the file boundary. No change to the existing write at `EquipGate.cpp:635`.
- The new lines cannot flood (per claim, rate limited) and none hides a failure.
- Deny completeness: nothing new is opened for a spell with no claim.

### Open questions for marth

None. Every choice here follows a standing ruling (animated casts only, no direct fallback, a claimed hand blocks other
actions and the bow is the claimed action's own result).
