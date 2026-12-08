# Plan: ch.29 ProjectileAim never installs (the AimSolve seat check)

ClickUp 1dfcuabg82n. Fable plan 2026-12-07, against origin/main `d234335`. Tier A (engine seat): a fresh Opus codes it, another Opus reviews at tier 3. No code is in this document.

## 1. Proven cause

### 1.1 What the row is (all three executables read by `aim_proof` on 2026-12-07)

Read from `marth-follower-overhaul/binaries/{1.6.1170,1.5.97}/SkyrimSE.unpacked.exe` and `binaries/1.7.104/SkyrimSE.exe`.

| | 1.6.1170 | 1.5.97 | 1.7.104 |
|---|---|---|---|
| solve function (id) | 0x7F7C40 (44396) | 0x75D7B0 (43174) | 0x80C980 (no id) |
| spec signature at the start, hits in .text | 1 (0x7F7C40) | 1 (0x75D7B0) | AE signature, 1 (0x80C980) |
| use site = start + offset | +0x2A6 = 0x7F7EE6 | +0x2E5 = 0x75DA95 | +0x2A6 = 0x80CC26 |
| bytes there | `F3 44 0F 59 15 F1 39 9B 02 EB 04` | `F3 44 0F 59 15 32 D4 7E 02 EB 04` | `F3 44 0F 59 15 91 7F A4 02 EB 04` |
| meaning | `mulss xmm10,[rip+d]` ; `jmp +4` | same | same |
| displacement lands on (.data) | 0x31AB8E0 (id 405286) | 0x2F4AED0 (id 518746) | 0x3254BC0 (no id) |
| Fire / site | 0x286C90 +0xE60, E8 -> 0x7E46C0 | 0x235240 +0xE82, E8 -> 0x74B170 | 0x28C450 +0xE70, E8 -> 0x7F9300 |
| 8 bytes before the E8 | `48 8D 55 30 48 8D 4D 88` | `48 8D 55 60 48 8D 4D C0` | `48 8D 55 30 48 8D 4D 88` |
| aim controller vtable, slot 2 | 0x18C59A8 -> thunk 0x7F7C30 | 0x167E2A8 -> thunk 0x75D7A0 | 0x1943F48 -> thunk 0x80C970 |

Every constant in `native/core/ProjectileAim.cpp:131-134` (`kAE`, `kSE`, `k17`) matches the executables. The engine facts are right. Nothing about the seat itself is wrong.

Note for the 1.7.104 slice: 1.6.1170 and 1.7.104 each hold TWO `mulss xmm10,[gravity]` in the solve, 0x14 apart (AE 0x7F7ED2 and 0x7F7EE6, 1.7.104 0x80CC12 and 0x80CC26). 1.5.97 holds one.

### 1.2 What the self-check accepts

Fork `include/REL/SelfCheck.h:153-155`: a row that passes adds exactly ONE address, `base + rva + bytesOffset`. `IsVerifiedAddress` (`:75-79`) is a binary search of those. `apmf::allowance::SeatVerified(address, seat)` (`native/core/Allowance.cpp:42-49`) decides on the ADDRESS alone. The label is only log text.

`native/VerifiedAddresses.h:298` (AE) `{ 44396, 0x7F7C40, 0x2A6, 11, {...}, "ProjectileAim.AimSolve" }` and `:624` (SE) `{ 43174, 0x75D7B0, 0x2E5, 11, ... }`. So the verified address is the USE SITE: base+0x7F7EE6 on AE, base+0x75DA95 on SE. The function start is not in the set (no other row has rva 0x7F7C40 / 0x75D7B0 with offset 0).

### 1.3 What the install site checks

`native/core/ProjectileAim.cpp:618` `solve = REL::ID(solveId).address()` (the function START), `:625` `SeatVerified(solve, kRowSolve)`. Start is not verified, so the call returns false and logs. `:628` turns that into "the address self-check refused a row".

### 1.4 The field agrees

All four Deck logs (`_evidence/carrier-1207{,b,c,d}/APMF.log`): line 4 `game 1.6.1170.0 322/322 verified` (the row itself PASSED: id, RVA and bytes), line 83 `seat ProjectileAim.AimSolve REFUSED: 0x1407F7C40 (RVA 0x7F7C40)`, line 84 `[ch.29] projectile-aim seat NOT installed`. 0x7F7C40 is the function start. It is the ONLY `[selfcheck] seat ... REFUSED` line in any of the four logs.

Cause, in one line: the row verifies `solve + offset`, the install site asks about `solve`. Present since H5 landed (2026-11-10). On 1.5.97 the code path is the same expression, so it refuses the same way (0x75D7B0 asked, 0x75DA95 verified).

### 1.5 A second, separate defect on 1.7.104

The 1.7.104 table has only two of the six ch.29 rows (`VerifiedAddresses.h:1002-1003`: `ProjectileLaunch` 0x7F9300 and the vtable 0x1943F48). `WeaponFire`, `Site.Launch`, `AimSolve`, `GravityScale` are in the header's "not verified on 1.7.104" list (`:734-737`, "id 18102 / 44396 is not in the idmap"; none of 18102, 44396, 405286 is in any fork `data/idmap-1.7.104-*.csv`). `k17` resolves those four by raw RVA and asks `SeatVerified` for each, so on 1.7.104 FOUR rows refuse. ch.29 has never been installable on 1.7.104, and unlike PotionAllowance (`PotionAllowance.cpp:462`) it does not say so by name. Fixing 1.4 alone leaves this.

## 2. Where the fix goes

Principle: a seat verifies or refuses. Nothing below removes a check or widens what passes.

**Install site (the bug).** Ask about the address the row proves: `SeatVerified(solve + rt->gravityOff, kRowSolve)`. This is not weaker than intended, it is the intended check:
- the row only enters the verified set if the Address Library resolved the id to OUR rva (so `solve`, which comes from the same `REL::ID`, is the function start we disassembled) AND the 11 bytes at the offset matched;
- `solve + gravityOff` is exactly the address the code then reads (`:639-644`), and that re-read (opcode, tail, displacement == the verified gravity address) stays as is.

**Do NOT verify by label.** `IsVerifiedLabel("ProjectileAim.AimSolve")` would pass without binding the address the code computed. That is a weaker check. Rejected.

**Do NOT add a function-start row to make the old call pass.** It would add a row that proves less than the existing one and keep a check that says nothing about the bytes the code reads. Rejected.

**Spec row, 1.6.1170 / 1.5.97: no change.** It is correct (1.1).

**Spec, 1.7.104: rows are missing (1.5).** Add them by the repo's existing raw-RVA road (`spec.json` `raw_rvas` + `tools/verified_addresses/idmap-1.7.104-apmf.csv`, generator `gen_verified_addresses.py:634-658`: the 1.6.1170 signature cut at the raw RVA must hit the claimed 1.7.104 RVA alone). See 4.3.

So: **both**. Slice 1 is the install-site line (1.6.1170 + 1.5.97). Slice 2 is the 1.7.104 rows plus the 1.7.104 branch of the install.

## 3. Other seats of the same shape

Audit of every row with an offset (5 `ripref` + 23 `callsite` in `spec.json`) against its install site on origin/main:

| Row | Install site | Address asked | Verdict |
|---|---|---|---|
| `ProjectileAim.AimSolve` (ripref) | `core/ProjectileAim.cpp:625` | function start | **WRONG, this card** |
| `Substrate.Bark.TimerGate` (ripref) | `channels/SubstrateBark.cpp:275` | `core + (ae ? 0x118 : 0x120)` | correct |
| `Substrate.BSMusicManager.Reader` (ripref) | `channels/CombatSubstrate.cpp:3142` | asks the GLOBAL row (`.Singleton`), reader label unused on AE/SE | correct |
| `Substrate.MenuTopicManager.Reader` (ripref) | `channels/CombatSubstrate.cpp:3149` | global row (`.Singleton`) | correct |
| `Sightline.AIProcess.KnockExplosion` (ripref) | `core/Sightline.cpp:941` | global row (`.WorldScale`) | correct |
| 22 callsite rows other than ch.29's | `CombatReentryDeny.cpp:714,732`, `AnchorGuard.cpp:376`, `CombatSubstrate.cpp:3054-3057`, `SubstrateBark.cpp:272-274`, `SubstratePackage.cpp:188`, `EquipGate.cpp:393,395`, `PotionAllowance.cpp:487-489`, `CombatEntry.cpp:811`, `TorchSeat.cpp:28`, `AttackSelect.cpp:537`, EquipSink sites | a `site` / `fn + offset` value | correct by read; confirmed on 1.6.1170 by the field (no other REFUSED line in four sessions, 322/322) |
| `ProjectileAim.Site.Launch` (callsite) | `core/ProjectileAim.cpp:624` | `fire + siteOff` | correct |

Result: **no other seat is refused this way on 1.6.1170 or 1.5.97.** AimSolve is the only ripref row whose install site asks about the reader function itself, and it asks at the wrong address.

Not proven by the field: the 1.5.97 side of the callsite rows (no 1.5.97 list is installed). They use the same expression with the SE offset, and each offset equals the header's SE row. The reviewer re-checks that list mechanically (6.3).

Related, different shape, already documented and out of scope here: the seats with no 1.7.104 row at all (header `:690-760`). Of those, ch.29 is the one that claims 1.7.104 support in code and then refuses silently; PotionAllowance refuses by name, EquipGate.Light documents it (`EquipGate.cpp:196`), AttackSelect skips its site row on purpose (`AttackSelect.cpp:535-537`).

Why it recurs (backlog note, not this card): `SeatVerified` takes a label it never uses for the decision, so a wrong address with the right label reads as correct in review. A follow-up could make the label binding (`SeatVerified` also requires the label's own row address to equal the address asked). That touches every install site, so it is its own brief.

## 4. Per-runtime paths

### 4.1 1.6.1170
- ids: Fire 18102, Launch 44108, solve 44396, gravity 405286, vtable 210081 (unchanged).
- check: `SeatVerified(base + 0x7F7C40 + 0x2A6, "ProjectileAim.AimSolve")` = RVA 0x7F7EE6, header row `:298`.
- gravity: `SeatVerified(base + 0x31AB8E0, "ProjectileAim.GravityScale")`, header `:299` (unchanged).

### 4.2 1.5.97
- ids: Fire 17693, Launch 42928, solve 43174, gravity 518746, vtable 264187 (unchanged).
- check: `SeatVerified(base + 0x75D7B0 + 0x2E5, ...)` = RVA 0x75DA95, header row `:624`.
- gravity: base + 0x2F4AED0, header `:625` (unchanged).
- Same source line as 4.1 (`solve + rt->gravityOff`); the per-runtime values already live in `kAE` / `kSE`.

### 4.3 1.7.104 (no ids; raw RVAs)
New `raw_rvas` rows in `spec.json` and matching `rva:` rows in `idmap-1.7.104-apmf.csv` (key = the 1.6.1170 RVA):

| Seat label | 1.6.1170 raw RVA | claimed 1.7.104 RVA | what it is |
|---|---|---|---|
| `ProjectileAim.WeaponFire.1_7_104` | 0x286C90 | 0x28C450 | Fire, function start |
| `ProjectileAim.Site.Launch.1_7_104` | 0x287AF0 | 0x28D2C0 | the E8 (Fire +0xE60 / +0xE70) |
| `ProjectileAim.AimSolve.1_7_104` | 0x7F7EE6 | 0x80CC26 | the gravity `mulss` (solve +0x2A6) |

- Labels follow the `.1_7_104` convention of `Substrate.Bark.*` / `EngagementHold.Site.*`. The code's 1.7.104 branch uses these three labels.
- `ProjectileLaunch` (0x7F9300) and the vtable (0x1943F48) already verify on 1.7.104.
- **Gravity global on 1.7.104:** no row is possible (data, no id, the raw road proves code only). Use the repo's established equivalent, `SubstrateBark.cpp:258-264`: the verified reader row, then the opcode and tail bytes, then the decoded displacement. The code already does that decode at `:639-644`; on 1.7.104 additionally require the decoded target to equal `base + 0x3254BC0` (it already compares to `grav`, which is that constant) and SKIP `SeatVerified(grav, kRowGravity)` on this runtime only, with a comment naming the precedent. This is the same proof the generator does for the AE/SE global row, done at run time.
- If the generator cannot cut a unique signature at 0x7F7EE6 that hits 0x80CC26 alone (the twin `mulss` 0x14 earlier makes this the one row at risk), it lists the row as unverified and the header does not get it. Then 1.7.104 must REFUSE BY NAME (PotionAllowance pattern) and the coder reports it. Never hand-write a row, never skip the check.

## 5. Acceptance

1. `native/VerifiedAddresses.h` and `Docs/VERIFIED-ADDRESSES.md` regenerated by `tools/verified_addresses/gen_verified_addresses.py` from OUR executables with the exact command in `Docs/VERIFIED-ADDRESSES.md` (origin/main `:759-767`, including `--idmap tools/verified_addresses/idmap-1.7.104-apmf.csv`). Header diff = the new 1.7.104 rows and the shortened unverified list only. The 1.6.1170 and 1.5.97 tables are byte-identical to before (paste the diff of those two blocks: empty).
2. Local MSVC build green on the final SHA, then CI green on that SHA.
3. Deck (1.6.1170), marth boots and loads only. `APMF.log`:
   - no `[selfcheck] seat ProjectileAim.* REFUSED` line;
   - `[ch.29] projectile-aim seat installed on 1.6.1170: TESObjectWEAP::Fire (RVA 0x286C90) +0xE60 -> Projectile::Launch (RVA 0x7E46C0); aim solve RVA 0x7F7C40 reads the gravity scale at RVA 0x31AB8E0 (now <non-zero>)`. A gravity value of 0.000 here is a finding (the global is 0.0 in the static image and written once by an init); report it, do not mask it.
4. MFO dev gambit `aim.h5_miss_budget` reaches a verdict by itself (5.1).
5. 1.5.97 and 1.7.104: no install available. Proof is the disassembly table in 1.1, the generator output, and the reviewer's read. Say so in the report; do not claim field proof.

### 5.1 MFO plan section: `aim.h5_miss_budget`

State now: FAIL stored in the save's `MFST` record (`MFO.log` 1207d `:435`, "state 3"). A stored result is not re-run, so after the APMF fix it stays a stale FAIL unless cleared.

- **Retest marker (coordinator, at deploy, no code):** on the Deck, `Data/SKSE/Plugins/MFO_SelfTest.ini`: raise `iResetGeneration` by one above its current value and set `sResetOnly=aim.h5_miss_budget` (Docs/SELFTEST.md section 7, `selftest/Runner.cpp:332`). Expect `[selftest] ... reset generation N -> N+1: cleared 1 result(s)`. Read the current value on the Deck first; a value at or below the saved one does nothing.
- **What the test needs, all self-supplied** (`native/selftest/TestsDrive.cpp:541-590`, registered `:638`): the classes add-on live, `bAimBudget` on, Harbinger ABI >= 36, one managed follower. The runner equips Archer (budget default 5), lends a Hunting Bow + 40 Iron Arrows, spawns a hostile (6 respawns), 360 s window. Verdict rules: claim seen within 45 s, 10 resolved shots, then PASS if window misses <= budget, FAIL if more or if nothing was corrected or would-correct, INFO if the budget is >= 10. Timeout is a Retry, not a verdict.
- **Check before the run:** Deck `APMF.ini` `[ProjectileAim] bObserveOnly=0` and `bProjectileAim=1`; MFO `iAimBudgetArcher < 10`. Otherwise the test ends INFO or FAIL for a config reason.
- **Text fix (MFO, tier C, `haiku-coder`, in the MFO selftest round, not this branch):** `TestsDrive.cpp:571`. The state-3 FAIL text blames `bProjectileAim = 0` or the runtime. Replace with text that sends the reader to Harbinger's own reason, e.g. "the ch.29 seat is NOT installed (Harbinger refused it or it is switched off; the reason is the `[ch.29] projectile-aim seat NOT installed --` line in APMF.log)". No ABI change (`APMF_ProjectileAimInfo` is byte-shared and carries no reason string).
- First run after the fix is the first time the miss budget has ever executed in the field. A FAIL on budget or "corrected none" is then a REAL result and goes to an Opus field diagnosis, not back to this card.

## 6. Coder brief outline, traps, review

### 6.1 Slices (one branch `fix/aimsolve-seat` off origin/main, two commits)

- **S1 (1.6.1170 + 1.5.97): the install-site check.** `native/core/ProjectileAim.cpp:625`: ask `solve + rt->gravityOff`. Comment at `:613-627` and the header comment `:43`, `:60` state that the AimSolve row verifies the use site. Deployable alone; this is what the Deck acceptance needs.
- **S2 (1.7.104): rows + branch.** `spec.json` `raw_rvas` +3, `idmap-1.7.104-apmf.csv` +3 (with evidence text in the file's existing style), regenerate header + doc, `ProjectileAim.cpp` 1.7.104 branch: the three `.1_7_104` labels, gravity by verified reader + decode (4.3). Update the hand-maintained part of `Docs/VERIFIED-ADDRESSES.md` (the apmf.csv paragraph near `:770`), `MAP.md:2670` rows list (and its "What breaks" note: the AimSolve row verifies the use site, the 1.7.104 global has no row), `Docs/STATUS.md`.
- **MFO (separate, tier C):** the text at `TestsDrive.cpp:571`. Coordinator: the retest marker.

### 6.2 File:line list (origin/main `d234335`)

- `native/core/ProjectileAim.cpp`: `:84-89` labels, `:119-134` `RtSpec` + `kAE/kSE/k17`, `:613-629` resolve + checks (**`:625` the bug**), `:631-646` byte re-checks, `:696-702` installed line.
- `native/core/Allowance.cpp:42-49` `SeatVerified` (read only, do not change).
- `native/VerifiedAddresses.h`: `:295-300` AE, `:621-626` SE, `:734-737` unverified notes, `:1002-1003` 1.7.104 (GENERATED, never hand-edit).
- `tools/verified_addresses/spec.json`: AimSolve row at `:4973`, `raw_rvas` array at the end.
- `tools/verified_addresses/idmap-1.7.104-apmf.csv` (22 rows today).
- `tools/verified_addresses/gen_verified_addresses.py`: `:257-279` `make_sig`, `:340-381` ripref, `:634-658` raw rows (read only; must stay identical to MFO's copy, so NO generator edits).
- Fork: `_commonlib/mit-3.7-fork/include/REL/SelfCheck.h:75-79, 153-155` (read only).
- Precedents: `channels/SubstrateBark.cpp:245-276`, `core/AttackSelect.cpp:528-538`, `core/PotionAllowance.cpp:462`.
- MFO: `native/selftest/TestsDrive.cpp:571`, `native/selftest/Runner.cpp:332`, `Docs/SELFTEST.md` section 7.

### 6.3 Traps

1. The fix is one expression. Do not add a function row, a label check, or a fallback that installs when the row fails.
2. `SeatVerified` logs an error on every false. Do not probe two addresses "to see which passes": a correct build logs zero REFUSED lines.
3. `VerifiedAddresses.h` is generated. Any hand edit is a review reject. The generator needs `capstone` (not in the system python here; earlier rounds used a venv with `pefile` + `capstone`, find it or make one in the scratchpad) and both Address Library files.
4. No generator change (it is shared with MFO, `Docs/VERIFIED-ADDRESSES.md` "Keep ... identical in MFO and APMF").
5. 1.6.1170 has two gravity `mulss` in the solve. The row and the code use the SECOND (+0x2A6, followed by `EB 04`). The raw 1.7.104 row is cut at 0x7F7EE6, not 0x7F7ED2.
6. On 1.7.104 the solve start (0x80C980) has no row after S2 and must not be passed to `SeatVerified`. It is used only as the base of the offset and in the log line.
7. Skipping the gravity row check is for 1.7.104 only. On 1.6.1170 / 1.5.97 `SeatVerified(grav, kRowGravity)` stays.
8. `SiteIntact`, `Thunk`, the trampoline and the hit sink are not in scope. Diffstat outside the files in 6.1 is a STOP.
9. The installed line prints `*g_gravityScale` at kDataLoaded. Leave it; it is the field observation that the global is live (principle 5).
10. Base on origin/main, not the local checkout (it sits on `fix/backlog-b35-b200`). Work in a worktree.

### 6.4 Brief outline for the Opus coder

- Goal, card id, this plan's path. Tier A, plan is settled: implement, do not redesign.
- Hard rules: verify every symbol in the fork at the registry SHA; local MSVC build green on the final SHA; CI green on that SHA; no merge, tag or force-push; file boundary = 6.1; disk log `_agentlogs/apmf/opus-code-aimsolve.md` with a HANDOFF at the end; commit + push WIP per slice.
- S1 first, commit. Then S2: csv + spec, regenerate, confirm the three rows appear and the AE/SE blocks are unchanged, then the 1.7.104 branch. If a raw row does not verify: 1.7.104 refuses by name, report.
- Report: diffstat, the header diff, the generator's summary line, the 1-5 spots it is least sure of.

### 6.5 Review focus (Opus, tier 3)

1. `:625` asks exactly `base + rva + bytesOffset` of the AE and SE rows. Recompute both from the header, not from the plan.
2. No path installs with a failed or absent row. Walk `ok` and `why` for all three runtimes, including a 1.7.104 build whose raw rows are absent.
3. Header is generator output: rerun the generator on the branch's spec and diff. AE and SE blocks identical to main.
4. The three 1.7.104 RVAs against the 1.7.104 executable (table 1.1), and that the csv evidence text is true.
5. 1.7.104 gravity: verified reader + opcode + tail + displacement == the constant. Is that equal in strength to the AE/SE global row? Hole hunt.
6. Re-run the section 3 audit mechanically on the branch (every `SeatVerified` whose label is an offset row: is the address the offset address), including the SE offsets against the SE header rows.
7. Unrequested scope: `git diff --stat` and `--name-status` against the brief, read for what is not expected.
