# APMF STATUS — living handoff (start here)

Updated 2026-12-08 (bound bow branch `fix/boundbow-skill-gate` first; 2026-11-24: ch.8b fire once branch `feat/cast-fire-once` first; 2026-11-23: ch.8b hostile rows / skill gate branch `feat/seat-unseated-casters` first; 2026-11-17: ch.33 owed refresh branch `fix/ch33-refresh-retry` first, then the v0.20.5 hotfix branch `fix/stopcombat-main`, the stability H1 fix branch below it; proxy save integrity fix branch after it). Current version **v0.20.2** (release prep 2026-11-14, ABI v45 unchanged, a small real release: the ch.3 sneak release confirm, see CHANGELOG) / previously **v0.20.1** (cut 2026-11-13, ABI v45 unchanged, a REAL release, the first since v0.17.0, cumulative over v0.18.0 to v0.20.0 plus the seat 0 hostile-effect fix, see CHANGELOG) / previously **v0.20.0** (cut 2026-11-12, ABI v45) and **v0.19.0** (cut 2026-11-10, ABI v36) and **v0.18.0** (cut 2026-11-09, ABI v35, PRERELEASE) and **v0.17.0** (cut 2026-11-08, ABI v33) and **v0.16.0** (cut 2026-11-02, ABI v32) and **v0.15.2** (cut 2026-10-28, ABI v31) and **v0.15.1** (cut 2026-10-26, ABI v30) and **v0.15.0** (cut 2026-10-25, ABI v30) and **v0.14.0** (cut 2026-10-21, ABI v28) and **v0.13.1** (cut 2026-10-13, ABI v24) and **v0.13.0** (release cut 2026-10-12; see RELEASED v0.13.0 below; prior v0.12.0 PUBLISHED release, ABI v21). The current state of the build: what's
shipped, what's probe-gated, what's next. Keep this current in the SAME change as any
build/finding/workflow change.

## RELEASE 2026-12-20 -- Harbinger v0.20.6 SHIPPED: Skyrim 1.6.1179.0 (GOG), NOT run on a GOG install

The release was cut from `release/0.20.6` = 0.20.5 plus this and nothing else (Opus review MFO `_agentlogs/mfo/review-gog-1179.md`, nothing above
SEV-4). Main has the port through `int/gog-main`, on CommonLib registry port 3.7.0#25 (fork main `90bc1c4d`). Main's own version number stays 0.21.0
(the unreleased work since 0.20.5, ABI 50). 0.20.6 is ABI 45, the same as 0.20.5. Every seat that opens on 1.6.1170 opens on exactly 1.6.1179.0, with its own 322-row self-check table. No ABI, seat or INI
change. Proven by comparing the two executables (`tools/verified_addresses/prove_1179.py`, `Docs/VERIFIED-ADDRESSES.md`
"1.6.1179 (GOG) proof"). The tables for 1.6.1170, 1.5.97 and 1.7.104 are byte-identical. Field observable on GOG:
`[runtime] 1.6.1179.0: SUPPORTED` and `[selfcheck] ... 322/322 verified`.

## HEAD OF WORK 2026-12-23 -- THE CONJURED WEAPON KEEPS THE HAND, branch `feat/outfit-hold`, NOT field run
No ABI change, no co-save change, one new #17a call-site seat (12 sites of one routine). Field 12-23: the bow left the hand about 100 ms after
the conjure. The engine's outfit routine clears both hands before it equips anything, and the conjured bow's own script causes the call. The
call now waits until the weapon is gone and is then made once. MAP.md "OutfitSeat".
**Look for:** `[outfit seat] installed: sites 12/12`; per conjure `[outfit seat] HELD 0x.. caller=InitWornForm (24725+0x156) product 'Bound Bow' h=..`;
once afterwards `[outfit seat] REPLAYED 0x.. after <ms> (product left the hand) .. at his own update`; every minute `held N, replayed N, dropped 0, pending 0`.
`SUPERSEDED` = the engine asked again and that newer change ran; held = replayed + merged + answered by a newer one + dropped + forgotten + pending.
**Review fixes (same branch):** the change is made in the actor's own update, no longer beside other engine work; an idle cast claim holds nothing; a full
inventory reset and the console level change are never held; an owed change is not saved: after a load he wears what he wore until the game dresses him again.
**Wrong if** `LEFT his hand <n> ms after it was conjured` still comes within a second and no HELD line stands before it (another road), or `pending`
stays above 0 while no conjured weapon is out, or a follower stands undressed after the weapon ended.

## HEAD OF WORK 2026-12-23 -- ORDERS THAT NEVER START, AND THE CONJURED BOW, branch `fix/orders-never-start`, NOT field run
Agentlog `_agentlogs/apmf/fix-orders-never-start.md`. ABI v51 (`APMF_MoveOrderInfo::notCarriedWhy`), no co-save change, no new seat.
**A. Orders that never start.** Field 12-22: the walk to an old order's point failed after that order was over, the engine switched his combat
area off, and no later order could be carried. The old walk is now watched to its end, an area found off is switched on and reported, and an
order that cannot start ends after about 1 s instead of hanging. MAP.md "THE OLD WALK'S TAIL".
**Look for:** `[ch.24] 0x.. LEAF TAIL: .. FAILED (path status 5) .. switched on again` (the cause, caught); `AREA FOUND OFF at the start of claim`
(another road to the same state); `[move] 0x.. .. -> NOT CARRIED ..: <why>`; `the order CANNOT START`; the heartbeats `tails:` and `found-off:`.
**Wrong if** `AREA FOUND OFF` comes often while `LEAF TAIL` stays 0 (the cause is another one), or an order hangs in NOT CARRIED for seconds.
**B. The conjured bow.** Field 12-22: the engine's outfit apply put a sword over a bow conjured 88 ms before. The hand is now closed while the
conjured weapon is in it. **Look for:** `[product hold] 0x.. : hand Right+Left holds .. <who> wants .. in it. REFUSED`; `[product hold 0x0F] .. -> NO`;
`LEFT his hand <n> ms after it was conjured .. Taken out by:`; no more `[equip sink] LOOP` for the bow.
**C. The follower who stands beside a fight.** `[Probe] bMoveProbe=1`: `[moveprobe P7]` every 5 s of a stand. OUT OF REACH = the order needs room
to step out. IN REACH and no attack = the engine holds him back (not through the group offensive value: it is read only against the player).

## HEAD OF WORK 2026-12-23 -- THE SHOT PROBE, `[Probe] bRangedShot=1`, branch `feat/outfit-hold`, NOT field run
Passive, default 0, for the next field run. No seat of its own. MAP.md "RangedProbe". Bow users stop shooting past about 1,250 units.
**Look for:** `[ranged-probe] 0x.. NO SHOT: the leaf REFUSED TO START .. aim on the foe: NO (the computed impact is <n> from the point aimed at, allowed <m>)`
= the arrow would fall short or wide; `aim on the foe: YES` with a refusal = he may not attack at that moment. No NO SHOT line at a far distance and no
arrow = the leaf is not chosen there, then compare the distance with `+1A0` / `+1A4` on the lines before. The `[hold]` line says who carried him away.
**When he drew and did not shoot**, the same line holds the four things a release needs, the first that says no is the reason: `combat state +07=0`; `aim on
the foe: NO`; `yaw <n> degrees off` above 15; `path to the foe: BLOCKED for <s>` (the arrow's path, tested along its flight). `RAN OUT OF TIME` = 10 s with a drawn bow, also a run
`OVER 10 s`. `ALL FOUR SAY YES` = the release action itself was refused (another DLL or our swing-chain seat), or the run ended too early. Believe a
value only when it repeats: they are read at the end of the run.

## HEAD OF WORK 2026-12-22 -- THE SWING CHAIN AND THE SNEAK THAT HIDES, branch `feat/chain-sneak`, NOT field run
Agentlog `_agentlogs/apmf/chain-sneak.md`. No ABI change, no co-save change.
**A. The swing chain.** Field 12-22: under a strict order he finished up to 11 more swings and drifted up to 400 units, with every attack leaf
refused. Cause (disassembly of SCAR.dll and the executables): the combo framework starts the next swing from a clip event through the engine's
PlayIdle. New seat `TESActionData::Process` (`core/MoveSuppress.cpp`): the swing he is in ends, the next one is refused at its start.
**Look for:** `[move] swing-chain seat on TESActionData::Process` at start; `[move] 0x.. NEXT SWING REFUSED at its start (event '..', ..: a chain, he
is in a swing)`; heartbeat `swings refused at their start <n> (chain seat on, asked <n>)`; the first step within about one swing of the order.
**Wrong if** he still chains and `asked` grows while `refused at their start` stays 0 (the start does not read as a melee attack: the event is in
the line of `[moveprobe P4]`), or `asked` stays 0 (another road).
**B. The sneak (plan S3).** ch.3 now sets what the engine's own sneak decision reads, so he is hidden and not only crouched.
`[Stance] bSneakSourceWrite=1`. **Look for:** `[ch.3] sneak SOURCE WRITE on`; `[ch.3] 0x.. sneaking by the engine after <n> updates (combat=1
byte34=1 force=1)`; `released (source write): .. stood up 0 times`; `stood up by the engine after the release`; at a save `[ch.3] save: both sneak
inputs cleared` then `set again`. **Wrong if** `NOT sneaking after 120 updates` in combat with byte34=1, a high stood-up count (then plan S3b),
or a follower still sneaking after the release with force=0 byte34=0.
**C. The failed path back.** `[move] 0x.. PATH BACK FAILED` now says what the movement controller answered and both ends, and a second line what the
navmesh is there. The two field failures came right after a swing had moved him and the same path was found a second later; WHY the search
failed is still open, that is what the lines are for. Fixed: in the back-off after a failure he was allowed to attack OUTSIDE his leash (196 to
364 units). He now stays on the way back; the 2.5 s stall bound still lets a man who cannot get back fight.
**D.** APMF-B346, B347, B348 closed. **Seen, not done:** ch.7 Offense, ch.8b's charge guard and ch.25's hold refuse attack LEAVES only, so a
running combo passes them. The likely reason a built bound-weapon caster never got to charge (12-22 diagnosis 2b): own card.

## HEAD OF WORK 2026-12-22 -- THE BOW THAT STOPS (S1) AND THE REFUSED STAFF (S2), branch `fix/bow-ammo-and-denied-staff`, NOT field run
Plan `Docs/research/2026-12/deny-sneak-bow-plan.md`, slice S1. Agentlog `_agentlogs/apmf/bow-ammo-denied-staff.md` (the disassembly on
1.6.1170, 1.5.97, 1.7.104 and 1.6.1179, and the self-test spec for MFO). Field 12-22: an archer shot once and then stood with a drawn
bow, twice, for 48 and 57 s. The ch.17 pass equipped the declared arrows with count 1. `equipsink::EquipCountFor` now gives the carried stack at
every Harbinger equip call. **Look for in a field log:** the arrow's `[apmf][equip-auth] ... -> equip 0x... count=N` with N > 1, and more
than one shot after it. **Wrong if** N > 1 and he still fires once: then the plan's passive probe (1.4, not built) is the next step. An
arrow stack an old save already wears as ONE still fires once (the pass skips a worn item) until the next declaration puts the rest on.
**S2.** Field 12-22: a staff on the item deny list was chosen by the combat AI and refused at the sink 399 times, every 2.04 s, while the
follower stood still. The 15 staff item classes sit on EquipGate's seat, which never asked ch.17. It asks now, first
(`handblock::SelectionDenied`, `[HandBlock] bStaffAsksEquipDeny=1`). **Look for:** `[handblock] the staff deny at selection is ON` at
start, `[equipauth 0x0F] ... CheckShouldEquip Staff ... -> NO (... on the item deny list)`, no `path=CombatNode ... verdict=deny` for that
staff beyond one per change of the list, and no `[equip sink] LOOP`. **Wrong if** the sink still denies it with the seat answering NO (a
sixth call site), or he still idles with no deny at all (then the staff was not why). Which item classes ask: `Docs/HOOK-SITE-COVERAGE.md`
1b, checked by `tools/item_road_census.py`. Scrolls and ammo are open: APMF-B344, APMF-B345.

## HEAD OF WORK 2026-12-21 -- MOVEMENT PROBES P4 / P5 / P6 (passive, `[Probe] bMoveProbe`), branch `feat/move-probes-1221`, merged to main 2026-12-22, NOT field run
Agentlog `_agentlogs/apmf/move-probes-1221.md`. No seat, no ABI, no INI key. Questions for the next field run (Deck INI has the switch on):
why is a path to the ordered point refused (`[moveprobe P5] ... TRAVEL REFUSED`: the controller's answer before the update), is a refused path
also a long detour (`path length .. against .. straight`), how long until the first real step (`[moveprobe P6]`), how far an attack moves him
(`[moveprobe P4]`). Start with the `[moveprobe P4-P6] ... SUMMARY` line of each claim.

## HEAD OF WORK 2026-12-15 -- BOUND BOW BATCH: CLAIM PRODUCT ADMISSION, CHARGE GUARD, PROSPECTIVE ATTACK MIX (0.21.0, ABI unchanged), branch `feat/bound-bow`, merged as 0030f0d, NOT field run
Plan MFO `origin/plan/bound-bow:Docs/research/2026-12/bound-bow-plan.md` (62f4b1a9), marth rulings 2026-12-15 Q1 = A (MFO side), Q2 = A, Q3 = A (W = 20).
Agentlog `_agentlogs/apmf/bound-bow.md`. Opus author; the Opus tier-3 reviews are done (nothing above SEV-4 at merge).
- **H1 the claim's product** (`equipgate::ProductAdmission`, `core/ProductGrant.h`, `ControlMap::LiveCastClaims`): the bound weapon a live ch.8b
  claim conjures is the same client's declared item at the ch.17 sink (BoundItem path only), the ch.17 and ch.15 0x0F answers (live or a held grant),
  and the ch.17 enforce pass skips that hand. Never a `blacked` refusal. Host test `tools/product_grant`.
  Fix round 2 (review of 188ad9ae, 2026-12-20): the grant ends at the sink's entry for every actor (ch.15-only and unclaimed included), a read
  never erases it, it is recorded before and after the worker; held leaves have their own castobs counter (`held=N`, uncapped, never in the leaf ring).
- **H2 the charge guard** (`castseats::ChargeGuardHolds`, `core/ChargeGuardLogic.h`, `core/ActionGate.cpp`): the actor's melee attack leaves fail
  at entry while a hand charges a guarded claim (bound weapon, both hands). `[CastSeats] EnableChargeGuard`. Host test `tools/charge_guard`.
- **H3 `kAtkMix_Prospective`** (`core/AttackMixRule.h`, byte-shared with MFO's sim; no ABI bump per #14b). Host test `tools/attack_mix`.
- Field acceptance needs the paired MFO build (`fix/bound-product-mix`: header mirror, M1 live bound weapon, M2 the flag + W = 20, M3 sim, DEV
  tests `bound_bow.charge_guard` / `mix.window_bound`, retest marker `_retest.1215bb`). Conflict: `feat/summon-count-s2` plans ABI v51 in another
  `APMF_API.h` block, whichever lands second rebases and re-mirrors MFO's copy.

## HEAD OF WORK 2026-12-08 -- H-M1 P-C: SetMoveOrder FOR FREE, STAND, GOTO, KITE (ABI v48, no header change), branch `feat/hm1-pc`, NOT merged, NOT field run
Spec MFO `Docs/research/2026-11/hm1-seat-brief.md` (4.2 step 4, 7.2 "A new order on a live claim", 8.1, 9, 12 P-C). Agentlogs `_agentlogs/apmf/hm1-pc.md`,
review `_agentlogs/apmf/review-hm1-pc.md` (Opus tier 3 of 214285c: no SEV-1/2), closing round `_agentlogs/apmf/hm1-pc-fix.md`.
Fable plan, Opus author, Opus tier-3 review; closing round (F1 fix, Free per marth's ruling, these row specs, backlog APMF-B320..B322) done.
Second closing round (`_agentlogs/apmf/hm1-pc-fix2.md`, review `_agentlogs/apmf/review-hm1-pc-2.md` of 69e5e6d, nothing above SEV-3): F3 Free
refuses the engine's Flee / Hide (marth's ruling below), F1 the ch.21 hold watchdog reads the mode, F2 REFERENCE + the M-1 note, F4 / F5 row
wording, F6 backlog APMF-B323.
Merged to main as 3dcf626 (review-hm1-pc-3: MERGE, nothing above SEV-3). Follow-up branch `fix/free-flee-hole` (`_agentlogs/apmf/free-flee-hole.md`,
NOT merged): review-hm1-pc-3 F1 (the uncarried Flee / Hide hole, every mode) closed in `movelogic::Uncarried`, F2 docs, F3 backlog APMF-B324.
No new seat, no address, no ABI change (the v48 header from P-A is final; APMF_API.h md5 4e33117d0817357ab1993a026cb73cd7 = MFO's mirror).
`SetMoveOrder` (game thread) now serves `kMove_Free`, `kMove_Stand`, `kMove_GoTo`, `kMove_Kite` IN PLACE on a strict ch.24 claim: no re-file, no
arbitration pass. Disengage and Path still answer `kMoveOrder_ModeNotServed`; every refusal is a `[move] SetMoveOrder REFUSED (result N)` warn
(one per result per 2 s). The order is stored on the ch.24 entry (`combatapproach::StoreOrder`, new order sequence) and Poll publishes it (goal =
the order's point, ch.23-clamped; the area radius = leashR; the claim's R stays the ch.23 leash test's radius). On the actor's combat thread the
new order starts by `movelogic::Renew`: only radii / flags / mode changed and he stood -> he KEEPS STANDING (Stand: inside the new leash; GoTo /
Kite: only inside arriveR, which is his arrival; farther he travels in and arrives at arriveR, review F1); the point moved while our travel ran
-> ONE stand pick interrupts the path to the old point (the return leaf read the old centre at enter), then travel; else by distance. A pick
whose current standard area does not carry the target yet carries it at once (`combatapproach::CarryNow`: S1's own steps without the engine
update, its 1b verdict, the existing record's vanilla kept; shared `g_entryMx` then unique `g_areaMx`). Kite = GoTo with the engine's own aim
kept (a bow shoots: MoveSuppress refuses only melee entries). `IsCarriedArea` of the brief already shipped in P-B as `RepairActive`'s test.
**FREE (marth 2026-12-08, verbatim: "Free at the new spot").** `{mode Free, leashR 0, arriveR 0}`: he fights free (the engine's own movement
picks; Harbinger answers the engine's own value at Essential Down and Return To Combat Area, never a Stand or Travel of its own) but stays leashed
around the LAST ORDER'S POINT with the claim's own R (his combat area carries that centre and R). A Free with no earlier order uses the claim's
own point. Free's `pos` is not read; a non-zero leashR or arriveR on Free is refused (8, BadRadii): R is the claim's. **Phase under Free**
(GetMoveOrderState, `mode` = 0): Pending (1) until the engine's first movement pick; Yielded (6) / NotCarried (7) exactly as under the strict
modes; carried: **Standing (3) = inside the claim's R** (fighting free there, NOT a stand-still) and **Returning (4) = outside it** (the
engine's own Return To Combat Area walks him back; `displacedCount` counts each Standing -> Returning). Never Travelling, Blocked or
Unreachable; `arrivedCount` stays 0 (Free has no arrival). An order after Free: moved point -> ONE stand pick interrupts any path to the old
centre, then travel; same point -> by distance (never "keeps standing": nothing of Harbinger's stood him).
**FLEE / HIDE UNDER FREE (marth 2026-12-08, asked whether a follower under Free may flee or hide when the engine wants, verbatim: "Not the
engines, yes to sentient AI or Gambits").** The Movement Selector's Flee (child 2) and Hide (child 3) answer the same NO under Free as under the
strict modes: a carried Free pick is `Pick::kDenyOnly` (`movelogic::FreeStep`), an uncarried one `Uncarried` exactly as the strict modes. EXACTLY
WHAT IS REFUSED WHEN (fix/free-flee-hole, review-hm1-pc-3 F1 / F2; the wording before it overstated the deny: an uncarried pick refused only while
a flee was latched, so the engine's Hide passed on every uncarried pick and the first Flee passed once, in EVERY mode): the engine's Flee and Hide
are refused on EVERY movement pick of an order in force, every mode (Stand, GoTo, Kite, Free), carried or not, from the first pick (a new order,
a re-point, CarryNow refused or missed, an area the engine switched off, a flee that began before the order, a passed Flight / Exit Water: Exit
Water is child 5, asked after Flee and Hide, so their engine yes would otherwise have won). They pass ONLY while the order is not in force: a
higher-priority area is current (a package's HoldPosition, "they force, they win"; checked on a passed Flight / Exit Water pick too, review
free-flee-hole F2, `movelogic::PickCarry`) or Harbinger 1b stood the claim down (`Snapshot::rank` = `Rank::kStood`: the claim does not outrank the
area's source in `APMF_Sources.ini`); then every seat is the engine's. A NEW order (ch.24 Engage or OnOwnerChanged, which zero S1's verdict) is
`Rank::kUnjudged` until S1's first update judges it (up to ~1 s) and kUnjudged REFUSES (marth 2026-12-08 ruling: refuse in that window unless and
until the claim actually loses on priority); a SetMoveOrder re-point keeps the last verdict. Still not covered: the up to 100 ms between combat
start and ch.24 Poll's first publication of the order (no slot, the pick is the engine's), and a busy seqlock read (one pick, `kOrig`). The seat mapping is `movelogic::FleeHideAnswer`. SUMMARY's `Flee denied N, Hide denied N` count them under Free too. A client's own flee or hide never
goes through these seats. **MFO's own flee / retreat / hide / disengage roads (verified read-only on MFO origin/main 108b8068): NONE uses the
selector's Flee or Hide link, so none is blocked by this:**
  | MFO road | how it reaches the engine | under a strict order or Free |
  |---|---|---|
  | IAUS `Family::Retreat` / gambit `act.flee` (`scheduler/IausSource.cpp:453`, `cast/Fire.cpp:510-523`) | `Packages::RetreatFill` (`Packages.cpp:2495`): ch.9 package offer (travel to the player), ch.22 re-entry deny, one posted StopCombat (`Packages.cpp:1334-1353`): he LEAVES combat, the selector is not asked | survives |
  | auto-retreat (bAutoRetreat, default OFF; `scheduler/CombatScan.cpp:1131`, `:1250`) | the same `RetreatFill` | survives |
  | IAUS `Family::Disengage` (G3 hide run, non-sneak flee) and the BackOff / Step runs (`scheduler/IausSource.cpp:447`, `cast/Fire.cpp:739` -> `Concealment.cpp:575`) | `APMFBridge::RequestDisengage` (`apmf/Disengage.cpp:92-111`): a NON-strict ch.24 `Point | Hold` claim (the engine's Return To Combat Area, child 4, walks him) + an optional ch.7 deny | survives the Flee / Hide deny (a non-strict claim has no order slot). Separate, pre-existing: ONE ch.24 claim per follower, the earlier keeps the channel (`apmf/Disengage.cpp:20-23`), so once MFO files strict claims (M-1) a disengage under one cannot own: M-1 must route the run through `SetMoveOrder` (GoTo to the run's point, then back) or release the strict claim first. Not built here. |
  | G2 Layer 1 hold row (`Family::Sneak`; `scheduler/IausSource.cpp:514` -> `apmf/HideClaims.cpp:139`) | ch.1 MovementBlock + ch.7 Offense / Cast deny (+ the sneak stance claim) | survives (no Hide link) |
  | the engine's own confidence / morale flee of a follower | no MFO road (`EngageOnSight.cpp:261` only READS Confidence) | refused: intended (the ruling) |
  | `Evaluator.cpp:143` FoeIsFleeing | reads a FOE's isFleeing | unaffected |
Host test `tools/move_order` 284 checks (O2 + ASan/UBSan; planted mutants of F1, Free's point carry, Free's renewal and Free's displaced count
all caught; fix2: FreeStep answering kOrig (9 failures) and FleeHideAnswer passing kDenyOnly (8 failures) caught). fix/free-flee-hole: 4869
checks (a routing matrix: Stand / GoTo / Kite / Free x carried / not carried / passed Flight / passed Exit Water / CarryNow missed / area off /
higher area x ranks x 5 distances x the first six picks of a fresh order, Flee and Hide); mutants: the old latch-only gate (611 failures),
outranked ignored (122), ranks ignored (602), Free carried kOrig (39), kDenyOnly passing (647), a strict first pick kOrig (53), an engine no
turned yes (726), all caught.
**ch.21 hold watchdog under Free (review F1 of 69e5e6d):** `channels/CombatEntry.cpp` suspends the no-progress and arrived-idle ends only for a
strict order (`mode != kMove_Free`); under Free they run as for a plain ch.24 area.
Field lines: `[move] 0x.. order #N PUBLISHED: GoTo at x,y,z, leash L, arrive A (claim h=.., slot ..), replacing order #M in place`, `[move] 0x..
order #N took over from order #M in place: ...` (Free: `FREE: the engine's own movement fights inside the claim's R around the last order's
point ...`), `[move] 0x.. ARRIVED: d from the point, T ms since the order went live`, `[move] 0x.. FREE <phase> -> <phase> (dist d, leash R: inside
the leash, fighting free | outside it, the engine's own return ...)`, `[move] 0x.. RE-POINT IN FLIGHT`, `[move] seat OBSERVED: CarryNow ...` /
`... a re-point in flight answered Stand for ONE pick ...`, `[move] heartbeat P-C`, SUMMARY `(replaced by SetMoveOrder)` with `re-point interrupts`.
MFO ROW SPECS (MFO `selftest/TestsStrict.cpp`; NOT written here; any follower, anywhere, the test lends, spawns and deletes what it needs;
`[Probe] bMoveProbe=1`). **M-1 WORK, TO BUILD ON THE MFO SIDE (none of these exists in MFO native on main; do not hunt for them):** DevHold (the
row's own strict ch.24 filing: `Point | Hold | Strict`), `Who::AsHeld` and `Who::Bow` (follower pickers), the foe kind `kMelee`, and the
`stand_bow` counter (his bow releases); also the M-1 SetMoveOrder / GetMoveOrderState calls; and MFO's `StrictOrderMoving`
(`native/apmf/CombatMove.cpp:193-198`) must read the mode too (`GetMoveOrderState(fid, &info)`, `info.mode != kMove_Free (0)`): under Free,
Returning means outside the leash with the engine's own return walking him, and attacks are NOT refused then (review F2 of 69e5e6d). **Caps and older builds (review F5):** SKIP when
`moveCaps & kMoveCaps_Strict` is 0 or the first SetMoveOrder answers NotInstalled (1). A P-A / P-B Harbinger sets the same caps bit (the
header's contract: "moveCaps, then SetMoveOrder's answer") and serves only the implicit Stand: when the FIRST SetMoveOrder of a row (a GoTo or
Kite) answers ModeNotServed (6), the row SKIPS ("this Harbinger serves the implicit Stand only"), it does not FAIL. FAIL on any other refusal of
a valid order, and on a 6 for a GoTo / Kite / Free after an earlier SetMoveOrder of the same row was accepted.
- `strict.goto` (Who::AsHeld, foe kMelee at 700). Setup: spawn the foe, wait for combat, file DevHold (`Point | Hold | Strict`, pos = his own
  position, fval 64), wait for phase Standing (3). Points = 5 of his own trail positions he stood on in the last 60 s, each 300 to 900 units
  from where he is when the leg starts (none: SKIP "no trail"). Each leg: `SetMoveOrder(h, {size 64, mode GoTo, pos P, leashR 0, arriveR 0})`
  must return 0 (6 on leg 1: SKIP, see above); then sample `GetMoveOrderState` each tick until `gen` changes and `arrivedCount == 1` on that
  gen. Judged speed = backpedal (field 60 to 193 u/s: use 120) while a foe is his combat target within 600, else run speed (his
  `GetRunSpeed()`). PASS per leg: arrived within 1.3 x (straight distance x 1.15 path allowance) / judged speed + 0.75 s, stop error (`dist`
  at the arrival tick, or `stopError` when non-zero) <= 34 (arriveR 24 + 10). Leg 4 is a RE-POINT IN FLIGHT: 0.6 s after its order, while
  phase is Travelling (2) and dist > 200, send leg 4b to another trail point; PASS = the log has `RE-POINT IN FLIGHT` for him and `took over ...
  the point MOVED`, he arrives at 4b (stop error as above), and `arrivedCount` of 4b's gen is 1 with no arrival at 4's point. Leg 5 is RADII
  ONLY: when Standing at leg 4b, send `{mode Stand, same pos bit for bit, leashR 96, arriveR 32}`; PASS = phase stays Standing (3) on every tick
  for 2 s (no Travelling) and the log says `keeps standing`. Leg 6 is FREE at 4b's point: send `{mode Free, pos all zero, leashR 0, arriveR 0}`;
  must return 0 (Ok). PASS = the state's `mode` is 0 on a new `gen`, `arrivedCount` 0, the log says `took over ... FREE`, and for 5 s every
  tick's phase is Standing (3), Returning (4), Yielded (6) or NotCarried (7) (never Travelling 2 / Blocked 5) while his distance to 4b's point
  (NOT to the zero pos, NOT to the claim's first point) stays under the claim's R 64 + 150 at every tick; he is seen inside R (phase 3) at
  least once. Then refusals, one call each, no order change expected (gen unchanged): mode 4 (Disengage) -> 6, mode 5 with waypointCount 2 ->
  6, mode 0 (Free) with leashR 100 -> 8, then mode GoTo with pos = 4b's point: flags kMove_NoDodge -> 7, arriveR 4 -> 8, and pos[0] NaN
  (the other two as 4b's) -> 9 (review F5: under Free pos is not read, so these three must name GoTo); each also logs `SetMoveOrder REFUSED
  (result N)`. Row PASS = 5 of 5 legs + 4b + leg 5 + leg 6 + the six refusals; the claim never ends EngineDropped (10). Release at the end.
- `strict.kite` (Who::Bow, foe kMelee at 700). Setup as strict.goto, then wait until the foe is within 300 of him. 3 legs: the point = his
  trail position (or, if none, his position + 450 units along the foe-to-him direction, any reachable z) that lies 400 to 600 units AWAY from
  the foe; `SetMoveOrder {mode Kite, pos, 0, 0}` must return 0 (6 on leg 1: SKIP). While phase is Travelling (2): facing = |heading - bearing
  to the foe| <= 45 deg, sampled each tick; shots = his bow releases (the stand_bow counter, M-1). PASS per leg: arrivedCount 1 on its gen
  within 20 s, facing share >= 90 percent of Travelling ticks, at least 1 shot per whole 4 s of Travelling time, per leg and over the three legs' summed time (2026-12-22: a normal leg is only 2 to 3 s of travel). Row PASS = 3 of 3. MEASURES for the
  sim's residue table, logged by the row: mean speed while Travelling (`kiteSpeed`), mean speed of ticks whose move direction is 45 to 135 deg
  off heading (`strafeSpeed`), and the mean stop in speed over 1 s around each shot (`shotStop`); Harbinger's `[ch.24] GAIT PROBE` lines are
  the cross-check.
- `strict.save` (Who::AsHeld, foe kMelee at 700), SPLIT in two halves (review F2). The MFO runner does NOT resume a row across a load (a load
  drops every run; an interrupted test's fixtures are removed as orphans), so the row is judged as a SAVE half in-session plus a PENDING
  after-load result that MFST carries in that save. No new runner mechanism; the save and the load are M-1 work: `BGSSaveLoadManager::Save` /
  `Load` (mit-3.7 fork `BGSSaveLoadManager.h`), called on the MAIN thread through `MainThread::Post`, with nothing of the row posted and pending
  (MFO INVARIANTS #83). There is no console save road in MFO's self-test today.
  SAVE HALF (in-session): setup as strict.goto, then one GoTo leg to a trail point; when Standing, the row writes its pending record (row id,
  the save name `MFO_ST_strict_save`, his FormID, the order's `gen`, the world time) into its MFST results so the save carries it, then asks for
  the save. PASS (all, within 2 s of the save): the log has `[ch.24] save: put the engine's own geometry back into N combat area(s) carrying a
  bound` with N >= 1 for this save; the order stays live (same `gen`, `ownerHandle` unchanged); every tick's phase is Standing (3), except
  NotCarried (7) for at most 1 s in a row (the bound is re-carried at once; review F4); the claim does not end (no EngineDropped 10). On a save-half FAIL the row
  records FAIL in-session, deletes BOTH files of the save (`MFO_ST_strict_save.ess` AND `MFO_ST_strict_save.skse` in the save folder) and
  does not load. On PASS it logs `strict.save SAVE half PASS (N areas restored)` and loads that save itself.
  AFTER-LOAD HALF (judged on the first runner tick after a load whose MFST holds the pending record; a load of any other save never sees it,
  since the record lives only in that save's MFST): `GetMoveOrderState(him)` answers phase None (0) and `GetCombatApproachState` has no live
  claim; no `[move]` line for him until the re-file; then the row re-files DevHold at his position and sends one GoTo: PASS = PUBLISHED with a
  new order number and ARRIVED within the strict.goto time rule. FAIL = any strict phase or ch.24 claim surviving the load, or the re-file
  refused. The pending record is then replaced by the row's result, and the row deletes both save files (.ess AND .skse).
  NOT EXPECTED: `[move] kPreLoadGame -- dropped 1 strict order(s).` A correct build never prints it at a load: kPreLoadGame runs
  `Arbiter::ReleaseAll` first, whose ch.24 Release clears the order, so `moveorder::ResetAll` finds none. What the load does print, before the
  save's content arrives: `[ch.24] 0x.. combat-approach released (by the client, an outranking claim or an unload); ...` and `[move] 0x.. order
  #N SUMMARY (released)` (or `CLEARED (released)`). Do not judge on these (they belong to the session being left).
  "ENGINE AREA AS SAVED" (the brief's pass clause) CANNOT be judged from MFO: the area is Harbinger's internal state, the engine rebuilds combat
  (and his combat area) after a load, and no API reads the area's geometry. The row's proxy is the save line's N >= 1 (Harbinger put the
  engine's own geometry back before the save was written) plus the after-load half (nothing of the order survives).

## HEAD OF WORK 2026-12-08 -- BOUND BOW: ITEMLESS REBUILD ASK + CLAIM PRODUCT, branch `fix/boundbow-skill-gate`, NOT merged, NOT field run
- ClickUp 1dfcuabcr7c. Plan `Docs/research/2026-12/boundbow-plan.md` (Fable), coded by Opus. Tier A, no ABI change (APMF_API.h md5 4e33117d0817357ab1993a026cb73cd7), no new address or seat.
- H1: the weapon 0x0F thunk (`core/HandBlock.cpp`, evaluate sites) calls `equipgate::AskRebuildForItemlessClaim`: a driving claim's form with no combat item gets `CombatInventory::dirty`, at most every 2000 ms per (actor, form, claim). `[CastSeats] EnableItemlessRebuild` (1). The skill gate's silent refusals and the census NOT BUILT close line now say why.
- H2: `HeldFor` lets in the claim's product (`equipgate::IsClaimProduct`: the exact Bound Weapon associated form of the claim's spell).
- Field proof: MFO self-test `bound_bow.fires` on a melee follower, `[Probe] bRowVerdict=1`, expected order in the plan section 4. MFO side (M1, the verdict text) is a separate round.

## HEAD OF WORK 2026-12-08 -- H-M1 P-B: A STAND THAT SURVIVES A FAILED PATH (ABI v48, no header change), branch `feat/hm1-pb`, NOT merged, NOT field run
Spec MFO `Docs/research/2026-11/hm1-seat-brief.md` (4.3, 6, 7.2, 12 P-B). Agentlog `_agentlogs/apmf/hm1-pb.md`. Fable plan, Opus author; tier A review owed.
The SEVENTH seat M3 (`core/MoveOrder.cpp` `ReturnUpdateThunk`, Return To Combat Area leaf update 0x04, chaining, in the same all-or-nothing
install; P2 of `[Probe] bMoveProbe` chains over it). Status 5 on a strict actor's carried area: the active byte the leaf cleared is put back
(`combatapproach::RepairActive`, shared `g_areaMx`) and the order records a BLOCK (`movelogic::Block`): 1 s back-off (phase Blocked, Stand),
excused while his body is busy (melee attack state, knock, stagger, scripted move; a drawn bow / spell is not busy) and never counted, three
counted inside 10 s with under 32 units of progress = Unreachable, ch.24 ends the claim `kApproachState_Unreachable` (warn). Status 0 / 4 is
now the short stop's "path ended" signal; a short stop outside the leash is a ShortPath block. `GetMoveOrderState` fills `blockedCount`,
`lastBlockWhy`, `displacedBlocks`. No new address (the leaf vtable row is P2's), no ABI change, MFO's header mirror unchanged.
Host test `tools/move_order` 192 checks (O2 + ASan/UBSan; 7 planted mutants caught; +10 for review F1: a stale end after an uncarried stretch).
Field check (MFO dev gambit row `strict.blocked`, `[Probe] bMoveProbe=1`): `[move] 7 seats installed ... P-A + P-B`, `[move] M3 on the Return To
Combat Area leaf update`, `[move] ... BLOCKED (#1 counted ...)` within 3 s of TRAVELLING, the claim ENDED `UNREACHABLE (strict order)` with a
SUMMARY `blocks 3 counted`, and NO `[ch.24] the engine stopped updating the bound` (EngineDropped) under any strict order. A status-5 block also
shows `[moveprobe P2] ... RETURN PATH STATUS 5 ... area still active` (M3 put it back before P2 looked) and `[move] seat OBSERVED: M3 put back`.
Read too: `[move] heartbeat M3` (areas put back, excused, not ours, moved frames = 0), and around each BLOCKED line the parents' re-entry (U6).
MFO ROW SPEC (MFO `selftest/TestsStrict.cpp`, not written here): `strict.blocked`, Who::AsHeld, foe kMelee at 700, one leg Kind::Blocked R 64,
watch 15 s. Setup as the other rows (spawn the foe, wait for combat, no lane needed); the point = HIS OWN position + (0, 0, 1000) (2026-12-22: 3000 up is outside the ch.23 leash, 1984..3008 in the field, so the claim ended Leashed), filed through
DevHold (`kApproach_Point | kApproach_Hold | kApproach_Strict`, param.fval 64): no navmesh reaches it, so either the path fails (PathBuild /
PathFollow, M3) or ends under it (ShortPath). Sample `GetMoveOrderState` and `GetCombatApproachState` each tick. PASS = first phase Blocked (5)
at most 3.0 s after the first non-Pending phase, the ch.24 state reaches `kApproachState_Unreachable` (14) within 15 s, max `blockedCount`
seen >= 2 (the slot is cleared on the end tick), and the claim never ends `kApproachState_EngineDropped` (10). Harbinger ending the claim is the
expected outcome (DevHold forgets it, no re-file). FAIL = EngineDropped, no Blocked in 3 s, or no Unreachable in 15 s; SKIP = NOT SERVED.
The overall rule: no `strict.*` leg ends EngineDropped.

## HEAD OF WORK 2026-12-07 -- ch.29 AIMSOLVE SEAT FIX, branch `fix/aimsolve-seat`, NOT merged, NOT field run
- ClickUp 1dfcuabg82n, plan `Docs/research/2026-12/aimsolve-seat-plan.md` (Fable), coded by Opus, tier A. No ABI change.
- S1 (1.6.1170 + 1.5.97): `core/ProjectileAim.cpp` Install asked `SeatVerified` about the aim solve's START; the AimSolve ripref row verifies
  the gravity `mulss` at `solve + gravityOff` (AE 0x7F7EE6 / SE 0x75DA95), so ch.29 refused on every runtime since H5 (Deck 1207a-d:
  `seat ProjectileAim.AimSolve REFUSED: ... (RVA 0x7F7C40)`). It now asks `solve + rt->gravityOff`.
- S2 (1.7.104): raw-RVA rows `ProjectileAim.WeaponFire.1_7_104` (0x28C450), `.Site.Launch.1_7_104` (0x28D2C0), `.AimSolve.1_7_104`
  (0x80CC26), all three re-proved by the generator; header + doc regenerated (1.6.1170 / 1.5.97 tables byte-identical). The 1.7.104
  gravity global has no row and is proven by the reader row + opcode / tail / displacement == 0x3254BC0 (the SubstrateBark precedent).
- Field check (Deck, boot + load): no `[selfcheck] seat ProjectileAim.* REFUSED`; `[ch.29] projectile-aim seat installed on 1.6.1170 ...
  (now <non-zero>)`. A gravity of 0.000 there is a finding. MFO side (separate round): `TestsDrive.cpp:571` text, the
  `aim.h5_miss_budget` retest marker (plan 5.1).

## HEAD OF WORK 2026-12-07 -- ANCHOR NAMELESS (Stage 1), branch `fix/anchor-nameless-v2`, NOT merged
- ClickUp 1dfcuabbu95, plan `_agentlogs/apmf/anchor-hidden-plan.md`. Tier B. `APMF_GenerateESL.py` authors no FULL on NPC_ 0x808 (`Data/APMF.esl` regenerated, only that record changes), `CombatSubstrate.cpp` Install WARNs and clears a leftover name and prints it in the INSTALLED line. Stage 2 (activation block, crosshair probe, collision APMF-B96, NND) is a separate tier A card. Field check on the Deck: INSTALLED line says `name at load: empty`, then the section 6 walk of the plan.

## HEAD OF WORK 2026-11-30 -- H-C1 THE CARRIER ROW (ABI v50), branch `feat/hc1-carrier-row` (from 3dec61b), NOT merged, NOT field run

Plan: `_agentlogs/mfo/hc1-plan.md` (Fable), coded by Opus. MFO mirror branch `feat/hc1-abi50-mirror` (the header only).
- `kCastFlag_CarrierRow` (bit 18) + `kCastSeat_CarrierRow` (bit 19), `kABIVersion` 50 (49 reserved, not implemented).
- Seat 0 keys a claim's CARRIER copy on the Script row (9 / 22) without the chain, 0x0F admits its Script item past the
  shared timer and the foe tests and denies a carrier copy no live claim drives (`core/CastClassify.cpp`,
  `core/EquipGate.cpp`). The pool's carrier kind is part of the key and is taught after Publish (`core/CastProxy.cpp`).
- The magicka capacity gate has ONE reader, `castclassify::CapacityRefuses` (new verified row
  `CastClassify.MagicItem.CalculateCost`), on the claimed line, the carrier line and the probe's capacity line.
- Pool copies own a copy of their source's keywords (APMF-B206 closed).
- No new hook. Deck session C1 (plan 11.3) needs MFO's dev driver M-C0 first.

## HEAD OF WORK 2026-11-29 -- CARRIER PROBES (double proxy plan package P), branch `feat/carrier-probes` (from e2fcfe0), NOT merged, NOT field run

Plan: MFO `Docs/research/2026-11/double-proxy-plan.md` sections 2, 7, 8, 12. Research: `Docs/research/carrier-probes-re.md` (and
Linux-Native-Tools `actor-ai-and-packages.md` section 12). Agentlog `_agentlogs/harbinger/carrier-probes.md`. PASSIVE: no ABI, header,
answer or behaviour change. `[Probe] bCarrierProbe` (default 0). `core/CarrierProbe.{h,cpp}`, `core/CarrierProbeLogic.h` (host test
`tools/carrier_probe`). With the probe on, ONE pass-through seat: the Script caster's NotifyStopCast (0x0C), installed only when the slot
still holds the engine's function on that runtime (AE `0x823080`, SE `0x786C30`, 1.7.104 `0x838570`).
- **STOP check, PASS.** ch.25's `Offensive` reads the spell's effects (hostile, not Self), never the caster type, and its 0x06 hold and
  0x0A refusal run on the Script caster too. A hostile carrier copy is guarded.
- **0x823080 is the Script caster's slot 0x0C (NotifyStopCast)**: it writes the actor's one Script timer at the STOP, from the item
  effect's `aiDelayTimer`. The Script item gate's bodies on 1.5.97 and 1.7.104 are the 1.6.1170 order (research note section 3).
**Deck session.** `[Probe] bCarrierProbe=1`, `bCasterTypeCensus=1` (the P2 caster column), `bRowVerdict=1` (optional). An MFO build that
claims the census spells (any follower, any place). Lines:
- `[carrier probe] ON (...) Script timer seat IN (slot 0x0C pass-through)` at load. `REFUSED` names why.
- P1 `[carrier P1] item 0x.. 0x.. 'Blur': the engine built a combat item ... row ...Script... hand R category 0 tactical duration ...`: an
  item exists for the claimed form, its row and list. No P1 item line for a claimed form + the `[ch.8b] ... CLAIMED ... Engine item
  tests:` text = the add-item test that refused it (spell type, slot, skill).
- P1 `[carrier P1] Script 0x0F ... engine NO -- first replicated NO: Script delay timer still running ... timer RUNS (2.30 s left of 5.00 s, AI clock ...)`:
  which of the Script row's own conditions refuses. `applies-to-target test, BY ELIMINATION` = none of the replicated ones.
  `replica wrong` = the replica disagrees with an engine YES (report it). `NOT EXPLAINED` = the timer or the afford could not be
  read (seat refused, a staff whose hand does not resolve), so no elimination. The afford names its resource (Magicka, or a
  staff's Left / RightItemCharge) and the item's casting source.
- P1 `[carrier P1] Script timer: ... controller 0x.. -- ... set the ONE Script delay timer on this controller's blackboard to N s ...
  AI clock ...`: hole H1's size per write, in the engine's AI clock (menus and pause stop it).
- P2 `[carrier P2] start 0x.. hand L: spell ... (type=Spell delivery=Self casting=Concentration slot=EitherHand ...) | caster type Script
  (CheckStartCast at -120 ms) | start tag MLh_PreSelfConOut | tags: ...`: the start tag per (spell, hand, caster type). Two spells of
  one shape on different caster types with the same tag proves plan 2.3.
- P3 `[carrier P3] both-hands item ...` (a BothHands spell is ONE item, the hands its 0x0F was asked on, its casting source: the
  AI's dual chance is 0 unless it is Left) and `[carrier P3] dual road ... the AI entered PrepareDualCast` (the engine's dual /
  both-hands start was asked, both casters and the dual bit). P2 `hand BOTH (a dual / ritual start tag opened it)` = a
  `DualMagic_*Start` / `RitualSpell*Start` window; `[carrier P2] unseen tag` = a Dual / Ritual-named tag no window knows.
**Open.** The timer is Harbinger's record of the engine's write, in the engine's AI clock and per controller (fix round F1), not a
read of the blackboard. Fix round 2026-11-30 (F1-F5 of the Opus review of c63550e): F1 AI clock + controller key, F2 staff afford,
F3 casting source, F4 both-hands start windows, F5 per-probe budgets; F6-F9 in REVIEW-BACKLOG. The applies-to-target sub-test is inferred. P2 and P3 cover WATCHED actors (a live cast claim, at most 16). P4
(UseMagic package cast) is research only, research note section 5.

## HEAD OF WORK 2026-11-25 -- STRICT ORDER FIXES after deck-strict-1125, branch `fix/strict-1125` (from d01c2e3), NOT merged, NOT field run

Spec `_agentlogs/harbinger/diag-strict-1125.md`. Agentlog `_agentlogs/harbinger/strict-fixes.md`. No ABI, header, hook or address change.
1. `[hold]` watchdog: `core/HoldActivity.h` (host test `tools/hold_activity`), suspended while `moveorder::PhaseOf` is not None.
2. `core/MoveSuppress.{h,cpp}` + `MoveSuppressLogic.h` (host test `tools/move_order`): new melee leaf attacks and ch.31 bash / power attack refused
   while a strict order travels or returns. ch.31 answer: `kCombatMoveWhy_OffenseDenied` with `blocker` = the STRICT claim's handle.
   NOT covered: an animation-extended chain (SCAR), its own RE step first (diag B3 iii).
3. `WalkBack` (mean of finished returns), `combatapproach::HurryArea` (one period write per order, the 1.0 s carry gap), ch.25 heartbeat lines.
4. Row equip admission for Ward and Bound Item (`core/RowEquipLogic.h`, host test `tools/row_equip`).
Field check: `[move] ... attack REFUSED: he travels`, `may attack again (...)`, the `attacks while travelling` heartbeat (blocked / timeout counts low),
no `NO PATH PROGRESS` under an order, `[t2a row equip] ... class=...Ward... ADMITTED` then a charge, PENDING to TRAVELLING under 0.8 s.
**Summon interrupt (anim.summon_iaus, NOT touched).** It fails AFTER selection. Evidence a diagnosis needs, from one run with
`[Probe] bRowVerdict=1` and the cast observer on: (a) for each failed try, the `[castobs] INTERRUPT-ATTRIB` line (who called InterruptCast,
with the caller address) and the leaf entered in the 100 ms before it, (b) whether the hand's caster reached state Charging and for how long,
(c) the 0x06 / 0x0A verdicts and the claim handle at that moment, (d) every `Attack` / `Bash` / `Block` leaf act of the actor between 0x06 YES
and the interrupt, and the ch.15 / ch.8 deny lines of the same 100 ms, (e) the attack state and the magicka at the charge start, (f) the same for
the gambit version that fires, side by side, (g) one run with ch.7 Offense denied for the claim's window: if it then fires, the attack act breaks
the charge.
## HEAD OF WORK 2026-11-25 -- ch.25 SELF BLAST, PARTY HOLD, branch `feat/self-blast-party` (from d01c2e3), NOT merged, NOT field run

Closes the Harbinger half of MFO-B872 11. Two opt-in CastGuardFlags bits (4, 5), no ABI bump (49 is reserved for placed H1, and a 50 would
make `abiVersion >= 49` true without it), detect by `CanServe`. `core/SelfBlast.{h,cpp}`, `core/CastGuard.cpp`, host test `tools/self_blast`. No hook,
no address. Agentlog `_agentlogs/harbinger/self-blast-party.md`. Field check: `[ch.25] ... self blast, party` lines (0x06 held, 0x0A refused),
the heartbeat's `self blast party` counts, the interrupt animation after an 0x0A refusal, and the cast claim ending on its TTL with the hand free.

## HEAD OF WORK 2026-11-24b -- H-M1 P-A fix round, branch `feat/hm1-pa2` (from 71ef4c9), NOT merged, NOT field run
Review S3-1 (already fleeing: `Pick::kDenyOnly`, ranked by S1), S3-2 (short stop: accept inside the leash, 1 s wait outside), SEV-4 F4 (stale phase),
F5 (late silence is an error line too), F7 and the phase-change lines throttled, audit row 24. No header, ABI, hook-seat or address change. Host test
`tools/move_order` extended. Agentlog `_agentlogs/harbinger/hm1-pa2.md`.

## HEAD OF WORK 2026-11-24 -- ch.24 STRICT MOVEMENT ORDER H-M1 piece P-A (ABI v48), branch `feat/hm1-pa`, NOT merged, NOT field run

Spec: MFO `Docs/research/2026-11/hm1-seat-brief.md`. Agentlog `_agentlogs/harbinger/hm1-pa.md`. P-A = header, slot table, the two selector
brackets, the four value seats, the implicit Stand order, `GetMoveOrderState`. NOT in P-A: M3 repair / Blocked / Unreachable / short
stop (P-B, so a failed return path still ends as EngineDropped), `SetMoveOrder` (answers ModeNotServed, P-C), Path and
AttackInPlace (P-D, their caps bits are clear).
Where the code differs from the brief, both proven: (1) `moveorder::Install` runs BEFORE `actiongate::Install`, not after ch.24: the
substrate's parameterised-node list already replaces the selector's slot 0x02 there, so the brief's byte guard would always
refuse. (2) The Return link's `+0x28` is a `CombatBehaviorTreeLinkNode` (name "ReturnToCombatArea"), not the leaf, so the
identity test checks that. (3) The synchronous refusal is in `core/ControlMap.cpp`.
Field check (MFO dev hold + the flag): `[move] Movement Selector identified`, `seat OBSERVED: child 0` and `child 4`, PUBLISHED / ARRIVED /
DISPLACED / RETURNED, the 3 s line, the SUMMARY. An ERROR `the selector was never bracketed` after 60 s = stop, do not build P-B.
Host test: `tools/move_order` (54 checks). Keep `[Probe] bMoveProbe=1` in the session.

## HEAD OF WORK 2026-11-24 -- MOVEMENT PROBES P1 / P2 / P3 + the row verdict line, branch `feat/move-probes`, NOT merged, NOT field run

MFO plan `Docs/research/2026-11/tight-movement-plan.md` sections 7(b) step 1 and 9, package H-P. Agentlog
`_agentlogs/harbinger/hp-hf.md`. Passive, default off: a session needs `[Probe] bMoveProbe=1`, `bRowVerdict=1` and
`[CombatApproach] bApproachGaitProbe=1` (its default). Read: P1 SUMMARY (who moved him), `RETURN PATH STATUS 5` (P2: previous
status 1 = never followed or a re-request refused, 2 / 3 = lost, 6 = async build; goal inside / outside the area, `+24` the timeout, request flags, body), P3 on GAIT PROBE lines (aim holder in BACKPEDAL against FORWARD samples),
`[t2a row verdict]` (ward / summon / bound item). Aim controller vtable RVAs (1.6.1170 / 1.5.97 / 1.7.104): TrackTarget
0x18C58E8 / 0x167E1A8 / 0x1943E88, Melee 0x18C5948 / 0x167E228 / 0x1943EE8, Projectile 0x18C59A8 / 0x167E2A8 / 0x1943F48,
Disable 0x18C5A08 / 0x167E328 / 0x1943FA8 (the line prints the class name too).

## HEAD OF WORK 2026-11-24 -- ch.8: WEAPON ENCHANTMENTS PASS THE ALLOW-LIST, branch `fix/ch8-enchant`, NOT merged, NOT field run

MFO plan `Docs/research/2026-11/tight-movement-plan.md` 7(a), package H-F. Field: Cicero, `CheckCast DENIED 'Fire Damage' hand=R
(ch.8 select DENY)`, 0 enchant casts of 113 hits under an allow-list. Agentlog `_agentlogs/harbinger/hp-hf.md`.
`core/CastGate.cpp` `IsWeaponOnHit`, `core/WeaponEnchant.h`, row `CastGate.GetEnchantment` (all three builds), host test
`tools/weapon_enchant`. No ABI change. Field check (MFO `ench.on_hit`): `[t2c ench] ... PASSED` lines, no DENIED line for the
weapon's enchantment, a staff off the list still denied. ch.25's line of fire guard (6 refusals of an
enchantment in the same log) is skipped for the same form: one `onHit` read in `CheckCastThunk` serves both.

## HEAD OF WORK 2026-11-24 -- ch.8b: FIRE ONCE (ABI v47), branch `feat/cast-fire-once`, NOT merged, NOT field run

MFO plan `Docs/research/2026-11/anim-residue-plan.md` package H-A (R1: Mystic Wind, Script + Restore, 47 unanimated lines).
Agentlog `/mnt/gaming/modlists/Projects/_agentlogs/harbinger/fire-once.md`.
1. `kCastFlag_FireOnce` (bit 17), `kCastSeat_FireOnce` (bit 18 of `castSeats`), `kClaimEnd_Fired` (12). No struct, no slot,
   no new hook, address or engine write. `core/FireOnce.h` (the ledger, pure), `core/CastSeats.cpp` "FIRE ONCE".
2. **The fire counter did not exist for ordinary claims.** The census 0x0B counts are per window, log only, INI-gated, and
   0x0B is the release REQUEST (APMF-B93). The substrate's `TESSpellCastEvent` sink records substrate holders only. The
   ledger takes the same event, for the claim's driven form, after a 0x06 YES for that handle.
3. **Read on the three builds:** 0x06's leaf caller requires the asking hand's `MagicCaster::currentSpell` (+0x28) null before the
   call (AE 0x89F470, SE 0x808C0B, 1.7.104 0x8B4910). The event is sent synchronously inside `ActorMagicCaster::SpellCast`
   (SE 0x542470, AE 0x5B1290, 1.7.104 0x5BFDD0). VERIFIED on all three (tier-3 review 2026-11-24).
4. Refused: RequestEx form, `kCastFlag_DenyHandOnly`, not armed. A spent claim stands until Release or its deadline, Repoint
   no longer renews it.
5. Field check: `[ch.8b fire once] ... first CheckStartCast YES`, one `FIRED`, then NO "already fired" lines, no second
   `[ctcensus] ... FIRED` on the handle's window. **MFO (A2) must mirror `APMF_API.h` byte for byte.**
6. Tests: `tools/fire_once/fire_once_test.cpp` (host, g++), and the same `SelfCheck()` at install.

## HEAD OF WORK 2026-11-23 -- ch.8b: THE FOUR HOSTILE CASTER ROWS, THE SKILL GATE, THE ROW EQUIP ADMISSION (ABI v46), branch `feat/seat-unseated-casters`, NOT merged, NOT field run

marth: "I dont see why any spell is left that we cant run". Release rule: every cast animated, no direct fallback.
Agentlog `/mnt/gaming/modlists/Projects/_agentlogs/harbinger/seats-and-point.md`, RE helper `_agentlogs/harbinger/re/x.py`.

**Field (Deck 1.6.1170, Harbinger 0.20.5, MFO `_evidence/deck-run-1123/APMF.log`, the same session as `deck-run-1119-jesper`).**
- Jesper `750012C6`, Turn Lesser Undead `0004D3F8` at a Draugr Deathlord `00085809`, claim 16:51:42.5 to 16:51:54.9:
  `SCORE-STEER ... cat=4 engineScore=9600 best-competitor=120000 STEERED->126000` every pass, seat 0 "HOSTILE, not forced"
  (it keys the TargetEffect row by itself), no equip, no caster, no CheckStartCast. The claimed form's 0x0F answer was the
  engine's and was logged only under the verbose flag.
- Jesper, Blur `FE13282A` (concentration, self, rowless) and its flip proxy `FF001E54`, claims 16:52:58.7 and 16:53:10.7,
  6 s each: 393 seat-0 lines for his other spells, none for the proxy. Longstride (same shape) on Cicero was classified
  6 ms after its mint and served as Script.

**What the engine does (disassembled on 1.6.1170, 1.5.97 and 1.7.104; AE addresses).**
- Add-item `0x811CC0`, SPEL case `0x812156`, three tests before any classification: spell type kSpell or kPoison (vfunc
  0x53), the equip slot is one the inventory carries (`0x810340`), and `CombatMagicItemSkillChecker` (vtable `0x18D5138`,
  slot 1 `0x81DE80`): for each effect with an associated skill, `actor AV(skill) >= MGEF minimum skill`, a failure stops
  the walk and the spell gets NO item. Nothing downstream ever sees it. **Blur: this test or the spell-type test (both are
  shared by the proxy; the new CLAIMED line says which).**
- Item slots: `0x0B` GetCategory (Offensive 0; Stagger 4, 5 under 30 s; Disarm 4; TargetEffect 4, 5 for a duration
  between 0 and 30 s; Paralyze 4, 5 under `fCombatParalyzeTacticalDuration`), `0x0F` CheckShouldEquip = `true && the row's
  condition`: Stagger not fleeing; Disarm `0x820860`, TargetEffect `0x821F50`, Paralyze `0x822AE0`: not fleeing, (Disarm /
  Paralyze) a per-item cooldown and the target within `fCombatMagicDisarmDistance` / `fCombatMagicParalyzeDistance`,
  (Disarm) the target holds a weapon, afford `0x81E170`, not already applied `0x81E400`, and `0x81E290`: the effect's
  conditions and the target's acceptance, asked of the COMBAT target. **Turn Lesser Undead at a Deathlord: this is the
  step that said NO** (most likely the applies test; the log could not show which sub-test).
- The magic context (`0x89EAE0`) builds the item's caster unconditionally once the item is in the hand. Caster `0x06`:
  `0x81E500 && !0x81E6C0 && 0x81E610` plus the row's distance (Disarm has no `0x81E6C0`); `0x0A` the shared base and
  `0x0D` the shared `ret` on all four.
- **Does the engine build these casters at all (principle 5)?** Engine-wide census maxima over every log we hold:
  TargetEffect 6 CheckStartCast / 1 fire, Paralyze 10 / 2, Reanimate 55 / 16. **Stagger 0 / 0 and Disarm 0 / 0: never
  observed.** Their path is the same template, read, not seen.

**What changed (no new call by address, one new vtable row).**
1. `core/CastClassify.cpp` THE SKILL GATE: seat on `CombatMagicItemSkillChecker` slot 1. Engine first; a failure passes
   only for a live claim's driven form that outranks the seat's source. `[CastSeats] EnableSkillGateSeat`.
2. `core/EquipGate.cpp` ROW EQUIP ADMISSION: on the 8 item vtables of the four rows, the engine's NO becomes YES for the
   claim's driven form on its own hand, unless fleeing or the effect is already on the claim's target.
   `[CastSeats] EnableRowEquipAdmission`. And the SKILL-GATE DENY: an admitted item with no claim is refused at 0x0F.
3. `core/CastSeats.cpp`: Stagger, Disarm, TargetEffect, Paralyze join the 0x06 / 0x07 / 0x0A / 0x0D seat list.
   `[CastSeats] EnableHostileRowSeats`.
4. ABI v46: `APMF_ServeInfo::castSeats` (`CastSeatCoverage`), written by `CanServe`. No slot. MFO's header copy must be
   re-mirrored (md5).
5. Reanimate: nothing was missing in Harbinger (seat 0 + 0x0F + `core/ReanimateSeat.cpp` since v42); the skill gate now
   also covers a Reanimate spell above the caster's skill. Its bit is `kCastSeat_Reanimate`.
6. `INVARIANTS #20` carries the two new NO-to-YES answers; DENY audit row 8b (i) to (iii).

**Field checks (AE 1.6.1170, an MFO build that claims each kind; `[Probe] bCasterTypeCensus=1` for the census lines).**
- Startup: `[ch.8b skill gate] installed on CombatMagicItemSkillChecker`, `[t2a row equip] armed on the 8 ...`,
  `[ch.8b seats] ... covered rows [Restore, ..., Stagger, Disarm, TargetEffect, Paralyze]`, selfcheck `313/313`.
- Turn Undead at an undead it cannot affect: `[t2a row equip] ... class=...TargetEffect... the engine's own row condition
  said NO -> ADMITTED`, then `[ch.8b seats] FIRST claim answer on the TargetEffect caster, seat 0x06 ... -> YES`,
  `CASTER[L] state=2(Charging) spell=0x0004D3F8`, census `FIRED via TargetEffect`. If ADMITTED appears and no FIRST line
  follows within the claim: the item did not reach the hand (category walk), goes to Opus with the lines.
- Blur: the CLAIMED line ends `Engine item tests: the minimum-skill test REFUSES this spell (effect ... needs skill AV n
  >= m, he has k); the skill-gate seat admits it`, then `[ch.8b skill gate] ... ADMITTED`, then the proxy's seat-0
  `CLASSIFY` and `served as Script` lines that Longstride gets. If the CLAIMED line says `spell type N is not kSpell`
  instead, Blur is a power and no combat item can exist for it: that is MFO's to route differently.
- After the Blur claim ends and before the next inventory rebuild: `[t2a skill gate] ... -> NO` may appear (the deny).
- Paralyze and a Stagger / Disarm spell if any follower has one: the same three lines with their class.

**MFO adoption (not edited here).**
- `native/APMF_API.h`: mirror this branch's header byte for byte.
- `native/apmf/Bridge.cpp:721-733` (the CanServe `ask`): `info.castSeats` is valid when `abiVersion >= 46`. Keep it per
  session (it never changes after kDataLoaded).
- `native/cast/Archetype.cpp:83-92` (the EngineRow table) and its "predicted engine caster row" warning (the list of
  unseated rows, `kUnseatedRows` on the branch that has it): a Stagger / Disarm / TargetEffect / Paralyze row is served
  when its `kCastSeat_*` bit and `kCastSeat_TypeEquip` are set. Drop the static list in favour of the bits.
- The same file's `predicted=none` warning: rowless is served as Script (bit `kCastSeat_Script`); the remaining "may not
  fire" cases are a non-spell type and, under v46, a spell above the follower's skill.
- MFO's scoring: the engine's "does the effect apply to this target" test is no longer asked for a claim, so MFO now
  decides it alone. Turn Lesser Undead at a Deathlord will be cast and wasted. `cast_control` needs the level cap
  (magnitude against the target's level) and the keyword conditions in its own scoring.

**Review round 1 (Opus tier A on 55f7a60, nothing above SEV-3), fixed here.** S1 an item is admitted only while its own
row's caster bit is set, and `kCastSeat_TypeEquip` is reported only with one of the four row bits. S2 "cannot afford" is a
third kept engine NO for a spell item (Magicka > the item's cost, the engine's own test; a staff's charge is not asked;
Offensive's 0x0F is only "not fleeing"), and the client contract is written (FACETS, the header). S3 the leftover item stays refused at 0x0F for the rest of the fight (the dirty write was removed by re-check R1: the engine rebuild is incremental). S4 the deny's exemption is the hand-scoped ranked claim
test. S5 the two hand-edited ch.21 rows are in `spec.json` `layout_facts`; a regen now reproduces the doc byte for byte.
The CLAIMED line also reports the equip-slot test (the race's equip slots, AE `0x810340`). Field 11-23 corroboration from
the review: MFO.log 7981-7982, Turn Lesser Undead caps at level 10 / 15 against a level 40 target.

**Open.** Stagger / Disarm casters never observed. Category 5 (short duration) items are walked after weapons. A staff of
these rows is untested. Which sub-test refused Turn Lesser Undead is inferred. Blur's cause is one of two (logged now).

## HEAD OF WORK 2026-11-23 -- ch.24: HOLDING A SPOT (what Point + Hold does, what is missing), branch `feat/approach-point`, NOT merged, NOT field run

marth: "I thought it was done by shrinking the combat circle in a single spot? If nto go ahead and do 1". It is: `kApproach_Point |
kApproach_Hold` (ABI v39), in MFO since `native/apmf/GroundApproach.cpp` / `Disengage.cpp:104`. No new mechanism was built.
- **Verified in the field** (MFO `_evidence/deck-run-1117b-full/APMF.log`, R 90): 8 point declarations (5 engaged, 3
  re-pointed). 3 reached HOLDING in about 3 s and held at 19 to 87 units with the engine's INSIDE verdict and no
  leave-and-return; 1 ended EngineDropped (a point 1160 units away, the bound carried once); 1 ended "never updated in
  3 s" right after a Repoint (cause not in the log); 1 re-point at 12:36:19 MOVED AWAY (159 to 250 units in 3 s under an
  OUTSIDE verdict, never arrived: an observed failure, cause unknown); the other 2 show only APPROACHING lines. Inside R
  the gait probe saw forward, strafe and backpedal samples (46 to 210 units/s). Facing was not measured. Numbers and tables: `Docs/FACETS.md` ch.24 "Holding a spot". The header's "NOT yet observed on a deck" was stale.
- **Built (the one gap that was safe to close):** a scripted move is not a stall. `channels/CombatApproach.cpp` Poll: while
  `Actor::IsAnimationDriven()` (read before `g_entryMx`, review P3) the 3 s floor does not run and restarts at the end of
  the move (`kAnimExcuseMs` 10 s in total since the engine's last real update, review P1; the cap ending a claim is logged,
  `Entry::animSinceMs / animLastMs / animSaved`). One line when it kept a claim: `[ch.24] ... a SCRIPTED MOVE was not read as
  a stall`. No seat, no address, no ABI change. Unknown: whether FollowerParkour / SkyParkour moves set `bAnimationDriven`.
- **Not built, with the reason:** a true stand-still inside R. The only complete way is to hold the Movement half of the
  combat tree (the substrate's MOVEMENT HOLD, `core/ActionGate.cpp`) for a claimed actor in a REAL fight. That hold ends on
  real combat by design today, skips Check Unreachable Target and Dodge Threat, and restarts the tree on release. It is a new
  deny with its own act / pop proof and field cycle, and it needs marth's call (a `kApproach_StandStill` bit, ABI append).
- **Field checks:** (1) a point hold at R 48 and R 24 with `[CombatApproach] bApproachGaitProbe=1`: read `HOLDING ... engine:
  INSIDE` and the `outside answers` count across the hold (a count that keeps rising = leave-and-return, R is too small),
  and the GAIT PROBE speeds inside R. (2) send a follower to a point across a parkour ledge: either no line (the engine kept
  updating the bound) or `a SCRIPTED MOVE was not read as a stall`; a `the engine stopped updating the bound for 3 s` END in
  the middle of a climb means the move is not animation driven and the excuse needs another signal.
- **MFO adoption:** none required. Optional: `native/apmf/GroundApproach.cpp` can Repoint to a smaller R once
  `GetCombatApproachState` reads `kApproachState_Holding`, and should treat `Approaching` with a flat `distance` as its own
  "blocked" timer. Re-mirror `native/APMF_API.h` (comment text only on this branch).

## FIX 2026-11-17 -- ch.33: THE ENGINE REFRESH IS OWED UNTIL IT LANDS, branch `fix/ch33-refresh-retry`, NOT merged, NOT field run

**Field failure (Deck, 1.6.1170, MFO `_evidence/deck-run-1117d/APMF.log` 15:30:56 to 15:31:40, again in `deck-run-1117b-full`
12:44:05):** MFO's Thief class holds a ch.33 claim (Thief Ranged, ranged x10, melee 0.1). ch.21 built Adelinda's controller
at 15:30:56.76, the claim was filed at 15:31:01.44, and when it went live the controller was still INACTIVE
(`IsInCombat` false until 15:31:02.4). `EngineRefresh` returned without a line and nothing asked again, so the controller
kept the engine's style 0x3D for the whole fight (bow scored 34.2 where the claimed style gives 342), the engine kept
choosing melee, ch.15 / ch.17 refused every melee equip and she never drew the bow. Counter case 12:34:23: the controller
was ACTIVE 274 ms after the entry and the refresh ran.
- **The fix (`core/CombatStyle.cpp`, no new address, no new seat, no ABI change):** `EngineRefresh` answers landed / no
  controller / no actor / waits. A refresh that waits stays owed (`Book::refresh`, `g_released`) and `Heartbeat` tries it
  again every frame until it lands or the actor has no controller. Nothing gives up on a standing claim. A live claim
  whose actor shows a controller the claim has not refreshed (address compare every 250 ms, never a dereference) owes
  one too: a new combat group, a ch.21 re-entry, or a construction that read a slot mid-rewrite.
- **The gate did not move.** An INACTIVE controller is still not refreshed: the engine's function writes
  `[controller+0x10]+0x1C4` with no null test when the style changes and nobody has read that `+0x10` exists before the
  controller goes active. The refresh lands on the first frame the fight is real.
- **APMF-B298 (still OPEN):** every attempt is the whole guarded call again (never while `combatops::Pending`, actor
  held, loaded + alive + in combat, pointer read right before the call). Calls made: one per owed refresh, plus one
  per new controller of a live claim. REVIEW-BACKLOG APMF-B298 has the update.
- **Rule:** INVARIANTS #0 (n) item 3, "an owed refresh is never dropped".
- **Field checks:** (1) send a claimed follower in through ch.21 before her class claim is filed: the log shows
  `cannot run yet: his controller is INACTIVE`, then `the engine refreshed his controller's cached combat style (claim
  live, after N attempt(s) that could not run): 0x0000003D -> 0x<claimed>`, and her bow scores by the claimed style;
  (2) every later fight of a claimed follower shows one `(new controller)` refresh line whose two styles are the same;
  (3) the `[ch.33] H combat style` line's `owed and waiting now` goes back to 0 once fights run.

## HOTFIX 2026-11-16 -- v0.20.5: STOPCOMBAT ON THE ENGINE'S ROAD, branch `fix/stopcombat-main`, NOT merged, NOT field run

**Field failure (Deck, Tuxbornrc1, 1.6.1170, Harbinger 0.20.4 + MFO 2.11.5):** the game hung at the first combat frame
after a load. Jesper came out of the save in combat with the substrate anchor, AfterLoad queued one StopCombat, and
0.20.4's drain ran `Actor::StopCombat` inside his own `Character::UpdateCombat` job (`E4Outer`). Both logs stop at that
frame, the process stayed alive 55 s, no crash log (MFO `_evidence/deck-load-1116/`). The stalled primitive inside the
engine is not proven (no stack). What the disassembly proves on all three builds: the engine NEVER runs StopCombat in
that job. UpdateCombat's tail only posts task-queue message 0x2B and the engine runs it at its task-queue drain (the
"Post process" job while running, Main::Update while paused). 0.20.4's header claimed the opposite. Full listing:
`Docs/research/stopcombat-engine-road-re.md`.
- **The fix (`core/CombatOps.{h,cpp}`, rebuilt):** `combatops::StopCombat` posts the engine's OWN message through the
  engine's OWN sender (AE 36960 `0x656530` / SE 35985 `0x5C57A0` / 1.7.104 raw `0x668F20`, new row
  `CombatOps.TaskQueue.QueueStopCombat`; a call, not a hook). The engine runs `Actor::StopCombat` where it ends its own
  fights. `Poll` answers each op from the controller's address (gone or different = done; the same one after 1 s of
  game time = "not stopped" + ERROR, nothing made on main). The save path is unchanged in shape (flush + SyncScope,
  inline on main). The drain in `E4Outer` is gone; `E4Outer` only brackets the P0 counter.
- **Rule:** INVARIANTS #4a now says no controller teardown and no StopCombat from a combat job.
- **Flagged:** (1) sender row refused = the 0.20.3 road for the session (StopCombat from the pump, ERROR on every use,
  re-opens APMF-B26); (2) the engine runs the message on the posting thread when its queue flag is clear or the push is
  refused (`kEngineAtPost`, WARNING); (3) the controller identity is no longer checked at the free (the message names
  the actor). REVIEW-BACKLOG APMF-B26 update, APMF-B306, APMF-B307.
- **The substrate no longer needs `[TargetPin] bTargetPin=1` for its StopCombat** (the ops ride no Harbinger seat).
- No ABI change (`APMF_API.h` untouched), no co-save change, no new hook. One new verified row on three builds.
- **Field checks:** (1) load the failing save (a follower saved in combat with the anchor): the game runs, `APMF.log`
  shows `[substrate] ... came out of the save in combat with the anchor ... StopCombat posted to the engine's task
  queue` and no hang; (2) `[combatops] StopCombat ON, the engine's road` at start-up; (3) a substrate close: `CLOSE ...
  StopCombat called by the engine, from its own task queue (message 0x2B)`; (4) the 60 s `[combatops]` line: "run by
  the engine" counts up, "NOT RUN" and "gone at the post" stay 0; (5) a save during a substrate: `[combatops] save:`.

## FIX 2026-11-16 -- THE POSTED QUEUE IS RUN AT A SAVE, branch `fix/save-drain`, NOT merged, NOT field run

MFO drains its own main-thread queue at kSaveGame since `fix/worker-writes-main`. Harbinger's `apmf::mainthread` queue
was not: a posted engine write or completion could be pending across a save. No ABI change (`APMF_API.h` untouched), no
address id, no seat, no co-save change. Files: `core/MainThread.{h,cpp}`, `plugin.cpp`, `channels/Travel.cpp` (two calls).
- **`mainthread::DrainForSave()`**, first in the kSaveGame case, in front of `combatops::FlushForSave`: one swap of the
  queue, run in order on the main thread, each task under the pump's own guard. A StopCombat a drained task asks for is
  run inline by the flush that follows. A completion a combat job posted is delivered before the restore passes.
- **Every post site was read (37).** Two tasks must NOT run at a save, because their contract is "after the NEXT Drain
  published": ch.19's `FreeSlot` and `RetireMarkerLater` (they finish a ch.9 offer release queued in the same breath).
  They are now posted with `mainthread::PostAfterDrain`, and the save drain stops in front of the first such task: it
  and everything behind it stay queued, in order (no task runs ahead of an earlier one). Their marker is recorded by
  `poscast::SaveMarkers` and deleted at the load, as before.
- **Never before the first pump of a loaded world:** the tasks posted for "the first pump after load" keep that seat.
- **Log:** `[mainthread] kSaveGame: ran N posted task(s) before the engine writes the save; M stay queued for the next
  frame`. Nothing is printed when the queue was empty.
- INVARIANTS "THE POSTED QUEUE AT A SAVE" (after the save-timing rule), MAP `core/MainThread`.

## FIX 2026-11-16 -- STABILITY H1 / H2 / H4 / M5 + the P0 overlap probe, branch `fix/stability-h1`, NOT merged, NOT field run

From the 2026-11-16 stability audit (MFO + Harbinger), rows P0, H1, H2, H4 and M5 (Harbinger half). No ABI change
(`APMF_API.h` untouched), no new address id or seat row: the drain rides the existing 0xE4 layer 0. One new file pair,
`native/core/CombatOps.{h,cpp}`.
- **P0, the overlap probe (passive):** `[overlap]` every 60 s, zeros included: at the pump's begin / end and at every
  Harbinger main-thread combat call (StartCombat, RemoveTarget, a StopCombat made on main, the anchor move, the save
  flush), was an NPC Actor::Update (0xAD) or an UpdateCombat (0xE4) running on another thread. It grades H1 in the field.
- **H1 (APMF-B26, INVARIANTS #4a):** the disassembly shows the main pump is NOT quiescent against the NPC updates (the
  frame job graph is kicked before the player update; the player update signals its mid-point event before the pump).
  Every Harbinger StopCombat (substrate close, empty-fight drop, held engagement's range rule, anchor guard, load clean)
  is now QUEUED and made on the actor's own UpdateCombat, before the chain (`core/CombatOps.h`); the substrate close
  waits for it (the denies stand until the controller is gone). Inside a save: flushed inline. Every RemoveTarget runs
  under the group's write lock. StartCombat and the anchor MoveTo stay on main (engine-serialised / main-only).
  `[combatops]` 60 s line. The substrate now needs `[TargetPin] bTargetPin=1` (the queue rides 0xE4 layer 0).
- **H2 (APMF-B48):** `castproxy::PreLoadUnteach` at kPreLoadGame (after ReleaseAll, before ResetAll) un-teaches every
  pool form from the process lists, the player and every current / earlier slot owner.
- **H4:** the AVOV reader skips an actor-value index >= 164 (one WARN).
- **M5 (Harbinger):** the two per-frame hook stages run in try/catch; an exception logs ERROR naming the stage and stops it.
- **Field checks:** (1) `[overlap]` lines across a looting + a combat session (any nonzero at a Harbinger combat call
  grades H1 SEV-2 and also bears on MFO M1-M4); (2) substrate closes: `CLOSE ... StopCombat called on the actor's own
  combat update, N ms after the close was decided`, `[combatops]` with UNDRAINED 0; (3) a save during a substrate:
  `[combatops] save:` and `CLOSE ... inline on main inside the save`; (4) load another save with a live proxy claim:
  `[castproxy] pre-load un-teach`.

## FIX 2026-11-15 -- PROXY SAVE INTEGRITY (INVARIANTS #19), branch `fix/proxy-save-integrity`, NOT merged, NOT field run

- **The crash:** LoreRim Save373 (written 2026-11-12 with a live Candlelight delivery-flip proxy 0xFF00081F) crashed
  0.8 s after its load on 2026-11-14: Auri's left hand pointed at a destroyed form and Immersive Equipment Displays
  called through it. The save holds the proxy in Auri's hand, equipped list and two more slots, and in active effects
  on Sven and one more actor. Cause: `PreSaveSweep` ran in the co-save callback, which SKSE64 calls after the actor
  records are written.
- **What changed (no ABI change, no new address id, `APMF_API.h` untouched):** `core/CastProxy.cpp` + `plugin.cpp`.
  The sweep runs in the `kSaveGame` message and covers every process-list actor and the player: hands, equipped list,
  selected slots, selected power, spell list, caster current spell (engine `DeselectSpell` + `RemoveSpell`, then a
  re-read and a direct member write for leftovers) and active effects (keyed to the source spell for the save, keyed
  back in the co-save callback). The co-save callback is the second check (`THE .ESS MAY ALREADY HOLD IT` or `CLEAN`).
  `RepairAfterLoad` (first thing in `kPostLoadGame`, again on the first pump, then a per-pump watch of live 0xFF forms)
  clears pointers to destroyed forms so an affected save loads.
- **Disassembly (1.6.1170 / 1.5.97 / 1.7.104, same structure):** `DeselectSpell` clears a hand only when
  `selectedSpells[i]` is the spell and `AIProcess::equippedForms` has its entry; `RemoveSpell` deselects only when the
  spell is in `addedSpells`. Addresses in `core/CastProxy.cpp` and INVARIANTS #19.
- **Field checks still open:** (1) load Save373 with this build: the log must show `[castproxy] LOAD REPAIR` for
  0x483139C8 and the game must stay up; an ERROR `active effect(s) whose spell pointer is a DESTROYED form` line means
  an effect could not be repaired. (2) a fresh save with a live proxy claim: `save sweep` then `save check ... CLEAN`,
  then the offline RefID search of INVARIANTS #19. Not known: what the form that held id 0xFF00081F at that load was
  and when it was destroyed (inside the load call or after), which is why the repair also runs on the first pump and
  watches live runtime forms.

### Same branch, third commit: the tier-A review's fix round (2026-11-15)

- **F1 (SEV-3):** the per-pump load watch no longer walks active effects, and the `DESTROYED form` effect ERROR
  prints only from the two load passes. It printed on every pump for as long as an actor was watched.
- **F2 (SEV-3):** the save sweep and the second check now also cover every actor that owns or earlier owned a pool
  slot, looked up by id (a follower with no AI process is in no process list). The lines name the covered set and
  `CLEAN` reads `CLEAN for those`. NOT covered: an actor outside the process lists that never owned a slot.
- **F3:** a caster still mid-cast on a pool form at a save is ended with `MagicCaster::InterruptCast` (the verified
  `PositionCast.InterruptCast` row) instead of a bare null. Not on the load repair: that call reads through the spell.
- **F5:** the load repair checks the form TYPE of every pointer it proved live against the slot it sits in. A live
  form of a type the slot cannot hold (a reused id or address, e.g. a reference in a hand) is cleared like a dead one.
- **F7:** `combatsubstrate::RestoreBeforeSave` reads a client substrate's winning handle before it releases, so a
  substrate declared but not yet polled no longer leaves its claim standing.
- Deferred to `Docs/REVIEW-BACKLOG.md` ("Proxy save integrity, tier-A review of f2fa89b"): F4, F6, F8.
- `tools/esscheck.py` is the offline `.ess` check of INVARIANTS #19 (was a scratch file).

### Same branch, second commit: the dangling-state audit's Harbinger items (2026-11-15)

- **ch.27, an open combat substrate was written into the save (audit SEV-3), fixed:** `combatsubstrate::RestoreBeforeSave`
  runs in `kSaveGame` before the proxy sweep. It ENDS every substrate through `CloseSub` / `DropSub` (the client's
  claim is released, as for every Harbinger-ended substrate; the client may ask again after the save), puts a debtor
  group's music decision (CombatGroup+0x15C) back from Harbinger's 0 to 0xFF under the group's write lock, cleans any
  group that still lists the anchor (WARN) and sends the anchor home. `AfterLoad` stays as the backstop for old saves.
  BEHAVIOUR CHANGE for clients: a save (also an autosave) ends an open substrate window. No ABI change.
- **ch.3 sneak (audit SEV-4), NOT fixed, measured instead:** a SneakStop sent in `kSaveGame` cannot take effect before
  the write (the event is only queued until the graph updates; ch.3's own release confirm exists for that reason), and
  an undo after the load needs the "Harbinger started it" set in the co-save (a format change) for a premise nobody has
  observed. New PASSIVE probe (`channels/Stance.h`): `[ch.3] save: ...` per held sneak at a save, and
  `[ch.3] after load (...)` twice after a load (first pump, +5 s) naming every loaded NPC crouched on the graph while
  the engine's sneak state is off. One field cycle answers it.
- **Substrate hand stow (audit SEV-4), NOT fixed (not cheap):** the restore is a queued `EquipObject` that the hand
  floors refuse until the next Drain, and it is verified over the following frames; none of that fits inside the save
  call. The save holds the weapon in the inventory, not in the hand, which is a valid state; the AI re-equips.
- The rule the audit found is INVARIANTS "THE SAVE-TIMING RULE" (after #19).

## HEAD OF WORK 2026-11-11 -- MELEE MOVES (MFO T2 batch M), branch `feat/melee-moves` (on top of `feat/ch8b-dead-target` + `feat/aversion`), NOT merged, NOT field run

One section per item, newest ABI last. Research notes: `Docs/research/melee-moves-re.md`.

### Fix round 2026-11-12 (Opus tier-3 review of 6f8f156 / MFO 88777f7)

- **F1 (SEV-2), fixed:** `HandsWouldNotBlock` accepted the same one-handed weapon in both hands (`GetEquippedObject`
  answers the base form), so Left Attack swung the left weapon, at the raise and at every re-raise. A one-hander now
  blocks only with an empty left hand; `left == right` blocks only for a two-handed sword or axe.
- **F5, fixed:** the ch.33 slot table is a seqlock per slot (`WriteSlot`, `Claimed`).
- **F4, written down and narrowed:** `EngineRefresh`'s comment and FACETS ch.33 "Threads" carry the argument. The
  controller's lifetime across the call is NOT proven (APMF-B298 says so); the actor is held, must be loaded, alive
  and in combat, and the pointer is read immediately before the call.
- No ABI change, no new address. `APMF_API.h` unchanged in this round.

### ch.31 BLOCK (ABI v43): a held guard

- **Why:** the Knight's "blocks a lot" (MFO class plan, Q83, default Q-T2-1). `kCombatMove_Block` was reserved in v38.
- **Engine road (read on 1.6.1170, 1.5.97, 1.7.104):** the combat AI's Block leaf processes the Left Attack action with
  no event (the block wrapper AE 44446, table index 3). The post-action step (AE 39004 +0x4DF, SE 38048 +0x4A2) sets
  the want-block state when the idle picked is `blockStart`. Left Release (index 4, `blockStop`) clears it. The Block
  leaf's pop (AE 0x86C5F0) and BlockAttack's (0x86C6C0) send the release.
- **What was built:** `core/CombatMoveBlock.cpp` (new): the hold table, a lock-free mirror the combat thread reads,
  `RunBlock` / `RunBlockEnd` (game thread), `HoldPoll` once per frame (expiry, broken tests, re-raise every 250 ms at
  most). `core/CombatMove_internal.h` (new) shares the record helpers and `ProcessAction`. `core/ActionGate.cpp`
  `ActThunkBody` fails a held actor's Offense, Block and BlockAttack leaves with the ForceFail pair, before the
  `leafCat == 0` gate. `BlockHoldDenyArmed` refuses the whole move when a half is missing.
- **ABI v43:** no struct, no slot. `kCombatMove_Block` built, `kCombatMove_BlockEnd`, `kCombatMoveState_Ended`, whys
  13 to 20, info bits 5 to 7, `kCombatBlock*`. `param.fval` = the window. MFO's `APMF_API.h` is the same byte for byte.
- **No new address row.** The two action forms come from the default object manager behind the row ch.31 already
  verifies. The leaves are found by RTTI name. 1.7.104 stays refused with the rest of ch.31 (APMF-B300).
- **Passive (principle 5):** `[combat-move] ... STARTED ... BLOCK held`, `RE-RAISED`, `block ENDED`, the 30 s
  `H block holds` heartbeat with the per-leaf deny counts. `[Probe] bCombatMove` already logs the target's want-block
  state on every melee hit.
- **Not proven:** nothing here has run in a game. The hands test (`HandsWouldNotBlock`) is the author's reading of
  which hands make Left Attack a block; a wrong read shows as `FAILED ... want-block state did not set` with the event.
- **Deny audit:** row "31 block", six open paths named. INVARIANTS #0 (l) block amendment (proposed).
- **File size:** `core/ActionGate.cpp` is at 2484 lines (backstop 2500). Nothing more goes into it without a split
  brief (APMF-B295).
- **Open:** APMF-B295, APMF-B296, APMF-B300.

### ch.31 POWER ATTACK (ABI v44): the engine's real power attack, once

- **Why:** MFO's `act.power_attack` sends `attackPowerStartInPlace` to the graph (marth Q82: move it to Harbinger when
  the probe confirms it is only an animation; default Q-T2-2: build now, probe in the same session).
- **Engine road:** the same as the bash. StartAttack's gather (AE 49176) puts every right-hand entry in pool 0, power
  entries included, with no weapon filter. A pick the action refuses is erased and redrawn (AE 0x8A2CEA..0x8A2D53).
  The post-action step sets attack state Draw for a non-bash entry.
- **What was built:** `core/CombatMove.cpp` `GatherPower` + the power branch of `Run`; the hit sink matches by move
  kind. `kCombatMove_PowerAttack` = 5, `kCombatMoveWhy_GuardHeld` = 21. No struct, no slot, no new address row.
- **Passive:** `[combat-move] N STARTED ... power attack (event '...'; his graph refused first: ...)`, then `HIT ...
  power attack landed`. `[Probe] bCombatMove` logs every melee hit's flags, so a native power attack and one of
  ours can be compared in one log.
- **Not proven:** nothing here has run in a game. Whether the graph's refusal of an unfitting entry is free of side
  effects is the engine's own behaviour, not observed by us (APMF-B297).
- **Open:** APMF-B297.

### ch.18 power FLOOR ("Normal share max", batch M item 3): ALREADY BUILT, no code, no ABI

- **Finding:** the batch asked for a ch.18 extension that denies Normal attacks while the sliding window is over a
  cap, so a client gets a power-attack floor. That is `powerShareMin` of ABI v34, and it is live:
  `core/AttackSelect.cpp` `EvaluateRoll` denies the Normal class while the measured power share is below the declared
  minimum (`share < minShare -> active |= kAtkClass_Normal`), once the window is full, deny-only, lifted when the
  deny would leave no attack. "Normal share max X" over the Power + Normal window is the same statement as
  "power share min 1 - X". `[AttackSelect] bObserveOnly` ships 0.
- **Why it was listed as missing:** the batch row was written from the 2026-11-08 draft, where the floor was
  observe-only.
- **Nothing changed here.** MFO already declares it (Warrior, Champion, Living Legend: 0.40). Field status is ch.18's
  own: built, not yet seen in game (`[ch.18]` heartbeat counts the Normal denies).

### ch.33 COMBAT STYLE (ABI v45): the actor fights by the style the client named

- **Why:** MFO's class packages need a strict class style (tree ON), and MFO wrote `CombatController::combatStyle`
  itself, against the Harbinger-first rule.
- **Finding (changes what the facet must be):** `controller+0x38` is a CACHE. `CombatController::UpdateCombatStyle`
  fills it from `Actor::GetCombatStyle` at the controller's construction, a package change and SetCombatStyle. Its
  readers are the combat inventory's score multipliers. The attack, block and movement fields of a style are read
  through `Actor::GetCombatStyle` (27 callers per build), never through the cache. So MFO's write only ever biased the
  equipment choice: a class CSTY's movement and attack fields were never applied.
- **What was built:** `core/CombatStyle.{h,cpp}` + `channels/CombatStyle.cpp` (new). Seat B at Actor::GetCombatStyle's
  one call to the reference's extra-data style read; seat A at UpdateCombatStyle's call to Actor::GetCombatStyle. A
  lock-free slot table. The engine's own UpdateCombatStyle is called at engage, owner change, release and a rank
  change. Nothing is written by Harbinger.
- **ABI v45:** `kIntent_CombatStyle` = 33, `CombatStyleFlags` (`kCombatStyle_EquipChoiceOnly`), `kCombatStyleMaxClaims`.
  No struct, no slot. MFO's `APMF_API.h` is the same byte for byte.
- **Per runtime (principle 11):** GetCombatStyle AE `0x6B5580` (38536) / SE `0x623E60` (37586) / 1.7.104 `0x6C8000`,
  seat B at +0xD on all three; the extra-data read AE `0x16BFC0` (12017) / SE `0x1246E0` (11878) / 1.7.104 `0x171550`,
  one caller each; UpdateCombatStyle AE `0x559BD0` (33239) / SE `0x4FE5B0` (32492) / 1.7.104 `0x561A40`, seat A at
  +0x70 / +0x8A / +0x70. The two byte windows are identical on the three builds. Three rows per runtime in
  `Docs/VERIFIED-ADDRESSES.md` (raw rows on 1.7.104, claimed in `tools/verified_addresses/idmap-1.7.104-apmf.csv`).
- **Passive (principle 5):** `[ch.33] FIRST answer of seat A / seat B` proves each seat runs under a claim. The
  refresh line prints the cached style before and after. `[ch.33] H combat style` totals every 30 s.
- **Not proven:** nothing here has run in a game. Whether an actor-wide class style visibly changes how a follower
  fights is the field question. Whether any style read is inlined past seat B was not searched for.
- **Deny audit:** row 33, six open paths named. INVARIANTS #0 (n) (proposed), with the #17a argument.
- **Generator note:** `Docs/VERIFIED-ADDRESSES.md` carries two hand-edited ch.21 layout rows that `spec.json` does not
  have (they predate this branch). The regeneration kept them by hand (APMF-B299).
- **Open:** APMF-B298, APMF-B299.

### Dodge (batch M item 4): NO facet built, no ABI number taken

- **Read:** the engine's side step (CombatBehaviorDodgeThreat) is gated by the combat style's `avoidThreatChance`,
  read through `Actor::GetCombatStyle` (condition AE 47801 -> accessor AE 50706 -> 38536). Ultimate NPC Dodging
  scores its own dodge from the same style fields.
- **Conclusion:** ch.33 is the list-agnostic dodge road: a claimed style with an Avoid Threat chance gives the
  engine's side step without a dodge mod, and feeds a framework's own dodge with one. A "dodge now" move was not
  designed. `Docs/research/melee-moves-re.md` "DODGE". The client-side value is MFO's (its backlog MFO-B806).
- **Not verified:** that a framework reads the style through the seated function and not from the base record.

## HEAD OF WORK 2026-11-11 -- ch.8b CORPSE TARGET (ABI v42), branch `feat/ch8b-dead-target` (on top of `feat/aversion`), NOT merged, NOT field run

- **Why:** MFO class plan card G7, "corpse target / reanimate" (marth 2026-11-11: G7 joins the T2 build). The rule's
  target is a corpse and `act.cast_target` casts a Reanimate spell at it through ch.8b.
- **Finding: ch.8b did not serve a dead target.** The four cast seats (`core/CastSeats.cpp`) serve ten caster types and
  never the Reanimate caster, 0x07 ends a claim whose target is dead, and a Reanimate claim carried target 0. The
  Reanimate caster aims itself: 0x06 keeps a cached corpse (`+0x28`) while its own test accepts it, else it searches for
  the highest-level valid corpse in range. 0x0D always searches again. 0x0A returns `{+0x28, null}`.
- **Existing lever: the engine's own cache.** No new address. `core/ReanimateSeat.{h,cpp}` (new) seats 0x06 and 0x0D on
  the already verified `CombatMagicCasterReanimate` vtable. 0x06 writes the claim's corpse into `+0x28` before the
  engine's function runs, so the engine's own keep test (resolves, dead, flags 0x820 clear, validity `0x81E290`) judges
  it. Kept = the engine's YES and `aim+0x30` set. Replaced = the engine's pick removed, NO. 0x0D runs the engine and
  then writes the claim's corpse to `+0x28` and `aim+0x30` (or zero when it stopped being a corpse).
- **ABI v42:** `kCastFlag_CorpseTarget` = bit 16 of `CastFlags`. No struct, no slot. Call-time refusals in
  `ControlMap::EnqueueCast` (seat not installed, target 0 or the actor, with DenyHandOnly), named by `CanServe` too. A
  non-Reanimate spell with the bit: one warning at the drain, the bit does nothing. MFO's `APMF_API.h` is the same byte
  for byte.
- **Per runtime (principle 11):** 0x06 AE `0x822490` / SE `0x7860F0` / 1.7.104 `0x837980`; 0x0D `0x822680` / `0x7862F0` /
  `0x837B70`; 0x0A `0x8222C0` / `0x785F60` / `0x8377B0`; search `0x822890` / `0x7864E0` / `0x837D80`. AE and 1.7.104 are
  instruction-identical. SE has the keep test out of line (`0x7866C0`: life state at actor `+0xC0`, flags 0x820, validity
  `0x781F00`) and the same offsets (`+0x10`, `+0x20`, `+0x28`,
  `aim+0x28`, `aim+0x30`). One thunk body serves all three, exact-runtime gated, VR refused. `Docs/VERIFIED-ADDRESSES.md`
  lists slot 0x0D on the vtable row and the layout row.
- **Passive (principle 5):** `[ch.8b reanimate] FIRST call of ... seat 0x06 / 0x0D` proves each seat runs. The 0x0D claim
  line prints the corpse the engine's search picked beside the claim's.
- **Not proven:** nothing here has run in a game. Whether `0x81E290` enforces the spell's level cap is not read (it runs
  the effect's conditions and the archetype's add test). MFO tests the cap itself before asking (`WillWork`).
- **Deny audit:** row 8b of `Docs/DENY-COMPLETENESS-AUDIT.md` names the three callers of the search and two holes.
- **Open:** APMF-B285 to APMF-B290 (`Docs/REVIEW-BACKLOG.md`).

## HEAD OF WORK 2026-11-11 -- ch.32 AVERSION (ABI v41), branch `feat/aversion` (on top of `feat/ch7-hostile-offense`), NOT merged, NOT field run

- **Why:** MFO class plan card H2, "less likely to be targeted" (Conjurer and Healer in T2). marth: a weight in (0, 1);
  when a foe's selection lands on the claimant, another valid target is picked with that probability; never a target
  outside the foe's group targets.
- **Vanilla lever: none.** The standard selector's score has no actor value, perk entry point or keyword input
  (`Docs/research/aversion-target-selector-re.md`). Detection is the only vanilla input and it hides the actor from
  everything.
- **What:** `core/Aversion.{h,cpp}` + `channels/Aversion.cpp` (new). Three `write_call<5>` seats per runtime: C0 the
  standard selector's one call to its scorer, X the scorer's exclusion point (the IsValidTarget call on 1.6.1170 /
  1.7.104, the scored path's handle lookup on 1.5.97), F the fallback list's lookup (observe only). The engine's scorer
  runs; if it picks a claimant whose 6 s window draw says averted, it runs again without him and that answer is used
  when the scored path picked somebody. Nothing is written to the group or the selector.
- **ABI v41:** `kIntent_Aversion` = 32, `param.fval` = the weight in (0, 1). No struct, no slot. MFO's copy of
  `APMF_API.h` must match byte for byte.
- **Per runtime (principle 11):** rows `Aversion.SelectTarget.Standard`, `Aversion.FindBest`, `Aversion.IsValidTarget`
  (not on 1.5.97: inlined there), `Aversion.LookupActorByHandle` for 1.6.1170, 1.5.97 and 1.7.104 (raw RVAs there),
  plus the code's lead / tail byte windows at each site. All three seats or none. INI `[Aversion] bAversion`.
- **Fix round 2026-11-11 (review of `0a052e1`).** H2-1: the second pass's answer is used only when it passes the
  scorer's own reach, path, dead and fleeing tests, asked by calling the scorer's own functions (four more rows
  `Aversion.RefLocation` / `InCombatArea` / `CrossSpaceReach` / `IsFleeing`, seven more byte-proven sites); otherwise
  the claimant is kept (`kept-unfit` in the totals line). The scorer's second -500 test is FLEEING, not "downed"
  (read in this round). H2-2: FACETS ch.32 and #0 (m) rule 3 no longer say "never less": the weight is not a floor.
  Deferred: REVIEW-BACKLOG APMF-B283, APMF-B284.
- **Proposed:** INVARIANTS #0 (m), adoption is marth's at the merge. Audit row 32 is PARTIAL BY DESIGN (a weight).
- **Not observed yet (principle 5):** proven by disassembly on three executables, not by a field run. Field test: MFO
  `in-game-test-list.md` T2 field session, the aversion steps (`[ch.32] aversion: ... AVERTED` and `aversion H`).

## HEAD OF WORK 2026-11-11 -- ch.7 OFFENSE MEANS HOSTILE (ABI v40), branch `feat/ch7-hostile-offense`, NOT merged, NOT field run

- **Why:** MFO's G3 flee files a ch.7 Offense deny and boosts the follower's heals. The four cast leaves carried the
  Offense bit, so the deny force-failed his own heal casts (the claim road delivers through those leaves). marth
  2026-11-11: "wouldn't it be non offense cast". Offense means HOSTILE actions.
- **What:** `core/CastLeafNature.{h,cpp}` (new). In `ActionGate` `ActThunkBody`, a cast leaf reached by the Offense bit
  alone (the mask does not name Cast) asks `PassesOffenseDeny`: the spell is read from the leaf's own context (thread
  window +0x128 / +0x130, `MagicItem*` at context+0x08, `TESShout*` at +0x20), judged from its record (hostile /
  undeclared = denied, beneficial = runs). Read only: no hook, no call, no write. `kCombatActionCat_Cast` unchanged.
- **Fix round A (2026-11-11, tier-3 review F1 SEV-2):** the nature rule is now an ALLOW-LIST. A spell passes an Offense-only
  deny only when every effect is a named benign archetype with neither flag. Any Script effect (Self included) and any
  unlisted archetype (Stagger, Absorb, Disarm, SpawnHazard, ...) is undeclared and denied. Summon and Reanimate pass by
  ruling. Audit row 14 re-graded PARTIAL for the hostile-cast half with its residuals listed. Backlog APMF-B279..B282.
- **Q91 + Q92 (2026-11-12, feat/ch7-benign-own):** NightEye joins the benign list; Dispel joins it only on a Self-delivered spell. An undeclared spell the same client holds a live cast claim for (for that actor) passes that client's own Offense-only deny, logged `passed own Offense-only deny`. No ABI change. Backlog APMF-B301.
- **ABI v40:** semantics in place, constant + comments only (no bit, field or slot). `Offense | Cast` = the v39 meaning.
  MFO's copy of `APMF_API.h` must match byte for byte.
- **Per runtime (principle 11):** six function rows `CastNature.*` in `VerifiedAddresses.h` for 1.6.1170, 1.5.97 and
  1.7.104 (raw RVAs there), plus the code's own byte windows per runtime. A leaf that fails keeps every cast as Offense
  and is named: `[ch.7] hostile-offense (ABI v40) on <runtime>: ... REFUSED`. INI `[CombatAction] bHostileOnlyOffense`.
- **Not observed yet (principle 5):** the read is proven by disassembly on all three executables, not by a field run.
  Field test: MFO `in-game-test-list.md` Movement batch step 3c (`[ch.7] hostile-offense: ... NOT Offense, passes` and
  the `hostile-offense H` totals).
- **Open:** a client cannot ask whether the hostile-only read is live on the running game (it gates on ABI 40 only).
  A query slot would be an ABI append. Asked in MFO's pending questions.

## HEAD OF WORK 2026-11-11 -- MOVEMENT BATCH (anchor leak Q92 fix + H3 gait probe), branch `feat/h3-disengage`, NOT merged

- **ANCHOR LEAK Q92, root cause (field LoreRim 2026-11-11 09:16:45, `APMF.log`):** the leak cleanup ended a REAL fight
  (StopCombat on Sven) because the engine MERGED a held holder's substrate group into his group. Trace line:
  `ENTRY StartCombat 0x483139C8 (a live holder) target(rsi)=0x00000000 group(rbp)=0x22EAF70D00 [not a substrate group]
  caller RVA 0x71C2E2`. An actor that already has a controller takes StartCombat's join branch (AE `0x6B6D78 ->
  0x83D2C0`); the join merges the group its controller is in into the given one (AE `0x83D325 -> 0x804A80`: members
  AND targets, the anchor with them). Sven's last foe had died 620 ms earlier, so his group then listed only the
  anchor, and the sweep's "a held holder shares the group, nothing but the anchor to fight" branch stopped HIM.
- **Fix 1, the source:** the join guard seat now also refuses a HELD holder's StartCombat with a group that is not a
  substrate group and a target that is none or the anchor (`HELD HOLDER GROUP JOIN REFUSED`). No new address: the same
  seat and row. `[CombatSubstrate] bSubstrateHolderJoinGuard` (1). The merge has ONE call site and the join only
  StartCombat's two (byte scan, 1.6.1170 and 1.5.97; 1.7.104 StartCombat is instruction-identical).
- **Fix 2, the cleanup never stops a genuine fight:** the sweep remembers the controller each actor was last seen
  CLEAN with. An actor found with the anchor while that controller is still his was fighting before the anchor reached
  him: no StopCombat on him in any branch. The held holder in his group drops as real combat instead (new drop reason
  `merged-into-a-genuine-fight`, `combatsubstrate::DropForGenuineFight`), which removes the anchor.
- **Behaviour change to know:** a held holder is no longer pulled into an ally's fight by the engine's group join.
  Real combat reaches it through its three triggers as before (a target of its own, a hit, the party's fight).
- **H3 gait probe (passive, `[CombatApproach] bApproachGaitProbe`, 1 while testing):** while a ch.24 bound is carried
  and the actor moves, one `[ch.24] ... GAIT PROBE` line per second (speed, heading against velocity = forward run /
  strafe / backpedal, the engine's own move bits) and one SUMMARY at the claim's end. It answers the open question of
  MFO's class card H3 (does Return To Combat Area run facing forward). No seat, no write. A FACING SEAT IS NOT BUILT
  (marth's default: only if the field shows a backpedal).
- **ABI:** unchanged (v39). ch.24 on a point (`kApproach_Point`) was already on main.
- **Field retest:** an out-of-combat cast opened in a party-combat lull beside a fighting teammate: expect `HELD HOLDER
  GROUP JOIN REFUSED` and NO `ANCHOR LEAK` line. With `bSubstrateHolderJoinGuard=0`: an `ANCHOR LEAK ... his fight is
  GENUINE` line, `REAL COMBAT (merged-into-a-genuine-fight ...)` for the holder and no `combat ENDED` on the teammate.
- Pre-release: `bApproachGaitProbe` -> 0 in `APMF.ini` AND the code default in `channels/CombatApproach.cpp` `Install`.

## HEAD OF WORK 2026-11-11 -- ch.24 ON A POINT (ABI v39, MFO IAUS sim v2 "Design B"), branch `feat/approach-point` (stacked on `feat/combat-move`), NOT merged

- **What:** `kApproach_Point`, one `CombatApproachFlags` bit: the ch.24 combat-area bound centred on a world point (`param.pos`, `target` 0) instead of a reference. For "give ground to there" while fighting. No new seat, no new row, no struct, no slot: the seats already apply a point (`Entry::want`); only the sweep's source of X and the call-time refusals changed.
- **Ends:** arrival (unless Hold), combat over, the engine dropped the bound (a point it cannot path to: 3 s, logged at warn), the actor left the point's cell space (TargetLost), actor gone, Release.
- **Not claimed:** facing. The engine's return-to-area movement may turn him away from the foe to walk there. To be looked at in the field before a facing facet is designed.
- **Files:** `channels/CombatApproach.cpp`, `core/ControlMap.cpp` (refusals), `APMF_API.h` (the bit, v39), `ClientAPI.cpp` (release table), FACETS ch.24, API-HISTORY, INTEGRATION, MAP.
- **Field plan:** with the MFO client: a follower under a point claim 450 units behind him in a melee. Expect `[ch.24] 0x... combat-approach claim ENGAGED: close to within 150 of the POINT x,y,z`, then `approach APPROACHING -> X the point ...` with `area carried the bound N time(s)` and N > 0, then `arrived:`. Watch whether he backs off facing the foe or turns and walks.
- **Review:** tier A (ABI append on a byte-shared header, a change inside an engine-seat channel). Opus tier-3 review pending.

## HEAD OF WORK 2026-11-11 -- ch.31 COMBAT MOVE (ABI v38, MFO IAUS sim v2 "Design A"), branch `feat/combat-move`, NOT merged

- **What:** `kIntent_CombatMove` (31): ONE bash or power bash, started once by the engine's own start-of-attack action. A one-shot like `kIntent_Place`, no claim, no hook. Outcome through `GetCombatMoveState`.
- **Why not an animation event:** the disassembly shows the engine starts an attack with `TESActionData::Process`, and the action mediator's post-action step is the ONLY caller of the function that sets an actor's attack data and attack state (AE 39541 / SE 0x65B330). A bare `bashStart` event plays the swing without them. So the "no new address rows" plan of MFO's section 26.2 was dropped for three verified rows (`CombatMove.BGSActionData.Ctor`, `CombatMove.TESActionData`, `CombatMove.BGSDefaultObjectManager.GetSingleton`).
- **Review round 1 (Opus tier 3 on 6078122, nothing above SEV-3):** F1-1 the action data now carries the Right Attack action form, as the engine's wrapper sets it (it was left null); F1-2 the hit probe dereferences no actor on the hit's thread (FormIDs and flags there, the actors read on the game thread one Pump later). Backlog recorded by the coordinator: F1-3 HitSeen attribution, F1-4 no yield to a ch.8 cast claim, F1-5 the "left" bit is the charge bit.
- **Files:** `core/CombatMove.{h,cpp}` (new), `APMF_API.h` (v38: intent 31, three enums, `APMF_CombatMoveStateInfo`, one slot, one ServePending bit), ClientAPI / Sources / plugin wiring, spec.json +2 rows (regenerated header + doc), `APMF.ini [CombatMove]` and `[Probe] bCombatMove`, INVARIANTS #0 (l) (PROPOSED, adoption is marth's), FACETS ch.31, INI-REFERENCE, API-REFERENCE, API-HISTORY, CHANNEL-MAP, INTEGRATION, GUIDE, DENY audit row 31, MAP.
- **Runtimes:** 1.6.1170 and 1.5.97 (the road read on both). 1.7.104 REFUSES BY NAME (rows verify, the road was not read there).
- **Not built:** `kCombatMove_Block` (reserved, refused). The engine's block is the Left Attack action held and the Left Release action; it needs a window, a release, and a deny of the actor's own offense for that window. Its own amendment and round.
- **Field plan (first Deck run, with the MFO probe switch):** APMF.ini `[Probe] bCombatMove=1`. Part 1, passive: any fight with a shield follower. Expect `[combat-move-probe] HIT cause ... [teammate] ... flags power=.. bash=true ... attacker attack data 'bashStart' ... attack state ..` for the engine's OWN bashes, and `blocked=true ... target wantBlocking=true` for hits a follower blocks. The same lines show whether MFO's own power attacks (a bare animation event today) carry `power=true` and a power attack data. Part 2, the sent bash (MFO's switch on): expect `[combat-move] <h> STARTED: actor ... bash (event 'bashStart' ...); the engine set his attack data and the Bash attack state`, then `[combat-move] <h> HIT ...` and a probe line with `bash=true`. A `FAILED ... NotApplied` or a STARTED never followed by a bash-flag hit while he stood in reach means the road is NOT proven: report the lines, the MFO switch stays off.
- **Review:** tier A (a new engine action, ABI append, a byte-shared header). Opus tier-3 review pending.

## HEAD OF WORK 2026-11-10 -- ch.30 POTION ALLOWANCE (ABI v37, ClickUp 1dfcuabcqpf), branch `feat/potion-allowance`, NOT merged

- **What:** `kIntent_PotionAllowance` (30): a DENY predicate over the potions an NPC may drink, with no cast claim (`SetPotionAllowance`: Harmful = a Hostile / Detrimental effect, every non-food potion, food, up to 8 keywords). From MFO 86e3t1gfq (the engine combat AI drank Skooma): MFO's ch.8 allow-list exclusion (50636e8) denies only while that claim stands.
- **Seats (both write_vfunc):** slot 0x0F of the 15 potion inventory items (the combat AI's selection, engine first) and Character slot 0x10F `Actor::DrinkPotion` (every drink: the DrinkPotion leaf AE 49928+0xE6 / SE 48984+0xBE and the equip apply step AE 38001+0x7B7 / SE 36976+0x82F; a refused drink returns false without calling the engine). Ranked on Cast; source from the return address (EquipObject's caller via CallerBelow; Papyrus / console = DirectCalls, the player's menus pass).
- **Files:** `core/PotionAllowance.{h,cpp}`, `channels/PotionAllowance.cpp`, `APMF_API.h` (v37: intent 30, `APMF_PotionAllowance`, `APMF_PotionAllowanceInfo`, two slots), ClientAPI / ControlMap / plugin wiring, spec.json +17 rows (regenerated header + doc), `APMF.ini [PotionAllowance]`, FACETS ch.30, INI-REFERENCE, API-REFERENCE, API-HISTORY, CHANNEL-MAP, INTEGRATION, DENY audit row 30, MAP.
- **Runtimes:** 1.6.1170 and 1.5.97 verified. 1.7.104 REFUSES BY NAME (DrinkPotion 38746, the leaf 49928 and the apply step 38001 are not MIT-table ids).
- **Field plan (first Deck run, after the MFO adoption card):** APMF.ini `[PotionAllowance] bProbe=1`. A follower under a ch.30 claim with `kPotionDeny_Harmful`, carrying a Skooma and a restore potion, in a fight. Expect at the install `[ch.30] potion allowance seats installed on 1.6.1170: slot 0x0F on 15 potion inventory-item vtables ... Character slot 0x10F (every drink; DrinkPotion 0x6C2DD0)`, then `[ch.30] 0x... '<name>' SELECTION DENIED: 'Skooma' ... road=Selection source=Engine` and no `DRINK DENIED` for the leaf (the AI never picked it), and `[ch.30][probe] ... drinks '<restore>' ...: road=CombatAI source=Engine` for the restore potion.
- **Review:** tier A (new engine seats, ABI append, a byte-shared header). Opus tier-3 review pending.

## HEAD OF WORK 2026-11-10 -- ch.29 PROJECTILE AIM (ABI v36, card H5, a fourth #17a seat), branch `feat/projectile-aim`, NOT merged

- **What:** `kIntent_ProjectileAim` (29): a MISS BUDGET over an NPC's last 10 arrow / bolt shots (param.ival 0 = never miss, 1..9 = at most that many, 10+ = observe only). RE finding (Fable pilot, agentlog fable-h5-aim.md): the engine's `CombatProjectileAimController` already LEADS moving targets and solves the arc (iterative ballistic solve, target predicted for the flight time); an NPC misses because of two deliberate scatters, the controller's random offset (`fCombatRangedAimVariance`) and the Archery cone at `TESObjectWEAP::Fire` (`fBowNPCSpreadAngle x (1 - Archery/100)`, so vanilla DOES scale by skill). The seat: `write_call<5>` at Fire's ONE `Projectile::Launch` call (AE 0x287AF0 = 18102+0xE60 / SE 0x2360C2 = 17693+0xE82 / 1.7.104 0x28D2C0 = raw 0x28C450+0xE70). A corrected shot's angles are recomputed from the controller's raw lead point (+0x74), its launch speed (+0x50) and the projectile's gravity x the engine's gravity scale (AE 0x31AB8E0 / SE 0x2F4AED0 / 1.7.104 0x3254BC0), the same low-arc formula the solve uses; the animation, arrow and damage are untouched. Hits: a TESHitEvent sink; a miss = no hit within `iShotWindowMs` (4000).
- **Files:** `core/ProjectileAim.{h,cpp}`, `channels/ProjectileAim.cpp`, `APMF_API.h` (v36: intent 29, `APMF_ProjectileAimInfo`, `GetProjectileAimState`), ClientAPI / ControlMap / Arbiter / plugin wiring, spec.json +5 rows (regenerated header + doc), `APMF.ini [ProjectileAim]`, FACETS ch.29, INI-REFERENCE, API-REFERENCE, API-HISTORY, CHANNEL-MAP, DENY audit row 29, INVARIANTS #17a fourth amendment, MAP.
- **Runtimes:** 1.6.1170 and 1.5.97 verified (6 rows each). 1.7.104 REFUSES BY NAME: Fire (18102), the solve (44396) and the gravity scale (405286) are not MIT-table ids and the generator has no raw-RVA row kind for a DATA global (functions only), so their 1.7.104 rows are missing although the addresses are known and instruction-identical (Fire 0x28C450, solve 0x80C980, scale 0x3254BC0). Backlog: a `raw_data` row kind, then the three rows.
- **Field plan (first Deck run, MFO branch `feat/classes-h5-miss-budget`):** APMF.ini `[ProjectileAim] bProbe=1`; MFO.ini `bAimProbe=1`, a follower with the Archer / Ranger / Jaqspur class equipped (class add-on ESL present) and a bow. Expect at the install: `[ch.29] projectile-aim seat installed on 1.6.1170: TESObjectWEAP::Fire (RVA 0x286C90) +0xE60 -> Projectile::Launch (RVA 0x7E46C0); aim solve RVA 0x7F7C40 reads the gravity scale at RVA 0x31AB8E0 (now <non-zero>) ...`; on the claim: `[ch.29] 0x.. projectile aim ENGAGED: budget N`; per launch: `[ch.29] 0x.. 'Name' SHOT #n ENGINE|CORRECTED budget=N window(misses=.. pending=..) ... engine angles (z, x) -> ours (z, x) delta (dz, dx) deg ... lead aim (...) speed .. g .. angle ..`; then `HIT (corrected)` / `HIT` / `MISS` lines; MFO `[aim] .. state 2 budget N: shots .. corrected .. hits .. misses ..` every 30 s. A CORRECTED shot followed by MISS lines whose `projectile-to-target` distance is large and consistent in direction means the ballistic model is off (speed or gravity): report the line. A `could NOT be corrected: the controller's launch speed is not set yet` warning means +0x50 is filled later than the first solve: report it.
- **Review:** tier A (a new engine seat, ABI append, a byte-shared header). Opus review pending.
## HEAD OF WORK 2026-11-09 -- THE CLAIM DRY RUN CanServe (ABI v35, MFO-B2), branch `feat/apmf-claim-dryrun`, NOT merged

- MFO backlog MFO-B2 (ClickUp 86e394118): MFO's cast `commitPreempt` displaces the incumbent hand before refusal sites that come after it, so a deterministic refusal still displaces it. Harbinger half: a "can you serve this?" query. Tier A (ABI bump). Needs its tier-3 Opus review before merge.
- `APMF_API_v35` appends ONE slot, `CanServe(const APMF_ServeQuery*, APMF_ServeInfo*)` -> `ServeVerdict` (Failed / Refused / Accepted), with `ServeRefusal`, `ServePending`, `ServeCall`. `APMF_ServeQuery` 40 bytes, `APMF_ServeInfo` 128 bytes, size first, static_assert-pinned. `MinReleaseForAbi(35)` = 0.18.0 (ships with v34; 0.18.0 not cut yet). No intent, no co-save.
- One code path: `EnqueueRequest`, `EnqueueCast`, `place::Enqueue`, `poscast::Enqueue` take an internal `ServeCheck* dry` (nullptr on every real call). Every refusal site records its code and reason before its log and returns before any handle, queue, post or once-flag. Priority 0 is reported (`offFacets`), not refused. What the next Drain or the channel's Engage decides is named in `pending`, never guessed.
- Covers for MFO-B2: `ClaimOffenseCast` refused and `ComposedCast::Try` -> `ApmfRefused` (both `RequestCast`). Cannot cover: `Loadout::Prepare` failing, `Held` / `Declined` (MFO's own state), and a claim accepted then dropped at Drain. Docs/APMF_API-REFERENCE.md#abi-v35-can-serve.
- MFO mirror of APMF_API.h + adoption is a later tier-B brief (MFO is not touched here). No field rung of its own: the adoption's field run is the test.

## HEAD OF WORK 2026-11-09 -- ch.18 ATTACK SELECTION (ABI v34, a third #17a seat), branch `feat/apmf-ch18-attack-select`, NOT merged

- ClickUp 86e3bw775, marth 2026-10-27 ("weight seat ALLOWED") and 2026-11-09 (class update: Warrior more power attacks, Mercenary scrappy; floor and ceiling as windowed denies; "a regular attack must fire when stamina isnt allowing power"). Tier A: new engine seat + ABI bump. Needs its tier-3 Opus review before merge.
- `kIntent_AttackSelection = 18`, `APMF_API_v34` (`SetAttackMix`, `GetAttackMixState`), `APMF_AttackMix` 48 bytes, `APMF_AttackMixInfo` 80 bytes. `MinReleaseForAbi(34)` = 0.18.0. No co-save.
- Seat: `core/AttackSelect.cpp`, `write_call<5>` on StartAttack's weight call (AE 49170+0x28D / SE 48139+0x2AE / 1.7.104 raw 0x8B7D60+0x28D) through a context stub; deny = weight 0 for a declared, denied class; floor rule (>= 1 undenied entry the engine would draw, counted once per roll; marth 2026-11-09); every Normal deny lifted when no Power entry would be drawn; a share of 0 = undeclared; ranked vs Engine on [CombatAction]. INI `[AttackSelect] bAttackSelect=1`, `bObserveOnly=0`. INVARIANTS #17a amended 2026-11-09.
- Field status: BUILT, NOT field-run. The roll it sits in is field-observed by the [atk-sel] probe (LoreRim 2026-10-30 / 11-01, SCAR loaded: Sven's Right context pool 20, 44 picks, 24 power, 42 through the vanilla roll). FIELD RUNG NEEDED: claim a melee follower with Power denied and see `zeroed` rise and no power attack.
- Open: S-D5 (SCAR / Valhalla post-pick veto, stall risk, not built: an honest HOLE), Left context unreachable by deny, DualWield unclassifiable from ATKD flags, share misses exact repeats, a failed post-draw check makes the engine redraw among the rest, so a deny raises the chance a whole roll fails (attack rate can drop, watch the Warrior 40% floor). Review round 1 on 496243e fixed (SEV-2 drawable count, SEV-3 threshold 1, SEV-4 share 0 = undeclared); SEV-5s in REVIEW-BACKLOG. MFO mirror of APMF_API.h + adoption are the next step.

## HEAD OF WORK 2026-11-01 -- MENU UNCONTESTED INTERACTIONS SHOW AS OWN, branch `feat/menu-uncontested-served`, NOT merged

- ClickUp 86e3t1gfh follow-up. An interaction a live claim performs with nothing to deny now shows in the Own column of its client: a cast that starts on the hand a cast claim names (core/CastObserve.cpp, once per cast start), and an engine target pick that already matches the client's pin (channels/TargetPin.cpp, once per pick, replaces the last-seen-only stamp). A combat entry already counts Served when it fires and has no event before that. Counting and display only, no ranking or enforcement change.

## HEAD OF WORK 2026-11-01 -- SPECTATOR DENY FOR THE SUBSTRATE (the town panic), branch `feat/apmf-spectator-holder`, NOT merged

- Field (marth): when a follower casts out of combat, every townsperson reacts as if a fight is going on. RE (disassembly, 1.6.1170 and 1.5.97): the engine's Spectator package. Every actor that perceives the holder asks whether it is in combat and not ignoring combat (AE 0x6B6DF0), and the engine resets the ignoring bit in every window.
- Change: the existing Spectator seat (core/SpectatorGate.cpp, Character slot 0xDC, no new seat or address) also refuses a Spectator package whose TARGET is a HELD substrate holder or the anchor. It ranks as the substrate's claim on the Package facet, live per call, and counts on the menu like the ch.9 refusal. A REAL holder is watched like any fight.
- Each OPEN logs a known-hole line when the deny cannot stand. The bystander census reports spectator-package per bystander.
- Not field-tested. The town run must show `spectator of a held substrate refused` lines and no townsperson's spectator-package turning true.

## HEAD OF WORK 2026-11-01 -- MENU HONEST LABELS, branch `feat/menu-honest-labels`, NOT merged

- ClickUp 86e3t1gfh, marth's Option A. The facet tables rename Blocked and Passed to "Contested: blocked" and "Contested: won" (they only ever counted writes that lost or won a ranked conflict), and gain "Uncontested" (Hits minus blocked, won and Observed, never negative) and a visible "Own" column. Own is not a Hit by design, so it is not subtracted from Hits. The equip leak is fixed in EquipSink: an own client's equip that nothing foreign denied or stood now counts as Own (it was counted nowhere). Counting and display only, no ranking or enforcement change. Definitions: Docs/HARBINGER-MENU.md.

## HEAD OF WORK 2026-11-01 -- PAPYRUS ATTRIBUTION STEP 2 (scripts rank as their plugin), branch `feat/apmf-papyrus-attribution-step2`, NOT merged

- ClickUp 86e3q082a, marth's rulings of 10-27. A Papyrus call that reaches a Harbinger seat now ranks as the plugin that owns the calling script, one row per plugin on the menu and in APMF_Sources.ini, instead of DirectCalls (75). Seats switched: the equip sink (the Script path, skse64, and an External(X) caller while an equip native runs, which sees through FollowerEquipControl.dll's entry detour), the queued equip's second leg (inherits the first), the Combat re-entry deny and the ActorValue / Detection watch (their skse64 rows). Console commands, and calls with no script or no owner file, stay DirectCalls.
- Owner: the winning file of the record that carries the script (alias -> its quest, effect -> its magic effect, a form -> itself, a created reference -> its base). A placed reference whose own winning file differs from its base's is ambiguous and falls back to its defining plugin (logged with the rule).
- A call ranks only when the native running is the one that acted (APMF-B210): an equip native on the Equip facets, a native in the caller's own DLL elsewhere.
- The script exemption is gone (ruling 3): bEquipDenyScript is retired, scripts and the console are ranked on every equip step.
- Default priority of a script's plugin is 20, the default for another mod. TO BE CONFIRMED once the field probe lists which scripts equip on followers.
- Review round (2026-11-01): the see-through ranks an equip as the script only when it is the native's own request (same actor and item). A form owner is read under the all-forms lock and a counted reference, an effect owner only on the main thread. New [Harbinger] iPapyrusOwnerFile (0 winning override, default, 1 defining plugin, marth "both, toggle between"). Every attributed line names both files.
- As ruled (marth): a vanilla quest script's off-set equip on a follower is refused by default (Skyrim.esm at 20). Raise Skyrim.esm on the Equip rows (or Skyrim.esm=60 in [EquipWeapon] / [EquipArmor]) to let it win.
- INI: [Harbinger] bPapyrusAttribution=1 (seat + ranking, new), iPapyrusOwnerFile=0, [Probe] bPapyrusCaller=0 (probe line only). Not field-tested.

## HEAD OF WORK 2026-10-30 -- ATTACK-SELECT PROBE CRASH FIX, branch `fix/apmf-atkprobe-nonactor`, NOT merged

- Field 10-30 (LoreRim, bAttackSelect=1): the probe crashed in BeforeAct because its first actor guess named a tree, not an actor. It now takes a guess only when it names an actor, and tries the engine's own read (the +0x20 hop) first. ch.7 and ch.23 had the same first guess, so a tree there could hide the real actor and skip a deny or a leash for that act. They now resolve the same way. Probe off never crashed.

## HEAD OF WORK 2026-10-28 -- LIGHT SEARCH-STATE OVERRIDE + the full Light gate audit, branch `feat/apmf-light-search-override`, NOT merged

- Field 10-28d: the darkness seat was never reached. The Light check asks first whether the caster's combat group is
  SEARCHING (combatGroup searchState above 0, AE 0x5594A0 / SE 0x4FDE20). A substrate holder's group is not.
- Change: a second call-site seat on that test (AE 0x821260 +0x2C / SE 0x784EC0 +0x2A), armed by the same per-call flag as
  the darkness seat, installed together with it or not at all. VerifiedAddresses rows EquipGate.Light.SearchState and
  EquipGate.Light.Site.Search. Refused on 1.7.104 like the first seat. One line per armed check every 10 s naming which
  veto was overridden and the engine's answer.
- Audit (disassembly, 1.6.1170): after these two, the only engine conditions left between selection and the cast are real
  states: the caster is not fleeing, she can pay the cost, she does not already carry this spell's effect (the self cast).
  The Light caster's own start (0x06) and stop (0x07, which tests the search state again) are answered from the claim, the
  target bound composed. Construction and the item's Equip are unconditional. Not field-tested.

## HEAD OF WORK 2026-10-28 -- LIGHT DARKNESS OVERRIDE (a claimed Light spell equips in lit places), branch `feat/apmf-light-darkness-override`, NOT merged

- Field 10-28c (LoreRim, Candlelight at the player): the proxy was a Light item and won its score every pass, but the engine's
  own CheckShouldEquip said NO 20 of 20 times. The Light check (AE 0x821260 / SE 0x784EC0) asks last whether the CASTER
  stands in darkness (AE 0x67E590 / SE 0x5EC230, light level under 40). Light is the AI's light-myself-in-the-dark item.
- Change (marth Option A): a new call-site seat on that one darkness call answers "dark" only while the 0x0F seat evaluates a
  live claim's driven form on its own hand (the claim outranking the source beneath). Every other condition of the Light
  check still runs in the engine (the two controller tests, the cost check, the caster already lit). One line per flip,
  10 s per actor and form. Rides `[AiCastSeats] EnableScoreSteer` (default 1). VerifiedAddresses rows
  EquipGate.Light.Site.Check and EquipGate.Light.Darkness on 1.6.1170 and 1.5.97. Refused on 1.7.104 (no MIT table row).
- The 0x06 recast bound on the target is unchanged. Not field-tested.

## HEAD OF WORK 2026-10-28 -- ZERO TIE CLASSIFIES THE MAIN EFFECT, branch `fix/apmf-zero-tie-main-effect`, NOT merged

- Field 10-28b (LoreRim, Candlelight at the player): the lift raised the proxy every pass (0 to 1229.56 over 1171) but the
  spell never reached the hand. All three effects scored 0, so the engine kept the first effect's row: Requiem's 1 s Script
  toggle. A Script item that short is filed in category 0, Offensive's list, and the buff equip never took it.
- Change: seat 0 classifies only the claimed spell's main (costliest) effect when every keyed term ties at 0, so Candlelight
  becomes a Light item (category 4). No ABI, no new address. Not field-tested.
- Still unobserved: the equip selector reading category 4 only (inferred from the field: Oakflesh, an Armor item in category
  4, fired on 10-28a), and a Light caster ever running.
- Also seen on 10-28b: 38 windows from 12:39 to 12:47 closed because the behaviour tree never started (the buffered package
  re-pick never ran). Not explained by this log.

## HEAD OF WORK 2026-10-27 -- EXPLAINED-ZERO LIFT (a claimed spell the engine zeroes for data reasons is selectable), branch `feat/apmf-explained-zero-lift`, NOT merged

- ClickUp 1dfcuabbt0n (Candlelight on the player, animated) and 1dfcuabbt0p (Script spells, road A). Field cause (MFO
  `_evidence/2026-10-27d/e-deck`): the delivery-flip proxy keys the Light row (seat 0) and gets its item, but the engine
  scores it 0.000 (26/26 windows, magicScoreMult 10) because Mysticism sets Candlelight magnitude 0 and Requiem sets
  LightFFSelf kNoMagnitude. The Light term is magnitude-proportional, D1 refused the 0, the item was never selected
  (NOT BUILT). Self Candlelight was dead the same way. Script rows score the MGEF aiScore (+0x14C), not cost.
- Change: `core/CastClassify` captures what the engine keyed during the 0x0C call and proves the zero from the row terms
  (model verified per runtime at install against the live table and code bytes, no new address). `core/EquipPreference`
  OnScore lifts an explained exact-0 for a ch.8b driven form (D5 still applies) and floors the no-rival target at
  `kEquipPrefStepAbs`. Logs `[ch.8b zero]`, heartbeat counters. Default ON (rides `[AiCastSeats] EnableScoreSteer`, 1). No ABI change.
- Re-cast bound: Light and Script casters carry the kTarget AlreadyApplied bound in their 0x06 (`core/CastSeats.cpp`);
  a Script effect that leaves no active effect (instant / zero duration) has nothing to bound it. That re-cast (review
  SEV-4) is handled MFO-side (one cast per claim release), no Harbinger change.
- 2026-10-28 (marth: "we raise what the gambit asks for regardless of class"): the lift also explains a STYLE zero, a
  claimed spell whose controller's combat style gives its category a 0 multiplier (Auri, "Cause 2" above). Logged as term
  style, its own heartbeat counter. Class gating is MFO's gambit availability. Field run must show
  Light built > 0, fired > 0, one cast per applied window. If built but never fired: the lookalike stand-in is next (marth Q3).
- Not field-tested. MFO adoption is a separate MFO round (remove the D2 Light diversion, the Script refusal).

## HEAD OF WORK 2026-10-27 -- ATTACK-SELECTION PROBE (combat-behaviour facet design pass), branch `feat/apmf-attack-select-probe`, NOT merged

- ClickUp 86e3bw775 (design pass; the design itself is a ClickUp comment on the task). Principle 5 before any seat:
  `[Probe] bAttackSelect` (default 0, `core/AttackSelectProbe`) logs per combatant (`iAttackSelectScope` 0 = followers,
  1 = everyone) the hand / bash context the combat tree builds (ATTACK_TYPE + gathered pool), the attack / bash / block /
  ranged / cast leaf it enters and whether it started, and the attack entry the engine's pick left on the actor.
- Two new observe-only seats (slot 0x02 of the melee / block CreateContextNode2 vtables, rows CtxNode.Melee /
  CtxNode.Block, verified 1.6.1170 / 1.5.97 / 1.7.104); the leaf half rides ch.7's act() thunk (`ActThunk` now wraps
  `ActThunkBody`). No ABI, co-save, deny or verdict change. Not field-tested.

## HEAD OF WORK 2026-10-26 -- GATE PROBES + NAMED PROXY, branch `fix/apmf-gate-probe-proxy-name`, NOT merged

- Field (MFO `_evidence/2026-10-26d-lorerim-c2254c0/APMF.log`, OOC substrate casts FIRE 5/6): the 17:53:50 window
  closed `tree-outside-gate` with "Combat Parallel entered 0" / "ForLeaf early returns 0"; the proxy spell was nameless
  (MFO "CAST (unnamed)", generic active-effect text).
- **Probes (PASSIVE, no verdict change):** `[substrate] GATE UNRESOLVED act` (ActionGate `ProbeUnresolvedAct`, first
  unresolved substrate-node act() per window: node, master_controller, both raw attackerHandle reads, thread) and
  `[substrate] CAST BUILT` (CombatSubstrate `NoteCastBuilt`, first build per window: controller, attacker handle, the
  holder's live combatController SAME / DIFFERENT, inside / outside the gate, thread).
- **Proxy identity:** `castproxy::Configure` copies `fullName` and `menuDispObject` on every Configure; `ResetAll`
  nulls the borrowed `menuDispObject`. The equip slot stays the factory's EitherHand (review F1 of 6ea134d). Keywords
  deferred (APMF-B206). The mint line prints name / factory slot / MDOB.
- No ABI, co-save, seat, INI or address change. Not field-tested.

## HEAD OF WORK 2026-10-26 -- CH.19 KEEPS CONTROL (DONE restarts + the failure hold), branch `fix/apmf-ch19-keep-control`, NOT merged

- marth: "Still some issues with maintaining control." Field: LoreRim v2.7.2 deck log 2026-10-26 (MFO
  `_evidence/2026-10-26a-lorerim-v272/APMF.log`): Sven / Auri DONE-WHILE-WALKING at 222-269u of a moving vendor
  stood until the 120 s net; Sven's BLOCKED and STUCK ends released the offer and his own follow package ran until
  MFO re-pointed.
- **Fix A, DONE-WHILE-WALKING restarts:** a ref leg (flagged cross-cell or not) whose own package the engine ended
  outside the radius is re-issued on a FRESH slot on the next poll that still fails the arrival test
  (`RestartAfterDone` -> `StartOnFreshSlot`, the fresh-slot re-point body, extracted from `ComposeLeg`), at most
  `kDoneRestartMax` = 3 per client-composed leg (`Leg::doneRestarts`, reset by `ComposeLeg` only); then STUCK at
  once with the DONE text. A client Repoint of a leg marked DONE-while-walking also takes the fresh slot.
- **Fix B, the failure hold:** BLOCKED and STUCK go to `HoldAfterFailure` (state still `kLeg_Blocked` /
  `kLeg_StuckTimeout`, `held` + `heldFailed`, offer and slot KEPT) instead of `EndLeg`; Poll skips it in every
  detector; a Repoint (same destination included) takes the fresh slot; only Release drops the offer and sends
  ch.9's release nudge. A DONE leg stands (HoldAtCell's disassembly note); a BLOCKED one stays on the travel
  package but is not a stand-still (it resumes the walk when the engine leaves Movement Blocked): a client that
  wants him still claims ch.1. API-REFERENCE `#kintent-travel-failure-hold`; MAP ch.19 What breaks (6c).
- Review round 1 of 42b0e2b (tier 3): F1 a restart only OUTSIDE the radius (not on a cross-cell kWait); F2 a
  restart only when the destination MOVED at least `dist - radius` since the leg started (`Leg::destPosAtStart`),
  else STUCK at once ("destination static"); the DONE line adds XY distance, dz and how far the destination moved;
  F3 `APMF_API.h` `TravelLegState` / `kLeg_StuckTimeout` comments updated (COMMENT ONLY: MFO must mirror the
  bytes). Backlog APMF-B197 (slot pressure), B198, B199.
- No ABI, co-save, seat, INI or address change. Not field-tested.

## HEAD OF WORK 2026-10-25 -- CH.19 CROSS CELLS (ABI v30 kTravel_CrossCells), branch `feat/apmf-ch19-cross-cells`, NOT merged

- marth: "So harbingers moveto's need to navigate doorways natively" / "Moveto using harbinger will have a flag for
  cell crossing." MFO's town errands walk to a shop's vendor NPC (MFO `native/apmf/ErrandClaims.cpp` holds the bit
  pending, `kCrossCellsAbi = 0`).
- **ABI v30:** `kTravel_CrossCells = 1u << 5`, no slot (the interface stays `APMF_API_v29`). On a FORM ref leg:
  arrival = the destination's current parent cell (interior) / same worldspace (exterior) AND the radius; an
  unloaded outdoor destination (cell not attached, no 3D) is waited for; arrival HOLDS like a cell leg. Without the
  flag nothing changes. MAP.md ch.19 What breaks (6b).
- v30 had been named for the per-item equip deny (86e3t8w23): that moves to v31. MFO must mirror the header
  byte-identically, set `kCrossCellsAbi = 30` and drop its local constant.
- No co-save, seat, INI or address change. Not field-tested.
## HEAD OF WORK 2026-10-25 -- CLIENT FACET PRIORITY QUERY (ABI v29 GetClientFacetPriority), branch `feat/apmf-facet-state-query`, NOT merged

- ClickUp 1dfcuabbh1e. marth: "Weapon, or outfit equipping being disabled(0) in harbinger, also informs MFO so that
  better equipment that is looted is still green for selling."
- **ABI v29:** `ClientFacet` (0..9, the `sources::Facet` numbering), `kFacetPriorityUnknown` (-1), `APMF_API_v29 :
  APMF_API_v28` + `GetClientFacetPriority(facet)` -> the CALLING client's priority 0..100 (0 = off). Attributed from
  the slot's `_ReturnAddress()` like a claim; read-only (`sources::CallerPriority`, no registration). Any thread.
- v29 had been named for the per-item equip deny (86e3t8w23): that moves to v30. MFO must mirror the header
  byte-identically (branch `feat/mfo-equip-off-sellable`).
- No co-save, seat, INI or behaviour change. Not field-tested.
## HEAD OF WORK 2026-10-25 -- OOC SUBSTRATE REACHES ITS CAST (the Movement half HELD, the TTL from the tree's start), branch `fix/apmf-ooc-substrate`, NOT merged

- **Field (2026-10-20, LoreRim town run 2, MFO `_evidence/2026-10-20b-lorerim-town-run2/`):** five Auri windows (Oakflesh on
  Self, AUTO BENEFICIAL): OPEN, CAST CLAIMED, HANDS stowed, entry on the anchor, then `EQUIP window end ... did NOT reach the
  hand ... Action resource let through 0, EquipSpell let through 0; the Action branch never ran`. No cast ever fired.
- **Cause 1 (VERIFIED, fixed): the failed Movement half killed the Action half.** The combat tree's root is the Parallel
  "Combat Parallel" {Movement Link, Action Link} (AE 47531); the Movement tree's root is a second Parallel, "Movement Parallel"
  (AE 49436). A Parallel's update (AE 47425, SE 46169, 1.7.104 0x870380) fails itself when a child thread finishes failed and
  interrupts every other child. The allow-list force-failed CheckUnreachableTarget and AcquireResource<2> "Movement" (82 each,
  window 1): the Movement Parallel failed, the Combat Parallel failed and interrupted Action every frame. **Fix:**
  `core/ActionGate.cpp` THE MOVEMENT HOLD (see MAP.md): for a held holder "Movement Parallel" is entered as an EMPTY Parallel
  (its own data push, AE 47532 / SE 46278 / 1.7.104 raw 0x874BC0, never its Enter) and kept RUNNING by a new slot-0x04 seat on
  the Parallel vtable; released through SetFailed + Ascend when the hold no longer stands (one tree restart). pop / interrupt /
  save / load stay the Parallel's own. `[CombatSubstrate] bSubstrateMovementHold` (1); a hold that did not arm refuses the
  substrate.
- **Cause 2 (CORRECTED, not a substrate input): every spell scored 0.000.** The spell score is
  `CombatController+0x38` (the live combat style) `generalData.magicScoreMult` (+0x30) times the CombatMagicItemData effect sum
  (AE CalculateScore 0x819AA0 -> 0x819C10; a lookup miss gives -1, not 0). All 33 of Auri's spells, heals and self buffs
  included, were exactly 0, so the common factor is her controller's combat style giving magic no weight. The substrate
  zeroes no score input. In a real fight MFO swaps that controller style to its cast style for a cast gambit; under a
  substrate MFO applies none ("no combat style"). **Not fixed here** (SUPERSEDED 2026-10-28: the explained-zero lift on `feat/apmf-explained-zero-lift` lifts a claim's style zero; at the time: no Harbinger score is invented: D1 stands, "never lift
  what the engine scored 0"). Passive proof: `[substrate] 0x<f> CLAIM SCORE: the engine scored the claimed spell ... (combat
  style 0x<cs> magicScoreMult <m>)` once per window (`core/AiCastSeats.cpp` -> `combatsubstrate::NoteClaimScore`). Needs MFO
  (cast stance style while its substrate cast claim stands) or a marth ruling; see the MFO follow-up below.
- **Cause 3 (VERIFIED, fixed): the tree started 2.7-5.1 s into a 6 s TTL.** Measured open -> first tree node: 2698 / 3283 /
  3292 / 5043 / 3331 ms (each 0.2-2.5 s after the engine's first reset of the ignoring-combat bit). **Fix:** the TTL runs from
  the tree's first node (`ForLeaf` stamps it; `[substrate] 0x<f> TREE STARTED +<ms> ms after the open`), with a 10 s start floor
  before it (`kTreeStartWaitMs`, twice the longest start); the bark-deny timers cover floor + TTL + 2 s. **But** MFO's own cast
  claim TTL (`kHealCastTtlMs` = 6000, from filing) still ends windows ("claim ended") at +6 s: MFO follow-up.
- **Cause 4 (MFO, documented only):** MFO's 17 s backstop (`native/apmf/Substrate.cpp` `kBackstop`) is wall-clock and expires
  during a menu pause, and it must now cover floor + TTL (up to 10 + 15 s) + MFO's close grace.
- **MFO follow-up (not this repo):** (1) the backstop pause-aware (count only unpaused game time, as Harbinger's R5 F-5 re-pick
  wait does) and at least 10 s + the substrate TTL clamp (15 s) + kCloseGrace (2.5 s) = 27.5 s; (2) the substrate road's cast
  claim `ttlMs` = `kCastMaxTtlMs` (15 s, ch.8b's cap; the start floor + the substrate TTL can reach 16 s at the INI default);
  (3) cause 2: while its substrate cast claim stands, give the holder's controller the cast stance style MFO uses for a cast
  gambit in a real fight (or marth rules otherwise); (4) only then flip `bSubstrateCasts` ON by default.
- Field check: `[substrate] MOVEMENT HOLD armed` at load; per window `MOVEMENT HELD`, `TREE STARTED +<ms>`, `EQUIP allowed`,
  `CLAIM SCORE`, `EQUIP window end ... REACHED the hand`, `RELEASING 0x<form>` (0x0B, the release request), the census `VERDICT: FIRED`
  with `anim SpellFire` >= 1, `CLOSE reason=fired`, the `WINDOW` line with `Combat Parallel entered 1 time(s)` and
  `closed by the TESSpellCastEvent`, and the `LEAF GATE` line (fix/apmf-substrate-release-close, APMF-B93: a
  `RELEASED-UNCONFIRMED`, `FIRED-NOT-RELEASED` or `TREE OUTSIDE THE GATE` warning is a failed window).

## HEAD OF WORK 2026-10-21 -- ch.19 LIVE RE-POINT RUNS ON A FRESH SLOT (+ DONE-WHILE-WALKING, [obs] wording), branch `fix/apmf-repoint-fresh-slot`, NOT merged

- **Field:** MFO re-pointed a LIVE, not-held ch.19 ref leg to a new destination. The in-place branch rewrote package
  0xFE0B1800's Location and re-nudged ch.9, but the engine keeps a current package in its DONE procedure when evaluation
  selects the same package (HoldAtCell's note, 1.6.1170 0x6D934C early-out), so the follower stood still until the 120 s
  STUCK net.
- **Fix (`channels/Travel.cpp` only, plus the two files below):** `Leg::destChanged` is set by `OnOwnerChanged` when a Repoint
  names a different destination (form id, kind, or point). `ComposeLeg` then runs a live leg whose destination changed on a
  FRESH slot, held or not (never the slot whose package the actor is running now, `AcquireSlot(actor, currentPackage)`; `StartLeg` files the new ch.9 offer first, then `DropOfferAndFreeSlot` of the old one: claim count
  1 -> 2 -> 1, never 0). No free slot / offer refused -> `kLeg_Failed` loudly, old offer released, no fallback (exactly the held
  path). A same-destination Repoint keeps the in-place path.
- **Passive diagnostic:** an `OnPackageEnd` sink (`PackageEndSink`, `TESPackageEvent` defined locally from the disassembly:
  actor ptr +0, package FormID +8, type +0xC, 0 = start / 1 = end / 2 = change; verified on all three builds) stamps the end of a
  slot package; `Poll` logs `[travel-leg] DONE-WHILE-WALKING <dist>` once per leg when the leg's own package ended while the
  actor is outside the radius, and the STUCK end then says "our package is current and DONE at the old destination". No new seat,
  no raw AIProcess offset, behaviour unchanged. A package REPLACED by evaluation sends type 2 (Change), not End, so a stamp
  means the slot package really ended; the STUCK text says "current and DONE" only if it is still the actor's current package,
  else it states the facts (package ended, distance, current package). A type-0 Start clears the stamp.
- **[obs] wording (`core/ControlMap.cpp`, `core/ControlMap.h`):** "PACKAGE CHANGED!!"/"PACKAGE STABLE" compared with the CAPTURE
  package, not the previous sample. Now `differs-from-capture(0xID)` / `same-as-capture`, plus a real per-sample flag
  `first-sample` / `unchanged` / `CHANGED-since-last-sample` (`NpcCtl::obsLastPkg`, a second reader-mutated logging atomic).
- Field check: re-point a walking follower to a new ref: `[travel-leg] ... a LIVE leg re-pointed to a different destination --
  the new leg runs on slot N (old slot M released ...)`, and the follower keeps walking.

## HEAD OF WORK 2026-10-20 -- ch.19 CELL HOLD (a client's travel claim holds through arrival and unload), branch `feat/apmf-ch19-cell-hold`, NOT merged

Field 2026-10-20 (LoreRim, Markarth; agentlogs/diag-town-doors.md, MFO `_evidence/2026-10-20-lorerim-markarth-doors/`):
MFO town errands sent followers to an inn; each walked through the load door and came straight back out. RC1: `Poll`
ended the leg `kLeg_ActorGone` on `!Is3DLoaded()` before the cell-arrival test (entering an interior the player is not
in unloads the actor at once). RC2: every `EndLeg`, Arrived included, dropped the ch.9 offer, and ch.9's release nudge
re-selected the follow / SFF package ~70 ms later. marth 2026-10-20: "mfo claims need to hold for the duration of the
mfo event."
- **`channels/Travel.cpp` only.** A cell arrival goes to `HoldAtCell` (records `kLeg_Arrived`, KEEPS the offer and
  slot until the client releases or re-points). An unloaded living actor whose handle resolves is no longer ActorGone
  on any leg (BLOCKED / gait reads skipped while unloaded, the stuck net still runs). A held leg re-pointed starts on a
  FRESH slot (new offer first, held offer released in the same Drain). Reference legs still end on arrival.
- **Engine proof (disassembly, no new address):** a package whose procedure reaches DONE (0x36) stays current, fires
  OnPackageEnd once (kPackageDoneOnce, AIProcess+0x136 bit 0x20), and an evaluation that selects the same package does
  not restart it (1.6.1170 0x6D6FC0 / 0x6EAB50 / 0x6DA270; the DONE branch also read on 1.5.97 and 1.7.104). Notes at
  `HoldAtCell`.
- **Docs:** FACETS ch.19 Key Concepts 11a / 11b + Table 20 + Lifetime, INVARIANTS #3 ("A client's offer HOLDS"), MAP
  ch.19 row + What breaks (6a). No ABI change (`kLeg_Arrived` keeps its value, its meaning for a CELL leg widens).
- **Found, not changed (other files):** ch.24 `CombatApproach.cpp` `Poll` still RELEASES its claim when the actor's 3D
  unloads. The ControlMap unload sweep releases claims only when the actor's handle stops resolving (never on a 3D
  unload; the field log shows the handle still valid after the inn door).
- Field check: a follower sent to an interior cell shows `[travel-leg] ... actor UNLOADED ... the leg continues`, then
  `ARRIVED ... HOLDING`, no release nudge, and stays inside until MFO releases the claim.
## HEAD OF WORK 2026-10-20 -- ch.15 WEAPON STAND-DOWN (APMF-B177/B178/B180), branch `feat/apmf-weapon-standdown`, NOT merged

- marth's ruling on APMF-B177: while the claimed weapon W is NOT carried, the ch.15 weapon rule STANDS DOWN for that
  claim, with one loud line per claim (`[ch.15 0x0F] ... STAND-DOWN`; `carried again` when it returns).
- "Carried" = W in the controller's own `CombatInventory::inventoryItems[0..6]`, scanned at the evaluate's 0x0F sites
  only; layout measured identical on 1.6.1170 / 1.5.97 / 1.7.104 (inventory +0x10, arrays +0x08, 7 x 0x18) plus a
  runtime `parentController` cross-check. No new address row, no INI key.
- B180: the shape-cache lock is inside a try. B178: audit row 15 residual (a) states the measured <= 1.0 s window.
  B179 (explicit hand through `ival`) stays open.

## HEAD OF WORK 2026-10-20 -- ch.15 WEAPON ADMISSION (open gap 1 / row 15, ClickUp 86e394134), branch `feat/apmf-weapon-admission`, NOT merged

- **Finding (disassembly, 1.6.1170 + 1.5.97):** the weapon CONTEXT-node seat the audit named cannot close the gap. The
  combat tree's Melee/Ranged sequence runs "Equip weapon" (the EquipObject / EquipRangedWeapon leaf, AE 48124 / 48126,
  SE 46955 / 46957 -> `EquipObject`) BEFORE the "Melee Context" node, which wraps only the attacks. A context deny would
  have cost attacks and let the swap through. Audit row 15 / gap 1 corrected with the trace.
- **Built:** a ch.15 rule at the EXISTING 0x0F seat (`core/HandBlock.cpp` `Ch15Refuses`, run after the hand block and
  before ch.17's step): while a `kIntent_Equipment` claim names weapon W, another weapon / shield / torch competing for
  a hand W holds is not selected; W and the other hand are untouched. Hands from W (no ABI change, `ival` stays
  reserved): 2H / bow / crossbow both; one-hander the hand it is worn in, else right; shield / torch left. The claimed
  form's shape is resolved on the game thread by `channels/Equipment.cpp` (Engage + OnOwnerChanged). No new seat, no new
  address row, VerifiedAddresses unchanged.
- **INI:** `[HandBlock] bEquipmentWeaponAdmission=1`, `bEquipmentWeaponObserveOnly=0`.
- **Left out:** the AcquireWeapon pick-up subtree (vtables not rows; a new seat). Audit row 15 residuals (a)-(d).
- **Field check:** a follower with an MFO weapon-order claim keeps that weapon in combat: `[ch.15 0x0F] ... -> NO`
  for rivals, `ADMIT (the claimed weapon)`, `UNTOUCHED` for the free hand; attacks continue. Over-suppression signal:
  `[ch.15 0x0F] ... the claimed weapon itself was NOT offered` (once per actor, hand, claim). Run with
  `bEquipmentWeaponObserveOnly=1` first if in doubt.

## HEAD OF WORK 2026-10-20 -- TORCH SEAT (ch.17 owns the torch, ClickUp 86e3qmmed H1), branch `feat/apmf-torch-seat`, NOT merged

Field 2026-10-18: a seated follower's declared torch was stowed every ~1 s with no Harbinger line (the engine's torch
updater, AE 39948, stows it while sitting, and unequips are not seated; agentlogs/diag-torch.md). marth 2026-10-20:
"1 is fine, but it still violates harbinger blocking every other source when its claim is open."
- **Seat:** `core/TorchSeat.cpp`, write_call<5> on the updater's only call (AE 39637+0x8B1 / SE 38606+0x798 / 1.7.104
  0x704C70+0x8B1). For an actor whose winning ch.17 claim owns Light (owned, not denied, declared, outranking Engine on
  EquipWeapon, not observe-only) the updater is SKIPPED: the stow and the light evaluator are both denied. Harbinger
  equips nothing there. With no claim owning Light the engine's torch logic is untouched; on a ch.17-claimed actor its
  stow is now logged (`engine torch updater UNEQUIPPED`, rate-capped). INVARIANTS #17a amended (a second call-site seat).
- **Rows:** `TorchSeat.UpdateTorch`, `TorchSeat.Site.AiUpdate`, verified on 1.6.1170 / 1.5.97 / 1.7.104 (1.7.104 through
  the MIT id table, which carries 39637 and 39948; no raw row). The baseline regeneration was byte-identical first.
- **INI:** `[EquipAuthority] bTorchDeny=1`. **Log label:** the sink's `path=AiCommand` for 39948 / 38902 is now
  `path=TorchUpdate`.
- **MFO side (not here):** own `kEquipCat_Light` only while the torch rule holds, never declare a torch while seated,
  sleeping or in furniture.
- Field check: a follower whose torch rule holds keeps the torch while walking at night (`[apmf][torch] ... DENIED`
  once); when he sits, MFO stops owning Light and the engine stows it (an `UNEQUIPPED` line only if a ch.17 claim
  remains). No ABI or co-save change.

## HEAD OF WORK 2026-10-20 -- SUBSTRATE F-6 (the held holder keeps its package) + S2b, branch `feat/apmf-substrate-f6-override-deny`, NOT merged

marth 2026-10-20: "The combat packages movement is blocked and the regular ooc package that they had before remains
in charge via harbingers allow deny."
- **Finding (disassembly, 1.6.1170 / 1.5.97 / 1.7.104):** the package selector (AE 37172 / SE 36193 / 1.7.104
  0x670880) asks Character slot 0x49 FIRST and only then swaps its pick for `GetEnterCombatOverridePackage` (AE 24673
  / SE 24169: alias ECOR, then the NPC's ECOR list) when a combat controller exists. Harbinger's 0x49 seat cannot deny
  it. New seat: `channels/SubstratePackage.cpp`, `write_call<5>` at that call, "no override" for HELD holders only.
  Rows `Substrate.PackageSelector.CombatOverrideCall` / `Substrate.Npc.GetEnterCombatOverridePackage` (1.6.1170 /
  1.5.97) and two 1.7.104 raw rows (APMF idmap CSV) + a load-time E8 check.
- **S2b built, OFF by default** (writers of `AIProcess+0x139` remain after the deny: package restart AE 39434,
  procedure-tree node begin AE 29290): with the switch on, each held reset is written back and logged, to 15 s. It
  switches on after P6 and marth's go.
- **Review round (tier-3 "fix first"):** a real-combat drop of a holder whose window denied a swap re-picks the package
  (SEV-2); a refused override row refuses the substrate (INI 0 is the one by-name hole, logged per OPEN); the DENIED
  line says "pre-substrate package was"; SEV-5s in REVIEW-BACKLOG APMF-B163..B165. Merged origin/main `55d2697` (R5).
- INI `[CombatSubstrate] bSubstrateOverrideDeny=1`, `bSubstrateBitReassert=0` (Docs/INI-REFERENCE.md). Docs: INVARIANTS #0 (j) condition 3
  amendment, FACETS "Combat substrate", DENY-COMPLETENESS-AUDIT row 27 (package swap), MAP.
- Field run (Sven, dry run on): expect `combat-override package 0x00109124 DENIED -- pre-substrate package was 0x0005C84B`
  (or MFO's package) once per window, `package hold (close): ... STAYED IN CHARGE`, `MOVE ... proc+0x139=1` after the write for the
  window (S2b off: resets are counted, not undone), the body moving under the follow package.

## HEAD OF WORK 2026-10-20 -- COMBAT SUBSTRATE ON 1.7.104 (ch.27 no longer refused there), branch `feat/apmf-substrate-1-7-104`, NOT merged

marth 2026-10-19 Q4: "substrate unavailable while Harbinger present shouldn't happen". The substrate refused 1.7.104
because eight AE ids it rests on have no row in the fork's MIT id table (a RELOCATION_ID miss is FATAL there).
- **Ten raw-RVA rows** (spec `raw_rvas` + `tools/verified_addresses/idmap-1.7.104-apmf.csv`, labels `....1_7_104`; the
  1.6.1170 / 1.5.97 tables are unchanged, the baseline regeneration was byte-identical first): RemoveTarget 0x818BD0;
  the hold's UpdateTargetDetection 0x819EF0 and its two call sites 0x818025 / 0x821E23; the music deny's four sites
  0x8185A0 / 0x8185DD / 0x8187AC / 0x852FD9; the BSMusicManager and MenuTopicManager reader sites 0x65454F / 0xA46267.
  Every function is instruction-identical to its 1.6.1170 twin at the same offsets (`Docs/VERIFIED-ADDRESSES.md`
  "Combat substrate on 1.7.104" has the per-row proof).
- **Code:** the hold (StopCombat 0xE5 + knowledge seats), the substrate Install (RemoveTarget, music deny, the two
  singletons proven through their readers), the anchor join guard (AE offset +0x23; StartCombat identical) and the
  spell-equip path now take the normal self-check path on 1.7.104. A raw row has no runtime byte check, so on 1.7.104
  the code re-reads the E8 targets, the two `cmp [reg+0x15C]` encodings and the readers' RIP displacements.
- **Stale, not touched (byte-shared):** `APMF_API.h`'s `IsSubstrateAvailable` comment still says "exactly 1.6.1170 or
  1.5.97". It needs a mirrored MFO + APMF comment edit.
- No ABI or co-save change. No 1.7.104 install exists: nothing here is field-proven on 1.7.104.

## HEAD OF WORK 2026-10-19 -- PLACE FACET (kIntent_Place, ABI v28 GetPlaceState), branch `feat/apmf-place-facet`, NOT merged

MFO town phase 2: an off-screen errand follower is "found at the counter" when the player walks in. marth: everything
is ported to Harbinger, so MFO never calls MoveTo itself.
- **Engine road (disassembly, 1.6.1170 / 1.5.97 / 1.7.104):** Papyrus `ObjectReference.MoveTo` only queues a VM task;
  its Run (AE 56101 / SE 55572) calls `TESObjectREFR::MoveTo_Impl` (AE 56626 0xA447F0 / SE 56227 0x9AE5C0 / 1.7.104
  0xA5D370). For a Character: `StopInteractingQuick(true)` then the actor relocation (AE 37313) with point, rot.z,
  cell, worldspace. Harbinger makes that one call on the game thread. New row `Place.TESObjectREFR.MoveTo`.
- **Shape:** a one-shot, never a claim (the position-cast shape), diverted in `ClientAPI` before the control map.
  Destination = a reference (+ offset) or an INTERIOR cell (+ point). Flags OnlyIfUnloaded / RefuseIfPlayerPresent
  (outdoors: refused when the destination is loaded, cell attached or reference with 3D) / SetYaw. INVARIANTS #0 (k)
  adopted (marth 2026-10-19). An interior read-back in another cell is Failed. A result stays until read once or 30 s. Refused when another client's ch.19 travel or ch.1 hold owns the actor. Position read back: Placed, else
  Failed (never reported as placed). `GetPlaceState` (APMF_API_v28, any thread). No INI key. Switches nothing on.
- **ABI v28** took the number the per-item equip deny (86e3t8w23) had: that moves to v29. MFO must mirror the header
  byte-identically (md5 in the branch report).
- Field run: a follower sent off-screen and placed at a reference in an unloaded interior; expect `[place] <h>
  queued` then `PLACED ... (was unloaded ...)`. A `FAILED` (position did not take) or a `CellDiffers` note is the
  finding to bring back.
## HEAD OF WORK 2026-10-19 -- SUBSTRATE SPELL EQUIP (the engine's own AI equips the claimed spell), branch `feat/apmf-substrate-equip`, NOT merged

MFO S3 tier-3 review F1 (SEV-2): a substrate holder with a ch.8b cast claim had nothing that puts the spell in hand,
and marth ruled MFO does not equip. Research (disassembly, both runtimes; `channels/SubstrateEquip.cpp` header):
the tree reaches a cast ONLY through its Action branch (Repeat > `Acquire Action Resource` > per-slot EquipContext >
ActionEquipmentSelector > Magic Sequence = [EquipSpell, Magic Link] > the cast leaves), and the allow-list denied
every `AcquireResource<2>`, the "Action" one at the head of that branch, so no substrate cast was reachable at all.
- **Allowed while a DRIVING cast claim stands:** `CombatBehaviorEquipSpell` and the "Action" instance of
  `CombatBehaviorAcquireResource<2>` (node+0x28 resource name; its "Movement" twin stays denied). The leaf equips the
  equip context's item into its own hand; the 0x0F seats (EquipGate per hand, HandBlock) already admit only the
  claim's driven form on the claimed hand and nothing on the floored hand. No Harbinger equip call, no new id or seat.
- **Logs:** `[substrate] 0x<f> EQUIP allowed: <node> for claimed spell 0x<s> hand <L/R>` once per node per window;
  `EQUIP window end (...): ... REACHED the hand at +<ms>` or a WARN `did NOT reach the hand`.
- `[CombatSubstrate] bSubstrateEquip` (1). APMF-B99 traced (no function node gates or performs the equip).
- **Round 2 (tier-3 review of a0112b24, fix-first):** F1/F2 (marth: "Harbinger sheathes/stows first" / "Harbinger
  restores it"): a client substrate stows every weapon, shield and torch from both hands before the entry (queued
  UnequipObject, ch.17's road) and restores the same ExtraUniqueID copies at close / drop once no claim holds the
  hand (`HANDS stowed` / `HANDS restored` / `HANDS restore FAILED`). F3: Open also needs the Cast facet outranked
  and the 0x0F deny-complete refusal, the hand-claim block and the equip sink standing. Backlog APMF-B141..B144.
- **Closing round (re-check of 1f99de2b):** the spell equip runs only on a per-slot `kStEquipOk` bit a CLIENT Open
  sets after StowSettled (a dry-run takeover runs the checks + stow + wait in place first); StowSettled is generic (no
  weapon / shield / torch in either hand). Backlog APMF-B145..B147.
- Next: the MFO S3 field run (a client cast claim + substrate) must show `EQUIP allowed`, `REACHED the hand` and the
  census FIRED line. Tier-3 review pending.

## HEAD OF WORK 2026-10-19 -- SEV-1 ANCHOR LEAK (a non-holder fought the substrate anchor), branch `fix/apmf-anchor-leak`, NOT merged

Field, LoreRim 2026-10-19 14:28 (evidence `_evidence/2026-10-19b-lorerim-town-census/`): a teleport put Sven, NOT a
holder, beside Auri, a dry-run holder; 2.8 s later he was in real combat with the anchor as his only target (music,
battleaxe drawn, swings, townsfolk reacting) with 0 anchor-target refusals. Auri's CLOSE stopped only Auri.
- **The route closed at its source:** a NULL-target `StartCombat` with a group skips the target check and joins the
  group, taking its targets (AE caller `0x71C2DD` / SE `0x68848E`; best-supported, not proven to have run). ch.22's
  slot-0x99 stub is widened to hand the thunk rsi / rbp at StartCombat's self check; `channels/AnchorGuard.cpp`
  refuses that join into a substrate group by a non-holder. New row `AnchorGuard.StartCombat.TargetGroupRegs`
  (1.6.1170 / 1.5.97; 1.7.104 since 2026-10-20, see the 1.7.104 entry above). `[CombatSubstrate] bSubstrateJoinGuard` (1).
- **Route-independent sweep:** every frame while a substrate is live + 10 s, a non-holder that targets the anchor or
  whose group lists it gets an `ANCHOR LEAK` ERROR line, the anchor out of its group (only when no holder shares it)
  and the ranked StopCombat when nothing else is left. CLOSE runs it on the holder's group members.
- **Passive:** `[substrate] ENTRY StartCombat` trace (`bSubstrateEntryTrace`, 1 while testing: caller, target,
  group per StartCombat while a substrate is live); the census now includes non-holder teammates, a
  target-is-anchor field and stays open while anyone targets the anchor. Future work: a dialogue-topic sink.
- Field retest: the dry run with a teleport beside a holder; expect `ENTRY` lines naming the road, then either
  `NULL-TARGET GROUP JOIN REFUSED` or `ANCHOR LEAK` (a road the seat does not know: report it).
- Pre-release: `bSubstrateEntryTrace` -> 0 in `APMF.ini` AND the code default in `channels/AnchorGuard.cpp`
  `InstallSeat` before a release cut.

## HEAD OF WORK 2026-10-19 -- SUBSTRATE ROUND R1 (ABI v27 IsSubstrateAvailable + passive P6 / panic probes), branch `feat/apmf-substrate-r1-probes`, NOT merged

Plan: `_evidence/2026-10-18-designs/SUBSTRATE-TO-OOC-PLAN.md` round R1.
- **ABI v27:** `APMF_API_v27::IsSubstrateAvailable()` = `combatsubstrate::Installed()` (INI on, exactly 1.6.1170 /
  1.5.97, every seat and row, the APMF.esl records), any thread. MFO's OOC client (S3) needs it to tell "absent" (a
  declared degrade) from "this open refused". v27 had been left free for the per-item equip deny (86e3t8w23): that
  moves to v28. MFO must mirror the header byte-identically.
- **Probes** (`channels/SubstrateProbe.cpp`, `[CombatSubstrate] bSubstrateProbes`, default 1): MOVE-BASELINE per window
  (1 s before a dry-run pick, open, 3 s after), the re-pick-not-run context, each OTHER ignoring-bit reset with its
  frame and package, the aggressor bit before / close / +1 s / +5 s, the hands-drawn time after the close. Passive.
- Next: the F2 field run carries these (with `bSubstrateDryRun=1`); no freeze fix and no deny in this round.

## HEAD OF WORK 2026-10-19 -- SUBSTRATE FIXES (music deny, music probe, ABI v26 GetSubstrateState), branch `fix/apmf-substrate-fixes`, NOT merged

ClickUp 86e3pu939. From the 2026-10-13 dry-run diagnosis and marth's field report ("The combat music predictably
started each time the follower icon showed combat on the GUI, cycling back to exploration as it ended") and ruling
(substrate combat is not combat, "It only exists to facilitate actions"):
- **Music probe:** every BSMusicManager track change logged while a substrate is open + 15 s tail; each group's
  FIRST decided music state (+0x15C) and who decided it (the old probe logged a max that was always 255 and only the
  last track sample).
- **Music deny:** a PURE-substrate group (all members live holders, all targets the anchor) gets +0x15C 0xFF -> 0
  once under its write lock; a real drop puts Harbinger's 0 back to 0xFF. Five new self-check rows (1.6.1170 and
  1.5.97; a failed row refuses the substrate); `[CombatSubstrate] bSubstrateMusicDeny` (default 1).
- **anchor-home log bug** (`stays for 0x00000000`) fixed: the line names the holder the placement pass picks.
- **ABI v26:** `APMF_API_v26::GetSubstrateState(actor)` (None / Held / Real / Anchor), any thread, lock-free.
  MFO's paired branch uses it so substrate-only combat is not party combat, HUD combat, combat style or claims.
- Tier-3 review of b1c78b2 (fix first): F1/F2/F4/F6 fixed by moving the deny and the put-back into the held engagement's detection seat (inside the engine's own locked group update; CombatGroup has no refcount) with a per-holder debt table; F3 (+0x15C is saved) handled at load; F5/F7 to REVIEW-BACKLOG APMF-B122/B123.
- Field retest: the dry run (`bSubstrateDryRun=1`) with the MFO pair deployed.

## HEAD OF WORK 2026-10-13 -- ch.17 ENFORCES EVERY DECLARED CATEGORY, branch `fix/apmf-equip-enforce-all`, NOT merged

ClickUp 86e3pyhxv. Deck 2026-10-13: Cicero and Jesper equipped shields MFO had DENIED, because `bEquipObserveOnly=1`
left every non-armor verdict `would-deny` (only plain armor was enforced by `bEquipEnforceArmor`), the combat AI
re-selected the denied shield after every left-hand cast, a worn denied item was never removed, and MFO's own direct
equip tied with its own claim and stood. marth's rulings (2026-10-13): "The default equip state should block all the
incorrect options"; a worn item in a denied category: "Yes, unequip it"; "Yes, a claim binds its owner"; and
"Harbingers denies and allows should now be engaged out of combat as well". No ABI change.
- **Enforce by default.** `bEquipObserveOnly` defaults to 0 (code and shipped INI). An INI that still says 1 is an
  explicit observe-only opt-in, logged once at load. `bEquipEnforceArmor` / `g_enforceArmor` retired (a stale key is
  logged once and ignored). `IsEquipAuthorityEnforced` = installed and not observe-only. The per-claim
  `kEquipAuth_ObserveOnly` bit is unchanged.
- **Selection-time refusal** (fixes the Sept enforced-run defect below: 114 bow / 18 shield refusals at
  `ret=877F1B`). The HandBlock `CheckShouldEquip` (0x0F) seat on Melee / Ranged / Shield / Torch / OneHandedBlock
  now also answers NO for a candidate the ch.17 declaration refuses. The verdict is ONE function,
  `equipsink::DeclaredSetVerdict`, used by the sink, this seat and the unequip. The seat's existing guards stand
  (exact build 1.6.1170 / 1.5.97 / 1.7.104, SeatVerified vtables, APMF-B36 F2 slot-value compare); re-disassembled
  this round: 1.6.1170 `0x817FC0` / evaluate `call [rax+0x78]` ret `0x813AF5` `test al,al; je skip`, 1.5.97
  `0x77DC90` / ret `0x779780` the same. It installs when `bHandClaimBlocksEquip=1` OR `bEquipAuthority=1`.
- **Unequip worn denied items.** The enforce pass (`channels/EquipAuthority.cpp UnequipDenied`, main thread,
  queued `UnequipObject`, no 3D reset) takes off every worn item whose category the claim DENIES, also when no set
  is declared. Logged per removal (`UNEQUIP`). This replaces the old "APMF never unequips" contract.
- **A claim binds its owner (ch.17 only).** The sink ranks a ch.17 refusal with `bindsOwner`: the claim's own
  client no longer ties with its claim, so its direct off-set or denied equip is refused
  (`deny (the claim binds its own client)`). The hand block, the force step and every other facet keep the tie.
- **Review round (Opus tier 3 on 93a7461, nothing above SEV-3) F1 + F2.** F1, marth: "The trade menu should allow
  the item to be traded, but the NPC should never equip it": an item in a DENIED category is refused from every
  route (player menu, Papyrus / console whatever `bEquipDenyScript` says, an unattributed caller ranked as
  Unattributed), still ranked by the sliders. The sink records the source of a denied-category equip it let
  stand, and the unequip (`equipsink::WornDeniedRefused`) strips only what the sink would refuse from that source
  (Engine when there is no record). Note: Papyrus / console rank as DirectCalls (75) above a client at 50, so by
  default a script equip of a denied item still stands. F2: `[equipauth 0x0F] ... hand: EVERY candidate ... was
  refused` warns once per actor, hand and claim when a hand has had only ch.17 refusals for 5 s at selection.
- **Out of combat.** No ch.17, sink, enforce-pass or hand-block code reads combat state. The 0x0F seat is combat-
  only by nature; out of combat the equip sink covers every equip path (OutfitApply, AddWornOutfit, AiCommand,
  RemoveItemReequip, InventoryReequip, QueuedApply, External such as MEO). The one path below the sink (38001 <-
  16073, re-applying persisted worn state at 3D load) restores, never chooses; the unequip on declaration clears it.
- `native/APMF_API.h` comments at ~:1670 and ~:1794 still say "APMF never unequips". The header is byte-shared with
  MFO (md5 parity), so the comment fix needs a paired MFO change. Not done in this APMF-only round.
- NOT field-run. Next: Opus review, then a deck cycle with MFO (watch `[equipauth 0x0F]`, `UNEQUIP`, and
  `deny (the claim binds its own client)` lines; MFO's Loadout restore of a displaced shield will now be refused).

## RELEASED 2026-10-12 -- v0.13.0 "Harbinger names who changes the AI"

Cut from main `f75182f` plus the stamp commit. Contents: 1b attribution (combat entry, approach, actions, cast facet priorities), unknown-source checkbox, Spectator seat, observe-only ActorValue seat, loaded plugin list. No ABI change (still v21, `native/APMF_API.h` unchanged since v0.12.0). Docs refreshed: CHANGELOG, README, HARBINGER-MENU (INI-REFERENCE already carried the new keys). Pair with MFO v2.4.0. Stamp commit `83bde85`, CI run 38265129678, tag `v0.13.0`, DLL sha256 `c97fa68f...`, zip sha256 `0b0184dc...`.

## RELEASED 2026-10-12 -- v0.12.0 "The controller, the menu and the cast guard"

Stamp commit `e638355`, CI run 38215918916, tag `v0.12.0`, DLL sha256 `d2ab78f1...`, zip sha256 `edbb0853...`. Cut from main `d7d1bf3` plus the release commit (CHANGELOG, README, `MinReleaseForAbi` 21 = 0.12.0). Contents: Harbinger controller Phase 1a
(source registry, `APMF_Sources.ini`, attribution, seat census, target restore, equip caller recovery), the SKSE Menu Framework page and its
layout pass, ch.25 CastGuard (ABI v21), APMF-B55/B57 rulings. Docs refreshed at this cut: `README.md`, `Docs/INTEGRATION.md` (controller
section; Cast guards already in), new `Docs/INI-REFERENCE.md` (APMF.ini keys, APMF_Sources.ini format) and `Docs/HARBINGER-MENU.md`.
Standing rule (marth 2026-10-12): every GitHub release updates the README and all relevant docs. Deploy as a pair with MFO v2.3.0.

## HEAD OF WORK 2026-10-12 -- ch.25 CAST GUARD (ABI v21), branch `feat/apmf-cast-lof-channel-bound`, NOT merged

MFO is moving its own cast-gate hooks under Harbinger (MFO `fix/mfo-gates-client-only` 020cf41: with Harbinger
present MFO installs no hook on Harbinger's seats). Two MFO behaviours had no request type; marth ruled to add them.
New `kIntent_CastGuard = 25` + `CastGuardFlags` (ABI v21, no struct, no slot): `kCastGuard_LineOfFire` holds an
OFFENSIVE cast while a friendly (not hostile to the caster; the player and teammates for a teammate caster) is in the
line of fire or the blast, measured every frame by Harbinger (`core/CastGuard`, positions + its own ray for
exposure); `kCastGuard_ChannelRight` / `Left` refuse the AI's own concentration spell on that hand unless the
client's live cast claim on that hand names it (MFO's Exact bound; instant caster untouched). Enforced at the seats
Harbinger already owns: CastGate 0x0A (hand casters: start, release, channel ticks -- RequestCastImpl and
StartCastImpl both call it, disassembled on all three builds) and CastSeats 0x06. Every refusal is attributed
(Engine on the Cast facet) and stands only while the client outranks Engine. No new hook, no new address row,
no co-save change. `APMF_API.h` stays at 2497 lines (v13..v16 history paragraphs folded, comments only). Ships
with an MFO change that mirrors the header byte-for-byte and files the claim (Docs/INTEGRATION.md "Cast
guards"). Agentlog `apmf-castgates.md`. Tier A; Opus review pending; FIELD-TEST PENDING.

## HEAD OF WORK 2026-10-11 -- HARBINGER CONTROLLER PHASE 1a, branch `feat/apmf-controller-1a`, NOT merged

Plan `_research/harbinger-controller-plan-2026-10-11.md` (marth's Q1-Q15). New `core/Sources` (source registry,
APMF_Sources.ini priorities 0-100, client identity from the calling DLL, the degrade rule, the seat census at
kDataLoaded / kPostLoadGame / kNewGame / 60 s), `core/HarbingerMenu` (SMF page), `core/PackageSources` (package
capture + OBSERVE-ONLY 0x4A scene probe). ch.20's 0xE4
observer is layer 0 of the target capture: attributes OVERWRITTEN, restores the pin at the outermost layer when
the claim outranks the named writer, re-hooks on top of a late installer. EquipSink attributes by stack scan
(UAPNG / EDS-NG interposers) and never denies an unattributed equip. No ABI change, no co-save change. One new
probe ([Harbinger] bSceneProbe, default 1) belongs on the pre-release checklist. Review round 1 (2026-10-11): detection probe removed (INVARIANTS #17), MFO-as-client priority, a
proven Harbinger layer between every pair of foreign 0xE4 hooks, restore through SetTarget, #0 (f) 4 amended. Tier A, Opus
review pending; FIELD-TEST PENDING (LoreRim, Aggro Management on in Ultra for one session).

## CUT 2026-10-07 -- v0.11.4 "Armor comes back after an outfit reset" (DRAFT release)

Stamp commit `6528859`, CI run 37570965799, tag `v0.11.4`. Zip `releases/v0.11.4/APMF-v0.11.4.zip`. DRAFT, marth publishes.
IsEquipAuthorityEnforced is true while armor is enforced, so MFO's not-worn re-send restores armor an outfit re-apply removed. FIELD-TEST PENDING.

## CUT 2026-10-07 -- v0.11.3 "Armor choices are enforced" (DRAFT release)

Stamp commit `9d825f4`, CI run 37568116543, tag `v0.11.3`. Zip `releases/v0.11.3/APMF-v0.11.3.zip`. DRAFT, marth publishes. New
`bEquipEnforceArmor` (default 1): armor verdicts enforced, weapons stay observe-only. FIELD-TEST PENDING.

## CUT 2026-10-07 -- v0.11.2 "Line of sight looks from the eyes" (DRAFT release)

Stamp commit `45e386c`, CI run 37561369030, tag `v0.11.2`. Zip `releases/v0.11.2/APMF-v0.11.2.zip` (sha256 `c16eeb66...`, DLL sha256
`cc8cbc9c...`). DRAFT, marth publishes. Own-LoS ray origin is the viewer's bound-box eye, not the foot-level slot origin. FIELD-TEST PENDING,
deploy as a pair with MFO v2.2.2. v0.11.1 draft is superseded.

## CUT 2026-10-07 -- v0.11.1 "Line of sight no longer sees false walls" (DRAFT release)

Stamp commit `514ada2`, CI run 37549228518, tag `v0.11.1`. Zip `releases/v0.11.1/APMF-v0.11.1.zip` (sha256 `5ca76494...`, DLL sha256
`080f4ee3...`). GitHub release is a DRAFT, marth publishes it. Own-LoS ray steps past the caster's and target's bodies and spell-passable
layers, pin pairs kept warm, OCCLUDED lines name the hit, backlog drain (APMF-B49 best-claim, B52). FIELD-TEST PENDING, deploy as a pair
with MFO v2.2.1.

## SHIPPED 2026-10-06 -- v0.11.0 "Animated casts for every spell, line of sight and combat approach"

Stamp commit `a34c25e`, CI run 37536701631, tag `v0.11.0`. Zip `releases/v0.11.0/APMF-v0.11.0.zip` (sha256 `a0103384...`, NOT uploaded
to Nexus yet, marth uploads). DLL sha256 `3928a3e4...`. Headline: ABI v18 (own line of sight, SenseActor), v19 (seats for buff, ward,
cloak, light, bound weapon, invisibility, summon, combat approach) and v20 (spells-only hand floor). `MinReleaseForAbi` 18/19/20 names
0.11.0. APMF-B67 F3/F4 drained at this cut. FIELD-TEST PENDING, deploy and test as a pair with MFO v2.2.0.

## SHIPPED 2026-10-05 -- v0.10.0 "Skyrim 1.7.104 support"

Stamp commit `714d4f2`, CI run 37379632348, tag `v0.10.0`. Zip `releases/v0.10.0/APMF-v0.10.0.zip` (sha256
`c177618f...`, NOT uploaded to Nexus yet, marth uploads). DLL sha256 `8d36faf2...`. Headline: Harbinger opens on 1.7.104
(202/202 verified rows, id table built into the DLL), refuses unservable claims at once, exact-version gates on every
hook. Nexus kit (description + changelog bbcode) is in `releases/v0.10.0/`. Deployed to LoreRim on this machine. FIELD-TEST
PENDING on 1.7.104: nobody has run it there yet. Deploy and test as a pair with MFO v2.1.0.

## SHIPPED 2026-10-01 -- v0.9.11 "Every healing spell can be cast with its animation"

Commit `d9ff0ef`, CI run 36880184203, tag `v0.9.11` pushed. Zip `releases/v0.9.11/APMF-v0.9.11.zip`. APMF.dll deployed
to the Deck (ESL unchanged, the Deck's APMF.ini left as is). Headline: a claimed heal the engine does not class as
Restore (e.g. PeakValueModifier, Mysticism's Close Greater Wounds) is served by the engine's own Restore-Health row
at seat 0. **FIELD-TEST PENDING**, deploy and test as a pair with MFO v2.0.16.

## PRE-RELEASE CHECKLIST -- field-test probes that must go back to 0 before a release cut

DONE for v0.9.10 (2026-09-29): both keys are 0 in the shipped `APMF.ini` and in every code default
(`channels/Travel.cpp` bGateProbe2, `core/ActionGate.cpp` + `core/AiCastSeats.cpp` bRangedSelect). A new field
cycle that sets either to 1 re-opens this list. `[AiCastSeats] EnableWeaponScoreProbe` (default 1) is not on this
list and was left as it is. `[Idle] bIdleConfirm` is a feature, not a probe.

- `[Probe] bRangedSelect` -> 0 in `APMF.ini` AND the code default in `core/ActionGate.cpp` `RangedProbeInstall`
  and `core/AiCastSeats.cpp` `Install` (both read the key with default 1 during the field cycle).
- `[Travel] bGateProbe2` -> 0 in `APMF.ini` (see its HEAD OF WORK entry below).
- `[CombatSubstrate] bSubstrateEntryTrace` -> 0 in `APMF.ini` AND the code default in `channels/AnchorGuard.cpp`
  `InstallSeat` (default 1 for the anchor-leak field cycle, 2026-10-19).
- `[Probe] bRestoreCensus` -> 0 in `APMF.ini` AND the code default in `core/RestoreCensus.cpp` `Poll`
  (reads the key with default 1 during the field cycle). See the ANIMATED HEALS head of work below.
- `[Harbinger] bSceneProbe` -> 0 in `APMF.ini` AND the code default in `core/PackageSources.cpp` `Install`
  (default 1 for the Harbinger 1a field cycle), unless the probe has graduated into a seat by then. See the HARBINGER 1a head of work above.

## HEAD OF WORK 2026-10-06 -- SPELLS-ONLY FLOOR (ABI v20), branch `fix/apmf-floor-spells-only`, NOT merged

Field 2026-10-06 (SEV-2 regression of the hand-claim block below, merged in 42758a7): MFO floors the idle hand
while one hand drives a cast, and the hand-claim block refused Cicero's bow, swords and fists into that floored
hand 119 times in 40 s. marth chose "spells-only reservation". New `kCastFlag_FloorSpellsOnly` (CastFlags bit 7)
arriving in ABI v20 (a bump with no struct and no slot; INVARIANTS #14b's exception, written there): a floor carrying it holds
its hand in `handblock::HeldFor` only against a spell-like item (spell, scroll, staff), so the 0x0F seat and the
equip-sink step pass a one-handed weapon / shield / torch into the floored hand; a two-hander, a bow or an item the
engine has not given a hand (unarmed) still competes for the driving hand too and is refused while that cast claim
stands (so the bow 32 and Unarmed 22 of the 119 field refusals continue, by marth's rule). Spell side unchanged (CastGate 0x0A, EquipGate 0x0F).
Driving claims and floors without the bit unchanged. `[castobs] CHANNEL-END` now carries the leaf ring;
hand-block lines name claim / deny-only floor / spells-only floor. The InterruptCast caller is NOT logged (needs a
new seat, not built). Ships with MFO `fix/mfo-floor-spells-only` (byte-identical `APMF_API.h`). Agentlog
`spells-only-floor.md`. FIELD-TEST PENDING.

## HEAD OF WORK 2026-10-06 -- HAND-CLAIM BLOCK (batch A), branch `fix/apmf-hand-claim-blocks-equip`, MERGED (42758a7)

Field 2026-10-06 (`_research/field-1006-heal-diagnosis.md` cause 2): a dagger was equipped into the right hand MFO
had released to a deny-only floor, 32 ms before the left-hand heal was interrupted. marth: "harbinger taking a hand
for an action means other actions on that hand are blocked for the duration". New `core/HandBlock.cpp` (0x0F on the
Melee/Ranged/Shield/Torch/OneHandedBlock item vtables) + `core/EquipSink.cpp` step 1a refuse a weapon / shield / torch into a hand
a live cast claim holds (INVARIANTS #17a(5) amended, DENY-COMPLETENESS gap 10 closed). `[HandBlock]
bHandClaimBlocksEquip=1`. No ABI change. Diagnosis lines: `[castobs] INTERRUPT-ATTRIB` and `[castobs] CHANNEL-END`
(MAP CastObserve). Agentlog `apmf-hand-claim-blocks-equip.md`. Opus tier-3 review of 1cc0bc9: MERGE; its F1/F3/F6/F7/F8 fixed in round 2 (F2, External-DLL equips into a held
hand, awaits marth's ruling); backlog APMF-B63..B65. FIELD-TEST PENDING.

## HEAD OF WORK 2026-10-05 -- SELF-FLIP PROXY (batch A), branch `feat/apmf-self-delivery-proxy`, NOT merged

marth 2026-10-05: a follower's buff on ITSELF that is delivered aimed or touch (Fade Other, a kTargetActor / aimed /
touch spell) "must still be cast animated. Proxy it." No ABI change: the client names its own FormID as the target
(an explicit self target), as MFO's `ExplicitSelfBuff` already does. Agentlog `apmf-self-proxy.md`, RE helpers
`scratchpad/re/` (capstone over the three unpacked images).
- **Reverse proxy.** `ControlMap::ApplyRequest` (the SELF-FLIP block after the delivery flip): `castTarget == the
  claimant`, a resolved handle, delivery Touch / Aimed / TargetActor, not a placement spell, no hostile effect ->
  `castproxy::Acquire(..., Flip::kToSelf)` mints a kSelf COPY (shared effects) and the claim drives it. Same pool,
  same (owner, spell, hand) refcount + transient teach + save sweep + ReteachLive; the flip direction is part of the
  key and must match the source's delivery (Acquire refuses otherwise). Overflow -> handle left invalid, plain deny.
  Declined (logged, rate-limited, left exactly as before): a spell with a hostile effect; a non-placement
  kTargetLocation spell (rune-shaped, batch D). Target 0 keeps its APMF-B39 meaning (MFO's target-0 concentration
  self claims rely on it).
- **Why a kSelf copy works (disassembled on all three builds).** `SpellItem::GetDelivery` (slot 0x57) is `mov eax,
  [rcx+0xD4]` = `data.delivery` (AE 0x14F790 / SE 0x105240 / 1.7.104 0x154D20). The CombatMagicItemData ctor stores
  `[+0x4c] = (GetDelivery()==kSelf)` (AE 0x81D5BC / SE 0x780F5C / 1.7.104 0x832AAC), so the copy keys the native
  self row (every beneficial self row's creator is a seated type: Restore, Ward, Summon, Cloak, Light, Invisibility,
  BoundItem, Armor, Script). The aim controller is built only for delivery 2 / 3 (AE 0x89EBF3 / SE 0x808392 /
  1.7.104 0x8B4093), so 0x0D is inert. FindTargets (AE 34410 0x5BC160 / SE 33632 0x54CD10 / 1.7.104 0x5CACA0)
  switches on the same vfunc; its Self branch (AE 0x5BC98A / SE 0x54D508 / 1.7.104 0x5CB4D1) takes
  `MagicCaster::desiredTarget` (+0x20) when it resolves to an Actor (form type 0x3E), else the caster actor, and
  positions at the caster; no projectile. Seat 0x0A answers the claimant, so it lands on the caster either way.
  **Correction for the reviewer:** the older line "the Self branch never reads `desiredTarget`" (CastProxy.h,
  ControlMap.cpp, CHANNEL-MAP, INVARIANTS #19) is not what the code does on any of the three builds; the forward
  flip's need rests on what feeds desiredTarget for a kSelf cast, not on that branch ignoring it. Left as is here.
- **Bounds.** `AlreadyApplied` compares `ActiveEffect::spell` with the caster's item = the proxy, which is what the
  landed effect carries. MFO's up-read uses `HasMagicEffect(mgef)`, which sees the proxy's effects (shared Effect*).
- **Probes (principle 5).** `[castproxy] ... minted self-flip proxy (kSelf copy) 0x.. for spell 0x.. (delivery
  N -> 0) ... transiently taught: yes`; `[ch.8b] ... SELF cast claim ... drives self-flip proxy`; the existing
  `[ctcensus] ... FIRED type=<T> item=<proxy> ... target=<the caster>`; and a new per-pump landing watch:
  `[castproxy] ... self-flip proxy ... LANDED on the caster: N active effect(s)` or `... NOT seen on the caster`.
- **Area buffs (research, no code).** In Skyrim / Update / Dawnguard / HearthFires / Dragonborn the beneficial
  kTargetLocation spells are all SummonCreature (plus two quest Script portals, DA16RitualSpell, MGRSummonDremora).
  Beneficial area buffs are either kSelf with an area radius (Grand Healing, Call to Arms, Harmony, the DLC2 bard buff,
  Detect Life / Dead) or Aimed with an area radius whose Missile projectile sets off an EXPLOSION at impact (Rally,
  Pacify, Vampire's Bane). Runes are hostile kTargetLocation Lobber projectiles with a projectile explosion. None
  places like a summon, so `NativePlacement` / `IsPlacementSpell` are NOT extended: batch D with the rune fixes.
- **Round 2 (Opus tier-3 MERGE on 2c8c151, findings F1-F6).** F2: the gate is now BENEFICIAL, not just
  non-hostile -- any hostile or detrimental base effect, or a Calm / Frenzy / Demoralize archetype, declines the
  self-flip (Pacify would have calmed the caster, Vampire's Bane burned it). F4: the landing watch no longer walks
  the owner's active-effect list from the player pump; it runs on the OWNER's OWN update
  (`castproxy::OnOwnerUpdate`, called from `Arbiter::OnActorUpdate` right after the Character 0xAD original, i.e.
  the worker that just ran that actor's own effect update), per-watch leaf mutex, try_lock only. F3: a mint picks a
  free slot already mirroring this source + flip, else a never-minted one, else the one freed longest ago (and says so
  when that was under 120 s ago); the watch baselines effects of the form already on the owner and ignores them. F5:
  backlog APMF-B62. F6: the "kSelf always lands on the caster / Self branch never reads desiredTarget" premise is
  corrected everywhere it was written (CastProxy.h, ControlMap.cpp, CastSeats.{h,cpp}, INVARIANTS #19, CHANNEL-MAP,
  MAP): the branch takes desiredTarget, which 0x0A feeds; the forward proxy stays as the proven road. F1: APMF-B49's
  deck check now also dumps the caster's ACTIVE-EFFECT list. Round-2 re-check (MERGE on e82107b) small fixes: a
  freed slot keeps source + flip (rank-1 reuse could never match), the watch baseline is uncapped, and the gate
  also refuses Paralysis / Stagger archetypes (unflagged residual in APMF-B62).
- **Field check.** Fade Other / any kTargetActor or aimed buff claimed at the follower itself: expect the mint line,
  `FIRED ... item=<proxy> ... target=<follower>`, `LANDED on the caster`, and the effect on the follower only.
  Also open: an ActiveEffect whose spell is a 0xFF proxy can be on the caster when a save is taken (the forward flip
  already does this on allies); covered by the REVIEW-BACKLOG save-sweep deck check.

## HEAD OF WORK 2026-10-05 -- BUFF / SUMMON / ROWLESS CAST SEATS (batch A), branch `feat/apmf-buff-summon-seats`, NOT merged

Batch A release gate: MFO must deliver every in-combat cast kind as an ANIMATED claim. MFO's self-buff branch
(`feat/mfo-remaining-cast-kinds`) found four Harbinger gaps. No ABI change (the claim API already carries all of it).
Agentlog `apmf-buff-summon-seats.md`, RE helpers `scratchpad/re-bs/` (ae / se / 1.7.104 through the MIT table).
- **Seat coverage.** 0x06 / 0x07 / 0x0A / 0x0D now sit on Ward, Summon, Cloak, Light, Invisibility, BoundItem, Armor
  and Script too (10 types; never Stagger, Disarm, TargetEffect, Paralyze, Reanimate). Same thunks, same driven-form
  gate. Disassembled on all three builds: 0x0A is the shared base (AE 0x81E020 / SE 0x781CB0 / 1.7.104 0x833510,
  `{u32 handle, ptr}` sret, kSelf -> attacker else the combat target), 0x0D the shared bare `ret` (0x81E0B0 /
  0x781D00 / 0x8335A0), every per-type 0x06 / 0x07 is `bool(caster, CombatController*)`. Per-type slot addresses:
  `Docs/VERIFIED-ADDRESSES.md` (vtable rows already verified on all three; spec `slots` updated).
- **Summon (ClickUp 86e3dvkwm).** Seat on Summon; seat 0 never forces a SummonCreature / Reanimate spell's self flag
  (Reanimate's only row is {Reanimate, other}: forcing dropped it from every row); a target-0 claim on such a spell
  resolves to the claimant (`IsPlacementSpell`, the APMF-B39 block); 0x0A / 0x0D keep the engine's own placement for
  that self claim (`NativePlacement`), 0x06 / 0x07 answer from the claim. Reanimate gets no caster seats: its own
  0x06 corpse search feeds its own 0x0A / 0x0D. A reanimate claim is served by seat 0 + 0x0F only (equip admitted,
  other spells denied); WHETHER (a corpse exists) stays the engine's.
- **Round 2 (review FIX FIRST on 3903988).** The eight new types compose the claim's 0x06 YES with the engine's
  own "already applied" check (an active effect of this very spell on the target, or on the caster for Summon /
  BoundItem), so a buff, light or summon fires once and the claim then reads `NO on the <Type> caster: its effect
  is already active`. Light only for kSelf / kTargetActor spells. Wards keep the engine's magicka floor
  (fCombatMagicWardMagickaCastLimit): `CheckStopCast -> STOP (Ward: caster Magicka below ...)`. Backlog
  APMF-B58 / APMF-B59.
- **Rowless.** A claimed spell with no caster row is handed to KEEP-BEST with the engine's Script row (22 beneficial,
  9 hostile). Covers Muffle, fortify / resist, Night Eye, Detect Life, cures, Dispel, Calm / Fear / Frenzy / Courage,
  restore Stamina (row with a null creator), damage Magicka / Stamina. Not for heal-shaped spells (the heal road).
  Gated at install on all 23 live table rows matching the decoded copy.
- **FINDING (not changed here).** The classify lookup map also files every ValueModifier row under Absorb (4),
  DualValueModifier (5), AccumulateMagnitude (32) and PeakValueModifier (34), on all three builds. So Close Greater
  Wounds (PeakValueModifier, Health, self) keys Restore natively, and `ServeUnclassedHeal` re-keeps the same row.
  Harmless (same row), but the "PeakValueModifier has no row" premise of v0.9.11 is wrong. The census labels now
  include the aliases.

**What the field session must show (AE 1.6.1170, `[Probe] bCasterTypeCensus=1`, an MFO build that claims each kind).**
Per kind, at least 3 `[ctcensus]` windows and their CLOSE verdicts; plus one `[ch.8b seats] FIRST claim answer on the
<Type> caster, seat 0xNN` line per seated type the run exercised, and the HEARTBEAT's `claim seats answered
0x06/0x07/0x0A/0x0D [...]`. Kinds: Oakflesh self (Armor), Oakflesh on an ally (Armor via proxy, 0x0A/0x0D at the
ally), Candlelight (Light), a ward (Ward, a channel bounded by the claim TTL), a cloak (Cloak), a bound weapon
(BoundItem), Invisibility, Conjure Familiar (Summon, `native placement` count > 0), Raise Zombie with a corpse
nearby (Reanimate, no seat lines expected; with NO corpse an expected `BUILT ... NOT FIRED` -- the hand holds
the spell until the claim's TTL, APMF-B58 (a), and MFO's never-fired release frees it), Muffle and a Fortify spell (`served as Script`, then Script BUILT /
FIRED), Courage on an ally (Script via the rowless road), Calm at a foe (Script hostile row), and one AUTO buff fan as
N claims (a SERIES). Decide per kind with the rules in the CASTER-TYPE CENSUS entry below: FIRED ANIMATED = done; BUILT
NOT FIRED on a seated type = an upstream gate, goes to Opus with the lines; NOT BUILT with `sub[Script]` = the
substitution did not take, also to Opus.
## HEAD OF WORK 2026-10-05 -- ch.24 COMBAT APPROACH (ABI v19), branch `feat/apmf-combat-moveto`, NOT merged

Batch A release blocker (the held heal on an occluded recipient: marth "it should do loots moveto towards the actor").
Tier A (ABI + new engine seats). Opus author; Opus tier-A review pending.
- **Research (disassembly, all three builds, RE log scratchpad `agentlogs/apmf-combat-moveto.md`):** the combat tree
  splits into parallel Movement and Action halves; the Movement half keeps the actor inside its CURRENT COMBAT AREA
  (Return To Combat Area outranks the ordinary moves; nine leaves clamp to the area). The area is a PRIORITY pick in
  `CombatController::UpdateAreas` (standard 1, package HoldPosition 3), not a weighted choice. ch.19 cannot carry into
  combat: the Movement half always runs a move (Close Movement is the constant default), and a kIgnoreCombat package
  pauses the whole tree (every facet dropped).
- **Mechanism:** the actor's own CombatAreaStandard carries X / R (vfunc 0x0B, restore-run-write, period 0.25 s). Deny
  brackets keep the area out of the target score and the invisibility / bound-item cast test. All write_vfunc, chaining.
  A package's HoldPosition still wins; a ch.23 leash that excludes the goal holds the claim. Ends (and Harbinger
  releases the claim) on arrival (unless kApproach_Hold), X lost, combat over, the engine dropping the bound (3 s floor,
  logged), the actor gone. `RestoreBeforeSave` at kSaveGame keeps the bound out of the .ess.
- **API (kABIVersion 19):** `kIntent_CombatApproach = 24`, `CombatApproachFlags`, `CombatApproachState`,
  `APMF_CombatApproachInfo` (48 B), `APMF_API_v19::GetCombatApproachState`. MFO has NOT mirrored the header yet.
- **Rows:** 7 new vtable rows (CombatAreaStandard + six CheckShouldEquip item vtables); 203 / 203 / 214 verified.
  Every new slot function and caller is identical on 1.7.104 (`Docs/VERIFIED-ADDRESSES.md` "ch.24").
- **Field proof: none yet.** First run should show `[ch.24] combat-approach seats installed`, `[ch.24] seat OBSERVED`,
  then for a claimed actor the 3 s line with `area carried the bound N`, `engine: OUTSIDE` turning `INSIDE` and the
  distance falling. New INI key `[CombatApproach] bCombatApproach` (default 1).

## HEAD OF WORK 2026-10-05 -- ABI v18 OWN LINE OF SIGHT + AWARENESS, branch `feat/apmf-own-los-awareness`, NOT merged

Batch A release blocker, ClickUp 86e3h6qj9. Tier A (ABI + new engine calls). Opus author; Opus tier-A review pending.
- **API (kABIVersion 18):** `APMF_API_v18 : APMF_API_v12` + `GetLineOfSight` (any thread, lock-free) + `SenseActor`
  (main thread only); `kCastFlag_OwnLineOfSight` (bit 6) and `kTargetPin_OwnLineOfSight` (ch.20 param.ival bit 0).
  MFO has NOT mirrored the header yet (a later Sonnet round).
- **core/Sightline:** the own ray (MFO Sightline's recipe; no cone), a lock-free seqlock pair table, pump on
  `Arbiter::OncePerFrame` (<= 8 pairs/frame, 3 rays each). NO outer world lock: `PickObject` read-locks the world
  itself and `BSReadWriteLock` is reader-preferring (disassembly, all three builds), which also settles MFO's
  2026-09-30 "worldLock read across PickObject" freeze hypothesis as NOT a deadlock. A pick the engine skipped
  (`bhkPickData+0xC0`) is UNAVAILABLE, never visible (MFO Sightline and SpaceQuery do not check it: noted, not changed).
- **core/Awareness:** sight / hearing (a NEW engine noise from `HighProcessData+0x3D8`, or a target in combat nearby)
  / proximity / engaged. Noise novelty by stamp change (the AI-clock id is not in the 1.7.104 table).
- **Seats:** cast seat 0x06 YES only on a fresh VISIBLE for flagged claims; 0x07 stops on two agreeing OCCLUDED.
  ch.20 pauses a flagged pin unless VISIBLE. Flags refused at the request while the service is not armed.
- **Rows:** 5 new (`Sightline.*`, `CommonLib.LookupReferenceByHandle`) verify on 1.6.1170 / 1.5.97 / 1.7.104
  (196 / 196 / 207).
- **Field proof: none yet.** First run should show `[los] own line of sight armed`, `[aware] SenseActor armed`,
  `[los]` VISIBLE / OCCLUDED transitions, `[aware] noise` lines while a foe casts or shoots, and the 30 s
  `[los] heartbeat` / `[aware] heartbeat` counts (principle 5: observe each sense firing before relying on it).
  New INI keys (both default 1): `[Sightline] bOwnLineOfSight`, `[Awareness] bHearNoise`.

## HEAD OF WORK 2026-10-05 -- F2b: 1.7.104 SUPPORT, branch `feat/apmf-1.7.104`, NOT merged

Builds on G1 (below; merged to main as b11a0c7). Nothing placed is refused on 1.7.104; no APMF_API.h or co-save change.
- Build: registry baseline `5ae02e4` (port commonlibsse-ng 3.7.0#20 -> fork main `57be9d67`: upstream sync 2024-09 +
  F2a 1.7.104 + MIT id table revision 3 BUILT INTO the library, plus the SkyrimVM 1.7.104 layout and SeekNextForm
  argument fixes, neither used by APMF), no `reference`. First round was on `d568e7f7` (#17 -> `71021ae0`). Upstream sync adaptation: ForEachHighActor /
  ForEachReferenceInRange take pointer callbacks (Travel.cpp x3, SpaceQuery.cpp x2).
- `VerifiedAddresses.h`: the 1.7.104 table comes from the fork's `mit-idtable-v1-1-7-104-0.bin` (built into the DLL; the
  table SelfCheck queries in game; same bytes in 71021ae0 and 57be9d67) plus the fork's evidence CSVs. 191/191 id rows + 11 raw-RVA rows verify; the 28 1.5.97-only
  EquipSink path labels are listed BY DESIGN (their AE twins carry the 1.7.104 facts). 1.6.1170 / 1.5.97 tables
  byte-identical. The generator keeps a hand-maintained tail in `Docs/VERIFIED-ADDRESSES.md`: the "1.7.104 proof"
  section (must-verify table, the 11 raw RVAs, the five SE pairings).
- `core/Allowance.h`: `RuntimeSupported()` = exactly 1.6.1170 / 1.5.97 / 1.7.104; `IsRuntime1_7_104()`,
  `RuntimeAEColumn()` pick per-runtime values. Every literal gate gained a 1.7.104 arm (CastClassify, EquipSink AE
  tables, census, PositionCast, SpaceQuery, Travel gait/probe, ch.20/21/22/12, AiCastSeats Group C values, ranged and
  EquipGate call-site labels, ch.22 self-check +0x8F). DOBJ hand slots go through the fork's `GetObject`.
- APMF-B45 fixed: `ControlMap::EnqueueRequest` / `EnqueueCast` refuse (kInvalidHandle, logged once) on an unsupported
  runtime or once `hook::RefusedReason()` says the 0xAD seat was refused.
- Docs: CHANNEL-MAP (1.7.104 per channel), HOOK-SITE-COVERAGE (1.7.104 per seat), README, CHANGELOG.
- Field proof: none possible (no 1.7.104 install). Everything is disassembly-proven. First 1.7.104 run should check
  the `[selfcheck] ... 1.7.104.0 202/202 verified` and `[runtime] 1.7.104.0: SUPPORTED` lines.
- Distribution: decided (marth) -- the 1.7.104 id table is built into every DLL; players download nothing extra.
  The local `assets/nexus-description.bbcode` still says AE only; rebuild it from the LIVE Nexus text, not this file.

## HEAD OF WORK 2026-10-04 -- G1 EXACT-VERSION GATE SWEEP, branch `fix/apmf-g1-exact-gates`, NOT merged

Must ship before 1.7.104 support (F2: the fork will file 1.7 in the AE column, so every `IsAE()` bucket test
and every `IsVR()`-only guard would then admit 1.7.104 to 1.6 slots and offsets).
- `core/Allowance.h`: `allowance::RuntimeSupported()` = `REL::Module::IsExactly(SKSE::RUNTIME_SSE_1_6_1170) ||
  IsExactly(SKSE::RUNTIME_SSE_1_5_97)` (mit-3.7 fork symbols).
- Every install that tested `IsVR()` alone now also refuses, by name and at error level, any build that is not
  exactly one of the two: Hook (0xAD), CastGate, EquipGate, ActionGate, PackageGate (0x49), Travel, NonAliasProbe
  (0xDF), AiCastSeats groups A/B, CastSeats, the input test surface, ch.1 Engage (Release is a no-op there).
- Already exact, unchanged: PositionCast, SpaceQuery, EquipSink, CasterTypeCensus, CastClassify, AiCastSeats group
  C, Travel gait/gate probe (literal `REL::Version` compares) and ch.20/21/22/12 (`IsExactly` pairs). Log labels
  only, unchanged: EquipGate `CallSiteName`, AiCastSeats `RangedCallSite`, Travel gait line, plugin banner.
- `[runtime] <version>: SUPPORTED ...` (info) or `NOT SUPPORTED ... every runtime-dependent seat is REFUSED`
  (error) is the one startup line.
- 1.6.1170 and 1.5.97: no change in effect (each new gate is true there). VR: same refusals, different log text.
- Field observable: the `[runtime] 1.6.1170.0: SUPPORTED` line, then the usual install lines, no new REFUSED line.

## HEAD OF WORK 2026-09-29 -- ANIMATED HEALS, PHASES 1 + 0b + 0c, branch `fix/apmf-cast-instant-caster`, NOT merged

Design: MFO scratchpad `animheal-design.md` (phases 0a-4, decisions D1-D8). Agent log `apmf-animheal-p1.md`.

**Phase 1 (tier A): a cast claim no longer reaches the instant caster.** `core/CastGate.cpp` read the ch.8b
claim for the instant caster through the ACTOR-WIDE floor, so a claim on one hand refused the
claimant's own direct casts, the AI's potions, and a running instant-caster concentration channel. Field:
2026-09-21 `hand=?` 7-9 ms after an MFO `FORCE-CAST`, 2026-09-28 48 `hand=?` denies of MFO's stream forms
`FF0011D8`/`FF0021AF` plus a Serana potion and Drain Life. Disassembled (both runtimes): `CastSpellImmediate`
(AE 34404 / SE 33626) makes no 0x0A call, but a concentration spell it leaves running is re-checked by
`MagicCaster::UpdateImpl` (AE 34400 / SE 33622) every tick through the cast tick (AE 34407 `0x5BBD40` / SE 33629
`0x54C950`, 0x0A call at AE `0x5BBDE0` / SE `0x54C9F5`), and a NO (other than reason 8) calls
`InterruptCast(true)` (AE 34408 / SE 33630). So the deny CUT MFO's instant-caster heal streams on the engine
side. Now: the instant caster reads no cast claim and answers to the ch.8 allow-list alone. The voice caster
(`kOther`) stays on the actor-wide floor (review F1 on `58a4438`, DECIDED): a busy voice caster makes a hand's
`CheckCast` return `kCastWhileShouting`, so an unclaimed shout would block the claimed hand from starting. INVARIANTS #18 amended, DENY-COMPLETENESS-AUDIT "Non-hand casters" has the enumeration. **Not fixed by
this alone:** all 48 of Jesper's 09-28 denies also had ch.8 select DENY (MFO does not list its own stream
forms). That is MFO phase 1m. Log: `hand=?(instant)` / `hand=?(other)`, ch.8b `n/a`, and a throttled
`[t2c] ... CheckCast ADMITTED ... on the instant caster` when the old read would have refused. Review round 1
(`58a4438`): F1 above; F2 fixed (the census and `core/CastObserve.cpp` read `magicCasters[src]` instead of the
allocating `Actor::GetMagicCaster`); F3/F4/F5 in REVIEW-BACKLOG APMF-B37..B39 (F4: the two new census files were
confirmed IN SCOPE by the coordinator).

**Phase 0b (tier B, no new hook): the Restore-caster census**, `core/RestoreCensus.{h,cpp}`,
`[Probe] bRestoreCensus` default **1** (PRE-RELEASE CHECKLIST). Per restore-shaped cast claim window (actor,
hand, driven form): `[census] ... OPEN` (spell, proxy, self/ally, conc, combat controller yes/NO), `ENGAGE`
(the claimed hand holds the driven form, time from OPEN, first seat, first claim YES), `STILL ZERO` at
2/5/10/20/40 s, `CLOSE ... VERDICT` (ENGAGED / RESTORE DELIBERATED, never engaged / ZERO) with Restore casters
seen, seat 0x06 claim YES vs native YES, seat 0x0A, other restore items, polls without a controller, target
changes, and a 60 s `HEARTBEAT`. Fed by seats 0x06/0x0A on the Restore caster vtable only and a 200 ms game
thread poll. Construction itself is not hooked. Not field-run yet.

**Phase 0c (research, no code): where "should I heal" lives, and why self waited.** RESEARCHED (disassembly,
AE 1.6.1170, SE counterparts by the same slots), not yet OBSERVED:
- The vanilla decision is the Restore ITEM's `CheckShouldEquip` (item slot 0x0F, AE 46304 / SE 44761) = base
  check AND should-restore (AE 45371 `0x81F7C0` / SE 43979 `0x783590`), shared by all five Restore templates
  (Magic, Staff, Scroll, Potion, Shout). Should-restore: (1) the blackboard `MagicRestoreRestrictionTimer` must
  have run out, (2) AE 45342, (3) the target is the ATTACKER for a kSelf spell, else the combat TARGET, (4) no
  effect already active (AE 45344), (5) AE 45343, (6) the AV below lerp(fCombatRestore{Health|Magicka}PercentMin,
  Max, AE 50638(ctrl)). GMST defaults on both runtimes: Health 0.0-0.5, Magicka 0.25-0.40,
  `fCombatRestoreHealthRestrictTime` 15.0, `fCombatRestoreMagickaRestrictTime` 10.0.
- The timer is written by every Restore item's `Unequip` (item slot 0x12, AE 46306 / SE 45496) for
  RestrictTime(av) (AE 50673 / SE 49746). The Restore caster's native `CheckStartCast` (AE 45372 / SE 43980)
  reads it too.
- **The self vs ally gap is on Harbinger's side of the line** (FIXED by phase 3a below, APMF-B39 closed). MFO's composed road sends a self heal claim with castTarget 0
  (`ComposedCast.cpp:326`; current MFO does not route self heals there, see Phase 3a). `ControlMap::ApplyRequest` resolves a target handle only for a non-zero target, and
  every seat requires one (`CastSeats.cpp` `ClaimNamesThisCast`, `EquipGate.cpp` `hasHandSeat`). So a self claim
  gets no seat answer at all: 0x0F chains to the vanilla should-restore (the 15 s timer after any Restore
  unequip, and health under about half), and 0x06 chains to the native test. An ally claim has a handle, so 0x0F
  answers YES at once. **The same missing handle also switches off EquipGate's 0x0F deny-complete for the
  claimed hand** (it needs `hasHandSeat || handDenyOnly`; review F5, APMF-B39): under a self heal claim the combat
  AI may arm another spell into the claimed hand, and CastGate still refuses its charge per hand, so the hand can
  sit holding a spell it may not cast. That fits 2026-09-08: self 16.7 s (about the 15 s timer plus a lap), ally 0.6 s. The census
  will show it (self windows with claim YES=0).
- **Phase 3 therefore needs no new upstream seat for self heals first.** The eligibility answers already exist
  (0x0F non-chaining YES, 0x06). The candidate is to give a self claim a target: resolve castTarget 0 (or the
  claimant) to the claimant's own handle, so the seats serve it AND 0x0F's deny-complete covers its hand (one fix
  closes both). A kSelf spell ignores `desiredTarget`, so 0x0A
  returning self is harmless. Tier A, its own brief, after the census confirms the gap in the field.

**Phase 3a (tier A, code): a self claim now names the claimant, branch `fix/apmf-self-claim-handle`, NOT merged.**
APMF-B39 CLOSED. `ControlMap::ApplyRequest` (the "A SELF CLAIM NAMES THE CLAIMANT" block, just before the target
resolution) turns a RequestCast claim's target 0 into the claimant's own FormID, **only when the claimed spell's
delivery is kSelf** (`LookupByID<SpellItem>` + `GetDelivery`, the proxy mint's pair; review F1/F2). The claim then
resolves to the claimant's handle. That is the shape a client passing its own FormID always had: `ClaimNamesThisCast`
matches, 0x0F answers YES (non-chaining) and its deny-complete covers the claimed hand, 0x06 answers YES from the
claim, 0x0A hands the engine the caster's own handle (a kSelf spell lands on the caster anyway, FindTargets' Self
branch), 0x07 stops at the claim's stop percent of the caster's own AV (Restore vtable; the Offensive vtable stops on
TTL or death), seat 0 skips it (a kSelf spell already keys the self row), and no delivery-flip proxy is minted (the
mint needs `castTarget != op.actor`). Seat 0x0D does nothing for a kSelf spell: the engine builds a
`CombatProjectileAimController` only for Aimed / TargetActor delivery (AE 49081 `0x89EAE0`, `GetDelivery` vcall at
`0x89EBF3`, cases 2 and 3). A NON-kSelf spell claimed at target 0 (for example a board rule "Cast on self: Flames")
keeps target 0 and no handle exactly as before this branch: the seats chain to native and the AI aims it at its own
target. Resolving it would have aimed the spell AT the caster (0x0A/0x0D self handle), a hand stuck on a cast that
never fires. Unchanged, on purpose: a deny-only claim and the degenerate `RequestEx(kIntent_Cast)` claim keep target 0
and no handle (APMF-B41). Runtime-independent (writer thread, a FormID and a handle), so 1.6.1170 and 1.5.97 take the
same line.
New logs, both rate-limited per (actor, spell) at 1.5 s: `[ch.8b] 0x<actor> SELF cast claim (h=<n>, spell 0x<spell>,
kSelf, target 0 = self): resolved to the claimant's own handle ...` (info), and `[ch.8b] 0x<actor> cast claim (h=<n>,
spell 0x<spell>) names target 0 = self, but the spell's delivery is <n> (not kSelf): left UNRESOLVED ...` (warn). The
seat lines now print the actor's own FormID as the target for a kSelf self claim.
**What MFO sends today (checked against MFO main 2b2de7b; re-check against the DLL actually on the deck before the
session):** NO self HEAL claims. Since `fix/mfo-combat-restoration-direct` (2026-09-21) MFO's self heals take the
direct-force road: `CastSelfDirect` asks `ComposedCast::Try` only for `!IsRestorationSpell`, and every heal is
restoration. The only MFO traffic this branch changes is `cast/Direct.cpp` ~872: a non-restoration CONCENTRATION self
cast claimed with target 0 and the left hand (for example Detect Life / Detect Dead, or a concentration cloak). Self
HEAL claims will reach Harbinger only once MFO's animated-heal phase 2 lands; the self-heal census check (ENGAGE within
about 1 s, no 15 s `MagicRestoreRestrictionTimer` wait like the 16.7 s self wait of 2026-09-08) waits for that.
**FIELD CHECK (the next session with an MFO "Cast on self" concentration rule on a kSelf spell, e.g. Detect Life):**
- the claim logs the `SELF cast claim ... kSelf ... resolved` line (at most once per 1.5 s per actor and spell);
- while it stands, `[t2a seat 0x0F] ... -> NO (deny-complete: a cast claim stands ...)` lines appear for other spells
  on the claimed (left) hand, and none of them is armed into it; a `0x0F ... -> YES (non-chaining ...)` line appears
  for the claimed spell if the engine asks;
- the spell's own seat lines (0x06 / 0x0A / 0x07) may NOT appear: Detect Life's caster is probably neither the Restore
  nor the Offensive type, so absent seat lines alone are not a regression;
- a "Cast on self" rule on a NON-kSelf spell logs the `not kSelf ... left UNRESOLVED` warning and behaves exactly as
  before this branch (cast at the AI's own target, no deny-complete on the hand).
Zero `SELF cast claim` lines for HEALS is expected on current MFO and is NOT a regression. A kSelf self claim with no
`SELF cast claim` line, or a non-kSelf one that logs it, is a regression: it goes to Opus 5.5 with the lines.

- `[Probe] bCasterTypeCensus` -> 0 in `APMF.ini` AND the code default in `core/CasterTypeCensus.cpp` `Install`
  (reads the key with default 1 during the field cycle).

## HEAD OF WORK 2026-09-29 -- CASTER-TYPE CENSUS (`[ctcensus]`), branch `feat/apmf-castertype-probe`, NOT merged

Design Q-L (combat-substrate design §8/§12): the release gate needs every in-combat cast animated, and
Harbinger's ch.8b seats sit on 2 of the engine's 15 `CombatMagicCaster` types. Before "widen seat 0" or
"seat more types", OBSERVE which type the engine builds and fires per claimed spell (principle 5). PASSIVE,
no ABI change, `[Probe] bCasterTypeCensus` (default **1** while testing; PRE-RELEASE CHECKLIST above).
marth 2026-09-29: the animated requirement is AE 1.6.1170; 1.5.97 may keep an unanimated road where needed.
AUTO fans become N real animated casts, lowest HP first.

**What the engine does (disassembled, 1.6.1170 AND 1.5.97; agentlog `apmf-castertype-probe.md`, tools
`scratchpad/re-ct/`):**
- **Classify.** `CombatMagicItemData` slot 1 (AE 45321 `0x81D830` / SE 43931 `0x7811F0`) keys each effect as
  `archetype<<16 | avByte<<8 | hostile<<1 | self`. `self` = the resolver's `+0x4c` (spell delivery == Self at
  ctor; seat 0 flips it). `avByte` = the effect's primary AV for the 17 archetypes whose info flag bit 1 is set
  (AE `0x1FD3028` / SE `0x1DB0028`: ValueMod, Absorb, DualValueMod, Calm, Demoralize, Frenzy, Invisibility,
  NightEye, Paralysis, TurnUndead, ValueAndParts, AccumulateMagnitude, PeakValueMod, Rally, EnhanceWeapon,
  Banish, GrabActor), else 0xFF; those archetypes get a second lookup on the secondary AV. The spell's item,
  and so its caster type, is the row of its HIGHEST-scoring effect (AE 45325 `0x81DBA0` keeps the best row
  with a non-null creator).
- **The table** (AE `0x20163B0` / SE `0x1DF2B00`, 23 rows, identical on both):

  | Key (archetype, AV, self, hostile) | Caster |
  |---|---|
  | ValueMod Health, other, hostile | **Offensive** |
  | ValueMod Magicka / Stamina, other, hostile | no caster (null creator) |
  | Stagger / Disarm, other, hostile | Stagger / Disarm |
  | CommandSummoned, Banish (AV 1), TurnUndead (AV 1), hostile | TargetEffect |
  | Paralysis (AV Paralysis), hostile | Paralyze |
  | Script, hostile (other) or non-hostile (self) | Script |
  | ValueMod Health / Magicka, self, beneficial | **Restore** |
  | ValueMod Stamina, self, beneficial | no caster |
  | ValueMod WardPower, self | Ward |
  | SummonCreature, self or other | Summon |
  | Cloak, self | Cloak |
  | Light, self | Light |
  | Invisibility (AV Invisibility), self | Invisibility |
  | BoundWeapon, self | BoundItem |
  | ValueMod DamageResist, self | Armor |
  | Reanimate, other | Reanimate |

  NO row at all: Calm, Demoralize (Fear), Frenzy, Rally (Courage), every other ValueMod AV (fortify skills,
  resists, Muffle's noise AV), NightEye, DetectLife, Telekinesis, Dispel, cures, and every BENEFICIAL spell
  delivered at another actor except Summon. Those never get a `CombatInventoryItem`, so no caster, ever.
- **Build.** `CombatBehaviorContextMagic` ctor (AE `0x89EAE0`) calls item vfunc 0x16 (the spell) and 0x15
  `CreateCaster` (Restore item AE `0x832510` -> ctor `0x81F710`). `EquipGate` 0x0F already covers all 15
  magic item vtables (Armor included), so a claimed item is admitted at equip whatever its type.
- **Fire.** `NotifyStartCast` (caster 0x0B, `void(this, CombatController*)`) is called when the hand caster is
  released (after AE 34445 `0x5BF0B0` / SE 33665 `0x54FA30` sets its state 3 -> 4): AE `0x89F2B0`, `0x89FEB0`,
  `0x8A2369`; SE `0x808A30`. For concentration it is called right after StartCast succeeds (AE `0x89EFB8`).
- **Per-type overrides** (caster vtable slots): 0x06 CheckStartCast, every type (its own native "should I";
  GMSTs: Ward cooldown + magicka limit + duration, Summon duration, Stagger / Disarm distance, Cloak distance +
  tactical duration, Armor distance, Reanimate a corpse search). 0x07 CheckStopCast: Offensive, Ward, Restore,
  Stagger, Cloak, Light, Armor (the rest base). 0x08/0x09 only Offensive. **0x0A GetMagicTarget and 0x0D
  SetupAimController: only Reanimate overrides (the corpse).** 0x0B: Offensive, Restore. 0x0C: Offensive,
  Restore, Summon, Disarm, Paralyze, Script, Reanimate.
- **Armor is a real caster.** `VTABLE_CombatMagicCasterArmor` (AE 211222 `0x18CD4D0`, SE 265023 `0x1687268`)
  walks to `{Armor, CombatMagicCaster, CombatObject, NiRefObject}` on both. ENGINE_NOTES §0.28 ("a vtable
  symbol with no class") does not hold for these binaries. It now has a VerifiedAddresses row (190/190 both).
- **1.5.97 seat 0 (design R15): already seated.** `core/CastClassify.cpp` installs on 1.6.1170 AND 1.5.97
  since the 2026-09-15 pass; the SE visitor `0x7811F0` reads `+0x4c`, `+0xC0`, `+0xC4` exactly like AE. The
  design's R15 row and CHANNEL-MAP 8b's "SEAT 0 is AE-only" are stale (not edited in this branch).

**What that means for Q-L (from the disassembly; the census has to confirm it):**
- Seat 0 only flips the self byte. Widened to every claimed beneficial form it moves a spell cast AT ANOTHER
  actor into the SELF row of the same effect: heal / magicka -> Restore, DamageResist -> Armor, Cloak -> Cloak,
  Light -> Light, Invisibility -> Invisibility, BoundWeapon -> BoundItem, WardPower -> Ward. **It cannot put a
  spell into Restore or Offensive**, and it cannot help a spell whose effect has no row.
- Self-delivered spells already key their own row natively (self heals Restore, Oakflesh Armor, Candlelight
  Light, wards Ward, conjurations Summon, bound weapons BoundItem, cloaks Cloak). For them the question is not
  classification: it is whether the engine BUILDS and FIRES that type under a claim with only 0x0F forcing the
  equip and that type's OWN CheckStartCast deciding (no claim seat answers WHETHER on those 13 types).
- "Classify everything into Restore/Offensive" would need a different seat-0 answer (substituting the row the
  classifier keeps, i.e. engine table data as new addresses), not a wider version of today's. Restore /
  Offensive would then answer WHETHER/WHERE/HOW LONG from the claim; the hand still casts the spell with its own
  delivery. A summon or buff through Restore loses nothing Restore overrides except its native gates, but a
  Reanimate through Offensive loses its corpse targeting (0x0A / 0x0D). That is a design question, not
  something this probe does.

**The probe.** `native/core/CasterTypeCensus.{h,cpp}`, seats 0x06 + 0x0B on all 15 caster vtables (observe
only; 0x06 after the chain answers, 0x0B before chaining a void), windows per (actor, hand, driven form,
target) from the published claims, `Poll()` on the Arbiter seat. Log lines (`[ctcensus]`):
- `OPEN #s.i driven= spell= hand= target=(self|other) conc= controller= [| series continues, N ms after the
  previous window's fire] | predicted native[...] seat0[...]`
- `BUILT type=T item= ... at +N ms -- CheckStartCast answered YES|NO` (first caster of the driven form)
- `FIRED type=T item= ... at +N ms (first build +M ms)` (NotifyStartCast of the driven form)
- `OTHER BUILT|FIRED type=T item=` (the engine casting something the claim did not name)
- `HAND hand= holds X state=2..4` (the claimed hand charging the claimed spell = the animated path)
- `INSTANT caster holds X` (the direct, unanimated road)
- `ZERO +3|10|30 s: ... NO caster was built ... controller ... other built/fired ... predicted ...`
- `CLOSE #s.i ... | VERDICT: FIRED via T (ANIMATED | no hand charge seen) | BUILT T NOT FIRED | NOT BUILT: NO
  CONTROLLER | NOT BUILT (predicted ...)` with every timestamp and count
- `SERIES #s: N back-to-back window(s), K fired | [i driven->target fired +ms | built-not-fired | ZERO] ...`
- `HEARTBEAT` every 60 s, zeros included: seats installed, windows, per-type built/fired for claims, and
  ENGINE-WIDE per-type fires and CheckStartCast calls for every actor.
Anim tags BeginCast / SpellFire come from `core/CastObserve.cpp`'s existing sink (registered once that actor has
cast anything, so a first cast can be missed).

**What the field session must show (AE 1.6.1170, Harbinger present, in combat).** The census only sees
CLAIMS: today MFO claims R1 (FF offense), R2 (concentration offense), R7 (self concentration non-restoration)
and R11 (ally buff FF); heals, self buffs, wards, summons and AUTO fans are still direct in MFO `main`. So the
session needs an MFO build that files a claim for each kind (animheal phase 2 for heals; the same road for
self buffs, a ward, a summon, a reanimate, Candlelight, an ally buff, and one AUTO fan as N claims). Per kind,
at least 3 windows. Read the CLOSE verdicts and the HEARTBEAT, never arrival-shaped lines.

**How it decides, per kind:**
1. `FIRED via T ... ANIMATED`, first fire within a few seconds in most windows: works as is. Nothing to seat.
   If T is not Restore / Offensive, the fire time is the engine's own choice for T (for example Armor casts
   when a foe is within `fCombatMagicArmorDistanceMax`); if that timing is not acceptable, seat 0x06 on T.
2. `BUILT T NOT FIRED` (CheckStartCast NO): **seat more types**, exactly the WHETHER seat (0x06) on T, the
   type the census proves is built. Nothing else.
3. `NOT BUILT`, predicted row T exists, controller present: the engine never reaches T's magic context under
   the claim. Neither answer is proven by this alone; it is the upstream gate (RC-3 class). Compare with the
   Restore windows: if Restore claims BUILD and FIRE reliably, **widening seat 0 into a row substitution** for
   this kind is the candidate; if they do not, research the upstream gate first.
4. `NOT BUILT`, predicted `no-row` (native and seat0): only a classify change can serve it: **widen seat 0**
   (a row substitution, a new design and a marth call), or the kind stays unanimated.
5. `NOT BUILT: NO CONTROLLER`: not a caster question (R13, ch.21 entry).
6. `INSTANT` with no build: the client used the direct road; not a Harbinger question.
7. AUTO fans: a SERIES where every window is `fired`, with the gap from the previous fire to the next OPEN, is
   the proof that back-to-back claimed casts on successive allies animate. A `ZERO` or `built-not-fired` inside
   a series means a Repoint / re-claim does not re-arm the engine, and is its own finding.
**Overall:** mostly (2) -> seat more types, one 0x06 seat per proven-built type. Mostly (3)/(4) -> widen seat
0 as a row substitution. A mix -> both, each only where its census shows the need.

## HEAD OF WORK 2026-09-29 -- RANGED-SELECT PROBE, PHASE 1 (`[ranged-probe]`), branch `feat/apmf-ranged-select-probe`, NOT merged

Field 2026-09-28 (diag-dragon-melee): Cicero, melee-only (MFO's ch.17 declaration owned Armor+Right+Left with two
swords), fought Alduin in the air. The engine kept SELECTING the Glass Bow (114 ch.17 refusals at EquipObject,
`path=CombatNode ret=877F1B`, about every 2 s) and kept a RANGED plan (MaintainOptimalRange /
FindAttackLocation) that walked him off a cliff. marth approved fix "A": make "no bow" complete at SELECTION so
the engine plans melee and runs its own unreachable-target handling. Principle 5: this phase OBSERVES ONLY.
PASSIVE, no ABI change, `[Probe] bRangedSelect` (default **0** since v0.9.10, 1 only for a field cycle; PRE-RELEASE CHECKLIST above).

**What the engine does (disassembled, 1.6.1170 and 1.5.97; agentlog `apmf-ranged-select-probe.md`):**
- SELECTION = CombatInventory evaluate, AE 44899 `0x8134C0` / SE 43666 `0x7790A0`. Per item of each category:
  slot occupancy, range tests, then `CheckShouldEquip` (vfunc 0x0F), then `GetResource` (0x10), then the item is
  added to the primary (`+0x118`, passes at AE `0x813AF2` / `0x813D38`) or secondary (`+0x148`, `0x814270` /
  `0x8144B2`) CombatEquipment set. Pre-loop helper AE 44868 also calls 0x0F (`0x80FF32`); SE sites `0x775F01`,
  `0x77977D`, `0x779959`, `0x779EA0`, `0x77A079`.
- Melee, Ranged and Shield do NOT override 0x0F: all hold the base `return !IsFleeing(ctrl)` (AE `0x817FC0`, SE
  `0x77DC90`). What is verified, exactly (review F2): the self-check (189/189 rows) proves the Ranged VTABLE
  identity; the slot-0x0F value is verified OFFLINE (the regenerated doc row reads 0x817FC0 / 0x77DC90) and is
  compared at install for the LOG only -- the generated header holds no slot data, so it could not change. A bow is refused at selection only while
  the actor flees. **This slot on the Ranged vtable is the phase-2 deny seat.**
- `path=CombatNode` = two LEAVES: `CombatBehaviorEquipObject` (act AE 47732 -> 48124; its EquipObject call
  returns to `0x877F1B`, the ret of all 114 bow refusals) and `CombatBehaviorEquipRangedWeapon` (47733 -> 48126:
  equips the ammo, then 48124). Both take the item from the current context (`thread+0x128` window,
  CombatInventoryItem* at context+8). Hypothesis the probe tests: the tree keeps a Ranged branch because the
  INVENTORY keeps admitting the bow, and the ch.17 sink refuses only the final equip, too late for the plan.
- **The existing Shield 0x0F seat does NOT stop shield selection for a ch.17 claimant**: it is the TASK2
  dual-wield preference (`ShieldEquipGateThunk`), gated on `[EquipGate] EnableDualWieldPreference` (0 in the
  repo's APMF.ini, so it is not installed; the deck copy was not re-read, deck asleep) and, when on, it keys on dual-wield perks and a second one-hander,
  never on ch.17. The field log's 18 `Riften Guard's Shield` refusals at `ret=877F1B` are the same shape as the
  bow: admitted at selection, refused at equip. So there is no field-proven Shield selection seat to copy yet;
  the probe observes the Ranged one directly.
- `CombatBehaviorCheckUnreachableTarget` (update AE 49240 / SE 48214; audit gap 14 leaves it ungated): fails
  at once (SetFailed + Ascend) when its combat blackboard value is <= 0; otherwise it periodically paths from
  the actor to its target: path reaches the target -> writes 0 and succeeds; path ends short -> writes the gap
  distance and KEEPS RUNNING; no path -> writes nothing. Outcome = thread state at its pop() (0 / 1 / 2).

**Probe lines (`[ranged-probe]`, only for actors holding a winning ch.17 claim; per-key 10 s rate limit with a
`(+N since last)` count; 6000-line session cap, logged when tripped):**
- `SELECT-GATE Ranged CheckShouldEquip item=... engine=YES|NO site=set118-pass1|... owned= competes= inSet=
  sink=<verdict> phase2=WOULD-REFUSE here|no change` -- the new observe seat (`core/AiCastSeats.cpp`
  `RangedEquipProbeThunk`, Ranged vtable slot 0x0F only, engine answer returned unmodified).
- `EQUIP-LEAF leaf=EquipObject|EquipRangedWeapon item=... class=Melee|Ranged|Shield|Torch|other ... sink=` --
  what the tree is about to equip (read-only context read in ch.7's existing act thunk; read only when the
  leaf's own attack-state test would let it read, and bounded by the data-stack top -- review F1).
- `UNREACHABLE-CHECK state=0|1|2 REACHABLE|FAILED|INTERRUPTED ran=<ms>` -- CheckUnreachableTarget's outcome
  (ch.7's existing pop thunk).
- `LEAVES last ~15s while the ch.17 claim owned a hand (owned=...): MaintainOptimalRange x12, ...` -- per actor,
  composite nodes left out.
- `H gate0x0F armed= seen= claimed= engineYes= engineNo= wouldRefuse= | leaves armed= claimedActs= equipLeaf=
  equipWouldDeny= | unreachable seen= claimedRuns= out ok/failed/interrupted/other= | lines= dropped=` every
  ~30 s, zeros included (RULE C).
- Cost: act()/pop() run once per node ENTRY, not per frame. Per leaf act of any combat actor: one hash lookup,
  the ControlledCount pre-gate, one handle resolve and one RCU claim read; claimants add one short lock. The
  0x0F seat runs per inventory evaluation. With any claim live, the unclaimed path still costs 1-2 handle-table
  lookups per leaf act (the actor resolve); no form lookup, no allocation, no log (review F3).

**FIELD CHECKS (next session, principle 5, NOT YET OBSERVED):**
1. Startup: `[ranged-probe] Ranged CheckShouldEquip (slot 0x0F) OBSERVED on vtable ...` (it should say the slot
   held the disassembled base function) and `[ranged-probe] ARMED ... EquipObject observed, EquipRangedWeapon
   observed, CheckUnreachableTarget outcome observed`. No `REFUSED` / `NOT observed`.
2. **marth's test:** a melee-only follower (MFO declaration owning both hands with melee weapons) carrying a bow
   and arrows, against a FLYING dragon. Stand somewhere safe (open ground, not a cliff edge) and let the fight
   run 2-3 minutes with the dragon airborne for at least part of it. A ground melee fight (bandits) first, for
   a baseline, is useful. Send APMF.log and MFO.log with rough clock times of take-off / landing.
3. What the log must show: `SELECT-GATE ... 'Glass Bow' engine=YES ... phase2=WOULD-REFUSE here` lines (the seat
   runs for the claimant, which pass sites fire, how often); `EQUIP-LEAF ... class=Ranged ... sink=WOULD-DENY`
   in step with the MFO/APMF `equip-obs ... verdict=deny name='Glass Bow'` lines; the LEAVES summaries (which
   ranged / melee leaves run while the swords are owned); `UNREACHABLE-CHECK` lines while the dragon flies
   (does the check run at all for this actor, and does it end REACHABLE / FAILED / INTERRUPTED).

Review (tier A, 827f320): F1 fixed in this branch; F2-F6 deferred as APMF-B36 (Docs/REVIEW-BACKLOG.md). **F2 is a
PHASE-2 PREREQUISITE:** the deny must refuse to install unless slot 0x0F holds the disassembled base.

**What decides the phase-2 design:**
- If `SELECT-GATE` fires for the claimant with the bow at `set118-*` (and/or `set148-*`) and `wouldRefuse`
  tracks the equip-obs refusals, phase 2 = answer NO at this same seat (Ranged vtable 0x0F, engine answer
  first, NO only for a ch.17 claimant whose sink verdict is WOULD-DENY): same shape as `ShieldEquipGateThunk`,
  keyed on ch.17 instead of perks. If the claimant's bow never reaches the seat (e.g. only `pre-loop` fires),
  the selection path differs from the disassembly and the seat must be re-derived before any deny.
- If `UNREACHABLE-CHECK` never runs for a sword-holding claimant while the dragon flies, or always ends FAILED
  (gate <= 0), removing the bow alone will not produce the engine's unreachable handling: MFO's tier-B
  fallback (skip / leash-tighten a flying foe for a melee-declared follower) is needed as well.
- The LEAVES summary under the ranged plan versus the baseline shows whether the tree leaves the ranged branch
  once the bow can no longer be admitted (for phase 2's field check).
- Same question for the Shield: if `EQUIP-LEAF ... class=Shield ... WOULD-DENY` recurs, the same deny belongs
  on the Shield vtable's 0x0F too (ch.17-keyed, alongside or instead of the TASK2 preference). Out of scope here.

## HEAD OF WORK 2026-09-29 -- ch.12 IDLE ENTRY CONFIRMATION, branch `fix/apmf-idle-confirm`, NOT merged

Field 2026-09-28 (`field0928c`, APMF.log.1 20:14:34): an IdleLockPick for Cicero was logged "ANIMATION CONFIRMED"
on the combat graph's own events (IdleStop +2961 ms, tailCombatState, attackStop, Pie x5) and never played:
`Idle.cpp` counted ANY graph event. Now an accepted play is CONFIRMED only when the actor's graph raises one of
the idle's own ENTRY events, read per play from the actor's behaviour graph (see MAP.md Idle.cpp row). No ABI
change: the result reaches the client through claim liveness (NOT CONFIRMED / NO TRANSITION end the claim).
Offline (vanilla + Tuxborn Nemesis graphs, 17 graphs, ~6000 nodes, 2511 transitions, 0 blind spots):
IdleLockPick -> MT_BehaviorGraph>InteractionObjectState, entry {IdleOffsetStop, OffsetStop}; IdleGive ->
MT_State>NonOffsetIdles, entry {IdleOffsetStop} (source exit; no enter event). Both are SHARED events (WEAK): a WEAK confirmation still keeps the claim live (APMF-B35 R2-4, OPEN).
Kill switch `[Idle] bIdleConfirm` (default 1). Tier A (new engine-structure read).
**Field checks (next deploy):**
1. Startup: `[ch.12] idle entry confirmation armed` (not `NOT ARMED` / `OFF`).
2. Each play's `REQUESTED -> PlayIdle returned TRUE ... Confirmation waits for: entry events [...]` line (for
   IdleGive, whose only events are its source state's exit events, it reads `source-exit events [...]`) shows
   the walk as `(complete)` with non-zero graphs/nodes and no `OUT-OF-RANGE event id` / `EVENT ID SPACE BROKEN`.
   If it shows unlinked references or zero transitions for IdleGive / IdleLockPick, the runtime template read
   differs from the files (stop and diagnose; do not trust NO TRANSITION lines).
3. A real lockpick: `ANIMATION CONFIRMED (WEAK evidence ...) -- ... 'IdleOffsetStop' at +X ms`, and the Release
   line `Entry: CONFIRMED ...` with IdleStop about 5600 ms after the entry. marth SEES the animation.
4. A lockpick attempted in combat / weapon drawn: `ANIMATION NOT CONFIRMED -- none of its entry events arrived
   in 3xxx ms of world time ... Harbinger ends the claim`, and MFO logs `idleEnded` (nothing unlocked).
5. LOTD / crate deposits (IdleGive) still complete: CONFIRMED lines, no NO TRANSITION.
6. Pause in a menu during an idle: no NOT CONFIRMED caused by the pause (world-time window).

## HEAD OF WORK 2026-09-28 -- PASSIVE GATE PROBE 2 (`[travel-gate2]`), branch `feat/apmf-gate-probe2`, NOT merged

Loot round M3 prerequisite (batch L). The 2026-09-26 field logs (Harbinger c0f0e43) could not pick a
reachability signal: every ACTIVATOR reads `GetOpenState == Closed` (weapon racks, mannequins and the Dawnguard
gates, which are PLACED OPEN per their `default2StateActivator` VMAD), no stall sat next to a gate, and the
repeated blocks were a vendor chest under the floor and an item 640u above the stall. Probe 2 logs, per
BLOCKED leg, what a reachability query would have to rely on. OBSERVE-ONLY, no ABI change, `[Travel]
bGateProbe2` (default 0 since v0.9.10). Code: `channels/Travel.cpp` `GateProbe2` (see MAP.md).
- **Logged:** (1) the destination position, on-mesh or not, the vertical gap to its triangle; (2) navmesh form
  id + triangle index + flags at the stall and at the destination, that mesh's doorPortals / closedDoors /
  obstacles / triangleToObstacleMap sizes and whether the triangle is a map key; (4) every DOOR / ACTIVATOR /
  Obstacle-flagged ref whose BOUND BOX is within 160u of the stall->destination segment, with the base's
  plugin, the behaviour graph's OpenClose state machine state (template and clone) and the Havok body
  (in world, layer, motion type, height of the body node over the ref origin). One compact line + a detail block.
- **Not logged: (3) the engine's own path goal.** No layout for `MovementControllerNPC` -> MovementPathManager
  -> `BSPathingSolution` exists in any CommonLib (fork or alandtse). Chain to RE, both images: Actor
  `movementController` (+0x148 runtime data) -> `MovementPathManagerArbiter` (vtables AE 245850 / SE 294495) ->
  `MovementPathManagerAgent` (AE 245842 / SE 294491) -> the current `BSPathingSolution` -> its last
  `BSPathingLocation`. The engine does have a closest-point solve (`PathingRequestClosePoint` RTTI), which is the
  suspected cause of the under-the-item stalls. Its own brief.
- **Verified (both runtimes, spec.json layout_facts + 3 new vtable rows, 189/189):** BSNavmesh member offsets
  from its destructor and GetEdgeVertices; Havok members from the engine's hkClassMember reflection; the
  Bethesda wrappers from their destructors / vtables. `BShkbAnimationGraph.behaviorGraph` (0x208) is the one
  read NOT disassembled: it is used only when it equals `characterInstance.behaviorGraph` and carries the
  verified hkbBehaviorGraph vtable.
- **FIELD CHECKS (principle 5, NOT YET OBSERVED):**
  1. `[travel-gate2] probe 2 ARMED` at startup.
  2. Every BLOCKED leg has one `[travel-gate2] ... BLOCKED at` line and its `stall:` / `dest:` lines. Note the
     `us` cost. The Fort Dawnguard vendor-chest stall should read dest OFF-MESH or a large negative gap.
  3. **marth's controlled lever-portcullis test** (the decisive one):
     a. Pick a vanilla lever portcullis with loot behind it, player on the lever side (e.g. a Nordic ruin
        `NorPortcullis` / `NorPortcullisLarge01` with a `NorLever01`). Two or three followers, a loot rule that
        wants the items behind it (valuables or gold). Fresh load, gate CLOSED (never touched this load).
     b. Stand still on the lever side and let the followers try. Wait for `[travel-leg] ... ABANDONED ...
        BLOCKED` and the `[travel-gate2]` block that follows (need at least one; two is better).
     c. Pull the lever. Wait until the gate is fully up (about 5 s). Do not move far.
     d. Let the followers try again (the loot re-admit, or walk off 20 m and back to re-trigger the scan).
        If a leg blocks again, that is data too.
     e. Pull the lever again to close it, repeat b once.
     f. Send the APMF.log and MFO.log, and say roughly when (clock time) each lever pull happened.
     What the logs must answer: does the gate appear in the segment list; does its graph state read
     Closed vs Opened; does its body's `inWorld` / `dz` change with the lever; is the stall triangle
     `triMapped=true` or `obstacleMap` non-zero while closed. Whatever changes with the lever is the signal
     the reachability query (M3) will use.
  MFO adoption: none needed (log only).
- **Before the release cut:** `bGateProbe2` goes to 0 in `APMF.ini` (it is 1 only for the field test).
- **Travel.cpp split required before further Travel work** (2494 / 2500 lines; REVIEW-BACKLOG APMF-B33).
- Closing round (tier-A review CLEAN, nothing above SEV-3): each NavMesh is held by a strong ref while read, the
  navmesh-safety comment now credits game-thread serialisation (obstacle cuts are copy-on-write), one
  triangle+vertex budget per probe, and the graph state prints the live CLONE first with the template labelled.

## HEAD OF WORK 2026-09-25 -- ch.12 IDLE v2 (`kIntent_Idle` + a form and a target, ABI v17), branch `feat/apmf-idle-v2`, NOT merged

Harbinger H1, batch L, tier A (ABI). Shared by MFO lockpicking (ClickUp 86e3edgha) and the LOTD deposit
(86e3edghj). marth: proper animations are required for ALL actions.
- **What:** `param.form` = a TESIdleForm, `param.target` = an optional ref. Engage (and each Repoint / owner
  change) = ONE `AIProcess::PlayIdle(actor, idle, target)`, posted past Publish and re-validated on the game
  thread. Release = ONE `IdleForceDefaultState` only when the idle is HELD. INVARIANTS #0 (c) text updated.
  ABI v17 = new semantics on the existing fields only (no struct, slot, field or intent). `form` 0 = v1,
  unchanged. An APMF older than v17 IGNORES the form (plays v1): clients must check `abiVersion >= 17`.
- **Binding (both images):** the fork's PlayIdle = `SetupSpecialIdle(process, actor, kActionIdle=64, idle, 1, 0,
  target)`, `RELOCATION_ID(38290, 39256)` = SE `0x64B140` / AE `0x6DDE70`. The engine's Papyrus Actor.PlayIdle
  native (AE 55105 / SE 54395) makes the identical call. Returns false on a null `process->high`, on a failing
  idle condition (arg5), and may return TRUE on a QUEUED idle. Verified row `Idle.AIProcess.SetupSpecialIdle`,
  186/186, `SeatVerified` in `apmf::idle::Install`.
- **Held:** no usable loop flag (IDLE DATA loopMin/Max 0; `IsIdlePlaying` is an engine stub). Held = accepted
  AND the actor's graph has not raised `IdleStop` since the call (per-actor anim sink; mt_behavior: MT_LockPick
  is single-play with IdleStop at clip end, ~5.6 s, and InteractionObjectState raises IdleStop on exit).
- **Crouch finding (for clients):** sneak locomotion is inside MT_Default_State; IdleLockPick is an
  unconditional root wildcard, one standing clip. From a crouch the NPC stands for the idle and resumes
  sneaking after. No kneel in vanilla. `IdleActivatePickUpLow` is REFUSED against a container (its own
  IsCarryable condition on the target).
- **Ends:** refused / unplayable idle, owner death (`Poll`), Release, unload, load / revert (`ResetAll`).
- **Closing round (review CLEAN, nothing above SEV-3):** F1 the Release reset is never sent while
  `GetSitSleepState() != kNormal` (furniture); F2 `[Idle] bIdleV2` (default 1) in `APMF.ini` refuses form
  claims at the call; F3 a form-free owner change over a v2 idle runs the same guarded reset and drops the entry.
- **FIELD CHECKS (principle 5, NOT YET OBSERVED):**
  1. `ANIMATION CONFIRMED` for IdleLockPick on a follower.
  2. **"Held" is INFERRED from `IdleStop`:** a one-shot idle's Release line must list `IdleStop` in its tag
     list and say `not held`. If it never appears, every idle is treated as held (reset at Release, guarded).
  3. A crouched follower stands for the pick and resumes sneaking after.
  MFO adoption is a separate brief (mirror `APMF_API.h` v17).

## HEAD OF WORK 2026-09-25 -- ch.23 PURSUIT LEASH (`kIntent_PursuitLeash`, ABI v16), branch `feat/apmf-pursuit-deny`, NOT merged

ClickUp 86e3ex5ve, batch L, tier A (new engine seat + ABI). From MFO's confidence / leash assessment: MFO has
no in-combat leash; the engine chases a foe at any distance from the player.
- **What:** intent 23, channel `channels/PursuitLeash.cpp` (arbitration), enforcement in `core/ActionGate.cpp`
  on ch.7's leaf seats. The client names {actor, anchor = `param.target`, radius = `param.fval`}. ABI v16 = the
  intent only (no struct, slot or field). **Closing round F2 (coordinator's decision):** the first draft was a
  ch.7 category bit (`kCombatActionCat_Pursuit`); it is withdrawn (v16 never released) so the leash has its
  OWN arbitration, independent of ch.7's offense/cast winner, and an older APMF refuses it by name.
- **Leaves (both unpacked images, by the CombatPath type each builds):** goal = the combat TARGET: Advance,
  Reposition, Chase (Generic<FindTargetLocation> -> Ref); PursueTarget, Stalk (Standard|Flight -> Ref); Flank;
  FlankDistant; Surround; MaintainOptimalRange; FindAttackLocation. Goal = the group's SEARCH CENTRE
  (closing-round F1): Search, SearchCenter, SearchLocation, SearchWander (`NodeObject1<T,
  COMBAT_SEARCH_PRIORITY>`, the 'Search' tree Low Combat's Search branch uses; AE vtables 214189 `0x18E7718` /
  214215 `0x18E7878` / 214176 `0x18E7668` / 214202 `0x18E77C8`, SE 267082 `0x16A2090` / 267084 `0x16A21F0` /
  267081 `0x16A1FE0` / 267083 `0x16A2140`); the centre is `CombatGroup+0x100` (valid when `+0x110` != 0), read
  exactly as SearchCenter::Enter reads it (AE 49520 / SE 48536). ReturnToCombatArea and SearchInvestigateDoor
  are documented gaps (audit gap 14).
- **Rule:** deny while actor->anchor > radius AND goal->anchor > actor->anchor (same cell/worldspace, live anchor).
- **Two seats:** act() = the ForceFail pair; update() = vtable slot 0x04 on the 14 leaves, ending a running leaf
  through the engine's own `SetFailed(thread,1)` + `Ascend(thread)` (AE 47496/47484, SE 46240/46229). INVARIANTS
  #18 "the update() half". Arms only with both halves on all 14. Tier-A review PROVED the update seat and the
  TLS/control identity (cited in `core/CombatBehaviorRE.h`) and found the re-selection spin bounded (every
  Repeat has a delay > 0).
- **Verified rows:** ten leaf rows list slot 0x04; four new search vtable rows; function rows
  `ActionGate.Pursuit.SetFailed` / `.Ascend`. 185/185 both runtimes.
- **Found on the way:** the 2026-09-03 T1 probe "SetFailed" crash called 0x5572A0 = id 33171, the data-stack PUSH.
- **Accepted over-deny (F4, backlog APMF-B32):** back-off moves toward the anchor (MaintainOptimalRange,
  Surround's Retreat) are denied too past the radius; the actor stands still.
- **Principle 5, NOT YET OBSERVED:** the `[ch.23] pursuit H` heartbeat counts every leash leaf's act() for any
  actor. The first field log must show non-zero `seen`, then `DENIED at act()` / `ENDED at update()` with
  `update-anomaly=0`, and the follower stopping at the radius without freezing, before MFO relies on it. MFO
  adoption is a separate brief (its `APMF_API.h` must be mirrored to v16).
- **Ends:** Release, outranked, load / revert (`ResetLeash`), unload. A dead owner runs no tree.

## HEAD OF WORK 2026-09-25 -- ch.22 COMBAT RE-ENTRY DENY (`kIntent_CombatReentryDeny`, ABI v15), branch `feat/apmf-reentry-deny`, NOT merged

ClickUp 86e3ex5v9, batch L, tier A (new engine seat + ABI). From MFO's confidence / leash assessment: a
retreating follower is pulled back into combat by the engine every tick, so MFO re-issues `StopCombat` every
tick (the churn MFO's INVARIANTS #22a forbids). With a deny claim held, the client calls `StopCombat` ONCE.
- **What:** intent 22, channel `channels/CombatReentryDeny.cpp`. The client names {actor, window seconds}
  (`param.fval`; 0 = 10 s, clamped to 120 s). While the winning claim holds and its window runs, every engine
  `StartCombat` for that actor is refused (closing round F2). `INVARIANTS #0 (h)` (seven
  conditions) is the amendment. MFO adoption is a separate brief.
- **Engine facts (both unpacked images):** a `CombatController` is built only by CombatManager AE 46873 /
  46874 (SE 45573 / 45574), whose only callers are inside `Actor::StartCombat`; the ctor's one other caller
  (AE 37650 / SE 36642) is the save-load rebuild. So every entry (detection, attacked, ally, group join,
  script, mod) is `StartCombat` with that actor as `this`. StartCombat is non-virtual with ten callers per
  runtime (patching it or them = #17 call-site patch). Its fourth refusal check is the VIRTUAL `IsDead(true)`
  on `this` via Character slot 0x99 (AE call `0x6B69C4` / return `0x6B69CA`; SE `0x625242` / `0x625248`), before
  its spinlock, re-arm equip and every side effect; a true answer goes straight to `return false`.
- **The seat:** write_vfunc on Character slot 0x99 (AE `0x674ED0` id 37483 / SE `0x5E3160` id 36484,
  `bool(const Actor*, bool)`), chained; answers "dead" only when `_ReturnAddress()` is that one site. ch.21's
  own StartCombat passes (thread-local `ClientEntryScope` in `CombatEntry.cpp::Enter`). Candidates rejected:
  a #17a call-site seat at the internal CombatManager calls (leaks StartCombat's pre-build side effects on
  every retry), a StartCombat entry detour or ten caller patches (#17), the ch.20 slot-6 seat (never runs out
  of combat: no controller, no UpdateTarget), writing the boolFlags bit 11 (engine-state write + undo).
- **Verified rows:** Character row now lists slot 0x99; new call-site row
  `ReentryDeny.StartCombat.SelfIsDeadCall` (StartCombat's signature + 11 bytes `B2 01 48 8B CF FF 90 C8 04 00 00`
  at +0x8F AE / +0x8D SE, byte-checked again at runtime). 179/179 both runtimes.
- **Principle 5, NOT YET OBSERVED:** the first field log must show `[ch.22] seat OBSERVED` and, for a claimed
  retreat, `FIRST DENY` and no `DENY MISSED`, before MFO relies on it. Known miss path: a DLL wrapping slot
  0x99 after APMF with a non-tail call (Engage warns once when the slot is not ours).
- **Ends:** `window elapsed` / `owner dead` (Poll, EnqueueRelease), Release, outranked, load / revert
  (`ResetAll`). Nothing written, nothing undone.
- **ABI v15** adds the intent only (no struct, slot or field; `fval` is an existing field).
- **Closing round (tier-A review clean, nothing above SEV-3; review log agentlogs/review-apmf-reentry.md):**
  F1 -- both INTEGRATION recipes (ch.22 retreat, ch.21 enter + pin) treat a handle that has never read live
  as PENDING, not ended (the claim applies at the next Drain; `IsClaimLive` reads the published snapshot);
  the retreat calls `StopCombat` on the first tick the claim is live. F2 (option a) -- while the window runs
  EVERY StartCombat for the actor is refused, including the in-combat target-add; only ch.21's
  `ClientEntryScope` passes; the seat reads no actor state (removes the controller-pointer race with a
  cross-thread StopCombat). F3 -- the window runs from the claim's OWN request / last Repoint
  (`NoteRequest` / `NoteRepoint` from ControlMap, `Settle` after Publish), so a takeover gets only the
  remainder and ends at once if none. F4 -- every Engage / Repoint line names the slot-0x99 owner and warns
  per claim when it is not ours.

## HEAD OF WORK 2026-09-25 -- ch.21 COMBAT ENTRY (`kIntent_CombatEntry`, ABI v14), branch `feat/apmf-combat-entry`, NOT merged

ClickUp 86e3940zb, batch L, tier A (new engine call + ABI). marth approved 2026-09-25: a third-party modder
needs to make an NPC fight a target, and MFO's hidden "nearest visible enemy" gambit (86e3errnu) will use it.
- **What:** intent 21, its own channel `channels/CombatEntry.cpp`. The client names {actor, target}; one frame
  after the claim is published Harbinger calls `Actor::StartCombat(target, nullptr)` ONCE on the main thread
  (one more per Repoint / owner change). No hook. Entry + the ch.20 pin (same target) = the NPC fights that
  target. `INVARIANTS #0 (g)` (eight conditions) is the amendment.
- **Engine facts (both unpacked images):** StartCombat 1.6.1170 id 38561 `0x6B6930` / 1.5.97 id 37608
  `0x6251B0`, `bool(Actor* this, Actor* target, CombatGroup* join)` -- r8 is a group to join, nullptr is the
  engine's own usage (AE 40814 `xor r8d, r8d` at `0x7505A3`). New controller path: CombatManager AE 46873 /
  SE 45573 builds group + controller then `CombatGroup::AddTarget` (AE 44704 / SE 43482); if AddTarget fails
  the controller is destroyed and StartCombat returns false. Already in combat: AddTarget only (result
  ignored), no SetTarget. StartCombat dereferences `currentProcess` unchecked, so the channel never calls it
  for an actor with no process. StartCombat builds NO Fixed selector (its ctor AE 47197 is built by AE 40814
  and 48846 only).
- **Release / end:** one call per declaration (a Repoint is a declaration), never re-entry on Harbinger's own
  initiative; release calls NO StopCombat (the fight is engine state; stopping it is an undo and would also
  end combat the actor has for its own reasons). **Round 2 (coordinator, marth's ch.20 ruling): never live and
  inert.** The claim ENDS with a logged reason on an engine refusal (`engine refused entry: <cause if known>`),
  an entry that cannot be attempted (target not an Actor, actor unloaded / no process / dead, target gone),
  the fight ending (`combat ended`: the actor's `combatController` POINTER is null after a successful entry --
  pointer only, `IsInCombat` is not used because it reads `[cc+0x43]`), owner dead, or target dead / disabled /
  unloaded / unresolvable. A retry is a NEW request. The post-call group-membership read is GONE (on a new
  fight membership == the true return; already in combat it is not read), so ch.21 dereferences no
  controller or group. Not saved.
  **Round 3 (tier-A review clean, one SEV-3):** F1 -- when the engine ended the fight or refused the entry,
  a rival claim taking over with the SAME target does not re-enter; it ends with the same reason (kept per
  actor and target until the last combat-entry claim is released). F2/F3 -- the INTEGRATION recipe claims
  entry + pin together and watches only `IsClaimLive` (no `IsInCombat`, a controller dereference), and warns
  that on the already-in-combat path `ENTERED` does not prove the target was added (watch the pin's "NOT a
  combat target" line). F4 -- refusal label tests `IsDead(true)` as the engine does. F6/F7 deferred as
  APMF-B30 / APMF-B31.
- **ABI v14** adds the intent only (no struct, slot or field). The H1 lockpick/LOTD idle work pencilled at v14
  below must take v15.
- **APMF-B26 (StopCombat seat) NOT BUILT -- stop-and-report.** The disassembly says a 0xE5 seat sharing a
  per-actor lock with the ch.20 seat does not close the race: (1) after the selector seat returns,
  `UpdateTarget` keeps using the controller and the selector object itself, both freed by the controller's
  destructor, so a lock around the seat window only moves the crash; (2) holding it across the whole
  `UpdateCombat` (the ch.20 0xE4 observer) means holding a lock across engine code that takes CombatGroup
  locks, while CombatGroup code itself calls StopCombat (AE 44717 +0xF8, 44758 +0x97; 35 indirect 0x728
  call sites on AE) -- a deadlock risk unless every site is proven lock-free, plus same-thread re-entry;
  (3) the controller is also freed WITHOUT StopCombat by the actor AI-reset path (AE 37653 +0x91 / SE 36645,
  reached from AE 40270). Trade-off reported to the coordinator; B26 stays accepted.
- **Seat guard:** exact 1.6.1170 / 1.5.97, VR refused, `[CombatEntry] bCombatEntry=1`, `SeatVerified` on
  StartCombat (new row `CombatEntry.Actor.StartCombat`; 178/178 on both runtimes). Sync refusal: channel
  unavailable, form 0, self, player as the actor.
- **State:** CI-only, not field-run, awaiting the tier-A Opus review. First field log must show `ENTERED` with
  `Target is a combat-group target: yes`, then the ch.20 `FIRST SOURCE DENY` once the pin is claimed, and an
  `entry ended: combat ended` when the fight is over.

## HEAD OF WORK 2026-09-25 -- ch.20 TARGET PIN (`kIntent_TargetPin`, ABI v13), branch `feat/apmf-target-pin`, NOT merged

ClickUp 86e3cr9u7, tier A (new engine seat + ABI). marth approved 2026-09-25 ("yes, start the target pin").
- **What:** a new intent (20, its own channel `channels/TargetPin.cpp`, not a v2 of ch.19). The client claims
  {actor, target}. **Round 2 (marth: "APMF offers pinning, it must block engine pinning"):** the pin is now a
  SOURCE DENY -- APMF answers the engine's own `CombatTargetSelector` (Standard + Fixed, vtable slot 6,
  called by `CombatController::UpdateTarget` inside `UpdateCombat`) with the WINNING claim's target, only when
  the engine answered non-zero and the target is in `combatGroup->targets`. The first cut's post-update rewrite
  is gone; slot 0xE4 is hooked OBSERVE-ONLY to log a source-seat miss or an overwrite. Never enters combat.
  **Round 3 (marth: "If APMF can no longer track the target, it's lost, and dropped"):** a target LOST
  (`kTargetLost`, CombatTarget u16 +0xA6 bit 1), dead, disabled, unloaded or unresolvable, or a dead owner, ENDS
  the pin -- `targetpin::Poll()` on the Arbiter seat releases the claim with the reason logged. A target not yet
  in the group only pauses the pin. The observer now judges a miss only on a real update (live actor, controller
  before and after, seat not declining).
- **ABI v13** adds the intent only: no struct, no slot, no `APMF_Param` field (the v10 shape). A v13 client on an
  older Harbinger is refused ("no channel serves intent 20"). **The H1 lockpick/LOTD idle work pencilled at "ABI
  v13" above must take v14.**
- **Rules:** `INVARIANTS #0 (f)` (seven conditions: source deny, only among the engine's own combat targets).
  Deny audit row 20: source deny YES; open = not yet OBSERVED running (principle 5), a competing framework's
  write undenied (row 6 gap; MFO's own hook overrides until MFO defers, APMF-B27), cross-thread StopCombat
  accepted (APMF-B26).
- **Seat guard:** exact 1.6.1170 / 1.5.97, VR refused, `[TargetPin] bTargetPin=1`, `SeatVerified` on all three
  vtables (two new rows, CombatTargetSelectorStandard / Fixed; 177/177 on both runtimes). Claims are refused
  synchronously while the seats are down.
- **State:** CI-only, not field-run, awaiting the tier-A Opus review. The MFO side (retire `Targeting.cpp`'s pin,
  become a client) is a separate brief.

## ✅ SHIPPED v0.9.10 (cut 2026-09-29) -- KEEP A FOLLOWER OUT OF THE FIGHT, LEASH IT, AND PLAY AN ANIMATION AT A TARGET

GitHub tag `v0.9.10`. DLL `f904359a…` (CI run 36612695163, main 3c38409). The esl is still required. NOT on Nexus yet: marth uploads. Field status is in the CHANGELOG v0.9.10 block: ch.22/ch.23/idle v2/gate probe 2/log rotation ran in the field; the idle entry confirmation and the ranged probe did not. Pre-release probes reset: bGateProbe2=0, bRangedSelect=0 (INI + code). The release was cut with `release.sh --run 36612695163` (the new run selector). Cast-animation work (fix/apmf-cast-instant-caster, feat/apmf-castertype-probe) is NOT in this release: marth's release gate says no further release until every in-combat cast is animated.

## ✅ SHIPPED v0.9.9 (cut 2026-09-25) -- START A FIGHT AND PIN THE TARGET (ABI v14)

GitHub tag `v0.9.9`. DLL `c24dba59…`, esl unchanged (still required). NOT on Nexus yet: marth tests first. Not field-run.
- ch.20 kIntent_TargetPin (v13): source deny at CombatTargetSelector slot 6 (Standard + Fixed); combat-group targets only, not kTargetLost; ends itself on lost / dead / disabled / unloaded / owner dead; the 0xE4 hook is a watcher (SOURCE SEAT MISSED / OVERWRITTEN).
- ch.21 kIntent_CombatEntry (v14): one engine StartCombat(target, nullptr) per declaration; ends itself on refusal / combat ended / target gone; no re-entry after the engine gave up on that target.
- INVARIANTS #0 (f) + (g). Accepted: APMF-B26 (a concurrent StopCombat, not closable by a seat).
- Field checks: `FIRST SOURCE DENY` with zero `SOURCE SEAT MISSED`; `[ch.21] ... ENTERED`. MFO client: feat/mfo-target-pin (in review).

## ✅ SHIPPED v0.9.8 (cut 2026-09-24) -- TRAVEL TO A POINT, LEG STATE (ABI v12), STARTUP ADDRESS CHECK

GitHub tag `v0.9.8`, stamp `e58b76c`, CI 36085981607, manifest `ae8e6f5`. DLL `8dfb63da…`, esl `78a3e6a4…` (unchanged, still required). NOT on Nexus yet: marth tests first.
- ABI v11: position cast (ships OFF, `bPositionCast = 0`; no animation, so not an endpoint; projectile spells refused), FindEmptySpace / FindHostilesInSpace, travel to a point, XMRK marker co-save (markers dumped on load).
- ABI v12: `GetTravelLegState` -> 72-byte `APMF_TravelLegInfo` (frozen `kTravelLegInfoV12Size = 72`): blocked from accumulated Movement Blocked time, blocker kind (actor vs static), gait bits, passive gate probe.
- CommonLib = our MIT fork `mit-3.7` (F1): startup self-check, 175 verified rows, fails closed on unknown builds.
- Pairs with MFO v2.0.13. NEXT: M3 reachability query (after gate-probe field data), H1 shared lockpick/LOTD idle at ABI v13.

## ✅ SHIPPED v0.9.5 (cut 2026-09-22) -- TRAVEL, SCOPED EQUIP AUTHORITY, AND THE FIRST SHIPPED PLUGIN

**Current version: v0.9.5.** Cut off `main` at `563f0d2` (the ch.19 travel merge). ABI **v10**.
Everything below this section that is dated 2026-09-15 or later is IN this release and is no
longer pending work, whatever its own "NOT merged" wording said when it was written. APMF stays
in the 0.x line until every planned facet is in the API, so this is a point release, not a
candidate for 1.0.

**Written AT the cut, before the tag exists.** This branch prepares v0.9.5: the consolidated
changelog, `release.sh`, this section and the README install notes. `./release.sh 0.9.5` has NOT
been run, so no version stamp, no tag and no zip exist yet. "SHIPPED in v0.9.5" below means "is
in this cut", not "is on Nexus". Update this paragraph when the tag is pushed.

**What v0.9.5 contains** (per-item detail stays in the HEAD OF WORK sections below, which are
the design record and are not repeated here):

1. **ch.19 `kIntent_Travel`** (ABI v10, `channels/Travel.cpp`, `core/PackageData.*`). Arrival-only,
   combat cancels, reference or cell destination, 50-512u radius, 120 s stuck net. **Ships
   ACTIVE (no observe mode exists: Harbinger receives commands, so the off switch is a mod not claiming). Not field-run.
2. **ch.17 equip authority, v7 through v9** (`channels/EquipAuthority.cpp`, `core/EquipSink.*`).
   Declared worn set, per-item hand (`SetEquipSetEx`), scoped ownership and per-category deny
   (`SetEquipScope`), governed form types, player-menu agency, `IsEquipAuthorityEnforced`, and a
   refusal when the seat is down. **Ships OBSERVE-ONLY** (`bEquipObserveOnly=1`). One deck observe
   run happened on the v8 build. v9's scope work and the path-naming round are NOT field-run.
3. **The 1.5.97 placement pass.** `core/CastClassify.cpp` seat 0 and `core/AiCastSeats.cpp` GROUP C
   open on 1.5.97 as well as 1.6.1170, both behind EXACT-VERSION gates. Not field-run on either
   runtime. 1.7.104 still has nothing placed.
4. **The equip path table is named** on both images (AiCommand x5, DropObject, PickUpObject,
   BoundItem, ProcedureEat, InventoryReequip, StartCombat). Two ids stay `Unknown` on purpose.

**APMF NOW SHIPS A PLUGIN, AND EVERY DEPLOY AND EVERY RELEASE HAS TO CARRY IT.** The archive is
three files, not two:

| in the zip | from |
|---|---|
| `SKSE/Plugins/APMF.dll` | the green CI run's `APMF-dll` artifact |
| `SKSE/Plugins/APMF.ini` | `Data/SKSE/Plugins/APMF.ini` |
| `APMF.esl` (zip ROOT, the virtual `Data/`) | `Data/APMF.esl`, regenerated by `APMF_GenerateESL.py` |

`APMF.esl` is ESL-flagged (TES4 flag 0x200), one master (Skyrim.esm), overrides nothing, ~2.5 KB
(2491 bytes), FormID band frozen at 0x800-0x807. **It must be ENABLED in the load order.** If it
is missing or disabled, ch.19 refuses every `kIntent_Travel` claim synchronously and names the
reason once. Nothing else in APMF depends on it, so an absent ESL costs exactly that facet.
A hand-deploy to the deck that copies only the DLL now leaves travel dead with one log line as
the only sign, so copy all three.

**`release.sh` (new in this cut) is the only way a build reaches the game.** Two phases, same
discipline as MFO's:

- `./release.sh 0.9.5` stamps `project(APMF VERSION ...)` in `native/CMakeLists.txt`, names
  `MinReleaseForAbi`'s "the first release after 0.9.4" placeholder (REVIEW-BACKLOG APMF-B10) in the
  same commit, commits "Bump version to 0.9.5" and pushes. Then wait for CI.
- `./release.sh --run <run-id>` refuses a dirty tree, checks `CHANGELOG.md` has the entry, verifies
  that GREEN `native` run (named by the operator, see below) built the same **native/ TREE** as HEAD (not the same sha, because APMF's CI
  only fires on `native/**` and a docs commit has no run at all), downloads `APMF-dll`,
  **regenerates the ESL and fails if it differs from the committed file**, stages the three files,
  checks each one is present by name, writes `releases/vX.Y.Z/MANIFEST.txt` (commit, ci run id,
  sha256 of dll + esl + zip), zips, and tags. Releases and tags are immutable, nothing is ever
  overwritten. `*.zip` is gitignored, `MANIFEST.txt` is tracked.
- **The CI run is picked by hand, every time (2026-09-29).** Phase 2 used to take the newest green
  `native` run on ANY branch, so a parallel branch build made it refuse (or, with an identical tree,
  pick a run nobody chose). Now `--run <run-id>` is required. A bare `./release.sh` lists the last
  green `native` runs with branch, sha and a mark on the ones whose `native/` tree matches HEAD.
  The run must be `completed/success`, have HEAD's `native/` tree and still hold `APMF-dll`, or the
  release stops before anything is written. `./release.sh --run <run-id> --dry-run` runs exactly
  those checks and stops. The manifest's `ci run:` line now also carries the run's sha.

**QUEUED, and deliberately NOT in this cut.** None of these is started, and none of them is a v2
of travel. Intents stay orthogonal (marth 2026-09-22: "We should avoid combining intents anyway").

- **The target-PIN facet.** A port of MFO's `UpdateCombat` 0xE4 PIN, as its OWN intent.
- **Combat ENTRY.** Its own intent as well. This is the half the third-party hotkey plugin still
  does not have: v0.9.5 walks the follower over there and lets go the moment they are in combat,
  and nothing in APMF starts the fight. Note `Docs/INVARIANTS.md #0`, which forbids a channel from
  calling `Actor::StartCombat` outright. That invariant has to be AMENDED in writing, with the
  deny-set that makes it safe, before combat entry is built. Do not quietly violate it.
- **The seat-verification audit.** Every engine seat APMF installs is proven to EXIST and proven to
  INSTALL. What is not proven, per CLAUDE.md principle 5, is that each one RUNS on a live runtime,
  and the `CombatMagicCasterRestore` episode is the standing reminder of the cost. The audit covers
  every placed seat on BOTH runtimes. The 1.5.97 half of it has a written observable already: the
  `[runtime] 1.5.97.0: cast-classify open, group-C open` line, then `[ch.8b seat 0] CLASSIFY
  installed` plus four `[aicastseats] GROUP C: <class> CalculateScore hooked` lines with
  `nWeaponRefused == 0`. A `REFUSED` line on any class means the per-runtime expected value is
  wrong for that binary. Stop there, do not loosen the check.
- Convenience COMBO intents (one call bundling travel plus combat target plus entry) stay DEFERRED
  until after the full MFO port to APMF is complete. Recognised as reasonable, not refused.

**Still open against what shipped:** the equip-authority observe flip (`bEquipObserveOnly`) is the only one left; ch.19 has no observe mode by design (marth 2026-09-23: Harbinger accepts commands, the off switch is not sending one).
`bEquipObserveOnly`) need a deck run first, MFO's ch.19 and v9 wiring is its own brief in the MFO
repo, and `Docs/REVIEW-BACKLOG.md` APMF-B11..B18 are the deferred SEV-4/SEV-5 findings against this
release's code. APMF-B10 is closed by `release.sh` phase 1.

## HEAD OF WORK 2026-09-22 -- ch.19 TRAVEL v1 (`feat/apmf-combat-engage`)

Branch off `origin/main` (9226f77). **MERGED at `563f0d2`, SHIPPED in v0.9.5. OBSERVE-ONLY
ACTIVE, still NOT field-run.** ABI bumped to v10. Driver: a third-party "hotkey sends my teammates
at that enemy" plugin built on ABI v9 and gave up, because at v9 the public API CANNOT express
"go over there" at all -- ch.6 is arbitration only, ch.9 needs a package the CLIENT ships, and
the travel leg lived only inside MFO. Their plugin fell back to re-pushing `StartCombat` every
3 s at foes the actor had never detected, which is the engine's SEARCH behaviour, not a charge.

**THE CONTRACT, in marth's words (2026-09-22): "it goes to the target 50-100u from it. And
combat interrupts and cancels the movement. That's all."** And: "Move to location is a staple
feature." The hotkey-hunt case is just one caller.

1. **`kIntent_Travel = 19`** (`native/APMF_API.h`). `param.form` = the DESTINATION (REQUIRED)
   -- an object REFERENCE **or a CELL**, decided by the FormID's own record type, no flag and
   no second field. `fval` = arrival radius (0 => 75u, CLAMPED to [50, 512] with the clamp
   logged; not consulted for a cell), `ival` = `TravelFlags`
   (`kTravel_ReleaseOnTargetDead`, which NAMES the default rather than switching it on; the default since v0.9.7 is that a destination alive when targeted ends the leg if it dies, and a corpse never does).
   Intent 18 is skipped, reserved for an attack-selection design that is not yet on main.
   **ABI v10 adds no struct and no fn-pointer slot** -- ch.19 rides the existing
   `RequestEx`/`Repoint`/`Release`, so a v9 client is byte-unaffected and the newest interface
   struct stays `APMF_API_v9`. (It was briefly authored as `kIntent_CombatEngage`; renamed
   because v1 travels and cancels, it does not engage anything. The rename was free: ABI v10
   has never been released -- the newest tag is v0.9.4 -- and MFO's byte-shared copy is still
   at v9 and does not contain the intent at all.)
2. **ONE INTENT, ONE FACET** (marth: "We should avoid combining intents anyway"). An earlier
   cut also filed an internal ch.6 combat-target claim on the client's behalf; **that is
   deleted.** A client that wants ch.6 claims ch.6 -- which is exactly what the third-party
   plugin already did. The ONE internal claim left is a ch.9 `kIntent_OfferPackage`, and it is
   travel's IMPLEMENTATION, not a composed intent: the only way to move an NPC natively is to
   hand the engine a package. It is filed at the CLIENT's basis (new internal reader
   `ControlMap::TryGetOwningClaimBasis`) and RE-FILED on an owner change -- request the new one
   FIRST, then release the old, in one `Drain`, so the offer is never unheld (a claim's basis is
   immutable; `ApplyRepoint` updates the param only).
3. **End conditions: ARRIVAL, the ACTOR ENTERING COMBAT, the destination being gone. Nothing
   else.** "Gone" means dead, disabled or deleted -- **NOT merely unloaded**. An earlier cut
   ended a ref leg the instant `Is3DLoaded()` went false, which forbade by construction the one
   thing a vanilla Travel package exists to do (path across cells to somewhere the actor cannot
   see) and ended every distant leg on the first poll, as a non-failure, before the actor moved
   (Fable round 2 on 3c8adbf, SEV-3). That test is GONE; the arrival compare never needed it,
   since `GetPosition()` is a plain read of `data.location`. A hopeless leg is bounded by the
   combat cancel, the client's Release and the 120 s safety net -- no reachability heuristics,
   and deliberately no cross-worldspace refusal (an interior has no worldspace at all, so that
   test would repeat the same over-restriction). No line-of-sight test and no detection test anywhere in it. The first cut had both,
   and ending on LOS was actively wrong: LOS is GEOMETRY while the engine's combat AI runs on
   KNOWLEDGE, and in the send-them-at-a-visible-foe case it is already true at engage time, so
   the leg ended on the first poll within 250 ms before the actor had moved (Fable tier-3 on
   2d6108f, SEV-3). Detection went with it -- `RequestDetectionLevel` is an UNOBSERVED path for
   this project and the contract does not mention perception. The combat test is
   `Actor::IsInCombat()`, Character vtable slot 0xE3, verified on BOTH unpacked images as a
   null-check of `combatController` plus one byte compare, so an actor the engine has given no
   controller reads FALSE cleanly with no dereference.
4. **The monitor runs on `Arbiter::OncePerFrame`** (the existing confirmed-main PlayerCharacter
   0xAD seat), NOT on `Channel::Tick` -- Tick is field-proven multi-threaded. Plus a 120 s STUCK
   safety net that logs a FAILURE and retries nothing.
5. **`core/PackageData.{h,cpp}`**: MFO's field-run package-input accessor PORTED with its
   RTTI-derived `IPackageData* + 0x10` model, its `GetTypeName()` guard and five
   `static_assert`s against the pinned CommonLib. Uses the Travel template's REAL parameter name
   `"Place to Travel"` (deck-proven 2026-09-03), never the ANAM type `"Location"`.
6. **APMF SHIPS A PLUGIN FOR THE FIRST TIME, and this is why.** marth: "I don't like the idea
   of the esl, but if it's needed." It is needed, and it EARNS itself by serving a staple
   feature rather than one niche case. `APMF_GenerateESL.py` -> `Data/APMF.esl`: 8 Travel PACK
   records (PLDT type 0 "Near Reference", authored radius 75, placeholder ref the DLL
   overwrites), 1 master, ESL-flagged, ~2.5 KB, overriding nothing. **The record body is
   byte-identical to MFO's shipped, field-run `MFO_APMFLootTravelPackage0` apart from the EDID
   string and the authored radius (75 vs 128), both of which are overwritten or ignored at
   runtime.** Vanilla-package reuse was REJECTED (a package's Location lives on the RECORD, so
   borrowing one hijacks whatever quest owns it AND caps APMF at one leg globally; measured:
   1988 of Skyrim.esm's 5961 PACK records instance the Travel template, 1494 already bound to a
   specific NPC/quest, none per-actor-writable). Runtime fabrication was DEFERRED (proven for
   `SpellItem` only; a package's inputs live behind `TESPackageData*`, a shallow copy shares
   them, a deep copy needs classes the pin does not expose, and a dynamic 0xFF package does not
   survive a save while `currentPackage` may point at it).

**INSTALL STORY for `Data/APMF.esl`.** It ships in the same archive as `APMF.dll`, under
`Data/`, beside `Data/SKSE/Plugins/APMF.ini`. ESL-flagged (TES4 record flag 0x200), so it takes
no regular load-order slot -- it uses one of the 4096 light-plugin slots, which is why the
FormID band is frozen at 0x800-0x807. One master (Skyrim.esm). It must be ENABLED in the load
order like any plugin; a mod manager that installs the archive and enables it needs no further
step. If it is missing or disabled, ch.19 REFUSES every `kIntent_Travel` claim synchronously and
names the reason once, so the client's own degrade path runs. Nothing else in APMF depends on
it, so an absent ESL costs exactly this facet.

**THE OBSERVE-MODE GATE, restated because the first version of it was unreachable** (Fable
tier-3, SEV-3): in observe mode `Compose` returns BEFORE any claim is filed and `Poll` never
runs, so there is no package line, no offer line, no nudge and no end reason to read. What an
observe session CAN prove is the client-facing half: per command, one `[travel] ... CLAIMED`
naming destination/radius/flags plus one `[travel-observe] ... WOULD walk to ...` naming
destination/radius/basis, with the values the client meant. That is the gate. **The ordering
evidence comes from any session, because every accepted claim moves the actor.**

**WHAT A DESTINATION MAY BE, and why the boundary is where it is.** marth: "Move to location is
a staple feature." So the facet takes a REFERENCE (arrival = distance <= radius) or a CELL
(arrival = the actor's parent cell IS that cell; distance is meaningless for a cell, so the
radius is not consulted). Everything else is REFUSED, and the boundary was MEASURED: the engine's
own `PackageLocation::AllocateLocation` locType switch was decoded on both unpacked images (SE
`0x441BE0` / table `0x442194`, AE `0x49C9E0` / table `0x49CF94`, case bodies identical). Case 0
reads a 4-byte HANDLE and case 1 an 8-byte POINTER -- which is why `SetTravelTarget` and
`SetTravelCell` are separate functions writing different members of the same union. Cases 4, 5, 7
and 10 jump straight to the epilogue (the engine does not implement them); 2, 3 and 12 read no
payload; 6 resolves against the actor's own linked ref; 8/9 resolve against the owning quest's
aliases, which our QNAM-less record cannot use without hijacking a quest.
**A WORLD POSITION IS A HARD NOT FOUND**, proven three ways: `PackageLocation` is 0x18 bytes with
an 8-byte union and no coordinate field; the on-disk PLDT is 12 bytes in ALL 1988 vanilla
Travel-template instances in Skyrim.esm; and no switch case reads coordinates out of the struct.
Vanilla's idiom is an XMarker REFERENCE, so that is what a client passes, and a claim carrying
`param.pos` is REFUSED rather than reinterpreted.

**FUTURE FACETS, named so nobody builds them into this one.** Target PINNING (a port of MFO's
`UpdateCombat` 0xE4 PIN) and COMBAT ENTRY are becoming their OWN intents -- explicitly NOT a v2
of travel. Intents stay orthogonal. Convenience COMBO intents (one call bundling, say, travel +
combat target + entry) are a RECOGNISED and reasonable idea and are **DEFERRED until after the
full MFO port to APMF is complete** -- not refused on principle. Until then every facet ships on
its own intent and a client that wants two behaviours claims two intents. No combo intent is
designed or slot-numbered now.

**Duplicated from MFO, for a later consolidation:** MFO's `native/Packages.cpp`
`FindInput`/`ReadLocation`/`SetAPMFLootTravelTarget` and its four `MFO_APMFLootTravelPackage`
records now have twins in APMF. Travel is a first-class Harbinger facet available to EVERY
client now, not an MFO-internal trick, so MFO can later retire its own copies and route loot
travel through ch.19 -- that is its OWN brief, in the MFO repo, and nothing here touches MFO.

**Open review findings:** `Docs/REVIEW-BACKLOG.md` APMF-B13..B18 (a future append-only
"what is this leg doing" query; the uid-0 fallback divergence from MFO; the observe log's slot
naming; a leg whose actor does not resolve; 120 s vs MFO's 60 s; a stale Location handle across
save/load).

## HEAD OF WORK 2026-09-16 -- ch.17 EQUIP AUTHORITY v9: SCOPED authority, owned + denied categories (`feat/equip-authority-v9`)

Branch off main (bc49416, the merged Tier-C naming round). **MERGED at `9226f77`, SHIPPED in
v0.9.5. CI-green, NOT field-run. Still OBSERVE-ONLY (`bEquipObserveOnly=1` unchanged).** ABI bumped to v9. Driver: the first v8 deck
log's 117 `CombatNode`/`OutfitApply` would-denies were ALL against a hand-only intent -- v7/v8
took the facet WHOLE, so a client owning the hands had to declare everything else or watch
the engine's own outfit/shield/ammo refresh get refused.

1. **`APMF_API_v9::SetEquipScope(Handle, const APMF_EquipScope*)`.** `APMF_EquipScope{owned@0,
   denied@4, reserved[2]@8}` (16 bytes, static_assert-pinned), masks over `EquipCategory`
   (Armor 1<<0, Shield 1<<1, Right 1<<2, Left 1<<3, Ammo 1<<4, Light 1<<5, All 0x3F). nullptr
   resets to `{All, 0}` == v8 verbatim; unknown bits masked + logged once per handle; stale
   handle = silent no-op. Stored on the claim (`Claim::equipOwned/equipDenied`, appended),
   copied out in the SAME `TryGetEquipSet` read as the set. A CHANGED scope on the owner
   fires `OnOwnerChanged` (one enforce hop); an unchanged re-send fires nothing.
2. **ONE category map, `apmf::equipsink::Categorize(obj, slot)`**, called by the seat with
   the engine's resolved `data->slot` and by the enforce pass with the declared hand's
   EQUP: ARMO -> Armor (Shield+Left with the shield biped bit); 2H/bow/crossbow ->
   Right+Left; one-hander (incl. staff) by slot 0x13F42 -> Right / 0x13F43 -> Left /
   anything else -> Right+Left (CONSERVATIVE, on purpose); AMMO -> Ammo; LIGH -> Light+Left;
   an ARMO with the shield bit AND another biped bit -> Shield+Left+Armor (both kinds, both).
   Member reads only (GetSlotMask, weapon type, slot FormID), verified against pinned
   CommonLib 3.7.0 (`BGSBipedObjectForm.h:22,78`, `TESObjectWEAP.h:250-254`).
3. **Seat verdict (steps 0-6):** Script/PlayerMenu exemptions FIRST (above both masks);
   `competes & denied` -> deny even in-set; `competes & owned` -> the v8 in-set test; else
   allow (`owned=0`). Obs line gains `cat= owned= black= eslot=<none|R|L|E|hex>` after `tls=`.
4. **Enforce pass:** skips any entry whose competed categories are not all owned or any
   denied (`skipped-unowned=` / `skipped-denied=` on the pass line, named once per
   actor+set signature at warn); never equips/evicts into an unowned category; still
   never unequips. The two hand EQUP FormIDs now live in `core/EquipSink.h` (one definition).
5. **Docs:** INTEGRATION v9 section + criterion 1 reworded ("in an owned or denied category")
   + criteria 8-15 (8-11 behavioural, from the design; 12-15 log invariants); AUDIT row 17; MAP (API / ClientAPI / ControlMap / EquipSink / ch.17 row);
   CHANGELOG; REVIEW-BACKLOG APMF-B10 (v9 joins the "name at the cut" entry).

**Next.** Fable review; MFO's v9 wiring (Armor always owned; Right/Left from the hold ledger;
Ammo with a bow/crossbow hold; Shield DENIED under weapon-style control; Light never owned;
`EquipAuthoritySupported` requires abi >= 9); one observe deck run against criteria 1-15. Review round on 3d5cab8: F1 (mixed ARMO -> Shield+Left+Armor) fixed; F3/F4/F7 fixed; F5/F6 recorded as REVIEW-BACKLOG APMF-B11/B12.

## HEAD OF WORK 2026-09-16 -- first v8 deck run + the Tier-C path-naming round (`fix/equip-sink-aicommand-dispatcher`)

**Deck, observe-only, 10 min, on the v8 build:** criteria 1, 2, 4, 5, 6, 7 PASS (seat installed
clean; `hand=left`/`hand=right` equips landed and the follower dual-wielded; CombatNode /
OutfitApply shield re-equips logged `would-deny`; zero PlayerMenu lines). **Criterion 3 FAILED
on one id:** two `path=Unknown(39637) site=38894+0x170 ret=6F2FEC ... verdict=would-deny
name='Royal Elven Dagger'` lines (actor 750012C6 re-arming). 39637 is the AI equip-command
DISPATCHER (`switch(cmd 0..0x36)`, AE 0x6F20A0 / SE 38606 0x65F040): the path table named its
executors 39649/39650 but the dispatcher calls `EquipObject` directly at +0xF47 (ret +0xF4C =
0x6F2FEC, exactly the field line). Verified by an E8 scan of BOTH unpacked images (SE +0xCCD,
ret 0x65FD12). The same sweep resolved every other unnamed engine caller (one direct E8 each)
and named the ones it could PROVE: AiCommand x5, DropObject, PickUpObject, BoundItem,
ProcedureEat, InventoryReequip, StartCombat (evidence per id in AUDIT row 17 and the
`core/EquipSink.cpp` table comments); 16104/15864 (route B unpinned) and 52410/51535 (orphan)
stay `Unknown` on purpose. **New finding from the naming: a conjured bound weapon equips
through the seat (`BoundItem`) — a client must declare the bound weapon form or the follower
casts and holds nothing under enforcement.** Log-label change only; no mechanism touched.

**Next.** Fable review; merge; one more observe run expecting zero `Unknown` on deny lines;
then flip `bEquipObserveOnly`.

## HEAD OF WORK 2026-09-15 -- ch.17 EQUIP AUTHORITY v8: hands, governed types, player menu (`feat/equip-authority-v8`)

Branch off main (aa585c3, the merged `feat/equip-authority`). **MERGED at `03f04d5`, SHIPPED
in v0.9.5. CI-green. Still OBSERVE-ONLY (`bEquipObserveOnly=1` unchanged).** One deck observe
run happened on this build (see the path-naming section above). ABI bumped to v8; MFO's
`native/APMF_API.h` must be re-mirrored byte-identically (INVARIANTS #14b). Closes the
three gaps MFO's wiring author found while converting `Loadout` to a ch.17 declaration:

1. **No per-item hand (closed).** `APMF_API_v8::SetEquipSetEx(handle, const
   APMF_EquipEntry*, count)`; `APMF_EquipEntry{form@0 u32, slot@4 u8 (EquipSlot:
   Default 0 / Right 1 / Left 2), reserved[3]@5}`, 8 bytes, static_assert-pinned. v7's
   `SetEquipSet` stays and is implemented as Ex with slot Default. The slot rides beside
   each form in `Claim::equipSlots[]` / `EquipSetView::slots[]` (appended). The enforce
   pass equips a handed entry with `BGSEquipSlot` 0x13F42 (right) / 0x13F43 (left)
   resolved by `LookupByID` (never `BGSDefaultObjectManager::GetObject`: CommonLib 3.7.0's
   `IsObjectInitialized` is broken on 1.6.1170 and faults on 1.5.97), treats "worn" as
   "in THAT hand" (`Actor::GetEquippedObject`), allows the same form once per hand
   (instances counted against the inventory count), holds per (form, hand). The seat's
   in-set test is unchanged (FormID compare).
2. **Non-wearables governed (closed).** The seat governs ARMO / WEAP / AMMO / LIGH only;
   every other form type passes on a claimed actor, logged once per (actor, formType) at
   debug. The enforce pass skips a declared non-governed form (equipping a potion drinks
   it).
3. **PlayerMenu denied (closed).** `PathKind::kPlayerMenu`; allowed by default
   (`verdict=allow (player agency)`); `kEquipAuth_DenyPlayerMenu = 1<<3` for the strict
   form. No INI twin.
4. **Seat-down claims accepted (closed; MFO wiring review SEV-2 F1).** `EnqueueRequest`
   refuses `kIntent_EquipAuthority` with `kInvalidHandle` while `equipsink::Installed()`
   is false (reason from `equipsink::NotInstalledReason()`, logged once), so a client's
   degrade path runs; `APMF_API_v8::IsEquipAuthorityEnforced` = installed AND not
   observe-only (INI), so a client can tell observe from enforce.
5. **"Client too new" log (SEV-3 F4, pair-shipped).** `APMF_GetInterface` still returns
   null for client-ABI > server, but the line now names the running APMF version
   (`SKSE::PluginDeclaration::GetSingleton()`) and the first release implementing the
   ABI the client asked for (`MinReleaseForAbi`, keep in step with bumps).

**Next.** Fable tier-3 review (byte-shared header); merge; mirror `APMF_API.h` into MFO
(MFO re-declares with `SetEquipSetEx` and drops its own explicit hand equips); deck run in
observe mode; flip `bEquipObserveOnly`.

## HEAD OF WORK 2026-09-15 -- ch.17 EQUIP AUTHORITY, the #17a engine-equip sink (`feat/equip-authority`)

Branch off main (88d237d, rebased onto 2e084b8 after the 1.5.97 pass merged). **MERGED at `aa585c3`, SHIPPED in v0.9.5. CI-green. Ships OBSERVE-ONLY.** ABI bumped to
v7 (`SetEquipSet`); MFO's `native/APMF_API.h` must be re-mirrored byte-identically before
either side tags (INVARIANTS #14b).

**What it is.** `kIntent_EquipAuthority` (ch.17, `channels/EquipAuthority.cpp`) is a
STANDING claim (no TTL) over the engine-equip facet, taken whole (marth: "a command is
sent to APMF with what to equip and that is enforced until overridden"). The client
declares the worn set with `SetEquipSet`; APMF equips every declared item the actor is
not wearing (one main-thread pass per declaration, `ActorEquipManager::EquipObject`
queued/not-forced, inside the seat's TLS bracket, never an unequip, never a re-assert)
and `core/EquipSink.cpp` refuses every other engine equip on that actor at the ONE
non-virtual worker every equip funnels through (AE 38929 / SE 37974, two internal E8
sites per runtime, byte-verified before any write, whole seat refused on a mismatch).
The caller is classified from `EquipObject`'s caller's return slot at a per-site,
per-runtime frame depth measured from the bytes (AE `[rsp+0x80]`/`[rsp+0x70]`, SE
`[rsp+0x60]`/`[rsp+0x70]`) and named from a path table; anything outside the exe is
`External(<dll>)`, an unnamed engine caller is `Unknown(<id>)`. INVARIANTS #17a is the
licence; MAP.md `EquipSink` and `DENY-COMPLETENESS-AUDIT` row 17 carry the facts.

**First field build = observe only.** `[EquipAuthority] bEquipObserveOnly=1` (shipped
INI) logs every verdict as `would-deny` and refuses nothing. marth flips it after the
four probe criteria in `Docs/INTEGRATION.md` hold on a deck log: every off-set engine
re-equip logs `would-deny` with a NAMED path; zero `would-deny` with `tls>0`; zero
`Unknown(<id>)` paths; every APMF equip pairs an `[apmf][equip-auth] -> equip` line with
its `[apmf][equip-obs] tls=1 verdict=allow` line.

**Deliberately NOT in this cut.** Unequips are not seated (`kEquipAuth_DenyUnequip`
RESERVED, refused+ignored); Papyrus/console equips pass unless `kEquipAuth_DenyScript` /
`bEquipDenyScript`; no per-item client callback (client code on an engine thread was
rejected). Fifteen engine callers of `EquipObject`/its sibling per runtime are not yet
named in the path table (they are still DENIED -- the sink is below them -- only their
log label is `Unknown`); name them from the first deck log, not from the disassembly
alone (principle 5).

**Fable tier-3 round 1 (on d1aa66b): nothing above SEV-3; all findings fixed in one
round** (rebased onto 2e084b8 first): `QueuedApply` path named (38906,39814 / 37950,38789 —
APMF's own queued equips come back through it, so criterion 3 is now "zero Unknown on a
deny/would-deny line"); entry-detour inspection at install (a third-party inline detour of
`EquipObject` collapses attribution to `External(<dll>)` — logged loudly, seat still
installs; new criterion 5 "at least one engine id attributes"); `tls>0` no longer bypasses
the in-set test (38913 re-equips the same object; a displaced off-set second copy could
have ridden back in); identical re-declarations coalesced within 1 s and issued-not-applied
items skipped one pass (a per-tick client can no longer build a #0 loop); exact-version
runtime gate (`1.6.1170 || 1.5.97`), "runtime gated" not "site-verify FAILED"; the
below-the-seat restore path (16073 → 38001, persisted ExtraWorn on 3D load) and the orphan
38919 named in AUDIT row 17 + MAP; `kMaxEquipSet` truncation logged once per handle;
reserved-bit warning once per actor; INTEGRATION states the refused replacement equip
after RemoveItem, the unloaded-actor case, and `SetOutfit` = engine path.

**Fable round 2 (on 123d50e): nothing above SEV-3; closing round applied** — the 1 s
coalesce (which defeated "give it back") is DROPPED — the inventory walk always runs and is
the only dedupe; a held item keeps its
original issue time so the 3 s hold is real; the entry-detour inspection re-runs at
kPostLoadGame / kNewGame and logs on a change of verdict; criterion 4 states QueuedApply
appears only for high / middle-high process actors; CHANGELOG/MAP `[runtime]` wording;
SEV-5 #3/#6/#7 recorded verbatim as `Docs/REVIEW-BACKLOG.md` APMF-B2..B4.

**Next.** Merge; mirror `APMF_API.h` into MFO; MFO's
`Loadout`/`CombatStyle` become a ch.17 declaration; deck run in observe mode; flip
`bEquipObserveOnly`.

## HEAD OF WORK 2026-09-15 -- the 1.5.97 placement pass (`feat/apmf-1.5.97-pass`)

Branch off main `0b61290`. Two commits (code, then docs). **MERGED at `2e084b8`, SHIPPED in
v0.9.5. CI-green, NOT field-run on either runtime.** Places the values the 2026-09-15 CONFIRMED address table established
(re-derived cell by cell against the 1.5.97 + 1.6.1170 address libraries and unpacked
binaries; nothing derived in this branch). Per-site state lives in
`Docs/HOOK-SITE-COVERAGE.md` §1a; `MAP.md` cites the table rows per entry.

- **`core/CastClassify.cpp` (ch.8b seat 0) opens on 1.5.97.** The +0x10/+0x18/+0x4c
  `CombatMagicItemData` offsets and the slot-1 thunk are confirmed identical on SE
  (thunk `0x7811F0`, id 43931). Gate is now EXACT-VERSION (`1.6.1170 || 1.5.97`), which
  also means any 1.6.x other than 1170 is now refused where the old `IsAE()` gate admitted
  it unverified.
- **`core/AiCastSeats.cpp` GROUP C opens on 1.5.97.** Vtables switched from raw AE RVAs to
  the pinned 3.7.0 `VTABLE_CombatInventoryItem{Melee,Ranged,Shield,Torch}[0]` VariantIDs
  (checked: all 8 ids decode to exactly the confirmed AE and SE vtables). The slot-0x0C
  expected value is per runtime (SE `0x77e0a0/0x77e550/0x77eac0/0x77f0e0`). Same
  exact-version gate. On 1.6.1170 the resolved addresses and the expected values are
  identical to before -- no AE behaviour change.
- **No code change**, comments cite the table: `+0x30` aim override, `Out16` sret, slot
  0xDF, the 14-seat / 30-combo VariantID lists, the `<0x68` CombatController guards.
- `core/EquipGate.cpp` `CallSiteName`: the 0x0F call-site label table is consulted on
  1.6.1170 only; elsewhere the live RVA prints as "unlabelled".
- `plugin.cpp`: one `[runtime] <version>: cast-classify <open|gated>, group-C <open|gated>`
  line at load.
- **1.7.104: nothing placed** (no address library; a `REL::Offset` literal path is marth's
  call). CommonLib terminates at `SKSE::Init` with the address-library dialog on 1.7.104;
  APMF's gates never run. In 3.7.0 `REL::Module::IsSE()` is the `default:` arm, so 1.7.104
  classifies as SE -- the exact-version predicate exists so no unverified binary that DOES
  load passes a family test. The real guard against a wrong-id resolve is the slot-0x0C
  expected-value compare (Group C) and the RTTI string compare (CastClassify); 3.7.0 never
  nulls a missing id (Fable tier-3 on c70767c, SEV-4).
- **TASK2 (Shield slot 0x0F dual-wield preference) opens on 1.5.97 with Group C** --
  re-derived and re-confirmed: SE slot 0x0F `0x77DC90`, byte-shape-identical to AE
  `0x817FC0`; row appended to `Docs/ADDRESS-TABLE-2026-09-15.md` "Group C".
- **Field observable on the deck (1.5.97):** the `[runtime] 1.5.97.0: cast-classify open,
  group-C open` line, then `[ch.8b seat 0] CLASSIFY installed` and four `[aicastseats]
  GROUP C: <class> CalculateScore hooked` lines with `nWeaponRefused == 0`. A `REFUSED`
  line on any class means the per-runtime expected value is wrong for that binary: stop,
  do not loosen the check.

## HEAD OF WORK 2026-09-08 -- the three DEFERRED review findings (`fix/apmf-deferred-f4-2-f5-2-f5-3`)

Branch off main. One commit per finding; each gets its own Fable diff review. **Not
field-run.**

**F4-2 (SEV-3, log fidelity) -- the ch.9 redirect erase ran in the pre-`Publish()`
window.** `channels/OfferPackage.cpp`'s `Release` called `packagegate::ForgetRedirect`
inline. Release runs inside `ControlMap::Drain`'s apply loop, so the PUBLISHED snapshot
still held the claim: a combat-thread 0x49 consult in that window took the thunk's
claim-present path and re-inserted the byte-identical tuple, and a release plus a
same-form re-request inside ONE Drain then had its `[ch.9-redirect]` line eaten by the
RULE D dedup again -- the exact false negative `ForgetRedirect` was added to remove.
The erase is now POSTED through `apmf::mainthread::Post`, queued AHEAD of the release
nudge, so it runs one hop past that `Publish` and strictly before any 0x49 consult a
nudge causes. Unconditional by construction (a bare Post, never behind
`PostDeferredNudge`'s gate-1 early return). At kPreLoadGame the task is dropped by
`mainthread::Discard()` -- correct and costless: the world boundary erases wholesale via
`ForgetAllRedirects()` and the thunk's no-claim backstop covers the rest, and a missed
erase can only suppress a LOG LINE, never change what 0x49 returns.

**F5-2 (MEDIUM, dormant) -- a FromPackage heartbeat was refused as a spell change.**
`ControlMap::ApplyRequest` stores the spell it EXTRACTED from a `kCastFlag_FromPackage`
request, a FormID the client is never handed, so the only form a correct client can
heartbeat with is the PACKAGE it requested with -- and `ApplyRepoint`'s
form-change refusal fired on every such call: a loud warning about a client doing
exactly the right thing. The claim now remembers the client-named form
(`Claim::castSrcForm`, 0 for every other claim) and `ApplyRepoint` treats a heartbeat
carrying it as the same-form shape: nothing refused, nothing warned, TTL renewed. A
genuinely different form -- another package, or a bare spell -- is still refused and
still logged. Dormant today: MFO sets no FromPackage claim.

NOTE for the coordinator: `native/APMF_API.h` (byte-shared with MFO, append-only) still
documents Repoint as "a `param.form` different from the claim's current spell is
REFUSED" with no FromPackage carve-out. Correcting that comment touches a byte-shared
header and must be done in lockstep with MFO's copy -- deliberately NOT done here.

**Field-pass-criterion caveat for the next deck run (Fable, 2026-09-08 -- NOT a
defect).** "One `[ch.9-redirect]` line per ch.9 dispatch" only holds when a client's ops
land RELEASE-then-request. If they land the other way round inside ONE Drain -- request
the new claim, then release the old (claims 1 -> 2 -> 1) -- the channel never reaches
zero claims, so no `Release`/`Engage` fires, no erase is posted, and the re-point's
same-form nudge produces an identical answer tuple that RULE D correctly dedups: no
line. That run is CORRECT (the redirect never lapsed at the engine, which is the point
of that ordering), but a grader counting lines will read it as a miss. Grade that shape
by the `[ch.9-redirect] H` heartbeat counters, which are never capped and never deduped.
Recorded in `channels/OfferPackage.cpp`'s Release comment too.

**F5-3 (LOW) -- a lapsed winner could take a LIVE claim's answer down with it.** The
four winner-selecting cast reads (`TryGetCastClaim`, `TryGetCastSeatClaim` and both
`*ForHand` overloads) picked the best claim by basis and only THEN tested that winner's
TTL, returning false if it had lapsed. With a lapsed high-basis claim and a live
lower-basis one standing together -- ordinary while a client re-requests at one uniform
basis, or holds a deny floor under a gambit -- the live claim's answer vanished for up
to a frame, until the Drain sweep published the release: its deny dropped on the
allowance readers, its drive absent on the seat readers. Lapsed claims are now skipped
as CANDIDATES in all four, so the comparator ranks what is actually live. Byte-identical
where no claim has lapsed; an all-lapsed list still returns false;
`ControlMap.h::BetterClaim` itself is untouched. All four changed together on purpose --
the allowance reader and the seat reader disagreeing about who owns a hand is the bug
class that comparator exists to prevent.

CORRECTION (review, 2026-09-08) to the reason that commit's message gave for leaving the
three WRITER-side selections alone: it said Drain's TTL pass "releases expired claims in
that same call", which is true but does not make the apply loop safe -- that pass runs
AFTER the loop, so `ApplyRequest`'s `oldBestClaim`, `ApplyRelease`'s `ownerOf` and
`ApplyRepoint`'s `best` really can pick a lapsed claim (a Repoint on a lapsed `best`
fires `OnOwnerChanged` with its param, then the TTL pass releases it and fires
`OnOwnerChanged` for the next claim). The decision to leave them stands, for the real
reason: ch.8b's `Engage`/`OnOwnerChanged` are log lines only, and `Publish()` follows
BOTH passes, so no reader can observe the intermediate -- the whole cost is one extra
log line. Both halves are load-bearing; if a channel's `OnOwnerChanged` ever does a real
engine write, the fix belongs in the ORDER of Drain's passes, not in the comparator.
Written into `core/ControlMap.h`'s `BetterClaim` block so it is found from the code.

## HEAD OF WORK 2026-09-06 -- ch.9 nudge ordering fix (`fix/apmf-offerpackage-nudge-ordering`)

Branch off main. **CI-green, NOT field-run.** Fixes the bug MFO's
`Docs/DIAG-2026-09-06-loot-travel.md` diagnosed: every MFO loot dispatch claimed the
ch.9 package offer and none of them ever put the follower on the offered package.

**Root cause: right thread, wrong MOMENT.** `channels/OfferPackage.cpp`'s
`Engage`/`OnOwnerChanged`/`Release` called `packagegate::EvaluatePackage` synchronously.
All three run INSIDE `ControlMap::Drain`'s apply loop, and `Drain` only `Publish()`es the
new snapshot AFTER that loop -- while the 0x49 `CheckForCurrentAliasPackage` thunk answers
off the PUBLISHED snapshot. So an engage nudge re-evaluated while the hook still saw NO
claim (offer never adopted), and a release nudge re-evaluated while the hook still saw the
claim (offered package asserted at the instant of withdrawal). The field-proven
`AliasPkgProbe` this code was graduated from had the order right (claim first, nudge one
frame later); graduating it into the Channel lifecycle kept the call and inverted the
ordering on both edges.

**Fix (3b9b29c):** both edges post the nudge through `apmf::mainthread::Post`, which runs
one hop past that `Publish` (`Arbiter::OncePerFrame` = `Drain()` then `Pump()`) -- the same
idiom, for the same ordering reason, that ch.8b's two existing deferred teardowns already
use (INVARIANTS #20) -- the cast-claim EVICTION teardown in `ControlMap::ApplyRequest`
(`core/ControlMap.cpp:477`) and `CastComposeChannel::Release`'s proxy teardown
(`channels/CastCompose.cpp:126`). The posted nudge carries an `RE::ActorHandle`, re-reads the
now-published ch.9 claim and DROPS itself (logged, no retry) if the state moved.

**Fable diff review + the five follow-up fixes it found (this branch, second commit):**

1. **The pass criterion would have false-negatived.** `core/PackageGate.cpp`'s
   `[ch.9-redirect]` RULE D transition dedup only ever WROTE `g_redirectLast` on the
   claim-present path, so a no-claim answer was never recorded and never cleared -- and
   dispatch -> release -> the SAME dispatch again produced a byte-identical tuple, so the
   second dispatch printed NOTHING even though the redirect happened. A working deck cycle
   would have been graded a failure. The no-claim path now ERASES the actor's remembered
   answer (guarded by an atomic count so unclaimed actors never touch the mutex), so the
   next claim is a fresh insert and prints.
2. **Posted tasks crossed the load boundary.** kPreLoadGame -> `ReleaseAll` -> `Release`
   -> `Post`, and nothing `Pump()`ed until the first player Update AFTER the load, so the
   task acted on the NEW world. New `mainthread::Discard()`, called in the kPreLoadGame
   handler (after `ReleaseAll` + `castproxy::ResetAll`) and on the revert/new-game path.
   Harmless for what is queued today -- the review corrected the original commit's
   "strictly safer" to "harmless" -- but the hole is GENERAL to every future teardown Post.
3. **The commit's "the unload sweep hits gate 2" claim was FALSE.** `Actor::GetHandle`
   MINTS a fresh valid handle for an actor that has none, so the posted task's
   `handle.get()` check could not catch `ControlMap`'s unload sweep. Gate 1 is now
   `!actor || !actor->IsHandleValid()` -> NOT POSTED (checked BEFORE `GetHandle`).
4. **Doc drift inside the mechanism's own files.** `core/PackageGate.{h,cpp}` still
   asserted the RETRACTED "the lifecycle calls it directly, they already run on the game
   thread" claim. Both corrected, and the retraction is written down as a retraction.
5. **Scope trim + dependency note.** `OfferPackage.cpp`'s header no longer restates the
   field session's timestamps/DLL hashes (they rot; the DIAG owns them) -- two-line pointer
   instead, ordering rationale and re-validation contract kept. `core/Channel.h` now records
   that a channel MAY read the ControlMap back (lock-free RCU, any thread) and why, since
   OfferPackage is the first channel to do it.

**Round-2 Fable review + its four follow-ups (third commit).** Verdict SHIP WITH
FOLLOW-UP; the five fixes above were verified correct and complete, and all four new
findings were log FIDELITY, not mechanism -- the redirect works either way, but the deck
run would have been graded wrong.

1. **The erase could not fire on the path that matters.** Erasing only inside the 0x49
   no-claim consult assumed such a consult happens between a release and the next
   same-form claim. It does not have to: a release plus a re-request landing in ONE
   `ControlMap::Drain` leaves the release nudge correctly DROPPED as stale at Pump (the
   claim is already back), so 0x49 is never called with no claim, the re-engage answers
   with a byte-identical tuple, and the dedup eats the line again. New
   `packagegate::ForgetRedirect(FormID)` is called from `OfferPackageChannel::Release`
   BEFORE it posts its nudge -- the edge that actually knows. The hook-side branch stays
   as a BACKSTOP for the one path with no channel `Release` at all: `ControlMap::Clear()`
   (revert / new game). Two idempotent erase sites; erasing can only ever cause an extra
   line, never a missing one.
2. **The RULE E line cap was reachable and crossing it was silent.** Fix 1 above makes
   `[ch.9-redirect]` at least one line per dispatch, so 600 is reachable in a long
   multi-follower session -- after which every later dispatch prints nothing and the pass
   criterion false-negatives again. Cap resized to 4000 (from the real cadence, not a
   guess), and the crossing now emits a one-shot `spdlog::warn` naming itself, so the
   silence can never be misread as "no redirects" (principle 7).
3. `RedirectAnswer::claimPresent` is dead-always-true; commented as such (no-claim paths
   ERASE, never store) rather than left implying the opposite.
4. Mis-naming corrected here and in `OfferPackage.cpp`'s header: the ch.8b EVICTION
   teardown is `ControlMap::ApplyRequest`'s (`core/ControlMap.cpp:477`);
   `channels/CastCompose.cpp:126` is the channel-`Release` proxy teardown. Both use the
   idiom; neither is "CastCompose's eviction teardown".

**NEXT: a deck cycle.** Pass criterion (now that it can actually fire): a `[ch.9-redirect]`
line within one frame of every ch.9 CLAIMED, on EVERY dispatch including repeats and
including a release + same-form re-claim inside one Drain, with `[ch.9-nudge] ... FIRED
post-publish` between them. If `[ch.9-redirect] SESSION LINE CAP` ever appears, the
absence of later lines is the cap, not the mechanism.

## PROBE-GATED 2026-09-06 -- PFP Phase 0: movement-leaf OBSERVE-ONLY reporting (`feat/pfp-phase0-movement`)

ZERO new hooks: rides the act() thunk `core/ActionGate.cpp` already installs on all
70 `CombatBehaviorTreeNodeObject` leaves (`Docs/CHANNEL-MAP.md` ch.7). Classifies ~30
movement-shaped leaves (8 corroborated by CombatPathingRevolution's own
`CombatBehaviorNodesMovement.h`, ~22 HYPOTHESIS-by-naming) and, for any actor holding a
winning ch.1 `kIntent_MovementBlock` claim, logs `[pfp] mvcbt A ...` on a leaf-fire
TRANSITION -- settling the open question of whether ch.1's full block
(`channels/MovementDeny.cpp`) actually stops the combat AI's own movement branch or
just the translation underneath it. `[pfp] mvcbt H ...` heartbeats (incl. zero) print
every ~30s from `Arbiter::OncePerFrame`, so a dead anchor is never mistaken for "no
ch.1 claims this session." INI-gated `[Probe.mvcbt] Enable=0` in
`Data/SKSE/Plugins/APMF.ini`, default OFF. NOT yet field-run. From the 2026-09-06
"Progressive Facet Probe" design pass §3.1.2 -- Phase 0 (movement) only; that design's
mvpkg/tgt/cast probes are NOT part of this branch.


## CI-GREEN, NOT FIELD-RUN: `fix/apmf-claim-renew-denyhand-spellsteer` (2026-09-06)

The APMF half of the 2026-09-06 deny/heal field diagnosis (MFO
`Docs/DIAG-2026-09-06-deny-heal-failures.md`). Four fixes plus an adversarial-review
follow-up pass; nothing here has been on a deck.

- **F2 / RC2 — a cast claim's TTL is a renewable FLOOR, not a hard expiry.**
  `Repoint` on a live `kIntent_Cast` claim moves its deadline to now + the claim's own
  granted (already clamped) `ttlMs`. Before this, every claim died exactly `ttlMs`
  after `RequestCast` and the client's re-request arrived 0.26–0.61 s later — a
  recurring unclaimed gap in which foreign spells were observed equipping and charging
  (one 110 ms after an expiry). Crash-safety is unchanged: a client that STOPS asking
  still loses the claim on the same schedule. An already-lapsed claim is never
  resurrected. No ABI change.
- **F3 / RC3 — `kCastFlag_DenyHandOnly`: claim a hand purely to DENY it.** The missing
  half of the per-hand cast deny — the client drives nothing on that hand and APMF
  arms nothing, so an actor-wide cast deny is expressible again without giving up
  per-hand scoping. Bit 4 of the already-frozen `flags` word, so **no `kABIVersion`
  bump** (still 6). Ships **DORMANT**: no client sets the bit yet.
- **F5 / RC5 — the score steer is applied where SPELLS are scored.** The bias lived
  only in `WeaponScoreThunk`, whose `driven == itemForm` test compares a spell FormID
  against a WEAPON's — dead code under any INI setting. It now rides
  `CalculateScoreThunk` (the spell/staff item leaves), hand-resolved from the item's
  own `itemSlot.equipSlot`; the dead weapon branch is deleted. Still OFF by default.
- **F6 / RC7 — the cast deny is observable.** `core/CastGate.cpp` had no per-decision
  log at all, so the 2026-09-06 audit had to record its own P1 row as "DENIED (code) /
  UNOBSERVED (log)". A throttled `[t2c] ... CheckCast DENIED ...` line now names the
  actor, the spell, the hand and WHICH narrowing said no (CLAUDE.md principle 5).

**Adversarial-review follow-up (same branch).** Every finding fixed, none deferred:
`Repoint` can no longer rewrite what a cast claim drives (a deny-only claim's form
stays 0; a driving claim's form change is REFUSED loudly, since proxy/target/flags
were resolved against the original spell and `Repoint` re-runs none of that); all
SEVEN winner-selections in `core/ControlMap.cpp` share ONE comparator
(`ControlMap.h::BetterClaim` — higher basis wins, and at an equal basis a deny-only
claim loses to a driving one) so the channel owner and the per-hand gates can never
disagree; a deny-only claim is excluded from the dual-vs-single collision in BOTH
directions (a dual claim no longer evicts a floor, and a standing floor no longer
refuses a dual claim); the two Allowance readers respect an elapsed TTL instead of
denying from a lapsed claim until the sweep runs; and `Docs/DENY-COMPLETENESS-AUDIT.md`
row 8b + its new "deny-only hand claim" section describe the mechanism as it actually
is. One review hypothesis was checked and found WRONG: a client's own direct
`CastSpellImmediate` force is NOT denied by its own floor — that call is vtable slot
0x01 and never consults `CheckCast` (0x0A), field-established by MFO's own
`CasterConsent.cpp` note and by `ENGINE_NOTES` §0.9's zero-magicka infinite-cast
measurement.

**Field observables, in order:** `[ctl] ... REPOINT (... TTL renewed +N ms)` with no
`already auto-expired` churn between claims; `[t2c] ... CheckCast DENIED ...` lines
proving the deny executes; and, once a client sets the bit, no foreign spell charging
on the floored hand.

## ✅ SHIPPED 2026-09-06 -- v0.9.2. PER-HAND EQUIP DENY + THE OFFENSIVE CASTER SEAT.

*(Added 2026-09-07: the tag and the CHANGELOG entry existed since 2026-09-06 and STATUS
carried no v0.9.2 section at all — this file is the living handoff, so a shipped tag missing
from it is a defect in its own right.)*

Tag `v0.9.2`. **CI-verified only; NOT field-tested as a build** — though its two changes were
both exercised in MFO's 2026-09-06 deck session, which is where their limits were found.

- **The equip deny is PER-HAND** (`feat/deny-perhand`, `core/EquipGate.cpp` +
  `core/CastGate.cpp` + `Allowance::AllowedCastForHand`). A cast claim used to deny every
  spell and staff on BOTH hands for its whole life, which disarmed the follower; it now denies
  only the claim's own hand, read from a native per-hand signal at each seat
  (`MagicCaster::GetCastingSource()` at 0x0A; `CombatInventoryItem::itemSlot.equipSlot` at
  0x0F, compared against `BGSDefaultObjectManager`'s own left/right hand objects).
- **The engine seats cover the Offensive caster** (`feat/offense-seat-scope`,
  `CastSeats.cpp:483-500`). A claimed HOSTILE spell classifies into `CombatMagicCasterOffensive`,
  never `CombatMagicCasterRestore`, so before this a claim on an offense spell was structurally
  inert. Safe because every thunk re-tests {claim actor, claim's driven form} per call; seat
  0x07's read of `primaryAV` (a Restore-only member) is now guarded by a vtable-identity check.
- **The classify seat refuses hostile spells** — applying the heal-other classification fix to a
  hostile spell would move it to a table row the engine never uses.

**What v0.9.2 did NOT fix, learned the next day in the field:** narrowing the deny to one hand
left the OTHER hand entirely AI-governed, and nothing in the release closed the TTL gap — open
gaps 9 and 11 in `Docs/DENY-COMPLETENESS-AUDIT.md`. **Both mechanisms are now ON `main`**
(`fix/apmf-claim-renew-denyhand-spellsteer`, merged 2026-09-07 — the block above): `Repoint`
renews a cast claim's TTL, and `kCastFlag_DenyHandOnly` lets a client close the other hand. Neither
is in a tagged release yet, and F3 ships DORMANT: **gap 9 stays open in practice until a client
sets the bit**, which no client does today.

## ✅ SHIPPED 2026-09-05 -- v0.9.1 (beta prerelease). THE NPC'S OWN AI PERFORMS A CLIENT'S CAST.

**FIELD-PROVEN on the deck.** Release: https://github.com/marthofdoom/APMF/releases/tag/v0.9.1
(client: MFO v2.0.1). main = the field-proven tree. The `feat/ai-cast-seats-impl` section below
is now SHIPPED -- read this block first.

**THE MISSING LINK WAS CLASSIFICATION, NOT THE SEATS.** The five seats were correct but
unreachable: `CombatInventory::Rebuild`'s per-effect classifier keys on
`archetype<<16 | av<<8 | hostile<<1 | isSelfDelivery`, and the 23-row table has **no row for
`(Health, self=0, hostile=0)`** -- so a heal-OTHER spell mints no CombatInventoryItem, no Restore
caster is ever built, and no seat is ever called. **That is why no follower in any mod has ever
healed an ally through the game's own AI.**

**SEAT 0 CLASSIFY** (`core/CastClassify.cpp`, `CombatMagicItemData` vtable slot 1) forces
`+0x4c=1` for the claim's driven form so the effect keys into the self-heal row. Then the
**deny-complete 0x0F** (`core/EquipGate.cpp`) denies every other spell/staff item while the claim
stands, so ours is the sole survivor and takes the equip slot -- and the equip slot is what mints
the caster (`CombatBehaviorContextMagic` ctor -> item vfunc 0x15 CreateCaster). The four seats
then answer from the claim. **APMF still makes no equip, anim or cast write, and CastSpellImmediate
is gone.**

**Guards on the one raw write:** install refuses unless the disassembled RTTI name matches, plus
per-call vtable identity, an INI kill-switch (`[CastSeats] EnableSeat0Classify`), VR refused, and
**non-AE refused outright** (the SE offsets are NOT confirmed).

**DONE since this was written:** offense casts ride the same ch.8b path, and the equip deny was
narrowed from both hands to one (`feat/per-hand-cast-claims`; `Allowance::AllowedCastForHand` +
`EquipGate`'s `hasHandSeat`). The narrowing had a known cost -- an unclaimed hand is fully
AI-governed, and the field proved the AI uses it (25 Stone Runes / 6 Poison Sprays / 8 Raise
Zombies charged there under a live claim; MFO `Docs/DIAG-2026-09-06-deny-heal-failures.md`, RC3).
`kCastFlag_DenyHandOnly` (see the `fix/apmf-claim-renew-denyhand-spellsteer` section above) is the other half: a claim that closes a hand it drives nothing
on, so an actor-wide cast deny is expressible again WITHOUT giving up per-hand scoping.

**NEXT:** movement/target facet RE. Field-run `fix/apmf-claim-renew-denyhand-spellsteer` (the
renewable cast TTL, the deny-only hand claim, the spell score steer, and the `[t2c]` deny log) --
none of it has been on a deck, and the deny-only flag ships DORMANT until a client sets the bit.

Still open beyond that branch, and NOT closed by it: `Docs/DENY-COMPLETENESS-AUDIT.md` open gaps
10 (a weapon can take the claimed hand — no weapon-side admission gate exists), 12 (the
request-to-publish window) and 13 (a spell already CHARGING when the claim arrives). Gap 9 is
closable by a client now but is open until one sets the bit.

## HEAD OF THE CAST WORK: `feat/ai-cast-seats-impl` (SHIPPED in v0.9.1 and FIELD-RUN)

*(Heading corrected 2026-09-07: it said "built, CI-green, NOT field-run" for two days after the
2026-09-05 deck run proved it — see the v0.9.1 block above, and the 17 animated offense fires in
MFO's 2026-09-06 session. The body below is kept as the design record of the pass.)*

Off `observe/ai-cast-seats-split` (525daae). **The keystone changed shape: the NPC's
OWN AI now performs a claimed cast, natively, and the forced drive is deleted.**

- **THE FIVE ENGINE SEATS.** While a `kIntent_Cast` claim {actor A, spell S, target T}
  stands, APMF answers the vfunc seats the combat AI's own cast decision is built out
  of, and the AI selects, equips, charges, aims, fires and channels S at T with its own
  animation, magicka, LOS and interrupt handling. **APMF makes no `EquipSpell`,
  `CastSpell`, `CastSpellImmediate`, `NotifyAnimationGraph` or caster-state write
  anywhere.**
  | Seat | Slot | Where | Answer |
  |---|---|---|---|
  | WHICH item | `0x0F CheckShouldEquip` | `core/EquipGate.cpp` | TRUE for the claim's driven form, **without chaining** |
  | WHETHER | `0x06 CheckStartCast` | `core/CastSeats.cpp` | TRUE from the claim |
  | WHERE | `0x0A GetMagicTarget` | `core/CastSeats.cpp` | `out->handle = T`, `out->ptr = nullptr` |
  | HOW LONG | `0x07 CheckStopCast` | `core/CastSeats.cpp` | STOP on TTL / dead / unresolvable / stop-percent |
  | AIM | `0x0D SetupAimController` | `core/CastSeats.cpp` | `aim->+0x30 = T` (always written) |
- **The 0x0F seat is why this works at all, and it is the ONE non-chaining answer in
  the codebase.** The Restore ITEM templates override `CheckShouldEquip` with the static
  `0x81f7c0`, which reads its target straight off the `CombatController`
  (`kSelf ? attacker : combat TARGET`) and runs `ShouldRestore` on it — so a healthy
  follower fighting a healthy foe never lets a heal into its equipment set, and the
  other four seats are NEVER CALLED. There is no interposable seat between it and those
  fields, so chaining is not a weaker answer, it is no answer. **New INVARIANTS #20**
  states the exception, its three conditions, the scope obligation and the release
  ordering rule; **#0 gains a fourth legal channel action, (d) COMPOSE.**
- **Scope is the safety argument.** `GetMagicTarget`'s impl is the SHARED base of 13 of
  the 14 caster vtables — an unscoped redirect would aim Stagger/Disarm/Offensive
  effects at the ally. The caster seats install on `VTABLE_CombatMagicCasterRestore`
  **and `VTABLE_CombatMagicCasterOffensive`** ONLY (2 of the 14 — Offensive added in
  v0.9.2, `CastSeats.cpp:483-500`, because a claimed HOSTILE spell classifies into the
  Offensive caster and a claim on it was otherwise inert; this bullet said
  "Restore ONLY" until 2026-09-07), and every thunk re-tests {claim actor, claim's
  driven form} per call.
- **RETIRED in the same pass:** the whole `CastExecutor` phase chain
  (PhaseSelect/Rest/Drawn/Fire/Hold, ParkHand/TeardownHand, the wall-clock `Budget`
  plumbing) **and its `CastSpellImmediate` fallback** (which is what INVARIANTS #0
  forbids by name); the ch.8 `+ACT` drive opt-in (`ival` bit 2 — RESERVED and ignored,
  ABI byte-frozen); the `CombatBehaviorContextMagic` CreateContextNode act/pop deny
  (the months-live CTD seat, and now actively wrong — it would suppress the very cast
  being claimed); and `kIntent_Cast`'s implicit `kCombatActionCat_Cast` deny.
- **KEPT deliberately:** the four cast LEAVES' act/pop deny — still load-bearing for
  `kIntent_CombatAction`, a separate live intent ("this actor must not cast at all");
  the delivery-flip proxy pool, renamed `core/CastProxy.{h,cpp}`, because
  `FindTargets`' Self branch (0x5bc98a) always lands on the caster so no seat can aim a
  kSelf heal at an ally — with its `AddSpell`/`RemoveSpell` lifecycle, `ResetAll` and
  `PreSaveSweep` intact (#19); `core/MainThread`, which now carries the release hop.
- **ABI:** `APMF_CastRequest::target` is now LOAD-BEARING (it was RECORD ONLY). Stop
  percent rides `CastFlags` bits 8-15 in-place (`MakeStopPct`/`ReadStopPct`); 0 = stop
  at full restoration. No struct field added, reordered or retyped; `kABIVersion`
  stays 5.
- **CLIENT-SIDE CONSEQUENCE FOR MFO (coordinate before deploying the pair):** a claim
  that still sets the retired `+ACT` bit gets gate-only behaviour and no cast; the cast
  now goes through `RequestCast`. And MFO's own `CasterConsent` hooks slot `0x06` on 14
  caster vtables — if it installs after APMF it sits OUTER and could deny APMF's forced
  YES, so it must not deny while a ch.8b claim stands.
- **NOT FIELD-RUN.** The `AiCastSeats` passive probe stays intact and config-gated (it
  is deliberately installed BEFORE these seats, so it keeps logging the ENGINE's raw
  answer beneath them). First deck run should confirm: `[t2a] SEAT 0x0F` armed ->
  `[ch.8b seat 0x06] YES` -> `[ch.8b seat 0x0A] -> claimed target` -> a real equip +
  animated cast -> `[ch.8b seat 0x07] STOP`. The aim seat has its own kill-switch,
  `[CastSeats] EnableAimSeat=0`, if `+0x30` misbehaves (its lifecycle is the one
  NOT-CERTAIN item carried into the field).

## Earlier branch: `feat/composition-cast` (superseded in part by the seats above)

The composition rework (`Docs/SPEC-COMPOSITION-REWORK.md`). Adds the cast-EXECUTION
facet (ch.8b) as ABI v5. NOT on `main`; `main` stays v0.9.0.

- **ABI v5** (`APMF_API.h`, append-only, byte-shared with MFO): `kIntent_Cast`,
  `RequestCast`/`APMF_CastRequest{spell,proxy,target,flags,ttl}`, `kCastFlag_*`,
  `kCombatActionCat_Cast`.
- **Cast-facet claim**: a `kIntent_Cast` claim fans into the SAME three gates
  cast-select rides (0x0A CheckCast + 0x0F CheckShouldEquip via
  `Allowance::AllowedCast`; the T1 cast leaves via `kCombatActionCat_Cast`) plus a
  bounded TTL auto-release in `ControlMap::Drain`. NO engine cast call (design.md
  §1a). The CLIENT fires its own animated cast; movement untouched.
- **Deny-completeness (branch `feat/deny-completeness`, 2026-09-04)**: the cast deny
  was PARTIAL and CTD'd on the deck — it denied the cast-FIRING path but not the
  cast-CONTEXT-CREATION node, so the AI still built its magic-equip context
  (`CombatBehaviorContextMagic` CreateContextNode) and raced MFO's forced equip to a
  null-`CombatInventoryItem` AV (`call [rax+0x28]` rax=0). FIX: `core/ActionGate.cpp`
  now also denies that node's `act()` (slot 0x02, ForceFail path,
  `apmf::cbt::kCastContextNodes`), classified `Cast|Offense` — symbols verified
  present + ID-backed + RTTI-verified at install. The cast deny is now complete across
  select/fire/setup. New **INVARIANTS #18** (deny completeness) + full
  `Docs/DENY-COMPLETENESS-AUDIT.md`. Open residual: `kIntent_Equipment` weapon-vs-weapon
  (same context-node seat is the fix; scoped to a follow-up pass). CI-only, unpushed.
- **AI-cast suppression + the node-protocol fix (branch `feat/ai-cast-suppress`,
  2026-09-04, off `feat/cast-act` 1da6eac)**: the CTD above RECURRED (three deck logs
  2026-09-04) with the context-node deny live. Disassembling 1.6.1170 against the logs
  showed frame 0 is the tree-thread STEP function walking a garbage `cur_node` during an
  interrupt unwind — corrupted by APMF's own deny: a node's `act()` (slot 0x02) and
  `pop()` (slot 0x03) are a push/pop PAIR on the thread's data stack, and ForceFail'ing
  only `act()` left the node's own `pop()` to pop 0x30 (ContextMagic) for a 4-byte push,
  releasing two NiPointers out of the enclosing frame. FIX: `core/ActionGate.cpp` hooks
  slot 0x03 too and routes a denied node's next `pop()` to ForceFail's own `pop()`
  (thread-local pending record) — a denied node now runs exactly ForceFail's pair.
  SCOPE: the Cast category also arms for a ch.8 `kIntent_SelectSpell` claim carrying the
  +ACT bit, so while APMF drives a cast the AI's whole magic branch (context build,
  self-equip, fire) is silent; gate-only ch.8 unchanged. `kCastingDisabled` evaluated
  and ruled out (downstream of the context build; persisted flag) — full RE in
  `Docs/DENY-COMPLETENESS-AUDIT.md` "The node-protocol fix", INVARIANTS #18 (pair
  bullet), `core/CombatBehaviorRE.h` "The node protocol". Not deck-cycled yet: expect
  zero `[ch.7] paired-pop protocol ANOMALY` lines and no `Magic_Equip_Out` flip-flop on
  a driven actor.
- **`kCastFlag_FromPackage`**: extracts ONLY spell+target and never runs/offers/
  evaluates the package. Ships the DIRECT-form path; the package-data read is the
  §5.1/§6 fallback (refuses cleanly, client passes the spell directly) because the
  pinned CommonLib does not cleanly express it without MFO's hand offsets (#7).
- **Cast-path observer** (`core/CastObserve`, marth 2026-09-04): FULLY PASSIVE,
  always-on, per-actor rate-limited, no hotkeys. Polls loaded actors' MagicCaster
  state machine + registers a passive anim-event sink on casting NPCs, logging the
  exact cast sequence (`[castobs]`) so MFO can OBSERVE-AND-REPLICATE the real cast
  path instead of guessing a trigger.
- **`feat/alias-drive` SHELVED** (design.md §5): package SUBSTITUTION, wrong model.
  Tag `archive/alias-drive-shelved-2026-09-04` (LOCAL only pending push). Nothing
  from it is on `main`; the shipping tree carries no ESL/quest/alias-pool/
  PutCreatedPackage-write.
- **Field test**: MFO heal on Jesper (non-alias). Expect `[ch.8b] ... CLAIMED`,
  MFO's animated `[cast]` line, `[obs] ... PACKAGE STABLE`, and the follower moving
  during the cast. CI-green pending (CI-only build).

## Where we are

**Framing (marth 2026-09-02): APMF is a MODERATOR — it ARBITRATES + DENIES, it NEVER
generates behavior (design.md §1a, INVARIANTS #0).** Its only lever on the engine is
DENY (suppress the losing source at its source). It calls NO behavior-generating engine
function (`StartCombat`, `CastSpellImmediate`, movement drive, anim trigger); the CLIENT
executes behavior with its own proven mechanisms and APMF just makes it win. Once it owns
a facet, nothing else reaches it except through APMF; a re-assert loop is a FAILED block.
**ch.6 (combat-target) is ARBITRATION-ONLY** — the client commands the target; APMF only
records the claim. **ch.8 is ARBITRATION + DENY, not arbitration-only** (corrected 2026-09-07): a `kIntent_SelectSpell` claim is enforced at two gates — `core/CastGate.cpp:124` (0x0A `CheckCast`) and `core/EquipGate.cpp` (0x0F `CheckShouldEquip`) deny any spell/staff that is not the claim's `param.form` (plus its allow-list). The "arbitration-only" wording dates from the 2026-09-02 #0 correction and was never updated when the deny landed the same day. The CHANNEL still makes no engine write; the
enforcement lives one layer down in the gates. (A CTD from a ch.6
`StartCombat` executor is the cautionary case that fixed this drift — see INVARIANTS #0.)

**Phase 1 is built and on `main`: the MULTI-NPC arbiter + the real C-ABI client
API + the full documented channel catalog.** This replaces v0.1.0's single
crosshair-captured target.

- **Multi-NPC control map** (`core/ControlMap`): a hash map keyed by NPC FormID →
  that NPC's control state (engaged channels + per-channel client claims + captured
  package). Any number of NPCs controlled independently and simultaneously.
  - **Performance (#13):** the `0xAD` hook calls `OnActorUpdate` for EVERY NPC every
    frame; an uncontrolled NPC pays an `empty()` check + ONE hash lookup that misses,
    nothing else. Only a controlled NPC runs its channels (most no-op).
  - **Threading — single-writer (#12):** client `Request`/`Release` (any thread)
    only ENQUEUE a POD op under a brief lock; the map is mutated ONLY on the game
    thread — `Drain()` (once/frame, from the PlayerCharacter `0xAD` seat) applies the
    queue, `ReleaseAll()` clears. The per-NPC hot path reads lock-free.
- **Client API (Layer 2) is REAL** (`APMF_API.h` + `core/ClientAPI.cpp`): an
  inter-plugin C-ABI. A separate client DLL (MFO — soon a mandatory prerequisite)
  gets a POD struct of function pointers via the exported `APMF_GetInterface`, and
  calls `Request(actorFormID, intent, basis) -> handle` / `Release(handle)` — or
  `RequestEx(…, const APMF_Param*)` (ABI v2) to name WHICH thing (cast-select's spell,
  combat-target's target). No C++ class / STL / vtable crosses the boundary. `basis`
  arbitrates same-channel
  same-NPC (higher wins; tie → earliest); the channel stays engaged until the LAST
  claim releases. APMF holds ZERO client-specific code (#14); the header + the query
  fn are the ONLY seam. `APMF_API.h` is APPEND-ONLY forever.
- **Full movement block** (ch.1, the reference channel done right): `SetDontMove`
  alone (v0.1.0) blocked translation but not the move INTENT — run-in-place +
  teleport-snap. Now `KeepOffsetFromActor(self, offset 0)` nulls the move GOAL at the
  source (planner sees "already there", produces no locomotion) PLUS `SetDontMove`
  locks translation. Result: a clean stand-still — no walking, no run-in-place, no
  snap. Both Address-Library bound (verified IDs, #8), package left current.

Full nav: `MAP.md`. Design: `design.md` + `Docs/ARCHITECTURE.md`. Rules:
`Docs/INVARIANTS.md`. Per-channel catalog: `Docs/CHANNEL-MAP.md`.

## Built — the FULL documented catalog (first-release baseline, 13 channels)

The first release ships the full commonly-documented catalog as a baseline
benchmark (MFO will exceed it immediately). Each is a small self-registering module
exposed through an `APMF_API::Intent`. Test surface (**OPT-IN, DEFAULT OFF (2026-09-07).** No keyboard sink is registered unless `[Input] EnableTestSurface=1` in `Data/SKSE/Plugins/APMF.ini`, so in a shipped game no scancode below does anything at all (CLAUDE.md: probes are fully passive, config-gated, default OFF).): aim the
crosshair at an NPC + the key ADDS it to the controlled set; aim another + a key adds
it too; **Numpad0 releases ALL**. Logs to `Data/SKSE/Plugins/APMF.log` (`[ctl]`/`[obs]`/`[test]`/`[api]`).

| Key | Ch | Facet | Kind | Mechanism |
|-----|----|-------|------|-----------|
| Num1 | 1 | movement FULL block | source-block | `KeepOffsetFromActor(self)` + `SetDontMove` |
| Num2 | 11 | disposition (4 AVs) | source-block | aggression/confidence/assistance/morality |
| Num3 | 5 | headtrack look-up | **known-incomplete block** | own point slot; Tick re-assert (flagged) |
| Num4 | 8 | casting CLAIM | claim + T2 DENY (gated, not arbitration-only — `CastGate.cpp:124` + `EquipGate.cpp`) | records owner and denies every OTHER spell/staff at 0x0A/0x0F; CLIENT selects the spell + fires (no APMF write) |
| Num5 | 4 | weapon draw | one-shot | `DrawWeaponMagicHands` |
| Num6 | 10 | dialogue pause | one-shot | `PauseCurrentDialogue` |
| Num7 | 1a | gait scale (x0.5) | source-block | `kSpeedMult` AV (arbitrary factor) |
| Num8 | 16 | stealth (silent+keen) | source-block | `kMovementNoiseMult` + `kDetectLifeRange` |
| Num9 | 3 | sneak/crouch | one-shot promote | `NotifyAnimationGraph(SneakStart/Stop)` |
| Num- | 6 | combat-target CLAIM | arbitration-only (#0) | records owner; CLIENT commands the target (no APMF combat call) |
| Num+ | 12 | idle/animation | one-shot | `NotifyAnimationGraph(IdleForceDefaultState)` |
| Num* | 14 | shout select CLAIM | arbitration-only (#0) | records owner; CLIENT selects via its own `EquipShout` (no APMF equip call) |
| Num. | 15 | unequip weapon | source-block | `GetEquippedObject`+`Unequip/EquipObject` |

Every channel keeps the package coherent (no substitution) and restores state on
release / disengage / pre-load-game. Only Headtrack re-asserts (flagged #2). ch.2
facing is not a separate channel — it rides the movement gate.

## Fix pass (trailing review, folded in)

- **C-ABI exception guard (#14):** `APMF_Request`/`APMF_Release`/`APMF_GetInterface`
  each wrapped in `try/catch(...)` — no throw crosses into the client DLL.
- **FormID threaded through Engage/Tick/Release:** channels key per-NPC state by the
  `id` (not `actor->GetFormID()`), so a null/deleted actor still cleans + restores —
  no state-map leak, contract met.
- **KeepOffset reloc IDs VERIFIED** (36870/37894, 36871/37895) against shipping SKSE
  source with the identical signature + verbatim SetDontMove anchor (#8).
- **AV clobber guard:** the ledger stores `{prev, applied}` and restores `prev` only
  when the AV still equals `applied` (else the newer external value wins).
- **Co-save record versioning (v0.2.2):** adding `applied` changed the record layout
  12→16 B, so `kRecordVersion` is bumped to 2 and `Load` branches per version — a v1
  record reads its 12-byte entries and restores UNCONDITIONALLY (no `applied`); a v2
  record uses the clobber guard. A reader per version is kept forever (#15).
- **Log hex formatting (v0.2.2):** on the deck every `{:08X}` rendered as raw garbage
  bytes (corrupting the log to binary) while decimal/strings were clean; the same
  toolchain formats `{:X}` fine for MFO, so the trigger is APMF-build-specific and not
  statically isolable (typo/encoding/arg-type/config/formatter all ruled out). Robust
  fix (#16): all hex now formats via `apmf::log::Hex()` (manual ASCII hex, logged
  through the clean string path); no `{:X}` spec remains in any log call.
- **AvLedger hardening:** `Load(intf, version)` threads the record version; `Save`
  checks `WriteRecordData` and logs on failure.
- **Equipment save-safety:** decided + documented (#15) — only AV channels are
  co-saved; Equipment must not be held across a save (self-heals via AI re-equip).

## Save/load safety (Phase 1)

- **Persisted AV overrides are CO-SAVED (#15).** The AV channels (disposition, gait,
  detection) route every write through `core/AvLedger` (co-saved via SKSE
  serialization), so a save-while-engaged + reload restores the AV regardless of
  live engaged-state and never strands it. `kPostLoadGame` sweeps + clears;
  `OnRevert` wipes ledger + control map.
- **No stale-pointer deref:** every Release resolves the actor FRESH by FormID
  (`LookupByID`) / handle — never a cached raw pointer — so kPreLoadGame with a
  torn-down actor is safe.
- **VR:** input test surface is NOT armed on VR (hooks refuse; no drain seat).
- **Headtrack Release** now actively CLEARS the point slot
  (`ClearActionHeadtrackTarget`), not just stops re-asserting.

## Post-first-release GAP work (do NOT attempt without a live probe)

Marked GAP in `Docs/CHANNEL-MAP.md`; deliberately left for after the first release:
- Combat ACTIONS behavior tree (ch.7).
- Casting TRIGGER suppression (ch.8, no documented suppressor).
- Headtrack all-types FULL block (ch.5) — block the AI's headtrack write at the
  `0xAD` hook so the re-assert stopgap can be removed.
- Sustained package-procedure activities (ch.9).
- Facial-expression setter (ch.13, not exposed in this CommonLib build).
- Per-request FORM/target params in the API (a v2 addition): ch.8 left hand, ch.12
  a specific `TESIdleForm`, ch.14 an arbitrary shout, ch.15 an arbitrary item, ch.6
  an arbitrary target. Today those channels use a fixed demo form/target (the
  CastingSelect-Firebolt precedent); the mechanism is bound and ready.

**Movement PROMOTE is NOT a blocker.** Once the movement source is BLOCKED, driving
the walk is uncontested; wiring the promote feed (`IMovementDirectControl`) is a
driver choice for MFO integration, not a mystery.

**▶ 0x49 PACKAGE-OFFER PROBE (throwaway, on `main`; NOT wired to any client, NOT a
travel/nav build).** Demystifies the ONE intentional package-tier promote (design.md
§5a / INVARIANTS #3): hook `Actor::CheckForCurrentAliasPackage` (vfunc **0x49**) on
`VTABLE_Character` ONLY and return a client's package for a claimed actor → the engine
runs it natively. `native/core/AliasPkgProbe.{h,cpp}`; installed at kDataLoaded after
the 0xAD hook; game-thread eval pump on `Arbiter::OncePerFrame`; test hotkey DIK `0x57`
(F11) toggles a single-actor offer claim on the aimed NPC + `EvaluatePackage(true,false)`
(RELOCATION_ID 36407/37401, resetAI=false). **Phased:** Phase 0 (armed now, no claim,
no package needed) answers the make-or-break — *does 0x49 fire?* (census logs hit count
+ thread + returned pkg; **0 hits ⇒ devirtualised/inlined ⇒ mechanism DEAD, stop**);
Phases 1-3 (engage/release/save-load) now ARMED — `kProbePackageForm` is set to
`DefaultSandboxCurrentLocation256` (Skyrim.esm `0x000956B8`, a vanilla radius-256
current-location sandbox, verified by parsing Skyrim.esm's own PACK group directly,
not guessed), engage/release logs the `ExtraAliasInstanceArray` size before/after
(must be UNCHANGED), and `kPreLoadGame` now drops the claim with no engine call
(Phase 3, no latch). For marth to field-test on Cicero (owner quest 0x0009BE51) or
any generic NPC, 3 deck cycles.

**▶ T1/NATIVE-BIT PROBES (throwaway, on this branch; see `Docs/PROBE-ALLOWANCE.md` for
the full hotkey map, method, and pass/fail criteria; all probe/test hotkeys are numpad
— F-keys are occupied by the game/modlist).** T1 = combat behavior-tree leaf
`Enter`/act (slot 0x02, all 70 `VTABLE_CombatBehaviorTreeNodeObject_*` leaves,
`core/T1Probe.{h,cpp}` + the local `core/CombatBehaviorRE.h` RE:: extension since
CommonLib doesn't ship these classes) — Phase 0 OBSERVE (NumpadEnter claim, shared
with the 0x49 probe) + Phase 1 DENY the Attack leaf via a runtime-derived `SetFailed`
(disassembled from `ForceFail`'s own body, NumpadSlash toggle). Native-bit = a plain
`kAttackingDisabled`/`kCastingDisabled` toggle on the aimed NPC, no hook
(`core/NativeBitProbe.{h,cpp}`, Numpad1/Numpad2). Both field-test-first,
hotkey-driven, NOT wired to any client.

**T4 (`TESActionData::Process` body-command seat) was built, field-CRASHED, and
REMOVED (2026-09-03).** Its devirtualised fallback (`SKSE::GetTrampoline().
write_call<5>` at valhalla's known call site) collided with SCAR.dll's own hook on the
same AI attack-start path — execute-AV in ordinary combat, not even during a probe
keypress (the patch was live from `Install()`). Full crash record in
`Docs/PROBE-ALLOWANCE.md` "T4 — DEFERRED". Not a coverage dead end: T1 already covers
combat body-commands (chain-safe `write_vfunc`), so this falls through to T1 rather
than opening a gap; only the non-combat body-command slice (sneak/draw/activate/idle
OOC) still awaits a chain-safe seat. **New standing rule from this crash:**
`Docs/INVARIANTS.md` #17 — vtable hooks (`write_vfunc`) ONLY, no raw call-site patches
ever, ADAPT to a redundant alternative seat rather than degrade when a preferred one
is contested/absent/devirtualised. Also recorded in `design.md` §10.

## Allowance channels ch.7 / ch.9 graduated (2026-09-03)

The two field-proven allowance probes (`Docs/PROBE-ALLOWANCE.md` — T1 combat
behavior-tree leaf deny, and the 0x49 package-offer redirect) are now REAL,
API-driven channels; the throwaway hotkey-claim surface (`T1Probe`,
`AliasPkgProbe`, `ProbeClaimSet`) is REMOVED — never left installed alongside
the real channels on the same vtables (`Docs/INVARIANTS.md` #17).

- **ch.7 combat-action** (`native/channels/CombatAction.cpp` arbitration +
  `native/core/ActionGate.cpp` enforcement): `kIntent_CombatAction`,
  `APMF_Param.ival` = an `APMF_API::CombatActionCategory` bitmask of leaf
  categories to DENY (starts with `kCombatActionCat_Offense`, append-only for
  future categories). Reuses the proven T1 mechanism verbatim: `write_vfunc`
  slot 0x02 on all 70 `CombatBehaviorTreeNodeObject_*` leaves, the `+0x158`
  A‖B actor-resolution, and `CombatBehaviorForceFail`'s own original `act()`
  as the deny call. A leaf is denied only if its classified category bit is
  set in the winning claim's mask; unclassified leaves (movement/defense/
  utility) are never looked up at all.
- **ch.9 offer-package** (`native/channels/OfferPackage.cpp` arbitration +
  `native/core/PackageGate.cpp` enforcement): `kIntent_OfferPackage`,
  `APMF_Param.form` = the `TESPackage` FormID to offer. Reuses the proven
  0x49 mechanism verbatim: `write_vfunc` on `VTABLE_Character[0]` slot 0x49,
  never-null fallback to the engine's own answer, one
  `EvaluatePackage(true,false)` nudge on Engage/OnOwnerChanged/Release (now
  driven by the Channel lifecycle instead of a hotkey-queued op).
- Both intents (`14`/`15`) and the `CombatActionCategory` enum are
  append-only additions to `APMF_API.h` — no existing field/enum value
  changed. Neither channel needs bespoke `kPreLoadGame` handling: the generic
  `ControlMap::ReleaseAll` already calls every channel's `Release()`.
- ~~**Not yet field-tested** (built + CI-green only, same as every prior
  graduation before its own deck pass) — marth reviews the diff before Pass B.~~
  **FIELD-RUN 2026-09-06, and the result was NOT a pass (recorded 2026-09-07).** ch.7 was not
  exercised. ch.9 ran and engaged **0 of 6** dispatches: the `EvaluatePackage` nudge fires
  BEFORE the claim publishes, so the engine's 0x49 question is answered with the pre-claim
  package (MFO `Docs/DIAG-2026-09-06-loot-travel.md`). The redirect itself is sound — 16/16
  when it is asked with a published claim standing — and the engine contributes ZERO
  evaluations of its own. Fixed by `fix/apmf-offerpackage-nudge-ordering`, MERGED to `main`
  2026-09-07: the nudge is now posted one main-thread hop PAST the claim's publish. **Not
  re-run on a deck yet** -- 0-of-6 has not yet been shown to be 6-of-6.

## Client API (Layer 2) — REAL

`APMF_API.h` (the shared header) + `core/ClientAPI.cpp` (the impl). A client:
`GetProcAddress(GetModuleHandleA("APMF.dll"), "APMF_GetInterface")` → `fn(kABIVersion)`
→ a `const APMF_API_v1*` (null on ABI mismatch); check `p->abiVersion` and cast up to
`APMF_API_v2*` (>=2), `APMF_API_v3*` (>=3), … up to the newest struct the client uses
→ `Request/RequestEx/Release/Repoint/SetSpellAllowList/RequestCast/GetCastProxy/
IsCastActive`. `APMF_GetInterface` returns NULL if the client asks for a version newer
than APMF implements.
`RequestEx` carries the POD `APMF_Param` (`form`/`fval`/`ival`) — cast-select reads
`param.form` as the spell (no param → Firebolt), combat-target as the target (no param
→ player). `Repoint(handle,param)` re-points a live claim in place (same handle) — the
retarget primitive (combat-target switches the held foe without release/re-request).
Forwards to `ControlMap` enqueue (the SAME path the hotkeys use — one control path).
Frozen, append-only (#14/#14a): each ABI = a prefix-extension struct. **The current
`kABIVersion` is in `native/APMF_API.h` and only there** (#14b — this line said 3 while
the header was at 6). New slot ⇒ bump; a new bit in an already-frozen word ⇒ NO bump,
because MFO calls `fn(kABIVersion)` once with no downward retry and a bump turns its
whole owned-cast model off against any older APMF.

## Build / CI

- Compile is **CI-only** (GitHub Actions, `native.yml`, on `native/**`):
  `gh run list -R marthofdoom/APMF`. Windows + vcpkg + colorglass CommonLibSSE-NG,
  same toolchain/baseline as MFO.
- CMake **GLOBs** `native/**/*.cpp` so a new channel needs no build-file edit.
- Pinned CommonLib API-surface gotchas + the verified Address-Library IDs (movement
  block, StartCombat) are in INVARIANTS #8 (verified against the fork's headers, not
  memory).

## Next

*(Rewritten 2026-09-07. The previous list was 2026-09-02 content — "field-test the 13 channels"
and "MFO integration (Phase 3)" have both been done since v0.9.0/v0.9.1, and a stale Next list in
the living handoff is how a finished item gets re-planned.)*

1. **FIELD-RUN what merged on 2026-09-07**, because none of it has been on a deck: the
   renewable cast TTL, `kCastFlag_DenyHandOnly` (dormant until a client sets the bit), the
   spell score steer, the `[t2c]` deny log, and the ch.9 nudge posted past `Publish()`. The
   ch.9 pass criterion is the one that was 0-of-6.
2. **Close the cast facet's REMAINING open gaps** (`Docs/DENY-COMPLETENESS-AUDIT.md`): gap 10
   (a weapon takes the claimed hand — no weapon-side admission gate exists), gap 12 (the
   request-to-publish window) and gap 13 (a spell already charging). Gap 9 needs a CLIENT to
   set the deny-only bit; gap 11 needs a client that RE-POINTS instead of re-requesting.
3. **Finish the double-0x0A migration**: MFO still installs its own `CheckCast` hook outside
   APMF's gate (`Docs/SPEC-GRADUATED-CAST.md` §3, `Docs/HOOK-SITE-COVERAGE.md` §6) — latent
   today, and the collapse of castLvl 1-3 under APMF has never been measured.
4. **Probe the GAP channels** (movement PROMOTE first) on a live runtime — `feat/pfp-phase0-movement`
   is the standing Phase 0 for that, INI-gated and not yet field-run.
5. **Weapon-vs-weapon admission** (open gap 1 / row 15): the weapon CONTEXT-node seat, with its
   own field test for over-suppression.
