# Plan: the denied staff loop, the sneak that never takes, the one-arrow bow (2026-12-22)

Status: PLAN ONLY. No code is changed by this branch. A fresh Opus agent codes each slice and another Opus reviews it. All of it is tier A.
Base: main df2d434 (DLL text 9de6774f). Field source: `_agentlogs/mfo/diag-selftest-1222.md` (D1, D2, D3) and `_evidence-deck/1222/{MFO,APMF}.log`.
Engine facts with their ids are also in `_agentlogs/apmf/engine-notes-sneak-bow-deny-1222.md`.

Every claim below is marked PROVEN (read in the disassembly or in the log), INFERRED or UNKNOWN.
Disassembly was read on the unpacked 1.6.1170 binary first, then checked on 1.5.97, 1.7.104 and 1.6.1179 where a row says so.

## 0. Short answers

| | Cause | Fix | New seat | ABI |
|---|---|---|---|---|
| D3 bow | Harbinger equips ammo with count 1. The first shot uses the worn arrow up and the engine's action gate then refuses every Right Attack without a word. Cause of the count PROVEN, the emptying INFERRED. | Equip ammo with the carried count, as the engine's own leaf does. | none | none |
| D1 staff | The staff's 15 selection seats (and the 15 spell ones) live in EquipGate.cpp, which never asks ch.17. The item deny list is only read by HandBlock's 5 classes. PROVEN. | EquipGate asks the same ch.17 reader HandBlock uses, at the same seat. | none | none |
| D2 sneak | The sneak bit is set only by the engine's action road. A bare graph event crouches him and sets nothing. In combat the engine also stands him up itself unless its controller byte says hide. PROVEN. | Write the two inputs the engine reads (forceSneak, controller byte +0x34) before its own update. The engine then sneaks him, keeps him and stands him up after. | none (one new step in the existing 0xAD seat) | none |

Slice order: S1 (D3), S2 (D1), S3 (D2). S1 and S2 each ship alone. S3 changes the order inside the central seat and gets its own field cycle.

## 1. D3: one arrow, then nothing

### 1.1 What the leaf checks (PROVEN, 1.6.1170)
The RangedAttack node (vtable 0x18732F0, slot 2, body id 33144 at 0x556130) runs four tests. None of them logs.
1. id 38597 (0x6B9030): actor flag +0x204 bit 20 clear. Attack state 0 needs the graph bool `IsAttackReady`. Any other state must be 13 (bow, crossbow) or 4.
2. id 46950 (0x841850): the target is engaged and was seen inside `fCombatTargetEngagedLastSeenTime` (3 s).
3. id 44385 (0x7F6D40): the aim controller agrees.
4. id 44446 (0x7F9770)(actor, 5): the Right Attack action is processed.

Test 4 goes through the action gate id 39002. At 0x6CF504..0x6CF57D it refuses Right Attack for a drawn bow or crossbow when the actor has no current ammo, or the ammo is the wrong kind. For an NPC that refusal is silent. So the leaf is entered, the action is refused, and the leaf is entered again.

### 1.2 Why there is no current ammo
- PROVEN. `channels/EquipAuthority.cpp:621` equips every declared item with count 1, ammo included.
- PROVEN. The engine's own ranged leaf (id 48126) reads the carried count (id 19701, call at 0x8781B4) and passes it as the count (0x8781D6, EquipObject at 0x8781E6).
- PROVEN in the log. Both stalls start with an `External(APMF.dll)` Iron Arrow equip (11:01:22.284 and 11:20:46.669). Each is followed by exactly one BowRelease (11:01:25 and 11:20:50). The engine's own CombatNode ammo equip at 11:21:47.217 is followed by 10 shots in 26 s. Cicero, whose ammo the engine equipped, shot 7 and 5 in a row.
- INFERRED. The worn stack of 1 is used up by that shot. The consumption site was not disassembled. The log fits it exactly and fits nothing else in 1.1.

A capable archer nocks from the whole quiver. Wearing one arrow is not something a person does.

### 1.3 The fix (slice S1)
One shared reader, so no second caller gets it wrong again (principle 12):

`std::uint32_t apmf::equipsink::EquipCountFor(RE::Actor*, RE::TESBoundObject*)`: for a form of type AMMO, the carried count from the inventory read EquipAuthority.cpp already uses at :250-286, floor 1. For everything else, 1. To change how many of a kind are worn, edit this one function.

Callers:
| Site | Today | After | Note |
|---|---|---|---|
| `channels/EquipAuthority.cpp:621` | 1 | `EquipCountFor` | the defect |
| `channels/SubstrateEquip.cpp:614` | 1 | `EquipCountFor` | puts a stowed hand item back. Ammo is not expected there. UNCHECKED, so use the reader anyway. |
| `channels/Equipment.cpp:99` (ch.15 release) | default 1 | `EquipCountFor` | a weapon. 1 is right. Same reader for one rule. |

Other kinds, as asked:
- Scroll: 1 is right. The engine's own item leaf (id 48124) passes count 1 at 0x877F16 for every combat item, scrolls and staves included. PROVEN. ch.17 does not place scrolls at all (it governs ARMO, WEAP, AMMO, LIGH).
- Second one-hander: 1 per call with the hand's slot is right, same leaf. Two copies of one form are two calls. PROVEN for the engine leaf.
- Thrown weapons: the engine has no such class. Mods build them as AMMO or as a WEAP. The reader goes by form type, so an AMMO one gets its stack and a WEAP one gets 1. No list data is read.
- The ammo UNEQUIP at EquipAuthority.cpp:265 / :286 already passes the worn stack. Leave it.

MFO's own equips (report only, not in S1's file boundary):
- Right today: `cast/EquipSilver.cpp:199` and `:267` pass the carried count for ammo.
- 1 and right: `Upkeep.cpp:376` (torch), `Upkeep.cpp:492` (heal item), `EngineOps.cpp:225` (potion), the weapon calls in `cast/Equip.cpp`.
- UNCHECKED: `logistics/Gear.cpp:944` and `Loadout.cpp:157` equip a generic item with 1. If ammo can reach either while ch.17 is not the owner, it is the same defect. One grep by the MFO coder settles it. File it as an MFO card. Do not fix it in the Harbinger slice.

Seat, thread, save: no seat, no id, no offset. Runs where the enforce pass already runs (game thread, inside `ApmfEquipScope`). Nothing saved. No INI switch: it is a bug fix and a switch would only keep the bug selectable. ABI none. Works the same on all four runtimes because it only changes an argument.
Conflicts: none with Harbinger's seats. The sink sees the same equip with a larger count. Check `EquipSink.cpp:495` copies the count through for the queued node (it says it does).

### 1.4 Proof and the probe
- Log: add `count=N` to the existing ch.17 equip line. After the fix the Iron Arrow line shows the carried count.
- Passive probe P-D3, no new seat, for the case the fix does not cure it. In the existing post-update step of the 0xAD seat, for an actor who has a ch.17 claim and a drawn bow or crossbow, read: current ammo form and worn count, attack state, graph bool `IsAttackReady`, flag +0x204 bit 20, seconds since the last BowRelease. Log one line when any value changes, and at most one line per actor per 2 s otherwise:
  `[probe ranged] 0x<actor> ammo=0x<form> worn=<n> carried=<n> atkState=<n> ready=<0|1> f204b20=<0|1> sinceShot=<s>`
  Switch `[Probe] bRangedAttackProbe`, default 0 (a probe is not a feature). Offsets for the flag and the state are checked per runtime or that runtime does not run the probe and says so once. This names test 1 or test 4. Tests 2 and 3 are named by elimination with the existing target lines. If they must be read directly it needs a seat on the node and that is a new plan.
- Wrong if: after S1 the line shows `worn` > 1 and he still fires once. Then turn the probe on. One field run names the check.

## 2. D1: the denied item the AI keeps choosing

### 2.1 Every road by which the combat AI picks an item (1.6.1170)
PROVEN. There are 80 concrete `CombatInventoryItem` classes. `CheckShouldEquip` (slot 0x0F, vtable +0x78) is the selection gate. It has five call sites: the pre-loop id 44868 at 0x80FF32 and the evaluate id 44899 at 0x813AF2, 0x813D38, 0x814270, 0x8144B2. A NO there means the item is not chosen. That is the source.

| Item class | Count | 0x0F seat today | Asks the ch.17 deny? | State |
|---|---|---|---|---|
| Melee (weapon, also fists item 0x1F4) | 1 | HandBlock | yes | fine |
| Ranged (bow, crossbow) | 1 | HandBlock | yes | fine |
| Shield | 1 | HandBlock | yes | fine |
| OneHandedBlock | 1 | HandBlock | yes | fine |
| Torch | 1 | HandBlock | yes | fine |
| Staff, T<Staff> x15 | 15 | EquipGate | NO | THE HOLE. PROVEN. Breaks the v33 text in `APMF_API.h:3063-3100` ("The combat selection seat answers NO for it"). |
| Spell in a hand, T<Magic> x15 | 15 | EquipGate | not a ch.17 form | asks ch.8 / 8b / 15 and the skill gate. A SPEL can not be on the item deny list today. No hole, no facility. |
| Scroll, T<Scroll> x15 | 15 | none (only the ch.24 bracket on two kinds) | no | INFERRED hole of the same shape: the sink's hand step can refuse a scroll into a held hand after the AI chose it. Not seen in a log. Follow-up F1. |
| Potion, T<Potion> x15 | 15 | PotionAllowance (ch.30) | own facet | fine for ch.30. Not a ch.17 form. |
| Shout / power, T<Shout> x15 | 15 | none | no deny exists | ch.14 arbitrates, it does not deny an item. Not in scope. Named so nobody reads the table as complete for shouts. |
| Ammo | not an item | none | no | Ammo rides on the ranged item (+0x30) and is equipped by the ranged leaf (id 48126). A denied AMMO is refused at the sink only. INFERRED hole. Follow-up F2. |

Other roads that put an item in a hand and are not the combat AI: package procedures, Papyrus, the player's gift menu, other mods. The sink is the right gate for those, because they have no selection step to answer.

Unknown: `CalculateScore` (slot 0x0C) is not seated and does not need to be. A NO at 0x0F removes the item whatever it scored.

### 2.2 What the log shows (PROVEN)
- `[t2a seat 0x0F] ... item=0x8007A79B`: the staff's item carries the WEAP form, so `BoundOf` (HandBlock.cpp:160) can name it.
- The claim's scope is owned=0x01 denied=0x02. The staff and the swords are refused by the item deny list. The sink text "a denied category" is the wrong wording for that case.
- `path=CombatNode site=38894+0x170 ret=877F1B ... cat=Left ... verdict=deny`, every 2.04 s, 399 times.

### 2.3 Is "this is why he idles" right?
INFERRED, strongly. Laps with a staff refusal: 131, attacks in 5 of them (12 attacks). Laps without: 77, attacks in 48 (117 attacks). The mechanism is known: an item's sequence is {equip, then the attack link} (HandBlock.cpp:360-367), so an item whose equip never lands never attacks, and the 2.04 s is the AI choosing it again. It is not proven that nothing else holds him. The proof is the acceptance check in 2.6: zero CombatNode denies for the staff and an attack rate like the clean laps.

### 2.4 The fix (slice S2)
No new seat. EquipGate's thunk already sits on all 30 Magic and Staff vtables.

1. `core/HandBlock.h`: one new public function, the only thing EquipGate may call:
   `bool apmf::handblock::SelectionDenied(RE::Actor*, CombatInventoryItem*, std::uintptr_t retRva, const char* tag)`.
   It resolves the form with `BoundOf`, returns false at once when there is no bound form, no ch.17 claim (`ControlMap::Get().TryGetEquipSet`, lock-free) or the form is not one ch.17 governs, and otherwise calls the existing `DeclaredSetAnswer` (HandBlock.cpp:252). One reader for every class. To add a class to the deny, register its vtables at a seat that calls this.
2. `core/EquipGate.cpp`: rename the thunk body to `EquipGateBody(a_this, a_actor, a_ret)` and make the registered thunk a thin wrapper that captures `_ReturnAddress()` itself, asks `SelectionDenied` first and returns false on a deny, and otherwise returns the body. A denied item is never passed to the engine's original and never to the ch.8 logic, so no cast state is touched for it.
3. Order: the ch.17 deny answers before everything, including the non-chaining Restore `return true` at EquipGate.cpp:750 and the YES exits at :1139, :1155, :1209. The wrapper gives that for free.
4. Tripwire (never a mask, principle 7): in the sink, when the same actor and item are refused from the CombatNode path more than 3 times in 10 s, log once per actor and item per minute:
   `[equip sink] LOOP 0x<actor> item=0x<form> '<name>' refused <n>x in 10 s from the combat AI: a selection seat is not asking the deny (class <rtti>)`.
   It changes nothing. It makes the next hole of this shape a one-run find.
5. Wording: the sink says "on the item deny list" when the item list refused it, "a denied category" only for the category mask.
6. Offline census `tools/item_road_census.py`: walks the RTTI of each unpacked binary, lists every class deriving from `CombatInventoryItem` with its slot 0x0F address, and compares with the vtables HandBlock, EquipGate and PotionAllowance register. Output is the table in 2.1 per runtime. CI or a local run fails when a class has no row. The table lives in one place, `Docs/HOOK-SITE-COVERAGE.md`.

Per runtime: nothing new to verify. The 30 vtables are already rows in `VerifiedAddresses.h` for 1.6.1170, 1.5.97, 1.7.104 and 1.6.1179, and a runtime where EquipGate refuses today keeps refusing, loudly, with the staff deny absent there. The census must print that case.
Thread: the combat thread, as today. Reads only: `TryGetEquipSet` and the reader's own RCU reads. `t_last.refused` is thread local. No lock is taken. No `CombatController` member is touched.
Save and uninstall: no state. Nothing to sweep.
INI: `[HandBlock] bStaffAsksEquipDeny`, default 1. 0 = today's behaviour, for field comparison only. Add it to `Docs/INI-REFERENCE.md`.
ABI: none. The fix makes the v33 text true. Add one line to `Docs/APMF_API-HISTORY.md` saying staves now honour it.
Conflicts: none new. The seat, its install order (plugin.cpp:195-196) and its chaining stay as they are. Mods that swap combat item vtables would already break EquipGate's self-check.

### 2.5 Edge cases
- Every item he has is denied. The AI falls back to the fists item (0x1F4). Today the reader refuses that too as "off the declared set" when the hands are owned (PROVEN in the log), so he has nothing and stands. A person with no allowed weapon uses his fists or backs off. He does not stand still. Recommended rule, as follow-up F3 and an owner question: the fists item is never refused by the item deny list, and is refused by "off the declared set" only while a declared hand item is actually wearable. S2 does not change it, so S2 can not make this case worse: today he loops on the staff, after S2 he reaches the same fists answer sooner.
- The deny changes in the middle of a plan. Selection already happened, so the equip leaf runs and the sink refuses once. That single refusal is the correct output gate for a late change. The next selection (2 s cadence, PROVEN from the log) answers NO at the source. If the denied item is already in his hand, the ch.17 enforce pass takes it off as it does today. The tripwire's threshold of more than 3 in 10 s is above this one-off by design.
- A deny lifted mid-fight: the next selection sees it. Nothing is cached in the seat.

### 2.6 Acceptance for S2
- Offline: the census prints 80 classes on each runtime with a seat and a "asks ch.17" answer for each, and Staff x15 says yes.
- Offline: comment-strip diff shows the body of `EquipGateBody` is byte-for-byte the old thunk except the `_ReturnAddress()` line.
- Dev self-test in MFO, `strict.deny_staff` (framework `native/selftest/`, pattern of `strict.stand_bow` in TestsStrict.cpp): lend any follower a staff and a one-handed weapon, declare the weapon, put the staff on the deny list, start combat with a lent target, run 30 s, then end and take the lent items back. Pass: at least 1 `[t2a seat 0x0F]` NO for the staff, 0 `path=CombatNode ... verdict=deny` for it, 0 LOOP lines, at least 5 attack starts. One run, fixed time, every retry counted, no loop. A second leg flips the deny on at second 10 and expects at most 1 sink deny.
- Field line that proves the inference in 2.3: over a real fight, `LOOP` count 0 and attacks per lap within the clean-lap range (117 in 48 laps on 12-22).
- Wrong if: the sink still denies the staff from CombatNode with the seat answering NO (then a sixth call site or another equip leaf exists, and the tripwire names the class), or he still idles with zero denies (then D1 was not why, and the idle goes back to diagnosis with this ruled out).

## 3. D2: the sneak that never takes

### 3.1 What sets and clears the bit (PROVEN, four builds where the table says so)
- The bit is actorState1 bit 9. Its only setter is id 37951 `SetSneaking(actor, bool)`. The only caller with true is the action result handler id 39004, for the event "SneakStart" of a successful action. `Stance.cpp:61-66` sends a bare `NotifyAnimationGraph("SneakStart")`. The graph crouches, the handler never runs, the bit stays clear. That is the 6 of 6 "graph 1, engine false". It is not special to combat.
- The player's toggle and Papyrus `StartSneaking` both process a `TESActionData` with the default object ActionSneak (0x3B). The action gate refuses it only for a mounted actor.
- `Actor::Update` (the function Harbinger's central seat wraps, Character slot 0xAD) holds the engine's own reconciler. Each update, for a non-player with 3D:
  wanted = in combat ? `combatController->byte[+0x34] != 0` : (`forceSneak` (actorState2 bit 2) or package flag bit 17 or (teammate and the player sneaks and a nearness test)).
  If wanted differs from `IsSneaking` it processes ActionSneak itself.
- So in combat the engine stands a sneaking NPC up on the next update unless the controller byte is set. `forceSneak` is not read in combat.
- The byte's engine writers: CombatBehaviorHide enter (1) and exit (0), WaitBehindCover exit (0), and two more pairs (ids in the notes file).

Detection reads the same bit (Linux-Native-Tools `stealth-detection.md`), so when the action sets it he is hidden by the engine's own rules, not only crouched.

### 3.2 The fix (slice S3): write the source, let the engine act
While a ch.3 sneak claim stands on an actor, a new step that runs BEFORE the original `Actor::Update` in the 0xAD thunk does two writes:
1. `forceSneak`: set actorState2 bit 2 (interlocked or, the field is a bit field the engine also writes).
2. If he has a combat controller: `cc->byte[+0x34] = 1`. The controller pointer is read fresh every frame and never kept.

The engine's reconciler, a few instructions later in the same call, sees wanted = true and runs ActionSneak through its own road. It sets the bit, plays the transition, and tries again every update until it takes. Nothing is forced and nothing is undone at the output. This is the portal shape: the engine's sneak state is the substrate and we hold its input.

Why before and not after: a new controller is born with the byte 0. Written after the update, the engine would stand him up for one frame at the moment combat starts, which is the worst moment. This needs `MAP.md:427-476` ("the original must run first") amended: the original still runs before every existing step, and one named pre-step exists for source writes that the original reads.

Release: clear the byte if we raised it, clear `forceSneak` if it was clear when we first set it. The reconciler then stands him up through ActionSneak on its next update. No SneakStop event from us. The old SneakStop confirm chain (`m_pendingStop`, `kMaxStopTries`) stays only for the legacy mode.

What we remember, per claimed actor, game thread only like the rest of Stance.cpp: forceSneak was set before us (bool), we raised the byte (bool).

### 3.3 How the claim ends, case by case
The engine now does the action, so each case is "what does the reconciler do":
- He is hit or staggered. Nothing clears the bit. If a stagger drops the graph out of sneak, the reconciler sees the bit is still set and does nothing. Sneak movement returns when the stagger ends. INFERRED (no stagger path was read). The read-back line in 3.5 shows it.
- He is detected. The engine does not end sneaking on detection. Hiding and being crouched are different facts. Whether to stay low after being seen is the client's call: MFO's `Concealment.cpp` (AbortHide, :793-794) releases the claim, and the engine stands him up on the next update. A person who has been seen stops creeping, so MFO should release. Harbinger must not decide it.
- He attacks or casts while the claim stands. Allowed by the engine (a sneak attack, a crouched cast). The claim stays. If the ActionSneak start is refused in the middle of an attack or cast, the reconciler tries again on the next update. UNKNOWN which states refuse it. Not masked: the read-back line says how long it took.
- The claim is released in the middle of an attack. We clear the inputs. The engine's ActionSneak stand-up may be refused until the swing ends, and the reconciler retries until it lands. No force from us.
- The combat controller goes away (combat ends, target dies). The reconciler switches to the out of combat rule on its own, and `forceSneak` is already set, so he stays down with no gap. A stale controller pointer is impossible because we read it fresh each frame.
- A new controller appears (combat starts). The pre-step writes the byte before the first reconcile.
- The engine's own Hide ends during our claim and writes 0. If that write lands between our pre-step and the compare in the same update, he stands for one update and crouches again on the next. INFERRED possible, not observed. The read-back counts it. If it shows, slice S3b seats the seven call sites of the byte's setter so a 0 for a claimed actor is dropped (ids in the notes file, each a 5-byte call).
- An engine Hide that began during our claim is still running at release. We clear the byte and he stands while the engine still thinks it hides. Known gap, same S3b cure.
- He dies, unloads or loses 3D. The reconciler does not run. Release still clears both inputs because they are plain writes on the actor. If the actor is gone, there is nothing to clear and the controller is gone with him.
- Mounted. The action gate refuses. The line says so once. Nobody sneaks on a horse.

### 3.4 Save, load, uninstall
- `forceSneak` and the sneak bit are in the .ess. At kSaveGame (which fires before the actor records are written) clear both inputs for every claimed actor and hold the pre-step until the co-save callback returns. Then the claim's writes resume. He may stand for the frame of a save. That is the price of never saving a forced sneak.
- Load: Stance state is not saved, so no claim exists. A follower saved in the middle of a sneak (a save from before this change, or a crash) has the bit set and no input holding it. The engine's reconciler stands him up on his first update. PROVEN from the reconciler's logic. Harbinger does nothing and must not: no sweep that forces a stand, which would also stand up an NPC whose package says sneak.
- Uninstall: with the sweep nothing of ours is in the save. Without Harbinger the reconciler runs on vanilla inputs.
- `ResetAllState` / kPreLoadGame: drop the per-actor memory without writing to actors that are about to be replaced.

### 3.5 Ids, offsets, checks
No call into the engine and no new hook. The only seat is the existing Character 0xAD entry. What must be right per runtime is three offsets, and the reconciler's own bytes prove them, so they are the self-check rows (`REL::SelfCheck::Row`, in `tools/verified_addresses/spec.json`, never hand edited in `VerifiedAddresses.h`):

| Runtime | Actor::Update | Row "Stance.Reconciler.CcHide" | controller | actorState2 | Row "Stance.Reconciler.ForceSneak" |
|---|---|---|---|---|---|
| 1.6.1170 | 0x667D40 (id 37348) | +0x54C `49 8B 86 60 01 00 00 0F B6 DB 40 38 78 34 0F` | +0x160 | +0xCC | +0x4F9 `41 8B 8E CC 00 00 00 C1 E9 02 F6 C1` |
| 1.5.97 | 0x5D6FB0 (id 36357) | +0x579 `48 8B 87 58 01 00 00 0F B6 DB 44 38 78 34 0F` | +0x158 | +0xC4 | +0x528 `8B 8F C4 00 00 00 C1 E9 02 F6 C1 01` |
| 1.7.104 | 0x67A7E0 (no Address Library, RVA row) | +0x55F, bytes as 1.6.1170 | +0x160 | +0xCC | +0x50C, bytes as 1.6.1170 |
| 1.6.1179 | 0x669F70 | +0x54C, bytes as 1.6.1170 | +0x160 | +0xCC | read by the coder, same method |

All PROVEN except the last cell. The bytes carry the offsets (`60 01` or `58 01`, `CC` or `C4`, `34`), so a build where they moved fails the row. A failed row means: the source write is not installed on that runtime, ch.3 keeps the legacy graph event, and one loud line says the sneak facet can not hide him there. VR refused as everywhere. The 1.7.104 action road refusal (backlog APMF-B300) does not matter here because we never call the action road.
The offsets are taken from these rows, not from CommonLib's `Actor` or `CombatController` headers. The controller byte is below 0x68, so the AE +8 layout trap does not reach it.

Thread: `Actor::Update` for a loaded NPC, the thread the 0xAD seat already runs on. The byte's engine writers are the combat behaviours. A byte store of 0 or 1 races only in the way the engine's own writers already do, and the next frame rewrites it.
Lock: none. The claim is read with `TryGetOwningClaim` (RCU). The per-actor memory is touched on the game thread only, like the rest of Stance.cpp.
Conflicts in Harbinger: `Hook.cpp:86-96` order (the pre-step is new), nothing else reads or writes these two inputs (grep `forceSneak`, `unk34`, `0x34` in native/ before coding). ch.31 combat move and the Hide facet can raise the same byte through the engine: covered in 3.3.
Conflicts with mods: anything that toggles NPC sneak through Papyrus `StartSneaking` or `SetForcedSneak`-like calls shares the inputs. Our release restores `forceSneak` to what it was at Engage, so a mod that set it during our claim loses it. UNKNOWN who else writes the bit in the engine itself (eleven writer functions found, not read). Low risk, named.
INI: `[Stance] bSneakSourceWrite`, default 1. 0 = the legacy graph event, which crouches and does not hide.
ABI: none. ch.3's meaning becomes what its text already says.

Read-back, bounded, not a mask: after Engage, the post step reads the engine's `IsSneaking` each update until it is true, then logs once
`[ch.3] 0x<actor> sneaking by the engine after <n> updates (combat=<0|1> byte34=<0|1> force=<0|1>)`.
If it is still false after 120 updates it logs once
`[ch.3] 0x<actor> NOT sneaking after 120 updates: the engine refuses ActionSneak (mounted=<0|1> atkState=<n> combat=<0|1>)`
and reports the facet as not taken to the client, which is what `Concealment.cpp:76-78` (kStanceTakeMs) already expects. During the claim, each drop to false is counted and printed at release: `stood up <n> times during the claim`.

### 3.6 Acceptance for S3
- Offline: the two rows pass on all four binaries with the generator's check. A planted wrong byte fails.
- Dev self-test in MFO, reusing `run.hide` (TestsRuns.cpp) plus a new `strict.sneak_takes`: any follower, anywhere. Leg 1 out of combat: claim, expect the engine's `IsSneaking` true within 2 s, release, expect false within 2 s. Leg 2 with a lent target in combat: same, and it must hold for 10 s with at most 1 stand-up counted. Leg 3: save in the middle (the selftest's own save hook), expect both inputs clear at kSaveGame and set again after. Each leg has a fixed time and ends by releasing whatever happened. No retry loop.
- Field: the 6 of 6 `graph=1 engine=false` lines become `sneaking by the engine after <n> updates`.
- Wrong if: the NOT line appears in combat with byte34=1 (then the idle is refused in combat and the plan needs the action called with other inputs, a new plan), or the stand-up count is high (then S3b), or a follower is found sneaking after release (then an engine writer of `forceSneak` we did not read is involved).

## 4. Slices

| Slice | What | Size | Ships alone | Review |
|---|---|---|---|---|
| S1 | D3: `EquipCountFor`, three callers, `count=` in the line, probe P-D3 behind its switch | about 60 lines, 4 files | yes | tier A (equip path), one pass expected |
| S2 | D1: `SelectionDenied`, the EquipGate wrapper, tripwire, wording, census tool, INI, MFO `strict.deny_staff` | about 200 lines C++ plus about 150 Python, MFO test about 120 | yes | tier A, full |
| S3 | D2: pre-step in the 0xAD thunk, Stance source write, save sweep, two rows x four tables, read-back, INI, MAP amendment, MFO `strict.sneak_takes` | about 300 lines plus spec rows, MFO about 150 | yes, own field cycle | tier A, full |
| S3b | only if S3's counters ask for it: seat the seven setter call sites | new plan | | |
| F1 | scroll selection seat asking the hand rule | new plan | | |
| F2 | denied ammo at the source (the ranged item's +0x30) | new plan | | |
| F3 | fists as the floor when everything is denied | after the owner's answer | | |

EquipGate.cpp is 1828 lines and HandBlock.cpp 1111. S2 adds about 30 lines to EquipGate. It is past the 1500 "plan a split" mark, and the split is its own brief, not part of S2.

## 5. Traps for the coder

1. `EquipGate.cpp:547`: the thunk captures `_ReturnAddress()` first. After the wrap, the body would capture the wrapper's address. Capture in the registered wrapper and pass it down. Keep the wrapper `noinline`-safe: it is the function whose address goes in the vtable.
2. `EquipGate.cpp:750`, `:1139`, `:1155`, `:1209`: four YES exits and one early `return true`. The deny must be ahead of all of them. Do it in the wrapper, not by editing each exit.
3. `HandBlock.cpp:252` `DeclaredSetAnswer` writes `t_last.refused` and calls `NoteHandAnswer`. Read what those feed (`AfterHandBlock` :752) before calling it from another seat. If the after-step assumes one of the 5 classes, give the new entry its own tag and do not feed the after-step.
4. `HandBlock.cpp:911` `SpellLike` treats spell, scroll and staff alike. Do not use it to decide who asks ch.17. Only a form `BoundOf` returns and ch.17 governs asks.
5. `EquipSink.cpp:1328` `DeclaredSetVerdict` is the one verdict. Do not write a second deny reader in EquipGate.
6. `EquipAuthority.cpp:621`: the count is read at issue time. The hold window (`mem.issued`) must not treat "same form, larger count" as a new item.
7. `EquipAuthority.cpp:265` / `:286`: the ammo unequip already uses the worn stack. Do not "fix" it.
8. `Hook.cpp:86-96`: the comment and `MAP.md:427-476` say the original runs first. Add the pre-step as a separate named function called only for actors with a ch.3 claim (`ControlledCount() == 0` early out first, so an unclaimed game pays one load).
9. `Stance.cpp`: its maps are game-thread only. The pre-step runs on the same thread as the post-step. Do not add a lock, and do not read the maps from the combat thread.
10. Never cache the controller pointer. Never take the offsets from CommonLib. Never write the byte on a runtime whose row failed.
11. kSaveGame fires before the actor records and the co-save callback after. The sweep goes at kSaveGame. A sweep in the co-save callback is too late.
12. `VerifiedAddresses.h` is generated. Edit `tools/verified_addresses/spec.json`, all four tables.
13. `APMF_API.h` is not touched by any slice. If a slice seems to need it, stop and report.
14. The tripwire and the probes change no behaviour. A reviewer should be able to delete them and get the same game.

## 6. Would a capable person do this?
- D3: yes. An archer wears his quiver.
- D1: a fighter told "not the staff" picks something else at once. He does not reach for the staff every two seconds and get his hand slapped. With nothing allowed he uses his fists or leaves (F3).
- D2: a person who is told to stay low stays low through a fight, strikes from the crouch, and stands when told or when hiding has no point. The engine's own action road gives the real hidden state. Whether to stop creeping once seen is the follower's judgement, so it stays with MFO.
All three are actor-generic. Nothing reads "is a follower".

## 7. Questions only the owner can answer
1. Fists when everything else is denied or off the declared set: allow as the floor (recommended), or keep "an owned hand with nothing declared stays empty"?
2. D2 at release while the engine's own Hide runs: accept that he stands (S3 as planned), or wait for S3b before shipping S3?
3. The save sweep makes a sneaking follower stand for the frame of a save. Accept, or is a visible bob on autosave worth a different design (keep `forceSneak` in the save and clear it on load)?
