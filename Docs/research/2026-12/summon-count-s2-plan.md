# Summon apply count (ABI v51): plan for slice S2

MFO card 86e3e89w7, slice S2 (Harbinger). Fable plan, 2026-12-13, against Harbinger origin/main `2bc84a7`
(ABI v50) and MFO main `2a7f706f` (S1 merged). **Plan only. No code in this branch.** A fresh Opus codes it,
another Opus reviews it (tier A: ABI, byte-shared header, engine seats).

Parent plan: MFO `Docs/research/2026-12/summon-count-plan.md` (sections 1.3, 1.4, 3.5, 3.6 and marth's
decisions of 2026-12-08). Line numbers below are from `2bc84a7`. Re-verify before editing.

## 0. Summary

- A gambit row may keep 2 or more of the SAME summon. Three things refuse the second cast below MFO. Two were
  known: the engine's summon caster start test and Harbinger's composed copy of it on the Summon row. **The
  third is new, found here: the engine's summon ITEM refuses to EQUIP the spell while it has an effect on the
  caster, and Harbinger has no equip admission on the Summon row.** So a count on the start seat alone would
  never fire. S2 has two sites: the 0x06 start seat and the Summon item's 0x0F equip seat.
- The engine code is the same shape on 1.6.1170, 1.5.97 and 1.7.104 (section 1). Both seats are already
  hooked on all three. S2 adds **no hook seat, no id-based call, no `VerifiedAddresses` row**.
- ABI v51, append only: a 3-bit field in `CastRequest::flags` (bits 19 to 21), one coverage bit
  (`kCastSeat_ApplyCount = 1u << 20`). No struct, slot or layout change.
- The count needs `kCastFlag_FireOnce` on the same claim. One claim casts one summon. That closes the
  in-flight double (the start seat is hand-blind).
- **F2 is still unknown**: whether the engine keeps the first summon when a second of the same spell lands.
  Not disassembled, not yet observed in the field. The S2 coder does not start until MFO's
  `summon.count_two_oneshot` has a PASS on record (section 2).

## 1. Engine reads (disassembled, all three runtimes)

Binaries: MFO `binaries/1.6.1170/SkyrimSE.unpacked.exe`, `binaries/1.5.97/SkyrimSE.unpacked.exe`,
`binaries/1.7.104/SkyrimSE.exe`. Ids are Address Library ids (1.7.104 has no id for these in the fork's
table, addresses come from the verified vtable rows).

### 1.1 The "already applied" walk (F4: the twins are the same)

| | 1.6.1170 | 1.5.97 | 1.7.104 |
|---|---|---|---|
| walk `(actor, item)` | `0x81E400` id 45344 | `0x782090` id 43953 | `0x8338F0` |
| MagicTarget in the actor | `+0xA0` | `+0x98` | `+0xA0` |
| visit effects | `0x5C4380` id 34540 | `0x554500` id 33756 | `0x5D2ED0` |
| visitor vtable | `0x18D53E8` | `0x168AD90` | `0x19539B0` |
| visitor Accept | `0x838A30` id 46760 | `0x78FAE0` id 44202 | `0x84D910` |

Same body on all three: a null actor answers false. `item->vfunc[0x2A8 / 8]() == 2` (concentration) answers
false. Otherwise it visits the actor's active effects. Accept is `result = (effect[+0x40] == item)` and
returns "continue" only while there is no match, so **the walk stops at the first match. The engine's answer
is a yes or no, never a count.** It visits every listed effect. It does not test an inactive or dispelled
flag.

Harbinger's `AlreadyApplied` (`native/core/CastSeats.cpp:408`) is this walk in plain C++ through the fork's
members, so it needs no per-runtime offset. The count in section 3 is the same walk without the early stop.

### 1.2 The start test (`CombatMagicCasterSummon::CheckStartCast`, vfunc 0x06)

`0x8203B0` id 45385 / `0x784080` id 43992 / `0x8358A0` (row `CombatMagicCasterSummon` in
`Docs/VERIFIED-ADDRESSES.md:44`). Same call order on all three:

1. The caster type's timer in the controller's inventory (`now - t0 > t1`, else NO).
2. `0x81E500` id 45347 / `0x7821F0` id 43955 / `0x8339F0` `(caster, controller)` must be true.
3. The applied walk `(attacker, caster->magicItem)` must be **false**.
4. `0x81E290` id 45343 / `0x781F00` id 43952 / `0x833780` (the effect can apply) must be true.
5. A combat state test (`item[+0x38]` above a constant reads state byte `+5`, else `0x841850` id 46950 /
   `0x7AA8F0` id 45653 / `0x856750`).

Harbinger's 0x06 thunk does not chain these for a claim. The claim answers WHETHER, and the applied walk is
composed back as a NO (`CastSeats.cpp:647-672`).

### 1.3 The equip test (F3: the item holds the same bound)

`CombatInventoryItemMagicT<Magic or Staff, CombatMagicCasterSummon>` slot 0x0F (`CheckShouldEquip`), rows
`CombatInventoryItemMagicT.MagicSummon` and `.StaffSummon` (`Docs/VERIFIED-ADDRESSES.md:59,74`):

| | 1.6.1170 | 1.5.97 | 1.7.104 |
|---|---|---|---|
| Magic item 0x0F | `0x8318F0` | `0x7964B0` | `0x846DE0` |
| Staff item 0x0F | `0x831370` | `0x797670` | `0x846860` |
| base half | `0x8199A0` (`mov al, 1`) | `0x77F5F0` | `0x82E880` |
| Summon `CheckShouldEquip(cc, item)` | `0x8201F0` id 45384 | `0x783F00` id 43991 | `0x8356E0` |

Both item kinds are `base && Summon::CheckShouldEquip(cc, item)`. That function, same order on all three:

1. Fleeing (`[cc+8]+4`) answers NO.
2. The caster type's timer (as 1.2 step 1).
3. Afford (`0x81E170` id 45342 / `0x781DC0` id 43951 / `0x833660`).
4. **The applied walk `(attacker, item->vfunc[0xB0]())` must be false.**
5. `0x81E290` twin (the effect can apply).
6. The same combat state test as 1.2 step 5.

So with one Matron out, the engine never equips Conjure Matron again. Harbinger's equip seat
(`native/core/EquipGate.cpp`) has an admission for the four hostile rows, Ward and Bound Item
(`:962-1011`, `RowEquipLogic.h`) and for the carrier copy. **The Summon item has none** (`:928` lists it
among the rows "with NO admission"). For a claimed summon the engine's 0x0F answer stands today.

Slot 0x0C (`0x819AA0` / `0x77F6F0` / `0x82E980`) is shared by the Magic and Staff Summon items. Its 1.6.1170
body calls three of the item's own vfuncs (0x30, 0x48, 0xB0) and tail-jumps to `0x819C10`. It holds no
applied test. Only that body was read. It is not `CheckShouldEquip` and S2 does not touch it.

### 1.4 What this means for S2

Two seats must know the count: 0x06 (compose) and 0x0F on the two Summon item vtables (admit). Both are
already hooked and verified on all three runtimes. The potion-kind Summon item
(`CombatInventoryItemMagicT.PotionSummon`) belongs to the potion allowance and is not touched.

## 2. F2: does the engine keep two summons of one spell?

**Unknown here.** Expected yes, because the player's Twin Souls keeps two summons of one spell in the
vanilla game through the same effect code. That is play knowledge. The function that adds an effect to a
target (and may replace an older one of the same spell and caster) was not disassembled, and no log of ours
shows two live summons of one spell.

MFO S1's DEV self-test `summon.count_two_oneshot` observes exactly this on the one-shot road. It is merged
(`2a7f706f`) and has no field result on record yet.

Why it matters to S2 and not only to MFO: if the second cast REPLACES the first, the applied count stays at
1, a claim that allows 2 is answered YES again after every cast, and the follower recasts the same summon
for the whole fight. The count would be a recast loop.

**Rule for the brief: the S2 coder is not dispatched until the coordinator has a `summon.count_two_oneshot`
PASS line (two commanded actors of one spell alive at once) from a field run, and pastes it into the brief.**
A FAIL ("first familiar gone when the second lands") stops the card at MFO plan section 1.4 and S2 is not
built. Principle 5: the disassembly shows the path exists, not that it runs.

Second observation, free with the first field run of S2 itself: the new equip admission only runs when the
engine's 0x0F said NO, and logs it. That line is the proof that 1.3 step 4 runs as read.

## 3. The ABI append (v50 to v51)

### 3.1 Header (`native/APMF_API.h`, byte-shared, append only)

```
kABIVersion = 51                                    (:96)

// in enum CastFlags, after kCastFlag_CarrierRow (1u << 18):
kCastFlag_ApplyCountShift = 19,
kCastFlag_ApplyCountMask  = 0x7u << 19,             // bits 19-21

inline constexpr std::uint32_t MakeApplyCount(std::uint32_t allowed);   // clamp 1..8, stores allowed - 1
inline constexpr std::uint32_t ReadApplyCount(std::uint32_t flags);     // returns 1..8, 1 when the field is 0

// in enum CastSeatCoverage, after kCastSeat_CarrierRow (1u << 19):
kCastSeat_ApplyCount = 1u << 20,                    // v51
```

- Field value n means "up to n + 1 applications of this spell may be on the caster". 0 is today's bound.
  `MakeApplyCount(1)` is 0, so a claim for one summon is byte for byte the claim of today.
- No new slot, struct or enum value elsewhere. The interface object stays an `APMF_API_v38`, `abiVersion`
  reports 51. Follow the v47 and v50 pattern: a short comment at the flag, a full "ABI v51: APPLY COUNT"
  block at the end of the header, `static_assert`s that the mask overlaps no other `kCastFlag_*` bit and no
  stop-percent bit, and that `ReadApplyCount(MakeApplyCount(k)) == k` for 1 to 8.
- Bits 22 to 31 stay free. Coverage bit 15 stays unused (it was skipped before, do not fill it).
- MFO's `native/APMF_API.h` is replaced by this file byte for byte (S3 does it, sha256 and md5sum equal).

### 3.2 What the client declares

`RequestCast` with `req.flags |= MakeApplyCount(n) | kCastFlag_FireOnce`, the spell a Summon Creature spell,
target the caster (0 or his own id, as a summon claim of today).

Meaning: "this claim may cast its spell once, if fewer than n effects of that spell are on the caster".

**Refused at the call** (`kInvalidHandle`, logged by name, dry run answers the same; pure flag logic in a
new `native/core/ApplyCountLogic.h` in the style of `CarrierLogic.h RefuseFlags`, wired in
`ControlMap.cpp` beside `:885-905` and `:601-620`) when the field is not 0 and:

- the mechanism is not armed on this install (3.4),
- `kCastFlag_FireOnce` is not set,
- `kCastFlag_DenyHandOnly` (drives nothing), `kCastFlag_CorpseTarget` (the Reanimate seat), `kCastFlag_CarrierRow`
  (a copy has its own effects), `kCastFlag_DualCast` (two hands are two applications in one cast),
  `kCastFlag_Concentration`, `kCastFlag_FromPackage` (the spell must be named at the call), a stop percent,
- it comes through `RequestEx(kIntent_Cast)` (that form carries no target, same as FireOnce).

**The field does nothing** (the claim stands with today's bound, one log line per actor and spell) when the
spell is not a Summon Creature spell (`castclassify::IsPlacementSpell && !IsReanimateSpell`), when its
casting type is concentration, or when the claim drives a proxy (`claim.proxy != 0`, the effect on the
caster would name the copy and the count would read 0). This is resolved ONCE, where the claim is applied
on the writer thread, into a new internal `CastSeatClaim::applyAllowed` (`std::uint8_t`, default 1,
`ControlMap.h:86`, the same way v50 resolves `carrier`). **The seats read `applyAllowed`, never the raw
bits.** `CastSeatClaim` is internal, not ABI.

The flags are fixed at `RequestCast`. Repoint cannot change the field.

### 3.3 How the seats use it

One counting walk, beside `AlreadyApplied`:

```
int AppliedCount(RE::Actor*, RE::MagicItem*)   // null or concentration -> 0, else every listed effect with ae->spell == item
```

`AlreadyApplied` and `EffectAlreadyOn` stay as they are for every other reader (`EquipGate.cpp:974,975,1023`,
`CarrierProbe.cpp:831`, `FoNo`).

**Start seat (0x06, `CastSeats.cpp:647-672`).** Only when the row is Summon (the row's bit is
`kCastSeat_Summon`, never "any `Bound::kCaster` row": Bound Item must not get it) and
`m.claim.applyAllowed > 1`: the bound becomes `AppliedCount(caster, magicItem) >= applyAllowed` answers NO
with "N of M applications are already active on the caster". Everything else in that block is untouched.
The fire-once block right below (`:679-697`) then runs as today, and because FireOnce is required it gives
the two things the count alone lacks: NO while either hand is already casting the form, and NO for good
once this claim's cast has fired.

**Equip seat (0x0F, `EquipGate.cpp`).** A third admission block after the carrier admission, same shape:
`!engineSays`, a live hand seat whose driven form is this item, `castWins(...)`, the item vtable is one of
the two Summon item vtables (resolved once at Install from vtables this Install hooked, kept apart from
`g_rowItemVts` so the `bRowVerdict` probe and the other arms do not change), `kCastSeat_Summon` in
`castseats::CoverageMask()`, and `handSeat.applyAllowed > 1`. Then, with
`n = AppliedCount(attacker, spell)`:

```
Decide(fleeing, n, allowed, broke):
    fleeing              -> keep NO
    n == 0               -> keep NO   (nothing is loosened: the first summon is the engine's own answer, as today)
    n >= allowed         -> keep NO   (the cap)
    broke (spell item)   -> keep NO   (SpellItemBroke, as the row admission)
    else                 -> ADMIT
```

`Decide` is pure, in `ApplyCountLogic.h`. One log line per decision, rate limited like the carrier line,
naming the count ("applications 1 of 2").

### 3.4 Coverage bit, arming, older versions

`kCastSeat_ApplyCount` is reported in `APMF_ServeInfo::castSeats` (`ClientAPI.cpp:509-513`) only when all
hold: `kCastSeat_Summon` is in the mask (the Summon caster seats are installed), both Summon item vtables
carry the 0x0F seat, FireOnce is armed, and `[CastSeats] EnableSummonApplyCount` is not 0 (new INI key,
default 1, `Docs/INI-REFERENCE.md`). When not armed: one WARN naming the missing part at install, the bit is
clear, and a request with the field set is refused.

- **Client gate: `abiVersion >= 51` AND `kCastSeat_ApplyCount`.**
- A Harbinger under v51 IGNORES the bits (cast flags have no unknown-bit refusal, checked in
  `ControlMap.cpp`). The claim stands with today's bound and never fires for a second summon. A client that
  does not gate would hold a hand for nothing. Fail closed for the count.
- A client built against v50 or older never sets bits 19 to 21. Its claims are unchanged on a v51 Harbinger.

### 3.5 Deny completeness: what the count must NOT loosen

| Thing | Stays |
|---|---|
| Every row except Summon (Bound Item too) | untouched, the field is never read there |
| A claim with the field 0, on any row | byte for byte today's path |
| The first summon of a count claim (0 on the caster) | the engine's own equip answer, today's start answer |
| More than the declared number | NO at both seats |
| Two casts from one claim, or both hands at once | FireOnce (required), DualCast refused |
| Fleeing, cannot afford | kept at the equip admission |
| Concentration, Reanimate, carrier copies, proxies | the field is refused or does nothing |
| The list's summon limit | not Harbinger's. See the client's part below |
| Deny-complete on the claimed hand, per-hand scoping, `castWins` ranking | untouched |

What an admitted second summon no longer asks at the equip: the caster type's timer, "the effect can apply"
and the combat state test (1.3 steps 2, 5, 6). The start seat already answers a claim without them, and the
row admissions of v46 made the same trade. It goes in the header's v51 block as the client's part.

**The client's part** (header text): Harbinger counts effects, it does not read the commanded-actor limit.
A claim that allows more than the list's limit makes the engine dismiss the oldest summon. The client keeps
the count at or under the limit, and files the next count claim only after it has seen the previous cast's
effect.

`Docs/DENY-COMPLETENESS-AUDIT.md` gets the Summon row's new sentence. `Docs/FACETS.md` ch.8b "Cast seat
coverage" gets the bit.

## 4. Seats and ids

| Seat or call | Verified row today | New row needed |
|---|---|---|
| Summon caster 0x06 (hooked) | `CombatMagicCasterSummon` | no |
| Magic and Staff Summon item 0x0F (hooked) | `CombatInventoryItemMagicT.MagicSummon`, `.StaffSummon` | no |
| The applied walk | not called (plain C++ on fork members) | no |
| `offsetof(RE::ActiveEffect, spell) == 0x40` | `static_assert` at `CastSeats.cpp:406` | no, `AppliedCount` sits under it |

No new hook, no new id. The coder adds the function addresses of section 1 to the banner comments
(`CastSeats.cpp:170-186`, the `EquipGate.cpp` admission banner) and updates the "code" text of the two item
rows through `tools/verified_addresses/spec.json` and a regenerated doc only if the generator carries that
text. If regenerating changes `native/VerifiedAddresses.h` at all, stop and report.

To verify in the fork (`_commonlib/mit-3.7-fork` at the registry's SHA), not guessed: `ActiveEffect::spell`,
`MagicTarget::GetActiveEffectList`, `MagicItem::GetCastingType`, and the two Summon item `VTABLE_` names
already used at `EquipGate.cpp:1259,1276`.

## 5. Tests, the Harbinger-side check, the S3 contract

**Host test** `tools/apply_count/apply_count_test.cpp` (pattern: `tools/carrier`, `tools/row_equip`,
`tools/fire_once`), standard headers plus `APMF_API.h` and `ApplyCountLogic.h`:

- `MakeApplyCount` / `ReadApplyCount` round trip 1 to 8, clamp of 0 and 9+, field 0 reads 1.
- The mask overlaps no other cast flag (compile time).
- `RefuseFlags`: every refused pair of 3.2 by name, the accepted shape, field 0 always accepted.
- `Decide`: the full table over fleeing, n 0 to 9, allowed 1 to 8, broke. Only `0 < n < allowed`, not
  fleeing, not broke admits.
- The start bound: `n >= allowed` for allowed 1 equals today's `AlreadyApplied` (n >= 1).

**Harbinger-side check** (no client needed to prove "nothing changed"): local MSVC build green on the final
SHA, all host tools pass, and the install log shows the arm line and the coverage bit. The log lines S3 and
the field run key on:

- `[ch.8b apply count] armed (ABI v51)` or `NOT armed: <why>`,
- `[ch.8b seat 0x06] ... NO on the Summon caster: 2 of 2 applications are already active on the caster`,
- `[t2a apply count equip] ... the engine's Summon item said NO -> ADMITTED (applications 1 of 2)`.

The field proof is MFO's `summon.count_two_claim` (S5). Harbinger ships no self-test of its own for this.

**Hand-off contract for MFO S3:**

1. Gate: `abiVersion >= 51 && (castSeats & kCastSeat_ApplyCount)`. Otherwise hold the row (MFO plan 3.6),
   never the one-shot.
2. File `MakeApplyCount(min(wantEff, 8)) | kCastFlag_FireOnce`. A want of 1 sets no field. The count and
   fire-once are part of the claim identity (a change is release and re-file).
3. One claim casts once and ends `kClaimEnd_Fired`. The next summon is a new claim, filed after MFO's own
   Landing gate clears.
4. Never with `kCastFlag_CarrierRow`. Harbinger already runs a summon on its native row.
5. MFO keeps `wantEff` at or under the list's limit (its `Judge` step 4 already does).
6. The substrate road files the same `RequestCast` flags.
7. Mirror `native/APMF_API.h` byte for byte.

## 6. Traps, the coder brief, review focus

**Traps**

1. Start seat alone is not enough. Without the equip admission the claim stands and never fires (1.3).
2. `Bound::kCaster` is two rows. Key the count on the Summon row, not on the bound kind.
3. The start seat is hand-blind. Do not drop the FireOnce requirement to "simplify".
4. The seats read `applyAllowed`, not the raw bits. A raw read would serve the count on a proxy claim.
5. `n == 0` keeps the engine's equip NO. Admitting there would change the first summon of every count row.
6. Combat thread rules of both files hold: no lock, no FormID lookup, no allocation in the walk, copy-out
   claim only.
7. `AlreadyApplied` has four other readers. Do not change its meaning.
8. `EquipGate.cpp` and `CastSeats.cpp` sizes: report the line counts, never split inside this task.
9. Do not call the engine's walk by id. 1.7.104 has no id for it in the fork's table.
10. Do not start before the F2 line is in the brief (section 2).

**Coder brief outline** (fresh Opus, tier A, one brief end to end)

- Worktree and branch: this one (`_tuning/wt-summon-s2`, `feat/summon-count-s2`). Disk log
  `/mnt/gaming/modlists/Projects/_agentlogs/apmf/summon-s2-code.md`, WIP pushes, HANDOFF at the end.
- Read first: this plan, CLAUDE.md, MAP.md entries for `core/CastSeats.cpp`, `core/EquipGate.cpp`,
  `core/ControlMap.cpp` (their "What breaks"), `Docs/REVIEW-BACKLOG.md` rows for those files,
  `Docs/INVARIANTS.md` on the copy-out claim and combat thread reads.
- File boundary: `native/APMF_API.h`, new `native/core/ApplyCountLogic.h`, `native/core/CastSeats.cpp/.h`,
  `native/core/EquipGate.cpp`, `native/core/ControlMap.cpp/.h`, `native/core/ClientAPI.cpp` (coverage bit,
  the v51 release name at `:590-593`), new `tools/apply_count/`, and docs: `Docs/APMF_API-HISTORY.md`,
  `Docs/APMF_API-REFERENCE.md`, `Docs/FACETS.md`, `Docs/DENY-COMPLETENESS-AUDIT.md`, `Docs/INI-REFERENCE.md`,
  `Docs/STATUS.md`, MAP.md ("to change the apply-count rule edit `ApplyCountLogic.h`"). Anything else is
  reported, not touched. No MFO file.
- Verify every symbol in the fork. Local MSVC build green on the final SHA. Host tools run and pasted.
- No merge, no tag, no force push, no split. Name 1 to 5 uncertain spots for the reviewer.

**Review focus** (Opus, tier 3, adversarial)

- Field 0: both seats and `RequestCast` are byte for byte unchanged (walk the diff for any read outside an
  `applyAllowed > 1` or `field != 0` test).
- The count never reaches Bound Item or any other row.
- Header: append only, no renumbering, asserts present, `kABIVersion` 51, history doc row.
- Refusal table complete, dry run and real call agree.
- `applyAllowed` set in exactly one place, on the writer thread, and copied by value.
- The equip admission's vtable set comes only from vtables Install hooked. Arm and coverage bit agree with
  what the seats can really serve on each runtime.
- Combat thread safety of `AppliedCount`.
- Unrequested scope: `git diff --stat` read for files outside the boundary.

## 7. Questions for marth

None. The open point is a field fact (F2, section 2), not a choice. The design choices here (FireOnce
required, the first summon keeps the engine's equip answer) follow rulings already given and are stated for
the reviewer.
