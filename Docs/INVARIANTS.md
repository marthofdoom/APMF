# APMF Invariants

Numbered rules that keep APMF correct, version-robust, and crash-free. MAP.md and
the code cite these as `#N`. Break one and you get a data race, a CTD on a game
update, a mislabeled gate, or an actor left in a mutated state. Read the relevant
ones before touching a subsystem.

## Design principles

**#0 — APMF MODERATES; it MUST NOT MANUFACTURE OR SUSTAIN AN AI DECISION (the
hardest rule, the one a CTD taught us).** An APMF channel may do exactly three
things: (a) ARBITRATE — record which client owns a facet; (b) DENY — suppress the
losing source at its source (AV writes, movement full-block, detection AVs, package
yield, pausing an actor's own in-progress dialogue); and (c) PROMOTE A BOUNDED,
ONE-SHOT, CLIENT-REQUESTED ACTION for a facet that has no meaningful "deny" form and
involves no AI decision to arbitrate around — a single anim-graph event, a sticky
draw/sheathe, a stance toggle, the client's named idle — fired ONCE at Engage/Release, on the game thread,
with no per-tick `Tick` work and no re-assert loop. (ch.12 idle v2, ABI v17, 2026-09-25: ONE
`AIProcess::PlayIdle(actor, idle, target)` at Engage for the TESIdleForm and the reference the
client declared in `param.form` / `param.target`, one more per Repoint / owner change because each
is a new declaration, and at Release ONE `IdleForceDefaultState` ONLY when that idle is still HELD —
the actor's graph has not raised `IdleStop` since the call. A one-shot idle that ended by itself
gets nothing at Release. "Held" is INFERRED from the graph event `IdleStop` and must be OBSERVED in
the first field log (a one-shot idle's Release line lists IdleStop in its tag list). The reset is
NEVER sent while the actor's sit/sleep state is not kNormal (furniture). A form-free owner change
over a held v2 idle gets the same guarded reset and drops the v2 entry. The claim ends on a refused or unplayable idle and on the owner's death;
it is never re-played by Harbinger. Still (c): the idle is the client's, not an AI selection.) A channel MUST NEVER call a
function that SELECTS WHAT an AI will decide to do when the client already has its
own proven mechanism for making that selection — NOT `Actor::StartCombat`, NOT
`MagicCaster::CastSpellImmediate`, NOT a movement drive-feed, NOT a direct
`selectedSpells`/`EquipShout`-style write that picks a target/spell/power for the AI
to later act on. That class of DECISION-SELECTION is BEHAVIOR, and behavior belongs
to the CLIENT (it executes with its own proven mechanisms; APMF only denies
competitors, or arbitrates the claim, so the client's behavior reaches the actor —
design.md §1a). **The bright line:** a lawful promote is a single deterministic call
whose outcome does not stand in for an AI decision (idle-play, weapon-draw,
stance-toggle); a forbidden generate calls a function that picks WHAT the AI decides
(a target, a spell, a shout) or drives it continuously. (The one `CastSpellImmediate` APMF
makes is action (e) below, ADOPTED 2026-09-23 by marth: from an APMF-owned MARKER, never from
the actor, for a spell and a point the client declared, and under condition (8) it is not an
endpoint. The one `StartCombat` APMF makes is action (g) below, ADOPTED 2026-09-25 by marth: once per
client declaration, against the target the client named, through the engine's own entry function. Action (h) below
denies that same entry function's answer for a declared actor and window; it calls nothing.) **Cautionary case:** ch.6
combat-target once called `StartCombat` (to command a target) — wrong LAYER, and
with a bad reloc signature it was a hard AV (EXCEPTION_ACCESS_VIOLATION inside
StartCombat). The deny-only rule made that whole crash class structurally
impossible: APMF made no such call at all. (Since (g), 2026-09-25, it makes exactly one kind: the
three-argument form verified on both images, from ch.21 only, never from ch.6.) ch.6 is arbitration-only and the client
commands the target. **ch.8 is ARBITRATION + DENY, not arbitration-only** (corrected 2026-09-07): a `kIntent_SelectSpell` claim is enforced at two gates — `core/CastGate.cpp:124` (0x0A `CheckCast`) and `core/EquipGate.cpp` (0x0F `CheckShouldEquip`) deny any spell/staff that is not the claim's `param.form` (plus its allow-list). The "arbitration-only" wording dates from the 2026-09-02 #0 correction and was never updated when the deny landed the same day. What ch.8 does NOT do is WRITE the selection —
it denies everything else, and the client writes its own `selectedSpells`. That is the
part #0 is about. **ch.14 shout-power's direct
`EquipShout` call was the same anti-pattern in miniature** — no crash (the function
is bound and safe), but it duplicated the "APMF selects, not the client" mistake
this rule exists to end; it is now converted to arbitration-only, matching ch.6 (and ch.8's
"APMF never writes the selection" half).

**The fourth legal action, added 2026-09-05: (d) COMPOSE — answer the ENGINE'S OWN
decision seats so the engine's own logic produces what the claim asked for.** This
is NOT a loophole in the rule above; it is the rule taken seriously. A composed
seat makes NO call that performs the behavior (`core/CastSeats.cpp` makes no
`EquipSpell`, no `CastSpell`, no `CastSpellImmediate`, no `NotifyAnimationGraph`,
no caster-state write) — it changes what a vfunc SEES and lets the AI decide. The
cast facet's retired forced drive, which DID call `CastSpellImmediate`, is exactly
what this replaced. #20 states the mechanism, the one permitted non-chaining
answer and its three conditions; read it before adding a composed seat anywhere.

**ADOPTED 2026-09-23 by marth. The fifth legal action (ABI v11, `core/PositionCast.cpp`): (e)
DELIVER AT A POINT — one client-declared remote cast from an APMF-owned marker.** Approved
with a standing condition, verbatim: *"this is not an acceptable endpoint, proper animations
are required for ALL actions. So choosing a path that makes that impossible is incorrect."*
That is condition (8) below, and it is why the code still ships it OFF: `[PositionCast]
bPositionCast` defaults to 0 in both `APMF.ini` and the code, and every request is refused by
name until a user sets it to 1. A
`kIntent_Cast` RequestEx with `kCastFlag_AtPosition` makes APMF place an XMarker at
`param.pos` and call `CastSpellImmediate` on the MARKER's instant caster, blamed on the
actor. This is written here, in the rule it touches, rather than done quietly (CLAUDE.md
"standing tension"). It is legal only while ALL of these hold:
1. **There is nothing to compose.** No engine seat can aim a location spell at a point
   for an NPC: the cast core's Target Location arm never reads the target it is handed
   and lands at the caster's own magic node, and seat 0x0A carries an `Actor*`
   (`Docs/ADDRESS-TABLE-2026-09-15.md`, ADDENDUM 2026-09-23, both runtimes). Composition
   is not a weaker answer here, it is no answer.
2. **APMF selects nothing.** The client declared the spell and the point. APMF picks no
   spell, no target and no point. (CORRECTED 2026-09-23: an earlier wording said "no NPC AI
   decides to put a spell at a remote point". That is wrong: the field shows a follower's own
   AI choosing and animating runes (Natura Stone Rune FE209C83 fired 5 and 25 times). The true
   statement is narrower: no engine seat lets an NPC's cast land a Target Location PROJECTILE
   at a point, because the cast core places that projectile only from the player's crosshair
   pick.)
   **THE LIMIT THIS PUTS ON (e) ITSELF.** The same fact binds the marker: its caster has no
   out-actor and no pick, so the cast core never launches a Target Location projectile from it
   (AE inline `0x5bd04e`-`0x5bd08e` + TestProjectilePlacement 34453 `0x5c02e0`; SE 33671
   `0x550550` +0x8d; the pick is filled only by the player branch, AE 34457 `0x5c0470`, gated at
   AE `0x5bc3ec` / SE `0x54cf8a`). So (e) delivers only Target Location effects WITHOUT a
   projectile. A rune, a trap or any spell whose effect carries a projectile is REFUSED by name
   on the game thread (it would silently place nothing).
3. **One call, once.** On the main thread, once per request, the engine's own
   sequence (Papyrus `Spell.RemoteCast`: `InterruptCast(false)` then
   `CastSpellImmediate(spell, false, none, 1.0, false, 0.0, blame)`). No Tick, no
   re-assert, no retry. A refusal is logged and the request is dropped.
4. **The actor is not touched.** The caster is the marker, so the actor does not
   animate and its hands, its casters and its cast facet are unchanged. Nothing is
   switched on in the actor, so principle 2 has no facet to deny.
5. **It is never a claim.** It never enters the control map, so no seat can read it as
   an actor target, and it holds no facet.
6. **Scope is closed by name.** Target Location, fire-and-forget, no summon, not
   disease/ability/addiction, exactly 1.6.1170 or 1.5.97, not VR. Everything else is
   refused in the log. Widening it (another delivery, a held stream, casting from the
   actor) is a new amendment, not a code change.
7. **The actor's cast facet keeps its owner.** A position cast is refused by name,
   synchronously, while a LIVE `kIntent_Cast` claim on that actor would outrank a driving
   request at the position cast's basis: a higher basis (a `kCastFlag_DenyHandOnly` floor
   included), or an equal basis that drives something (earliest keeps a tie; an equal-basis
   deny-only floor loses to a driving request, as everywhere else in the cast channel).
   APMF has no client identity, so "another client's claim" is decided the way every facet
   is: by basis (`ControlMap::CastFacetOutranks`, `core/ControlMap.cpp`). Only PUBLISHED
   claims are seen; one still in the request queue is not. It runs at the call and AGAIN on
   the main thread just before the cast (a claim may publish in between); a non-finite basis
   is refused first. **Consequence, stated because there is no client identity:** a caller's
   OWN driving cast claim at the same (or a higher) basis blocks its own position cast.
8. **Not an endpoint.** A marker cast does not animate the actor, and marth requires proper
   animations for ALL actions. No client may ship a user-facing action on (e) alone. An
   animated path (the actor's own AI cast, aimed at the point, composed through the engine's
   seats) must be researched and preferred; (e) is only a stepping stone or the delivery half
   of an animated composition.
The marker itself inherits #19's spirit: it is a runtime-created 0xFF reference, deleted
one frame after the cast by its tracked handle, forgotten (never touched) at a world
boundary, and it is recorded in the co-saved marker ledger (#15, record `'XMRK'`) so the
load of a save that captured it deletes it.

**ADOPTED 2026-09-25 by marth ("yes, start the target pin", ClickUp 86e3cr9u7; design corrected the
same day: "APMF offers pinning, it must block engine pinning"). The sixth legal action (ABI v13,
`channels/TargetPin.cpp`): (f) PIN A DECLARED TARGET — deny the engine's own target selection AT ITS
SOURCE, among the targets the engine itself holds and can locate.** This puts a client-named actor where the engine's
target pick would go, which the rule above names as forbidden; it is written here, in the rule it
touches, rather than done quietly (CLAUDE.md "standing tension"). The client declares {actor, target}
with `kIntent_TargetPin`. The engine picks an actor's combat target in
`CombatController::UpdateTarget` (called once per `UpdateCombat`), which asks each active
`CombatTargetSelector` through vtable slot 6 (`SelectTarget`) and hands the first answer to
`SetTarget`. APMF's seat on slot 6 of both selector classes (Standard and Fixed) chains the original
and replaces its answer with the declared target. It is legal only while ALL of these hold:
1. **APMF selects nothing.** The client named the target. APMF picks no target, no foe order and
   no fallback; an inert claim (the target is not an actor, 0, or the actor itself) answers nothing.
2. **APMF only chooses among targets the engine itself holds AND can locate.** The answer is
   replaced only when the engine's own selector answered with a target (the actor is fighting) AND
   the declared target is in the actor's `combatGroup->targets` (read under the group's own lock)
   AND that entry is not flagged `kTargetLost` (`CombatTarget::flags`, u16 +0xA6, bit 1). A declared target the
   engine does not hold as a combat target is NOT written: counted and logged. So the pin never starts
   a fight, never revives one the engine ended, never overrides the engine's judgement that there is no
   foe, and never makes a non-combatant a target on its own. A non-foe becomes pinnable only once
   something else (the client's own combat entry, a separate facet) makes it a combat target. Combat
   ENTRY is not this action: it is (g) below, its own intent (`kIntent_CombatEntry`), and the pin
   itself still never enters combat.
3. **It is the target facet and nothing else.** No attack selection, cast, equip, movement,
   aggression or perception write. Everything the NPC does against the target is its own AI.
4. **It is a SOURCE deny, chained.** The selector's original always runs (#17) and keeps its own
   bookkeeping; only its OUTPUT is replaced, before `UpdateTarget` compares it with the controller's
   target and calls `SetTarget`. From the first combat update on, the engine's pick therefore never reaches
   `targetHandle`, `currentCombatTarget`, or anything the rest of that update reads. (A new
   controller's very first target is set before any update asks the selectors; the pin applies
   from that first update.) The engine CLEARING the target
   (`SetTarget(0)`) is not denied (condition 2). **AMENDED 2026-10-11 (Harbinger controller 1a, marth
   Q1: "restore at the outermost 0xE4").** The `UpdateCombat` layers ch.20 installs (layer 0 at APMF's
   plugin load, one more directly above every foreign 0xE4 hook the census finds) still log a
   source-seat MISS and an OVERWRITE loudly. ONE after-the-update write is now legal, the RESTORE, and
   only when ALL of these hold: the selector seat ANSWERED with the pin in this same update (so the pin
   was alive, loaded, a located group target: conditions 2 and 5 already held); the write that moved
   the target away happened in a segment PROVEN to hold exactly one module (the engine alone, or the
   one foreign hook that layer wraps, proven by the lower layer's caller address) and that module is
   named; the pin claim's priority (APMF_Sources.ini [Target], the client default 50) is STRICTLY
   higher than that writer's. The restore runs at the outermost layer after every chained hook, goes
   through the engine's own `CombatController::SetTarget` (the call `UpdateTarget` makes, so the
   cached target and the group bookkeeping stay the engine's), puts `previousTargetHandle` back to its
   pre-update value (the only plain store: SetTarget never writes it), and logs `captured <src>
   overruled`. It is NEVER done on a source-seat MISS, never against a write Harbinger cannot attribute
   (an unproven segment is an ATTRIBUTION DEFECT: allowed, alerted, never enforced -- principle 7), and
   never when the writer ties or outranks the claim (`captured <src> stands`). Why: the facet is "which
   actor this NPC fights", and a framework that rewrites the target after the engine's update
   (SmartNPCTargetSelector) is a competing SOURCE for that facet; marth ruled it is arbitrated by
   priority like every other source, at the outermost position so every chained hook still runs.
5. **It ends by itself.** marth, 2026-09-25: *"If APMF can no longer track the target, it's lost,
   and dropped."* **SUPERSEDED FOR "LOST" 2026-10-12 by marth: *"The correct call is once an engagement
   is called in harbinger its move-to, it cannot be lost."*** A pin is a HELD engagement (action (i)
   below): the target being LOST to the engine's detection no longer ends it; the seat only declines
   that update. With `[EngagementHold] bEngagementHold=0` the 2026-09-25 rule below applies unchanged.
   Target LOST (hold off only), dead, disabled, not loaded or unresolvable, or the owner dead: APMF
   RELEASES the claim itself (`targetpin::Poll`, the ch.19 monitor seat), logs `pin ended:
   <reason>`, and repeats the reason on the Release line. This is the only case where APMF releases
   a client's pin claim. The pin merely PAUSES (the engine's selection stands, the claim stays) while
   the engine holds no target or the declared target is not yet in the group's targets, since the
   client's combat entry may still add it. Released, outranked or dropped (unload, save load,
   revert): the engine's own selection answers again. Release restores nothing (#5a).
6. **Scope is closed by name.** Exactly 1.6.1170 or 1.5.97, not VR, the two selector vtables and
   the Character vtable only (never the player), `[TargetPin] bTargetPin`, the address self-check on
   all three, and a per-call vtable-identity check before the raw selector offset (+0x10) is read
   (#20's raw-offset guards). Widening it (a combat entry, a target list, a priority order) is a new
   amendment, not a code change.
7. **The world's reaction belongs to the client** (CLAUDE.md principle 2 scope, marth
   2026-09-25). Crime, bounty, faction and aggression reactions to the declared fight happen as
   the engine does them, and are not undone.

**ADOPTED 2026-09-25 by marth (ClickUp 86e3940zb: "a third-party modder needs to make an NPC fight a
target"). The seventh legal action (ABI v14, `channels/CombatEntry.cpp`): (g) ENTER COMBAT AGAINST A
DECLARED TARGET -- one call of the engine's own combat entry.** The rule above names `Actor::StartCombat`
as forbidden; this is written here, in the rule it touches, rather than done quietly (CLAUDE.md "standing
tension"). The client declares {actor, target} with `kIntent_CombatEntry`. Harbinger calls
`Actor::StartCombat(target, nullptr)` (1.6.1170 id 38561 `0x6B6930`, 1.5.97 id 37608 `0x6251B0`; three
arguments, verified register by register on both images -- the old ch.6 CTD was a two-argument call that
left garbage in R8). Not in combat, the engine builds the controller and group and makes the target the
group's first combat target, or builds nothing (its `CombatGroup::AddTarget` failing destroys the new
controller); already in combat, it adds the target to the group's targets and keeps its own current
target. It is legal only while ALL of these hold:
1. **The client names the target; APMF selects nothing.** No target, foe order, fallback or "nearest
   enemy" is chosen by APMF. A claim whose target is 0, the actor itself, or not an Actor makes no call
   (refused at the call, or ended one frame later, logged). The player may be the target and may never be
   the actor.
2. **The engine's own entry path, and nothing else.** The one function the engine itself calls to start
   a fight (its callers include AE 40814, which passes the same nullptr third argument). APMF writes no
   controller, group, target, detection, aggression or faction state, builds no selector, and calls no
   `SetTarget`. Whether and how the actor enters is the engine's: it refuses a restrained, unconscious or
   dead actor, a dead target, a target failing its own distance test, an actor that is one particular
   engine-global actor (AE id 401069 / SE id 514905, an identity test), and a few engine flags. A refusal
   is not retried: it ENDS the claim (condition 5).
3. **One call per declaration, which is not sustaining.** On the main thread, one frame after the claim
   is published (re-validated then), exactly one call per Engage and one per Repoint / owner change.
   Each call answers a declaration the client just made (a Repoint is a new declaration; so is another
   client's claim becoming the winner). No Tick, no re-assert, no retry, no re-entry when the engine
   ends the fight: re-entering on Harbinger's own initiative would SUSTAIN a decision, which the rule
   above forbids. After the claim has ENDED, another entry is a NEW request from the client. **The
   engine giving up is final for that target (marth: "the engine gave up = dropped"):** when a claim
   ended because the engine ended the fight (`combat ended`) or refused the entry, a rival claim that
   then takes over the actor's facet naming the SAME target makes NO call -- it is ended with the same
   reason. That record is kept per actor and per target until the actor's last combat-entry claim is
   released. A rival naming a DIFFERENT target is a different declaration and gets its one call.
4. **Release stops forcing and undoes nothing.** Release calls no `StopCombat` and restores nothing
   (#5a): once entered, the fight is engine state -- controller, group, members told, detection, crime --
   and stopping it would be an undo that also tears down combat the actor may have for its own reasons.
   The engine ends it as it ends any fight; a client that wants it over calls `StopCombat` itself.
5. **It ends by itself, and is never left live and inert** (marth's ch.20 ruling: "if APMF can no
   longer track the target, it's lost and dropped"; for a target merely LOST to the engine's
   detection that ruling is superseded by marth 2026-10-12 -- an entry is a HELD engagement, action (i);
   ch.21 never ended on "lost" in any case). APMF releases the claim and logs `entry ended:
   <reason>` (repeated on the Release line) when: the ENGINE REFUSED the entry (`engine refused entry:
   <cause if known>`); the entry could not be attempted (the target is not an Actor; the actor is not
   loaded, has no AI process or is dead; the target is not loaded, disabled or dead); the FIGHT ENDED
   (the entry succeeded and the actor's `combatController` POINTER is now null -- `combat ended`; the
   pointer is read, the controller is never dereferenced, which is why `Actor::IsInCombat`, which reads
   a byte at controller +0x43, is not used); or the target is dead, disabled, not loaded or unresolvable,
   or the owner dead (`combatentry::Poll`, the ch.19 / ch.20 monitor seat). Endings are enqueued from
   the main-thread pump or Poll, never from inside Drain. Released, outranked or dropped (unload, save
   load, revert): nothing is saved and nothing is undone.
6. **It is the entry facet and nothing else.** It does not choose whom the actor fights first (the
   engine's selector does; the client claims (f) `kIntent_TargetPin` for that), and it claims no attack
   selection, cast, equip, movement or perception. The re-arm equip `StartCombat` performs goes through
   ch.17's seat like every other engine equip.
7. **Scope is closed by name.** Exactly 1.6.1170 or 1.5.97, not VR, a non-player actor with an AI
   process (`StartCombat` dereferences it unchecked) that is loaded and alive, a loaded, enabled, living
   target, `[CombatEntry] bCombatEntry`, and the address self-check on `StartCombat`. Joining a named
   CombatGroup (the third argument), entering against a list, re-entry on a timer, or ending combat
   (`StopCombat`) are each a new amendment, not a code change.
8. **The world's reaction belongs to the client** (principle 2 scope, marth 2026-09-25): "if a user uses
   it to cause chaos, chaos ensues." Crime, bounty, faction and aggression changes, allies and guards
   joining, combat music -- all happen as the engine does them and are not denied or undone.

**ADDED 2026-09-25 (ClickUp 86e3ex5v9, batch L, from MFO's confidence / leash assessment: a retreating
follower is pulled back into combat every tick, so the client re-issues `StopCombat` every tick). The
eighth legal action (ABI v15, `channels/CombatReentryDeny.cpp`): (h) DENY COMBAT RE-ENTRY FOR A BOUNDED
WINDOW -- refuse the engine's own combat entry for a declared actor at the entry function's own
self-check.** It turns the engine's own "enter combat" into the engine's own "refuse", which is a DENY of
an engine decision; it is written here, beside (f) and (g), rather than done quietly. The client declares
{actor, window seconds} with `kIntent_CombatReentryDeny` (`param.fval`; 0 = 10 s, clamped to 120 s).
**Where entry happens.** An actor is in combat exactly when it has a `CombatController`. Outside save
loading, a controller is built only by CombatManager AE 46873 / 46874 (SE 45573 / 45574), whose only
callers are inside `Actor::StartCombat` (AE id 38561 `0x6B6930`, SE id 37608 `0x6251B0`); the controller
constructor's one other caller (AE 37650 / SE 36642) is the save-load rebuild. So every entry -- detection,
being attacked, an ally's fight, a group join, a script, another mod -- is `StartCombat` with that actor as
`this`. `StartCombat` is not virtual and has ten callers per runtime, so neither its entry nor its callers
may be patched (#17). **The seat.** Its fourth refusal check is a VIRTUAL call on the actor itself,
`IsDead(true)` through Character vtable slot 0x99 (AE `0x6B69C4`, return `0x6B69CA`; SE `0x625242`, return
`0x625248`), made before its global spinlock, its re-arm equip and everything else it does; a true answer
jumps straight to its refusal epilogue. APMF's `write_vfunc` on slot 0x99 chains the original and changes its
answer only at that one return address. It is legal only while ALL of these hold:
1. **A deny, never an entry, never a stop.** The only change is StartCombat's own YES to its own NO, through
   a check it already makes, before it has done anything. While the window runs EVERY StartCombat for the
   actor is refused (closing-round ruling, option (a)): a new entry, and the in-combat path that adds a
   target to a fight already running. The seat reads no actor state beyond the FormID (in particular not the
   controller pointer, so no race with a `StopCombat` on another thread). APMF calls no engine function,
   writes no engine state, and never takes an actor out of a fight it is in: that fight goes on, it only
   gains no targets through StartCombat. Ending it is the client's call (`StopCombat`, once).
2. **Scoped to one call site.** Every other `IsDead` caller -- thousands per frame -- gets the original
   answer; the return-address compare is the thunk's first act after the original. The site is a verified
   call-site row (`ReentryDeny.StartCombat.SelfIsDeadCall`: StartCombat's signature, then the eleven bytes
   `B2 01 48 8B CF FF 90 C8 04 00 00` at +0x8F AE / +0x8D SE, byte-checked again at runtime by
   `REL::SelfCheck`). The TARGET's own `IsDead(false)` check inside StartCombat (a different return address)
   is never answered: another actor's entry against this one is that actor's facet.
3. **Bounded, and it ends by itself.** The window runs from the claim's OWN request time (a Repoint of that
   claim restarts it): ControlMap records it per handle at `EnqueueRequest` / `EnqueueRepoint`, and after the
   Drain that applied the claim publishes, `Settle` sets the deadline from the WINNING handle's time. A claim
   that takes over from a released rival therefore gets only what is left of its own window, and one whose
   window is already over ends at once (the ch.21 "no stale declaration" line). Until `Settle` runs -- one
   main-thread pump -- the deadline is provisional (apply time + window). When the window elapses or the
   owner dies, `reentrydeny::Poll` (the ch.19 / ch.20 / ch.21 monitor seat) releases the claim and
   logs `deny ended: <reason>`. Released, outranked or dropped (unload, save load, revert): the engine's
   entries pass again. Nothing is saved; nothing is undone (nothing was written).
4. **A client's declared entry passes (precedence).** ch.21's one `StartCombat` for the actor runs inside
   a thread-local `ClientEntryScope` and is let through, whoever's ch.21 claim it is: both are declared
   decisions, and the deny is against the ENGINE drawing the actor in. It does not end the deny claim.
5. **Observed before relied on (principle 5), and a miss is loud (principle 7).** The seat logs its first
   StartCombat self-check of the session (`seat OBSERVED`) whether or not a claim exists, and
   `reentrydeny::Poll` logs `DENY MISSED` when a denied actor gains a controller under a live window
   without a ch.21 entry passing (sampled every 250 ms, so a StopCombat and a new entry inside one sample
   are not seen as a transition -- a limit of the detector, not of the deny). The remaining known miss
   path is a DLL that wraps slot 0x99 AFTER APMF with a thunk that CALLS (rather than tail-jumps to) the
   previous entry, which hides StartCombat's return address; every Engage / Repoint line names the slot's
   owner and warns for that claim when it is not APMF's thunk (the claim is not refused). No retry, no
   fallback, no re-assert.
6. **Scope is closed by name.** Exactly 1.6.1170 or 1.5.97, not VR, the Character vtable only (never the
   player), `[CombatReentryDeny] bCombatReentryDeny`, the address self-check on the Character vtable and the
   call-site row. Denying other actors' entries against this one, ending combat, or passing any caller
   other than ch.21's `ClientEntryScope` are each a new amendment, not a code change.
7. **The world's reaction belongs to the client** (principle 2 scope). Enemies may keep attacking an actor
   that cannot fight back; that is their facet and the client's declared consequence.

**ADOPTED 2026-10-12 by marth, after the LoreRim field run of APMF 7f2d638 + MFO 03b25ff (ch.21 entries
against foes Harbinger's own senses found: the engine, which had not detected them, flagged the group
target `kTargetLost` ~260 ms after entry in 27 of 29 entries, the ch.20 pin ended "target lost", the
follower searched for 75-90 s and, outside a ch.23 leash, stood still). Rulings, verbatim: *"The correct
call is once an engagement is called in harbinger its move-to, it cannot be lost."*; on a pinned foe in
bleed-out: *"Theres no problem targeting a downed enemy, but if it wont path to it then theres the
issue."*; and, the same day: *"If the target is actually outside the engage on sight leash it should just
be dropped unless it's hostile, canceling combat status on the follower."* The ninth legal action
(`channels/CombatEntry.cpp` "THE HELD ENGAGEMENT"; no ABI layout change): (i) HOLD A CLIENT-CALLED
ENGAGEMENT -- keep the GROUP's own KNOWLEDGE of a declared target, and END it by the client's range.** It
amends (f) condition 3 ("no perception write") and (g) condition 2 ("APMF writes no ... detection state")
for the held target only, (g) condition 4 / 7 ("no StopCombat") for the range rule only, and supersedes
(f) condition 5 and (g) condition 5 for "lost"; it is written here rather than done quietly. An actor
HOLDS an engagement on the target of its winning ch.21 claim and of its winning ch.20 claim. It is legal
only while ALL of these hold:
1. **One fact, the engine's own way, for the GROUP.** `CombatTarget::kTargetLost` (u16 +0xA6 bit 1) is
   written by ONE engine function, `CombatGroup::UpdateTargetDetection` (1.6.1170 id 44725 `0x805090`,
   1.5.97 id 43501 `0x76B5D0`), per (member, target) detection event, into an entry that belongs to the
   GROUP. Four paths set it: detected under the threshold (AE `0x8053EA` / SE `0x76B886`), the group's
   last-known time +0x90 more than 10 s old (AE `0x805462` / SE `0x76B8FF`), a negative level (AE
   `0x8054F2` / SE `0x76B997`), the member at the last-known spot without the target (AE `0x805584` / SE
   `0x76BA25`); each stamps +0x94 with the AI clock. Harbinger sits AFTER it at its two call sites (the
   detection listener's ProcessEvent +0x85, the group's member x target pass +0x143; verified call-site
   rows `EngagementHold.Site.*`), never instead of it. After ANY member's update of a target that a
   MEMBER OF THAT GROUP holds (review F-1: a non-holder's event -- the player's, another follower's --
   re-flags the group entry just as well): a lost flag is cleared exactly as the engine's own un-lose does
   it (AE `0x805483`: bit cleared, +0x94 = -FLT_MAX), the last-known time (+0x90) takes max(+0x90, +0x94)
   (the engine's own "now" when a lost path just stamped it), and the last-known location (+0x10 / +0x20)
   is the target's real position and cell / worldspace, read as the engine's GetWorldLocation reads it.
   Nothing else: not the detection level, the stealth points, the group's search state or the selector's
   answer. The engine's own pursuit, detection, attacks and target selection then run on that knowledge.
   Threads (measured): the listener site runs in the "Non render-safe AI" job with NO group lock (the
   engine's own writes there are equally lockless) and synchronously from `CombatGroup::AddTarget` under
   the group's WRITE lock; the group pass runs in the "Combat manager" job under the WRITE lock and only
   for members that are NOT high process, so a follower near the player is updated only through the
   listener. The seat takes no lock of its own on the group.
2. **Ranked (Harbinger 1b).** The engine's detection is the Engine source on the Detection facet; the
   override stands only while the owning claim outranks it in `APMF_Sources.ini` (client default 50).
3. **It ends, loudly, and is never held forever.** On the claim ending as (f) / (g) define it (target
   dead, disabled, unloaded or unresolvable; owner dead; the client's release; an outranking claim; for
   ch.21 the engine ending the fight; for ch.20 the target leaving the group's targets after it was in
   them) -- never on "lost" while the knowledge seats are installed -- and on three ends of Harbinger's
   own, each a warning that releases the ch.21 and ch.20 claims naming the target:
   (a) NO PATH PROGRESS outside reach (300 u): over the last 20 s of world time the actor got no 64 u
   closer than at the window's start, did not keep pace with a moving target (target moved >= 128 u, actor
   >= 64 u, gap grew < 64 u) and started no attack or cast ON THE HELD TARGET -- or, while the hold is
   PAUSED BY DESIGN (the actor's own combat target is another actor: a pin paused by own line of sight, a
   ch.21-only hold whose engine target is another foe), on that other target (review R-3: an intended
   pause is never an anomaly). Since marth 2026-10-27 this end counts as NOT ENGAGED: it is dropped
   through condition 6's own path (`DropNotEngaged`), so the actor's combat is ended by the same ranked
   `StopCombat` and its prior behaviour restored, and the client reads `kClaimEnd_NoPathProgress`
   (ABI v31 `GetClaimEndReason`);
   (b) ARRIVED BUT NOT FIGHTING: within reach for 20 s without an attack or cast on the held target (a
   close but unreachable target, a downed foe the engine will not strike);
   (c) NOT ENGAGED (condition 6).
   Each end is logged EVERY time with its count for that actor -> target ("End #N"; the heartbeat counts
   repeats), and there is NO cooldown -- marth 2026-10-12, verbatim: *"THe engage on sight is meant to be an
   aggressive setting. No waiting ever, engaged, or not engaged."* The client may engage the same target
   again at once; a release -> re-engage cycle is visible in the log, never suppressed. On release
   Harbinger stops writing and undoes nothing else.
   **Degraded** (`bTargetKnowledge=0`, a refused self-check row, a site another DLL patched, 1.7.104):
   no seat keeps the knowledge, so a ch.20 pin ends on "lost" exactly as before (review F-4).
4. **The leash yields to the held approach by priority (review F-3).** ch.23 (`core/ActionGate.cpp`) lets
   a pursuit leaf whose goal is the held target, and a search leaf whose group searches for it
   (CombatGroup +0xFC), run when the engagement claim's priority on the CombatAction facet is AT LEAST the
   leash claim's (`sources::ClaimPriority`); a tie is the engagement's (marth's ruling), a strictly higher
   leash still bounds it (counted). It still bounds every other pursuit and every wandering search; a
   leashed, UN-held actor whose search it refuses is walked back to the anchor, never left standing; a
   HELD actor whose search for some OTHER target it refuses is driven to its held target (condition 5).
5. **The drive is a combat area, nothing more.** Two cases put "within R of the held target" into the
   actor's standard combat area through ch.24's own seats (a Harbinger-internal bound: same write,
   record, deny brackets and put-back as a ch.24 claim; a live ch.24 claim on the actor always wins): the
   target bleeding out or essential-down with the actor farther than 256 u (R 160), and a search for
   another target just leash-denied (R 300, until no search for 3 s). Neither starts when the actor's
   winning leash outranks the engagement. A drive the engine does not carry for 3 s is RELEASED with a
   warning and not retried for 10 s. Off: `bBleedoutDrive=0` (the bleed-out case).
6. **The client's engage range ends it -- and the actor's combat -- unless the target is hostile.** marth
   2026-10-12, verbatim: *"And if the target is deemed \"not engaged\" combat is dropped immediately and
   previous behaviour reinstated."* A ch.21 claim may carry its engage range in `param.fval` (game units;
   0 = none; the field was unread before, so a zero-init client is unchanged). The FIRST poll (250 ms)
   that finds the target farther than that from the actor (or in another cell / worldspace) and NOT
   actively hostile -- no debounce -- (in combat, with one of the PARTY
   as its own combat target: the actor, the player, a player teammate, an actor commanded by any of those
   -- a summon, a thrall -- or a member of the actor's own combat group), the ch.21 and ch.20 claims naming
   it are released and the actor's combat is ended -- but ONLY when that
   target WAS the fight (review R-1): if any OTHER live target of the actor's group is actively hostile by
   the same test (the group's targets and members copied under the group's READ lock, nothing nested), the
   claims are released and the fight stays the engine's, logged with the foe that kept it. Otherwise the
   combat is ended through the engine's own
   `Actor::StopCombat` (Character vtable slot 0xE5: 1.6.1170 `0x6B70A0`, 1.5.97 `0x625920`, `void(this)`,
   reads rcx only; the Character vtable is a self-checked row and the actor's vtable is compared with it
   per call), on the game thread, logged -- and RANKED: not when a winning ch.20 pin names a different
   target, not when another client's ch.24 claim outranks the entry on the Combat facet, not when Engine
   outranks the entry on the Combat facet. PREVIOUS BEHAVIOUR REINSTATED, in that same pass: the hold
   slots are cleared at once (the knowledge seats and ch.23's pursuit exemption stop now, not at the next
   Drain), every Harbinger-internal ch.24 bound on the actor (a drive, a leash return) is cleared, and
   ch.23's search stamps and leash-return state for the actor are forgotten (`actiongate::ForgetEngagement`),
   so nothing is re-armed on the next poll; one line `[hold] ... DROPPED (not engaged) -- combat ended,
   prior behaviour restored (released: ...)`. The engine's own group entry is not undone: it goes with the
   controller StopCombat frees. THREADING (APMF-B26, CORRECTED and CLOSED 2026-11-16 by stability H1, #4a):
   StopCombat frees the actor's CombatController (actor+0x160) INLINE with no lock (AE `0x6B7214` ->
   `0x558500`, `0x6B7235`). This rule used to say the combat jobs were "believed quiescent" at the player's
   update seat because Main::Update "resets its AI job lists" (AE `0x5FC260` / `0x5FC180`). WRONG: those two
   calls KICK the frame's job graph (SetEvent, AE `0x5FC1F0`), the NPC "Actor update" list runs beside the
   player update, and the player update signals its mid-point event (AE `0x7330E7`) before the pump runs. The
   ranking stays on the game thread; the StopCombat itself is posted to the engine's task queue
   (`core/CombatOps.h`, #4a), so the `[hold] ... DROPPED` line reads "combat END QUEUED ...".
7. **Scope is closed by name.** Exactly 1.6.1170 or 1.5.97 for the knowledge seats and StopCombat
   (1.7.104: the seat ids are not in the MIT id table, the seats are refused and logged), not VR,
   `[EngagementHold] bEngagementHold` / `bTargetKnowledge` / `bBleedoutDrive`, the self-check on all rows
   and the E8 bytes re-read before the patch (the verified function is stored as the original before the
   site is patched). Holding a target the client did not name, holding after the claim ends, writing any
   other detection field, or ending combat for any other reason is a new amendment, not a code change.
8. **The world's reaction belongs to the client** (principle 2 scope). Knowledge is the GROUP's, as the
   engine keeps it (review F-7): every member of the holder's combat group knows where the held target is,
   because the engine itself keeps one entry per group; no group the holder is not in is ever written.
9. **The holder may be ANY non-player actor (clarified 2026-10-12, taunt audit, no rule change).** A client may
   hold an engagement from a HOSTILE NPC onto its own follower (MFO's taunt: ch.20 on the foe, target = the
   taunter, plus a ch.21 entry with `fval` 0 when the taunter is not yet a target of the foe's group). Nothing in
   (f), (g) or this action tests whether the holder is a party member: the seat, the knowledge write (into the
   HOLDER's group, condition 8), the watchdogs (condition 3), the drives (condition 5) and every release path
   apply unchanged, and a holder of either side gets the same deny. Two consequences are the client's, not
   Harbinger's (principle 2 scope): the bleed-out drive walks a hostile holder to a DOWNED held follower (the
   client releases the pin when its follower goes down), and condition 6's "actively hostile" test is
   party-ABSOLUTE in its player / teammate clauses (holder-relative only for the holder itself and its own
   group), so a client must leave `fval` 0 on a non-party holder. The knowledge seat finds a holder of the
   event's group among ALL holds naming the target, uncapped (a target can be held from two enemy groups).

**ADOPTED 2026-10-12 by marth (MFO `Docs/COMBAT-SUBSTRATE-DESIGN.md`, ClickUp 86e3f1nf5; rulings, verbatim:
*"Getting animations for everything is non negotiable."*, *"If it can't be the player, 1 is fine. Use a clone of
nazeem."*, *"block combat from affecting movement and have them continue using the non combat package for
movement"*, *"If real combat starts, remove the anchor and drop suppression of combat behavior"*). The tenth legal
action (ABI v23, `channels/CombatSubstrate.cpp`, slice S2a): (j) FORCE COMBAT AS A SUBSTRATE -- put an
out-of-combat actor into combat against a Harbinger-owned ANCHOR so the engine's own animated cast road exists,
and deny every other facet that combat switches on.** CLAUDE.md principle 1 ("think with portals") meets the rule
above here, and this is the explicit amendment the CLAUDE.md "standing tension" section asks for. Every ch.8b cast
seat is a vfunc of a `CombatMagicCaster`, which the engine builds only inside `CombatController::Update`; out of
combat there is no controller, so an out-of-combat cast has no animated road. The client declares {actor, TTL}
with `kIntent_CombatSubstrate` beside its `kIntent_Cast` claim. It is legal only while ALL of these hold:
1. **One entry, the engine's own, against Harbinger's own anchor.** One `Actor::StartCombat(anchor, nullptr)` per
   substrate (the call (g) makes, verified row `CombatEntry.Actor.StartCombat`), on the game thread, inside ch.22's
   `ClientEntryScope`. The anchor is ONE persistent actor in `APMF.esl` (NPC_ 0x808, a field-by-field clone of
   Nazeem `00013BBF` with no factions, packages, outfit, inventory or script, not Unique, essential and a ghost on
   the base; ACHR 0x80A in the holding cell 0x809; home XMarker 0x80B). It must be an Actor: StartCombat reads
   Actor-only fields of its target before it builds anything (AE `0x6B6AED`, `0x6B6B4F`). Harbinger turns its AI
   off, makes it invisible, keeps it 72 units behind the holder it serves (its collision is NOT switched off: the
   only setter writes a form flag CommonLib marks unverified) and moves it with the engine's own `MoveTo`; it is reference-counted
   across holders and goes home when the last one closes. Never placed with PlaceAtMe: nothing enters the `.ess`
   but its position. This amends (g) condition 7 ("entering against a list, re-entry on a timer, or ending combat
   are each a new amendment") for the substrate only, and (g) condition 1 (Harbinger names the target: its own
   anchor, never an actor of the world).
2. **Harbinger owns the deny set, and it is complete or the substrate does not open (principle 2).** While a
   holder is under its substrate: (a) every combat behaviour-tree LEAF is force-failed with ch.7's ForceFail
   act()/pop() PAIR except `CastImmediateSpell`, `CastConcentrationSpell`, `PrepareDualCast` and the two dual-cast
   variants `CastImmediateSpell<bool>` / `CastConcentrationSpell<bool>`, and those run only while a DRIVING cast
   claim stands -- an ALLOW-list, so a leaf nobody listed is denied by construction. **THE SPELL EQUIP
   (2026-10-19, `channels/SubstrateEquip.cpp`):** under the same condition two more nodes run, the
   `CombatBehaviorEquipSpell` leaf and the `CombatBehaviorAcquireResource<2>` node whose resource (its
   BSFixedString at node+0x28) is "Action" -- its "Movement" instance stays denied. The tree reaches a cast only
   through the Action branch (AE 47687 / SE 46460: Repeat > Acquire Action Resource > SpawnParallel > the
   equipment-slot EquipContext > the ActionEquipmentSelector tree, AE 47688 / SE 46461, whose Magic Sequence is
   [Equip magic = EquipSpell, Magic Link]); with both denied the branch was cut for every holder (the allow-list
   denied every AcquireResource<2>; the dry-run `LEAF DENIED` line does not name the instance, APMF-B141). The EquipSpell leaf (Enter AE 48127 / SE 46958)
   chooses nothing: it equips the equip context's item (the CombatInventory's SELECTED item for that slot) into
   that item's own equipSlot through the engine's internal EquipSpell (AE 38896 / SE 37940) and draws the hands for
   magic (Actor vfunc 0xA6). What reaches the selected set is gated per hand at 0x0F (`core/EquipGate.cpp` for
   spells / staves, `core/HandBlock.cpp` for weapons / shields / torches): the claimed hand admits only the claim's
   driven form, the floored hand admits nothing (condition (c)). So the ENGINE equips, and only the claimed spell
   into the claimed hand: Harbinger fires no equip. Every other equip leaf stays denied (EquipObject,
   EquipRangedWeapon, EquipShout; Pause; DrinkPotion). **THE STOW (review F1 / F2 of a0112b24; marth: "Harbinger
   sheathes/stows first", "Harbinger restores it"):** the leaf draws BOTH hands (AE 0x878385 / SE 0x7E0CF3) and
   displaces a weapon in its hand, so a CLIENT substrate takes every weapon, shield and torch off both hands
   before its entry (queued `UnequipObject`, main thread, the ch.17 road), records each copy by its ExtraUniqueID
   uid, enters only once they are off, and re-equips exactly those copies (queued `EquipObject` of the uid's list
   inside the sink's APMF bracket) at its close or real-fight drop, each as soon as no cast claim or floor holds
   its hand. This is the client's declared cast's own consequence undone, not a decision: it puts back what was
   there. A copy with no uid comes back by form; a load or revert drops the record (logged). The open also
   refuses unless the 0x0F deny-complete refusal, the hand-claim block and the equip sink all stand. The spell
   equip runs only on the holder's `kStEquipOk` bit, set once the hands read clear (no weapon, shield or torch in
   either hand) for a CLIENT substrate -- at its Open, or when a client takes over a dry run (the checks, the stow
   and the wait run in place); a dry run never sets it. The index covers EVERY
   concrete `CombatBehaviorTreeNodeObject*` class: 95 on both runtimes (the RTTI names in both unpacked
   executables), i.e. the 70 parameterless leaves, the four search leaves and the 21 parameterised nodes of
   `core/BehaviorTreeCatalog.h` `kParamLeaves` (review F1 of a512763: AcquireResource, Flee, FaceAngle, WatchTarget,
   DisableAim, FollowPath / AcquireItem, Land, the blackboard nodes -- denied); the structural nodes (the
   selectors, `DynamicConditionalNode`, `DynamicSelector<Conditional,float>`, `Parallel`, `SpawnParallel`,
   `Sequence`, the four `Repeat` forms, `ForceFail`, `ForceSuccess`, and the two `Idle` waits -- round-2 review: a
   pure wait decides nothing, and denying it could leave a Repeat'd subtree with no node that yields) pass, because the cast
   leaves sit beneath them (AE builder `0x8A0720`); the substrate refuses to install unless all 95 carry the pair.
   Node classes that are not `NodeObject*` (the value, create-context, conditional, link, wrapper and root nodes,
   and the two function-node classes `NodeEvaluateFunction` / `NodeUpdateFunction`) are not hooked: INFERRED to
   route and decide nothing. The function nodes, traced 2026-10-19 (REVIEW-BACKLOG APMF-B99): six classes on both
   runtimes. The one on the Action / equip path is the EquipContext evaluate function ("Equip empty" and "Equip
   potion", AE 48120 / SE 46952: act and pop are empty, its update calls the function and fails on false); it
   commits the context's item to CombatInventory's equipped-item list (AE 44860 / SE 43629), whose item
   Equip / Unequip slots (0x11 / 0x12) are empty on every CombatInventoryItem class except the five *Restore
   Unequips (a blackboard timer): no actor equip, and it gates nothing on the spell's branch (it sits on the Empty
   and Potion branches). The other five (ContextCover, ContextFlee, CombatState x2 evaluate; ContextSearch update)
   live in the UseCover / Flee / Search trees, reached only through the Movement tree after its `Acquire Movement
   Resource`, which stays denied; (b) every `StartCombat` against the ANCHOR by an actor that is not a live holder is
   answered "dead" at StartCombat's TARGET check, on the slot-0x99 seat ch.22 owns (verified row
   `Substrate.StartCombat.TargetIsDeadCall`; a 17-byte stub in the vtable slot hands the thunk StartCombat's own
   `this`, held in rdi) -- this amends (h) condition 2 ("the TARGET's own IsDead(false) check ... is never
   answered") for the anchor only; (c) both hands are floored by two INTERNAL deny-only `kIntent_Cast` claims at
   the lowest basis, so the client's cast claim wins its hand and nothing else -- no weapon, shield, torch or
   unclaimed spell -- enters either hand, StartCombat's own re-arm equip included (the entry waits until both
   floors are published); (d) the anchor's group entry is kept KNOWN with (i) condition 1's write, for the anchor
   only, so the group never searches for it. Every one of these ranks as the substrate's client
   (`sources::InheritClient` for the floors): the substrate opens only while that client outranks Engine on
   CombatAction, Combat, Equip, Detection and Cast (the floored hand's 0x0F spell refusal and 0x0A, review F3 of a0112b24) in `APMF_Sources.ini`; otherwise it refuses by name rather than switch
   a facet on undenied. **AMENDED 2026-10-20 (substrate round R5; marth 2026-10-19: "close the combat-start bark
   hole", "clear the aggressor bit on held holders after research names its readers"; evidence
   `_evidence/2026-10-18-designs/SUBSTRATE-R2-RESEARCH.md` sections 1 and 3), two more denies:**
   (f) THE COMBAT-START BARK (`channels/SubstrateBark.cpp`). The bark is requested on the controller's FIRST
   update (AE 33231 / SE 32484, reached only through Actor::UpdateCombat, Character slot 0xE4), as NormalToCombat
   (59) or NormalToAlert (57); the combat-dialogue core (AE 44673 / SE 43467) skips a detection line while the
   GROUP's timer for it (`CombatGroup+0x58 + (subtype - 55) * 8`, an AITimer {start, duration}) still runs on the
   AI clock. Harbinger writes the holder group's two timers ([2] NormalToAlert, [4] NormalToCombat) to {the AI
   clock, the TTL + 2 s}, and nothing else: in the holder's OWN UpdateCombat (TargetPin's 0xE4 layer 0) before the
   engine's update runs, on that update's job thread -- a provably safe point, not the group's lock: the engine
   reads [controller] and the same two timers unlocked a few instructions later in that same call, so the group's
   lifetime there is the one the engine relies on, and that seat precedes the controller's first update by
   construction (the record is made pending BEFORE the entry's StartCombat, because the UpdateCombat job is not
   ordered against the game thread). A held group that shows a REAL target gets its two values from before the
   write put back, inside the engine's own write-locked update (the music deny's `WriteLockedHere` rule), only
   while they still read exactly Harbinger's values. A real-combat DROP before that happened leaves the put-back
   OWED (a debt, review F1 of e6f5607c: Harbinger never writes a group from the game thread, a CombatGroup has no
   refcount): the same seat pays it inside the engine's locked update of any group holding the holder that shows a
   real target, until the timers would have run out on their own (the arm + TTL + 2 s); an unpaid debt is logged at
   its expiry (the residual: at most that long of a real fight's start bark suppressed). Two holders in one group
   share the first one's "before" values. Verified rows `Substrate.Bark.ControllerStartTopicCall`,
   `.DialogueCoreCall`, `.DetectionTimerSlot`, `.TimerGate` and the AI clock `.AIClock` (on 1.7.104 the raw rows
   `Substrate.Bark.*.1_7_104` with the bytes / call targets re-read and the clock taken from the verified reader);
   the 0xE4 layer 0 must be installed (`[TargetPin] bTargetPin=0` therefore refuses the substrate unless
   `bSubstrateBarkDeny=0`). (g) THE AGGRESSOR BIT
   (`channels/SubstrateAggressor.cpp`). StartCombat marks the holder the aggressor (`AIProcess+0x136` bit 2: a
   non-hostile target was attacked); GetShouldHelp, the kill decision, StartCombat and the attack reaction read it,
   none of them raises an alarm, a flee or a fight by itself. Right after the entry, on the game thread, Harbinger
   sets it false ONCE through the engine's own setter (AE 39145 / SE 38185 / 1.7.104 0x6E9860, the call StopCombat
   makes), and never again (review F2 of e6f5607c): every later writer is a real event (a script's
   `Actor.StartCombat`, AI message 0x2A, is a real start whose REAL bit lands later; a join copies a real group's
   bit) that no reader can tell apart from a substrate-own write. Verified rows `Substrate.AIProcess.SetAggressor` /
   `GetAggressor` (1.7.104: the `.1_7_104` raw rows, bodies re-read). A refused row
   refuses the substrate (principle 2); `[CombatSubstrate] bSubstrateBarkDeny=0` / `bSubstrateAggressorClear=0`
   turn either off with the hole logged per OPEN. RECORD CORRECTED (R2 research F-1): StartCombat's block at AE
   `0x6B6CFB` (SE `0x625572`), which runs because the bit below is off at entry and which this rule used to name
   the "combat-start topic", says NO line: it notifies the actor's SCENE that it entered combat (vfunc 0x4A into
   24131; the substrate never opens on an actor in a scene) and clears head-track slot 5 (39472). KNOWN HOLE,
   approved by marth 2026-10-12 and logged once per substrate: the combat state event (`TESCombatEvent` /
   `OnCombatStateChanged`, never hidden from other mods' scripts; R5 adds only a passive sink-order probe, the
   filter is not built). The group JOIN
   (StartCombat's third argument) recorded here as a hole by review F9 of a512763 is CLOSED since 2026-10-19 (SEV-1:
   a non-holder teammate fought the anchor in the field with 0 anchor-target refusals), by two more denies,
   `channels/AnchorGuard.cpp`: (b2) at StartCombat's SELF check (the same slot-0x99 seat; a widened 53-byte stub
   hands the thunk StartCombat's target rsi and group rbp at that return address only, verified row
   `AnchorGuard.StartCombat.TargetGroupRegs`, exact 1.6.1170 / 1.5.97, refused by name on 1.7.104) a NULL-target
   entry into a SUBSTRATE group -- no target but the anchor, and a held holder in it or the anchor listed, matched
   by the group's ADDRESS against the set the game thread published that frame, never dereferenced in the seat --
   by an actor that is not a live holder is answered "dead"; a join naming a real target passes (a real target makes
   the fight real, condition 5); the MIRROR of that join (2026-11-11, Q92: the leak cleanup ended a real fight) is
   refused at the same seat: a HELD holder already has its substrate controller, so a StartCombat on it with a group
   and a target that is none or the anchor is the engine's group JOIN, which MERGES its substrate group -- members and
   targets, the anchor with them -- into the given group (AE `0x6B6D78 -> 0x83D2C0 -> 0x804A80`, the merge's only call
   site); into a group that is NOT a substrate group it is answered "dead" (`bSubstrateHolderJoinGuard`), so a held
   holder's substrate group never joins anyone's fight and real combat reaches a holder only through its triggers
   (condition 5); (b3) a route-independent SWEEP on the game thread every frame while a substrate is
   live and 10 s after: a high-process non-holder whose controller targets the anchor or whose group lists it is
   logged as an ERROR (a leak is never masked, principle 7) and cleaned -- the anchor removed from its group with
   `CombatGroup::RemoveTarget` only when no held holder shares that group (in a shared group the leaked actor
   leaves instead), then the held engagement's ranked StopCombat when nothing but the anchor is left, then the
   package re-pick CloseSub makes; a real target is never fought for: no StopCombat while one is in the group (a
   holderless group still loses the anchor entry, which ends no fight; a holder-shared one waits for that holder's
   real-combat drop), and a leak seen keeps the sweep running. A CLOSE runs (b3) on the closing holder's group members after its StopCombat.
   Groups are read only under their read lock, on the game thread, and no group pointer is kept past the frame.
   (e) Harbinger's own consumers of "in combat" treat a HELD holder as not in combat: ch.24 (`CombatApproach.cpp`)
   and ch.19's per-frame monitor (`Travel.cpp` `Poll`, 2026-10-19) read `IsInCombat() && !combatsubstrate::Suppressing(id)`,
   so a substrate hold never cancels a travel leg (`kLeg_CombatCancelled`); once the REAL bit fires `Suppressing` is
   false and real combat cancels as before. A PASSIVE bystander census (`bSubstrateBystanderCensus`, logs only) watches
   the non-teammate actors near a holder while a substrate is open, to attribute the townsfolk panic seen in the field.
3. **The body stays the package's: the ignoring-combat split.** After the entry `EvaluatePackage(false, false)` runs
   once (`resetAI` false) and THEN the process ignoring-combat bit (`AIProcess+0x139`, read by AE `0x6D6780` / SE
   `0x643F00`) is set once; the controller is NOT paused (its `+0x42` was copied from the bit, still 0, at its birth:
   AE `0x5582F8`). The order is review F2 of a512763 (the design's 3.4 said set, then evaluate): the call only
   buffers (boolBits bit 16, AE `0x66D13C` / SE `0x5DB732`); the actor's own AI update runs it (AE 37347 `0x6677E6`
   / SE 36356 `0x5D6B39`, the immediate path clears bits 16-17 at AE `0x66D117` / SE `0x5DB713`) and, in the same
   update, starts the package, whose `UpdateIgnoringCombat` (AE `0x6D7E80` from 39434) copies the package's flag
   (0 for a follow package) into the bit. So the bit is written after bit 16 reads clear and one more frame has
   passed (2 s at most, logged), and P6 attributes every later reset to a package restart (the package or its start
   time changed) or to something else. The package gate lets the actor's own package run, so it keeps walking while its hands cast;
   the Movement half of the tree is denied by condition 2(a). **marth's flag-hold approval of record, 2026-10-12,
   P6 FIRST:** the engine re-syncs the bit from the package flag on a package start (AE `0x6D7E80`); a per-frame
   re-assert of the bit, scoped to the substrate only, capped at 15 s, and logging every reset it undoes, is
   APPROVED as the one sustained write this action makes -- built only after probe P6 shows the package moving the
   body with a controller present and the cast animated while walking (slice S2b). Slice S2a writes the bit ONCE
   and counts the engine's resets. If P6 fails, the re-assert is never built and a combat-area bound replaces it.
   Close and drop restore the bit to its value before the entry.
4. **Bounded, and it ends by itself.** The substrate closes on its cast claim's RELEASED fire (fire-and-forget; the
   caster census's 0x0B `NotifyStartCast` seat is the hand's Charged -> Casting, the release REQUEST, so it only marks
   the window releasing; `fired` needs the holder's TESSpellCastEvent for the driven form; the hand back to None
   after a release state closes as a loud `released-unconfirmed`, nothing within 3 s as a loud `fired-not-released`; the TTL defers while releasing; fix/apmf-substrate-release-close,
   APMF-B93), a caster built while the leaf gate never saw the holder's tree (`tree-outside-gate`, loud), the cast claim's end, the client's Release, the TTL
   (`param.fval` seconds, 0 = `[CombatSubstrate] fSubstrateTtlSec`, clamped to 15 s), or the holder's death or
   unload. Close is one game-thread pass: the bit restored, ONE `Actor::StopCombat` (Character slot 0xE5, vtable
   identity checked; the controller is the substrate's, so stopping it undoes only what the entry did -- this
   amends (g) condition 4 for the substrate), the floors released, the holder out of the holder set, the anchor
   home on the last close, one `EvaluatePackage(false, false)`. Harbinger releases the client's claim and logs the
   reason. Nothing is saved (no co-save); a load or revert forgets every substrate, and the first pump after a load
   sends the anchor home and removes the anchor from any group a SAVE carried it in (ending that combat when nothing
   else is left to fight) -- that load sweep APPROVED by marth 2026-10-13 (review F8).
5. **Real combat ends the substrate at once and never suppresses a real fight.** marth's wording, approved
   2026-10-12: *The substrate is legal only while no real combat exists for its holder. Real combat is a target
   other than the anchor in the holder's group, a hit on the holder by a non-party actor, or the party in combat.
   When it starts, every substrate suppression for that holder stands down on the combat thread at once, and the
   game-thread pass removes the anchor from the group (`CombatGroup::RemoveTarget`) and releases the rest.
   Harbinger never calls `StopCombat` on that path, and never suppresses any combat behaviour of a holder that has
   a real target.* **Amended by marth 2026-10-13 (review F6, "End an empty fight"):** when the holder's group has NO
   target left once the anchor is removed (a hit or the party's fight whose foe was never in the group), the fight
   is ended ONCE through the held engagement's ranked `StopCombat` ((i) condition 6's `StopCombatRanked`); while the
   real foe is in the group `StopCombat` is never called. The drop line says which case happened. The trigger sets
   the holder's REAL bit in the lock-free holder table before anything else; every
   deny in condition 2 reads it first (a deny that fires after it is logged `DENIED <leaf> AFTER REAL COMBAT`, a
   defect). The drop keeps the client's cast claim and the fight; `RemoveTarget` is verified row
   `Substrate.CombatGroup.RemoveTarget` (AE 44705 / SE 43483) and is refused on 1.7.104 (the substrate with it).
6. **Threading.** Open, serve, close, drop and every engine call run on the game thread (`Arbiter::OncePerFrame`),
   except the bark-timer writes of condition 2 (f): the arm runs in the holder's own UpdateCombat job, the put-back
   (the debt's included) only in the engine's write-locked group update (both are writes of engine memory, not
   calls; never a game-thread group write).
   The combat-thread seats (the leaf allow-list, the slot-0x99 thunk, the detection seat, the 0x0B observer) read
   only a fixed table of atomics and the atomic "served holder" (review F4 of a512763), never a controller; a slot's id is re-read after its state (a reused slot reads
   as another actor). `StopCombat` and `RemoveTarget` are called from the player's update seat with the same
   exposure as (i) condition 6 (APMF-B26).
7. **Scope is closed by name.** Exactly 1.6.1170, 1.5.97 or 1.7.104 (on 1.7.104 the id-less addresses, the bark and
   aggressor ones of condition 2 (f) / (g) included, are byte-verified raw-RVA rows re-read at install),
   not VR, `[CombatSubstrate] bCombatSubstrate` (default 0), ch.22's seat installed with its target site and stub,
   ch.7's pair on all 95 node classes, the held engagement's ranked StopCombat available (condition 5's empty-fight end), the anchor records resolving, and the self-check on every row the path calls. An
   out-of-combat, loaded, high-process, non-player holder in no scene and no dialogue, with the party out of combat.
   Another target than the anchor, a re-entry on a timer, holding the bit outside a substrate, or any facet
   switched on without its deny is a new amendment, not a code change. The dry run (`bSubstrateDryRun`, default 0)
   is a TEST SURFACE that opens a claim-free, cast-free substrate on idle player teammates for P3 / P6; it is not a
   decision about any client's facet.
8. **The world's reaction to the substrate is Harbinger's, because Harbinger switched it on** (principle 2 scope:
   the substrate is Harbinger's own state-forcing, not a client's declared fight). That is why every row of the
   design's deny table has a deny or a hole marth accepted by name, and why a real fight ends it. THE SWEEP NEVER STOPS A GENUINE FIGHT (2026-11-11, Q92): it remembers the controller each actor was last seen clean
   with; an actor found with the anchor while that controller is still his was fighting before the anchor reached him,
   and no StopCombat is called on him in any branch -- the held holder sharing his group drops as real combat instead
   (`merged-into-a-genuine-fight`), which removes the anchor.

**Condition 3 AMENDED 2026-10-20 (F-6, marth, verbatim: *"The combat packages movement is blocked and the regular
ooc package that they had before remains in charge via harbingers allow deny."*; `channels/SubstratePackage.cpp`).**
"The body stays the package's" was FALSE for every actor with an enter-combat override package (every vanilla
`DialogueFollower` follower): the package selector (AE 37172 `0x65DE90` / SE 36193 `0x5CD930` / 1.7.104 `0x670880`)
asks Character slot 0x49 FIRST (+0x3E / +0x37), then swaps its pick for `GetEnterCombatOverridePackage(npc, actor)`
(AE 24673 / SE 24169: the quest alias's ECOR package, then the NPC's `enterCombatOverRidePackList`) whenever the actor
has a combat controller and the pick lacks IgnoreCombat (call at +0xF3 / +0xEA). The substrate's controller made Sven
run `0x00109124` PlayerFollowerCombatOverridePackageExterior in 12 of 12 re-picked windows. THE DENY CONDITION: at
that call (verified rows `Substrate.PackageSelector.CombatOverrideCall` + `Substrate.Npc.GetEnterCombatOverridePackage`;
1.7.104 raw rows `*.1_7_104` plus a load-time E8 check), the engine's answer is replaced with "none" (the engine's own
no-override case: the selector keeps its pick) ONLY while ALL hold: (a) the actor is a HELD holder (`StateOf ==
kSubstrateState_Held`: live, no real-combat trigger); (b) the answer is non-null, so only a package the engine picks
BECAUSE of the combat controller is ever withheld (alias and NPC sources alike); (c) `[CombatSubstrate]
bSubstrateOverrideDeny` (default 1) installed the seat. A REAL holder, the anchor and every other actor get the
engine's answer; a client's 0x49 offer is the selector's own pick and stays in charge. Slot 0x49 (ch.9) cannot express
this deny: it is consulted before the swap. Each denied package is logged once per window (`combat-override package
<pkg> DENIED -- pre-substrate package was 0x<prev>`, `<prev>` = the package recorded just before the entry), and the close line
says whether that package was still running. Not seated, by reasoning: AE 40079 (runs the override only while `+0x139`
reads 0) and AE 39360 (the flee answer: the override package, else slot 0xDD InitiateFlee).
**S2b is BUILT but OFF** (`[CombatSubstrate] bSubstrateBitReassert`, default 0): writers of `+0x139` remain after the
deny -- `UpdateIgnoringCombat` from a package (re)start (AE 39434; seen once on Auri's own package in the 10-19 log) and
from the procedure-tree node begin visitor (AE 29290) of ANY package. With the switch on, each reset the serve pass
sees while held is written back to 1 and logged, until 15 s after the open. It is NOT enabled by this amendment: it
switches on only after P6 passes and marth gives the go, as the flag-hold approval above requires. A failed row of the
override seat REFUSES the substrate (as the music, bark and aggressor rows do); `bSubstrateOverrideDeny=0` is the one
by-name hole (logged per OPEN). On a real-combat DROP of a holder whose window denied a swap, the package is re-picked
once (`EvaluatePackage(false, false)`, after the bit is restored) so the real fight gets the engine's own
combat-override pick (condition 5).

**ADOPTED 2026-10-19 by marth (ruling, verbatim, on MFO never doing an engine action itself, MoveTo included:
*"Remember we are porting everything to harbinger, so having MFO do something will just need redoing later."*,
marth 2026-10-19). The eleventh legal action (ABI v28, `core/Place.cpp`): (k) PLACE AN ACTOR -- ONE engine move,
`TESObjectREFR::MoveTo_Impl`, for the actor, destination, offset / point and heading the client declared.** It is
not (c): (c) is an animation-graph-sized promote at a claim's Engage / Release, and a placement relocates an
actor between cells, possibly one nobody has loaded, with no claim at all. So it is written here instead of being
filed under (c) quietly. It is legal only while ALL of these hold:
1. **One call, the engine's own, on the game thread.** `MoveTo_Impl` (AE id 56626 / SE 56227 / 1.7.104 0xA5D370,
   verified row `Place.TESObjectREFR.MoveTo`), the body Papyrus `ObjectReference.MoveTo`'s queued task runs, called
   once per request from `apmf::mainthread::Pump`. For a Character it releases furniture (`StopInteractingQuick`) and
   relocates the actor; Harbinger adds nothing before or after it but reads.
2. **Declared, never chosen.** The destination (a reference, or an interior cell), the offset or point and the yaw
   are the client's. Harbinger picks no spot, adjusts no point and retries nothing.
3. **One-shot, never a claim, never sustained.** No facet is held, nothing is switched on, nothing is re-asserted.
   What the actor does at the new spot is his own package's (or the client's own ch.19 / ch.1 claim's) business.
4. **It yields to another client's movement.** Refused when another client's (or an unnameable) winning ch.19 travel
   or ch.1 movement block claim owns the actor.
5. **Reported honestly.** The position is read back: `Placed` only within 1 unit of the point; otherwise `Failed`,
   loudly. An INTERIOR destination whose read-back cell is not the destination cell is `Failed` too.
6. **Scope is closed by name.** Exactly 1.6.1170, 1.5.97 or 1.7.104, not VR, the self-check row verified, the player
   never placed. Any other engine move (a spot Harbinger chooses, a move on a timer, a sustained hold of position) is
   a new amendment, not a code change.

**PROPOSED 2026-11-11 under marth's mandate of 2026-11-10 for the missing action roads (*"Missing roads get designed
(engine actions in Harbinger, tier A, own branches incl. APMF repo; coordinator merges after review) or recorded as
proven limits"*; MFO `Docs/research/2026-11/iaus-sim-v2.md` section 26). ADOPTION IS marth's, at the merge of
`feat/combat-move`. The twelfth legal action (ABI v38, `core/CombatMove.cpp`): (l) START ONE COMBAT MOVE -- ONE
engine start-of-attack action, `TESActionData::Process`, for the actor and the move KIND (a bash, a power bash) the
client declared.** It is not (c): (c) is a promote at a claim's Engage / Release, and this is a one-shot with no
claim. It is not a selection in the sense #0 forbids either: Harbinger does not make the AI decide anything, it
performs, once, the one action the client named, by the road the engine's own Bash leaf uses. It is legal only while
ALL of these hold:
1. **One call, the engine's own, on the game thread.** The action data the engine's StartAttack builds (AE 49170 /
   SE 48139: priority 2, source = the actor, the Right Attack action form, the attack entry's animation event; rows
   `CombatMove.BGSActionData.Ctor`, `CombatMove.TESActionData` and `CombatMove.BGSDefaultObjectManager.GetSingleton`)
   and ONE `Process()` (vtable slot 5), called on the object itself and not through the engine thunk attack frameworks
   patch. The engine's own checks inside the action
   stand (stamina, the behaviour graph), and its post-action step, not Harbinger, sets the actor's attack data and
   attack state. Never a bare animation event: that plays a swing whose hit reads stale attack data.
2. **Declared, never chosen.** The client names the actor and the kind of move. The attack ENTRY of that kind is the
   actor base's own (highest attack chance among several). Harbinger picks no moment, no target and no direction: a
   named target is checked and measured, never aimed at.
3. **One-shot, never a claim, never sustained, never retried.** No facet is held, nothing is denied, nothing is
   re-sent. A sustained move (a block held for a window) is NOT this action: it needs its own amendment with the
   deny set that makes it complete (the actor's own offense leaves and the engine's own release for that window).
4. **The engine's own bash conditions first.** The test its Bash leaf makes (AE 0x6B90F0): no attack in progress,
   `IsAttackReady`, attacking not disabled. Plus loaded, alive, not in a kill move.
5. **It yields to every deny of that leaf and to the player's ranking.** Refused while a winning ch.7 claim denies
   Offense (whoever filed it) or a combat substrate holds the actor, and unless the calling client outranks the
   Engine source on the CombatAction facet.
6. **Reported honestly.** `Started` only when the actor's attack data reads back as the entry and its attack state
   as Bash; the engine's refusal and a read-back mismatch are `Failed`, loudly. Whether the swing hit is a separate
   bit, set by the hit event itself.
7. **Scope is closed by name.** Exactly 1.6.1170 or 1.5.97 (1.7.104 refused by name until its road is read), not VR,
   both rows verified, never the player. Any other action (an attack entry Harbinger chooses, a move on a timer, a
   block) is a new amendment, not a code change.

**(l) BLOCK AMENDMENT, ADOPTED 2026-11-12 at merge (marth: "Adopt all at merge"; it binds with (l) itself, which stays PROPOSED until its Q81 probe), first PROPOSED 2026-11-11 (MFO T2 batch M item 1; marth Q83 "build next", default Q-T2-1; ADOPTION IS
marth's, at the merge of `feat/melee-moves`). ABI v43, `core/CombatMoveBlock.cpp`.** Condition 3 above said a
sustained move needs its own amendment with the deny set that makes it complete. This is it, for ONE move, the block.
A HELD GUARD is legal only while ALL of these hold, on top of conditions 1, 2, 5 and 7:
1. **The engine's own two actions, nothing else.** Left Attack with no event named raises it (the engine's block
   wrapper, AE 44446 0x7F9770 with table index 3; the post-action step AE 39004 / SE 38048 sets the want-block state
   when the idle the engine picked is `blockStart`), Left Release lowers it (index 4, `blockStop`). Harbinger never
   writes the want-block state and never sends an animation event.
2. **A declared window, bounded.** The client names the seconds (clamped to `kCombatBlockMinS` .. `kCombatBlockMaxS`).
   The hold ends at the window by itself. Keeping a guard up is the client asking again, never Harbinger extending.
3. **The deny set is internal, fixed and stated.** For the window, and for the held actor only: his Offense leaves and
   the engine's Block and BlockAttack leaves fail at entry, by ch.7's ForceFail act()/pop() PAIR on ch.7's seats. No
   other leaf, no other actor, no claim on any facet. The hold is refused whole when that pair or those leaves did
   not install (`BlockHoldDenyArmed`). The open paths are row "31 block" of `Docs/DENY-COMPLETENESS-AUDIT.md`.
4. **Re-raise is enforcement of the declared window, visible, and rate-limited.** When the engine dropped the guard
   inside the window Harbinger sends Left Attack again, only when the actor could block (no attack, stagger, recoil
   or knock state; stamina above 0; hands that block), at most every `kCombatBlockReRaiseMs`. Every first re-raise
   and every refusal is logged and the record is flagged. A guard that cannot be kept ENDS the hold with its reason.
5. **Hands are tested before the action, every time.** Left Attack is a block only for blocking hands. With anything
   else in the left hand it is an attack or a cast, so it is never sent (`kCombatMoveWhy_NoBlockItem`), at the raise
   and at every re-raise.
6. **Reported honestly.** `Started` only when the want-block state reads back set. `Ended` always carries its why.

**(l) POWER ATTACK AMENDMENT, ADOPTED 2026-11-12 at merge (marth: "Adopt all at merge"; binds with (l) itself, PROPOSED until its Q81 probe), first PROPOSED 2026-11-11 (MFO T2 batch M item 2; marth Q82 "move to Harbinger", default
Q-T2-2; ADOPTION IS marth's, at the merge of `feat/melee-moves`). ABI v44, `core/CombatMove.cpp` `Run`.** A third move
KIND under (l): a right-hand power attack. Conditions 1 and 3 to 7 hold unchanged (the Right Attack action form with
an entry's event, one-shot, no claim, nothing denied, the engine's own conditions first, it yields, honest report,
closed scope). Condition 2 is restated for it, because an actor has SEVERAL power entries and the behaviour graph
accepts only the ones that fit what he holds:
- **Declared, never chosen, and the engine's own acceptance decides the entry.** The client names the actor and the
  kind. The candidates are the actor base's own entries the engine's attack start could draw for the right hand
  (Power set, Bash and the left-pool bit clear, attack chance above 0). They are offered in a FIXED order (descending
  attack chance, then the event name), at most `kCombatPowerMaxTries`, ONE `Process()` each, until the engine accepts
  one. That is the engine's own shape (StartAttack erases a pick its action refused and draws again, AE
  0x8A2CEA..0x8A2D53), with its random draw and its weight function removed. Harbinger adds no weighting, no
  direction and no weapon test of its own. An entry the engine refused is NOT retried and the request is never
  re-sent.
- **Read-back is the attack data being the accepted entry and the attack state Draw or Swing.** The hit is matched by
  kind: the PowerAttack flag without the Bash flag.
- **It never runs over a block hold.** Refused (`GuardHeld`) while Harbinger holds the actor's guard.

**ADOPTED 2026-11-12 (marth: "Adopt all at merge"; feat/aversion merged 1b1ef40), first PROPOSED 2026-11-11 (MFO class plan card H2, marth: *"a new intent, aversion ... The intent never invents a target
that is not already in the foe's group targets"*; ADOPTION IS marth's, at the merge of `feat/aversion`). The thirteenth
legal action (ABI v41, `core/Aversion.cpp`): (m) WEIGHT A CLAIMANT'S CANDIDACY IN ANOTHER ACTOR'S TARGET SELECTION --
for one scoring pass of the engine's standard selector, the claimed actor fails the engine's own admission, and the
engine's own scorer picks among the rest.** It is not (f): (f) answers the selection of the actor that holds the
claim with a declared target; this shapes the selection of an actor that holds NO claim, which is why it is written
here rather than done quietly. It is legal only while ALL of these hold:
1. **The engine picks, both times.** The first pass is the engine's, untouched. The second pass is the same scorer,
   called once more in the same call, with the claimant excluded through the engine's own skip (its validity gate
   answering false on 1.6.1170 / 1.7.104, its handle lookup resolving nothing on 1.5.97). Harbinger computes no score,
   ranks nobody and names nobody.
2. **Never the only candidate, never a lost one, never an invented one, never one the foe cannot act on.** When the
   second pass scored nobody (it answered nothing, or it fell back to its lost-target list), the first answer stands.
   A target outside the foe's group targets cannot be answered: only the scorer's own answer is ever used. And the
   scorer's answer is used only when it passes the SCORER'S OWN four penalty tests (review H2-1 of `0a052e1`: the
   scorer penalises, it does not skip): inside the foe's combat area (reach), reachable across cells (path), not
   dead / dying / essential-down (the `+0x4C8` vcall with edx = 0), not fleeing. Each is asked by calling the same
   engine function the scorer calls, with the scorer's arguments, each a VerifiedAddresses row and the proven E8
   target of its penalty site inside the scorer. An answer that fails one, or cannot be tested, is not answered:
   the first answer (the claimant) stands and the pass is logged and counted as kept. Rule 1 is unchanged by this:
   a pass / fail gate on the engine's own answer is not a score, a rank or a name.
3. **A weight in (0, 1), declared by the client, drawn per window.** Never 1 (that would be a deny of the foe's
   target, a cross-actor deny with holes), never 0. The draw is per {foe, claimant} per 6 s window, so the share of
   WINDOWS that say averted is the weight whatever the engine's re-score cadence is (principle 9). The share of TIME
   a foe spends off the claimant is not guaranteed to reach the weight (review H2-2): the selector's cached pick
   keeps the claimant 1 to 3 s into an averted window, an averted window keeps him when rule 2 leaves no usable
   alternative, and the scorer's +100 for the current target pulls either way. The weight is a declared tendency,
   never a floor and never a promise.
4. **Nothing is written.** Not the group's target list, not the selector's cache (the selector caches what its scorer
   answered, as always), not a detection or perception value, not an actor.
5. **It yields.** A ch.20 pin on the foe wins (it answers after this seat). The Engine source is ranked on the Target
   facet: the averted answer stands only while the claim outranks Engine. The Fixed selector is not seated.
6. **Scope is closed by name.** Exactly 1.6.1170, 1.5.97 or 1.7.104, not VR, eight address rows (seven on 1.5.97), the three seat sites' bytes and
   the seven fitness-test sites' bytes
   verified per runtime, all three seats or none, never the player as the claimant. A different shaping (a score
   bonus for somebody, a penalty by distance, hiding from a named foe) is a new amendment, not a code change.

**ADOPTED 2026-11-12 at merge (marth: "Adopt all at merge"), first PROPOSED 2026-11-11 (MFO T2 batch M item 5; the class plan's "strict class style ... would need a combat style slider
in harbinger", marth 2026-10-27 strict adherence with the tree ON; ADOPTION IS marth's, at the merge of
`feat/melee-moves`). The fourteenth legal action (ABI v45, `core/CombatStyle.cpp`): (n) ANSWER THE ENGINE'S READ OF AN
ACTOR'S COMBAT STYLE WITH THE STYLE THE CLIENT DECLARED.** It is a substitution at the source in the sense of #20
(the engine's own logic then produces the behaviour: its own chances, its own movement, its own equipment scoring),
on a data read instead of a decision seat. It is legal only while ALL of these hold:
1. **One read, the engine's own, and the engine's own override slot.** Actor::GetCombatStyle consults the reference's
   ExtraCombatStyle first. Seat B answers exactly there, so a claimed style has the standing the engine gives its own
   per-reference override and the package and base styles are consulted exactly as the engine would after a non-null
   override: not at all. Seat A answers the same function's result at the controller's one refresh point.
2. **Declared, never chosen.** The client names the style form and the scope. Harbinger picks no style, blends none,
   edits no field of one and creates no form.
3. **Nothing is written.** No ExtraCombatStyle is added, no base record or package is edited, `controller+0x38` is
   written only by the engine's own function. Release needs no restore. The one engine CALL Harbinger makes is
   CombatController::UpdateCombatStyle on the actor's own live controller, on the game thread, at engage, owner
   change, release and a rank change: the call Actor::SetCombatStyle's own tail makes.
   **An owed refresh is never dropped (2026-11-17, `fix/ch33-refresh-retry`).** A refresh that cannot run (the
   controller is INACTIVE, a Harbinger StopCombat is in flight, the actor is not loaded, dead or unresolved) stays
   owed and is tried again every frame for as long as the claim stands (a released claim: until it lands or the
   controller is gone). No timer gives up on a live claim. A live claim whose actor shows a controller this claim
   has not refreshed owes one too. Every attempt is the whole guarded call again (#4a: never while
   `combatops::Pending`, the actor held, the gates and the controller pointer read immediately before the call),
   and the controller's ADDRESS is the only thing read outside it. Field failure this closes: a controller ch.21
   built stayed INACTIVE past the claim going live, the one refresh returned without a line, and the follower
   fought the whole fight by the engine's style (MFO `_evidence/deck-run-1117d`).
4. **Two scopes, both stated.** Actor-wide (every reader), or the controller's cached copy alone
   (`kCombatStyle_EquipChoiceOnly`, the equipment choice). Nothing in between is offered.
5. **It yields to the player's ranking.** The style is answered only while the claim's client outranks the Engine
   source on the CombatAction facet, decided on the game thread at engage and every 5 s. A claim ranked below Engine
   answers nothing and says so.
6. **The seats are hot and stay passive.** One relaxed load while no claim stands. With claims: a bounded scan of a
   fixed table of atomics, no lock, no form lookup, no allocation, no log beyond one first-answer line per seat.
7. **Scope is closed by name.** Exactly 1.6.1170, 1.5.97 or 1.7.104, not VR, three address rows and the two sites'
   byte windows verified per runtime, both seats or neither, never the player. Shaping a single FIELD of a style (a
   per-field slider) is a new amendment, not a code change.
#17a: these are the FIFTH and SIXTH call-site seats (after the equip sink, the torch seat, ch.18, ch.29 and beside
ch.32's three). The argument is #17a's own: the facet is "which combat style this actor reads", the engine decides
it in a non-virtual function (Actor::GetCombatStyle) with 27 direct callers and no virtual function between the
three sources and the answer, so no vtable seat can shape it; the two sites are single internal calls whose callee
has one caller (B) or whose caller is the one refresh point of the cache (A); every byte is re-read before the write.

**#20 — COMPOSED ANSWERS: APMF may answer the ENGINE'S OWN DECISION SEATS so the
AI decides what a claim asks for — and exactly ONE of those answers may skip the
chain.** (feat/ai-cast-seats-impl, 2026-09-05. This is the rule that lets ch.8b
work at all, and the rule that keeps it from becoming #0's forbidden "generate".)

**The mechanism.** A decision the engine makes is a PIPELINE of vfunc seats, each
reading inputs and producing an answer. APMF may sit in that pipeline and change
what a seat SEES, so the engine's own logic — its own thresholds, its own
animation, its own resource and LOS checks, its own interrupt handling — produces
the outcome the claim asked for. That is COMPOSITION, and it is categorically
different from generating behavior: no `EquipSpell`, no `CastSpell`, no
`CastSpellImmediate`, no anim-graph event, no state poke. The cast facet is the
worked example (`core/CastSeats.cpp` + `core/EquipGate.cpp`): five seats, and the
NPC's own AI performs a real animated cast at the claimed target.

**The exception, and its three conditions.** A seat is normally answered by
CHAINING (call the original first, then only ever flip its YES to NO — #17). A
seat may be answered FROM THE CLAIM WITHOUT CHAINING only when ALL THREE hold:
1. **The original is structurally un-redirectable.** Its inputs are not reachable
   through any interposable seat — it reads them directly out of an engine struct.
   (`CheckShouldEquip`'s Restore override calls the static `0x81f7c0`, which takes
   its target straight off the `CombatController` and has no caster object, hence
   no `GetMagicTarget` to redirect. Chaining is not a weaker answer there; it is
   NO answer, and it also short-circuits every downstream seat.)
2. **The forced answer is an ELIGIBILITY signal, not the act.** It says "this is
   allowed to be considered," never "do this." The engine still scores it, still
   applies its own slot/range/resource/blackboard gates, still runs its own leaf
   with its own animation, and is still free to choose otherwise.
   **FIRE ONCE IS A YES-to-NO ONLY (ABI v47, feat/cast-fire-once).** `kCastFlag_FireOnce` narrows the 0x06 answer of the claim
   that declared it and no other; a spent handle is never re-armed; no engine write, the cast in flight is never cut.
   **TWO MORE NO-to-YES ANSWERS (ABI v46, feat/seat-unseated-casters), each argued on the same three conditions.
   Both CHAIN FIRST and only replace the engine's NO, so they are narrower than the Restore answer.**
   *Row equip admission* (`core/EquipGate.cpp`, item 0x0F of Stagger / Disarm / TargetEffect / Paralyze): (1) the
   row condition is a static `(controller, item)` function (AE `0x820860` / `0x821F50` / `0x822AE0`) that takes its
   target off the CombatController and reads a cooldown map, a distance and the target's own acceptance of the
   effect: no caster object, nothing a seat can redirect to the claim's target. (2) the YES admits the item to the
   equip set; score, slot arbitration, the equip animation and the cast seats still decide. (3) scoped to the
   claim's driven form on its own hand on the 8 named vtables, ranked on the Cast facet, and it keeps two engine
   reasons it can read itself (fleeing, effect already on the claim's target).
   *Skill gate* (`core/CastClassify.cpp`, `CombatMagicItemSkillChecker` slot 1): (1) the visitor compares the actor's
   skill AV with the MGEF's minimum skill, both read directly; the only other way to change its answer is to write
   the actor's skill or the form. (2) the pass lets an item EXIST; classification, score, 0x0F and the cast seats
   still decide. (3) scoped to a live claim's driven form on that actor, RTTI-verified vtable, and withdrawn at
   0x0F when no claim drives the item (DENY-COMPLETENESS-AUDIT row 8b (i)).
3. **It is scoped to the exact {claim, actor, form, hand}** and to the specific
   vtables whose original IS the obstacle — verified at install, re-verified per
   call. Everything else on that same slot keeps chaining unconditionally.
**A NO WITHOUT ASKING (2026-12-22, `core/EquipGate.cpp` -> `handblock::SelectionDenied`).** The conditions above are
about a YES the engine did not give. A deny may answer NO before the original runs: the result is the one chaining and
then flipping gives, whatever the engine would have said. It must be the same reader, ranking and observe-only rule the
chained seats use, and where it stands down the original is asked as before.
If any condition fails, chain. A non-chaining answer that fails (2) is #0's
forbidden generate wearing a hook's clothing.

**Scope is the safety argument, not an afterthought.** Engine vfunc
implementations are widely SHARED: `GetMagicTarget`'s implementation is the base,
used by 13 of the 14 combat-caster vtables. An unscoped redirect there would aim
Stagger/Disarm/Offensive effects at the ally a heal claim named. So a composed
seat installs on the NARROWEST vtable set that carries the behavior — today the
Restore AND Offensive caster vtables, 2 of the 14 (`core/CastSeats.cpp:483-500`;
widened from Restore-alone in v0.9.2, because a claimed HOSTILE spell classifies
into the Offensive caster and a claim on it was otherwise inert) — AND re-tests the
claim per call. Two independent gates, either of which alone would suffice.
NARROWEST means narrowest that carries the behavior the claim needs, never
"whichever vtable we started on": widening is legitimate when a claim provably
cannot be served without it, and the per-call re-test is what makes each widening
safe. It is not a licence to install on the base.

**RELEASE ORDERING: the cleared claim is PUBLISHED BEFORE ANYTHING ELSE the
release does.** A composed seat runs on the combat thread and reads the RCU
snapshot; the instant the claim is gone from the published generation, every seat
chains again. So nothing a release does may become visible to those seats BEFORE
that publish. Concretely: `channel->Release` runs inside `ControlMap::Drain`,
while the removal is still only in the writer's PRIVATE working copy — so ch.8b's
proxy teardown (`castproxy::Unref`, which un-teaches a form the seats may still be
naming once its last claim's ref goes) is deferred exactly one main-thread hop through `apmf::mainthread::Post`,
which `Arbiter::OncePerFrame` pumps immediately AFTER `Drain()` returns, i.e.
strictly after `Publish()`. Any future release-time engine write inherits this:
publish first, mutate second.

**THE SCORE LIFT (ABI v22, 2026-10-12, weighting phase 1, marth D1/D5) is a composed answer that
CHAINS.** Where the engine decides by a SCORE (the combat inventory's `CalculateScore`, vfunc 0x0C), a
client's wish is enforced only by biasing that score. Both 0x0C seats (`core/AiCastSeats.cpp`) call the
original first and hand its number to `equippref::OnScore`, which returns it unchanged or LIFTED to
`best * (1 + kEquipPrefStepRel) + kEquipPrefStepAbs` (never lower than the engine's), where `best` is the
highest score the engine holds for another item in the same engine category list, items the actor's claims
lift at an equal or better rank excluded. It is #20's mechanism exactly: the engine still applies its own
range gate, order table and hand occupancy and is still free to choose otherwise. Four rules are part of it:
never lift an item the engine scored 0 or less, except an EXPLAINED zero (2026-10-27, marth: "any data-caused zero"):
a ch.8b claim's driven form whose engine score is exactly 0.0 and whose every row term the engine keyed in that call is 0 by
the spell's own data (`castclassify::ExplainZero`) OR made 0 by the combat style's multiplier for the item's category
(marth 2026-10-28: "we raise what the gambit asks for regardless of class"; class gating is MFO's gambit availability).
-1.0 "no row" never lifts, and a zero neither explains (range, resistance) is refused; never lift a weapon into a hand a live cast claim holds (D3);
never lift while the source answering beneath the seat outranks the claim (D5: the same priority sliders);
never a fixed additive constant (scores span 0.08 to 1320 across lists). The category list is read in place
on the rescore thread, guarded by static_asserts and a parentController identity check.

**A raw struct offset is permitted in a composed seat ONLY with a runtime identity
check.** #7 says never hand-write an offset. The aim-target override
(`CombatAimController+0x30`) is the one place ch.8b must, because the pinned
CommonLib has no `CombatProjectileAimController` class to reach through. It is
allowed because it carries THREE guards instead of the static_assert it cannot
have: its own INI kill-switch, an install-time RTTI derivation check, and a
per-call check that the object's vtable pointer EXACTLY equals the resolved
`VTABLE_CombatProjectileAimController`. Anything else is left untouched. Do not
copy the offset without copying all three guards.

**#20 and the carrier row (ABI v50, H-C1, 2026-11-30).** A claim with `kCastFlag_CarrierRow` drives a pool COPY of its
spell, and seat 0 answers the classification of THAT copy, for that actor, while that claim is live and outranks: every
effect is handed to the engine's own KEEP-BEST with the spell's one Script row, and the engine's keying is not asked
(`carrier-probes-re.md` 6.1 proves the visitor writes nothing else). Only the KEY is composed: KEEP-BEST still chooses the
kept effect, the Script item and caster are the engine's, and the cast is the engine's animated start. At 0x0F the
copy's Script item is admitted past the Script caster's shared timer and the foe tests (WHETHER and AT WHOM are the
claim's), never past fleeing, afford or an effect already on the claim's target. The seats read `CastSeatClaim::carrier`,
never the raw flag. A carrier copy no live outranking claim drives is never equipped (the carrier deny), and a carrier
copy whose item was built on a NATIVE row is refused with an ERROR, never run on the row the claim asked to avoid.

**#1 — APMF is the gatekeeper: BLOCK the foreign input, do not force the output.**
Once APMF owns a channel on an actor, nothing else reaches that facet except through
APMF. A channel's job is to block the competing input at its source — deny the
losing source — so nothing competes. It does NOT let a source produce a write and
then override it every frame, and it does NOT itself write the behavior. A per-tick
re-assert loop is a FAILED block, a symptom of not-blocking, NOT an acceptable
pattern (design.md §1a; marth 2026-09-02). `Channel::Tick` is empty by default for
exactly this reason — a real block does no per-tick work.

**#2 — A channel that still needs re-assert is a KNOWN-INCOMPLETE block; label it
so.** Where we have not yet blocked the AI's own write to a facet, a re-assert
stopgap is permitted BUT the channel must (a) override `Tick`, (b) say
"known-incomplete block, not a clean gate" in its module header, and (c) accept
that it can LOSE to an aggressive or package-locked source. The FIX is to block the
AI's write (gate the relevant part of the AI decision layer at the 0xAD hook for
the owned channel — skip/neutralize the write), NOT to keep overriding after the
fact. Deck-tested: true source-blocks (AV, casting selection) hold even on a
package-locked Cicero; the un-blocked channels (headtrack, crouch) get out-fought
by the package — because they are not blocking yet. Today only `Headtrack` (ch.5)
is known-incomplete. Never mislabel a re-assert as a clean gate. (ch.20 `TargetPin`, ABI v13, is a
SOURCE block, not a re-assert: it answers the engine's own target-selector seat, so the engine's pick
never reaches the controller -- #0 (f) condition 4. It is not on this list.)

**#3 — Never substitute the package — SCOPED to the movement-hijack channels.** A
channel that commandeers a facet BY DRIVING IT OVER A RUNNING PACKAGE (the movement
hijack: locomotion/facing) must leave the actor's current package current and
evaluating (design.md §5). Making another source the current package fires
`OnPackageEnd`/`OnPackageChange` and tears the preempted source down; truthful state
cannot save it. Those channels keep the package coherent; the arbiter logs PACKAGE
STABLE ~1/s so a regression is visible.

**THE ONE INTENTIONAL EXCEPTION — the 0x49 package-OFFER channel (design.md §5a).**
The `CheckForCurrentAliasPackage` (vfunc 0x49) offer channel deliberately REDIRECTS the
alias-tier package OFFER to a client's own package, so the engine then runs the CLIENT's
REAL package NATIVELY. This is a package-tier PROMOTE, not a movement hijack, and it is
allowed precisely because it costs exactly ONE `OnPackageChange` each way — the SAME
class of interruption as vanilla combat taking an NPC and handing it back, which every
follower already tolerates. It is bounded: engage only in a gambit-valid-and-live window,
relinquish cleanly so the framework package resumes, and touch NO alias/run-once state.
It is STRUCTURALLY BENEATH script-driven (PapyrusUtil) overrides — it cannot reach them
(#3a) — so it can never break a script-driven follower. (Movement-hijack channels still
obey the no-substitute rule above; the offer channel is the one facet where a promote is
the correct, bounded mechanism.)

**The offer also holds against the engine's SPECTATOR package (2026-10-12, ClickUp 86e3m5feu,
`core/SpectatorGate.cpp`).** The engine PUTS a runtime-created Spectator package on an
out-of-combat actor that perceives a fight (`Character::InitiateSpectator`, slot 0xDC); 0x49 is
never asked, so without a seat that package takes the facet from a standing offer (MFO's retreat,
field 1006d). Rules for that seat: (1) deny at slot 0xDC BEFORE the original runs, never at 0xDF
`PutCreatedPackage` (there the package is already allocated and owned by the call); (2) deny only
for an actor whose WINNING ch.9 claim names a package that resolves (exactly when 0x49 would
deliver it) AND whose client outranks the Engine on the Package facet (`core/Sources.h`); every
other call is forwarded untouched, and an Engine priority >= the claim's STANDS; (3) it is a deny
of one competing source, not an eviction: a Spectator package already running is not removed,
and nothing is undone on release (#5a).

**A client's offer HOLDS for as long as the client's claim stands; ch.19's cell legs included (marth
2026-10-20: "it would be mfo via harbinger. But yes, mfo claims need to hold for the duration of the mfo
event.").** Harbinger never drops a package offer that serves a standing client claim because a walk ended
or because the actor unloaded. Concretely, in `channels/Travel.cpp`: (1) a ch.19 leg to a CELL that arrives
(parent cell == destination) records `kLeg_Arrived` and KEEPS its internal ch.9 offer and package slot
(`HoldAtCell`); only the client's `Release` / `Repoint`, the actor's death or loss, or the cell ceasing to
resolve end it. Never move the cell arrival back into `EndLeg` (its offer release and ch.9's release nudge
are what pulled the Markarth followers straight back out of the inn, field 2026-10-20). (2) An UNLOADED
actor (no 3D) whose handle resolves and who is alive is NOT `kLeg_ActorGone`, on any leg: arrival is decided
from the parent cell BEFORE any 3D test, so an actor unloaded by the load door he crossed still arrives.
Never re-add an `Is3DLoaded()` end to `Poll`. (3) A held leg is re-pointed on a FRESH slot (new offer filed
first, held offer released in the same Drain), never in place: the held package is current in the engine's
DONE procedure and an evaluation that selects the same package does not restart it (disassembly note at
`HoldAtCell`), so an in-place re-point would leave the actor standing. (4) The hold is the travel package
itself, standing at its destination: one offer, one facet, no second package (composition, not
substitution). Reference legs still end and drop their offer on arrival. The ControlMap's own unload sweep
(`ControlMap::Drain`) releases claims only when the actor's HANDLE stops resolving (the reference left
memory or was deleted), never on a 3D unload. (5) Because the held internal offer was filed first at the client's basis, it OUTRANKS a later ch.9
offer from the same client at the same basis (ControlMap's tie keeps the earliest claim): a client that
wants its own package at the destination must release or re-point its ch.19 claim first.

**#3a — APMF is BENEATH script-driven package overrides; it uses ZERO Papyrus.** APMF
arbitrates the engine's NATIVE / alias tier (packages the engine itself selects, and the
alias-tier package offer at 0x49). A PapyrusUtil `AddPackageOverride` sits ABOVE that
tier: the script layer wins, and APMF neither sees nor touches it — so "never break a
custom follower" is AUTOMATIC for any script-driven follower. APMF calls no Papyrus
itself. **Never-break guardrails (all three hold for every control window):** (1) control
only in BOUNDED, gambit-valid-AND-live windows — never a standing hold; (2) RELINQUISH
cleanly so the framework's package resumes; (3) the offer path touches NO alias / run-once
state. **Supporting evidence (Tuxborn audit, 2026-09-02):** across all 1626 enabled mods,
Simple Follower Framework + every custom follower are alias-tier with ZERO PapyrusUtil
package overrides — so the alias-tier (0x49) mechanism covers every follower in that list,
and the beneath-script layering means even a hypothetical script-driven follower is safe by
construction.

**#3c — A CAST IS NEVER A PACKAGE; a `kIntent_Cast` claim is TTL-BOUNDED.**

> **AMENDED 2026-09-07 — read this before the body of the rule.** #3c was written for the
> 2026-09-04 mechanism and was never updated when that mechanism was replaced on
> 2026-09-05, so as written it contradicts `#0(d)` and `#20` in this same file and the
> shipped code. Three corrections, in force:
>
> 1. **"denies, never drives" and "the CLIENT executes its own animated cast" are
>    RETIRED.** A `kIntent_Cast` claim COMPOSES (#0 action (d), #20): APMF answers the
>    engine's own cast-decision seats (0x06/0x07/0x0A/0x0D on the Restore + Offensive
>    caster vtables -- ten caster types since 2026-10-05, feat/apmf-buff-summon-seats --
>    plus 0x0F) and the NPC's OWN AI selects, equips, charges, aims,
>    fires and channels the claimed spell. APMF still makes NO cast write of its own —
>    that part of the rule stands, and it is the part #0 is really about.
> 2. **The T1 cast-leaf deny is NOT part of this claim any more.** `kIntent_Cast` no
>    longer maps to `kCombatActionCat_Cast`, and the `ContextMagic` CreateContextNode
>    hooks are removed outright. Denying the cast leaves under a cast claim would silence
>    the claim's own delivery. Those leaves are still denied for `kIntent_CombatAction`,
>    a separate live intent.
> 3. **The TTL is a bounded FLOOR, not a hard expiry, once claim-renewal lands.** Sub-rule
>    (a) below says "a longer stream is a NEW bounded claim, never a re-assert of the same
>    one". That sentence is the written origin of a real field failure: the claim died at
>    6 s, the client had not yet re-requested, and foreign spells equipped and charged in
>    the 0.3-1.2 s gap, every 6 s (MFO `DIAG-2026-09-06-deny-heal-failures.md` RC2;
>    `DENY-COMPLETENESS-AUDIT.md` open gap 11; engineering principle 9, "a floor is safe,
>    an expiry is not"). The correction is that a RE-REQUEST for the same {actor, spell,
>    hand} RENEWS the deadline instead of racing it — which keeps everything sub-rule (a)
>    is actually protecting (a crashed or forgetful client still auto-releases at the
>    deadline; nothing becomes a standing hold; there is still no re-assert loop).
>    The renewal is **MERGED TO `main` 2026-09-07** (branch `fix/apmf-claim-renew-denyhand-spellsteer`), CI-green, NOT yet in a tagged release and NOT yet deck-run. This amendment is what licenses it: without
>    amending #3c first, the rules file forbade the fix. The gap remains live in every
>    TAGGED release (v0.9.2 and older), and it only closes in behaviour for a client that
>    RE-POINTS its claim rather than releasing and re-requesting.
>
> Everything below is the original 2026-09-04 text, kept because sub-rule (b)
> (`kCastFlag_FromPackage` reads, never runs) and the bounding discipline are unchanged.

The cast-execution facet (ch.8b, `channels/CastCompose.cpp`, ABI v5
`kIntent_Cast`) is the keystone's category correction (design.md §0/§3): a heal/ward/buff
the AI would not choose is a CAST facet, not a package facet. A `kIntent_Cast` claim does
EXACTLY what every other claim does — arbitrate + DENY — through the SAME three gates
cast-select already rides (0x0A CheckCast, 0x0F CheckShouldEquip via `Allowance::AllowedCast`;
the T1 cast leaves via `kCombatActionCat_Cast`), adding NO engine call. APMF makes NO cast
write for it (no `CastSpellImmediate`/`StartCast`/`InterruptCast`/`NotifyAnimationGraph`/
`EquipSpell`/`selectedSpells`) — the CLIENT executes its own animated cast; APMF only keeps
the AI's competing cast/re-arm out of the way and never touches movement (design.md §3.7).
Two hard sub-rules: (a) **the claim is ALWAYS bounded** — `expiresMs` is set on engage
(default 4 s, clamped to 15 s) and the `ControlMap` Drain TTL pass AUTO-RELEASES it at
expiry; this is a release, the OPPOSITE of a re-assert (#1), so a crashed/forgetful client
can never leave a standing cast hold. A longer stream is a NEW bounded claim, never a
re-assert of the same one. (b) **`kCastFlag_FromPackage` reads, never runs** — APMF extracts
ONLY spell+target out of the handed package and NEVER offers/installs/evaluates/runs it
(`PackageGate`'s 0x49 thunk reads only `kIntent_OfferPackage`, so a cast claim is invisible
to it by construction). If the pinned CommonLib cannot cleanly read the package data, the
extraction REFUSES (never a package run) and the client passes the spell directly (design.md
§5.1/§6). The one intentional package-tier path stays #3's 0x49 offer, for REAL native
packages only — a cast never touches it.

## Threading

**#4 — The control map's WRITE side is main-thread-only state; the READ side is an
RCU snapshot readable from any thread.** `ControlMap`'s working map, `m_index`, and
every channel's engine mutation + per-NPC state map are mutated ONLY on the WRITER
thread — in `Drain()` (applying enqueued ops), `ReleaseAll()`, `Clear()`, and every
channel's `Engage`/`OnOwnerChanged`/`Release`; the input sink
(`BSInputDeviceManager`), the PlayerCharacter `0xAD` seat, and the SKSE revert/
preload callbacks all dispatch there and are serial (confirmed the same MAIN thread
by the `[threadcheck]` evidence — see #12). Do NOT mutate the map from any other
thread. The ONLY shared-with-workers state is the request `m_queue` (guarded by
`m_qmx`) and the atomic handle counter. The per-NPC hot path (`OnActorUpdate`) is
NOT confined to the writer thread (field-proven — #12) and READS a published,
immutable RCU snapshot with no lock, one sanctioned per-entry exception aside — see
#12/#13.

**#4a — Harbinger frees or mutates an actor's COMBAT state only where the engine does, and never from a combat job
(stability audit H1, 2026-11-16; rebuilt for v0.20.5 the same day; APMF-B26 closed as far as the engine closes it).** The pump (Arbiter::OncePerFrame) is NOT quiescent against the NPC updates: the
frame job graph is kicked before the player update (Main::Update AE `0x64613A` / `0x64613F`, SetEvent), the
"Actor update" list (every high NPC's Actor::Update, the Character 0xAD seat) runs beside it, and the player update
signals its mid-point event (AE `0x7330E7` -> `0x733D10`) before the pump runs, so "Combat and magic" (every combat
member's UpdateCombat, the 0xE4 layers and every combat seat) may run while it does. So:
- **NO CONTROLLER TEARDOWN FROM A COMBAT JOB (v0.20.5, the 0.20.4 field hang).** Harbinger never calls
  `Actor::StopCombat`, and never frees or replaces a `CombatController` any other way, from code that runs on a
  combat job: a `Character::UpdateCombat` (0xE4) layer, a behaviour-tree node, a target selector, a caster or
  inventory seat, a combat area update, or anything else under the "Combat and magic" job list. The engine does not
  do it either: a fight that ends inside UpdateCombat only POSTS task-queue message 0x2B (the tail, AE `0x6B7073` ->
  sender 36960 `0x656530`) and the engine runs StopCombat later, where it drains that queue (the "Post process" job
  while the game runs, Main::Update while it is paused). 0.20.4 drained its StopCombat queue in the outermost 0xE4
  layer and the Deck hung at the first combat frame after a load (2026-11-16); its claim that the engine frees
  controllers inside UpdateCombat was wrong (`Docs/research/stopcombat-engine-road-re.md`).
- `Actor::StopCombat` (frees the controller inline, no lock) is NEVER called from a Harbinger main-thread pass
  either: it goes through `core/CombatOps.h`, which POSTS the engine's own message 0x2B through the engine's own
  sender (row `CombatOps.TaskQueue.QueueStopCombat`), so the ENGINE runs it at its own drain, with its own timing.
  Main calls StopCombat itself only inside a save (the flush + SyncScope: the graph is idle there). Poll answers
  each op from the controller's ADDRESS: gone or different = done; the same one after 1 s of game time = "not
  stopped" with an ERROR, and nothing is made on main. Anything that must follow the stop is the op's completion.
  Two flagged edges: (1) the sender's row refused at Install = the 0.20.3 road (StopCombat from the pump) for the
  session, an ERROR on every use, which RE-OPENS APMF-B26; (2) the engine runs the message on the posting thread
  when its queue flag is clear or the push is refused (AE `0x6596E2`): that one StopCombat is then made on main,
  reported with a WARNING (`How::kEngineAtPost`).
- `CombatGroup::RemoveTarget` (no lock of its own) is made under the group's WRITE lock, in the engine's own order
  (group, then the CombatManager's +0x18 lock), as the engine's group update erases a target.
- `Actor::StartCombat` stays on main: the engine serialises its whole body on a global spinlock (AE `0x6B6A85` ..
  `0x6B6D88`) and calls it from its AI jobs in parallel. A reference's cell move (the anchor's MoveTo) is main's.
  BUT that spinlock is taken only by StartCombat's own caller chain, and StopCombat takes none: on an actor already
  in combat StartCombat writes INTO the existing controller (AE `0x6B6D58` -> `0x559150` -> `0x83D2C0`). So a
  Harbinger StartCombat (ch.21 `Enter`, the substrate's `Enter`) WAITS, re-tried the next frame, while
  `combatops::Pending(actor)` (review F1 of 75e1f75).
- **NOTHING ON MAIN DEREFERENCES AN ACTOR'S CONTROLLER WHILE A HARBINGER STOP FOR THAT ACTOR IS PENDING OR RUNNING
  (review F1 of 75e1f75).** `combatops::Pending(id)` is true from the decision until Poll saw the controller gone
  (the engine frees it at its task-queue drain, on whichever thread runs that). Every Harbinger main-thread read THROUGH an actor's
  controller (its group, targets, members, `targetHandle`, `state`, `+0x42` / `+0x43`, `Actor::IsInCombat`, which
  reads `+0x43`) checks it first and skips that actor (or reads the pointer only: `combatops::InCombat`). The
  readers, 2026-11-16: `AnchorGuard.cpp` Treat / Sweep / GroupMembers; `CombatSubstrate.cpp` BystanderCensus (also
  skips a closing holder), PartyPoll (teammates and holders), DropSub's anchor removal, Serve's MOVE trace, AfterLoad;
  `CombatEntry.cpp` the hold Poll's controller probe and `ReadGroup` (StopCombatRanked joins a pending op first, F5);
  `CombatStyle.cpp` EngineRefresh; the main-thread `IsInCombat` calls (`CombatMove.cpp`, `CombatMoveBlock.cpp`,
  `Awareness.cpp`, `Travel.cpp`, `CombatApproach.cpp`). The save-path readers (`RestoreBeforeSave`'s music debt and
  anchor clean, ch.24's area restore) run after `FlushForSave`, where nothing is pending by construction; the 0xE4 /
  combat-thread readers run on the actor's own update, and the engine frees outside every combat job (its task-queue drain). Reading the controller POINTER (presence,
  identity compare) is allowed. A NEW main-thread reader through a controller must add the same skip.
- The P0 probe (`core/Hook.h`, `[overlap]` every 60 s) samples every one of these main-thread calls against the
  NPC 0xAD and 0xE4 counters, so the field shows what still runs beside them.
- Harbinger's main-thread READS of another actor's controller (the bystander census, the anchor guard's sweep,
  `HasController`) remain the class APMF-B26 accepted ONLY against the engine's own frees (on the actor's own update,
  and a script's / a kill's on any thread); against Harbinger's own StopCombat they are closed by the rule above.

**#5 — Release restores what engage changed.** Any channel that writes engine state
(AVs, the spell slot, weapon state, AI-driven flag) must capture the prior value at
engage and restore it in `Release`. `Arbiter::ReleaseAll` runs on disengage,
target-unload, and `kPreLoadGame` — never skip or reorder it, or the actor keeps the
mutated state across a save load.

**#5a — an ARBITRATION / DENY channel RELINQUISHES on release; it never "undoes" a
live engine decision.** An arbitration-only channel (ch.6 combat-target, ch.14
shout-power; and ch.8 casting, whose gates deny but whose channel still writes
nothing) wrote nothing to the engine (#0), so its `Release` has nothing to restore —
it just drops the claim record. And a DENY channel over a self-correcting engine
decision the AI keeps re-making (a combat target, once a real deny gate exists) must
NOT reverse that decision on release (no `StopCombat`): clients release such a claim
CONSTANTLY (a gambit yields, an expiry sweep, a target switch), so undoing on each
release would yank the actor out of an ongoing fight and flicker on a switch. Let the
engine keep the decision if it is still valid and end it for its own reasons otherwise
("commanding WHICH foe is ours; commanding THAT there is a foe is not"). This is #5's
counterpart: a channel that SET a stored prior value restores it (#5); an arbitration/
deny channel relinquishes.

## Version robustness

**#6 — Version-robust hooks only; VR-refused.** Hook VIRTUAL vtable indices
(`Actor::Update` `0xAD`), never non-virtual call-site offsets (that is the whole
reason `0xAD` is safe — design.md §3, §8). The engine's update runs before every step that reads, asks or arbitrates;
the ONE step in front of it (`BeforeEngineUpdate`, 2026-12-22) may only write an INPUT the engine reads inside that
same update (ch.3's sneak source). Install once, idempotent. VR is refused
at install: the `0xAD` index is unverified for VR (`REL::Module::IsVR()` guard),
and Address-Library IDs like `StartCombat` have no sourced VR id.

**#7 — Guard + log every struct-member write.** Struct offsets
(`AIProcess.currentPackage`, `selectedSpells[]`, `movementController`,
`combatController`, `caster->currentSpell`) are more version-sensitive than vtable
indices. Reach them through CommonLib accessors and null-check the accessor before
writing. Rely on CommonLib's build-time `static_assert`s; never hand-write an
offset.

**#8 — Pinned CommonLib API surface (colorglass rev).** The probe confirmed this
rev does NOT bind some functions the design references:
- `Actor::StartCombat` — not bound. **APMF does NOT call it (#0 — that is behavior; it
  is the CLIENT's job).** Recorded as a fact only: its REAL signature is
  `bool(RE::Actor*, RE::Actor*, void*)` — THREE args (a 2-arg wrapper faults inside the
  engine, reading the 3rd param from a garbage register -> a hard AV; that CTD is why
  ch.6 is now arbitration-only). A client that initiates/commands a combat target does
  so itself (e.g. MFO's own `currentCombatTarget` compare-and-write + its StartCombat).
- `Actor::SetCurrentSpell` — not bound (only a no-op `SetCurrentSpellImpl`); a CLIENT
  that owns cast selection writes `selectedSpells[slot]`/`caster->currentSpell` itself.
  APMF's ch.8 does NOT write it (#0) — it denies every other spell at the two gates instead
  (`CastGate.cpp:124`, `EquipGate.cpp`; "arbitration-only" here was corrected 2026-09-07). Engine fact (deck-confirmed, useful to
  the client): writing `selectedSpells[slot]` + `caster->currentSpell` directly (guarded)
  makes the AI KEEP that selection and cast it as its own decision — the client's path
  to a real animated cast; APMF just arbitrates the facet.
- Use `actor->AsActorState()` for attack/weapon/block state, not raw members.
- `MovementControllerNPC` exposes NO named AI-driven setter in this rev — only
  unnamed `Unk_0C/0D` void(void) vfuncs (calling them blind is the documented
  CTD roulette). Movement FULL block (ch.1) therefore uses the Address-Library-bound
  `SetDontMove` (`RELOCATION_ID(36490, 37489)`) to lock translation PLUS
  `KeepOffsetFromActor` (`RELOCATION_ID(36870, 37894)`) / `ClearKeepOffsetFromActor`
  (`RELOCATION_ID(36871, 37895)`) to null the move INTENT at the source — none is
  bound in CommonLib (CommonLibSSE-NG does not vendor `KeepOffsetFromActor`). The
  KeepOffset IDs are VERIFIED: cross-checked against shipping SKSE source with the
  identical signature that also reproduces the `SetDontMove` anchor verbatim, with
  zero conflicting values found — safe to ship.
- `Actor::StartCombat` — not bound; combat-target STEER (ch.6) uses
  `RELOCATION_ID(37608, 38561)`, signature `void(Actor*, Actor* target)`. VR-refused
  (SE/AE IDs). `StopCombat()` IS a bound vfunc (0xE5).
- Bound and callable directly (verified against the fork): `ActorEquipManager::
  GetSingleton/EquipObject/UnequipObject/EquipShout`, `Actor::GetEquippedObject(bool)`,
  `DrawWeaponMagicHands(bool)`, `PauseCurrentDialogue()`, `IsSneaking()`,
  `NotifyAnimationGraph(const BSFixedString&)`, `AIProcess::PlayIdle` /
  `SetHeadtrackTarget(Actor*, NiPoint3&)`.
- `Actor::StopCurrentDialogue` does not exist; the real vfunc is
  `PauseCurrentDialogue()` (0x4F). `SetDialogueWithPlayer` is
  `(bool, bool, TESTopicInfo*)`.
- `movementController` is a `BSTSmartPointer` — reach the raw pointer with
  `.get()`; `combatController` is a raw pointer.
Match this surface; do not assume an unbound function exists. Every name here was
verified against the pinned rev's headers via CI (never from memory).

## Build / registration

**#9 — Channels self-register; keep every source in the DLL target directly.**
`APMF_REGISTER_CHANNEL` relies on a file-scope static initializer running at load.
That happens ONLY because CMake GLOBs every `.cpp` directly into the plugin DLL
target — NOT via an intermediate static archive, which would strip unreferenced
initializers and make channels silently vanish. Never wrap `channels/` in a static
library. Registration order is load-order-undefined; never assume a channel index or
ordering.

**#10 — Adding a channel touches one file (+ maybe one appended enum value).** One
new `channels/*.cpp` that subclasses `Channel`, declares its `ServesIntent()`, and
ends with `APMF_REGISTER_CHANNEL`. No edit to CMake, the registry, the input layer,
or the arbiter. If the facet needs a NEW client intent, APPEND one value to the
`Intent` enum in `APMF_API.h` (that is the ONLY permitted edit outside the channel
file, and it is append-only — see #14). If a change would require editing the core
to add a facet, the abstraction is wrong — fix the abstraction, not the core.

## Coherence / eviction

**#11 — Momentary channels hold no state; `Release` is a no-op.** A one-shot with no
lasting authority (`Dialogue` pauses once; `Idle` fires one animation) does its work
in `Engage` and leaves `Release` empty — there is nothing to restore. It still holds
a claim in the control map until released (the tester's second press, release-all,
or the client's `Release`); that claim is inert. Do not make a momentary channel
override `Tick` or capture per-NPC state.

## Multi-NPC control map (Phase 1)

**#12 — RCU SNAPSHOT; single-writer, multi-reader.** [threadcheck] field evidence
(2026-09-02) proved the `0xAD` hook does NOT run on one serial thread: a `Character`
seat fired on a DIFFERENT worker thread than the `PlayerCharacter`/Drain seat. The
old "single-writer, unlocked-read" model that assumed one serial game thread for
BOTH sides was therefore FALSE and has been retired. What is still true, and is now
the load-bearing assumption instead:

- The WRITER side is single-threaded. `Drain()` (from the `PlayerCharacter` `0xAD`
  seat), `ReleaseAll()` (from `kPreLoadGame`), and `Clear()` (from `OnRevert`) all run
  on the same MAIN thread — this is exactly what `[threadcheck]` verifies: it records
  the `PlayerCharacter`/Drain seat's thread id once and would fire if a `Character`
  seat's thread ever matched it AND something else also mutated the map off that same
  thread; in practice only the per-NPC `Character` seats are parallelized across
  worker threads, never the writer path. A channel's OWN per-NPC state map is
  likewise writer-thread-only (`Engage`/`OnOwnerChanged`/`Release`).
- The READER side (`OnActorUpdate`, i.e. every `Character` `0xAD` seat) is NOT
  single-threaded, and is NOT assumed to be. It must never touch writer-thread state
  directly.
- Client API calls (`Request`/`Release`/`Repoint`) may arrive from a client's worker
  thread (MFO's BSJobs worker) — unchanged: they only ENQUEUE a small POD op under a
  brief lock on `ControlMap::m_queue`; they NEVER touch the map.

The fix is an RCU snapshot, not a hot-path lock: the writer keeps a private working
copy (`m_current`) built from the last published generation; `Drain()`/`ReleaseAll()`/
`Clear()` apply ops/the unload sweep/a wipe against that private copy and, ONLY if
something actually changed, atomically PUBLISH it —
`m_published.store(newSnapshot, memory_order_release)` — as a NEW immutable
`std::shared_ptr<const MapType>` generation (copy-on-CHANGE: a no-op frame allocates
nothing). Readers atomically LOAD a LOCAL `shared_ptr` copy of `m_published`
(`memory_order_acquire`, pairing with the writer's release) and read that frozen
generation lock-free: no torn reads, no UAF even if the writer publishes a newer
generation mid-call — the reader's local `shared_ptr` keeps its own generation alive
via refcount. `m_index` needs no snapshot wrapper (writer-thread-only, no reader ever
consults it) and stays a plain map. Handles are allocated with an atomic counter so
`Request()` returns synchronously before its op is drained; ops are FIFO so a
`Release` enqueued right after its `Request` is applied after it.

Per-entry mutation: every `NpcCtl` field is READ-ONLY to readers once published, with
ONE sanctioned exception — `obsTick` (the per-tick observability counter) is a
`mutable std::atomic<uint64_t>` (relaxed) so `OnActorUpdate` can `fetch_add` it
through the `const NpcCtl&` a snapshot lookup hands back, without breaking the
"snapshot is otherwise immutable" guarantee. No other field may ever be
reader-mutated — a future channel's `Tick()` must not write anything else in
`NpcCtl`/`ChannelCtl`/`Claim`; if it needs live per-claim data, give it the same
atomic treatment, don't reach into the map raw.

Lock-freedom of `std::atomic<std::shared_ptr<const MapType>>` is NOT assumed — it is
disclosed once at hook install (`Hook::Install`, via
`ControlMap::SnapshotIsLockFree()`). Not-lock-free (spinlock-backed, plausible on
MSVC) is ACCEPTABLE: the control map holds only a handful of controlled NPCs, so the
critical section is a pointer copy, not a hot loop — but it must show up in the log,
never be assumed silently.

Break any of this — mutate the published snapshot in place from a reader, mutate
`m_current`/`m_index` off the writer thread, or reader-mutate any `NpcCtl` field
besides `obsTick` — and you get a data race across hundreds of NPCs.

**#13 — An uncontrolled NPC pays near-zero.** `OnActorUpdate` runs for EVERY NPC
every frame, on whatever thread the engine schedules it on (#12). It must do at
most: a relaxed `m_anyControlled` check (no atomic `shared_ptr` traffic at all while
nothing is controlled), then one acquire-load of the published snapshot + ONE hash
lookup that misses — no allocation, no iteration over all NPCs, nothing else. Only a
CONTROLLED NPC runs its channels' `Tick` (and most channels no-op there — a clean
block does no per-tick work, #1). Never scan all NPCs, never allocate on the hot
path. The liveness sweep and queue drain run once per frame over the SMALL control
map (the writer's private working copy), never over all actors, and publish a new
snapshot only when something changed.

## API contract

**#14 — `APMF_API.h` is a frozen, APPEND-ONLY C-ABI contract.** `APMF_API.h` is the
ONLY file a client shares with APMF; a client (MFO) and APMF compile as SEPARATELY
built DLLs and interact ONLY through it at runtime. So the surface is C-ABI: a POD
struct of function pointers (`APMF_API_v1`) with POD args only (`RE::FormID`, the
plain `Intent` enum, floats) — NO C++ class, NO STL, NO vtable crosses the boundary.
Once shipped, NEVER change or reorder an existing field, `Intent` value, or
function-pointer slot; only APPEND (new `Intent` values at the end, new fields at the
END of a struct, bump `kABIVersion`). A client built against v1 must keep working
against every later APMF (same discipline MFO applies to `MEO_API.h`). The interface
is handed over by the exported query function `APMF_GetInterface` (chosen over the
SKSE-messaging handshake: synchronous, no message-ordering/routing subtlety). APMF
holds ZERO client-specific code — delete every client and APMF loses zero lines; the
header + the query function are the ONLY seam. NO EXCEPTION MAY CROSS THE BOUNDARY:
each exported body (`APMF_Request`/`APMF_RequestEx`/`APMF_Release`/`APMF_GetInterface`)
is wrapped in a `try { … } catch (...)` returning `kInvalidHandle`/void/`nullptr` — a
throw (bad_alloc from the queue, an spdlog throw) unwinding across the client's
separately compiled DLL is UB. A swallowed throw degrades to "no control taken",
never a crash.

**#14b — WHEN `kABIVersion` BUMPS, and why a bump is expensive (practised rule,
written down 2026-09-07).** The header is the ONLY canonical statement of the current
number — read `kABIVersion` in `native/APMF_API.h`. **No other document may restate it**,
this rule included: four did, and by 2026-09-07 they had drifted to 2, 3, 3 and 4 while
the header had moved on. A restated version number is a copy that cannot be kept in sync.

- **A new struct or a new function-pointer slot ⇒ BUMP.** That is what `abiVersion >= N`
  guards: a client must be able to tell whether the slot it is about to call exists.
- **A new BIT in an already-frozen word ⇒ DO NOT BUMP.** `APMF_CastFlags`' stop-percent
  bits 8-15, `kCastFlag_DualCast` and `kCastFlag_DenyHandOnly` all added meaning to a
  field that already shipped, at the same offset, with the same size. An older APMF
  reads the bit as 0 and behaves exactly as it did before — the degrade is automatic
  and correct, and no version test could improve on it.
- **The exception: a bit whose silent ignore IS the failure.** The ch.19 gait bits
  (`kTravel_SpeedSet` + speed, 2026-09-24) are new bits in the frozen `ival` word, but an
  older APMF ignoring them walks the actor at the wrong speed with no refusal and no log,
  which is a masked failure (CLAUDE.md principle 7), not a correct degrade. Such a bit
  rides a bump that exists anyway (here v12, for `GetTravelLegState`) and its doc tells
  the client to gate it on `abiVersion`. Never bump for such a bit alone without asking
  whether the degrade is really wrong. **The one bump made for a bit alone: v20,
  `kCastFlag_FloorSpellsOnly` (2026-10-06).** The question was asked and the answer is yes:
  the v19 build carrying the hand-claim block ignores the bit and keeps a melee follower's
  floored hand disarmed, silently, and a client cannot tell that v19 from an earlier one.
  MFO requests its MINIMUM ABI (not `kABIVersion`), so the bump costs it nothing against an
  older APMF.dll.
- **Why the asymmetry matters HERE.** `APMF_GetInterface(v)` returns **nullptr** when
  `v > kABIVersion` (`core/ClientAPI.cpp:125-128`). MFO asks for its MINIMUM ABI
  (`kRequestAbi = 10`, `native/apmf/Bridge.cpp`) ONCE, with no downward retry: on null
  it logs "APMF refused ABI v{} (too old) -- owned-cast model OFF" and disables the
  whole owned-cast model. A client that asked for `kABIVersion` instead would turn its
  entire cast integration off against every older APMF.dll in the field, so a
  gratuitous bump is a cost to any such client. (Amended APMF-B67 F5: the older text
  said MFO calls `fn(kABIVersion)` and cited the dead `native/APMFBridge.cpp:398-403`.) Bump when a slot genuinely needs a version test; never
  as bookkeeping.
- **PROPAGATION.** The header is byte-shared. A change to it lands in MFO's
  `native/APMF_API.h` in the SAME deploy pair, and `md5sum` must match on both repos at
  every tag and every deck deploy — the header is the one file where "my branch is
  ahead" is a shipping bug, not a merge detail. Verify before tagging either side.

**#14a — ABI revisions use PREFIX EXTENSION; the param payload is POD, append-only,
and NEVER retained.** A new ABI revision (v2: `RequestEx` + `APMF_Param`; v3:
`Repoint`, which re-points an existing claim's param in place, same handle) adds a
struct `APMF_API_vN` whose LEADING members are byte-identical, in order, to
`APMF_API_v(N-1)`, then appends the new function-pointer slots. The SAME static
object is handed to every client: `APMF_GetInterface` returns the base type
(`APMF_API_v1*`); a newer client checks `p->abiVersion >= N` and reinterpret_casts up
to `APMF_API_vN`. Never edit a shipped `APMF_API_vN` struct — add the next one.
`APMF_Param` is a PLAIN POD struct (`form`/`fval`/`ival`), never a class/STL/pointer-
to-owned-memory; it too is append-only (new fields at the END, so a v1-era caller's
zero-init reads them as 0). An ALL-ZERO param (`{}`), and the `Request`/no-param path,
means "channel default" — cast-select falls back to Firebolt, combat-target to the
player — so v1 behavior is preserved exactly. The `const APMF_Param*` a client passes
to `RequestEx` is READ AND COPIED synchronously inside the call (into the queued POD
op); APMF NEVER retains the client pointer, so a client stack temporary is safe.

## Persistence

**#15 — Persisted AV overrides are CO-SAVED; never stranded.** The AV channels
(Attribute/Speed/Detection) mutate dynamic ActorValues that persist in the `.ess`. A
RAM-only "prior value" would be STRANDED if the player saves while engaged and
reloads (after a load the live control map is empty, so a plain Release restores
nothing — MFO's "fix-forward never cleans old saves" class). So EVERY persisted-AV
write goes through the co-saved ledger `core/AvLedger` (`av::Override`/`av::Restore`),
NOT raw `SetActorValue`. The ledger records `(FormID, AV) -> captured prior value`
and is co-saved via SKSE serialization (unique ID `'APMF'`, record `'AVOV'`): `OnSave`
writes it, `OnLoad` reads it into a pending set (`ResolveFormID` for load-order
remap), `kPostLoadGame` restores each AV regardless of live engaged-state and clears,
`OnRevert` wipes ledger + control map (no restore — actors are being replaced). Any
NEW channel that writes a persisted actor value MUST route it through the ledger.

RECORD VERSIONING — a reader per version, KEPT FOREVER. The `'AVOV'` record carries
`kRecordVersion`; `Load(intf, version)` branches on it. NEVER change a record's byte
layout under an existing version number — bump `kRecordVersion` and add a reader
branch, or an old save's entries misalign (e.g. reading a 12-byte v1 entry as a
16-byte v2 entry consumes the next entry's FormID as `applied` → every override
stranded). Shipped layouts:
- **v1** (12 B/entry): `{FormID, ActorValue, prev}` — restored UNCONDITIONALLY (no
  `applied`; the clobber guard cannot apply — v1's original semantics).
- **v2** (16 B/entry): `{FormID, ActorValue, prev, applied}` — clobber-guarded.
`OnSave` always writes the current version; a `version > kRecordVersion` record is
skipped (a downgrade cannot read a future layout).

**SECOND RECORD, added 2026-09-23 (ABI v11): `'XMRK'`, the APMF MARKER LEDGER**
(`core/PositionCast.{h,cpp}`). Same unique ID `'APMF'`; `plugin.cpp` `OnLoad` dispatches by
record type, so each record keeps its own version line and neither layout touches the other.
- **v1** (16 B/entry): `u32 count`, then `count x {u32 formID, f32 x, f32 y, f32 z}` -- every
  XMarker APMF placed and has not deleted (a stale handle keeps its entry).
Same rules as `'AVOV'`: a reader per version forever, a newer record skipped and logged, no
layout change under an existing number. Timeline: revert callback clears the ledger; load
callback reads the record (no ref lookups there); kPostLoadGame POSTS the sweep, and the first
main-thread pump after the load deletes each recorded marker
that passes ALL THREE PROOFS (0xFF FormID resolves, XMarker base, recorded position within
1u, not already deleted), FORGETS any that fails one (never touched), and CARRIES any not in
memory to later loads (cap 64). A save without the record (0.9.7 and older) sweeps nothing.

CLOBBER GUARD: the ledger stores both the captured `prev` AND the value we `applied`;
Restore/ApplyPending write `prev` back ONLY when the AV still equals `applied`. If a
quest or another mod changed the AV while our override was live, the newer value
wins and we just drop our stale record — APMF never silently overwrites another
author's write. ONE-CHANNEL-PER-AV assumption: the ledger keys by `(FormID, AV)`, so
at most one APMF channel may own a given AV on a given actor (true today: the three
AV channels own disjoint AVs). Sharing an AV would need per-AV refcounting.

SAVE-SAFETY BOUNDARY: only the AV channels are co-saved and therefore save-safe.
Transient facets (weapon draw, sneak, dialogue, idle, headtrack, combat-target) are
self-correcting and need no co-save. **Equipment (ch.15) is the exception that
matters: it mutates PERSISTED inventory (unequip) but its re-equip pointer is
RAM-only (NOT co-saved).** So a client must NOT hold an equipment claim across a
save — it self-heals (item stays in inventory, the AI re-equips), but APMF does not
restore it. Do not add a persisted-state channel without either co-saving it or
documenting the same boundary.

**#19 — A RUNTIME-MINTED FORM MUST NEVER BE REACHABLE FROM A SAVE, AND MUST DROP
ITS BORROWED POINTERS BEFORE A LOAD.** The cast drive mints delivery-flip proxy
`SpellItem`s through `IFormFactory` (both directions since 2026-10-05: kSelf -> kTargetActor for an ally, and the
self-flip Aimed/Touch/TargetActor -> kSelf for a buff claimed at the caster itself) (`core/CastProxy.{h,cpp}` -- renamed from
`CastExecutor` when the forced drive was retired; the pool outlived the drive as the
field-proven ally road -- CORRECTED 2026-10-06, APMF-B62: the old reason "the `FindTargets`
Self branch always lands on the caster" is false, that branch takes `desiredTarget`, which
seat 0x0A feeds).
These are dynamic `0xFF` forms: they do NOT survive a load, and the engine purges
them on the way in. Two rules follow, both learned the expensive way (MFO's
`native/Actuation_Direct.cpp` paid for the second one first):
- **Never let one be captured into the `.ess`.** A proxy is `AddSpell`'d to the
  caster only so the AI's own equip selector can choose it (and so the
  `CombatInventory` rebuild makes an item for it), and a save taken while it is known
  would persist a reference to a form that will not exist on the next load. So the
  transient is un-taught when the LAST claim naming it releases (`castproxy::Unref`,
  the single choke point; ref-counted per (owner, spell, hand) since 2026-10-05) and swept at every save.
  **WHERE THE SWEEP RUNS (corrected 2026-11-15, the Save373 crash; this rule used to say "from
  `OnSave` BEFORE any record is written", which was false).** SKSE64 calls a plugin's co-save
  callback from its Papyrus global-data hook (`Hooks_Papyrus.cpp` `SaveGlobalData_Hook`), AFTER the
  engine has written every actor record. The only seat before the write is the `kSaveGame`
  MESSAGE (`Hooks_SaveLoad.cpp` `SaveGame_Hook`: `Dispatch_Message`, then the original). So:
  - `castproxy::PreSaveSweep` runs synchronously in `plugin.cpp`'s `kSaveGame` case. For the
    process-list actors + slot owners (every actor of the four process lists, the player, and
    every actor that owns or earlier this session owned a pool slot, looked up by id because a
    follower with no AI process is in no list), against every minted pool form (live or
    freed slot), it clears the selected-spell slots, the selected power, the spell list, each
    caster's current spell, the process's equipped list and both hand slots: the engine's
    `DeselectSpell` + `RemoveSpell` first, then a re-read and a direct member write for what they
    left. (Disassembly, all three builds, `core/CastProxy.cpp`: `DeselectSpell` clears a hand
    only when `selectedSpells[i]` is the spell AND `AIProcess::equippedForms` has an entry for
    it; `RemoveSpell` deselects only when the spell is in `addedSpells`.) A direct repair is a
    WARN line. A caster that is still MID-CAST on a pool form (`state != kNone`) is never
    bare-nulled: the sweep calls `MagicCaster::InterruptCast(false)` (33630 / 34408, the verified
    row `PositionCast.InterruptCast`; it nulls `currentSpell` itself), and if that row refused
    the caster is left whole and an ERROR says the save will hold the form.
  - **WHO IS NOT COVERED (said, not hidden).** An actor outside the four process lists that
    never owned a pool slot is not swept and not checked: for example an ally that received a
    proxied buff and then left the lists with the effect still on it. The log lines name the
    covered set; `CLEAN` is a statement about that set only.
  - **Active effects are part of the rule.** An effect whose `spell` is a pool form (a proxied
    buff on an ally, a self-flip buff on the caster, also after its slot was freed) is keyed to
    the REAL source spell for the length of the save. The save writes the spell's form id and
    the index of the effect's `Effect*` in that spell (AE 0x5AD5A0); a proxy shares its
    source's `Effect*` in the source's order, so the saved effect is the source spell's and
    loads as that. `castproxy::SaveWrittenCheck` keys it back to the proxy once the record is
    written (the seats' "already applied" bound reads the proxy). No exception to #19 is left
    for effects. An effect whose `Effect*` belongs to no spell its form mirrored this session
    is an ERROR line and stays (not seen).
  - `castproxy::SaveWrittenCheck` runs in the co-save callback as the SECOND CHECK: it counts
    what the records just captured (same actor set) and WARNs `THE .ESS MAY ALREADY HOLD IT` if
    that is anything; with nothing found it logs `CLEAN for those`. An SKSE build that never sends `kSaveGame`
    gets a late sweep and that WARN at every save.
  - The sweep must be UNDONE for claims still live: the `kSaveGame` case posts
    `castproxy::ReteachLive` to the next Pump, after the save call has returned, or a
    Repoint-heartbeated claim keeps an un-taught (unselectable) proxy for its whole life.
  **LOAD-SIDE REPAIR (2026-11-15).** A save written before this fix can name a runtime form in
  a hand, a selected slot, a spell list or a caster. On load the engine resolves that id to
  whatever form holds it at that moment (`MagicCaster::LoadGame` AE 0x5BE9F0: lookup, then
  `RTDynamicCast`); when that form is destroyed, the actor keeps a pointer to freed memory
  (Save373: Auri's left hand, read by Immersive Equipment Displays 0.8 s after the load).
  `castproxy::RepairAfterLoad` runs synchronously in `kPostLoadGame` (before the first frame;
  the Save373 reader ran from the main loop) and once more on the first pump. It tests every
  such pointer without trusting it: a guarded read of the 4 bytes where the id would be, then
  "does the form map hold THIS pointer under that id" (`TESForm`'s destructor, AE 0x1E2250 ->
  14627, erases its own map entry). A dead pointer is nulled / erased with a WARN line per
  actor. A pointer proven live is then checked for its FORM TYPE against the slot it sits in
  (the load resolves a saved 0xFF id to whatever form carries it, e.g. a placed reference, and
  a freed address can be reused by a new form): hands and the equipped list take the
  equippable types (WEAP, ARMO, LIGH, SPEL, SCRL, SHOU, ALCH, INGR, AMMO), selected slots and
  casters the MagicItem types (ENCH, SPEL, SCRL, ALCH, INGR), the spell list SPEL / SCRL, the
  selected power SPEL / SHOU. A live form of any other type is cleared like a dead one, in the
  same WARN line. The load repair makes NO engine call on a pointer it clears: `InterruptCast`
  reads through the spell (its finish function, AE 34435, calls the spell's vtable), so a
  caster found mid-cast on a dead spell gets its pointer nulled and its cast state left, and
  the line says so. A LIVE 0xFF form in a slot is left alone (it can be another mod's persisted form) and
  its actor is re-checked on every pump until the form leaves the slot or dies, with no expiry.
  A dead `spell` in an active effect is reported (ERROR) by the two load passes and NOT
  repaired: its `Effect*` died with it. The per-pump watch does not walk effects (it would
  repeat that ERROR on every pump). Exactly 1.6.1170 / 1.5.97 / 1.7.104, else refused with one line.
  **Acceptance (offline).** Take a save with a live proxy claim. `APMF.log` must show
  `[castproxy] save sweep (kSaveGame ...)` with the pool form ids, then `save check ... CLEAN`.
  Then run `tools/esscheck.py <save.ess> <ids>`: it searches every change form of the `.ess` (decompressed) for the 3-byte RefID of each id
  (`0x80 | bits 16-21`, bits 8-15, bits 0-7): no change form may hold it. Deck Save40 fails this
  check for 0xFF001F66 (the owner's spell list) and Save373 for 0xFF00081F (Auri: hand,
  equipped list, two more; Sven and one more actor: active effects).
- **Clear borrowed pointers before the purge.** The proxy shares the SOURCE spell's
  `Effect*` objects BY POINTER (that is the whole point — same effects, flipped
  delivery). If the dead proxy still holds them at load time, the purge frees a
  LIVE spell's effect array through it. So `castexec::ResetAll` clears each form's
  `effects` FIRST, then nulls the slot, and it runs on BOTH the revert callback and
  kPreLoadGame. (`castexec::ResetAll` is now `castproxy::ResetAll`.) This is also what stops the fixed-size proxy pool from staying
  permanently occupied by a stale owner across a revert (`ControlMap::Clear()`
  deliberately does not call `channel->Release`, so nothing else would reset it).
- **Un-teach before the purge (APMF-B48, stability H2, 2026-11-16).** At kPreLoadGame `ReleaseAll`'s proxy Unrefs
  are only POSTED and the Discard drops them, and `ResetAll` makes no engine call, so a proxy still taught when
  the load began stayed in a persistent follower's spell list (one outside the next world's process lists: the
  load repair cannot tell a reused address from a live spell there). `castproxy::PreLoadUnteach` runs in the
  kPreLoadGame case right after `ReleaseAll` and BEFORE `ResetAll`, on the save sweep's actor set (the process
  lists, the player, every current and earlier slot owner): DeselectSpell + RemoveSpell, a re-read, the direct
  write for what the engine left. The revert callback does not run it (it makes no engine call by design; a load
  sends kPreLoadGame first, a new game does not, and is not covered by this pass).
Any future subsystem that mints a runtime form inherits both halves of this rule.

**THE SAVE-TIMING RULE (2026-11-15; every subsystem, not only forms).** SKSE64 sends the
`kSaveGame` MESSAGE synchronously BEFORE the engine writes any record
(`Hooks_SaveLoad.cpp` `SaveGame_Hook`), and runs a plugin's co-save SAVE CALLBACK from its Papyrus
global-data hook (`Hooks_Papyrus.cpp` `SaveGlobalData_Hook`), AFTER every change form is written.
So anything "swept" or "restored" in a co-save callback is already in the `.ess`: a sweep there
is always too late. Engine state that Harbinger wrote and that must not be saved is put back in
the `kSaveGame` case of `plugin.cpp`, and only there. FIRST in that case (2026-11-16, #4a):
`combatops::FlushForSave` answers every StopCombat still pending (posted to the engine and not yet run: made inline), and a
`combatops::SyncScope` covers the rest of the case, so a StopCombat a restore pass decides runs inline too (a
queued one would miss the write). The save call runs where the frame's job graph is idle (Main::Update AE
`0x645F3A` / `0x645F0E`, after every graph event is reset at `0x645EDE`, before the kick at `0x64613A`; a menu
save is paused); the P0 probe samples it. Today: ch.24
`combatapproach::RestoreBeforeSave` (the combat area's geometry), ch.27
`combatsubstrate::RestoreBeforeSave` (every open substrate is ended: no controller against the
anchor, no anchor in a group, the anchor home, the music decision back), and
`castproxy::PreSaveSweep` (#19). The co-save callback only WRITES Harbinger's own records and
runs second checks. Known and NOT restored at a save (said, not hidden): the substrate's stowed
hands (`channels/SubstrateEquip.cpp`: the restore is a queued equip behind the hand floors, so
the save holds the weapon in the inventory, not the hand), and a ch.3 graph crouch (an animation
event takes effect at the graph's next update, not inside the save call; whether such a crouch
survives a load at all is being measured by the `[ch.3] save:` / `[ch.3] after load` probe lines).

**THE POSTED QUEUE AT A SAVE (2026-11-16, `fix/save-drain`; the same rule, applied to `apmf::mainthread`).** A task posted
to the main-thread queue is engine work that has not happened yet. Left queued across a save, the save holds the state
from before it while every ledger (Harbinger's and the client's) already counts it. So the kSaveGame case starts, in
front of `combatops::FlushForSave`, with `mainthread::DrainForSave()`:
- **Bounded:** one swap of the queue. A task that posts again lands in the live queue and runs at the next frame's Pump.
- **In order, and never in front of a Drain a task needs:** it runs the FIFO PREFIX of the batch up to (not including)
  the first task posted with `PostAfterDrain`. That task and everything behind it stay queued, in order. No task ever
  runs ahead of one posted before it.
- **`PostAfterDrain` is for a task whose contract is "after the NEXT `ControlMap::Drain` published".** Inside a frame
  every task has that for free (Pump follows Drain). At a save there is no Drain in front of the queue, so such a task
  must not run. Today there are two, both in `channels/Travel.cpp`: `FreeSlot` (from `DropOfferAndFreeSlot`) and
  `RetireMarkerLater`. Each finishes a ch.9 offer release it queued to ControlMap in the same breath: run early, the
  slot's package record could be re-pointed, or the marker deleted, while the outgoing offer is still published. What
  they leave in a save when they stay queued: the destination marker, which `poscast::SaveMarkers` records and the load
  deletes (ABI v11). A task posted from inside Drain (a channel's Apply / Release) is run by the Pump of the same frame,
  so it is never queued at a save and needs no mark.
- **Exception (F1): a completion can stay queued behind an after-drain task.** The prefix rule is strict FIFO, so a
  combatops `Deliver` (a substrate close's StopCombat completion) queued behind a Travel `FreeSlot` / `RetireMarkerLater`
  stays queued although its StopCombat already ran. `RestoreBeforeSave` tells that apart from a lost StopCombat with
  `combatops::Pending(id)` (WARN when no op is held, ERROR when one is).
- **A save made from a menu (F2):** while paused, a save now runs the queued engine writes inside the menu (`MoveTo_Impl`,
  `StartCombat` via `Enter`, `EquipObject` via `Enforce`, `PlayIdle`, `EvaluatePackage`), where before they waited for the
  menu to close.
- **Handler order (F4):** the order MFO and Harbinger handle kSaveGame is SKSE plugin load order and is not controlled.
  Both orders are safe: ControlMap requests are never published at a save, and `castproxy::Acquire` is Drain-only, so the
  #19 sweep cannot be bypassed.
- **Not before the first Pump of a loaded world:** `Discard()` arms a refusal that the next `Pump()` lifts. The tasks the
  load handlers post for "the first pump after load" (the marker sweep, the substrate's after-load clean, the proxy
  repair) keep that seat and are never run from a message handler.
- **Why in front of the flush and outside the SyncScope:** a StopCombat a drained task asks for is queued and
  `FlushForSave` runs it inline on the next line. A completion a combat job posted (`combatops` `Deliver`: a substrate
  close in flight) is delivered before `combatsubstrate::RestoreBeforeSave` reads that state. A drained task keeps its
  own rules: ch.21's `Enter` still re-posts itself while a StopCombat for its actor is Pending (#4a).
- **What every other posted task is at a save** (all 37 post sites were read for this): a delivery the client asked for
  (position cast, combat move, placement), a completion, a passive log or probe line, a re-posting poll that is driven
  by a clock or by `combatops::Pending`, or a one-hop teardown whose only condition is that the call that posted it has
  returned. None of them needs an engine frame or a Drain between its post and its run, and each re-validates what it
  acts on (handle, generation, claim), because every one of them already had to survive an arbitrary delay and
  `Discard()`. The restore passes that follow see whatever a drained task started and put it back like any other state.
- **A NEW POSTER:** use `Post` unless the task must wait for the next Drain's Publish. Then use `PostAfterDrain` and say
  why at the call.
- **Carrier copies (ABI v50, H-C1, 2026-11-30)** are ordinary pool forms under every rule above (the same sweep, the same
  `ResetAll`, `PreLoadUnteach`, `RepairAfterLoad`). Two differences. TEACH AFTER PUBLISH: `Acquire` never teaches a
  carrier copy, `ControlMap::ApplyRequest` posts the teach from inside Drain (so it runs in the same frame's Pump, never
  queued at a save) and it teaches only while the published snapshot has a carrier claim driving the form. An
  any-thread id mirror (`g_carrierId`) is zeroed by `ResetAll`. KEYWORDS (step H, APMF-B206): every pool copy OWNS a copy
  of its source's keyword array, allocated with `RE::calloc` from the engine heap (`CastProxy.cpp` `OwnKeywords`), the
  form's own destructor frees the CURRENT array in the load purge with the same allocator (`carrier-probes-re.md` 6.3),
  so `ResetAll` does not touch it (like `fullName`). Nothing is borrowed.
  **A RE-POINT RETIRES THE OLD KEYWORD ARRAY, IT NEVER FREES IT (review F2 of 6433cd5, threading carve-out, 2026-11-30).**
  `Configure` runs on the writer/main thread while a combat or actor-update worker may still read the same form (a
  lingering CombatInventory item until the rebuild, a live effect of the old copy, APMF-B58). Freeing the old array
  there would hand that reader freed memory, and no later point is provably reader-free either (a deferred free only
  shrinks the window). So the old array is LEAKED on purpose and counted (`g_retiredArrays` / `g_retiredBytes`, an INFO
  line at every 256 KiB). Bound: one array per Configure that CHANGES the keyword set (identical sets write nothing),
  capacity x 8 bytes each (~64 B for a spell), under 1 MB for ~10,000 keyword-changing re-points in one process.
  **THE READER SETS THE SHAPE (review R1 of 6dfff92).** The engine's `BGSKeywordForm::HasKeyword` (vtable slot 4; 1.6.1170
  0x1401D3320, 1.5.97 0x140188240, 1.7.104 0x1401D89E0, all three disassembled, same shape) reads the COUNT once before its
  loop and RELOADS THE POINTER every iteration, compare-only. No store order stops it pairing an old count with a new
  pointer, so the ARRAYS are sized (`carrier::PlanKeywords`, host-tested): a source with no keywords stores count 0 only
  and KEEPS the pointer (the old array stays the form's, freed by its destructor, not retired); a shorter set gets an
  array as long as the current one's capacity, padded with its first keyword (a duplicate is harmless to a compare-only
  reader); a longer or equal set gets its own size. The release stores (count 0, pointer, count) only order the copy
  before the publish. A POINTER-FIRST reader (old pointer, then a larger new count) is not protected by any store
  order; none was found on the checked engine path. A new engine reader of proxy keywords that dereferences
  `keywords[i]` or reads the pointer first must be checked against this before it is relied on.
  RESIDUAL, NOT changed by F2: the effect list's `BSTArray` (clear + push_back on the same Configure) has the same
  shape. `clear` keeps the buffer, so only a re-point to a source with MORE effects than the slot ever held grows it,
  and that grow frees the old buffer (the `Effect*` it held are the source's, never freed). Recorded in
  `Docs/REVIEW-BACKLOG.md` with F2. Do NOT reintroduce `RE::free` of a keyword array outside the form's destructor.

## Logging

**#16 — Log hex via `apmf::log::Hex`, never the `{:X}` spec.** On the deck (v0.2.2)
APMF's build rendered EVERY `{:08X}`/`{:02X}`/`{:X}` as raw garbage bytes, corrupting
the log to a binary file (grep refused it) — while decimal `{}` and string `{}`
rendered clean, and the IDENTICAL toolchain/baseline formats `{:X}` correctly for MFO
(its `MFO.log` shows clean `FE08F801`). So the trigger is APMF-build-specific and was
not statically isolable (it is not a format-string typo, a non-ASCII byte, an arg-type
slip, a config/PCH/preset/baseline difference, or a custom formatter — all ruled out).
The robust fix, immune to whatever the trigger is: format hex BY HAND into an ASCII
`std::string` (`core/Log.h` `Hex(value, width)`) and log it through the string path
(`spdlog::info("… 0x{} …", apmf::log::Hex(id))`), which both projects render correctly.
NEVER reintroduce a `{:X}`/`{:x}` presentation spec in a log call; use `Hex`. If the
underlying cause is ever found and fixed, this rule can relax — until then it keeps the
log (the primary field-validation channel) plain text.

## Framework coexistence

**#17 — APMF must coexist with arbitrary modlists: it is a good citizen, never assumes
exclusive access, and degrades rather than crashes.** APMF lives inside OTHER people's
modlists, alongside mods it has never seen and cannot enumerate — it must never be the
thing that derails one. Concretely:
- **Vtable hooks (`write_vfunc`) ONLY.** They chain cleanly — another mod hooking the
  same slot wraps the previous entry and calls the original, so independently-authored
  hooks compose without coordination. **NO raw call-site patches**
  (`write_call`/`write_branch`/a hand-rolled 5-byte overwrite/trampoline at a shared
  address): they stomp bytes at one address, and two uncoordinated patchers at the same
  site is a collision, not a composition. **Cautionary case:** the T4
  `TESActionData::Process` probe's devirtualised fallback patched valhallaCombat's
  known call site with `SKSE::GetTrampoline().write_call<5>` — SCAR.dll patches the
  SAME AI-attack-start site, and the two collided into an execute-AV CTD in ordinary
  combat (2026-09-03, not even during a probe keypress; see `Docs/PROBE-ALLOWANCE.md`
  "T4 — DEFERRED" for the full crash record). T4 was removed rather than patched
  around — this is the standing reason why. See also #6 (call-site offsets are also
  version-fragile; this is a second, independent reason they're banned).
  **#17a — the ONE bounded call-site exception (marth 2026-09-15): a FACET WITH NO VIRTUAL
  SEAT, taken in its ENTIRETY.** Amended after the engine-equip design pass: every engine
  equip funnels through the `ActorEquipManager` worker (AE 38929→0x6CBE30 / SE
  37974→0x639E20), reached ONLY from two internal call sites (`EquipObject` 38894+0x170 /
  37938+0xE5 and the non-queued sibling 38893+0xBC / 37937+0xBC; full E8 scan), and NO
  virtual function exists anywhere on that path (`Actor::AddWornItem` is devirtualised).
  A facet like that cannot be seated by a vtable hook at all, so "vtable only" would mean
  "no control", which is the opposite of APMF's purpose. marth: "an exception would be
  measured control of that facet in entirety … a command is sent to APMF with what to
  equip and that is enforced until overridden." Conditions, ALL required:
  (1) the site is an INTERNAL call site inside a non-virtual choke point — never a public
  entry another mod would reasonably patch (the two sites above are inside the engine's
  own `EquipObject` bodies, not at a caller);
  (2) install byte-verifies the exact 5 bytes at EACH site as `E8 rel32 → worker` on the
  running binary; any mismatch REFUSES THE WHOLE SEAT and logs it — a SCAR-class
  collision becomes a refusal, never a CTD;
  (3) per-runtime ids AND offsets come from disassembly of that runtime (rule 11), never
  from a CommonLib declaration;
  (4) engine-answer-first is preserved in the only form a sink allows: deny = do not call
  the worker; the seat NEVER manufactures an equip the client did not declare — the
  client's declared set is what APMF equips, and the seat is what keeps the engine from
  undoing it;
  (5) the seat is scoped to actors holding an explicit claim (`kIntent_EquipAuthority`);
  the player and unclaimed actors pass through untouched and unlogged.
  **AMENDED 2026-12-23 (the product hold).** The seat also governs an actor whose hand holds a weapon a `kIntent_Cast` claim conjured,
  while that weapon is in the hand and whether or not the claim still lives: another item competing for a hand it fills is refused, ranked
  with the conjuring client. Still a DENY only, still the same two E8s, the same switch and the same exemptions as the hand-claim block.
  **AMENDED 2026-10-06 (the hand-claim block, `fix/apmf-hand-claim-blocks-equip`).** marth:
  "harbinger taking a hand for an action means other actions on that hand are blocked for
  the duration, thats been standard harbinger procedure." The seat ALSO governs an actor on
  which a live `kIntent_Cast` claim (a driving claim or a `kCastFlag_DenyHandOnly` floor)
  holds a hand, and for such an actor WITHOUT a ch.17 claim it refuses exactly one thing: a
  governed equip (WEAP / ARMO shield / LIGH) whose `Categorize` hand bits hit a held hand,
  the claim's own spell/proxy excepted. Every other equip on that actor passes untouched and
  unlogged, as before. It is still a DENY only (condition 4: nothing is manufactured), still
  an explicit claim's own facet (the hand the client took), and no new site: the same two
  E8s. The script / console / player-menu exemptions stay ABOVE it; the ch.17 observe-only
  switch does not apply to it (`[HandBlock] bHandClaimBlocksEquip` is its switch). The
  combat AI's DECISION is refused one level up at the vtable seat `core/HandBlock.cpp`
  (`CheckShouldEquip` 0x0F on the four weapon-class leaves and the unarmed OneHandedBlock item,
  engine answer first); the sink
  is the backstop for every other path and for a combat choice made before the claim
  published.
  **AMENDED 2026-10-06 again (ABI v20, `fix/apmf-floor-spells-only`).** A floor that also
  carries `kCastFlag_FloorSpellsOnly` holds its hand ONLY against a spell-like item (a spell,
  a scroll, a staff; `handblock::SpellLike`): a one-handed weapon, a shield or a torch in the
  floored hand passes both the 0x0F seat and this sink step; a two-hander, a bow or a no-hand
  item (unarmed) still competes for the other hand too and is refused while a driving cast
  claim holds it. marth chose this "spells-only reservation"
  after the field showed a melee follower's floored hand refusing 119 weapon equips in 40 s.
  A driving cast claim, and a floor without the bit, keep the full block above.
  **AMENDED 2026-10-12 (marth D2 and D4, weighting phase 1, ABI v22).** (a) "Equip denies rank by
  PRIORITY like every other facet." Every deny this seat applies -- the hand block, the ch.17 set and the
  ch.26 force below -- stands only while the claim behind it outranks the equip's source on the Equip
  facet (`RankEquipDeny`: a named engine path or the player's menu ranks as Engine, Papyrus / console as
  DirectCalls, a named module as itself, the claim's own client at the claim's priority). A source that
  outranks the claim keeps its equip. APMF's own enforce equip is not an outside source and is not
  ranked. The degrade rule is unchanged: an unattributed equip is allowed unless `[UnknownSources]
  Equip=override`. The 0x0F halves (`core/HandBlock.cpp`, `core/EquipGate.cpp`'s ch.15 refusal) rank the
  same way against `InsideSource`. (b) The seat ALSO governs an actor whose WINNING `kIntent_EquipPreference`
  claim carries `kEquipPref_Force`, and for it refuses exactly one more thing: a governed equip into a hand
  that claim prefers something for, of an item that is not one of that hand's preferred items. It is the
  client's explicit, logged escalation after an observed miss (D4); it ignores the ch.17 observe-only
  switch, exempts the player's menu and APMF's own equips, and is ranked by (a). A forced refusal the
  sliders do not allow is NOT applied: it is a FORCE ANOMALY, logged at warn and counted. Still a DENY
  only (condition 4): Harbinger equips nothing for a preference. No new site.
  **AMENDED 2026-10-13 (ClickUp 86e3pyhxv, marth).** (a) "The default equip state should block all the
  incorrect options": `bEquipObserveOnly` defaults to 0 and every declared category is enforced (the
  armor-only `bEquipEnforceArmor` is retired). (b) "Yes, a claim binds its owner": for the ch.17 set ONLY,
  the claim's own client does NOT rank at the claim's priority -- its own direct equip of an item the
  declaration refuses is refused (`RankEquipDeny` `bindsOwner`). The hand block and the force step keep
  the tie, and so does every other facet. (c) A worn item in a DENIED category: "Yes, unequip it". The
  ch.17 enforce pass (main thread, after Publish, queued `UnequipObject`, never a 3D reset) removes it.
  This is the client's declared input enforced, not a selection: it removes only what the claim DENIES
  and never equips anything in its place (condition 4 still holds for the seat). (d) The ch.17 verdict is
  ONE function (`equipsink::DeclaredSetVerdict`), applied also one level up at the 0x0F vtable seat
  (`core/HandBlock.cpp`, the combat AI's selection, engine answer first, ranked against `InsideSource`) so
  the AI never plans around an item the sink would refuse. (e) "Harbingers denies and allows should now be
  engaged out of combat as well": nothing in ch.17 reads combat state; out of combat the sink alone
  covers every equip path.
  **AMENDED 2026-10-20 (the torch seat, `feat/apmf-torch-seat`, ClickUp 86e3qmmed H1): a SECOND #17a
  call-site seat, its own argument made here.** marth: "1 is fine, but it still violates harbinger blocking
  every other source when its claim is open." The engine's torch updater (AE 39948 / SE 38902) stows a held
  torch while the actor sits / sleeps / has an interaction / a furnitureIdle and, out of combat, equips or
  unequips by light level. It is non-virtual and its stow is an UNEQUIP the sink cannot see, so no vtable seat
  covers it. Conditions: (1) the site is the updater's ONLY reference on every build (the per-actor AI update's
  E8, 39637+0x8B1 / 38606+0x798 / 1.7.104 0x704C70+0x8B1; rel32 and absolute-pointer scans), an internal call,
  not a public entry; (2) install SeatVerifies the site row and the target row and re-reads the E8 (it must still
  call the verified updater) before writing, any mismatch refuses the seat; (3) ids and offsets from each
  runtime's disassembly (1.7.104 body instruction-identical to 1.6.1170); (4) deny = the updater is not called,
  for an actor whose winning ch.17 claim owns `kEquipCat_Light` (owned, not denied, declared, ranked above the
  Engine source on EquipWeapon, not observe-only); Harbinger equips nothing there, the declared torch is equipped
  by the ch.17 enforce pass; (5) every other actor runs it untouched; on an actor holding a ch.17 claim that
  does not own Light a stow is LOGGED (passive, rate-capped), the player and unclaimed actors unlogged.
  `core/TorchSeat.cpp`, INI `[EquipAuthority] bTorchDeny` (default 1).
  **AMENDED 2026-12-23 (the outfit seat, `feat/outfit-hold`): its own argument made here.** marth's goal: a follower who conjures a weapon
  keeps it. The engine's outfit routine (AE 418622 / SE 24234) strips the worn marks and clears BOTH hands before it equips anything, so the
  sink, which sees equips, is asked after the conjured weapon is already gone. The routine is non-virtual, and of its 12 callers only two are
  virtual functions, whose other work (building the inventory, a load) must run, so no vtable seat covers it. Conditions: (1) the 12 sites are
  ALL the references of the routine on every build (12 E8, no E9, no pointer), internal calls, not a public entry; (2) install SeatVerifies the
  routine row and each site row and re-reads each E8 (it must still reach the verified routine) before writing; a site that fails is refused
  alone and loudly, that caller then runs as in the plain game; (3) ids and offsets from each runtime's own disassembly, 1.7.104 as raw rows,
  the argument registers and the unused return read at all 12 on three builds; (4) POSTPONE, never deny: the call is recorded and made once,
  with the same arguments, when no cast claim's conjured weapon is in the hand or on its way (its spell in a hand or being cast), in the
  actor's own update job, where the engine makes this call itself. A newer call that runs meanwhile answers for it. It is dropped only for an actor
  that died or is gone, and at a load (not saved: he keeps what he wears until the engine dresses him again). Nothing is manufactured; (5) only an actor with such a weapon or such a live cast is touched, the player never, the game's own load
  (`InitLoadGame`) never, nor a caller that has already stripped the actor (`ResetInventory`, the console `SetLevel`). `core/OutfitSeat.cpp`, switch `[HandBlock] bHandClaimBlocksEquip` (the product hold's).
  **AMENDED 2026-11-09 (ch.18 attack selection, `feat/apmf-ch18-attack-select`, ClickUp 86e3bw775): a THIRD #17a
  call-site seat, its own argument made here.** marth 2026-10-27: "Weight seat ALLOWED: Harbinger may zero an attack
  weight at the weight call inside StartAttack." The facet is "which attack ENTRY the NPC's own AI starts". The engine
  decides it inside StartAttack (AE 49170 / SE 48139 / 1.7.104 0x8B7D60, raw: its id is not in the fork's MIT table),
  a non-virtual function whose per-candidate weight comes from one direct call to a non-virtual weight function
  (AE 50675 / SE 49748 / 1.7.104 0x8F2830, raw). No virtual function exists between the gathered pool and the draw
  (the context node's act() builds the pool, CombatAnimation::Execute runs after the pick), so no vtable seat can
  shape the choice; ch.7 can only deny a whole leaf. Conditions: (1) the site is that one internal call (AE / 1.7.104
  +0x28D, SE +0x2AE), not a public entry: the weight function has two E8 callers per build and only this one is
  touched, and StartAttack itself is reached only from the Attack and Bash attempts; (2) install SeatVerifies the
  function rows (and on 1.6.1170 / 1.5.97 the call-site row), then re-reads before writing the E8 and its target and
  every byte the seat depends on: the argument setup ending at the E8, the pool walk that names the context register
  (r13 on 1.6.1170 / 1.7.104, r12 on 1.5.97), the count compare, the per-entry availability, cooldown and stamina
  tests. Any mismatch REFUSES the seat (SCAR and Valhalla patch +0x3F1 / +0x435 of the same function, outside these
  bytes; a patch inside them is a refusal, never a CTD). A re-patch by another DLL after install is detected on
  engage and on the heartbeat and logged loudly; (3) every id, offset and byte comes from each runtime's own
  disassembly (1.7.104 instruction-identical to 1.6.1170); (4) DENY ONLY, engine answer first: the engine's weight is
  computed, and only a candidate the engine already weighted above 0, in a class the client DECLARED and denied
  (statically, or by its power-share ceiling or floor), answers 0. Nothing is added, no move is named, no class the
  client did not declare is touched, and a roll is never left without an undenied entry the engine would DRAW (the
  floor rule, marth 2026-11-09 "Allow 1 in circumstances it is required": counted once per roll over the pool
  entries that pass the engine's own reach / cooldown / stamina tests with a weight above 0; with stamina at 0 a
  power or bash entry is treated as unable, which only ever denies less; otherwise the engine's weights stand for
  that roll, logged). EVERY Normal deny, declared or the share floor's, additionally needs an undenied Power entry
  the engine would draw in the same roll (marth 2026-11-09: "a regular attack must fire when stamina isnt allowing
  power"). After each draw the engine runs its own chance roll on the picked weight (AE 0x8A2C39..0x8A2C5D), the
  angle test (0x8A2CA1 -> 0x852C30) and a check (0x8A2CB4 -> 0x8A2EE0); a failure ERASES the pick and the engine
  draws again among the rest (AE 0x8A2D53..0x8A2D97 `jne 0x8A2BD0`, 1.7.104 0x8B8203..0x8B8247 `jne 0x8B8080`, SE
  0x80C572..0x80C5BC `jmp 0x80C363`); the roll fails only when every candidate fails, with probability prod(1 - p),
  p = min(weight, 1) x the angle and check pass rates. A deny removes factors from that product, so a failed roll is
  MORE likely while it holds and the attack rate can drop (the Warrior 40% floor leaving only Power entries is the
  case to watch): an honest residual of a deny at this seat, stated, not corrected. Every deny is
  ranked against the Engine source on the CombatAction facet;
  (5) only actors holding a `kIntent_AttackSelection` claim with a declaration are governed; the player and every
  other actor run the engine's weight untouched and unlogged. The context reaches the thunk through a 17-byte stub in
  Harbinger's own trampoline (`mov r9, <ctx register>; jmp [rip+0]`): r9 is volatile and unused by the 3-argument
  call, and the stub pushes nothing, so the engine's frame is the one the thunk sees. `core/AttackSelect.cpp`, INI
  `[AttackSelect] bAttackSelect` (default 1), `bObserveOnly` (default 0). Not covered (`DENY-COMPLETENESS-AUDIT.md`
  row 18): picks SCAR / Valhalla make for annotated actors and attack events sent to the graph directly (S-D5, a
  post-pick veto, not built), in-graph combo chains (by design).
  **AMENDED 2026-11-10 (ch.29 projectile aim, `feat/projectile-aim`, card H5): a FOURTH #17a call-site seat, its own
  argument made here.** marth 2026-11-10: the Ranger misses at most 3 of 10, the Jaqspur at most 1 (never-miss
  acceptable). The facet is "where this actor's own weapon shot is launched". The engine decides it inside
  `TESObjectWEAP::Fire` (AE 18102 / SE 17693 / 1.7.104 0x28C450, raw: its id is not in the fork's MIT table), a
  non-virtual function that builds the `LaunchData` on its stack (angles = the direction to the aim controller's
  scattered point, plus the Archery cone) and hands it to the non-virtual `Projectile::Launch` (AE 44108 / SE 42928 /
  1.7.104 0x7F9300) with one direct call. No virtual function exists between the angles' computation and the launch,
  so no vtable seat can shape the shot. Conditions: (1) the site is that one internal call (AE +0xE60, SE +0xE82,
  1.7.104 +0xE70): Launch has five E8 callers per build and only this one is touched; (2) install SeatVerifies the
  function rows, the call-site row, the aim solve's ripref row (the gravity scale global) and the aim controller's
  vtable row, then re-reads before writing the eight bytes of argument setup ending at the E8, the E8 and its target,
  and the solve's `mulss xmm10, [rip+disp]` with its target. Any mismatch REFUSES the seat (1.7.104 today, by name: its
  rows for Fire, the solve and the scale are missing). A re-patch by another DLL after install is detected on engage and
  on the heartbeat and logged loudly; (3) every id, offset and byte comes from each runtime's own disassembly (Fire and
  the solve instruction-identical to 1.6.1170 on 1.7.104, the same object offsets on 1.5.97); (4) GATE THE SOURCE, the
  engine's aim first: the engine's own lead point and launch speed are the inputs, the engine's own low-arc formula is
  the solve, and only the two deliberate scatters (the controller's random offset, the skill cone) are reduced to zero,
  and only for a shot whose budget is spent. Nothing is added, no projectile is moved, `alwaysHit` and `autoAim` are
  never written, the animation is the engine's. Every correction is ranked against the Engine source on the
  CombatAction facet; (5) only actors holding a `kIntent_ProjectileAim` claim are governed; the player and every other
  actor launch untouched and unlogged. `core/ProjectileAim.cpp`, INI `[ProjectileAim] bProjectileAim` (default 1),
  `bObserveOnly` (default 0), `iShotWindowMs` (4000), `bProbe` (0). Not covered (`DENY-COMPLETENESS-AUDIT.md` row 29):
  a target that changes direction after the launch, an obstruction, an arrow that strikes another actor first (each a
  MISS the window pays for on the next shot).
  Under #17a the facet is taken WHOLE (declare the worn set → APMF equips it and refuses
  everything else until the client re-declares or releases), which is full control of the
  facet exactly as a per-path deny would be. Any further call-site seat needs its own
  #17a argument, made explicitly. See `Docs/DENY-COMPLETENESS-AUDIT.md` row 17 and
  `MAP.md` EquipSink once they land.
- **Engine-answer-first.** Every thunk calls the stored original before deciding
  anything; it only ever flips the engine's own YES to NO, only for an actor APMF
  itself holds a claim on. Never invent a YES, never manufacture behavior, never
  re-assert (#0). (ch.22's slot-0x99 seat changes `IsDead`'s answer at `StartCombat`'s own
  self-check only; in `StartCombat`'s terms that is its YES turned to NO, before it acts -- #0 (h).)
  **ONE bounded exception exists in the whole codebase** — ch.8b's
  `CheckShouldEquip` seat, where the original is structurally un-redirectable and
  chaining would answer nothing at all. #20 states its three conditions; a second
  exception needs the same argument made explicitly, not an appeal to the first.
  **A NO WITHOUT ASKING is allowed where asking IS the act (2026-12-22, `core/MoveSuppress.cpp` ProcessThunk on
  `TESActionData::Process`).** The seat has no question to answer: the original starts the swing and its bool is the
  result, so "engine first, then flip" would be an undo. The refusal comes before the call, only ever as NO, only for a
  melee attack start of an actor whose strict order travels, and it is an answer the callers already get (a busy or
  refused action). Everything else goes to the original untouched. It is not a YES and needs none of #20's conditions.
- **Verify at install.** RTTI-derivation check per vtable symbol before installing
  (`core/Allowance.h`'s `DerivesFrom`, the `CombatMagicCasterArmor` lesson) — a symbol
  that doesn't derive the expected class is skipped, not installed blind. At the hot
  path, a foreign/unrecognized object (a vtable APMF never installed on reaching the
  thunk) returns the benign default without touching its members.
- **Read, don't own.** Consult engine/APMF state via the lock-free RCU `ControlMap`
  snapshot (#12); never assume exclusive ownership of an actor, a vtable, or a call
  site just because APMF is loaded.
- **ADAPT, don't degrade; never crash.** When a preferred attach point is contested by
  another mod, absent on a runtime, or devirtualised, ROUTE TO AN ALTERNATIVE SEAT that
  covers the same facet — do not simply disable. The template is designed with
  REDUNDANT per-facet attach points to make this possible: choose the viable seat at
  install time (RTTI-verify, confirm the vtable/site is usable and not already
  stomped), and fall back to the next when the preferred one isn't viable. Examples of
  the redundancy: combat ACTIONS are covered by BOTH T1 (combat-tree leaves, chain-safe
  vtable) AND T4 (action-data) — so T4's call-site seat colliding with SCAR does NOT
  lose combat-action coverage, it falls through to T1; CASTING is covered by T1 Cast
  leaves AND T2 `CheckCast`. Only when a facet has NO usable seat is it disabled (a
  documented coverage gap), and even then APMF logs and continues — never a bad call,
  never a crash.

The current codebase satisfies this: every hook in `native/core/` is `write_vfunc` on a
version-pinned `VTABLE_*` symbol, with ONE exception, the #17a seat: `core/EquipSink.cpp`
is the only `write_call`/`AllocTrampoline` in `native/` (2026-09-15), and it exists only
under #17a's five conditions. No other call-site patch remains anywhere in the tree after
T4's removal. (2026-10-20: `core/TorchSeat.cpp` is a second #17a seat under the amendment above. 2026-11-09:
`core/AttackSelect.cpp` is a third, under its own amendment above. 2026-11-10: `core/ProjectileAim.cpp` is a fourth, under its own amendment above. 2026-12-23: `core/OutfitSeat.cpp`, 12 sites of one routine, under its own amendment above.)

## Deny completeness

**#17b — A LEAF'S CATEGORY MAY DEPEND ON WHAT THE LEAF IS ABOUT TO DO, ONLY THROUGH A PROVEN READ (ch.7 hostile
offense, ABI v40, 2026-11-11).** `kCombatActionCat_Offense` means hostile actions (marth: "wouldn't it be non offense
cast"), so the four cast leaves count as Offense only for a hostile spell. The spell is read from the leaf's own
context in the act() thunk (`core/CastLeafNature.cpp`). The rules that keep this safe: (1) the read is licensed per
runtime by verified address rows and byte windows of the engine code that makes the same read, and a leaf whose proof
fails is REFUSED BY NAME and keeps the wider deny (every cast is Offense); never a guess, never the other runtime's
offsets; (2) every doubt denies: an unreadable window or pointer, an undeclared nature and a throw all count as
hostile, and BENEFICIAL IS AN ALLOW-LIST (review F1, 2026-11-11): a spell passes only when every effect is on the
named benign archetype list with neither the Hostile nor the Detrimental flag; a Script effect never declares
beneficial on any delivery; an archetype the list does not name is undeclared. "Nothing hostile was found" is
never a pass (the first rule was that, and passed a Self script-only spell and an unflagged Stagger); (3) the read is passive (no hook, no call, no write) and runs before the leaf's own act, on the bytes the
leaf reads next; (4) `kCombatActionCat_Cast` never consults it. A new "depends on what it does" category must meet
the same four.

**#18 — DENY COMPLETENESS: for EVERY facet APMF can ACCEPT a claim on, the deny
must ZERO the competing source across ALL paths it can reach that facet — a
partial deny is a TOTAL architecture failure, not an edge case.** If a client can
claim a facet, APMF must be able to reduce the competing source (native combat AI,
a foreign framework, a package) to ZERO influence on that facet — not "mostly", not
"the firing path but not the setup path". A residual competing write that still
reaches the facet is a RACE, and a race against a client that is concurrently
executing the behavior (e.g. MFO's forced equip on the main thread while the combat
AI runs on the combat thread) is a data hazard that CTDs, not a cosmetic flicker.
The rule is the explicit form of #0/#1: #1 says "block the foreign input"; #18 adds
"block EVERY foreign input path to the owned facet, and prove you enumerated them."

- **The obligation is per-facet path ENUMERATION.** Before shipping a claimable
  intent, enumerate every path the competing source can reach that facet (select,
  fire, SET-UP/context-creation, equip, re-arm, package-offer, …) and verify the
  deny zeroes each. A facet is DONE only when no enumerated path leaks. Record the
  enumeration in `Docs/DENY-COMPLETENESS-AUDIT.md` (intent | source paths | deny |
  complete? | gap) and keep it current as claim kinds are added.
- **The cast/equip lesson (2026-09-04, the rule's origin).** `kIntent_Cast` denied
  the cast-FIRING path (0x0A CheckCast, 0x0F CheckShouldEquip, the four T1 cast
  leaves) but NOT the cast-CONTEXT-CREATION path: the combat AI still BUILT its
  `CombatBehaviorContextMagic` / `CombatBehaviorEquipContext` (over a
  `NiPointer<CombatInventoryItem>`) and dereferenced the item UPSTREAM of the firing
  leaves, racing MFO's forced equip → `EXCEPTION_ACCESS_VIOLATION call [rax+0x28]`
  rax=0 (null item vfunc), MFO.dll frame 5. Addressed by extending `core/ActionGate.cpp`
  to also deny that context node (`apmf::cbt::kCastContextNodes`), classified
  `Cast|Offense`. The firing-only deny LOOKED complete because it stopped the visible
  cast; the CTD proved a setup path it never touched. (The act()-only form of that
  context-node deny was itself the next CTD — see the act()/pop() pair bullet below;
  the seat is right, the deny had to become the full pair.)
- **Completeness has a PER-HAND axis too, not just per-path (feat/deny-perhand).**
  A claim can name a hand (`kIntent_Cast`'s `CastFlags::kCastFlag_LeftHand`); "the
  deny zeroes this facet" must then mean "zeroes it for the CLAIMED hand only,"
  never a blanket both-hands suppression dressed up as complete. Resolve the
  hand from an engine-native signal AT THE SEAT (`MagicCaster::GetCastingSource()`
  for `CheckCast`; `CombatInventoryItem::itemSlot.equipSlot` vs.
  `BGSDefaultObjectManager`'s hand slots for `CheckShouldEquip`) — never invent one.
  A seat with NO native hand signal (the `ContextMagic` `CreateContextNode`'s
  `act()`: `CombatBehaviorTreeNode`'s fixed 10-vfunc layout and
  `CombatBehaviorTreeControl` carry none) stays PER-ACTOR and is a DOCUMENTED gap
  (next bullet), never silently presented as per-hand. See
  `Docs/DENY-COMPLETENESS-AUDIT.md`'s "per-hand pass" section.
- **THE INSTANT CASTER IS NOT A HAND — the non-hand caster amendment
  (fix/apmf-cast-instant-caster, 2026-09-29; narrowed to kInstant by review F1, DECIDED).**
  A `kIntent_Cast` claim (driving or `kCastFlag_DenyHandOnly`) occupies a HAND. At
  `CheckCast` (0x0A) the LEFT and RIGHT casters read it per hand, and the VOICE caster
  (`MagicSystem::CastingSource::kOther`: shouts, powers) reads the ACTOR-WIDE floor as
  before. The INSTANT caster (`kInstant`) reads no cast claim: it answers to the ch.8
  allow-list (`kIntent_SelectSpell` + `SetSpellAllowList`) alone. **Why the two differ
  (principle 2, disassembled in `CheckCast` AE 34145 / SE 33364):** the engine's busy mask
  (AE `0x6C3D60`, over `magicCasters[0..3]`) makes a hand's `CheckCast` return
  `kCastWhileShouting` (AE `0x5B19B6`) while the voice caster holds a spell, so an unclaimed
  shout or power blocks the claimed hand from STARTING: a real path into the claimed facet,
  closed by keeping the voice caster on the floor. (`kShoutWhileCasting`, AE `0x5B19C5`, is
  the other direction: it protects a hand that is already casting.) The instant caster
  blocks a hand only through `kMultipleCast` for the Invisibility archetype, so it does not
  reach the facet. The pre-amendment rule also sent the instant caster to the actor-wide
  floor, which refused the claimant's own direct casts, the AI's potions, and — because the
  engine re-runs `CheckCast` on every tick of a running concentration channel and calls
  `InterruptCast(true)` on a NO (AE 34407 `0x5BBD40` / SE 33629 `0x54C950`, call at AE
  `0x5BBDE0` / SE `0x54C9F5`) — CUT a running instant-caster channel (field 2026-09-21 and
  2026-09-28, `hand=?` lines). What runs on the instant caster (client and script direct
  casts, potions and other consumables) is not a hand cast: a client that wants it
  narrowed says so through ch.8, listing its own direct forms, including stream or
  delivery-flip forms it mints. `Allowance::AllowedCastForHand(kUnknown)` keeps its
  actor-wide meaning for the voice caster and for EquipGate's neither-hand item slot. The
  gate names the caster it refused (`hand=?(instant)` with ch.8b `n/a`, `hand=?(other)`
  with the floor's answer) and logs `CheckCast ADMITTED ... on the instant caster` whenever
  the pre-amendment read would have refused. Enumeration: `Docs/DENY-COMPLETENESS-AUDIT.md`
  "Non-hand casters".
- **A WEAPON HIT'S ENCHANTMENT IS NOT A CAST (2026-11-24, fix/ch8-enchant).** The on-hit road asks the weapon
  hand's `CheckCast` with the weapon's enchantment, so ch.8 / ch.8b refused it on every hit. The gate passes a form
  only when it is the enchantment the engine's own read (`InventoryEntryData::GetEnchantment`) gives for the weapon
  in THAT hand and the weapon is not a staff. ch.25's cast guard is skipped on the same answer. Never a name or form list, never "formType 21": a staff casts through
  the same slot with the same form type.
- **A deny must honor the denied seat's OWN PROTOCOL — the act()/pop() pair
  lesson (feat/ai-cast-suppress, 2026-09-04, the recurring deck CTD).** Denying a
  behavior-tree node means making it FAIL the way the engine's own `ForceFail`
  node fails, and `ForceFail` is a PAIR: its `act()` (slot 0x02) pushes 4 bytes on
  the thread's data stack, sets failed, ascends; the runner then calls the SAME
  node's `pop()` (slot 0x03) in the same step, and `ForceFail::pop()` pops those
  4 bytes. Substituting only `act()` while the node's OWN `pop()` still ran
  unbalanced the data stack (push 4 / pop sizeof(node state) — 0x30 for the
  ContextMagic context node, which also released two NiPointers out of the
  enclosing frame and restored the context window from garbage) and corrupted the
  thread until an interrupt unwind walked a garbage `cur_node`
  (`call [rax+0x28]`, rax=0). "It stopped the visible behavior" was not proof of
  a correct deny — it was balanced by accident only for the 4-byte leaves. The
  rule: a deny at a paired seat installs BOTH halves (`core/ActionGate.cpp` hooks
  0x02 AND 0x03 and routes a denied node's next `pop()` to `ForceFail`'s own
  `pop()` via a thread-local pending record), refuses to arm if either half fails
  to resolve, and documents the measured protocol (`core/BehaviorTreeCatalog.h`
  "The node protocol") rather than inferring it from a class declaration. #17's
  "engine-answer-first, flip YES→NO" applies to the whole protocol, not one slot.
- **A deny of a RUNNING node uses the node's own failure exit — the update() half
  (ch.23 pursuit leash, `kIntent_PursuitLeash`, ABI v16, 2026-09-25).** A movement leaf runs its whole path
  inside ONE leaf (Advance's update ends only when its CombatPath completes or fails),
  so a deny that only refuses act() cannot stop a leaf that started before the deny's
  condition held — for a leash, every chase begun inside the radius. The leash
  therefore has a second seat, slot 0x04 (update, `(node, thread)`) on its 14 leaves (ten
  pursuit + four search), and ends a running leaf with exactly what the leaf's own update does when its
  path fails and what `ForceFail::act()` does after its push: the engine's
  `SetFailed(thread, 1)` + `Ascend(thread)` (AE 47496 / 47484, SE 46240 / 46229, verified
  function rows). **What it writes, stated:** through those two engine functions only,
  the thread's `state` (+0x148, to failed if not already interrupted), `cur_node`
  (+0x138, to the node's parent) and `phase` (+0x14C, to 0). It pushes and pops nothing:
  the runner then calls the node's OWN pop(), which removes what the node's own act()
  pushed, so the act()/pop() balance above holds by construction. Before calling them
  the seat checks the runner state is exactly "this node is `cur_node`, phase 1"; any
  other state passes through to the original update and is counted. Never a raw write
  of those fields, never SetFailed alone (a failed-but-not-ascended node would be
  updated again next step). The act() half of the same leash is the unchanged ForceFail
  pair; the leash arms only when BOTH halves install on all 14 leaves. The runner's `control`
  and the TLS thread the engine's own leaves use are the same object (proof cited in
  `core/BehaviorTreeCatalog.h`). (The
  2026-09-03 T1 probe crash that made "hand-rolled SetFailed" a warning called 0x5572A0
  = id 33171, the data-stack PUSH, believing it was SetFailed — `core/BehaviorTreeCatalog.h`
  records the correction.)
- **A path you cannot yet close is a DOCUMENTED GAP, never a silent one.** If an
  enumerated path has no clean, RTTI-verified (#17), version-robust seat on the
  pinned CommonLib, DO NOT hook a blind slot and DO NOT pretend the facet is
  complete. Record it in the audit as an open gap with the precise RE it needs, and
  scope the claim so a client is not handed a facet whose competitors APMF cannot
  actually silence. A partial deny presented as complete is the failure this rule
  exists to end.
- **Bounded by #0.** Deny completeness NEVER licenses manufacturing behavior to
  "win" — the deny still only ever flips the engine's own YES to NO for an actor
  APMF holds a claim on (#17 engine-answer-first). Completeness is about covering
  every SUPPRESSION path, never about adding a drive/re-assert to out-muscle a
  competitor.
- **ch.25 CAST GUARDS (`kIntent_CastGuard`, ABI v21, 2026-10-12): a guard is a DENY on the
  actor's OWN casts, enforced ONLY at the cast seats Harbinger already owns, and it is
  measured, never assumed.** Enumeration (`core/CastGuard.h`, `Docs/INTEGRATION.md` "Cast
  guards"): the AI's own cast reaches a hand through `ActorMagicCaster::CheckCast` (0x0A) at
  its START (`RequestCastImpl`, slot 3), its RELEASE (`StartCastImpl`, slot 6) and every
  channel TICK (`UpdateImpl`) -- the slot-3 and slot-6 calls disassembled on 1.6.1170, 1.5.97
  and 1.7.104 -- and the combat AI decides to start through `CheckStartCast` (0x06). The line
  of fire is refused at all four on the HAND casters; the channel bound at the three 0x0A
  points (0x06 carries no hand). OUT of scope by declaration, and said so to the client: the
  instant caster (the client's direct stream), the voice caster, a projectile already in
  flight, a cast not made by the AI (script / console). Rules that keep it honest:
  (a) the line-of-fire verdict is Harbinger's own measurement, re-taken every frame on the
  main thread from live positions (+ its own ray for exposure), never the engine's cached
  line of sight; (b) 0x06 answers NO on an unknown or stale (> 250 ms) measurement -- never
  clear by fallback (principle 7) -- while 0x0A refuses only on a fresh BLOCKED one, because
  a NO at a release or a tick interrupts a cast and an unknown must not cut one. ONE opt-in exception,
  `kCastGuard_SelfBlastParty`: 0x0A refuses on unknown too, because the client asked that the blast never
  lands on the party unproven (0x06 already needs a fresh CLEAR, so an unknown at 0x0A is a hitch); (c) the
  channel bound always admits the client's own claimed stream (a live `kIntent_Cast` claim on
  that hand naming the spell) -- it bounds the AI, never the client; (d) every refusal is
  attributed (Engine on the Cast facet, `core/Sources.h`) and stands only while the guard's
  client outranks it; (e) Harbinger adds no decay, retry or let-one-through of its own: the
  client owns that policy (it may drop the bit).
