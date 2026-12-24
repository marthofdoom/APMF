# APMF.ini and APMF_Sources.ini reference

Every setting Harbinger reads, with its default. This file is generated from the comments in `Data/SKSE/Plugins/APMF.ini`, which is the source of truth: that file ships in the zip and every key in it is also documented there. Deleting the file or any line is safe. Harbinger falls back to the same compiled default and logs normally. `1` is on and `0` is off unless a key says otherwise.

Harbinger needs no configuration to work. The defaults are the tested configuration.

For what each facet does, its arguments and its rules, see [FACETS.md](FACETS.md). Each section below links to the facet it switches.

## APMF.ini

Path: `Data/SKSE/Plugins/APMF.ini`. Read once at startup.

### [CastSeats]

Facet reference: [ch.8b Cast](FACETS.md#ch8b-cast-kintent_cast).

the seats that let a client's chosen spell actually be cast by the NPC's own AI. These are the feature, not diagnostics. Leave them on.

- **`EnableSeat0Classify`** (default `1`). Lets a heal aimed at someone else be understood by the game's own spell classifier. Without it a client's heal-other cannot be selected by the AI.
- **`EnableAimSeat`** (default `1`). Lets the claimed spell be aimed at the claimed target.
- **`EnableHostileRowSeats`** (default `1`). ABI v46. Seats the Stagger, Disarm, TargetEffect (Turn Undead, Banish, Command) and Paralyze casters, so a claim on such a spell decides whether, at whom and how long, as on the other ten caster types. 0 = those four casters answer by the game's own rules only, and the coverage bits for them read 0.
- **`EnableFireOnce`** (default `1`). ABI v47. A claim with `kCastFlag_FireOnce` casts at most once, on any caster type ([fire once](FACETS.md#fire-once-kcastflag_fireonce)). 0 = not armed: such a request is refused and logged. Log tag `[ch.8b fire once]`.
- **`EnableRowEquipAdmission`** (default `1`). ABI v46. A claimed Stagger / Disarm / TargetEffect / Paralyze spell (or staff) is let into its own hand when the game's own equip condition for that kind says no (cooldown, distance, "will not work on this target", "target holds no weapon"). Kept: the actor is fleeing, the effect is already on the target, he cannot afford the spell. Since 2026-11-25 also Ward and Bound Item (kept there too: the effect already on the caster, and the ward's Magicka floor, GMST `fCombatMagicWardMagickaEquipLimit`). Each kind only while its caster seats are installed. 0 = the game's condition decides and such a claim often never equips. Log tag `[t2a row equip]`.
- **`EnableSkillGateSeat`** (default `1`). ABI v46. The game gives an NPC no combat item for a spell with an effect whose minimum skill is above his. With this on, a live claim's spell passes that test. Without a claim the game's rule stands, and an item that exists only through a claim is refused at equip. 0 = such a claimed spell can never be chosen. Log tags `[ch.8b skill gate]`, `[t2a skill gate]`.
- **`EnableItemlessRebuild`** (default `1`). No ABI change (card 1dfcuabcr7c). The game builds combat items (and asks the minimum skill test above) only when it rebuilds the follower's combat inventory. Harbinger used to ask for that rebuild only from a spell or staff item, so a follower whose only spell is the claimed one never got one under the claim. With this on, the weapon equip check asks the game for its own rebuild while a claimed spell has no item, at most once every 2 seconds per follower and spell. 0 = the follower depends on the game rebuilding on its own (a combat style change, a newly added spell). Log tag `[ch.8b rebuild]`.
- **`EnableReanimateSeat`** (default `1`). ABI v42. Lets a mod name the corpse a Reanimate spell raises ([corpse target](FACETS.md#corpse-target-kcastflag_corpsetarget)). 0 = not installed: a claim that names a corpse is refused and logged, and a Reanimate claim without one raises the corpse the game picks, as before.

### [EquipGate]

Facet reference: [ch.8 Select spell](FACETS.md#ch8-select-spell-kintent_selectspell), [ch.8b Cast](FACETS.md#ch8b-cast-kintent_cast), [ch.15 Equipment](FACETS.md#ch15-equipment-kintent_equipment).

who is allowed to put something in a claimed hand.

- **`EnableEquipDenyComplete`** (default `1`). While a client holds a hand, the AI may not re-equip a different spell or staff into it. This is what stops a cast being swapped out mid-cast.
- **`EnableEquipGateLog`** (default `0`). Verbose per-decision equip logging. Diagnosis only, noisy.
- **`EnableDualWieldPreference`** (default `0`). Prefer a second one-handed weapon over a shield for a perked follower. Off: it needs per-hand score data that does not exist yet.

### [AiCastSeats]

Facet reference: [ch.8b Cast](FACETS.md#ch8b-cast-kintent_cast).

score observation, and the one score lever.

- **`EnableScoreSteer`** (default `1`). Lifts the AI's own combat score for an item a client prefers, so the AI picks it by its own rules: a spell a client's cast claim drives, or a weapon, shield, torch or staff a client declared with the equip preference (ABI v22). The lift is one step above the best other item in the same group, never from a score of 0, and only while the client outranks the source beneath the score in `APMF_Sources.ini`. `0` turns every lift off and refuses equip preference claims. Compiled default is 1 since ABI v22 (it was 0 in code and 1 in the shipped file).
- **`EnableWeaponScoreProbe`** (default `1`). Observe-only probes. All three only add log lines, none change behaviour. `EnableWeaponScoreProbe` also installs the weapon score seat the equip preference lifts weapons, shields and torches through: `0` leaves only spells and staves.
- **`EnableItemScoreProbe`** (default `0`). 
- **`EnableCasterSeatProbe`** (default `0`). 

### [EquipAuthority]

Facet reference: [ch.17 Equip authority](FACETS.md#ch17-equip-authority-kintent_equipauthority), [probe criteria](FACETS.md#appendix-e-equip-authority-probe-criteria).

the engine-equip facet, taken whole (ABI v7/v8, ch.17). A client declares what a follower wears. APMF equips that set and refuses every other engine equip of armor, weapons, ammo or a torch on that actor (outfit re-apply, AI weapon or armor choice, combat re-arm) until the client re-declares or releases. Potions, food, scrolls, ingredients and books are never governed. The player dressing the follower through the trade or gift menu is allowed unless the client asks for the strict form, except an item in a category the client DENIES: the player may trade it, the follower never equips it (no route is exempt for a denied category, Papyrus and console included; the Harbinger priorities still apply, except that a QUEUED equip is re-checked as `QueuedApply` and ranked as Engine, so it is refused even from a source raised above the client). A client's claim binds the client too: its own equip of an item its declaration refuses is refused. The player and any actor without a claim are never touched. Docs/INVARIANTS.md #17a.

- **`bEquipAuthority`** (default `1`). Installs the seat. 0 = the seat is not installed and kIntent_EquipAuthority claims are REFUSED (the client keeps its own equips; logged once).
- **`bEquipObserveOnly`** (default `0` since 2026-10-13). 0 = ENFORCE every category the client declared: weapons, shields, torches, ammo and armor alike, in and out of combat. The combat AI does not pick an item the declaration refuses, the engine cannot equip one, and a worn item in a category the client DENIES is taken off (it stays in the inventory). 1 = observe only, an explicit opt-in logged once at load: every refusal is logged as would-deny / would-unequip and nothing is refused or taken off.
- **`bEquipEnforceArmor`** RETIRED (2026-10-13). The 2026-10-06 armor-only enforce switch. Ignored if still present (logged once at load); every category is enforced unless `bEquipObserveOnly=1`.
- **`bEquipDenyScript`** RETIRED (ClickUp 86e3q082a step 2). A Papyrus equip now ranks as the plugin that owns the calling script, and a console equip as `DirectCalls`, on every refusal like any other source. Ignored if still present (logged once at load).
- **`bTorchDeny`** (default `1`, 2026-10-20). The torch seat. While a follower's ch.17 claim owns the Light category, the engine's own torch logic is switched off for that follower: it no longer puts the torch away when the follower sits, sleeps or uses furniture, and no longer takes it out or puts it away by the light. The client mod decides the torch. When no claim owns Light the engine's torch logic is untouched. 0 = no seat: the engine stows and evaluates torches for every actor (its torch equips are still refused by the equip seat). [ch.17 torch ownership](FACETS.md#torch-ownership-2026-10-20).

### [HandBlock]

Facet reference: [ch.8b hand floor](FACETS.md#a-hand-floor-kcastflag_denyhandonly), [ch.17 Equip authority](FACETS.md#ch17-equip-authority-kintent_equipauthority).

a hand taken for a cast is closed to every other action. While a cast claim holds a hand (a heal, an attack spell, or a client's "keep this hand empty" floor), the follower cannot put a weapon, a shield or a torch into that hand. The combat AI never picks one for it, and any other equip into it is refused. The other hand is untouched. When the claim ends, the follower arms itself again as usual. This is enforced whatever bEquipObserveOnly says.

- **`bHandClaimBlocksEquip`** (default `1`). 0 = off: a weapon may be equipped into a hand a cast claim holds, or over the weapon such a cast conjured (the product hold, 2026-12-23), and an outfit change of the engine takes that weapon out of the hand at once instead of waiting until it is gone (`[outfit seat]` in the log).
- **`bEquipmentWeaponAdmission`** (default `1`; 2026-10-20, [ch.15](FACETS.md#ch15-equipment-kintent_equipment)). While a mod's ch.15 claim names a weapon, the combat AI does not pick another weapon, shield or torch for the hand(s) that weapon holds (two-handed / bow / crossbow: both hands; a one-hander: the hand it is worn in, else the right; a shield or torch: the left). The claimed weapon and the other hand are untouched. Logged `[ch.15 0x0F]`. 0 = off.
- **`bEquipmentWeaponObserveOnly`** (default `0`). 1 = the weapon rule only logs what it WOULD refuse (`WOULD REFUSE`) and the engine's choice stands. For measuring over-suppression in a field run.
- **`bStaffAsksEquipDeny`** (default `1`; 2026-12-22, [ch.17](FACETS.md#ch17-equip-authority-kintent_equipauthority)). The combat AI does not pick a staff a mod's equip declaration refuses (its item deny list, a denied category, or not in the set for a hand the mod owns), as it already does not pick such a weapon, shield or torch. Logged `[equipauth 0x0F] ... CheckShouldEquip Staff ... -> NO`. 0 = the staff is still picked and only refused when he tries to equip it, so he tries again every two seconds. For field comparison only.

### [PackageGate]

Facet reference: [ch.9 Offer package](FACETS.md#ch9-offer-package-kintent_offerpackage).

package redirection (what makes a follower walk to a body).

- **`EnableRedirectLog`** (default `1`). Logs each redirect answer, including a heartbeat when none fire, so "never fired" is visibly different from "nothing was logged".
The redirect itself is ranked by the `[Package]` priorities in `APMF_Sources.ini` (see the facet sections below). There is no switch for the ranking. Each change of outcome per actor is logged as a `[ch.9-rank]` line, whatever `EnableRedirectLog` says.

- **`iSpectatorSeat`** (default `2`). The engine's Spectator package (a follower out of combat stops to watch a fight) is held off while a mod's package claim on that follower outranks the engine. Since 2026-11-01 it is also held off for anyone who would watch a combat substrate holder (the town panic), while the substrate's mod outranks the engine on Package. 2 = on, 1 = log only (the package is still given), 0 = off.

### [ActorValueObserve]

Facet reference: [actor-value watch](FACETS.md#actor-value-watch-detection-and-actorvalue-facets).

who changes the actor values a mod asked Harbinger to set. While a mod holds a follower's sneak noise, detection range, speed or disposition values through Harbinger, a change to one of them by the game, a script or another mod is named in the log and on the Harbinger page. Watch only: nothing is ever refused or changed.

- **`iActorValueSeat`** (default `1`). 1 = watch, 0 = off.

### [Travel]

Facet reference: [ch.19 Travel](FACETS.md#ch19-travel-kintent_travel).

ch.19, ABI v10. "Walk this follower over there." A mod names an actor and a destination -- any object in the world, or a whole cell -- and Harbinger walks the actor there under its own travel package (Data/APMF.esl, which ships beside this file), stopping about 75 units short of an object or once the actor is inside a cell, and lets go the moment that actor is in combat. That is the whole feature. Harbinger does not pick a fight, does not claim the target and does not pretend anyone has seen anything. A mod that wants those asks for them separately.

- **`bTravel`** (default `1`). Installs the channel. 0 = kIntent_Travel claims are REFUSED (the mod keeps doing whatever it does on its own; logged once with the reason).
- **`bGateProbe2`** (default `0`). Passive gate probe 2 (observe-only, changes nothing). When a travel leg ends BLOCKED it logs [travel-gate2] lines: the navmesh under the stall and under the destination, and the doors / activators / obstacles next to the straight line between them, with their animation state and collision. 1 = on (only for a gate field test), 0 = off.

### [PositionCast]

Facet reference: [position cast](FACETS.md#position-cast-kcastflag_atposition).

ABI v11. "Apply this spell right there." A mod names an actor, a Target Location spell and a point on the ground. Harbinger drops an invisible marker at the point, casts the spell from it in the actor's name, and deletes the marker a frame later. Summons are refused (the game only lets the caster itself summon), and so are runes and other spells that launch a projectile (the game only places those from the player's crosshair).

- **`bPositionCast`** (default `0`). OFF by default: the follower does not animate when a spell is cast this way, and every action needs a proper animation, so this is a building block, not a finished feature. 0 = every position-cast request is REFUSED (logged with the reason). 1 = on. Walking a follower to a point (Travel) works either way.

### [TargetPin]

Facet reference: [ch.20 Target pin](FACETS.md#ch20-target-pin-kintent_targetpin).

ABI v13. "Fight THIS one." A mod names an actor and a target. While the actor is already fighting, Harbinger answers the game's own "who do I fight" question with that target, as long as the target is one the actor's side is already fighting. It never starts a fight. When the game ends the fight, or the target dies or unloads, the game picks its own targets again.

- **`bTargetPin`** (default `1`). Installs the seats. 0 = kIntent_TargetPin claims are REFUSED (the mod keeps doing its own targeting; logged once with the reason). 0 also leaves out the combat-update layer the combat substrate's bark deny rides, so with `[CombatSubstrate] bSubstrateBarkDeny=1` the substrate is refused too (APMF-B160).

### [CombatEntry]

Facet reference: [ch.21 Combat entry](FACETS.md#ch21-combat-entry-kintent_combatentry).

ABI v14. "Start a fight with THIS one." A mod names an actor and a target. Harbinger asks the game, once, to put the actor into combat against that target, the same way the game starts any fight. The game may say no. Harbinger never keeps the fight going and never stops it: what happens next is the game's AI (pair it with [TargetPin] to make the actor fight that target and not another). Whatever the world does about the fight (crime, guards, allies joining) is the mod's doing.

- **`bCombatEntry`** (default `1`). 0 = kIntent_CombatEntry claims are REFUSED (the mod starts fights its own way; logged once with the reason).

### [EngagementHold]

Facet reference: [ch.20 Target pin](FACETS.md#ch20-target-pin-kintent_targetpin) and [ch.21 Combat entry](FACETS.md#ch21-combat-entry-kintent_combatentry). Rule: `Docs/INVARIANTS.md` #0 (i).

"Once a fight is called, it is a move-to: it cannot be lost" (marth, 2026-10-12). When a mod starts a fight ([CombatEntry]) or pins a target ([TargetPin]), the game no longer drops that target because its own eyes lost track of it. Harbinger keeps the game's knowledge of where the target is, so the follower chases it the game's own way. The hold ends when the target dies, is disabled or unloads, when the mod lets go, when a higher-priority claim takes over, or when the follower makes no progress toward the target for 20 seconds (logged as an anomaly, then released). A [PursuitLeash] never holds back the approach to a held target.

- **`bEngagementHold`** (default `1`). 0 = the old behaviour: a pin ends when the game loses the target, the leash bounds the approach to it too, and the keys below do nothing.
- **`bTargetKnowledge`** (default `1`). 1 = installs the two knowledge seats (after the game's own detection update, a held target the game marked lost is un-lost the game's own way and its last-seen place is its real one). 0 = no seat: the hold still never ends on "lost", but the game may search for the target instead of chasing it. Exactly 1.6.1170 and 1.5.97 (refused on 1.7.104, logged).
- **`bBleedoutDrive`** (default `1`). 1 = a held target that is bleeding out (or essential-down) is walked to: the follower's combat area is centred on it (radius 160) until it is up again. A mod's own [CombatApproach] claim on the follower wins. 0 = the game decides.
- **`bKnowledgeTrace`** (default `0`). DIAGNOSTIC, passive. 1 = one `[hold] trace` line per follower per second showing what the game did to a held target's knowledge and what Harbinger wrote.

### [Idle]

Facet reference: [ch.12 Idle](FACETS.md#ch12-idle-kintent_idle).

ABI v17. "Play THIS animation at THAT." A mod names an actor, an idle (an IDLE record) and optionally a reference to play it at. Harbinger asks the game, once, to play it. The old form-free idle (no idle named) is not affected by this switch.

- **`bIdleV2`** (default `1`). 0 = kIntent_Idle claims that name an idle are REFUSED (logged with the reason); claims without one still play the default-pose reset.
- **`bIdleConfirm`** (default `1`). 1 = an idle counts as played only when the actor's behaviour graph raises one of that idle's own entry events (read from the graph at the call); none within 3 s of world time ends the claim ("ANIMATION NOT CONFIRMED"). 0 = no graph read: every play is logged UNCONFIRMABLE and never ended for not playing (the kill switch for the graph read).

### [CombatReentryDeny]

Facet reference: [ch.22 Combat re-entry deny](FACETS.md#ch22-combat-re-entry-deny-kintent_combatreentrydeny).

ABI v15. "Stay out of the fight for a while." A mod names an actor and a number of seconds. While that time runs, the game cannot put the actor into combat: when it tries (it sees an enemy, it gets hit, an ally is fighting), the game's own combat start says no. Harbinger never stops a fight that is going on; the mod does that itself, once. The mod's own [CombatEntry] request still works.

- **`bCombatReentryDeny`** (default `1`). 0 = kIntent_CombatReentryDeny claims are REFUSED (the mod keeps the actor out of combat its own way; logged once with the reason).

### [AttackSelect]

Facet reference: [ch.18 Attack selection](FACETS.md#ch18-attack-selection-kintent_attackselection).

ABI v34. "Fight with more power attacks", "rarely bash". A mod names attack classes (normal, power, bash, bash power, left hand) for an actor. When the game's own combat AI weighs which attack to start, a denied class gets no chance and the AI picks among the rest with its own odds and animations. Nothing is ever added, a class the mod did not name is never touched, and the actor always keeps at least one attack it can actually make (otherwise the game's own odds stand for that swing). A normal attack is never stopped when no power attack can start (out of stamina, on cooldown, out of reach).

- **`bAttackSelect`** (default `1`). 0 = the seat is not installed and kIntent_AttackSelection claims are REFUSED (the mod keeps its own behaviour; logged once with the reason).
- **`bObserveOnly`** (default `0`). 1 = count and log what would be denied, deny nothing.

### [ProjectileAim]

Facet reference: [ch.29 Projectile aim](FACETS.md#ch29-projectile-aim-kintent_projectileaim).

ABI v36. "This archer misses at most three of his last ten shots." A mod names an actor and a miss budget. The game already aims an NPC's arrows with lead and arc; what makes him miss is two deliberate scatters (the aim controller's random offset and the Archery skill cone). When the actor's last 10 shots hold as many misses as the budget allows, Harbinger re-aims his next launch at the game's own unscattered solution, so it lands. The draw and release animation, the arrow, its speed, arc and damage are the game's own. A shot the budget allows to miss is left exactly as the game launched it.

- **`bProjectileAim`** (default `1`). 0 = the seat is not installed and kIntent_ProjectileAim claims are REFUSED (the mod keeps its own behaviour; logged once with the reason).
- **`bObserveOnly`** (default `0`). 1 = count and log what would be corrected, correct nothing.
- **`iShotWindowMs`** (default `4000`, clamped 500..30000). A shot with no hit on its target within this many milliseconds is a miss.
- **`bProbe`** (default `0`). 1 = one `[ch.29]` line per launch, per hit and per miss (angles before and after, aim points, speed, gravity, the ballistic angle, where a missed arrow came to rest). Passive, log only.
### [Aversion]

Facet reference: [ch.32 Aversion](FACETS.md#ch32-aversion-kintent_aversion).

ABI v41. A mod names an actor and a weight between 0 and 1. When an enemy's target choice lands on that actor, the enemy picks its next best target instead, in that share of time. The game does the picking both times. An actor who is the only target in reach is attacked as always. A taunt or a scripted target still wins.

- **`bAversion`** (default `1`). 0 = not installed and every kIntent_Aversion claim is REFUSED (the mod keeps its own behaviour; logged once with the reason).

### [CombatStyle]

Facet reference: [ch.33 Combat style](FACETS.md#ch33-combat-style-kintent_combatstyle).

ABI v45. "Fight in this combat style." A mod names an actor and a combat style. While the mod's claim stands, the game reads that style for the actor instead of the one from his package or his base record: how aggressive he is, how often he power attacks, blocks and bashes, how he circles and backs off. A mod can also ask for the weapon choice only. Harbinger changes no record and no save data. When the claim ends the game reads its own style again. 1.6.1170, 1.5.97 and 1.7.104.

- **`bCombatStyle`** (default `1`). 0 = not installed and every kIntent_CombatStyle claim is REFUSED (the mod keeps its own behaviour; logged once with the reason).

### [CombatMove]

Facet reference: [ch.31 Combat move](FACETS.md#ch31-combat-move-kintent_combatmove).

ABI v38. "Bash now." A mod names an actor and a move (a bash or a power bash). Harbinger has the game start that move once, the way the game's own combat AI starts it, so the animation, the stamina cost, the hit and the stagger are the game's. Nothing is held or denied. A move the game refuses is reported to the mod as refused, never retried. 1.6.1170 and 1.5.97; on 1.7.104 every request is refused by name.

- **`bCombatMove`** (default `1`). 0 = not installed and every kIntent_CombatMove request is REFUSED (the mod keeps its own behaviour; logged once with the reason).
- **`bBlock`** (default `1`). ABI v43. "Hold your guard up." A mod names an actor and a window in seconds. Harbinger raises his guard the way the game's own combat AI does and keeps it up for that window. His own attacks and casts, and the AI's own shorter block, do not run until the window ends. 0 = every block request is REFUSED. Bashes are unaffected.

### [PotionAllowance]

Facet reference: [ch.30 Potion allowance](FACETS.md#ch30-potion-allowance-kintent_potionallowance).

ABI v37. "This follower never drinks Skooma." A mod names an actor and which potions it may not drink: any potion with a harmful effect (a drug), every potion, food, or potions carrying a keyword. No cast claim is needed. The game's combat AI then never picks such a potion (it picks another one), and any drink of one is refused: nothing is drunk and nothing leaves the inventory. Papyrus and console drinks are ranked as DirectCalls (they pass by default), and the player's own menu use always passes. 1.6.1170 and 1.5.97; on 1.7.104 the seats refuse by name.

- **`bPotionAllowance`** (default `1`). 0 = the seats are not installed and kIntent_PotionAllowance claims are REFUSED (the mod keeps its own behaviour; logged once with the reason).
- **`bObserveOnly`** (default `0`). 1 = count and log what would be refused, refuse nothing.
- **`bProbe`** (default `0`). 1 = one `[ch.30][probe]` line per NPC drink the predicate does not refuse (who, which potion, the road it came by and its source), at most once per 5 s per actor. Passive, log only.

### [CombatAction]

Facet reference: [ch.7 Combat action](FACETS.md#ch7-combat-action-kintent_combataction).

ABI v40. A mod can deny a follower's offense. Offense means hostile actions: attacks and hostile spells. A heal, a buff or a ward is not offense and still runs under that deny. Harbinger reads the spell the game is about to cast and looks at its record. A spell passes only when every one of its effects is a known harmless kind. A spell with a script effect, or with an effect Harbinger does not know to be harmless, counts as hostile and is named in the log. (This section also holds the `Engine=` priority key described under "Facet sections".)

- **`bHostileOnlyOffense`** (default `1`). 0 = the old behaviour: an offense deny stops every cast, heals included (logged at startup). Leave it at 1 unless a log line asks you to change it.

### [PursuitLeash]

Facet reference: [ch.23 Pursuit leash](FACETS.md#ch23-pursuit-leash-kintent_pursuitleash).

ABI v16. "Do not chase a fight away from me." A mod names an actor, an anchor actor (often the player) and a radius. While the actor is farther than the radius from the anchor, the game's own combat moves toward its target or its search area (close in, chase, flank, reposition, search) are refused when that goal is farther from the anchor still. The actor keeps fighting what comes to it: attacks, spells, blocks and every other move are untouched.

- **`bPursuitLeash`** (default `1`). 0 = kIntent_PursuitLeash claims are REFUSED (the mod leashes the actor its own way; logged at startup with the reason).
- **`bLeashReturn`** (default `1`). 1 = a leashed actor whose search the leash refuses is walked back toward its anchor: while it searches, its combat area is centred on the anchor with the leash radius, so the game's own "return to combat area" brings it back and its search stays inside the leash. Not for a held engagement (its approach is exempt). 0 = it stands where the leash stopped it.

### [CombatApproach]

Facet reference: [ch.24 Combat approach](FACETS.md#ch24-combat-approach-kintent_combatapproach).

ABI v19. "Get within this distance of that actor, and keep fighting." A mod names an actor, a target X and a radius R. While the actor is in combat, its own combat area (the bound the game keeps every fighter inside) is centred on X with radius R: the game walks it back toward X when it is outside and keeps its tactical moves inside. Attacks, both hands' spells, blocks, the combat target and equipment decide as they would without it: every place the game reads the area for them sees its own area. A package that holds the actor in place still wins. Ends on arrival (unless the mod asks to hold), when X is lost, when combat ends, or when the mod releases it.

- **`bCombatApproach`** (default `1`). 0 = kIntent_CombatApproach claims are REFUSED (logged at startup with the reason).
- **`bApproachGaitProbe`** (default `1` while testing, 2026-11-11). Passive probe, no deny, no write: while a ch.24 bound is carried and the actor moves, one `[ch.24] 0x<actor> GAIT PROBE (H3, passive)` line per second with its speed, the angle between its heading and its velocity (under 45 degrees a forward run, over 135 a backpedal, else a strafe) and the game's own movement bits (forward / back / left / right, walking / running / sprinting / sneaking), and one `SUMMARY` line when the claim ends. It answers whether the engine's Return To Combat Area movement runs facing forward. Position and heading reads on the game thread only.

### [Stance]

Facet reference: [ch.3 Stance](FACETS.md#ch3-stance-kintent_stance).

- **`bSneakSourceWrite`** (default `1`). 1 = a sneak claim sets the two inputs the game's own sneak decision reads (his forced sneak bit, and in combat one byte of his combat controller), so the game itself sneaks him and he is hidden by its rules. 0 = the old animation event: he crouches and the game does not count him as sneaking. Read once at start. One line at startup says which.

### [MoveOrder]

ABI v48, the strict movement order of ch.24 (`kApproach_Strict`).

- **`bStrictOrders`** (default `1`). 0 = nothing is installed and a claim with `kApproach_Strict` is REFUSED (the reason is logged and `CanServe` names it). Plain ch.24 claims are not affected.

### [CombatSubstrate]

Facet reference: [Combat substrate](FACETS.md#combat-substrate-kintent_combatsubstrate).

ABI v23. "Cast out of combat, animated." A follower's spell only plays its casting animation when the game's combat AI casts it, and that AI only exists in combat. For an out-of-combat cast Harbinger puts the follower into combat against its own invisible stand-in actor (a ghost copy of Nazeem kept in a holding cell in `APMF.esl`), lets only the claimed spell be cast, keeps the follower walking under its own package and ends it right after the cast. Any real fight drops it at once. Slice S2a: built, not yet field-proven, off by default.

- **`bCombatSubstrate`** (default `1`, ships on per marth 2026-10-13). 1 = install the substrate. 0 = kIntent_CombatSubstrate claims are REFUSED and the dry run does not run (logged once with the reason).
- **`bSubstrateDryRun`** (default `0`). Test surface for the P3 / P6 field runs. 1 = Harbinger opens a substrate itself on every idle, loaded player teammate every `fSubstrateDryRunPeriodSec` seconds, with no claim and no cast, for `fSubstrateTtlSec` seconds. Needs `bCombatSubstrate=1`.
- **`fSubstrateDryRunPeriodSec`** (default `20`, at least 5). Seconds between dry-run rounds.
- **`fSubstrateTtlSec`** (default `6`, clamped 1 to 15). How long a substrate stays open when the request's `param.fval` is 0. Since 2026-10-25 (`fix/apmf-ooc-substrate`) the TTL runs from the moment the holder's behaviour tree first RUNS under the substrate (`[substrate] 0x<f> TREE STARTED +<ms> ms after the open`), not from the open: the field measured the tree starting 2.7 to 5.1 s after the open. Until it starts the substrate waits a fixed 10 s floor, then closes with its own reason (`the behaviour tree never ran within the start floor`). A window can therefore stay open up to 10 s + the TTL.
- **`bSubstrateMovementHold`** (default `1`; 2026-10-25, `core/ActionGate.cpp` "MOVEMENT HOLD"). 1 = the Movement half of a held holder's combat tree (the node "Movement Parallel") is entered as an empty Parallel and kept RUNNING, held, instead of having its leaves force-failed: a failed Movement half fails the Combat Parallel, which interrupts its Action half every frame, so no spell equip and no cast leaf was ever reached (field 2026-10-20). Lines: `[substrate] 0x<f> MOVEMENT HELD` once per window, and a `WINDOW (...)` line at each close (tree start, TTL used, holds, held updates, releases, how often the Combat Parallel was entered). When the hold no longer stands (real combat, the close) the node ends through its own failure exit and the tree restarts once as the engine built it. A hold that did not arm (a row refused, another mod in the Parallel's act slot) REFUSES the substrate. 0 = the old behaviour (every OPEN logs the hole). 1.6.1170, 1.5.97 and 1.7.104 (raw-RVA row there). Needs `bCombatSubstrate=1`.
- **`bSubstrateMoveTrace`** (default `0`). Probe P6. 1 = one `[substrate] 0x<f> MOVE ...` line every 250 ms per open substrate: the running package, the controller's paused byte (+0x42), the process ignoring-combat bit (+0x139), speed, distance to the player, movement leaves denied and the bit resets the engine made.
- **`bSubstrateBystanderCensus`** (default `1` while the substrate is in test). Passive probe, no deny: while any substrate is open and for 10 s after the last closes, the game-thread poll walks the high-process actors that are not the player, the anchor or a live holder (non-holder teammates included since 2026-10-19) and stand within 2048 units of a holder, or at any distance when their combat controller targets the anchor (such an actor keeps the window open), and logs ON CHANGE ONLY (`[substrate] CENSUS 0x<id> ...`): combat controller gained or lost, its target, whether that target is the anchor, whether it is in a holder's combat group, fleeing, combat-detected, the aggressor bit (`AIProcess+0x136` bit 2), an alarm package, and the ms since the latest OPEN. At most 60 lines per window, then one summary line. Not instrumented: the combat-start topic and the alarm or detection level (no verified accessor). The dry run (`bSubstrateDryRun`) now also skips a teammate that holds a ch.19 / ch.9 / ch.1 / ch.12 claim, sits or is in furniture, or is in dialogue with the player (MenuTopicManager speaker; not NPC-to-NPC), and logs the skipped ids once per round.
- **`bSubstrateJoinGuard`** (default `1`). 1 = at `Actor::StartCombat`'s own self check (the ch.22 slot-0x99 seat, through its widened stub), a StartCombat with NO target into a substrate's combat group (a group with no target but the anchor that a holder is in or that lists the anchor) by an actor that is not a live holder is refused, before StartCombat does anything (`[substrate] 0x<id> NULL-TARGET GROUP JOIN REFUSED ... caller RVA 0x<rva>`). That call joins the group and takes its targets, so without the refusal the actor would fight the anchor (the SEV-1 of 2026-10-19). Exact 1.6.1170 / 1.5.97 only (row `AnchorGuard.StartCombat.TargetGroupRegs`); refused by name on 1.7.104. 0 = not refused; the anchor-leak sweep (always on with the substrate: every frame while a substrate is open and 10 s after, an `[substrate] ANCHOR LEAK` ERROR line, the anchor out of the actor's group when no holder shares it, the ranked StopCombat when nothing else is left) still cleans it up.
- **`bSubstrateHolderJoinGuard`** (default `1`, 2026-11-11, the anchor-leak fix Q92). 1 = at the same seat, a StartCombat on a HELD holder with a combat group that is NOT a substrate group and a target that is none or the anchor is refused (`[substrate] 0x<id> HELD HOLDER GROUP JOIN REFUSED ... caller RVA 0x<rva>`). A holder already has its substrate controller, so that call is the engine's group join, which MERGES the holder's substrate group into the given group: every member and every target, the anchor included (AE `0x6B6D78 -> 0x83D2C0 -> 0x804A80`). Field 2026-11-11: that merge put the anchor into a follower's real fight during a lull and the leak cleanup ended his fight. With the refusal the holder stays held and its substrate group never joins anyone's fight. Real combat still reaches a holder through its three triggers (a target of its own, a hit, the party's fight), and a REAL holder is never refused. Needs `bSubstrateJoinGuard=1` and its row (the same seat, no new address). 0 = not refused: the sweep then finds the anchor in the genuine fighter's group, drops the HOLDER as real combat (`REAL COMBAT (merged-into-a-genuine-fight ...)`, the drop removes the anchor) and calls no StopCombat on the fighter. Either way the sweep never ends a fight it saw running clean before the anchor reached it (`ANCHOR LEAK ... his fight is GENUINE`).
- **`bSubstrateEntryTrace`** (default `1` while testing). Passive probe, no deny: while any substrate is open, one change-only `[substrate] ENTRY StartCombat 0x<actor> target(rsi)=0x<id> group(rbp)=0x<ptr> [<substrate group or not>] caller RVA 0x<rva>` line per actor for every StartCombat the self-check seat sees, 40 lines per 10 s then a count. It names which engine road puts an actor into combat while a substrate stands. Needs `bSubstrateJoinGuard=1` and its row (the trace rides the same seat).
- **`bSubstrateProbes`** (default `1` while the substrate is in test; substrate round R1, `channels/SubstrateProbe.cpp`). Passive probes, no deny, no write, no hook, no address id. Per substrate window: one `[substrate] 0x<f> MOVE-BASELINE` line (speed min/avg/max and the distance to the player, first -> last [min..max], for three spans: from 1 s before a dry-run pick's request (the last second before each dry-run round is sampled every 250 ms for every loaded teammate; a client substrate starts at its entry), while open, and 3 s after the close), and one `[substrate] 0x<f> PROBE after-close` line (the aggressor bit `AIProcess+0x136` bit 2 before the entry, at the close, +1 s and +5 s; the weapon state at the close and the ms to "not drawn" and to "sheathed", or 10 s). At a `re-pick did NOT run` write, one `PROBE re-pick NOT run` line: the running package (id, procedure type, start time, the actor-package and package flag words with their IgnoreCombat bit), `boolBits` (kEvpBuffered, kResetAI, kProcessMe), the process level and `lowProcessFlags`, furniture and sit state, dialogue with the player (MenuTopicManager speaker, only when its rows verified), the dialogue menu, a scene, a combat controller. At each ignoring-bit reset attributed to OTHER, one `PROBE other ignoring-bit reset` line (ms since the open, the package, whether the package changed in that frame), at most 8 per window (the rest counted). At most 32 windows tracked at once. Needs `bCombatSubstrate=1`.
- **`bSubstrateEquip`** (default `1`; 2026-10-19, `channels/SubstrateEquip.cpp`). 1 = while a substrate holder has a DRIVING cast claim, the engine's own combat AI may put the claimed spell in the claimed hand: the behaviour tree's spell-equip leaf (`CombatBehaviorEquipSpell`) and the `Acquire Action Resource` instance of `CombatBehaviorAcquireResource<2>` run (its `Movement` instance and every other equip leaf stay denied); the hands' 0x0F equip gates admit only the claimed spell on the claimed hand. Per window one `[substrate] 0x<f> EQUIP allowed: ...` line per node and an `EQUIP window end` line (reached the hand, or a warning that it did not). With 1, a client substrate also STOWS the hands: every weapon, shield and torch leaves both hands before the entry (`HANDS stowed: L=<form/uid> R=<form/uid>`) and the same copies come back when it ends (`HANDS restored` / `HANDS restore FAILED <why>`); it refuses to open while `[EquipGate] EnableEquipDenyComplete=0`, `[HandBlock] bHandClaimBlocksEquip=0` or the equip sink is down. 0 = both stay denied and nothing is stowed: the substrate never reaches its cast (the Action branch is cut at the resource). Exactly 1.6.1170 / 1.5.97. Needs `bCombatSubstrate=1`.
- **`bSubstrateMusicDeny`** (default `1`). 1 = a combat group whose members are all substrate holders and whose only target is the anchor gets its battle-music decision (`CombatGroup+0x15C`) set from "undecided" to "none" once, inside the game's own locked update of that group, before the game decides it, so a substrate plays no battle music; a real fight puts it back. 0 = off: the substrate still runs and every OPEN logs `known hole: the music deny is OFF`. With 1, a failed self-check row of the deny (`Substrate.CombatGroup.MusicWriteLock`, `DetectionPassInUpdate`, `MusicUndecided`, `Substrate.CombatManager.MusicPlayTest`, the two lock-layout rows) or a missing held-engagement knowledge seat (`[EngagementHold] bEngagementHold=0`) refuses the whole substrate. Facet reference: [Combat substrate](FACETS.md#combat-substrate-kintent_combatsubstrate).
- **`bSubstrateBarkDeny`** (default `1`). 1 = the line a holder would say as its substrate combat starts (NormalToCombat / NormalToAlert) is skipped by the game's own dialogue gate: Harbinger sets the holder group's two timers for those lines to run for the TTL plus 2 seconds, in the holder's own combat update just before its first one; a real target puts them back (a dropped holder owes the put-back until they would have run out). Each close logs a `BARK DENY result` line. 0 = off: the substrate still runs and each close logs `BARK not denied`. With 1, a failed self-check row (`Substrate.Bark.*`, on 1.7.104 `Substrate.Bark.*.1_7_104`) or `[TargetPin] bTargetPin=0` (the combat-update layer it rides) refuses the whole substrate.
- **`bSubstrateAggressorClear`** (default `1`). 1 = right after the entry, the aggressor bit the game's StartCombat set on the holder (`AIProcess+0x136` bit 2: "this actor attacked someone", read by bystanders' help and murder decisions) is cleared once through the game's own setter; never again (a later 1 is a real event's). 0 = off, logged per OPEN. With 1, a failed self-check row (`Substrate.AIProcess.*`) refuses the whole substrate.
- **`bSubstrateOverrideDeny`** (default `1`; F-6, marth 2026-10-20, `channels/SubstratePackage.cpp`). 1 = while a substrate holder is HELD (no real fight), the game's package selector may not swap the holder's package for its enter-combat override package (a vanilla follower's quest-alias package such as `0x00109124` PlayerFollowerCombatOverridePackageExterior, or the NPC's own list): the selector keeps its own pick, the package that ran before the substrate (or a client's ch.9 offer). A REAL holder and every other actor get the game's answer, and a dropped holder's package is re-picked for the real fight. Logs: `[substrate] 0x<f> combat-override package 0x<p> DENIED -- pre-substrate package was 0x<prev>` once per package per window, and a `package hold (...)` line at each close. 0 = off: the substrate still runs and each OPEN logs the hole. With 1, a failed self-check row (`Substrate.PackageSelector.CombatOverrideCall` / `Substrate.Npc.GetEnterCombatOverridePackage`, on 1.7.104 the `*.1_7_104` raw rows) or a selector call another DLL patched first refuses the whole substrate.
- **`bSubstrateBitReassert`** (default `0`; slice S2b). 1 = while a holder is held, each engine reset of the ignoring-combat bit (`AIProcess+0x139`: a package restart, or a step inside the package's procedure tree) is written back to 1 by the next substrate pass and logged (`S2b re-asserted ...`, 30 lines per window), until 15 s after the open. 0 = the bit is written once (S2a) and resets are only counted. Stays 0 until the P6 field run passes and marth switches it on (INVARIANTS #0 (j) 3).

### [Sightline]

Facet reference: [line of sight](FACETS.md#line-of-sight-getlineofsight), [own line of sight on a cast](FACETS.md#own-line-of-sight-kcastflag_ownlineofsight).

Harbinger's own line of sight (ABI v18). Rays from an actor's eyes to another actor's feet, chest and head, in every direction. Mods ask for it with a flag on a cast claim or a target pin, or ask directly. Another NPC's body blocks the rays, except on a healing or other friendly cast: there the player's and the teammates' bodies do not block.

- **`bOwnLineOfSight`** (default `1`). 0 = off: the line-of-sight flags are REFUSED at the request and mods keep their own test; the awareness query answers Unsupported too.

### [Awareness]

Facet reference: [awareness](FACETS.md#awareness-senseactor).

the "does this actor sense that one?" query (ABI v18).

- **`bHearNoise`** (default `1`). 0 = hearing ignores the game's noise records (spells cast, arrows fired or landing, hits). Hearing a fight nearby, sight, being close and being fought still work.

### [Harbinger]

Facet reference: [sources and priorities](FACETS.md#appendix-a-sources-and-priorities-per-facet), [package and scene source capture](FACETS.md#package-and-scene-source-capture).

who drives each AI facet. Mods that ask Harbinger for a facet, and other mods that change the same facet on their own, are SOURCES. Each one has a priority from 0 to 100 per facet (0 = off). A mod's claim wins over another mod's change only when its priority is higher. Defaults: other mods 20 (a plugin's Papyrus scripts included), mods that ask Harbinger 50, console commands and untraced Papyrus calls 75. A change Harbinger cannot trace to a mod is always allowed and shown as an alert. The priorities live in their own file, Data/SKSE/Plugins/APMF_Sources.ini, keyed by mod name ([Target] SmartNPCTargetSelector.dll=20). The Harbinger page in the SKSE Menu Framework edits it live. Without that framework, edit the file by hand.

- **`bSceneProbe`** (default `1`). A passive probe, ON while it is field tested. It writes log lines only. Logs which game code asks for an actor's scene while a mod has given that actor a package (the scene hold-off is not built yet). 0 = off.
- **`bPapyrusAttribution`** (default `1`, ClickUp 86e3q082a). A Papyrus call that reaches Harbinger ranks as the plugin that owns the calling script, its own row on the menu and in `APMF_Sources.ini` (20 by default, like any other mod), instead of the one `DirectCalls` row (75). It installs a small wrapper on every Papyrus native function, which only notes which native is running. Console commands stay `DirectCalls`. 0 = off: no wrapper (unless `[Probe] bPapyrusCaller` is 1), every Papyrus call ranks as `DirectCalls`. How the plugin is found: [FACETS.md Appendix A](FACETS.md#appendix-a-sources-and-priorities-per-facet).
- **`iPapyrusOwnerFile`** (default `0`). Which plugin a Papyrus script is named after. 0 = the winning override of the record that carries the script (the last plugin that changed it, usually a patch). 1 = the plugin that first defined that record. Every attribution log line names both, so you can tell which row to raise. The menu row uses the one chosen here.

### [Probe]

Facet reference: [caster-type and restore census](FACETS.md#caster-type-and-restore-census).

a passive probe that is ON while it is being field tested. It only writes log lines and changes nothing in the game.

- **`bAttackSelect`** (default `0`). For the player's followers (or every combatant, see `iAttackSelectScope`), logs which of the combat AI's attack-selection points run and what they choose: the hand or bash it builds its attack choices for and how many it found, the attack, bash, block, ranged or spell step it enters, whether that step started, and which attack the game picked (normal, power, bash, left hand). It changes nothing. Lines are rate limited. 1 = on (only for a field test), 0 = off (nothing installed).
- **`iAttackSelectScope`** (default `0`). Who `bAttackSelect` logs: 0 = the player's followers, 1 = every combatant.
- **`bCasterTypeCensus`** (default `1`). For an actor a mod has told to cast a spell (a cast claim), logs which kind of combat caster the game's AI builds for that spell (Restore, Offensive, Armor, Summon and the rest), whether it then fires it from the hand, whether the hand charged it, and the case where it builds nothing at all. Also counts, for every actor, how often each kind fires. Lines are rate limited. 0 = off. Goes back to 0 before the next release.
- **`bPapyrusCaller`** (default `0`). When a Papyrus script equips something on an actor whose equipment a mod governs, logs which script asked, the record it is attached to, the plugin files of that record and the one that owns the script, next to the source Harbinger ranks the equip as. It changes nothing. It needs the wrapper that `[Harbinger] bPapyrusAttribution` installs (it installs it on its own when that key is 0). 1 = on (only for a field test), 0 = off.
- **`bRangedSelect`** (default `0`). For an actor whose equipment a mod governs (an equip claim), logs how the game's combat AI picks a bow or crossbow, what its equip steps try to equip, whether the target can be reached, and which combat moves run while the mod owns the hands. Lines are rate limited. 1 = on (only for a field test), 0 = off.
- **`bCombatMove`** (default `0`). Logs every melee hit made by or landing on one of your followers: whether the game counted it as a power attack, a bash or a blocked hit, what attack the attacker was performing (its attack data and attack state), and whether the target was blocking. It changes nothing. 1 = on (only for a field test, up to 600 lines a session), 0 = off.
- **`bMoveProbe`** (default `0`). For an actor a mod has told to get to or hold a spot in a fight (a ch.24 claim), logs which combat steps ran, how far each kind of movement carried him toward or away from the spot (`[moveprobe P1]`, one summary when the claim ends), why the game's path back to the spot failed (`[moveprobe P2]`), and what was holding his aim (`[moveprobe P3]`, on the ch.24 gait line, so it needs `[CombatApproach] bApproachGaitProbe=1`). For a strict order it also logs each attack and how far it moved him (`[moveprobe P4]`), each walk to the spot with the path's length against the straight distance, the next waypoint and, when the path is refused, what his movement controller answered (`[moveprobe P5]`), and the time from each order to his first real step (`[moveprobe P6]`). Lines are capped per claim, with one `[moveprobe P4-P6] ... SUMMARY` at its end, or when a save is loaded. It is for test sessions: there is no cap per session, so leave it off in normal play. It changes nothing. 1 = on (only for a field test), 0 = off (nothing installed). While he stands on a strict order, `[moveprobe P7]` every 5 s: his foe's distance against his reach, the time since an attack, who else fights that foe.
- **`bRangedShot`** (default `0`; 2026-12-23). Why an archer in range does not shoot. When the game's ranged attack step ends without an arrow, logs `[ranged-probe] ... NO SHOT` (at most once a second per actor): his distance to the foe, the range of his bow and arrow, the ranges the combat AI works with, whether his aim reaches the foe, how far he faces away from it, whether the arrow's path to the foe is blocked and for how long, whether the state of the fight allows a shot, and the game settings behind it. For a follower a mod holds in a fight with a bow in hand, the `[hold]` line also says which movement carried him closer or farther. It changes nothing. 1 = on (only for a field test), 0 = off.
- **`bRowVerdict`** (default `0`). For an actor a mod has told to cast a spell (a cast claim), logs the game's own equip answer for that spell on the kinds where Harbinger gives none (`[t2a row verdict]`): ward, summon, bound item, armor, cloak, invisibility, script, offensive, reanimate, light. It changes nothing. 1 = on (only for a field test), 0 = off.
- **`bCarrierProbe`** (default `0`). For an actor a mod has told to cast a spell (a cast claim), logs what the game's combat AI does with that spell: the combat item it builds (row, list, hand, slot), which of the Script row's own equip conditions says no and the Script delay timer (`[carrier P1]`), the start animation tags the game picks (`[carrier P2]`), and how a both-hands spell and the dual-cast road are handled (`[carrier P3]`). It changes nothing. With it on, one watch-only seat goes on the Script caster's stop. 1 = on (only for a field test), 0 = off.
- **`bRestoreCensus`** (default `1`). For an actor a mod has told to cast a healing or restoring spell (a cast claim), logs whether the game's combat AI ever reaches its own restore caster for that spell, how long that took, whether the hand took the spell, and the case where it never happens. Lines are rate limited. 0 = off. Goes back to 0 before the next release.

### [Input]

DIAGNOSTICS -- all off. Only turn one on if you are chasing a specific bug and were asked to. The test surface takes live keyboard input.

- **`EnableTestSurface`** (default `0`). 

### [Probe.NativeBit]

- **`Enable`** (default `0`). 

### [Probe.NonAlias]

- **`EnableObserveLog`** (default `0`). 

### [Probe.mvcbt]

- **`Enable`** (default `0`). 

## APMF_Sources.ini

Path: `Data/SKSE/Plugins/APMF_Sources.ini`. Optional. Harbinger works with no file. The Harbinger page in the SKSE Menu Framework writes it when you move a slider, and you can also edit it by hand. It is read once at startup.

A **source** is anything that changes an AI facet: a mod that asks Harbinger for the facet (a client), another mod's hook DLL, a plugin that owns a package, a scene or a calling Papyrus script, the engine, console commands and untraced Papyrus calls (`DirectCalls`), or "Unattributed" for a change Harbinger cannot trace. Each source has a **priority from 0 to 100 for each facet**. 0 turns the source off for that facet. A source is only denied when another source with a higher priority wants the same facet. Harbinger never denies a change it cannot trace to a named source. It allows it, logs `[sources] UNATTRIBUTED` and shows an alert on the menu.

**Defaults when the file or a key is missing**

| Source kind | Default priority |
|---|---|
| Another mod (unregistered) | 20 |
| A mod that asks Harbinger (client) | 50 |
| Console commands, and a Papyrus call Harbinger cannot trace to a plugin (`DirectCalls`) | 75 |
| A plugin's Papyrus scripts (the plugin file name, `[Harbinger] bPapyrusAttribution`) | 20, the unregistered default |

**Format.** One section per facet, one key per source name, the value is the priority. Names are the mod's DLL or plugin name and are not case sensitive.

```ini
[Defaults]
iUnregisteredTarget=20
iClientTarget=50

[Target]
SmartNPCTargetSelector.dll=20
MFO.dll=60

[EquipArmor]
SomeOutfitMod.dll=0
```

**Facet sections:** `Target`, `Detection`, `Package`, `EquipWeapon`, `EquipArmor`, `CombatAction`, `Cast`, `Combat`, `Core`, `ActorValue`. `ActorValue` (speed and disposition values) and the sneak noise and detection range values on `Detection` are watched only: a change by another source is named and counted, never refused, at any priority. In this release `Target` is restored when a named source is outranked, and `Cast` refusals by a guard claim stand only while the client outranks the engine. Every other `Cast` refusal or substitution (a spell selection or cast claim refusing a spell at the cast check or at the AI's equip check, and the cast claim answering the AI's own cast decisions) stands only while the claiming mod outranks the source of the answer it replaces: the engine, or a mod that hooked the same engine function before Harbinger (a mod that also asks Harbinger for claims counts as the engine there). If SKSE itself (skse64) is ever seen hooked inside one of these cast seats, it ranks as a hook source (20 by default), not as Papyrus and console calls (`DirectCalls`, 75). `Equip` is two facets since 2026-10-18: `EquipWeapon` covers weapons, shields, torches and ammo, `EquipArmor` covers armor only (an item that carries a hand bit, a shield included, ranks on `EquipWeapon`). Your old `[Equip]` section still works: each key and each `[Defaults]` and `[UnknownSources]` value is read from the new section first and from `[Equip]` when the new section does not have it. Harbinger never rewrites your `[Equip]`. The menu slider writes the new sections only. `Equip` writers are traced by a stack scan and denied only when positively identified. `Package`: the 0x49 package answer is ranked. A mod's alias package that is valid for the actor right now and does more than plain following is replaced by a claim's package only while the claim's mod is strictly above that package's plugin in `[Package]`. A tie keeps the follower mod's package, so with `018Auri.esp=50` and the claiming mod at 50, Auri keeps her package while she is running something of her own (an escort, a dialogue, a trip somewhere). Her follow, wait, sandbox and guard packages do not count, even when they walk somewhere first, and then the claim's package runs. Scenes stay observe only. On `Combat`, a combat re-entry deny refuses a `StartCombat` only while the claim outranks the source that called it (the engine or the calling mod's DLL; a vanilla Papyrus `Actor.StartCombat` or a console command runs inside the game and is named `Engine` in this release), and a combat approach bound is written only while the claim outranks the engine's own combat area. On `CombatAction`, a combat action deny or a pursuit leash stops a leaf the engine's combat tree chose only while the claim outranks `Engine`. With the defaults (client 50, engine 20) these behave exactly as before. Raise `Engine=` in `[Combat]`, `[CombatAction]` or `[Cast]` above the client to let the engine win. `Detection` and `Core` are counted and shown on the menu but nothing is denied on them yet.

**`[UnknownSources]`.** One key per facet, `allow` (default) or `override`: `Target=override`. The Harbinger page shows it as a checkbox, "Unknown sources can be overridden", under each facet header, and writes it when you tick it. With `allow`, a change Harbinger cannot trace is allowed, as described above. With `override`, such a change ranks at the priority of the "Unattributed" row (0 unless you move its slider), but never below the module that owns the unproven part of the chain (a raised Engine priority still wins), and it stands if that module is the claiming mod itself. Otherwise a mod that asks Harbinger for the facet outranks it and Harbinger enforces exactly as it does for a named source that is outranked. The alert and the `[sources] UNATTRIBUTED` log line stay either way, and an override is logged. `Target`, `Combat` and `Cast` act on this today (on `Combat`, a `StartCombat` whose caller cannot be named during a re-entry deny; on `Cast`, a cast or equip answer that came through a hook Harbinger cannot name, which is allowed by default where it used to be refused). On the other facets the setting is stored and shown but has no effect yet.

**`[Defaults]` keys:** `iUnregistered<Facet>` and `iClient<Facet>` (for example `iClientCast=50`, `iClientEquipWeapon=50`; the old `iClientEquip` is still read as the fallback) change the default for a whole facet. A name listed in a facet section beats the default.

The generated reference for `APMF.ini` above lists every other key. See also `Docs/HARBINGER-MENU.md`. The priority rules, which facet each intent belongs to and what is enforced on each are in [FACETS.md Appendix A](FACETS.md#appendix-a-sources-and-priorities-per-facet).
