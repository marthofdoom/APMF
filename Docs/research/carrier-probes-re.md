# Carrier probes: what was read in the binaries (double proxy plan, package P)

Opus 5.5, 2026-11-29, branch `feat/carrier-probes`. Plan: MFO `Docs/research/2026-11/double-proxy-plan.md` sections 2, 7,
8, 12 (bb8b3ff5). Binaries: `binaries/1.6.1170/SkyrimSE.unpacked.exe` (AE), `1.5.97/SkyrimSE.unpacked.exe` (SE),
`1.7.104/SkyrimSE.exe` (1.7). DISASM = read today. FIELD = never yet: every line below waits for the deck run of
`[Probe] bCarrierProbe=1` (principle 5). The engine copy of these facts is in Linux-Native-Tools
`actor-ai-and-packages.md` section 12.

## 1. The STOP check: ch.25's "offensive" does not key on the caster type

- `castguard::Offensive` (`core/CastGuard.cpp:283`): delivery is not Self and any effect's base effect is hostile.
  Effects only, never the CombatMagicCaster class.
- `HoldStartCast` (`:828`) is called from `CheckStartCastThunk` (`core/CastSeats.cpp:606`), which is installed on
  every seated caster vtable, Script included (`SeatTypes()`, `:207`). The hard half, `DenyCheckCast` (`:759`, called at
  the MagicCaster's CheckCast from `core/CastGate.cpp:212`), keys on the same `Offensive` / `SelfAoeArea` of the spell.
- So a hostile carrier copy on the Script caster is guarded exactly like the same spell on Offensive. NO STOP.

## 2. `0x823080` is the Script caster's slot 0x0C, and it is NotifyStopCast

| | AE 1.6.1170 | SE 1.5.97 | 1.7.104 |
|---|---|---|---|
| `CombatMagicCasterScript` vtable | `0x18CDB78` | `0x16874C0` | `0x194C398` |
| slot 0x0C (CommonLib `NotifyStopCast(CombatController*)`) | `0x823080` | `0x786C30` | `0x838570` |
| timer key (a static, its address is the key) | `0x1431AB780` | `0x141DF2FD8` | `0x143254A60` |
| the AI clock it stamps | `0x14319B05C` | `0x142F3A644` | `0x14324430C` |
| blackboard Set | `0x8356D0` | `0x789210` | `0x84A5B0` |

Body, identical on all three: `blackboard(controller+0x18).Set(key, { clock now, this->inventoryItem(+0x10)->effect(+0x48)
->baseEffect(+0x10)->data.aiDelayTimer(+0x150) })`. So the timer is written when the cast STOPS (the plan said "at each
start": corrected), one value per CombatController (its blackboard), from the item's costliest effect. The clock is read
at fn+0x0D by `movss xmm0, dword ptr [rip+disp32]` (`F3 0F 10 05`, 8 bytes; AE `0x82308D`, SE `0x786C3D`, 1.7 `0x83857D`); its
only writer (AE `0x646132`) adds the frame delta, so it is game-frame AI time (menus, pause and slow time follow it). The
probe reads the address from those bytes and stamps / compares in it (fix round F1).

## 3. The Script item's CheckShouldEquip on SE and 1.7

| | AE | SE | 1.7 |
|---|---|---|---|
| item vtables MagicScript / StaffScript | `0x18CBF80` / `0x18CBD80` | `0x168B1A8` / `0x168B028` | `0x194A7A0` / `0x194A5A0` |
| slot 0x0F | `0x827C30` | `0x796430` | `0x83D120` |
| `true && inner(controller, item)` inner | `0x822E50` | `0x786A90` | `0x838340` |

Inner, in the same order on all three: (1) fleeing (AE `0x559490`, SE `0x4FDE10`, 1.7 `0x561300`) ends it with NO; (2) the
timer under the key of section 2 must have run out, `now - stamp > delay` (SE goes through a getter `0x789160`, AE and 1.7
inline the hash-map walk); (3) the target is the attacker when the item's spell is Self (vfunc `+0x2B8`), else the
combat target (SE `0x782100`, the GetMagicTarget helper; AE / 1.7 inline: controller `+0xC8` cached-pointer flag, else
handle `+0x28` / `+0x2C`); (4) afford (AE `0x81E170`, SE `0x781DC0`, 1.7 `0x833660`: cost = item `+0x40` > 0, the actor value
named by AE `0x5C6670` / SE `0x556780` / 1.7 `0x5D51C0`(magicItem, source(item `+0x20` equip slot)) must be MORE than it; that
function, one body on all three: spell type Spell / LesserPower / Poison -> Magicka (25), Enchantment / StaffEnchantment not
constant effect -> source 0 ? LeftItemCharge (82) : RightItemCharge (64), else -1 = affordable; the source map AE `0x14E150` /
SE `0x103C90` / 1.7 `0x1536E0`: LeftHand / RightHand / Voice default objects -> 0 / 1 / 2, else the first parent's, else 3); (5) NOT already applied (AE
`0x81E400`, SE `0x782090`, 1.7 `0x8338F0`); (6) the effect applies to the target (AE `0x81E290`, SE `0x781F00`, 1.7
`0x833780`). (6) is CommonLib's static `CombatMagicCaster::CheckTargetValid(controller, target, item)`, `RELOCATION_ID
(43952, 45343)`: AE id 45343 resolves to `0x81E290`, SE id 43952 to `0x781F00`.

Script item GetCategory (slot 0x0B; AE `0x827B50`, SE `0x7A09D0`, 1.7 `0x83D040`): 0 when `item+0x38` (tactical
duration) is under GMST `fCombatMagicTacticalDuration` (30), else 4. The constant the plan left open is that GMST. All
30 spell / staff item classes' slot 0x0B are leaf functions on all three runtimes (no call, no store before `ret`), so the
probe may call it.

## 4. P3: how the engine casts a both-hands (ritual) spell from the AI side

DISASM, AE addresses (the SE / 1.7 bodies were not re-read for this section, only their vtable slots).

1. **One item, not two.** CombatInventory AddItem (`0x811AC0`) splits a slot that has two or more parents into one item per
   parent only when the slot's all-parents flag (`BGSEquipSlot+0x38` bit 0, `kUseAllParents`) is CLEAR (EitherHand: a
   RightHand item plus a LeftHand clone). BothHands has the flag, so it stays ONE item whose mask is the OR of both
   parents (`0x810460`). The race test (`0x810340`) is an AND over the parents for such a slot: a race must carry both
   hands.
2. **One caster.** The magic context builds the item's ONE CombatMagicCaster, of the row the classifier gave it. There is no
   both-hands caster class (the 15 caster types are per row, never per hand).
3. **What the AI chooses.** The magic behaviour tree (built at AE `0x8A0800`) has, per casting type, a plain cast leaf and
   a dual one:
   - `Cast Immediate Spell` = `CombatBehaviorCastImmediateSpell` (vt `0x18E3760`), chance node `0x89F760` =
     `caster.CalcCastMagicChance(controller)`;
   - `Prepare Dual Cast Immediate` (chance node `0x89F7A0` = CalcCastMagicChance x GMST `fCombatMagicDualCastChance`
     0.33, and 0 unless the context's MagicCaster `GetCastingSource()` is 0, the LEFT hand; the context (AE ctor `0x89EAE0`)
     takes `actor->GetMagicCaster(source(item equip slot))`, vfunc `+0x2E0`, the same source map as the afford, so a
     BothHands item's source is its first parent's) -> `CombatBehaviorPrepareDualCast`
     (vt `0x18E3658`) -> `Dual Cast Immediate Spell` = `CombatBehaviorCastImmediateSpell<bool>` (vt `0x18E3708`, the bool
     at `+0x28` = 1). The concentration pair is the same with `CastConcentrationSpell` (`0x18E3868` / `<bool>` `0x18E3810`).
4. **The start.** Both leaves enter `0x89FCE0` -> `0x89EE30(context, dual)`:
   - not dual: `MagicCaster::CastSpell` `0x5BB720(context caster, spell, target, 0)`: ONE hand's caster.
   - dual: `0x6C3E70(actor, target)`, the actor's dual start: no caster of the actor busy, `selectedSpells[L]`
     (`actor+0x1C8`) == `selectedSpells[R]` (`+0x1D0`), spell type 0 (kSpell), and for the PLAYER only the
     can-dual-cast perk entry point. Then the process's dual flag (`0x6E3850`) is set unless the spell has
     `kNoDualCastMods` (SpellItem slot 0x5F = `data.flags` bit 23), and the cast starts on the LEFT caster with
     `0x5BB720`. `ActorMagicCaster::flags` bit 0 (`+0xF8`) is the dual bit (GetIsDualCasting, slot 0x16: AE `0x5B41C0`, SE
     `0x545030`, 1.7 `0x5C2D00`, all `[rcx+0xF8] & 1`).
5. **The animation.** No ritual-specific string or branch exists in the executable (the one `HKRitualSpell` literal at AE
   `0x18F6590` is a static string initialiser beside `HKRestoration` and `Scrolls`, not AI code). So what a ritual looks
   like is the graph's answer to "the same spell in both hands, with or without the dual flag" (data, UNPROVEN).

**What a two-handed carrier needs (updated 2026-11-30 after P3 ran, FIELD 11-30c).** A both-hands road is the engine's own
dual start, not a new caster: (a) the item must exist: SETTLED, the engine builds ONE item for a BothHands spell (mask
R|L, Script row, category 4) whenever the capacity gate of 4a passes, (b) the same spell must be selected in BOTH hands (an
equip of the BothHands slot), (c) the AI must take the dual leaf, which it does only from the left hand's context and only
with chance x 0.33, so a claim would have to answer that chance node or the PrepareDualCast leaf, (d) `0x6C3E70`'s own tests
then pass for an NPC without any perk. P3 ANSWERED: 'Prepare for Adventure' claimed directly got one item, was cast through
the LEFT caster with the one-hand left animation and its effect landed, 5 of 5 `PrepareDualCast` entries ended "started
dual: no". So a ritual already casts ONE-handed today, and a two-handed cast is the dual road (c), its own package (H-D1),
not a copy shape. A pool copy keeps EitherHand (`CastProxy::Configure`).

### 4a. Why a claimed ritual once got no item: the magicka capacity gate (DISASM 2026-11-30, FIELD 11-30 and 11-30c)

Source: `_agentlogs/mfo/disasm-bothhands-item.md`, re-read for H-C1. Mirrored with section 6 to Linux-Native-Tools `actor-ai-and-packages.md` section 13.

| piece | AE 1.6.1170 | SE 1.5.97 | 1.7.104 |
|---|---|---|---|
| AddItem (slot split / mask) | `0x811AC0` (id 44881) | `0x777BA0` (43650) | `0x8269A0` |
| SPEL adder (type, race slot, skill visitor, create, AddItem) | inlined in the factory `0x811CC0` (44882) at `0x812156` | `0x7789F0` (43660) | inlined |
| item create (classify, then the COST GATE) | `0x8132A0` (44898), gate `0x81337B..0x81339A` | `0x778E80` (43665), gate `0x778F75..0x778F94` | `0x828180`, gate `0x82825B..0x82827A` |
| cost = CalculateCost(spell, actor) | `0x81DA70` (45323) -> `0x14C1F0` (11321) | `0x781450` (43933) -> `0x101A30` (11213) | `0x832F60` -> `0x151780` |
| cost AV (types 0 / 3 / 5 -> Magicka 0x19) | `0x5C6670` (34609) | `0x556780` (33817) | `0x5D51C0` |
| ActorValueOwner in Actor | `+0xB8` | `+0xB0` | `+0xB8` |
| GetPermanentActorValue (Character AVO slot 2) | `0x6B23A0` -> `0x6B3860` reads `+0x23C` | `0x620E60` -> `0x6221E0` reads `+0x234` | `0x6C4E20` -> `0x6C62E0` reads `+0x23C` (6.4) |

The gate: `if (cost > 0 && costAV not in {-1, RightItemCharge, LeftItemCharge} && actor->AVO.GetPermanentActorValue(costAV) <
cost) -> no item`. `cost` is the caster's real cost (perks and skill applied), times the kept row's minimum cast time GMST for a
Concentration spell (6.2). Permanent = base + permanent modifier: a TEMPORARY modifier and damage do not count.

Field fit: 'Call of the Wild' (FIELD 11-30): his cost 120, the lend +334 applied as a TEMPORARY modifier, permanent 64 < 120,
so no item, no 0x0F, no caster, exactly the observed NOT BUILT. 'Prepare for Adventure' (FIELD 11-30c): permanent 115 against
an engine cost of 28.1, item built. CORRECTION: the 11-30 drop is NOT on a BothHands path (AddItem keeps one item for a
`kUseAllParents` slot and drops only a zero mask).

Open reads, as H-C1 found them: the 1.7.104 `GetPermanentActorValue` body is now read (6.4, same as AE), the concentration
factor is decoded (6.2). H-C1 reports the gate through ONE reader, `castclassify::CapacityRefuses` (the claimed line, the
carrier line, the probe's capacity line) and does NOT open it (that would be a new engine seat).

## 5. P4: the package cast (UseMagic), research only

- `BGSProcedureUseMagic` vt AE `0x1857C50`, exec state `BGSProcedureUseMagicExecState` vt `0x1857DC0`. Slot 0x0C
  (`0x487A80`) checks the actor's process and state and runs the update `0x487CB0`.
- The start (AE `0x4888AD`): when the procedure's parameter 10 has bit 1 set, `0x6C3E70(actor, target)` (the same dual
  start as the combat AI's dual leaf), else `MagicCaster::CastSpell` `0x5BB720(caster, exec state+0x38 spell, target, 0)`
  (the same call the combat leaf makes). Cast time comes from parameters 4 and 5 (`0x454ED0`, min / max), stored at
  `state+0x54`. The target must lie inside GMST `fAIAimBlockedToleranceDegrees` of the actor's facing.
- The end (`0x4891A0`): `0x5BBFA0(caster, 0)` (the caster's interrupt) and `SetDualCasting(false)`, then process resets.
- So a package cast is the engine's own animated start (the graph drives it like any cast, Linux-Native-Tools section
  10.5), and it has a dual road too. Already known there (section 5): a UseMagic package roots the actor and casts free.
  NOT read: whether the procedure accepts a 0xFF form in its spell parameter, what it does to the package stack, the
  parameter names behind indices 4, 5 and 10. No build before a second plan.

## 6. H-C1 reads: the classify visitor, the concentration cost factor, the keyword destructor (DISASM 2026-11-30)

Opus 5.5, 2026-11-30, branch `feat/hc1-carrier-row` (plan `_agentlogs/mfo/hc1-plan.md` step A). Read today, three runtimes.

### 6.1 The classify visitor writes nothing but through KEEP-BEST (trap T2: the carrier may skip the chain)

| | AE 1.6.1170 | SE 1.5.97 | 1.7.104 |
|---|---|---|---|
| visitor (CombatMagicItemData slot 1) | `0x81D830` | `0x7811F0` | `0x832D20` |
| hostile bit getter (MGEF `+0x10`->`+0x68` bit 0) | `0x143430` | `0xF8590` | `0x1489C0` |
| key hash (CRC table, writes only `[rcx]`) | `0xCC8460` | `0xC06570` | `0xCE25F0` |
| KEEP-BEST | `0x81DBA0` | `0x7815A0` | `0x833090` |

Body, the same on all three: key = archetype (MGEF `+0xC0`) `<<16` | primary AV byte (MGEF `+0xC4` when the archetype's
info bit 1 is set, else 0xFF) `<<8` | hostile `<<1` | resolver `+0x4C` (self); hash it into a STACK slot; look the key up;
on a hit call KEEP-BEST(resolver, effect, row, 1.0). Then, when the archetype is AV-keyed and the secondary AV (MGEF
`+0xE0`) is not -1, the same with the secondary AV and weight MGEF `+0xBC` (`secondAVWeight`). Return 1. The only store
outside `rsp` is inside KEEP-BEST. So a branch that calls KEEP-BEST itself and returns 1 without the chain loses
nothing (no `+0x4D` byte, no duration, no count is written by the visitor).

KEEP-BEST (AE, read in full): score = row fn20 x weight x (row `+0x4D`-dependent duration / area factor), then row fn28;
it ADDS the score to resolver `+0x48`, and only when the score is strictly greater than `+0x38` AND the row's creator
(`+0x18`) is non-null it writes `+0x38` = score, `+0x30` = effect, `+0x40` = the ROW pointer.

### 6.2 The concentration cost factor is the kept row's minimum cast time GMST

Item creation's cost helper (AE `0x81DA70` id 45323, SE `0x781450` id 43933, 1.7.104 `0x832F60`):
`cost = MagicItem::CalculateCost(spell, attacker)`, then for a Concentration spell (AE `0x5C6850`) `cost *=
[[resolver+0x40]+0x10]+8`. `resolver+0x40` is the row KEEP-BEST kept (6.1), the row's `+0x10` is a `RE::Setting*` (a GMST)
and `+8` its float. So the factor is that row's MINIMUM CAST TIME. Decoded on all three runtimes from the static table
(AE `0x20163B0`, SE `0x1DF2B00`, 1.7.104 `0x20B98D0`, 0x30 a row):

| rows | GMST (default) |
|---|---|
| 0, 1, 2 (ValueModifier Health / Magicka / Stamina, hostile) | `fCombatMagicOffensiveMinCastTime` (3.0) |
| 3, 4, 9, 10, 11, 12, 19, 22 (incl. both Script rows) | `fCombatMagicDefaultMinCastTime` (1.0) |
| 5, 6, 7 | `fCombatMagicTargetEffectMinCastTime` (10.0) |
| 8 | `fCombatMagicParalyzeMinCastTime` (2.0) |
| 13 (Ward) | `fCombatMagicWardMinCastTime` (1.5) |
| 14, 15 (Summon) | `fCombatMagicSummonMinCastTime` (15.0) |
| 16 (Cloak) | `fCombatMagicCloakMinCastTime` (5.0) |
| 17 (Light) | `fCombatMagicLightMinCastTime` (10.0) |
| 18 (Invisibility) | `fCombatMagicInvisibilityMinCastTime` (15.0) |
| 20 (Armor) | `fCombatMagicArmorMinCastTime` (15.0) |
| 21 (Reanimate) | `fCombatMagicReanimateMinCastTime` (15.0) |

Script row Setting objects: AE `0x1FFF628`, SE `0x1DDC3C8`, 1.7.104 `0x20A2A08` (all named
`fCombatMagicDefaultMinCastTime`). The replica (`castclassify::CapacityRefuses`) reads the LIVE row's `+0x10` Setting
(a GMST a plugin may change) and checks its name at install. A carrier copy is always kept on a Script row, so its factor
is known. For a native spell the factor is known only when every row its effects can key carries the same Setting;
otherwise the replica says "not judged".

### 6.3 The keyword array of a SpellItem is freed with the allocator `RE::free` uses (step H allowed)

SpellItem vtable slot 0 -> SpellItem dtor -> MagicItem dtor -> the BGSKeywordForm component dtor (`this+0x40`), which
frees `keywords` (`+8`) with `MemoryManager::Deallocate(singleton, ptr, false)` and does not touch it otherwise:

| | AE | SE | 1.7.104 |
|---|---|---|---|
| BGSKeywordForm base dtor | `0x1D2F40` | `0x187E90` | `0x1D8600` |
| singleton it passes | `0x35F11E0` | `0x1EBD280` | `0x369A810` |
| `MemoryManager::GetSingleton` (fork, ids 11141 / 11045) returns | `0x35F11E0` | `0x1EBD280` | `0x369A810` |
| `Deallocate` (ids 68117 / 66861) | `0xCC4510` | `0xC02560` | `0xCDE6A0` |

CommonLib's `RE::free(p)` is `MemoryManager::GetSingleton()->Deallocate(p, false)` (fork `include/RE/M/MemoryManager.h`),
and `BGSKeywordForm::AddKeywords` allocates with `RE::calloc` from the same heap. So an OWNED keyword array on a pool copy is
freed by the form's own destructor in the load purge, and `ResetAll` must not free it.

### 6.4 `GetPermanentActorValue` on 1.7.104

Character's ActorValueOwner vtable (1.7.104 `0x1923CE8`) slot 2 = `0x6C4E20` -> `0x6C62E0`, which reads the permanent
modifier at actor `+0x23C` (Magicka) through `this - 0xB8`: the AVO sits at Actor `+0xB8`. Byte-identical to AE
(`0x6B23A0` -> `0x6B3860`). So the capacity gate's permanent pool is the same expression on AE and 1.7.104 (SE `+0xB0` /
`+0x234`). The replica calls it through `AsActorValueOwner()`, never by offset.
