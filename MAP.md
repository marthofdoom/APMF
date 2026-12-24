# MAP.md — APMF architecture + change-impact map

Consult this first. Per-module responsibility, key symbols, and — the point — a
**"what breaks if you change this"** note per module (mirrors MFO's MAP.md). Nav
by module; grep to a symbol, read a narrow window. Authoritative companions:
`design.md` (the design, esp. §1a operating principles), `Docs/CHANNEL-MAP.md`
(per-channel source/deny/promote/verdict), `Docs/ARCHITECTURE.md`,
`Docs/INVARIANTS.md`.

The DLL's Windows VERSIONINFO resource is `native/version.rc.in`, expanded by `configure_file` in
`native/CMakeLists.txt` from the `project()` VERSION (no manual edit on a version bump).

**APMF is the GATEKEEPER** (marth 2026-09-02): once it owns a channel on an actor,
nothing else reaches that facet except through APMF. Each channel BLOCKS the
foreign input at its source so nothing competes; a re-assert loop is a FAILED
block, not an acceptable pattern (INVARIANTS #1).

## The two layers (design.md §2)

- **Layer 1 — the core spine** (`native/core/`): the central `Actor::Update`
  `0xAD` hook makes APMF the arbiter of every NPC's tick. It drives the
  `ControlMap` (a multi-NPC map keyed by FormID) and a registry of channel modules.
- **Layer 2 — the client API** (`APMF_API.h` + `core/ClientAPI.cpp`): REAL. An
  inter-plugin C-ABI (POD struct of function pointers, obtained via exported
  `APMF_GetInterface`). A separate client DLL calls `Request(actor,intent,basis)` /
  `Release(handle)`; both forward to the ControlMap enqueue path (#14).

## Module map

### `native/plugin.cpp` — entry (thin)
`SKSEPluginLoad` → log setup + messaging listener + ONE `[runtime] <version>:
SUPPORTED|NOT SUPPORTED ... cast-classify <open|gated>, group-C <open|gated>, equip-sink
<open|gated>` line (2026-09-15; SUPPORTED/NOT SUPPORTED added by G1 2026-10-04): the
exact-version predicate (`1.6.1170 || 1.6.1179 || 1.5.97 || 1.7.104`, F2b + GOG, `allowance::RuntimeSupported()`) every
runtime-dependent seat gates on, logged once at load so a deck log states its placement
state up front. `kDataLoaded` installs the
hook, registers the input sink, logs the hotkey help. `kPreLoadGame` →
`Arbiter::ReleaseAll`.
- **1.6.1179.0, GOG (shipped in v0.20.6, 2026-12-20).** The 1.6.1170 code at moved addresses, read
  through its own Address Library (same ids). `allowance::IsRuntimeAE1_6()` (exactly 1.6.1170 or exactly 1.6.1179) is the
  gate for a value read on 1.6.1170 only; `RuntimeAEColumn()` and `RuntimeSupported()` include it. **What breaks:** a raw
  1.6.1170 RVA in code is wrong there. The ones that exist (AiCastSeats, HandBlock, EquipGate call-site names) carry a
  1.6.1179 value, listed in `spec.json` `raw_pairs_1_6_1179` and checked by `tools/verified_addresses/prove_1179.py`. To
  add one: the literal in the source, a row there, run the script. PROOF: `Docs/VERIFIED-ADDRESSES.md`
  "1.6.1179 (GOG) proof". Not run on a GOG install. The fork arms are registry port 3.7.0#25 = fork main `90bc1c4d`
  (registry main `5ff6150c`). The 0.20.6 release tree is on #24, the same arms on the older fork `961e880a`.
- **What breaks if you change this:** if `kPreLoadGame` stops calling
  `ReleaseAll`, engaged channels leak engine state across a save load (a follower
  stuck sneaking / silent / speed-halved). Keep the release on pre-load. The
  `[runtime]` line MUST use the same two-version predicate as `core/CastClassify.cpp`
  `Install()` and `core/AiCastSeats.cpp` GROUP C — it is a report of those gates, not a
  third gate; if one of them ever admits a third binary, change all three. The predicate
  is NOT a shared helper: `IsRuntime1_6_1170()/IsRuntime1_5_97()` are file-local to
  `AiCastSeats.cpp`'s anonymous namespace, while `CastClassify.cpp` and `plugin.cpp`
  each inline their own `REL::Version{1,6,1170,0}` / `{1,5,97,0}` compares — three
  copies to keep in step by hand. Never `REL::Module::IsAE()/IsSE()` here: in the
  pinned 3.7.0 `IsSE()` is the `default:` arm, and in the mit-3.7 fork every 1.7.x is
  filed AE, so a bucket test would admit an unverified build. **F2b (2026-10-05):**
  exactly 1.7.104 is the third supported build; each of the three copies (and every
  literal gate below) gained a 1.7.104 arm, proven per seat (`Docs/VERIFIED-ADDRESSES.md`
  "1.7.104 proof"); `allowance::IsRuntime1_7_104()` / `RuntimeAEColumn()` in
  `core/Allowance.h` pick the per-runtime values.
  **G1 exact-version sweep (2026-10-04):** `core/Allowance.h` now carries
  `allowance::RuntimeSupported()` (`REL::Module::IsExactly(SKSE::RUNTIME_SSE_1_6_1170) ||
  IsExactly(SKSE::RUNTIME_SSE_1_5_97)`, the mit-3.7 fork's). Every install that used to
  test `IsVR()` alone (Hook, CastGate, EquipGate, ActionGate, PackageGate, Travel,
  NonAliasProbe, AiCastSeats A/B, CastSeats, the input test surface here, ch.1's
  Engage/Release) now also refuses, by name, any build that is not exactly one of the
  two. The `[runtime]` line uses that helper. The literal-compare copies above (and in
  PositionCast, SpaceQuery, EquipSink, CasterTypeCensus, Travel's gait/gate probe) and
  the four `IsExactly` pairs in the ch.20/21/22/12 Installs evaluate the SAME predicate;
  if another binary is ever admitted, change all of them (grep `RuntimeSupported`,
  `IsExactly`, `IsRuntime1_7_104`, `Version{ 1, 6, 1170`). Never add an `IsAE()/IsSE()`
  test for a path. F2b (2026-10-05) admitted exactly 1.7.104 everywhere (all of them
  changed; the ch.20/21/22/12 pairs now call `RuntimeSupported()`).
  **APMF-B45 (F2b):** `ControlMap::EnqueueRequest` / `EnqueueCast` refuse a new claim
  (kInvalidHandle, logged once) when `RuntimeSupported()` is false or
  `hook::RefusedReason()` (`core/Hook.h`) says the 0xAD seat was refused.
  Open: REVIEW-BACKLOG APMF-B47 (a claim queued before kDataLoaded outlives a refused 0xAD install).
  **ABI v11 (2026-09-23):** `kDataLoaded` also runs `poscast::Install()` and
  `spacequery::Install()`, and both revert and `kPreLoadGame` call
  `poscast::ResetAll()` BEFORE `mainthread::Discard()`. Those two Installs carry two
  more inline copies of the same exact-version predicate (five copies now).
  Co-save (ABI v11): `OnSave` also writes `poscast::SaveMarkers` (record `'XMRK'`), `OnLoad`
  dispatches `'XMRK'` to `LoadMarkers`, `OnRevert` calls `RevertMarkers` (must stay before the
  load callback, which SKSE guarantees), and `kPostLoadGame` POSTS `SweepCarriedMarkers` to the
  main-thread pump (review F4), so it runs on the first player-Update after the load.
  **Stability H1 / H2 (2026-11-16):** `kDataLoaded` runs `combatops::Install()` BEFORE `combatentry::hold::Install()`
  (the hold's `StopCombatAvailable()` and so the substrate's install ask `combatops::Available()`). The `kSaveGame`
  case is a braced block: `combatops::FlushForSave()` FIRST (every pending StopCombat answered, the still open ones inline, before the write), then
  a `combatops::SyncScope` for the rest of the case (the substrate's closes / drops and the anchor clean then stop
  combat inline). `kPreLoadGame` calls `castproxy::PreLoadUnteach()` right after `ReleaseAll` and BEFORE
  `castproxy::ResetAll()` (APMF-B48: the posted Unrefs are discarded, so the un-teach must be synchronous and
  must still see the slot owners), and `combatops::ResetAll` with the other resets (before the Discard); the revert
  callback calls `combatops::ResetAll` too. **What breaks:** moving `PreLoadUnteach` after `ResetAll` (no owners left
  to walk) or the flush after the substrate's restore (a queued free misses the save).

### `native/APMF_API.h` — the inter-plugin C-ABI contract (shared with clients)
The ONLY file a client shares with APMF. POD structs of function pointers
(`APMF_API_v1`: `Request`/`Release`; `APMF_API_v2`: + `RequestEx` carrying the POD
`APMF_Param`; `APMF_API_v3`: + `Repoint` = re-point an existing claim's param in place,
same handle; `APMF_API_v4`: + `SetSpellAllowList`; `APMF_API_v5`: + `RequestCast` with
the rich `APMF_CastRequest`; `APMF_API_v6`: + `GetCastProxy`/`IsCastActive`;
`APMF_API_v7`: + `SetEquipSet` — the ch.17 equip-authority DECLARATION, plus
`kIntent_EquipAuthority = 17`, the `EquipAuthFlags` bits and `kMaxEquipSet`;
`APMF_API_v8`: + `SetEquipSetEx` — the same declaration with a HAND per item via
the 8-byte POD `APMF_EquipEntry{form@0, slot@4 (EquipSlot: Default 0/Right 1/Left 2),
reserved[3]@5}`, static_assert-pinned, + `IsEquipAuthorityEnforced` (installed AND not
INI-observe-only), plus `kEquipAuth_DenyPlayerMenu = 1<<3`; `APMF_API_v9`: +
`SetEquipScope(Handle, const APMF_EquipScope*)` — SCOPE the claim to OWNED and DENIED
`EquipCategory` masks (Armor 1<<0 / Shield 1<<1 / Right 1<<2 / Left 1<<3 / Ammo 1<<4 /
Light 1<<5, `kEquipCat_All` 0x3F) via the 16-byte POD `APMF_EquipScope{owned@0, denied@4,
reserved[2]@8}`, static_assert-pinned; nullptr resets to `{All, 0}` == v8; unknown bits
masked + logged once per handle); **ABI v10 adds NO struct and NO fn-pointer slot at all** --
`kIntent_Travel = 19` (ch.19) plus the `TravelFlags` bits ride the EXISTING
`RequestEx`/`Repoint`/`Release` slots, so a v9 client is byte-unaffected and the newest
struct stays `APMF_API_v9`; intent 18 is deliberately SKIPPED, reserved for the unauthored
ch.18 attack-selection spec); **ABI v12 adds `APMF_API_v12 : APMF_API_v11` with ONE slot,
`GetTravelLegState(FormID, APMF_TravelLegInfo*)`, the 72-byte POD `APMF_TravelLegInfo` (size
field first, static_assert-pinned; +60 ownerHandle, +64 blocker, +68 blockerKind), the
`TravelLegState` and `TravelBlocker` enums, and the travel gait bits
`kTravel_SpeedSet` (1<<2) + `kTravel_SpeedMask` (bits 3-4 = the engine's PreferredSpeed)**;
**ABI v18 adds `APMF_API_v18 : APMF_API_v12` with TWO slots, `GetLineOfSight(viewer, target,
APMF_LosInfo*)` (any thread, lock-free) and `SenseActor(const APMF_AwarenessQuery*,
APMF_AwarenessResult*)` (main thread only), the PODs `APMF_LosInfo` (24 B), `APMF_AwarenessQuery`
(32 B), `APMF_AwarenessResult` (48 B), the enums `LosVerdict`, `LosWhy`, `TargetPinFlags`,
`AwareSense`, `AwareFlags`, `AwareDetail`, the `kLos*` / `kAware*` timing and range constants,
`kCastFlag_OwnLineOfSight` (CastFlags bit 6) and `kTargetPin_OwnLineOfSight` (kIntent_TargetPin
param.ival bit 0)** (core/Sightline.h, core/Awareness.h); **ABI v19 adds `kIntent_CombatApproach = 24`,
`CombatApproachFlags` (`kApproach_Hold`), `CombatApproachState` (0-13), the POD `APMF_CombatApproachInfo`
(48 B, size rule frozen at `kCombatApproachInfoV19Size`) and `APMF_API_v19 : APMF_API_v18` with ONE slot,
`GetCombatApproachState(actor, APMF_CombatApproachInfo*)` (any thread)** (channels/CombatApproach.h);
**ABI v20 adds `kCastFlag_FloorSpellsOnly` (CastFlags bit 7) only; ABI v21 adds `kIntent_CastGuard = 25` (ch.25)
and the `CastGuardFlags` (`kCastGuard_LineOfFire` 1<<0, `kCastGuard_ChannelRight` 1<<1, `kCastGuard_ChannelLeft`
1<<2, `kCastGuard_All` 0x7) and NOTHING else: no struct, no slot (core/CastGuard.h). To stay under 2500 lines the
v21 change also folded the v13..v16 history paragraphs into one (comments only)**; **ABI v22 (2026-10-12, weighting
phase 1) adds `kIntent_EquipPreference = 26` (ch.26), `EquipPrefFlags` (`kEquipPref_Force` 1<<0), the step constants
`kEquipPrefStepRel` (0.05) / `kEquipPrefStepAbs` (0.01), `kMaxEquipPreference` (8), the 8-byte POD
`APMF_EquipPrefEntry{form@0, slot@4, rank@5, reserved[2]@6}`, `EquipPrefState` (0-8), the 64-byte POD
`APMF_EquipPrefInfo` (size rule at `kEquipPrefInfoV22Size`) and `APMF_API_v22 : APMF_API_v19` with TWO slots,
`SetEquipPreference(handle, entries, count)` and `GetEquipPreferenceState(actor, APMF_EquipPrefInfo*)`** (core/EquipPreference.h);
**ABI v24 (2026-10-13, ch.12 idle state) adds `IdleState` (0-10), `IdleUnconfirmable` (0-6), `IdleEnd` (0-5),
`kIdleInfo_Carried`, the informational `kIdleConfirmWindowMs` (3000, static_assert-tied to `Idle.cpp`'s `kConfirmWaitMs`) /
`kIdleStateGraceMs` (10000) / `kIdleMsNone`, the 60-byte POD `APMF_IdleStateInfo` (size rule at `kIdleStateInfoV24Size`)
and `APMF_API_v24 : APMF_API_v22` with ONE slot, `GetIdleState(handle, APMF_IdleStateInfo*)` (any thread)**
(channels/Idle.h). **ABI v25 (2026-10-14, ch.17 entry instance) adds NO struct and NO slot:
`kEquipEntry_HasUid` (reserved[0] bit 0) + the uid in `APMF_EquipEntry::reserved[1..2]` and the inline
helpers `SetEquipEntryUid` / `EquipEntryUid`** (Docs/APMF_API-REFERENCE.md#abi-v25-equip-instance).
**ABI v26 (2026-10-19, ch.27 substrate state, ClickUp 86e3pu939) adds `SubstrateState` (None 0 / Held 1 / Real 2 /
Anchor 3) and `APMF_API_v26 : APMF_API_v24` with ONE slot, `GetSubstrateState(actor)` (any thread, lock-free)**
(channels/CombatSubstrate.h `StateOf`; Docs/APMF_API-REFERENCE.md#abi-v26-substrate-state).
**ABI v27 (2026-10-19, ch.27 substrate availability, round R1) adds `APMF_API_v27 : APMF_API_v26` with ONE slot,
`IsSubstrateAvailable()` (any thread, one load of `combatsubstrate::Installed()`)** (Docs/APMF_API-REFERENCE.md#abi-v27-substrate-available);
v27 had been left free for the per-item equip deny (86e3t8w23), which moves to v28. The header is 2542 lines after
v27 (still over the 2500 backstop; reported again, not split inside the task).
**ch.24 STALL FLOOR, 2026-11-23 (`feat/approach-point`, no ABI change):** `channels/CombatApproach.cpp` Poll does not run
the 3 s EngineDropped floor while `Actor::IsAnimationDriven()` (a scripted move), capped at `kAnimExcuseMs` in total since the engine's last real update (review P1); the graph read is made before `g_entryMx` is taken (review P3);
`Entry::animSinceMs / animLastMs / animSaved` are game-thread only. What breaks: reading the graph variable from a seat
(combat thread) instead of Poll; removing the cap (an actor stuck animation driven would never end by the floor).
**ABI v39 (2026-11-11, `feat/approach-point`) adds ONE `CombatApproachFlags` bit, `kApproach_Point` (1 << 1): the ch.24
bound centred on `param.pos` (target must be 0). No struct, no slot. `channels/CombatApproach.cpp`: `Entry::point` /
`Entry::pointSpace` (the actor's cell space at the claim's first sweep), `Apply` stores the point, the sweep (`Poll`)
takes the point as X instead of resolving a reference and ends the claim as TargetLost when the actor's space is no
longer the point's; the seats are untouched (they only ever read `Entry::want`). `core/ControlMap.cpp` refuses a point
claim with a target or a non-finite pos. What breaks: the re-point guard in the sweep compares flags and, for a point
claim only, the point BITWISE (a float compare would stall a NaN re-point instead of ending it Refused); a point is
refused at the call AND in the sweep unless `combatapproach::PointInBounds` (every |coordinate| <= 4,000,000, review
F2-1: a finite 1e30 would overflow the distance math); an APMF < v39
must keep refusing target 0, which is what makes the bit safe to send to an old Harbinger.**
**ABI v44 (2026-11-11, ch.31 POWER ATTACK) adds `kCombatMove_PowerAttack` (5), `kCombatMoveWhy_GuardHeld` (21), `kCombatPowerMaxTries` (8). No struct, no slot** (`core/CombatMove.cpp` `GatherPower` + `Run`).
**ABI v43 (2026-11-11, ch.31 BLOCK) builds `kCombatMove_Block` (3) as a HELD guard (`param.fval` = the window, seconds) and adds `kCombatMove_BlockEnd` (4), `kCombatMoveState_Ended` (5), `CombatMoveWhy` 13-20, `kCombatMoveInfo_HoldLive` / `_BlockedAHit` / `_ReRaised` and the `kCombatBlock*` constants. No struct, no slot** (see `core/CombatMoveBlock` below).
**ABI v38 (2026-11-11, `kIntent_CombatMove`, ch.31) adds intent 31 (rides `RequestEx`; a one-shot, never a claim, the
v28 shape), `CombatMove` (Bash 1 / PowerBash 2 / Block 3 RESERVED), `CombatMoveState` (Unknown 0 / Queued 1 / Started 2 /
Refused 3 / Failed 4), `CombatMoveWhy` (0-12), `kCombatMoveInfo_*`, the 64-byte POD `APMF_CombatMoveStateInfo`,
`kServePending_CombatMoveRoom` and `APMF_API_v38 : APMF_API_v37` with ONE slot, `GetCombatMoveState`** (see
`core/CombatMove` below).
**ABI v28 (2026-10-19, `kIntent_Place`, MFO town phase 2) adds intent 28 (rides `RequestEx`; a one-shot, never a
claim), `PlaceFlags` (OnlyIfUnloaded / RefuseIfPlayerPresent / SetYaw), `PlaceState` (Unknown 0 / Queued 1 / Placed 2 /
Refused 3 / Failed 4), `PlaceWhy` (0-10), `kPlaceInfo_*`, `kPlaceStateGraceMs` (30000), the 64-byte POD
`APMF_PlaceStateInfo` (size rule at `kPlaceStateInfoV28Size`) and `APMF_API_v28 : APMF_API_v27` with ONE slot,
`GetPlaceState(handle, APMF_PlaceStateInfo*)` (any thread)** (core/Place.h; Docs/APMF_API-REFERENCE.md#abi-v28-place).
The per-item equip deny (86e3t8w23) moves to v29. The header is 2661 lines after v28 (over the 2500 backstop,
reported again, not split inside the task).
**ABI v29 (2026-10-25, client facet priority, ClickUp 1dfcuabbh1e) adds `ClientFacet` (`kFacet_Target` 0 ..
`kFacet_EquipArmor` 9, the `sources::Facet` numbering, pinned by a static_assert in core/Sources.cpp),
`kFacetPriorityUnknown` (-1) and `APMF_API_v29 : APMF_API_v28` with ONE slot, `GetClientFacetPriority(facet)` -> the
CALLING client's priority 0..100 (0 = off), any thread, read-only** (Docs/APMF_API-REFERENCE.md#abi-v29-client-facet-priority).
It took v29, so the per-item equip deny (86e3t8w23) moves to v30. The header is 2708 lines after v29 (over the
2500 backstop, reported again, not split inside the task).
**ABI v30 (2026-10-25, ch.19 cross cells) adds `kTravel_CrossCells` (TravelFlags bit 5, static_assert in
channels/Travel.cpp next to `CrossCells`) and NO slot: the served object stays `APMF_API_v29`, `abiVersion` reports 30**
(Docs/APMF_API-REFERENCE.md#abi-v30-travel-cross-cells; ch.19 What breaks (6b)). It took v30, so the per-item equip
deny (86e3t8w23) moves to v31. The header is 2724 lines after v30 (over the 2500 backstop, reported again, not split
inside the task).
**ABI v31 (2026-10-27, claim end reason, `fix/apmf-hold-repin-nopath`) adds `ClaimEndReason` (`kClaimEnd_None` 0 ..
`kClaimEnd_NotATarget` 11) and `APMF_API_v31 : APMF_API_v29` with ONE slot, `GetClaimEndReason(handle)`, why Harbinger
ended a ch.20 / ch.21 claim; any thread, a copy under a leaf mutex** (Docs/APMF_API-REFERENCE.md#abi-v31-claim-end-reason).
The records live in channels/CombatEntry.cpp (`RecordClaimEnd` / `ClaimEndReason`, `g_endMx`, 256 kept, cleared by
`combatentry::ResetAll`), written where the release is queued: ch.21 `EndClaim`, ch.20 `Poll`'s end and `EndHeld`. It
took v31, so the per-item equip deny (86e3t8w23) moves to v32. The header is 2770 lines after v31 (over the 2500
backstop, reported again, not split inside the task).
**ABI v32 (2026-11-02, `fix/castguard-town-friendly-hits`) adds `kCastGuard_Bystanders` (CastGuardFlags bit 3,
`kCastGuard_All` 0x7 -> 0xF) and NO slot: the served object stays `APMF_API_v31`, `abiVersion` reports 32.** The bump is
needed: an APMF < v32 REFUSES a guard claim carrying an unknown bit, so a client must see `abiVersion >= 32` before it
sets bit 3 (MFO requests its minimum ABI, so the bump does not null an older client). It took v32, so the per-item
equip deny (86e3t8w23) moves to v33. The header is 2794 lines after v32 (over the 2500 backstop, reported again, not
split inside the task). The header
is at 2520 lines after v26 (OVER the 2500 backstop; reported, not split inside the task) and `core/ControlMap.cpp`
at 2499: the next change to either plans a split first.
To stay under 2500 lines the v24 change first moved three long-form blocks (v18 own ray,
SenseActor senses, v22 equip preference) to `Docs/APMF_API-REFERENCE.md`, comments only, the
`Intent` enum, `Handle`, and the exported query-fn name. No C++ class / STL / vtable
crosses the boundary. **Companion docs (2026-10-12, marth: historical notes go to a note file):** the header
keeps a concise contract comment on every declaration and a `// History: Docs/APMF_API-HISTORY.md#<anchor>` or
`// See Docs/APMF_API-REFERENCE.md#<anchor>` pointer where text moved; `Docs/APMF_API-HISTORY.md` holds the
historical notes and `Docs/APMF_API-REFERENCE.md` the long-form explanations, verbatim and anchored per symbol.
A header comment change is still a byte-shared change (MFO mirrors the file); keep both docs in step with any
moved text. **The current `kABIVersion` is stated ONLY in the header**
(INVARIANTS #14b — this line said 3 while the header was at 6).
- **What breaks:** APPEND-ONLY forever (#14/#14a). Never reorder/change a shipped
  `Intent` value, struct, or fn-pointer slot — a v1 client must keep working. New ABI
  = a new `APMF_API_vN` whose leading members mirror v(N-1) exactly (prefix
  extension), + appended slots; `APMF_Param` grows only at the END. A client (MFO)
  and APMF are separately built DLLs; this header + `APMF_GetInterface` are the ONLY
  seam. APMF carries zero client-specific code.

### `native/core/ClientAPI.{h,cpp}` — the C-ABI implementation
The exported `APMF_GetInterface(abiVersion)` hands over the static POD newest-struct
object (`APMF_API_v19` since ABI v19 — read the header, not this line) as a base
`APMF_API_v1*`; a client casts up to the newest struct it uses. It returns **nullptr**
when the client asks for a version NEWER than this APMF implements (`:125-128`), which
is why a needless `kABIVersion` bump is expensive (INVARIANTS #14b). Its
`Request`/`RequestEx`/`Release`/`Repoint`/`SetSpellAllowList`/`SetEquipSet`/`SetEquipSetEx`/
`SetEquipScope` fn-pointers forward to `ControlMap::EnqueueRequest/Release/Repoint/SetSpellAllowList/
SetEquipSet/SetEquipSetEx/SetEquipScope` (Request == RequestEx with a null param; `SetEquipSet` is
`SetEquipSetEx` with every slot Default); `IsEquipAuthorityEnforced` → `equipsink::Enforcing()`.
`MinReleaseForAbi` names the first release per ABI (v7..v10 = "0.9.5", `core/ClientAPI.cpp:226-229`; REVIEW-BACKLOG APMF-B10 CLOSED 2026-10-06).
ABI v11 adds `FindEmptySpace` / `FindHostilesInSpace` → `core/SpaceQuery.cpp` (each a
`try/catch(...)` returning `kQuery_Failed`), and `MinReleaseForAbi(11)` = `0.9.8`.
ABI v12 adds `GetTravelLegState` → `travel::GetLegState` (`channels/Travel.cpp`, a
`try/catch(...)` returning `kLeg_None`), and `MinReleaseForAbi(12)` = `0.9.8` (v11 and v12
ship together; both static_assert pairs pin the prefix ends).
ABI v18 adds `GetLineOfSight` → `sightline::GetLineOfSight` (a `try/catch(...)` returning
`kLos_Unknown`) and `SenseActor` → `awareness::SenseActor` (`kQuery_Failed`); the object is an
`APMF_API_v18` now (a third static_assert pair pins the v12 prefix end), and
`MinReleaseForAbi(18)` names "the first release after 0.9.11" until the cut.
ABI v19 adds `GetCombatApproachState` → `combatapproach::GetState` (a `try/catch(...)` returning
`kApproachState_None`); the object is an `APMF_API_v19` (a fourth static_assert pair pins the v18 prefix
end), and `MinReleaseForAbi(19)` shares v18's placeholder until the cut.
ABI v21 (ch.25 `kIntent_CastGuard`) adds no slot: `MinReleaseForAbi(21)` = "the first release after 0.11.4"
until the cut.
ABI v22 (ch.26 equip preference) adds `SetEquipPreference` -> `equippref::Set` and `GetEquipPreferenceState` ->
`equippref::GetState` (each `try/catch(...)`); the object is an `APMF_API_v22` (a static_assert pair pins the v19
prefix end); `APMF_Release` also calls `equippref::Forget(handle)`; `MinReleaseForAbi(22)` = "the release after
0.13.0" until the cut.
ABI v24 (ch.12 idle state) adds `GetIdleState` -> `idle::GetState` (`try/catch(...)` returning `kIdleState_Unknown`); the
object is an `APMF_API_v24` (a static_assert pair pins the v22 prefix end); `RequestEx(kIntent_Idle)` calls
`idle::NoteFiled` after the enqueue (insert-only: Pending), `Repoint` calls `idle::NoteRepoint` BEFORE
`EnqueueRepoint` (so the game thread's play of the new param always lands after it), `Release` calls
`idle::NoteReleased`; `MinReleaseForAbi(23/24)` = "0.13.1" until the cut.
ABI v26 (ch.27 substrate state) adds `GetSubstrateState` -> `combatsubstrate::StateOf` (`try/catch(...)` returning
`kSubstrateState_None`); the object is an `APMF_API_v26` (a static_assert pair pins the v24 prefix end);
`MinReleaseForAbi(25/26)` stays the default ("a release newer than this one") until the cut names it.
ABI v27 (ch.27 substrate availability) adds `IsSubstrateAvailable` -> `combatsubstrate::Installed()` (`try/catch(...)`
returning false); the object is an `APMF_API_v27` (a static_assert pair pins the v26 prefix end); `MinReleaseForAbi(27)`
is the default too.
ABI v28 (`kIntent_Place`): `Request` / `RequestEx` DIVERT intent 28 to `RequestPlace` BEFORE the control map (which has
no channel for it): a handle from `ControlMap::NextHandle()`, `sources::NoteClientRequest` first, then
`place::Enqueue(h, actor, param, sources::ClientForHandle(h))` (the client captured at the call); a synchronous refusal
calls `sources::ForgetHandle(h)` and returns `kInvalidHandle`. `GetPlaceState` -> `place::GetState` (`try/catch(...)`
returning `kPlaceState_Unknown`); the object is an `APMF_API_v28` (a static_assert pair pins the v27 prefix end);
`MinReleaseForAbi(28)` is the default.
ABI v29 (client facet priority, 2026-10-25, ClickUp 1dfcuabbh1e) adds `GetClientFacetPriority(facet)` ->
`sources::CallerPriority(_ReturnAddress(), facet)` (`try/catch(...)` and a facet >= `kFacetCount` return
`kFacetPriorityUnknown` -1); the object is an `APMF_API_v29` (a static_assert pair pins the v28 prefix end);
`MinReleaseForAbi(29)` is the default. What breaks: the slot must stay a direct exported body (its own
`_ReturnAddress()` is what names the caller; a wrapper or a forwarding thunk would name APMF and hand back the
client default).
ABI v31 (claim end reason, 2026-10-27) adds `GetClaimEndReason(handle)` -> `combatentry::ClaimEndReason` (a throw
returns `kClaimEnd_None`); the object is an `APMF_API_v31` (a static_assert pair pins the v29 prefix end);
`MinReleaseForAbi(31)` = "0.15.2".
ABI v32 (`kCastGuard_Bystanders`, 2026-11-02) adds no slot, and `MinReleaseForAbi(32)` = "0.16.0".
ABI v35 (the claim dry run, 2026-11-09, MFO-B2, `feat/apmf-claim-dryrun`) adds `CanServe(query, out)` ->
`APMF_CanServe` (`core/ClientAPI.cpp:381`): it builds an `apmf::ServeCheck` and runs the REAL call's enqueue in check
mode (`kServeCall_RequestEx` -> `EnqueueRequest`, or `place::Enqueue` for `kIntent_Place`, the same diversion
`RequestEx` makes; `kServeCall_RequestCast` -> `EnqueueCast`), then fills `APMF_ServeInfo` (verdict, refusal, why,
pending, `facets` = `sources::FacetMaskForIntent`, `offFacets` = facets where `sources::CallerPriority(_ReturnAddress())`
is 0). The object is an `APMF_API_v35` (a static_assert pair pins the v34 prefix end); `MinReleaseForAbi(34/35)` =
"0.18.0" (0.18.0 was not cut when v35 was written: confirm at the cut). What breaks: the slot must stay a direct
exported body (its `_ReturnAddress()` names the caller for `offFacets`, the v29 rule); everything is computed before
`*out` is written so a throw writes nothing.
The "client too new" null (`abiVersion > kABIVersion`) logs the running APMF version
(`SKSE::PluginDeclaration::GetSingleton()`) and `MinReleaseForAbi(abi)` — a table that must
be extended on every `kABIVersion` bump.
`RequestEx`/`Repoint` copy the client's `APMF_Param` synchronously (never retained).
`Repoint(handle,param)` updates a live claim's param + re-points its channel if it
owns it — no release/re-request (the "own the gambit" retarget primitive).
- **What breaks:** the exported fn must stay `extern "C"` + undecorated
  (`APMF_GetInterface`) or clients' `GetProcAddress` fails. Every exported body is a
  `try/catch(...)` — NO exception may unwind across the client DLL (#14). The enqueue
  path is the ONE control path (the hotkeys use it too) — never add a parallel one.

**ABI v50 (H-C1):** `CanServe` ORs `kCastSeat_CarrierRow` when `castclassify::CarrierArmed()`. `MinReleaseForAbi` names 49
(reserved, not implemented) and 50.

### `native/core/ControlMap.{h,cpp}` — the multi-NPC engine (Phase 1 heart), RCU snapshot
`unordered_map<FormID, NpcCtl>` published as an immutable `shared_ptr<const MapType>`
generation (each NpcCtl = engaged channels + per-channel client claims + captured
package; each `Claim` carries its `APMF_Param`). `EnqueueRequest` (takes
`const APMF_Param*`, copied; REFUSES `kIntent_EquipAuthority` with `kInvalidHandle` while
`equipsink::Installed()` is false — logged once with `NotInstalledReason()` — so a client
never holds a ch.17 claim the seat cannot enforce; ABI v11: a `kIntent_Cast` param with
`kCastFlag_AtPosition` is diverted to `poscast::Enqueue` and NEVER becomes a claim, and
`EnqueueCast` refuses that bit by name) / `Release` / `EnqueueRepoint` (any thread; brief queue
lock, atomic handle), `Drain` (WRITER thread, once/frame: copy `m_current` into a
private working map, apply `kRequest`/`kRelease`/`kRepoint` ops + sweep unloaded,
then `Publish()` a NEW snapshot ONLY if something changed), `OnActorUpdate` (ANY
thread — the `Character` `0xAD` seat is field-proven multi-thread, `[threadcheck]`:
relaxed `m_anyControlled` check → acquire-load a LOCAL snapshot copy → one hash
lookup on that frozen generation → tick engaged → `obsTick.fetch_add`, the one
reader-mutable field, a `mutable std::atomic`), `ReleaseAll`/`Clear` (writer thread;
restore/wipe then `Publish` an empty snapshot). Arbitration by basis (higher wins,
tie → earliest); claims refcount. On a real owner change (add, release, or
`ApplyRepoint`) a parameterized channel gets `OnOwnerChanged(winner.param)`; `Engage`
gets the winning claim's param. `ApplyRepoint` updates a claim's stored param and, if
it owns the channel, re-points it in place (same handle — no release/re-engage). On a
`kIntent_Cast` claim Repoint is a HEARTBEAT: it renews the TTL and updates the non-form
param fields, but a form CHANGE is refused + logged (proxy/target/flags were resolved
against the original spell and Repoint re-runs none of that) — with the one exception
that a `kCastFlag_FromPackage` claim's heartbeat necessarily carries the PACKAGE the
client named, which the claim remembers as `Claim::castSrcForm` and accepts silently
(the stored form stays the spell APMF extracted).
**ch.17 (ABI v7/v8):** each `Claim` also carries the equip-authority DECLARATION
(`equipForms[kMaxEquipSet]`/`equipCount`, POD, appended at the end; 0 == none; ABI v8
appends the parallel `equipSlots[kMaxEquipSet]` (an `APMF_API::EquipSlot` per form, all
Default for a v7 call) and `equipBadSlots` (the once-per-handle out-of-range-slot log)).
`EnqueueSetEquipSetEx` (any thread, entries copied + clamped at enqueue; `EnqueueSetEquipSet`
packs v7 forms into it with slot Default) → `kSetEquipSet` op →
`ApplySetEquipSet` (writer: validates each slot to 0..2, else Default + one warn per handle;
stores on the claim whether or not it owns the channel;
if it IS the owner it fires `channel->OnOwnerChanged` on EVERY applied declaration,
changed or not — a client re-issuing the same set is asking for it back, and that is
a declaration, not a loop; returns "stored set changed" for the Publish gate).
**ABI v25 INSTANCE:** `PendingOp::equipInst[3*kMaxEquipSet]` (each entry's raw reserved bytes, copied at
enqueue) → `ApplySetEquipSet(..., inst, ...)` validates (only `kEquipEntry_HasUid` alone with uid != 0
names an instance; anything else non-zero = one warn per handle, read as no uid) into `Claim::equipUids[]`
(+ `equipBadInst`, appended at the END), compared for `changed`; `TryGetEquipSet` copies them to
`EquipSetView::uids[]` (appended at the END) in the same snapshot read.
**ABI v9 SCOPE:** each `Claim` also carries `equipOwned`/`equipDenied` (defaults `kEquipCat_All`/0
== v8) + `equipBadScopeBits` (the once-per-handle unknown-bit log), appended at the end;
`EnqueueSetEquipScope` (any thread, the 16-byte scope copied, nullptr == the defaults) →
`kSetEquipScope` op → `ApplySetEquipScope` (writer: masks both words to `kEquipCat_All`, stores on
the claim owner or not, logs `[ctl] … SET-EQUIP-SCOPE (h=, owned=0x, denied=0x, changed|unchanged,
owner|not owner)`; fires `OnOwnerChanged` ONLY on the owner AND ONLY on a real change — a scope is
a policy, an unchanged re-send has nothing new to enforce, unlike a re-declared set).
`TryGetEquipSet(actor, EquipSetView&)` is the seat's read: any thread, relaxed
pre-gate, one acquire-load, one lookup, the WINNING claim's set copied out BY VALUE
with its `param.ival` flags, (v8) its `slots[]` and (v9) its `owned`/`denied` — ALL FROM THE
SAME SNAPSHOT READ, so the seat never pairs a set from one generation with a scope from
another; false for an unclaimed/unloaded actor.
**ch.25 (ABI v21):** `EnqueueRequest` refuses a `kIntent_CastGuard` claim by `castguard::RefuseReason`;
`ApplyRequest` grants it a TTL (`castguard::TtlMs(param.fval)`, the cast bounds) so the generic Drain TTL pass and
Repoint renewal apply. Its readers `TryGetCastGuard` / `CastGuardActors` are declared here but DEFINED in
`core/CastGuard.cpp` (this file is near the 2500-line cap; a split is its own brief).
**ABI v28:** `NextHandle()` (header-only, any thread) hands `core/Place` a handle from the claim counter for a one-shot
that never becomes a claim; `ControlMap.cpp` is not touched (2499 lines, at the cap).
**ch.26 (ABI v22):** `EnqueueRequest` refuses a `kIntent_EquipPreference` claim by `equippref::RefuseReason`. The
declaration lives OUTSIDE the map (`core/EquipPreference.cpp`'s own snapshot, keyed by handle); the seats read the
winning claim with `TryGetOwningClaimBasis`. **D2:** `TryGetEquipSet` also copies the winning ch.17 claim's
`handle` into `EquipSetView` (same snapshot read) so the sink ranks its deny with that claim's client.
**ABI v35 (CanServe, the claim dry run):** `EnqueueRequest` / `EnqueueCast` (and `place::Enqueue`, `poscast::Enqueue`)
take a trailing `ServeCheck* dry = nullptr` (`ServeCheck` in `ControlMap.h:65`). Non-null = CHECK ONLY: every
refusal site does `if (dry) return DryRefuse(dry, code, why);` (`ControlMap.cpp:136`) under its own condition BEFORE
its log line, and an accepted check returns `kInvalidHandle` with `dry->pending = DrainPending(...)` (`:155`) BEFORE
`m_nextHandle.fetch_add`, the queue push, a post or a once-flag `exchange`. **What breaks:** (1) a NEW refusal site in
any of the four functions without its `if (dry)` line makes `CanServe` answer Accepted for a call that is refused (the
sweep: every refusal `return` in those bodies has an `if (dry)` line before it); (2) a `dry` branch placed AFTER a
side effect (a handle, a log, a once-flag) makes the dry run file or log; (3) `DrainPending` NAMES `ApplyRequest`'s
drop sites (the actor lookup, the deny-only branch, the FromPackage read, the hand collision). The two cast
predicates are SHARED helpers (`CastDrainCollides`, `CastDrainReadsPackage`, used by both), and each `ApplyRequest`
`return false` is marked `DRAIN-DROP SITE`: a new drop site needs a `ServePending` bit (append-only), a line in
`DrainPending` and the marker (APMF-B266). Docs/APMF_API-REFERENCE.md#abi-v35-can-serve.
- **What breaks:** the RCU contract (#12) — the working map/`m_index` are mutated
  ONLY on the writer thread (Drain/ReleaseAll/Clear, all the same MAIN thread; API
  calls only enqueue) and published via `Publish()`
  (`m_published.store(..., release)`); readers `acquire`-load a LOCAL `shared_ptr`
  copy and must treat every `NpcCtl` field as read-only EXCEPT `obsTick`.
  Reader-mutate anything else, or mutate the working map/index off the writer
  thread, and you race across hundreds of NPCs. The hot path (#13) must stay the
  relaxed pre-gate + ONE lookup for an uncontrolled NPC — no allocation, no all-NPC
  scan, or you tax the whole game. Handles must stay atomic-allocated so `Request`
  returns before Drain; ops FIFO. `SnapshotIsLockFree()` DISCLOSES (never assumes)
  whether the snapshot pointer is actually lock-free on the build toolchain — logged
  once at `Hook::Install`; not-lock-free is acceptable for this small map but must
  stay visible, never silent. **v9:** `owned`/`denied` MUST keep riding `TryGetEquipSet`'s
  single copy-out — a second read for the scope would let the seat see a set and a scope
  from different generations; and `ApplySetEquipScope` must keep firing `OnOwnerChanged`
  on a CHANGE only, or a scope-ticking client turns the enforce hop into a per-tick walk.

**ABI v50 CARRIER ROW (H-C1, 2026-11-30, NOT field run).** `RequestCast` refuses `kCastFlag_CarrierRow` by name after
the FireOnce block (`castclassify::CarrierArmed` / `carrier::RefuseFlags`, any thread), and `RequestEx(kIntent_Cast)` refuses
it. `ApplyRequest` decides `wantCarrier` BEFORE the two flip blocks (the bit does nothing, one WARN per actor and spell, for
a placement spell, a heal-shaped spell, a client proxy, a non-SpellItem) and passes it into both flip `Acquire` calls (the
kind is part of the pool key), with no flip it acquires a `Flip::kNone` carrier copy, pool full -> target handle invalid,
the claim drives nothing. `Claim::castCarrier` -> `CastSeatClaim::carrier` at the three fill sites (the seats read the field,
never the flag). The carrier line `[ch.8b carrier] ... drives carrier copy ...` carries the capacity sentence computed for
the COPY (a WARN "NO ITEM WILL BE BUILT" when it refuses, the claim is not dropped). `PostCarrierTeach` after the claim's
`push_back`: teach strictly after Publish, and only while the PUBLISHED snapshot still has a carrier claim driving it.
Extension point: to refuse one more flag pair at the call, edit `carrier::RefuseFlags` in `core/CarrierLogic.h`.
What breaks: a seat reading the raw flag instead of `carrier`, a carrier teach not deferred past Publish (T1).
`ControlMap.cpp` is past the 2500 backstop (relaxed until the next major): no split inside a task.

### `native/core/AvLedger.{h,cpp}` — co-saved AV override ledger
`(FormID, ActorValue) -> {prev, applied}`, co-saved via SKSE serialization (unique
ID `'APMF'`, record `'AVOV'`). `av::Override(id,actor,av,val)`/`av::Restore(id,actor,
av)` (the AV channels call these, not raw SetActorValue), `Save`/`Load(intf,version)`/
`ApplyPending`/`Revert`.
- **What breaks:** the ANTI-STRANDING backbone (#15). A persisted AV written raw
  (bypassing the ledger) is stranded on save-while-engaged + reload. `OnSave` writes
  it, `OnLoad(version)`→pending, `kPostLoadGame`→`ApplyPending` restores + clears,
  `OnRevert` wipes. H4 (2026-11-16): `Load` skips (and counts, one WARN) an entry whose stored actor-value index is
  at or past `ActorValue::kTotal` (164), after reading the whole entry so the stream stays aligned. CLOBBER GUARD: restore only when the AV still equals `applied`
  (else a quest/mod's newer value wins). Keys by `(FormID, AV)` — one channel per AV.
  Only AV channels are co-saved/save-safe; Equipment mutates persisted inventory but
  is NOT co-saved (must not be held across a save — #15). Game/main-thread only.

### `native/core/Hook.{h,cpp}` — the central seat
`Character` + `PlayerCharacter` vtable patched once at index **`0x0AD`**
(`Actor::Update(float)`); the thunk calls the original, then
`Arbiter::OnActorUpdate(this)`. ONE step runs before the original since 2026-12-22: `BeforeEngineUpdate` ->
`stance::PreUpdate`, plain writes to two INPUTS the engine's sneak reconciler reads inside that same update (ch.3). The PlayerCharacter seat also calls
`Arbiter::OncePerFrame()` → `ControlMap::Drain()` (once/frame, on the single WRITER
thread — Drain publishes an RCU snapshot; `ControlMap`'s readers are NOT confined to
this thread, see #12). `[threadcheck]` (retired to an informational one-time log,
2026-09-02): confirms the `Character` seat runs on a different thread than the
`PlayerCharacter`/Drain seat — expected post-RCU, no longer a warning. `Install()`
also logs, once, whether the RCU snapshot pointer is actually lock-free on this
toolchain (`ControlMap::SnapshotIsLockFree()`) — disclosed, never assumed.
Refused off exactly 1.6.1170 / 1.5.97 / 1.7.104, VR included (G1 2026-10-04, F2b 2026-10-05,
`allowance::RuntimeSupported()`); a refusal is recorded for `hook::RefusedReason()` (APMF-B45). Installed once. `OnMainThread()` (ABI v11) compares the calling thread
with the id the PlayerCharacter seat records (`g_drainThreadId`); the space queries
refuse to run when it is false.
- **What breaks:** the index `0x0AD` is the whole version-robustness thesis
  (design.md §3) — do NOT swap it for a call-site offset. The original must run
  before every step that reads, asks or arbitrates (we act on top of the real AI tick, never instead of it). The named
  exception is `BeforeEngineUpdate`: an input write the original itself reads. Written after the original instead, a
  fresh combat controller (its byte born 0) would stand a sneaking follower up for a frame. Never put anything else
  there, and never let it call the engine. If you hook a
  non-virtual (`EvaluatePackage`) instead, you reintroduce version fragility.
  Every NPC routes through this thunk each frame — keep it cheap (identity
  compare + early-out; see Arbiter). Do NOT re-tighten `[threadcheck]` back into a
  race warning without re-verifying `ControlMap` is still RCU-safe first.
- **P0 OVERLAP PROBE (2026-11-16, stability audit P0 / H1, PASSIVE).** `g_inNpcUpdate` counts threads inside the
  Character thunk (RAII around `func` + `OnActorUpdate`), `g_inCombatUpdate` threads inside the OUTERMOST Harbinger
  0xE4 layer (`hook::CombatUpdateEnter/Leave`, from `channels/TargetPin.cpp` `E4Outer`). `hook::Sample(Site)` (MAIN)
  reads both at the pump's begin / end and at every Harbinger main-thread combat call (StartCombat: ch.21 `Enter`, the
  substrate's `Enter`; RemoveTarget: `RemoveTargetLocked`; a StopCombat made on main: `combatops` save / fallback road;
  the anchor's MoveTo / SetPosition; the kSaveGame flush). `OverlapHeartbeat` prints ONE `[overlap]` line every 60 s,
  zeros included (samples / NPC 0xAD in flight / UpdateCombat in flight, per site, window + session), and names an
  overlap AT a Harbinger combat call. WHY: the frame job graph is kicked BEFORE the player update (Main::Update AE
  0x64613A / 0x64613F, SetEvent), the "Actor update" list (NPC 0xAD) runs beside it, and PlayerCharacter::Update
  signals its mid-point event (AE 0x7330E7 -> 0x733D10) before this thunk's pump runs, so "Combat and magic" (0xE4)
  may start while the pump still runs. **What breaks:** a counter must stay RAII-balanced (an unbalanced one reads as
  a permanent overlap); never sample from a worker (the sample means "main met it").
- **M5/H EXCEPTION GUARD (2026-11-16; per subsystem since review F2 of 75e1f75).** The guards that STOP something
  live in `core/Arbiter.cpp`: every subsystem call of `OncePerFrame` and every sub-stage of `OnActorUpdate` run
  through `APMF_FRAME_STAGE(call)` / `APMF_ACTOR_STAGE(call)` (a static `Stage` per call site, named by the call's own
  text): an exception logs ERROR naming it and stops ONLY that subsystem for the session, never retried.
  `ControlMap::Drain` and `mainthread::Pump` are `FrameCritical`: they keep running every frame; if one throws, every
  claim is released ONCE (`ControlMap::ReleaseAll`, guarded) so controlled actors fall back to the engine AI (ERROR,
  rate-limited 10 s). A posted task that throws is caught by itself inside `mainthread::Pump` (core/MainThread.cpp);
  the rest of the batch still runs. The two thunks here keep a try/catch only as a BACKSTOP (ERROR once per seat,
  nothing stopped). The engine's original is OUTSIDE the try and always runs. **What breaks:** do not move
  `func(...)` inside the try (the engine's own code must never be caught or skipped); do not turn a stop into a retry
  (principle 7); a new OncePerFrame call goes through `APMF_FRAME_STAGE` (a bare call takes the whole frame's later
  subsystems with it only as far as the backstop, which stops nothing but skips the rest of that frame). Known
  residual: a stopped subsystem's own engine-facing state stays as it was (e.g. a stopped `combatsubstrate::Poll`
  leaves its slots' denies standing); the ERROR names it. SEH (an access violation) is not caught.

### `native/core/Channel.h` — the channel interface
`Channel` = `Name`/`ChannelNo`/`ServesIntent`/`Hotkeys`/`Engage`/`Tick`/`Release`.
Per-NPC lifecycle (no global `engaged` flag — the ControlMap refcounts claims and
calls `Engage/Tick/Release(RE::FormID id, RE::Actor* actor)` keyed by the NPC). A
channel keeps its own per-NPC state map. `Hotkey{code,label}`.
- **What breaks:** key per-NPC state by `id`, NOT `actor->GetFormID()` — `actor` MAY
  BE NULL (a deleted form), and the channel must still erase/clean its entry then; do
  engine writes only when `actor` is non-null. Guarding the whole body on
  `if (actor)` leaks the state map on a deleted actor.
- **What breaks:** `Tick` default is EMPTY on purpose — a real block (APMF is the
  gatekeeper: block the foreign input at its source) does no per-tick work
  (design.md §1a rule 3, INVARIANTS #1). If you make channels do per-tick work by
  default you invite the re-assert loop, which is a FAILED block. Only a
  known-incomplete block overrides `Tick` as a flagged stopgap (today: `Headtrack`).

### `native/core/Registry.{h,cpp}` — the channel list + self-registration
`Registry::Get()` (Meyers singleton), `Register`, `All`, `ChannelForIntent`,
`ChannelForHotkey`. `APMF_REGISTER_CHANNEL(Type)` macro + `AutoRegister<T>` construct
a program-lifetime instance and register it at load. The list is immutable after
load, so `ChannelForIntent` is safe from the client's worker thread (#12).
- **What breaks:** channels self-register via a file-scope static initializer.
  This works ONLY because every `.cpp` links directly into the DLL target (CMake
  GLOB, no intermediate static archive) — see INVARIANTS #9. If you ever wrap
  `channels/` in a static library, unreferenced initializers get stripped and
  channels silently vanish. Registration order is load-order-undefined; never
  assume a channel index.

### `native/core/Arbiter.{h,cpp}` — coordinator + test surface
`Arbiter::Get()`. Thin façade the hook/input/plugin call: `OnActorUpdate` /
`OncePerFrame` / `ReleaseAll` delegate to `ControlMap`. Owns the crosshair TEST
SURFACE: `DispatchHotkey` resolves the aimed NPC and toggles a test claim for that
key's channel (its own `m_testHandles` map), and a dedicated key (Numpad0) releases
all. Multi-NPC: aim + key ADDS an NPC; aim another + key adds it too.
- **What breaks:** the test surface drives the SAME `ControlMap` enqueue path the
  C-ABI uses — one control path, never a parallel one. `m_testHandles` is
  input-thread (main) only. Real driving is the client API, not this.

### `native/core/MainThread.{h,cpp}` — confirmed-main-thread task pump (feat/cast-act)
`Post(fn)` (any thread, mutex-guarded push) / `Pump()` (drains a local swap, FIFO,
runs every queued task once) / `Discard()` (drops the queue WITHOUT running it and
returns the count -- called from `plugin.cpp`'s kPreLoadGame and revert handlers so a
task posted by a teardown `Release` cannot survive the world swap and fire against the
NEW world; nothing Pumps between pre-load and the first post-load player Update). Called from `Arbiter::OncePerFrame` right after
`ControlMap::Drain()` -- reuses the SAME confirmed-main `PlayerCharacter` 0xAD seat
`core/Hook.cpp` already proved single-threaded, rather than trusting SKSE's
`TaskInterface::AddTask` (MFO's own hard lesson: AddTask does not reliably land on
a main-thread-safe seat for equip/3D work).
- **What breaks:** `Pump()` must ONLY be called from that one confirmed seat, never
  from `OnActorUpdate` (field-proven multi-thread, INVARIANTS #4/#12). A task
  Post()'d during `Pump()` runs on the NEXT `Pump()`, never re-entrantly.
- **THE SAVE DRAIN (2026-11-16, `fix/save-drain`; INVARIANTS "THE POSTED QUEUE AT A SAVE"; NOT merged, NOT field run).**
  `DrainForSave()` is called FIRST in `plugin.cpp`'s kSaveGame case (only when `hook::OnMainThread()`), in front of
  `combatops::FlushForSave`. One swap; it runs the FIFO prefix of the batch up to the first `PostAfterDrain` task and
  puts that task and everything behind it back at the front of the live queue; it refuses before the first `Pump()`
  after a `Discard()` and from inside a posted task. `PostAfterDrain(fn)` is `Post` for a task that must not run before
  the NEXT `ControlMap::Drain` published (ch.19 `FreeSlot` and `RetireMarkerLater`). The queue holds `Task{fn,
  afterDrain}`; `RunBatch` is the one per-task guard both `Pump` and the drain use.
  **What breaks:** (1) calling `DrainForSave` after `FlushForSave` or inside the `SyncScope`: a StopCombat a drained task
  queues then misses the flush (it would be posted to the engine and run after the save). (2) Posting a task
  that depends on the next Drain with plain `Post` from Pump or a Poll: the save drain runs it early (for ch.19: the
  record re-pointed or the marker deleted under a still-published offer). (3) Running the kept tasks out of order
  (skipping the marked one and running what is behind it): a later task may assume the earlier one ran. (4) Dropping
  the first-pump refusal: the marker sweep and the after-load cleans would run inside a message handler (review F4).
  (5) Calling it off the main thread: `g_running` and the batch are main-only.
  **Field checks:** `[mainthread] kSaveGame: ran N posted task(s) before the engine writes the save; M stay queued`
  (silent when the queue was empty), and `... NOT run before the save: <why>` for a refusal.

### `native/core/CombatOps.{h,cpp}` — THE COMBAT OPS: STOPCOMBAT ON THE ENGINE'S ROAD (H1 / APMF-B26 2026-11-16; rebuilt for v0.20.5 after the 0.20.4 field hang)
`combatops::StopCombat(actor, who, done)` (MAIN) asks the ENGINE to end that actor's combat: it calls the engine's
own sender of task-queue message 0x2B (`void(TaskQueueInterface*, Actor*)`, AE 36960 / SE 35985 / 1.7.104 raw
0x668F20, row `CombatOps.TaskQueue.QueueStopCombat`; `PostToEngine`), and the engine runs `Actor::StopCombat` where
it drains that queue: the "Post process" frame job while the game runs, Main::Update while it is paused (the road
every natural combat end takes; disassembly in `Docs/research/stopcombat-engine-road-re.md`). The op records the
controller the decision was made for (its address only). `Poll(a_delta)` (Arbiter::OncePerFrame, right after the
pump) answers each op from the controller's ADDRESS: gone or a different one = DONE (`kEngineQueue`, stopped); the
same one after 1 s of UNPAUSED game time = "not stopped" with an ERROR (`NOT RUN`), nothing made on main. The
completion `done(Result)` runs on MAIN, from Poll. `FlushForSave` (kSaveGame, FIRST) answers every pending op: one
whose controller is still there is made inline on main (`kSaveSync`, the only place Harbinger calls
`Actor::StopCombat` itself); `SyncScope` (around the save's restore passes) makes a request run inline; `ResetAll`
(kPreLoadGame / revert) drops them. `Pending(id)` (any thread) is true from the decision until Poll answered.
Requests for one actor coalesce, and `Attach(id, done)` joins a completion to a pending op without a new decision
(F5: the held engagement's "NOT queued again" path); a request made when the actor already holds a DIFFERENT
controller than the pending op named answers the old op and posts a new one. `StopCombat(..., &ranInline)` says
whether it was answered before it returned. `InCombat(actor)` = `Actor::IsInCombat` made #4a-safe (IsInCombat reads
controller+0x43). 60 s RULE C `[combatops]` line. Needs the verified Character vtable and the sender's row
(`Install`, kDataLoaded, before the hold); it needs NO Harbinger seat (a call, not a hook).
TWO FLAGGED EDGES: (1) the sender's row refused = `Road::kMainFallback` for the session: every StopCombat is made
from the main pump (the 0.20.3 road), an ERROR at Install and on every use; it RE-OPENS APMF-B26. (2) The engine
runs the message on the posting thread when its queue flag is clear or its push is refused: the controller is then
gone as the sender returns, reported `kEngineAtPost` with a WARNING.
- **To change how a StopCombat is delivered, edit `PostToEngine` and `Poll` in `core/CombatOps.cpp`** (one road, one
  place); a new caller only calls `combatops::StopCombat` and puts what must follow in the completion.
- **What breaks:** NEVER call `RE::Actor::StopCombat` from a combat job (a 0xE4 layer, a tree node, any combat seat):
  0.20.4 did, from `E4Outer`, and the game hung at the first combat frame after a load (INVARIANTS #4a). Never call
  it directly from a Harbinger main-thread pass either: route it here (only `ExecuteOnMain`, in a save or on the
  flagged fallback road, calls the engine function). A caller that must act AFTER the stop (a package re-pick, the
  substrate's FinishClose) does it in the completion, never right after `StopCombat()` returns (it returns before
  the stop outside a save). Keep `FlushForSave` FIRST in kSaveGame and the SyncScope around the restore passes, or a
  posted free misses the write. Keep `Poll` frame-critical: it is the only thing that ends a #4a wait. Lost against
  0.20.4, said: the engine's message names the ACTOR, so the controller identity is no longer checked at the free; a
  fight the engine ends and restarts between the post and the drain (one frame) is ended too, and a new controller
  at the old address reads as "not run" for 1 s (Docs/REVIEW-BACKLOG.md APMF-B306, APMF-B307).
  **#4a readers:** while `Pending(id)`, nothing on main reads THROUGH that actor's controller or calls
  `StartCombat` on him: ch.21 `Enter` and the substrate's `Enter` wait a frame; `AnchorGuard` Treat / Sweep /
  GroupMembers, the substrate's census / PartyPoll / DropSub / MOVE trace / AfterLoad, ch.21's hold probe and
  `ReadGroup`, ch.33 `EngineRefresh` skip him; every main-thread `IsInCombat` goes through `InCombat`. A NEW main-thread
  read through a controller must add the same skip (INVARIANTS #4a).

### `native/core/Sources.{h,cpp}` — HARBINGER 1a: source registry, priorities, degrade rule, seat census
**Served counter (2026-10-12, fix/apmf-menu-client-hits):** `served[facet]` atomic + `NoteServed(id,f)` / `NoteServedClaim(handle,f)` (resolves the client via `ClientForHandle`'s shared leaf lock, released before the atomics) + `Served()`. It is NOT a Hit: Hits stays "outside writes seen". Both stamp `lastSeenMs` / `lastLoadSeq`, and so does `NoteClientRequest` (a client with live claims is never `Idle`, never dropped from the menu's `Winner()`). Credit sites: `facetattr::Decide` on `enforce` (every ranked deny: cast, combat, action, approach, entry, re-entry), `EquipSink` applied deny, `TargetPin` seat deny/held + `UpdateCombat` restore, `EquipAuthority::Enforce` equipped>0, `PackageGate` 0x49 `won`, `Travel::StartLeg`, `EquipPreference` lift/steer, `CombatEntry::Enter` entered. What breaks: moving a credit into a hot path that holds another lock (the handle map's lock is a leaf).

**Menu counters + Equip split (2026-10-18, feat/apmf-menu-split):** `Facet::kEquip` became `kEquipWeapon` (same index 3, INI section `EquipWeapon`) plus an APPENDED `kEquipArmor` (index 9, `kFacetCount` 10; `g_unkPending` initialiser and its `static_assert` track it). `FacetForEquipCats(Categorize mask)` (inline, Sources.h) picks the facet: any Right / Left / Ammo / Light bit (a shield or torch carries Left) = Weapon, Armor-only = Armor. `FacetMaskForIntent` replaces `FacetForIntent` (the three equip intents claim both). `ReadIni` reads a legacy `[Equip]` section (keys, `iUnregisteredEquip` / `iClientEquip`, `[UnknownSources] Equip`) as a PER-KEY fallback and never rewrites it; the slider writes the new sections. New counters `observed[]` (`NoteObserved`: `facetattr::Observe` users, the package poll's outranked-not-enforced) and `own[]` (`NoteOwn`: a claim's own client on its own claim, from `facetattr::Decide` and the EquipSink own paths). `EquipSink` computes `Categorize` BEFORE the caller recovery (the facet keys every counter) and DEFERS the hit of a source that is the client of a claim on the actor (`hitDeferred` / `isOwnClient`, flushed only against another client's claim). `RankEquipDeny` takes the facet. Menu columns Served / Hits / Uncontested (derived: Hits - overruled - stood - observed, clamped at 0) / Contested: blocked (= overruled) / Contested: won (= stood) / Own / Observed (2026-11-01 honest labels; EquipSink counts an unflushed deferred own-client hit as Own); `Winner()` requires `LastSeenMs` within 60 s. What breaks: a new equip-facet counter site that hard-codes a facet instead of using the item's `FacetForEquipCats`; reordering the Facet enum (the INI section names and `involved` bitmask are by name / bit, but `g_unkPending` is positional).
**ABI v29 `CallerPriority(returnAddress, facet)` (2026-10-25):** the read-only twin of the claim attribution, for `GetClientFacetPriority`. It follows stubs, finds the module (`ModuleOf`'s range cache), looks it up in `g_modCache` (filled by `ForAddress` on the client's first claim) and only on a miss reads the module name and `Find`s it. It never `Register`s and never inserts into the cache. A source with `client` set returns its live `prio[f]`; one not yet a client (a `kLoaded` entry, or no entry) returns `InitialPriority(name, kClient, f)`, the value `NoteClientRequest` will store on its first claim; no module / APMF / engine / a built-in returns `g_defClient[f]`. `g_iniRead` (release-stored right after `ReadIni` in `Init`) guards the reads of `g_iniPrio` / `g_defClient`, which are read-only from then on (before it: `kDefaultClient`). What breaks: writing `g_iniPrio` or `g_defClient` after `Init` (they are read lock-free here and in `Register`); renumbering `Facet` (the public `ClientFacet` mirrors it; the static_assert fails the build). Open: `APMF-B191` (SEV-4, a slider change before a source's first claim is lost) in Docs/REVIEW-BACKLOG.md.

**1b observe slice (2026-10-12):** facet `kActorValue` ("ActorValue": ch.1a gait / ch.11 disposition, fed by
`core/ActorValueObserve`); `Kind::kLoaded` + `RegisterLoadedPlugins()` (kDataLoaded: `K32EnumProcessModules`, every
module under `...\SKSE\Plugins\` but APMF pre-registered by base name, keeping 160 of the now 512 registry slots free;
`kind` is atomic and a kLoaded entry takes the kind it is first SEEN as, in `Register` / `AddOneLocked`); the menu
lists still-kLoaded sources under "Loaded SKSE plugins not seen writing yet".
Plan `_research/harbinger-controller-plan-2026-10-11.md` + marth's Q1-Q15 (2026-10-11). An outside
write on a facet is an INPUT from a SOURCE `{name, kind}` (client / hook / interposer / plugin /
script / engine / direct calls / unknown). `Init()` (at SKSEPluginLoad, before ch.20's layer 0) reads
`Data/SKSE/Plugins/APMF_Sources.ini` (`[Defaults] iUnregistered<Facet>=20`, `iClient<Facet>=50`;
`[<Facet>] <Module.dll|Plugin.esp>=0..100`, 0 = off; facets Target / Detection / Package / EquipWeapon /
EquipArmor / CombatAction / Cast / Combat / Core / ActorValue; legacy `[Equip]` read as a per-key fallback) and pins the built-ins at ids 0..2 (Engine, DirectCalls = 75,
Unattributed). The registry is a fixed append-only array (256): name/kind written before the
count is published (release), so readers on any thread (combat jobs, SMF's render thread) scan
it lock-free; counters/priorities are atomics; one mutex on the add. CLIENT IDENTITY (Q7):
`core/ClientAPI.cpp` Request / RequestEx / RequestCast pass `_ReturnAddress()` and the intent to
`NoteClientRequest` (handle -> module via `GetModuleHandleEx(FROM_ADDRESS)`); Release forgets;
`Pump()` purges dead handles every 60 s. `ClaimPriority(handle, facet)` = the client's priority,
the client default for an internal handle. THE DEGRADE RULE (Q4): `Unattributed(facet, actor,
detail)` = allowed (unless that facet's `[UnknownSources] <Facet>=override`, `OverrideUnknown(f)`: then an unattributed writer ranks at Priority(Unattributed) floored by the unproven segment owner (stands if that is the claiming client), and only ch.20's restore in `channels/TargetPin.cpp` acts on it; stored/shown only on other facets; menu checkbox -> `EnqueueSetOverrideUnknown` -> Pump saves) + rate-limited `[sources] UNATTRIBUTED <facet>` + an alert row (menu); NEVER a
deny. THE SEAT CENSUS: every seat registers at install (`RegisterVtableSeat` / `NoteVfunc` /
`RegisterCallSeat`; `allowance::InstallOnVtables` registers its rows itself, facet from its tag via
`FacetForTag`); the module of the DISPLACED value is a hook that runs inside Harbinger's seat.
`Census()` re-reads every seat at kPostLoad / kPostPostLoad / kInputLoaded, kDataLoaded (baseline), kPostLoadGame / kNewGame (`OnPostLoad`,
also the Q14 load sequence) and every 60 s (`Pump`): an entry now holding another module's pointer
= a LATE installer -> a source on that facet, logged once; a seat registered with a `rehook`
callback (today only ch.20's 0xE4) gets a new Harbinger layer directly above the new hook (Q13); others log "lost outermost" (a call-site
seat stays innermost, so its deny holds). An entry now holding ANOTHER APMF seat (ch.24's selector
over ch.20's) is still ours. `Pump()` also applies queued menu slider changes (atomic store +
`WritePrivateProfileStringA`, main thread). **THE CONTROLLER'S DESIGN RULE (marth 2026-10-11: "harbinger should ALWAYS be able to tell"):
recognition is COMPLETE on every facet. Every write a facet sees is attributed to its real writer;
`Unattributed` is the fail-safe for a DEFECT (a recognition gap Harbinger reports loudly), never an
expected state. 1a meets it on Target (a layer between every pair of foreign 0xE4 hooks, each
segment proven) and Equip (stack scan); Package attributes by scene / package plugin; 1b's
acceptance bar is no expected unattributed path on any facet.** Open review items: REVIEW-BACKLOG
APMF-B69 (INI parsing, slider debounce, census-only idle, plugin.cpp comment, thread-local frame on
unwind). A module can be a hook source AND a client (MFO.dll): `kind` keeps how it was first seen,
`IsClient` records that it files claims, and its priorities then follow the client default
(`NoteClientRequest`). Module image ranges are cached (`ModuleOf`), `IsSelf` keeps APMF's own equips
out of the sources. Phase 2 ABI items NOT in 1a (no ABI change here):
`RegisterClient(name)` (Q7 override), a hook-into-Harbinger registration for late installers (Q13),
and a fresh per-decision line-of-sight call (MFO-B229).
- **What breaks:** never deny in the name of `kUnattributedSource` or a `kNoSource` writer — that
  is the whole degrade rule; never make a reader path take `g_addMx` (Find/Priority/Hits are the
  lock-free reads the combat thread and the render thread use); never reorder the built-ins (ids
  0..2 are constants); the census reads POINTERS only — never call through what it finds. Census
  rows are registered on the main thread only (kDataLoaded installs).

### `native/core/HarbingerMenu.{h,cpp}` — HARBINGER 1a: the SKSE Menu Framework page
`Register()` at kDataLoaded: `GetModuleHandleA("SKSEMenuFramework.dll")`, then resolves
`AddSectionItem` and 20 cimgui `ig*` exports by name (signatures copied from SMF's own consumer
header `resources/SKSEMenuFramework.h`, QTR-Modding/SKSE-Menu-Framework-3 @ dc91824; nothing
vendored). Any export missing -> the page is refused whole, loudly; SMF absent -> one loud line,
Harbinger runs from the INI (Q10). Page `Harbinger/Sources` (layout 2026-10-11): an alerts summary line
(expandable), a "hide idle" checkbox (UI state only), one collapsible header per facet (collapsed unless it has
an alert) holding an "Unknown sources can be overridden" checkbox (saved to `[UnknownSources]`), then a fixed-column table (source, kind badge, served, hits, blocked, passed, observed, priority slider; Equip is two headers, weapon and armor; idle sources greyed and last;
details in the hover tooltip), and a collapsed census list at the bottom. Exports: `AddSectionItem` + 20 `ig*`
(adds igSpacing, igCheckbox, igCollapsingHeader_TreeNodeFlags, igBeginTooltip, igEndTooltip, igIsItemHovered;
the tab-bar exports are no longer used).
- **What breaks:** the render callback runs on SMF's render thread — it may only read lock-free
  registry state / the census snapshot and ENQUEUE slider values; never call an `ig*` pointer that
  was not resolved (the refusal resets them all).

### `native/core/PackageSources.{h,cpp}` — HARBINGER 1a: package capture + the 0x4A scene PROBE
`Poll()` (main, 500 ms): for each actor with a winning `kIntent_OfferPackage` claim (ch.19's
internal offer included), a running package != the claimed one is captured: source = the plugin
of the actor's current scene (`GetCurrentScene()->GetFile(0)`, parent quest logged), else the
package's own plugin, else (runtime-created, FF) the Engine; a scene with no file is Unattributed.
Logged once per transition with both priorities (claim = its client, or the winning travel
claim's client for ch.19's internal offer). NOTHING IS ENFORCED: Q3's "hold the scene off" needs a
seat, and the candidate — Character slot 0x4A `GetCurrentScene` (AE 0x662150 / SE 0x5D19E0 /
1.7.104 0x674B70, reads the kHasSceneExtra bit, `BGSScene*(const Actor*)`; `EvaluatePackage` AE
37401+0x1F0 re-evaluates only when it answers null) — is UNPROVEN in the field (principle 5). So
`Install()` puts an OBSERVE-ONLY chaining hook there ([Harbinger] bSceneProbe, default 1): for a
claimed actor it logs each distinct caller RVA that asks while a scene stands (`[scene-probe]`,
capped) and a 60 s heartbeat. Its own poll's calls are filtered by this DLL's image range.
- **What breaks:** the probe must stay a pass-through (return the original answer); the deny is a
  separate, probed, reviewed round. `ResetAll()` at kPreLoadGame + revert.

### `native/core/CastProxy.{h,cpp}` — the delivery-flip PROXY POOL (was `CastExecutor`)
**The forced cast DRIVE that used to live here is DELETED** (feat/ai-cast-seats-impl,
2026-09-05): `PhaseSelect`/`PhaseRest`/`PhaseDrawn`/`PhaseFire`/`PhaseHold`/
`PhaseParkWait`, `ParkHand`/`TeardownHand`/`EmitStopTail`/`StartHandDrive`/
`ResolveHands`/`ResolveTarget`, the wall-clock `Budget` plumbing, the per-hand
`g_drives` state, and the `FireFallback` (`CastSpellImmediate`) guaranteed-delivery
path. Superseded by `core/CastSeats.cpp`'s five engine seats, which make the NPC's own
AI perform the cast. Do not resurrect any of it: the fallback in particular is what
INVARIANTS #0 forbids by name.
What survived is the field-proven ally road for a **kSelf-delivery** spell. (CORRECTED
2026-10-06, APMF-B62: the old reason, "the Self branch never reads `desiredTarget`, so a kSelf
spell always lands on the caster", is false on all three builds -- FindTargets' Self branch
takes `desiredTarget` (+0x20) when it is an Actor, and seat 0x0A feeds it; the un-proxied
road is unproven, not impossible.) So this module mints
a delivery-flipped `kTargetActor` COPY (`Configure`: source `data` + shared source
`Effect*` by pointer, delivery flipped; since 2026-10-26 also the source's `fullName` (an OWNED pool reference)
and `menuDispObject` (a plain member write, offset verified on all three binaries), written on EVERY Configure so a
re-point never keeps the old spell's; `ResetAll` nulls the borrowed `menuDispObject` with the effects; the equip slot
is NOT copied: every proxy keeps the SpellItem factory's EitherHand (default object 0x15, set by the constructor),
which is what every field-proven proxy cast ran with (review F1 of 6ea134d: a source's BothHands / single-hand / Voice
slot would change the hands, a null slot keeps the proxy out of the CombatInventory), keywords: an OWNED copy since
H-C1 step H, APMF-B206 closed) that the AI selects and casts instead.
`Acquire` (mint or SHARE + TRANSIENT `AddSpell`; +1 ref) / `Unref` (-1 ref; un-teach +
deselect + release the slot only at 0) / `ResetAll` (revert + kPreLoadGame) /
`PreSaveSweep` (the `kSaveGame` MESSAGE, before the engine writes; 2026-11-15: every actor of the four process
lists + the player + every current or earlier slot owner by id (`SweepActors`), every minted form; a mid-cast caster is ended by `InterruptCast` before its spell is cleared; offline check `tools/esscheck.py`: selected slots, selected power, spell list, casters, equipped list, both hands
by `DeselectSpell` + `RemoveSpell` then a re-read + direct member write; active effects keyed to their source spell) /
`PreLoadUnteach` (APMF-B48 / stability H2, 2026-11-16: the `kPreLoadGame` case, after `ReleaseAll`, BEFORE `ResetAll`:
the same actor set and the same DeselectSpell + RemoveSpell + re-read + direct write as the save sweep's spell slots, so
no actor -- a persistent follower outside the next world's process lists included -- carries a pool form into the load
purge; effects are not re-keyed there) /
`SaveWrittenCheck` (the co-save callback, after the actor records: counts what was captured, WARNs or logs CLEAN,
keys the effects back to their proxy) / `RepairAfterLoad` (`kPostLoadGame` + first pump: clears pointers to DESTROYED
forms in the same slots, also a LIVE form of a type the slot cannot hold (`TypeFits`: a reused id or address), no engine call on either; watches a live 0xFF form per pump, effects not walked there) / `ReteachLive` (posted by the `kSaveGame` case right
after the sweep: re-teaches every slot still holding refs on the next Pump, because a Repoint-heartbeated
claim never calls `Acquire` again). Pool of up to `kPoolCap` = 64 slots (APMF-B62, 2026-11-08: was a fixed 8,
which the self-flip demand could overflow into a dead deny), minted LAZILY as the prefix `[0, g_minted)` (a new
mint takes index `g_minted`, every loop walks only the minted slots, `ResetAll` sets it back to 0), overflow at
the cap an `[castproxy] pool OVERFLOW #n` ERROR naming the owners holding slots, keyed by (OWNER, SOURCE SPELL,
HAND: right / left / dual) and REF-COUNTED across the live claims naming each form
(fix/apmf-proxy-per-claim-refcount, 2026-10-05): a same-hand re-aim or same-hand rival
shares ONE form; the same spell on the OTHER hand gets its OWN form, because the seats
resolve a claim BY DRIVEN FORM (`TryGetCastSeatClaimForForm`) and one shared form aimed
both hands at the first claim's target; different kSelf spells get different forms, and
a slot holding refs is never re-Configured. Live slots never share a FormID (a mint
whose id is 0 or collides is refused loudly). Each claim that got a form records
`Claim::castProxyRef` and owns exactly one ref. EVERY driving kSelf-at-ally claim takes
a proxy (no prospective-winner gate); one that cannot get one keeps an INVALID target
handle, so no seat drives its original form (it would heal the caster).
**SELF-FLIP (feat/apmf-self-delivery-proxy, 2026-10-05):** the pool also mints the REVERSE copy --
`Flip::kToSelf`, delivery kSelf -- for an Aimed / Touch / TargetActor beneficial spell claimed at the claimant itself
(the SELF-FLIP block in `ControlMap::ApplyRequest`, right after the delivery-flip block). The flip direction is
part of the key and must match the source's delivery (`Acquire` refuses otherwise). Gate (review F2): no hostile
or detrimental effect, no Calm / Frenzy / Demoralize / Paralysis / Stagger archetype. A kSelf mint arms a passive LANDING watch checked
on the OWNER's OWN update (`castproxy::OnOwnerUpdate`, from `Arbiter::OnActorUpdate` after the Character 0xAD
original; per-watch leaf mutex, try_lock only; pre-mint effects of a reused slot are a baseline, ignored) that logs
`LANDED on the caster` or `NOT seen on the caster`. Slot ranking (review F3): a free slot already mirroring this
source + flip, else never minted, else freed longest ago (APMF-B58). Pool pressure: APMF-B62. Disassembly (all three builds, STATUS "SELF-FLIP PROXY"): the copy keys the native self row
(ctor `[+0x4c]` = GetDelivery()==kSelf), gets no aim controller (49081: delivery 2/3 only), and FindTargets' Self
branch lands it on `desiredTarget` when that is an Actor (0x0A answers the claimant) else the caster.
WRITER/MAIN THREAD ONLY.
Called from: `ControlMap::ApplyRequest` (`Acquire`, on the writer thread where form
lookups are legal, BEFORE the claim publishes), and every claim-removal path in `core/ControlMap.cpp`
(`ApplyRelease`, dual/single eviction, the Drain unload sweep, `ReleaseAll`) through
`PostProxyUnref` — deferred one `mainthread::Post` hop so it lands AFTER the removal
publishes (INVARIANTS #20). Ordering: Acquire is synchronous inside Drain and Unref runs
in the Pump after it, so a same-Drain re-acquire always increments before the old
claim decrements. `plugin.cpp` (`ResetAll` on revert + kPreLoadGame, `PreSaveSweep` + the `ReteachLive` post in
`kSaveGame`, `SaveWrittenCheck` in `OnSave`, `RepairAfterLoad` first in `kPostLoadGame` and posted for the first pump). `channels/CastCompose.cpp`'s `Release` no longer frees anything (its owner-wide
`Free` was the bug).
- **What breaks:** both halves of INVARIANTS #19. (a) A proxy KNOWN to the actor when
  a save is taken persists a reference to a 0xFF dynamic form that will not exist on
  the next load, and the load resolves that id to whatever form holds it then (Save373, 2026-11-15: a
  follower's left hand pointed at a destroyed form and the first reader crashed) — `PreSaveSweep` must stay
  in the `kSaveGame` MESSAGE (the co-save callback `OnSave` runs AFTER the actor records are written; the
  sweep lived there until 2026-11-15 and protected nothing), it must cover hands / equipped list / selected
  slots / spell list / casters / active effects of EVERY process-list actor AND every slot owner (`SweepActors`; an
  actor outside the lists that never owned a slot is NOT covered, and no log line may claim it is; the engine calls
  alone leave a hand whose selected slot or equipped-list entry is missing), `InterruptCast` may only ever be called
  on a LIVE spell (its finish function calls through `currentSpell`: never from the load repair), open review items
  REVIEW-BACKLOG "Proxy save integrity, tier-A review of f2fa89b" (F4, F6, F8), `SaveWrittenCheck` must key every re-keyed
  effect back (the seats' "already applied" bound reads the proxy), `RepairAfterLoad` must stay the FIRST
  thing `kPostLoadGame` does and must never read through a pointer before the form map has answered for
  it, and `Unref` must stay the single choke point every claim-removal path
  reaches, exactly once per `castProxyRef` claim (a missed Unref leaks a taught form;
  an extra one un-teaches a form a live claim still names — the 2026-10-05 SEV-2).
  (b) `Configure` shares the SOURCE spell's `Effect*` BY POINTER, so `ResetAll` must
  clear `effects` FIRST and only then null the slot, or the load-time purge frees a
  LIVE spell's effect array through the dead proxy (MFO's `Actuation_Direct.cpp`
  lesson). `ResetAll` is ALSO what stops the pool staying permanently occupied by a
  dead owner across a revert (`ControlMap::Clear()` deliberately does not call
  `channel->Release`) — without it every later ally heal declines as overflow.
  A pool overflow must leave `castProxy == 0` and the ORIGINAL kSelf form must then
  NOT be seat-forced: casting it at an ally would silently heal the caster instead.
  (APMF-B62) The minted slots must stay a PREFIX: a mint that does not take index `g_minted`, or a
  `g_minted` bump on a failed mint, makes the bounded loops skip a live slot (a ref nobody can Unref).
  DOCUMENTED CLIENT DEPENDENCY: teaching the proxy only makes it selectable once the
  actor's `CombatInventory` REBUILDS; the one confirmed dirty-trigger is a change of
  `Actor::GetCombatStyle()` (MFO's `MFO_CastStyle` swap does this). **UPDATE
  (feat/seat0-classify, 2026-09-05): APMF now ALSO forces a rebuild itself** —
  `core/EquipGate.cpp`'s `EquipGateThunk` sets `CombatController::inventory->dirty =
  true` (both real, CommonLib-declared members — no raw offset) every call it makes
  for an actor holding a live cast-seat claim. This is additive to the MFO trigger
  above, not a replacement, and only fires while the hook is already being called for
  the actor (i.e. it has at least one OTHER magic/staff item already) — see that
  file's own comment for the documented edge case.

**ABI v50 CARRIER KIND (H-C1, 2026-11-30, NOT field run).** `Flip::kNone` (a same-delivery copy, legal ONLY with
`a_carrier`) and `Acquire(..., bool a_carrier)`: the kind is part of the key in BOTH the share loop and the free-slot rank 1
(`Slot::carrier`). A carrier copy is NEVER taught in `Acquire` (mint or share): `ControlMap` posts `PostCarrierTeach`, which
re-reads the PUBLISHED snapshot and calls `TeachIfLive` (owner + refs + carrier kind checked) on the pump after Publish
(trap T1: an item built while no claim is visible keeps its native row for life). `g_carrierId[kPoolCap]` is the any-thread
id mirror read by `IsCarrierForm` (EquipGate's carrier deny), set when a slot is configured, zeroed by `ResetAll`. Every
`[castproxy]` line names the kind through `KindName` ("carrier ..."). `ReteachLive` re-teaches carrier slots too (their claims
are published). KEYWORDS (step H, APMF-B206 closed): `Configure` -> `OwnKeywords` gives every copy an OWNED copy of its source's
(`RE::calloc`), the form's destructor frees the current one, so `ResetAll` must not. A re-point RETIRES the old array,
NEVER frees it (review F2 of 6433cd5: a worker may still read the form; bounded counted leak, INVARIANTS #19 carrier
note); identical keyword sets write nothing. The engine reader (HasKeyword, all three runtimes) reads the count once and
the pointer every iteration (review R1 of 6dfff92), so arrays are SIZED, not ordered: `carrier::PlanKeywords` /
`FillKeywords` (`core/CarrierLogic.h`, host-tested in `tools/carrier`) keep the pointer with count 0 for a keywordless
source and pad a shorter set to the current capacity (`Slot::kwCap`). Changing the publish = edit PlanKeywords.
What breaks: dropping the kind from either loop re-uses a plain copy's form id for a carrier (T1), teaching a carrier in
`Acquire` opens T1's front, `IsCarrierForm` must stay lock-free (combat thread). REVIEW-BACKLOG APMF-B308 (plan N1): a stale item of a form
that was a carrier and is now a plain copy is not denied by id. REVIEW-BACKLOG "feat/hc1-carrier-row ... against 6433cd5":
F4 (CarrierProbe unverified GetActorValueModifier), F5 (carrier outrank counter per effect), F6 (rank-3 re-point to the
same owner's old plain slot), F7 (Restore-block reason text), F9 (ClaimedMinCast mixed GMST text), and the F2 residual
(the effect list's BSTArray grow frees its old buffer). ExplainZero: a carrier capture entry counts ONLY its served Script
row (review F1, `ScoreCapture::Entry::carrier`, `carrier::ZeroTermsFor`).

### `native/core/PositionCast.{h,cpp}` — ABI v11 POSITION CAST (one-shot remote cast) + the shared XMarker helpers
Also exports `MarkersSupported()` / `PlaceMarker()` / `DeleteMarker()`, used by the cast
below AND by ch.19's position legs (`channels/Travel.cpp`). `MarkersSupported` is the
runtime + XMarker-base gate and does NOT depend on `[PositionCast] bPositionCast` (that
switch turns off the cast only). Changing either helper changes both callers.
A `kIntent_Cast` RequestEx with `kCastFlag_AtPosition` (`ControlMap::EnqueueRequest`
diverts it here; it is never a claim). `Enqueue` (any thread) checks the POD (flag
alone, spell and actor non-zero, finite point) and posts `Deliver` to the main-thread
pump. `Deliver` re-validates on the main thread (loaded live actor, attached cell,
SpellItem with Target Location + fire-and-forget + no Summon Creature effect + NO projectile on any effect (the engine never launches a TL projectile for a marker caster: only the player pick feeds it) + not
disease/ability/addiction), places an XMarker (`0x3B`) with
`TESDataHandler::CreateReferenceAtLocation` in the cell that CONTAINS the point (outdoors `TES::GetCell(point)` = the loaded grid cell, required attached and in the actor's worldspace; indoors the actor's cell), tracks it,
then `marker->GetMagicCaster(kInstant)` → `InterruptCast(false)` →
`CastSpellImmediate(spell, false, nullptr, 1.0, false, 0.0, actor)` (Papyrus
`RemoteCast`'s sequence) and posts `Retire` one hop later (`Disable()` + `SetDelete(true)`
after re-checking handle, FormID and base). `ResetAll` (revert / kPreLoadGame) forgets
the table without touching refs. Cap `kMaxLiveMarkers` = 16. INI `[PositionCast] bPositionCast`.
Runtime gate: exactly 1.6.1170 / 1.5.97 / 1.7.104 (F2b), VR refused. Evidence:
`Docs/ADDRESS-TABLE-2026-09-15.md` ADDENDUM 2026-09-23; doctrine `Docs/INVARIANTS.md` #0 (e).
- **What breaks:** (a) making it a CLAIM: the cast seats read claims as actor targets
  (seat 0x0A writes an `Actor*`), so a position cast must never enter the control map.
  (b) casting from the ACTOR instead of the marker: the engine's Target Location branch
  ignores the target and lands at the caster's hand (both runtimes). (c) dropping the
  summon refusal: the engine applies a summon only to the casting actor, so a marker
  "summon" silently does nothing. (d) deleting by FormID instead of the tracked handle:
  0xFF FormIDs recycle; the handle's age bits are the reuse guard. (e) moving
  `ResetAll` after `mainthread::Discard` in `plugin.cpp` changes nothing today, but
  never let a `Retire` task outlive the world swap. (f) SAVE FOOTPRINT: every placed,
  not-yet-deleted marker is in the co-saved ledger (record `'XMRK'` v1, `SaveMarkers` /
  `LoadMarkers` / `RevertMarkers` / `SweepCarriedMarkers`, wired in `plugin.cpp`), so the load of
  a save that captured markers DELETES them at kPostLoadGame, under three proofs (0xFF FormID
  resolves, XMarker base, recorded position within 1u; else forgotten, never touched). Markers
  not in memory at the sweep are carried and retried at later loads (cap 64, oldest dropped
  loudly). Breaking the ledger (a PlaceMarker that does not record, a DeleteMarker that drops a
  STALE-handle entry instead of carrying it, the sweep moved into the load callback before the
  refs exist, the revert clear moved after the load callback) re-opens unbounded .ess growth.
  (g) REVIEW ROUND on `ed729ec`: the cast is OFF by default (`bPositionCast` code default 0;
  INVARIANTS #0 (e) is ADOPTED with condition (8) "not an endpoint": no animation, so no client
  ships a user-facing action on it alone); `MarkersSupported` must stay independent of that switch or
  ch.19 position legs die with it. `Enqueue` does NO form lookup (review R2-1: 3.7.0's
  `LookupByID` took no lock. Fork F1b makes it take the real read lock, and the spell checks still live in
  `Deliver`, main thread), and
  `ControlMap::CastFacetOutranks` refuses (at the call AND again in `Deliver`, R2-3c; a non-finite
  basis is refused first, R2-3b) a cast while a live cast claim owns the actor's
  facet (condition 7). The load sweep is POSTED from kPostLoadGame. `g_carry` is capped
  wherever it grows (`CapCarried`). Open deferred findings: `Docs/REVIEW-BACKLOG.md`
  APMF-B19 (sweep proofs vs a different XMarker) and APMF-B20 (player-blamed location).

### `native/core/Place.{h,cpp}` — ABI v28 PLACE (`kIntent_Place`, a one-shot, never a claim)
Puts an actor (loaded or NOT) beside a reference (its position + `param.pos`, in its cell and worldspace: Papyrus
`MoveTo(akTarget, x, y, z)`) or at `param.pos` in an INTERIOR cell, with ONE `TESObjectREFR::MoveTo_Impl` (private in
the fork, called through `REL::Relocation<MoveToImpl_t>{ RELOCATION_ID(56227, 56626) }`, verified row
`Place.TESObjectREFR.MoveTo`) on the game thread. Research (all three builds): Papyrus `MoveTo` only queues a VM task;
its Run (AE 56101 / SE 55572) calls `MoveTo_Impl`; a `Character` there gets `StopInteractingQuick(true)` + the actor
relocation (AE 37313) with (point, rot.z, cell, worldspace); the handle argument is read on the player branch only, so
an empty `ObjectRefHandle` is passed. `Install` (kDataLoaded): VR refused, `allowance::RuntimeSupported()` (exactly
1.6.1170 / 1.5.97 / 1.7.104), `SeatVerified`; no hook, no INI. `Enqueue` (any thread, from `ClientAPI::RequestPlace`):
POD checks only (no form lookup), a Queued record, ONE `mainthread::Post(Deliver)`. `Deliver`/`Run` (game thread,
`mainthread::Pump` in `Arbiter::OncePerFrame`): world-generation check, actor / destination resolution (exterior cell
refused), the two flags, ARBITRATION (the winning ch.19 / ch.1 claim via `ControlMap::TryGetOwningClaimBasis` must be
the same `sources` client, else Refused TravelOwned / HoldOwned), the call, then a POSITION READ-BACK (within 1u =
Placed, else Failed NotMoved, ERROR line). One log line per request: `queued`, then `PLACED` / `REFUSED` / `FAILED`.
Records: `g_recs` under a leaf mutex, cap 128 (oldest finished evicted; full of queued = refused at the call); a finished
record expires only once it has been READ by `GetState` AND 30 s wall have passed (`Expired`). `kPlace_RefuseIfPlayerPresent`:
actor's cell, an interior destination cell, or an EXTERIOR destination that is loaded (cell attached or the dest ref has 3D).
An interior read-back in another cell is Failed; an exterior one is the `CellDiffers` bit. `ResetAll` (revert, kPreLoadGame, `plugin.cpp`) clears them and bumps `g_gen` under the
same lock, so a posted move from the old world drops itself (Discard() drops it too).
- **What breaks:** (a) making it a CLAIM: it would be swept as unloaded and engaged on a live actor only, which is the
  case it exists to avoid. (b) a form lookup in `Enqueue` (caller's thread). (c) moving the call off the game thread.
  (d) reporting Placed without the read-back (principle 7). (e) passing a handle and assuming it is read: on the
  Character branch it is not, which is the only reason a bare CELL destination works; a non-actor self would take the
  generic branch (the player is refused, `LookupByID<RE::Actor>` guarantees an actor). (f) dropping the client capture
  at the call: a client `Release` on the place handle forgets its attribution, and the arbitration would then refuse
  the client's own placement.
  Open findings: `Docs/REVIEW-BACKLOG.md` APMF-B149 (a LOADED placement's Character branch from the pump seat is
  unobserved: MFO passes OnlyIfUnloaded), APMF-B150 (a throwing Post leaves a Queued record), APMF-B151 (kCore facet
  mask). (g) the exterior visibility test reads the destination cell's attach state: if an unloaded persistent
  reference's parent cell is the worldspace persistent cell, its attach state decides (see the review log).

### `native/core/SpaceQuery.{h,cpp}` — ABI v11 SPACE QUERIES (read-only)
`FindEmptySpace` (walk ray at feet+64u, down ray to feet-maxDrop, 8 knee-height
clearance rays, 4 ring ground rays, live-actor scan) and `FindHostilesInSpace` (high
actors + player, same worldspace/cell, 3D radius, `candidate->IsHostileToActor(side)`,
nearest first, cap `kMaxHostileResults` = 64). Rays: `bhkPickData` +
`bhkWorld::PickObject` under `worldLock` (read), filter
`(originActorSystemGroup << 16) | kCharController` (MFO Sightline's field-proven recipe);
ground = layers static/terrain/ground (the engine's own Target Location placement rule)
plus the stair helper. A ray whose pick comes back with `bhkPickData::unkC0` set was NOT cast
(the engine's early-out): `Cast` flags it `skipped` and the query returns `kQuery_Failed`, never
"clear" (APMF-B52, same rule as `core/Sightline.cpp`). Synchronous; `hook::OnMainThread()` or `kQuery_NotMainThread`.
Runtime gate as PositionCast (`Install` at kDataLoaded).
- **What breaks:** calling either off the main thread (havok world and the hostility
  test are main-thread state; the refusal is the guard, do not remove it). Writing
  past the caller's `size` (append-only structs: always honour `out->size`). Using a
  hand-kept faction list instead of `IsHostileToActor`. The "stair helper counts as
  ground" choice is a judgement call, not engine evidence (see the file comment).
  Note (ABI v18 finding, not changed here): `Cast` does not check `bhkPickData::unkC0`
  (+0xC0), which `PickObject`'s engine early-out sets when it returns WITHOUT casting --
  such a ray reads as "no hit". core/Sightline.cpp treats it as UNAVAILABLE. Open: APMF-B52.

### `native/core/Sightline.{h,cpp}` — ABI v18 OWN LINE OF SIGHT (2026-10-05, ClickUp 86e3h6qj9)
Harbinger's own-ray verdict for an ordered (viewer, target) pair, replacing the engine's
cached `Actor::HasLineOfSight` (AE 53829 0x9BA120: for an NPC viewer a cached byte of the
AIProcess LOS cache, no ray). The ray (MFO Sightline's own-ray recipe): from
`GetEyeVector`'s origin (Character 0xC2; NO facing / cone), to feet+16 / 55% / 90% of
`TESObjectREFR::GetHeight() const` (0x73/0x74; NOT `Actor::GetHeight`, which writes the
cached height), each ray ending short by the TARGET's own size (review SEV-3, 2026-10-05:
the fixed 48u read giants / mammoths / dragons as OCCLUDED by their own capsule): bound
half-diagonal x base scale + 16, clamped [48, 1024], from the same GetBoundMin/Max read
(min = c - e, max = c + e of middleHigh +0x180, disassembly, all three builds); layer
`kCharController` with the viewer's own group
(`Actor::GetCollisionFilterInfo`, row); any clear = VISIBLE, all blocked = OCCLUDED, other
havok world = OCCLUDED/`kLosWhy_OtherWorld`, cannot cast = UNAVAILABLE (+why), and a pick
that came back with `+0xC0` set (the engine's early-out, nothing cast) = UNAVAILABLE
`kLosWhy_PickSkipped`. Storage: 256 seqlock slots (`Read` lock-free from ANY thread; the
main thread is the only writer), a 64-cell lock-free request ring for unknown pairs,
`askedMs` outside the seqlock payload. `Pump()` (Arbiter::OncePerFrame, after
`mainthread::Pump`) drains the ring, drops pairs unasked for `kLosInterestMs` (2 s),
re-measures <= `kLosMaxPairsPerFrame` (8) pairs older than `kLosRefreshMs` (250 ms), oldest
first. Every 250 ms Pump also asks for the pair of every standing `kCastFlag_OwnLineOfSight`
cast claim and `kTargetPin_OwnLineOfSight` pin claim (`ControlMap::OwnLosCastPairs` /
`OwnLosPinPairs`), so the pair lives as long as the claim, not only while the seat polls (seat
0x06's 2-5 s gaps, past the 2 s interest window, made every poll read UNKNOWN in session 1006c;
fix/apmf-los-false-occlusion). THE HIT FILTER (same fix): each pick carries `LosCollector` in
`bhkPickData` +0xA8 (PickObject's closest-hit collector slot, disassembled on all three builds);
it skips the viewer's own group, every layer NOT in L_SPELL's COLL collides-with set
(`kSpellBlocks`: STAIRHELPER, TRANSPARENT, COLLISIONBOX, CAMERA, ACOUSTIC_SPACE, ACTORZONE,
TRAP_TRIGGER, CLOUDTRAP, PROJECTILE, SPELL, SPELLEXPLOSION, LIVING_AND_DEAD_ACTORS pass) and any
phantom (TRIGGER / GASTRAP volumes) -- never a CHARCONTROLLER hit (marth: actors block). **FRIENDS PASS
(fix/apmf-heal-los-friends, marth 2026-10-12 "Heals see past friends"):** the same rays also yield a second
reading, stored beside the strict one in the slot's seqlock payload (`passWord`, `passFriend`): a
CHARCONTROLLER hit in a FRIEND's group (`FriendsFor`: for a player / player-teammate viewer, the player and every
high-process teammate with a controller -- the teammate half of CastGuard's `Friendly()`; built once per Pump
frame, main thread; never the viewer's or target's group) is stepped past. The collector keeps both nearest hits
(the pass hit is at or beyond the strict one, so earlyOut moves to it); with no friend set the code path and the
strict result are exactly the old ones. `Read(..., a_friendsPass=true)` returns it (+ `Reading::friendBody`, the
friend let through on the clear ray); ONLY CastSeats 0x06/0x07 ask, for a beneficial item. Everything else
(GetLineOfSight, pins, Awareness, ch.25) reads strict. A
nearest hit in the TARGET's own collision group reads as "reached" (that ray is clear). Each
OCCLUDED measurement logs `[los] ... OCCLUDED by -- feet: L_<layer>(n) body|phantom group g [=
the VIEWER's/TARGET's own] ref 0x.. <TYPE> '<name>' [actor: ...] at Xu of Yu; torso ...; head ...`
(per pair 2 s, 5/s overall), names via the LOG-ONLY row `Sightline.TESHavokUtilities.FindCollidableRef`. `MeasureNow` (main, for SenseActor) reuses a < 250 ms verdict and casts for at most
`kLosMaxSyncPairsPerFrame` (8) pairs per frame (Pump advances `g_frame`); past that it answers
from a fresh stored verdict or Unknown (`kAwareDetail_SightDeferred`), so the hard bound is
3 x (8 + 8) rays per frame. `[los]` VISIBLE/OCCLUDED lines are at most one per pair per 2 s
(suppressed ones counted in the heartbeat). Consumers:
`GetLineOfSight` (C-ABI), CastSeats 0x06/0x07 (`kCastFlag_OwnLineOfSight`), TargetPin's
selector seat (`kTargetPin_OwnLineOfSight`), Awareness. `[los]` transition lines, a
rate-limited UNAVAILABLE warn per pair (10 s), a 30 s heartbeat. INI `[Sightline]
bOwnLineOfSight` (default 1). Rows: bhkWorld (0x33), Character (0xC2/0x73/0x74),
`Sightline.Actor.GetCollisionFilterInfo`, `Sightline.TESObjectCELL.GetbhkWorld`,
`Sightline.bhkWorld.WorldScale` (ripref via `AIProcess::KnockExplosion`).
- **LOCK SCOPE (the 2026-09-30 MFO freeze hypothesis, settled by disassembly):** NO lock is
  taken around a ray. `PickObject` read-locks `worldLock` itself on all three builds (AE
  0xE86560 +0x115 -> 0xCC90C0), and `BSReadWriteLock` is reader-preferring (LockForRead
  waits only while a writer HOLDS bit 31; LockForWrite is a bare CAS 0 -> 0x80000001, no
  pending bit), so the old outer read guard was a recursive read that cannot deadlock against
  a waiting writer -- and is redundant. **Never add an outer world lock here, and never hold
  any lock across a ray.**
- **What breaks:** a ray off the main thread (only `Pump`/`MeasureNow` cast, both main);
  any consumer but the 0x06/0x07 BENEFICIAL path reading `a_friendsPass` (offensive casts, ch.25, pins and
  awareness must stay strict -- marth 2026-10-06 / 2026-10-12); building `FriendsFor` off the main thread or
  calling anything from inside the collector (it only compares groups against the prebuilt array). Open review
  item REVIEW-BACKLOG APMF-B74 (diagnostic volume / viewer counters inflated in friends mode);
  a mutex on the `Read` path (the cast and pin seats call it on combat threads and must stay
  lock-free); the collector's layout (`rayHit` at +0x10 is what PickObject resets and copies; slot 0 =
  addRayHit, slot 1 = dtor -- never reorder its virtuals or members before `rayHit`); calling
  FindCollidableRef anywhere but the main thread right after the pick (it is a log name, never
  a verdict input); writing a slot from any thread but main (single-writer seqlock); treating
  UNKNOWN / UNAVAILABLE / a skipped pick as visible (principle 7 -- a cast into a wall);
  raw `now - askedMs` (another thread's later stamp wraps it: use `Since`); widening the
  per-frame budgets without re-deriving the cost (3 rays x pairs per frame, pump + sync); a
  fixed end margin again (big creatures read OCCLUDED by their own capsule); changing the
  ray's samples / layer / margin without saying so in APMF_API.h (MFO mirrors the contract).
  Open review items (6d84bab): `Docs/REVIEW-BACKLOG.md` APMF-B50, APMF-B53 (a)-(c), (e), (f)
  (APMF-B52, SpaceQuery's skipped pick, is drained).

### `native/core/Awareness.{h,cpp}` — ABI v18 AWARENESS, `SenseActor` (read-only)
Omnidirectional multi-sense "does viewer sense target": SIGHT (Sightline own ray, within
sightRange), HEARING (a NEW engine noise -- `HighProcessData::actorsGeneratedDetectionEvent`
+0x3D8, the record only `AIProcess::SetActorsDetectionEvent` writes (SE 38311 / AE 39286 /
1.7.104 0x6F2560), level > 0, within kAwareNoiseWindowMs 3 s, within hearRadius of the
viewer or the anchor; or the target `IsInCombat` (Character 0xE3) within hearRadius),
PROXIMITY (3D), ENGAGED (in combat and `currentCombatTarget` is the viewer or anchor;
`LookupReferenceByHandle` row). Noise NOVELTY, not age: the event's stamp is the engine AI
clock (AE id 404125), which is absent from the 1.7.104 MIT table, so it is never read; a
noise is new when the stamp changed since Harbinger last looked, aged on our own clock; the
first look is a baseline. Main thread only (`hook::OnMainThread`), main-thread maps (no
lock). `[aware] noise` / `[aware] senses` (transition) / heartbeat. INI `[Awareness]
bHearNoise` (default 1). Static asserts pin AIProcess::high +0x10, +0x3D8 and the 0x18-byte
event layout (verified in SetActorsDetectionEvent on all three builds).
- **What breaks:** reading the AI clock global (fatal on 1.7.104: id absent); deciding
  hostility here (the client's call); a call off the main thread doing work; reading the
  event other than as ONE 0x18-byte copy-out. Known exposure: the event object is freed only
  at the high-process teardown (AE 41406), not proven main-thread-only -- the same exposure
  as any main-thread read of another actor's high process. `[aware] senses` lines are at most
  one per pair per 2 s (counted in the heartbeat); the sight sense obeys MeasureNow's per-frame
  cap (`kAwareDetail_SightDeferred`). Open review items (6d84bab): `Docs/REVIEW-BACKLOG.md`
  APMF-B50 (the event free on an untraced path), APMF-B51 (`level > 0`), APMF-B53 (c), (d).

### `native/core/CastClassify.{h,cpp}` — ch.8b SEAT 0: CLASSIFY (2026-09-05)
**THE SKILL GATE (ABI v46, 2026-11-23, `feat/seat-unseated-casters`, NOT field run).** A second seat in this file:
slot 1 of `CombatMagicItemSkillChecker` (row `CombatMagicItemSkillChecker`, verified on the three builds), the per-effect
visitor the engine runs BEFORE the classifier (`SkillVisitThunk`, `InstallSkillGate`, called from `plugin.cpp` right after
`Install`). The engine answers first; its failure becomes a pass only for a live claim's driven form that outranks the
seat's source. Every admitted (actor, spell) pair is recorded (`g_skillAdmitted`, 1024, `SkillAdmitted`), and
`SkillGateRefuses` is the engine's test from form data. `DescribeAdmission` feeds the `[ch.8b] CLAIMED` line.
- **What breaks:** admitting without recording the pair (the 0x0F deny in `EquipGate.cpp` then has a hole); admitting when
  the record is full; returning 1 without setting `+0x20` back to 1 (the caller reads only that byte); writing the slot
  before `g_skillOrig` holds the original; reading `+0x10` as a CombatController (it is the Actor here, unlike
  CombatMagicItemData's `+0x18`).
  **The seat answers only inside a rebuild (card 1dfcuabcr7c, 2026-12-08, `fix/boundbow-skill-gate`, NOT field run).** The
  engine runs this visitor only from add-item, which only `CombatInventory::Rebuild` runs, and only when `dirty` is set.
  For an actor with no magic / staff item the trigger is `equipgate::AskRebuildForItemlessClaim` (EquipGate entry below).
  The two early returns (no live claim drives the form / outranked) and the full record now say why in one line
  `[ch.8b skill gate] ... KEEPS that refusal -- <reason>` (`NoteSkillRefusalKept`), only when the refused spell IS a live
  hand claim's driven form, 10 s per (actor, spell, reason). **To add a reason: a `SkillKept` value and its text there.**
**ZERO TIE -> THE MAIN EFFECT (2026-10-28, `fix/apmf-zero-tie-main-effect`).** KEEP-BEST keeps a row only on a strictly
higher term, so when every term of a spell is 0 the first effect's row becomes the item's caster type. Field 10-28b: Requiem's
Candlelight {Script toggle 1 s, Light, Light} became a Script item, and the Script item's GetCategory (AE 0x827B50) files it
in category 0 when `item+0x38` (fork: tacticalDuration) is under 30.0, which is Offensive's list. Its lift won that list and
the buff equip never took it. `ZeroTieMain` + the block before `orig()` in `ClassifyThunk`: for a live claim's driven form
(the flip proxy or the original on a self cast, claim outranking the seat's source), every effect non-hostile, every keyed
row term 0 by the term model, and the main effect keying a different creator row than the first one, only the MAIN effect is
classified. Main = the engine's costliest effect (GetCostliestEffectItem with no caster, AE 0x14C470 / SE 0x101CC0: strict
max of int(max(Effect::cost, 0)), MGEF flag bit 24 skipped, first on a tie), replicated from form data. Every other effect
gets the visitor's own continue answer, 1 (original AE 0x81D9C1 / SE 0x781386 / 1.7.104 0x832EB1 returns 1 always; the effect
walk AE 0x14C780 / SE 0x1020F0 / 1.7.104 0x151D10 continues only on 1). The score stays 0 and the lift explains it from the
main effect. One line per (actor, spell): `[ch.8b seat 0] ... only the main (costliest) effect ... is classified`.
- **What breaks:** skipping an effect whose term is not 0 (the score would change); returning anything but 1 (the walk
  stops); applying it to a hostile spell (the self flag is not uniform there); the census `predicted` label still emulates
  every effect, so it names the tie row, not the main effect's.
**EXPLAINED-ZERO CAPTURE + TERM MODEL (2026-10-27, `feat/apmf-explained-zero-lift`, ClickUp 1dfcuabbt0n / 1dfcuabbt0p).**
`BeginScoreCapture` / `EndScoreCapture` (thread-local, armed by `core/AiCastSeats.cpp` CalculateScoreThunk around the
engine's 0x0C original) let `ClassifyThunk` record, for the armed item form only, each effect it saw, the self flag the
engine keyed it with (`+0x4c` after seat 0's decision) and a row `ServeUnclassedHeal` / `ServeRowless` handed KEEP-BEST
(`t_served`). `ExplainZero` turns that into "every keyed row term is 0 by the spell's own data" using `kRowTerm`: the row's
fn+0x20 / fn+0x28 classes (magnitude A for most rows, Effect::cost B for rows 8/14/15/18/19, MGEF aiScore +0x14C E for the
Script rows 9/22 whose fn+0x20 is discarded, D = rows 1/2 not modelled -> refused). Primary key weight 1.0, secondary key
weight `secondAVWeight`, substitution weight 1.0. A CARRIER entry (ABI v50, `Entry::carrier`, set only by seat 0's carrier
branch) keyed ONE row, the served Script row (the chain was skipped), so `carrier::ZeroTermsFor` drops its native keys and
the report names the Script row (review F1 of 6433cd5; host test `tools/carrier`). `VerifyZeroModel` (Install, no new address id) checks the live table
rows, the five pointer classes and the code bytes (A + its GetMagnitude target, B, E, C's head and tail): identical on
1.6.1170 / 1.5.97 / 1.7.104 (agentlog candlelight-phase2). A failure refuses only the model, loudly; seat 0 still installs.
- **What breaks:** recording outside an armed score call (the capture must stay scoped to the 0x0C original); recording
  before `orig()` or before the Serve* calls (the self flag and the served row are only final after them); adding a table
  row or changing a row's term without updating `kRowTerm` and `VerifyZeroModel`; treating -1.0 or a negative score as
  explainable; a row kind whose term can be zero for a non-data reason (D, the resistance multiply in C on a non-zero
  input) counted as explained.
**FIRE ONCE (ABI v47, 2026-11-24, `feat/cast-fire-once`, NOT field run).** `kCastFlag_FireOnce`: `FoNo` composed into
`CheckStartCastThunk` after the row's own bound (and into `ReanimateSeat.cpp` through `FireOnceHold`), `FoCastSink`
(`TESSpellCastEvent`) spends the handle's record in `core/FireOnce.h` `Ledger`. `ControlMap` refuses the flag at the call and
stops renewing a spent claim; `plugin.cpp` calls `ResetFireOnce` on load / revert. **To change what counts as a fire: the sink,
`Ledger::NoteCast` and `ToRecord` (live claims, else the newest recent ended one); to add a reason not to start: `FoNo`.** Test: `tools/fire_once/fire_once_test.cpp`.
- **What breaks:** any of it running for a claim without the flag (every entry tests it first); dropping a LIVE claim's record
  (it re-arms); spending on 0x0B (a request, an interrupt would spend it); ending the claim at the fire (un-teaches a proxy and
  opens the hand mid-release); moving the in-flight read to a caller that does not first require the hand idle.
**HARBINGER 1b CAST SLICE (2026-10-12):** every claim-driven refusal / substitution here is ranked on the Cast facet against the seat's displaced function (`core/FacetAttribution` "CAST SLICE"); never give a claim answer before that test, and never count it on the silent follow-on seats.
**THE ROOT-CAUSE FIX** the other five seats sat downstream of and could never reach:
a heal/buff-OTHER spell (kTargetActor/kAimed RestoreHealth — Healing Hands, Heal
Other, every delivery-flip proxy) was **NEVER GIVEN a `CombatInventoryItem` at all**
by the engine's own classifier (the 23-row table at `0x20163b0` has no row for
`(Health, self=0, hostile=0)` — RE notebook J3/J9). Hooks `VTABLE_CombatMagicItemData`
slot 1 (the per-effect classification visitor, `0x81d830`, ID 45321): if the effect's
owning spell (`+0x10`) is the live `kIntent_Cast` claim's DRIVEN form for the
deliberating actor (`+0x18` `CombatController*` → `attackerHandle`), force the
self-delivery byte at `+0x4c` to 1 **before chaining** — the classifier then keys the
SAME row a self-heal uses (Restore, creator `0x824510`). Deliberately NOT restored
after the call (a multi-effect spell re-enters this thunk once per effect on the SAME
resolver; delivery is a spell-level property, so every effect of that spell should see
the same forced answer within one classify pass — see the .cpp's comment).
- **What breaks:** `CombatMagicItemData` is NOT a CommonLib-declared type in this
  pinned rev — no header, no `static_assert`. Verification is by RTTI **mangled-name
  string match** (`.?AVCombatMagicItemData@@`) at install — the RE pass did not
  establish an `RTTI_CombatMagicItemData` Address-Library ID, though the pinned 3.7.0
  `Offsets_RTTI.h` does carry one (`{687623, 395938}`, CONFIRMED table 2026-09-15); the
  string match stays (a name mismatch refuses install, never a blind write).
  **RUNTIMES (2026-09-15, `feat/apmf-1.5.97-pass`): placed on 1.6.1170 AND 1.5.97**, by
  the CONFIRMED address table's "CastClassify.h SEAT 0" slot-1 row — the ctor (SE
  `0x780F5C`) stores `[+0x10]=MagicItem`, `[+0x18]=CombatController`, `[+0x4c]=self
  flag` byte-for-byte as on AE, the slot-1 thunk is SE `0x7811F0` (id 43931), the
  vtable resolves via SE id 265000 (`0x1686BF8`). The gate is EXACT-VERSION
  (`1.6.1170 || 1.5.97`), not `IsAE()/IsSE()`; every other binary that loads (VR, any
  other 1.6.x/1.5.x) is refused with a loud line naming the version. F2b (2026-10-05):
  exactly 1.7.104 opens too (ctor `0x832A90`, visitor `0x832D20`, KeepBestRow and the
  classify table identical to 1.6.1170). The REAL guard against a wrong-id resolve is
  the RTTI mangled-name string compare — in 3.7.0 a missing id is never a null resolve
  (`IDDatabase::id2offset` `report_and_fail`s past the end and otherwise `lower_bound`s
  with no equality check off VR, so it silently returns the NEXT id's offset); the
  `vt.address() == 0` test that precedes the RTTI walk is unreachable belt-and-braces
  (Fable tier-3 on c70767c, SEV-4). INI kill-switch `[CastSeats]
  EnableSeat0Classify` (default 1).
  Install ordering vs `core/EquipGate.cpp`/`core/CastSeats.cpp` does not matter
  (disjoint vtable). Runs on the combat thread; the classify path itself does one lock-free
  RCU read (`TryGetCastSeatClaim`) and calls the chained original. `ServeUnclassedHeal` also
  takes the leaf mutex `g_healLogMx` once per served/NOT-served log line (dedup), never across
  an engine call.
  **`ServeUnclassedHeal` EXIT LOGS (apmf-restore-serve-exitlogs):** every early exit of the
  unclassed-heal serve (`NotServed()` + `enum NoServe`, above `ServeUnclassedHeal`) logs
  `[restore-serve] <spell> (<id>) NOT served: <reason> (<values>)` once per (spell, reason)
  under the leaf mutex `g_healLogMx` (set `g_noServeLogged`). Exits 8/9 (NoClaim,
  ClaimNoTarget) dedup per (spell, actor, reason) in `g_noServeActorLogged`, so an unclaimed
  NPC never hides the follower's line. Logging only; the exits and their order are unchanged.
  Exits 1, 3, 4, 5 and 6 fire for every classified spell, so they are claim-gated: each does
  one `attackerHandle.get()` plus one RCU claim read (`TryGetCastSeatClaimForForm`) and logs
  only when a claim drives the spell. Exception: for a loosely heal-shaped effect (beneficial,
  Health, magnitude > 0, any archetype; exits 1, 5, 6) with no live claim, one line per spell
  is logged anyway with `(no live claim on this actor at classify time; ...)` under reason
  tag `|0x80`. So "never classified" is distinguishable from "classified without a claim".
  Exits 3/4 (no effect / base effect) stay gated. Keep any new exit routed through `NotServed`.
- **PLACEMENT SPELLS + ROWLESS ROW SUBSTITUTION (feat/apmf-buff-summon-seats, 2026-10-05).**
  `IsPlacementSpell` (exported): a spell with a SummonCreature or Reanimate effect is never
  self-forced (spell-level; Reanimate's only row is {Reanimate, OTHER}, so forcing self dropped
  it from every row; Summon's rows 14/15 share one creator), and `ControlMap::ApplyRequest`
  resolves a target-0 claim on it to the claimant (APMF-B39's block, call-site edit).
  `ServeRowless` (after the chained visitor, after `ServeUnclassedHeal`): for a CLAIMED driven
  form with a target handle whose effects key NO row with a creator (and none is heal-shaped),
  each effect goes to KEEP-BEST with the engine's own Script row (row 22 beneficial / row 9
  hostile). Script's creator builds a bare 0x20-byte `CombatMagicCasterScript`; its slots read
  nothing archetype-specific (0x0C sets a blackboard timer from the effect's own aiDelayTimer);
  the row scores by the effect's own aiScore and KEEP-BEST's best starts at -1.0. Restore is
  not used for rowless (its 0x07 reads the effect's AV as a restore percent; its 0x0B/0x0C set
  the 15 s MagicRestoreRestrictionTimer). The "keys a row" test replicates the visitor key
  (`kAvKeyedArchetypes`, primary then secondary AV) against `kExpectedRows`, and Install
  compares all 23 LIVE table rows with `kExpectedRows` (+ both Script rows share one creator)
  before enabling it; any mismatch refuses only this part, loudly. **The lookup MAP holds
  every ValueModifier row again under archetypes 4 / 5 / 32 / 34** (map builder AE 0x81DCA0 /
  SE 0x7816C0 / 1.7.104 0x833190) -- so a PeakValueModifier Health self heal (Close Greater
  Wounds) DOES key the Restore row natively, contrary to `ServeUnclassedHeal`'s banner;
  `ServeUnclassedHeal`'s `AlreadyClassed` test only knows arch 0 and so calls KEEP-BEST a second
  time with the SAME row for those (same row kept; adds to the resolver's +0x48 score sum).
  Left unchanged here (not this brief's scope); open for the heal road.
  **What breaks:** feeding a non-claimed spell to `ServeRowless`; deciding "rowless" from
  anything but the replicated key (a native row must always win); adding a row without updating
  `kExpectedRows` (Install then refuses, by design). Open review items: APMF-B58 (b)(c), APMF-B59 (d)(e)(f).

**ABI v50 CARRIER ROW (H-C1, 2026-11-30, NOT field run).** `ClassifyThunk` has a branch at the TOP (before the self-flag
force): when the deliberating actor's live claim drives a CARRIER copy (`CastSeatClaim::carrier`, never the raw flag),
the resolver classifies that copy (`seat.proxy == spellForm`) and the claim outranks (`ClaimOutranksClassify(..., true)`,
the counted decision), every effect is handed to KEEP-BEST with the ONE Script row of the spell (9 any hostile, 22 else) and
the visitor returns 1 WITHOUT the chain (`carrier-probes-re.md` 6.1: the visitor writes nothing but through KEEP-BEST).
`t_served` and the explained-zero capture are set as after the chain. The self-flag force and its diagnostic skip carrier
claims. `ArmCarrier` (called once from `plugin.cpp` right after `castseats::Install`) arms it: `[CastSeats] EnableCarrierRow`
(default 1), seat 0 hooked, `g_rowlessOk`, `equipgate::ScriptItemsHooked()`, `kCastSeat_Script`, else `CarrierNotArmedReason`.
THE CAPACITY READER: `CapacityRefuses(actor, item, why, scriptRow)` is the ONE reader of the engine's magicka capacity gate
(spell types kSpell / kLesserPower / kPoison, `CalculateMagickaCost` through the verified row
`CastClassify.MagicItem.CalculateCost`, permanent Magicka by the AVO vcall, the Concentration factor = the kept row's
minimum cast time GMST read from the live table's `+0x10` at Install, `g_rowMinCast`). GAME THREAD ONLY (it calls the engine
and walks perks): `DescribeAdmission`, the carrier line in `ControlMap::ApplyRequest` and the probe's capacity line. Never from
a seat. `CapacitySentence` is its text. `SpellHealShaped` / `SpellHasHostileEffect` are the spell-level readers the carrier
block uses.
Extension points: to change which row carries, edit `CarrierRowFor` in `core/CarrierLogic.h`, to change the capacity
verdict, edit `CapacityVerdict` there (the numbers come from `CapacityRefuses`).
What breaks: calling the chain for a carrier copy lets a native key add a second row, setting the self flag for it keys a
self row, `CapacityRefuses` off the game thread. `CastClassify.cpp` is past ~1500 lines after H-C1: the next brief that
touches it proposes the split.

### `native/core/CastSeats.{h,cpp}` — ch.8b: THE ENGINE CAST SEATS (the keystone)
**BOUND-BOW PLAN 2.3 CHARGE GUARD (2026-12-15, NOT field run).** `ChargeGuardHolds(actor, out)` (combat thread): a LIVE DRIVING claim (`ControlMap::LiveCastClaims`) whose driven form is a hand's `currentSpell` (`CastingHandWhere`, the ONE "a hand is casting it" reader; `FoHandCasting` now calls it by pointer) and whose spell is a guarded shape (`core/ChargeGuardLogic.h` `kChargeGuardShapes`, facts from `equipgate::SpellShapeOf`). `ChargeGuardNote` counts held / stood (`SeatCountsLine` appends `chargeGuard held= stood=`) and logs the first held leaf per (actor, claim). `[CastSeats] EnableChargeGuard` (default 1), armed in `Install` with a covered row. The deny itself is `core/ActionGate.cpp`. **To guard another shape: one `kChargeGuardShapes` row + one `GuardedShape` case (host test `tools/charge_guard`).** What breaks: making the predicate take a lock or a lookup under the RCU read; adding a timer (the `currentSpell` read is the end condition).
**ABI v46, FOURTEEN TYPES (2026-11-23, `feat/seat-unseated-casters`, NOT field run).** `SeatTypes()` now also lists Stagger
(bound kTarget), Disarm (kNone), TargetEffect (kTarget) and Paralyze (kTarget); each row carries its
`APMF_API::CastSeatCoverage` bit. `CoverageMask()` (stored once at the end of `Install`, any thread) feeds
`APMF_ServeInfo::castSeats`. `EffectAlreadyOn()` exports the redundancy walk for `EquipGate.cpp`.
`[CastSeats] EnableHostileRowSeats`. **To seat another caster type: one `SeatTypes()` row (vtable id, name, bound, bit),
one bit in `CastSeatCoverage`, and the vtable row's `slots` in `tools/verified_addresses/spec.json`.**
- **What breaks:** adding a type whose 0x0A is not the shared base or whose 0x0D is not the shared `ret` (Reanimate: its
  own, never listed here); giving a hostile row bound kCaster; reading `g_startOrig` from `CoverageMask` (it is a map
  written at install, the mask is the atomic copy); renumbering a coverage bit (byte-shared with MFO).
**HARBINGER 1b CAST SLICE (2026-10-12):** every claim-driven refusal / substitution here is ranked on the Cast facet against the seat's displaced function (`core/FacetAttribution` "CAST SLICE"); never give a claim answer before that test, and never count it on the silent follow-on seats.
While a `kIntent_Cast` claim {actor A, spell S, target T} stands, APMF answers the
vfunc seats the combat AI's OWN cast decision is built out of, so the NPC's own AI
selects, equips, charges, aims, fires and channels S at T — engine animation, engine
magicka, engine LOS/interrupts. **APMF makes no `EquipSpell`, `CastSpell`,
`CastSpellImmediate`, `NotifyAnimationGraph` or caster-state write anywhere.**
FOUR seats here, on **TEN caster vtables** since `feat/apmf-buff-summon-seats` (2026-10-05):
Restore, Offensive, Ward, Summon, Cloak, Light, Invisibility, BoundItem, Armor, Script
(`SeatTypes()` in `CastSeats.cpp`), RTTI-verified, each a VerifiedAddresses vtable row on all three
builds with its hooked slot functions listed in `Docs/VERIFIED-ADDRESSES.md`. Never Stagger, Disarm,
TargetEffect, Paralyze or Reanimate. History: Restore only, then + Offensive in v0.9.2
(`feat/offense-seat-scope`, a claimed HOSTILE spell classifies into Offensive); the 2026-10-05 widening
serves claimed self buffs (Oakflesh -> Armor, Candlelight -> Light, wards, cloaks, bound weapons,
Invisibility), buffs at another actor (their delivery-flip proxy keys the same row through seat 0),
summons (Summon) and rowless spells (seat 0's Script substitution). On those types the shared base
0x0A aimed a non-kSelf form at the combat target (the FOE) and 0x06 was the type's own native gate.
**NATIVE PLACEMENT:** a claim whose target is the claimant on a NON-kSelf spell (ControlMap resolves
that only for a summon / reanimate spell, `castclassify::IsPlacementSpell`) keeps the engine's own
placement: 0x0A chains, 0x0D leaves the engine default; 0x06 / 0x07 still answer from the claim.
**COMPOSED WHETHER (round 2, review SEV-2/SEV-3 of 3903988):** on the eight new types 0x06's claim YES
also needs the engine's own redundancy check -- `AlreadyApplied` replicates `0x81E6C0` (target via
GetMagicTarget; Light/Armor/Invisibility/Script/Cloak/Ward) and `0x81E400` (the CASTER; Summon/BoundItem):
"an active effect whose spell IS this magicItem", skipped for concentration (functor MagicCastOnTarget,
`ActiveEffect+0x40`, identical on all three builds; neither id is in the fork's 1.7.104 table, so it is
re-implemented through the fork's members, not called). Light serves only kSelf / kTargetActor delivery
(an aimed / location Light spell leaves no active effect to bound). Ward keeps its own magicka floor
(GMST `fCombatMagicWardMagickaCastLimit`, read by name at install; Ward is NOT seated without it): 0x06
refuses and 0x07 stops below it. `NativePlacement` also requires `IsPlacementSpell` (an explicit self
target on Heal Other must never chain 0x0A to the foe). Open: APMF-B58 / APMF-B59.
**What breaks:** dropping the bound re-casts persistent effects every hand cycle (Light = the 2026-08-19
CTD shape, summons re-summon); seating Light for a non-actor-borne delivery has no bound.
**PROBES (principle 5):** `[ch.8b seats] FIRST claim answer on the <Type> caster, seat 0xNN ...` once
per (type, seat), and `castseats::SeatCountsLine()` (per-type claim-answer counts 0x06/0x07/0x0A/0x0D,
plus native-placement 0x0A calls) in the `[ctcensus] HEARTBEAT`.
- `0x06 CheckStartCast` -> TRUE from the claim (magicka stays enforced by
  `MagicCaster::CheckCast` inside `CastSpell`; hand-idle/`bMLh_Ready` by the leaf's
  own 0x89f3c0; the equip by seat 0x0F). Bypasses only the vanilla health threshold,
  the effect-already-active test and the 15s restrict-timer window — the exact policy
  the claim replaces. **ONLY for a claim with a resolved target handle.** A SELF claim
  (RequestCast with target 0) ON A kSelf-DELIVERY SPELL is resolved to the CLAIMANT's own
  FormID and handle in `ControlMap::ApplyRequest` (the "A SELF CLAIM NAMES THE CLAIMANT"
  block, APMF-B39 CLOSED 2026-09-29), so every seat and EquipGate's 0x0F YES +
  deny-complete serve it like an ally claim. A NON-kSelf spell claimed at target 0 keeps
  target 0 and no handle (as before B39) and logs a rate-limited `not kSelf` warning
  (`SelfClaimLogDue`). Before that it had no handle: the seats chained native and the vanilla
  restore gate decided (AE 45371 / SE 43979: 15 s `MagicRestoreRestrictionTimer`,
  health < lerp(0, 0.5, ctrl)), and 0x0F's deny-complete was off for its hand. Still
  handle-less, on purpose: a deny-only claim and a degenerate `RequestEx(kIntent_Cast)`
  claim (documented as carrying no target). **What breaks:** dropping that block, or
  moving it before the FromPackage extraction or out from under `!denyHandOnly`, reopens
  the self gap or seats a deny-only floor; dropping its kSelf-delivery test hands a
  kAimed / kTargetActor spell the caster's OWN handle, so 0x0A/0x0D aim it at the caster
  (a stuck hand, or a kTargetActor spell applied to the claimant; review F1/F2 of
  `5250fb2`); the proxy mint's `castTarget != op.actor`
  test is what keeps a self claim from minting a delivery-flip proxy. An EXPLICIT self target (the claimant's own
  FormID) on a Touch / Aimed / TargetActor BUFF instead mints a SELF-FLIP proxy (kSelf copy; the block right after
  the delivery flip, feat/apmf-self-delivery-proxy) so no seat aims it at its own caster; hostile and non-placement
  kTargetLocation spells are declined (logged) and keep the old behaviour. Open review items:
  REVIEW-BACKLOG APMF-B41 (the degenerate kIntent_Cast doc sentence). STATUS "Phase 0c". 0x06 and 0x0A also feed the Restore census (`CensusNote`, Restore
  vtable only, read-only; `core/RestoreCensus`).
  **ch.25 (ABI v21):** 0x06 first asks `castguard::HoldStartCast` (claim-driven or native): an OFFENSIVE item of an
  actor whose winning guard carries `kCastGuard_LineOfFire` gets NO unless a <= 250 ms measurement says the line is
  clear (`core/CastGuard`).
  **ABI v18 `kCastFlag_OwnLineOfSight` (`OwnLosApplies`: the bit, not deny-only, target not 0
  and not the claimant):** 0x06 answers YES only on a fresh (<= 1 s) own-ray VISIBLE from
  `sightline::Read(actor, claim.target)` (lock-free, FormIDs, marks the pair asked-for) and NO
  otherwise (OCCLUDED / UNKNOWN / UNAVAILABLE / UNSUPPORTED; the census sees `false`); 0x07
  STOPS a channel on two consecutive OCCLUDED readings (occRun >= 2, newest <= 1 s), after
  the TTL / target checks; UNKNOWN / UNAVAILABLE never stop. **BENEFICIAL casts (fix/apmf-heal-los-friends):**
  when `OwnLosFriendsPass(a_this)` (no effect of `a_this->magicItem` is hostile, any delivery -- NOT ch.25's
  `Offensive()`, which exempts Self delivery) both seats read the FRIENDS-PASS verdict (player / teammate capsules
  do not block; core/Sightline); `passFriend` is stored only when the strict reading was not visible (the friend
  changed the verdict). `NoteFriendPassed` logs once per (actor, driven, target, friend) -- not expiresMs, which
  client Repoint heartbeats move -- the friend looked past, the name
  resolved in a `mainthread::Post` (never a form lookup on the combat thread). Offensive casts read strict. **What breaks:** reading the
  verdict any other way than `Read` (a lock or a form lookup on the combat thread); letting
  a non-VISIBLE verdict answer YES. The bit only means anything on RequestCast (a target): the
  degenerate `RequestEx(kIntent_Cast)` form has no target, so `ControlMap::EnqueueRequest`
  REFUSES the bit there by name (review SEV-3, 6d84bab) -- never let it through as a no-op.
  Every seated caster type carries these seats (ten since feat/apmf-buff-summon-seats; APMF-B53 (e)'s
  "Restore and Offensive only" wording predates that).
- `0x0A GetMagicTarget` -> `out->handle = claim target's native handle; out->ptr =
  nullptr`. THREE args with a hidden 16-byte sret out-slot (CommonLib declares two and
  is WRONG — the bug that CTD'd the passive probe). Handle form is the lifetime-safe
  one: all 12 consumers branch on `handle` first and resolve it refcounted.
- `0x07 CheckStopCast` -> STOP on claim TTL / target unresolvable / target dead /
  target reached the claim's stop percent (`CastFlags` bits 8-15; 0 = full
  restoration). Left native it stops at threshold+0.25 of the ALLY — a ~0.25s pulse
  for any claim whose trigger sits above the vanilla ceiling.
- `0x0D SetupAimController` -> writes `CombatAimController+0x30` (the aim-target
  override every aim reader honours first). ALWAYS writes: the claim's target on a
  match, the engine's own ctor default 0 otherwise, so this seat can never leave a
  stale override behind. Needed for kAimed heals (the projectile flies at the aim, not
  `desiredTarget`) and for a concentration heal's tolerance/LOS re-checks.
The FIFTH seat (`0x0F CheckShouldEquip`) lives in `core/EquipGate.cpp` — see there.
- **What breaks:** **SCOPE IS THE SAFETY ARGUMENT.** `GetMagicTarget`'s implementation
  (0x81e020) is the BASE, shared by 14 of the 15 caster vtables (Reanimate overrides it).
  Adding Stagger / Disarm / TargetEffect / Paralyze to the install list would let a claim aim
  their HOSTILE effects; adding Reanimate would replace its corpse targeting (its own 0x06
  corpse search feeds its own 0x0A / 0x0D). Removing `NativePlacement` aims a summon at its
  own caster. (2026-10-05: the list is ten types, see above.) (Corrected 2026-09-07: this note used to say "beyond Restore",
  which by then pointed the wrong way — Offensive has been in the list since v0.9.2 and
  is what makes an offense claim work at all. The rule is "no vtable a live claim does
  not need", not "Restore".) The second gate (`ClaimNamesThisCast`: deliberating actor holds the claim AND
  `this->magicItem` IS the claim's DRIVEN form) must stay too — and DRIVEN means
  proxy-when-one-exists, never "spell OR proxy": forcing the original kSelf form would
  heal the caster. Every thunk runs on the COMBAT thread: one lock-free RCU read, no
  mutex, no follower list, and only `CombatController` members below the AE +0x68
  divergence (`attackerHandle` 0x28). The target is a PRE-RESOLVED `ActorHandle`
  because a `TESForm::LookupByID` here would take the engine's forms-map lock.
  `+0x30` is the one RAW OFFSET in the tree (no `CombatProjectileAimController` class
  exists in the pinned CommonLib) — its three guards (INI kill-switch, install-time
  RTTI check, per-call exact vtable-identity check) are not optional; #20 says so.
  It carries NO runtime gate, by evidence, not by omission (CONFIRMED table
  2026-09-15, "MFO layout facts" CombatController row (c)): the `CombatAimController`
  ctor zeroes `[+0x30]` and the projectile aim vfunc7 reads it first on 1.6.1170,
  1.5.97 and 1.7.104. Same for `Out16` (the `GetMagicTarget` hidden sret out-slot,
  "GetMagicTarget sret" row: identical `{u32 @0, ptr @8}` on all three; SE `0x781CB0`
  + helper `0x782100`). Do not add a version gate to either construct; do re-cite the
  table if the shape is ever re-derived. G1 (2026-10-04): the whole `castseats::Install`
  is exact-version gated (`allowance::RuntimeSupported()`) because its slot indices are
  per-runtime facts, so these constructs are never reached off 1.6.1170 / 1.5.97 / 1.7.104
  (F2b 2026-10-05: aim ctor `0x809EE0` and GetMagicTarget `0x833510` identical there).
  Installed AFTER `core/AiCastSeats.cpp` on purpose so that passive probe keeps
  logging the ENGINE's raw answer beneath these.

### `native/core/ReanimateSeat.{h,cpp}`: ch.8b, the Reanimate corpse seat (ABI v42, `kCastFlag_CorpseTarget`)
MFO class plan card G7. The ONE caster type `core/CastSeats.cpp` never seats aims itself, so a claim that names a corpse
is served here: `CheckStartCastThunk` (slot 0x06) and `SetupAimControllerThunk` (slot 0x0D) on
`VTABLE_CombatMagicCasterReanimate`, installed by `reanimateseat::Install` at kDataLoaded after `castseats::Install` and
before the caster census (which then still logs the whole chain's answer). `CorpseClaim` reads the flag on a plain claim
read FIRST and only then asks `castseats::MatchClaim` (the exported wrapper of `ClaimNamesThisCast`, so the driven-form
match and the Cast-facet ranking are the same code as every other seat). 0x06: `StillCorpse` (resolves, life state dead,
form flags 0x820 clear), then the claim's handle is written to `reanimateTarget` (+0x28) BEFORE the engine's function, and
the result is read back from +0x28: still the claim's = kept (YES passes through, `aim+0x30` set as the engine's search
branch does), anything else = the engine's pick, zeroed, NO. 0x0D: engine first, then +0x28 and `aim+0x30` = the claim's
corpse, or 0 when `StillCorpse` fails. `Installed()` / `NotInstalledReason()` feed `ControlMap::EnqueueCast`'s refusal.
`[CastSeats] EnableReanimateSeat` (default 1). Counters and FIRST lines are passive.
**Depended on by:** MFO `apmf/Bridge.cpp` `BuildCastRequestLocked` (sets the bit for a Reanimate spell claimed at another
actor, ABI >= 42), `cast/BuffRoad.cpp` `BuffCorpseTarget`, `cast/Corpse.cpp`.
**What breaks:** seating 0x06 without 0x0D (0x0D always searches again: the engine's pick would be aimed at); writing
+0x28 AFTER the engine's 0x06 (its validity test would never see the claim's corpse: an unraisable corpse would be cast
at); returning YES in the replaced branch (the engine's own pick would cast under a claim that named another corpse);
offering a corpse that fails `StillCorpse` (the search does not test the disabled / deleted flags and can hand the same
handle back, which reads as "kept"); writing `aim+0x30` without the vtable identity guard; ranking a claim that does not
carry the flag (`MatchClaim` with `a_count` records a decision: a target-0 Reanimate claim would be counted as answered
here); calling `MatchClaim` at 0x0D with its own displaced function instead of 0x06's (`StartPrev`: a hook inside one
slot would split a cast); installing on any other caster vtable (the +0x20 / +0x28 members are this type's only);
chaining to the engine for a flagged claim that names no usable corpse (review F1: target not a loaded actor at the
drain, or 0 / the actor through RequestEx: `NoCorpseWhy`; the engine's pick would cast under the claim), which is
why `CorpseClaim` calls `MatchClaim` with `a_needTarget` false and tests no target itself.
Backlog: APMF-B285 to APMF-B290 (a corpse claim with no usable corpse is answered NO at both seats, review F1).

### `native/core/AiCastSeats.{h,cpp}` — OBSERVE-ONLY: the AI cast/equip-decision seats
Three independently-flagged, chain-unconditionally probes (`Install()`), all
`[AiCastSeats]`-INI-gated, all refused off exactly 1.6.1170 / 1.5.97 / 1.7.104 (VR included; G1
2026-10-04, `allowance::RuntimeSupported()` at the top of `Install()`): **GROUP A** — `CalculateScore` (0x0C) on
the 30 magic/staff `CombatInventoryItem` vtables (`EnableItemScoreProbe`, default
OFF). **GROUP B** — `CheckStartCast`/`CheckStopCast`/`GetMagicTarget` (0x06/0x07/0x0A)
on the 14 `CombatMagicCaster` vtables (`EnableCasterSeatProbe`, default OFF). **GROUP
C** (marth 2026-09-06, Opus PASS S) — `CalculateScore` (0x0C) on the four
WEAPON-class leaves (Melee/Ranged/Shield/Torch), which have **no CommonLib concrete
C++ class** (Docs/DENY-COMPLETENESS-AUDIT.md row 15's gap) but DO have vtable symbols:
since 2026-09-15 (`feat/apmf-1.5.97-pass`) resolved through the pinned 3.7.0
`VTABLE_CombatInventoryItem{Melee,Ranged,Shield,Torch}[0]` VariantIDs (SE
264523/264525/264527/264531, AE 210297/210299/210301/210305 — the CONFIRMED table's
"Group C" rows decoded all eight to exactly the disasm-confirmed vtables), **placed on
1.6.1170 AND 1.5.97** behind an EXACT-VERSION gate, and gated per class by an
install-time check that the LIVE function pointer already at vtable slot 0x0C equals
that runtime's confirmed `CalculateScore` entry (AE `0x8183e0/0x8188b0/0x818df0/
0x819480`; SE `0x77e0a0/0x77e550/0x77eac0/0x77f0e0` — the SE Shield/Torch entries are
0xF-byte arg-swap thunks, so the expected value is per runtime, never shared; stands in
for an RTTI-name match). Ships **ENABLED**
by default (`EnableWeaponScoreProbe`, default 1 — `CalculateScore` is scalar-return,
immune to the `GetMagicTarget` sret-ABI bug class this file's banner documents).
**ABI v22 (2026-10-12, weighting phase 1): both 0x0C thunks hand the engine's answer to
`equippref::OnScore` (core/EquipPreference.cpp)**, the ONE score lift: a ch.26 preferred item
(GROUP C weapons / shields / torches, GROUP A staves) or the form a ch.8b claim drives on its hand
(GROUP A) returns one step above the best competitor in its engine category. `kScoreSteerBias`
(+1000) and `SteerScoreForCastClaim` are DELETED; `EnableScoreSteer` defaults to 1 (marth D5) and
`Install()` ends with `equippref::Arm(...)`. GROUP C is no longer observe-only for a ch.26 item;
the WEAPON-SCORE line names a lift after `engineScore=`. The history below is kept as written.
A second, independent flag (`EnableScoreSteer`, default 0 until ABI v22) biases a claimed form's own
returned score upward by a fixed constant. **Where that bias lives MOVED on 2026-09-06
(F5 / DIAG RC5):** it used to sit in `WeaponScoreThunk`, whose `driven == itemForm`
test compared a WEAPON's FormID against a cast claim's driven spell form and so could
never match — dead code under any INI setting. It now rides `CalculateScoreThunk`, the
seat that scores SPELL/STAFF items (`SteerScoreForCastClaim`), hand-resolved from the
item's own `itemSlot.equipSlot`, and applies only when a live ch.8b claim occupying
that hand DRIVES that exact form (proxy if one was minted, else the spell). A deny-only
claim drives no form and can never bias anything. The dead weapon branch is deleted.
Still OFF by default.
- **What breaks:** GROUP C's `kWeaponClasses` table (VariantID + per-runtime
  CalculateScore RVA + category) is disassembly-CERTAIN for 1.6.1170 and 1.5.97 ONLY
  (CONFIRMED table 2026-09-15, "Group C" rows) — the gate is `IsRuntime1_6_1170() ||
  IsRuntime1_5_97()` (file-local helpers), deliberately NOT `IsAE()/IsSE()` (3.7.0's
  `IsSE()` is the `default:` arm, so any 1.5.x/1.7.x reads as SE and an unverified
  build would pass a family test). F2b (2026-10-05): exactly 1.7.104 opens too, with its
  own expected values (`calcScoreRva17`: `0x82D2C0/0x82D790/0x82DCD0/0x82E360`, each the
  1.6.1170 body). **The REAL guard against a wrong-id resolve on a build that DOES
  load is the slot-0x0C expected-value compare** — in 3.7.0 a missing id is never a
  null resolve (`IDDatabase::id2offset` `report_and_fail`s past the end and otherwise
  `lower_bound`s with no equality check off VR, so it silently returns the NEXT id's
  offset); the `vt.address() == 0` test ahead of it is unreachable belt-and-braces
  (Fable tier-3 on c70767c, SEV-4), kept only so `RecoverLiveOriginal(0, 0x0C)` can
  never read near address 0. A slot-value mismatch refuses that one class loudly, never
  a blind write; a NEW build could still resolve a DIFFERENT class at a matching value
  if the check is ever loosened; keep it exact and per-runtime. Adding a third
  binary means a third expected-value column sourced from a CONFIRMED table row, the
  same predicate change in `core/CastClassify.cpp` and `plugin.cpp`'s `[runtime]` line.
  **TASK2 (Shield slot 0x0F, `EnableDualWieldPreference`) rides inside this loop and so
  opens on 1.5.97 too** — re-derived (same review) and re-confirmed from the unpacked
  1.5.97 image: SE Shield vtable `0x1681C28` has 21 slots (= AE), slot 0x0F =
  `0x77DC90`, byte-shape-identical to AE `0x817FC0`, so `ShieldEquip_t` holds on SE;
  the row is in `Docs/ADDRESS-TABLE-2026-09-15.md` "Group C" (added post-confirmation).
  The 14 caster and 30 item VariantID lists (GROUP A/B) and the `<0x68`
  `CombatController` guards are confirmed on SE by the same table (14-seat / 30-combo
  / CombatController rows) — no gate, RTTI-verified at install.
  Melee+Ranged share the engine's arbitration category 0, Shield+Torch share
  category 3 — a weapon score can only ever decide within its own category
  (melee-vs-ranged, shield-vs-torch), so **this STEER cannot push a weapon above a
  claimed spell** — do not build a weapon-vs-spell lever on this.
  **CORRECTED 2026-09-07:** this note used to read "it can NEVER outscore a
  spell/staff that already claimed the hand", stated as a property of the WORLD
  rather than of the steer. It is not one. Nothing in APMF gates weapon ADMISSION on
  a claimed hand (0x0F is not hookable on the weapon leaves —
  `Docs/DENY-COMPLETENESS-AUDIT.md` row 15 + open gap 10), so a weapon the engine's
  own scoring already ranks above the claimed spell can still take the hand; MFO's
  `DIAG-2026-09-06-deny-heal-failures.md` row P5 lists exactly that as a plausible
  cause of a claimed heal holding a hand only briefly. What the ordering table
  `[1,2,4,0,3,5,0,6]` buys is that OUR steer cannot make it worse.
  **CORRECTED 2026-10-06:** 0x0F IS hookable on the weapon leaves, and `core/HandBlock.cpp` now
  denies weapon admission there into a hand a live cast claim holds (gap 10 closed; see that
  file's entry). It installs BEFORE this file, so the Ranged probe and Shield TASK2 wrap it.
  `kScoreSteerBias` is **1000.0f** (`AiCastSeats.cpp:501`), right-sized 2026-09-06 to
  measured magnitudes (Falmer War Axe 194, bow 81, magic 0.08-29) — it replaced an
  unmeasured 100000.0f placeholder, which this line quoted until 2026-09-07. And the
  bias no longer applies HERE at all: after F5 it belongs to the SPELL/STAFF seat
  (`SteerScoreForCastClaim`, `AiCastSeats.cpp:523-551`), driven by a ch.8b cast claim
  on the item's own hand. GROUP C keeps its observe-only probe and no steer.
  **[Probe] bRangedSelect (2026-09-29, phase 1 of the Ranged-selection deny, default 0 since v0.9.10, set 1
  for a field cycle, STATUS PRE-RELEASE CHECKLIST):** `RangedEquipProbeThunk` observes `CheckShouldEquip` (0x0F) on the
  RANGED vtable only, installed inside the GROUP C loop after that vtable's 0x0C identity check (so it needs
  `EnableWeaponScoreProbe=1`). Calls the original first and returns it unmodified; for a ch.17 claimant it
  logs the engine answer, the call site (per-runtime return-address labels `kRetAE`/`kRetSE`: pre-loop 44868 /
  43637, evaluate 44899 / 43666 passes set118/set148) and the sink verdict from
  `actiongate::RangedProbeClassify`. The slot's value is compared (log only) with the disassembled base
  `!IsFleeing` (AE 0x817FC0 / SE 0x77DC90, shared by Melee/Ranged/Shield); a foreign hook is chained, a null
  slot refused. Counters feed `actiongate::RangedProbeHeartbeat` via `RangedGateProbeCounts()`.
  - **What breaks:** this is the seat a phase-2 deny would answer NO at; it is observe-only now. Never
    install it on the Melee or Shield vtable from this block (same base function, different facet). The
    spec row `CombatInventoryItemRanged` lists slot 0x0F; the call-site labels are cosmetic, exact-version.
    Open review items: REVIEW-BACKLOG APMF-B36 (F2 = phase-2 prerequisite: refuse the deny unless the slot
    holds the base).

### `native/core/CasterTypeCensus.{h,cpp}` — PASSIVE caster-type census, `[ctcensus]` (2026-09-29)
**COMBAT SUBSTRATE (2026-10-13):** the 0x0B `NotifyStartCastThunk` also calls `combatsubstrate::NoteCastFired`
(one relaxed load when no substrate is open): the substrate's RELEASING mark rides this probe's seat (the
`fired` close itself waits for the TESSpellCastEvent, APMF-B93), and the 0x06
`CheckStartCastThunk` calls `combatsubstrate::NoteCastBuilt` on a YES (the `tree-outside-gate` close), so
`[Probe] bCasterTypeCensus=0` leaves a substrate closing on its claim's end / TTL / the cast event only (logged at OPEN,
`NotifyInstalled()`). Resetting the probe default to 0 before a release must keep this dependency in mind.
Answers design Q-L by observation: for every live DRIVING `kIntent_Cast` claim, which of the 15
`CombatMagicCaster` types the engine built for the driven form, whether it fired it, and the ZERO case.
Two observe-only seats on all 15 caster vtables (`CasterVtables()`, incl. Armor): **0x06 CheckStartCast**
(chain first, log the returned answer: "BUILT") and **0x0B NotifyStartCast** (void, observe then chain:
"FIRED", the engine's release from the hand; AE callers 0x89F2B0 / 0x89FEB0 / 0x8A2369, concentration
0x89EFB8; SE 0x808A30). Game-thread `Poll()` (Arbiter, after `nonaliasprobe`) opens one window per
(actor, hand, driven, target), reads the claimed hand's MagicCaster state and the kInstant caster, labels
the window with its PREDICTED classify row (`kRows`, the engine's 23-row table decoded from AE 0x20163B0 /
SE 0x1DF2B00, identical; `kAvArchetypes` from the flag table AE 0x1FD3028 / SE 0x1DB0028), prints
OPEN / BUILT / FIRED / OTHER / HAND / INSTANT / ZERO (3, 10, 30 s) / CLOSE (verdict) / SERIES (back-to-back
windows, e.g. an AUTO fan) and a 60 s HEARTBEAT with engine-wide per-type fire counts (every actor).
`core/CastObserve.cpp`'s anim sink forwards BeginCast/SpellFire tags (`NoteAnimEvent`).
`[Probe] bCasterTypeCensus` (code default 1, PRE-RELEASE CHECKLIST in STATUS). Installed after
`castseats::Install` (outermost on 0x06). Exact-version gate (1.6.1170 / 1.5.97 / 1.7.104), VR refused.
- **What breaks:** the thunks must never alter the chain's answer or skip `orig`. `g_mx` is a leaf lock:
  never log or call the engine under it (lines are collected, logged after). `kRows` is a LABEL only;
  never branch on it. The Armor caster vtable IS a real `CombatMagicCaster` on both runtimes (RTTI
  hierarchy walk; ENGINE_NOTES §0.28 does not hold for these binaries) and has its own VerifiedAddresses
  row since this change; the `DerivesFrom` walk at install stays the guard. A type that failed to install
  reads as zero: the install line names it. Never call `Actor::GetMagicCaster` here (it allocates on a
  null slot): read `magicCasters[]` directly. Open review items: `Docs/REVIEW-BACKLOG.md` APMF-B40.
  2026-10-05 (feat/apmf-buff-summon-seats): `LookupRow` knows the map's ValueModifier aliases
  (archetypes 4/5/32/34), `PredictRows` skips the self flip for placement spells and appends
  ` sub[Script]` when seat 0's rowless substitution applies, and the HEARTBEAT carries
  `claim seats answered 0x06/0x07/0x0A/0x0D [...]` from `castseats::SeatCountsLine()`. Labels
  only; never branch on them.

### `native/core/Input.{h,cpp}` — test surface (OPT-IN, DEFAULT OFF)
`InputSink` (keyboard button-down) → `Arbiter::DispatchHotkey` (+ each probe's
`OnHotkey`). `LogHelp` enumerates the registry's hotkeys.
**`Register()` adds NO event sink unless `[Input] EnableTestSurface=1` in
`Data/SKSE/Plugins/APMF.ini`** (2026-09-07). That single gate is what makes the
shipped DLL obey CLAUDE.md's "probes are FULLY PASSIVE: no hotkeys, no toggles":
with no sink, no scancode can claim a channel, flip a native bit or toggle the
non-alias observe switch in a player's game. `LogHelp()` is a no-op when the surface
did not arm.
- **What breaks:** test surface only — do NOT let gameplay logic depend on it
  (the real driver is the client API). Adding a channel needs NO edit here;
  hotkeys come from the channel's own `Hotkeys()`. **Do not re-arm the sink
  unconditionally**: every channel `Hotkeys()` entry is a real ControlMap claim on
  the crosshair-aimed NPC, and the native-bit probe writes live actor flags — that is
  a user-visible behaviour change from one stray numpad press, which is exactly what
  the gate exists to prevent.

### `native/core/Allowance.{h,cpp}` — the reusable ALLOWANCE TEMPLATE (Docs/ALLOWANCE-TEMPLATE.md §3)
**FORM LOOKUP LOCK (mit-3.7 F1b, 2026-09-24): threading.** `RE::TESForm::LookupByID`/`LookupByEditorID` now hold
the game's read lock on the form map for the find (3.7.0 copied the lock and held nothing). Proof:
Docs/ADDRESS-TABLE-2026-09-15.md "ADDENDUM 2026-09-24 (mit-3.7 F1b)". A read waits only while another thread inserts
or erases a form. Writers are leaf, and a thread that already holds the lock re-enters, so no lookup can deadlock.
Audit 2026-09-24: 36 sites, 0 risks, none under an APMF mutex. They run on MAIN (Drain, Pump, OncePerFrame, the
main-only SpaceQuery calls, kDataLoaded, kPostLoadGame), the save callback, and the `PackageGate` 0x49 thunk
(engine AI threads). The 0x49 lookup happens before `g_redirectMx` is taken. **What breaks:** holding an APMF mutex
that the game could wait on across a lookup. None can today. The `PositionCast.cpp` `Enqueue` comment about the
unlocked 3.7.0 lookup is history now. Keep the rule it states: no lookup on the caller's thread.

**SEAT SELF-CHECK (mit-3.7 F1, 2026-09-24):** `SelfCheckResult()` / `LogSelfCheck()` / (open backlog: APMF-B21 APMF-B22, APMF-B23)
**`SeatVerified(address, seat)`** over the generated `native/VerifiedAddresses.h` (175 rows per
runtime, incl. the F1b `BSReadWriteLock::LockForRead`/`UnlockForRead` rows, logged only, and the
ABI v12 gate-probe rows `Travel.GetOpenState` / `Travel.ScriptEventSourceHolder.GetSingleton`; `Docs/VERIFIED-ADDRESSES.md`). `InstallOnVtables` refuses a list whose expected RTTI
TypeDescriptor is unverified and skips each unverified vtable; direct guards in Hook, PackageGate
(+ EvaluatePackage), CastClassify, EquipSink (worker + both sites), MovementDeny (3 natives), CastSeats
aim seat, AiCastSeats Group C, PositionCast::Install, SpaceQuery::Install. `plugin.cpp` logs
`[selfcheck] ... N/N verified` after the `[runtime]` line. **What breaks:** a new id-based hook or call
without a spec row (tools/verified_addresses/spec.json) + regenerated header refuses itself at startup.
`DerivesFrom` (install-time RTTI derivation walk: reads the CompleteObjectLocator*
at `vtableAddr-8`, walks `ClassHierarchyDescriptor::baseClassArray`, confirms the
expected base's TypeDescriptor appears — the ENGINE_NOTES §0.28
CombatMagicCasterArmor lesson turned into a build-time-safe runtime check),
`InstallOnVtables<ThunkFn>` (header-only template: write_vfunc across a vtable
list after RTTI-verifying each, storing per-vtable originals keyed by runtime
address, logging + SKIPPING a non-deriving symbol rather than installing
blind), `Allowed` (the one shared "flip YES->NO" decision: a lock-free RCU
`ControlMap::TryGetOwningClaim` read — never a mutex), `AllowedCast`/
`AllowedCastForHand` (ch.8b `kIntent_Cast` exclusivity via
`ControlMap::TryGetCastClaim` — whose winner is the best LIVE claim, a TTL-elapsed
claim being skipped as a candidate so it can neither answer nor mask a live
lower-basis one before the Drain sweep; the `ForHand` overload additionally takes an
`allowance::Hand{kUnknown,kLeft,kRight}` the CALLER resolved from its own
engine-native signal, and ALLOWS without narrowing when it differs from the
claim's `CastFlags::kCastFlag_LeftHand` bit — feat/deny-perhand, INVARIANTS
#18), and `CastClaimNamesForHand` (the strict POSITIVE form of the same read: a
ch.8b claim must actually STAND, on THIS hand, naming THIS exact spell-or-proxy).
Consumed today by `core/CastGate.cpp` (T2c) and `core/EquipGate.cpp`
(T2a); T1/T3/T4 reuse the same pieces when built.
`CastClaimNamesForHand` exists because of H1: a ch.8 `kIntent_SelectSpell` claim
names the ORIGINAL spell, so the moment a delivery-flip PROXY is minted,
`Allowed(fid, kIntent_SelectSpell, proxyFid)` denied the proxied cast — and because
ch.8 and ch.8b were AND-ed, ch.8b's correct spell||proxy allowance could never rescue
it. Both gates now let a matching cast claim ADMIT its own form ahead of the ch.8
narrow. That rule OUTLIVED the drive that exposed it: with the engine seats the
**AI ITSELF** charges the proxy through `CastGate`'s `CheckCast`, so admitting the
claim's proxy there is what lets the NPC's own cast get off the ground at all.
`core/CastSeats.cpp` and `core/EquipGate.cpp`'s seat 0x0F read the richer
`ControlMap::TryGetCastSeatClaim` instead (spell + proxy + target + resolved
`ActorHandle` + flags + TTL in one RCU read) — same discipline, more fields, and the
same live-candidate rule: `TryGetCastSeatClaim`/`…ForHand` skip a TTL-elapsed claim as
a CANDIDATE rather than testing only the winner, so a lapsed claim can neither seat nor
mask a live lower-basis one before the Drain sweep.
- **What breaks:** `Allowed`/`InstallOnVtables`'s thunk callers run on COMBAT
  THREADS (§5) — never take a lock, never touch the follower/actor list, never
  call anything beyond the stored `orig` + one ControlMap read. `DerivesFrom`
  must run at INSTALL time only (main thread, kDataLoaded) — it is not
  thread-safe to call from a hot thunk (it doesn't need to be; install-once).

### `native/core/CastGate.cpp` — T2c: CheckCast allowance (the hard cast gate)
**HARBINGER 1b CAST SLICE (2026-10-12):** every claim-driven refusal / substitution here is ranked on the Cast facet against the seat's displaced function (`core/FacetAttribution` "CAST SLICE"); never give a claim answer before that test, and never count it on the silent follow-on seats.
Hooks `MagicCaster::CheckCast` (vtable slot **0x0A**) on `VTABLE_ActorMagicCaster[0]`
ONLY (the other two ActorMagicCaster vtable entries are base-subobject vtables of
the same class, not separate casters — patching them clobbers unrelated engine
vtables). Resolver = `MagicCaster::GetCasterAsActor` (an ordinary virtual call
through the object's own unhooked slot 0x0C). Denies any spell whose FormID
isn't the winning `kIntent_SelectSpell` claim's `param.form`; sets
`CannotCastReason::kMultipleCast` on deny. Refused off exactly 1.6.1170 / 1.5.97 / 1.7.104 (VR
included; G1 2026-10-04), install-once
(`plugin.cpp` kDataLoaded, after `hook::Install()`).
- **What breaks:** this is the PRIMARY cast allowance — CheckStartCast (T2's
  advisory twin, not built) leaks (a denied spell still fires per MFO field
  evidence); CheckCast is the one that actually stops the charge. Only
  `VTABLE_ActorMagicCaster[0]` may be patched at slot 0x0A — `[1]`/`[2]` are a
  DIFFERENT interface (anim-graph holder / event sink) at the same class.
  PER-HAND (feat/deny-perhand): `a_this` is already a per-hand `MagicCaster`
  (one per `RE::MagicSystem::CastingSource`); the ch.8b `kIntent_Cast` narrowing
  resolves the hand via `a_this->GetCastingSource()` (slot 0x15, ordinary
  unhooked virtual call) and feeds `Allowance::AllowedCastForHand`, so a
  single-hand cast claim leaves the OTHER hand's charge decision untouched.
  **INSTANT CASTER (INVARIANTS #18 amendment, 2026-09-29, `instantCaster` in
  `CheckCastThunk`):** for `kInstant` ONLY the ch.8b read is skipped
  (`castAllows = true`); ch.8 select and the H1 positive override still apply. Do NOT
  route it back through `AllowedCastForHand(kUnknown)` — that actor-wide floor refused
  a client's own direct casts, the AI's potions, and cut a running instant-caster
  concentration channel (the engine re-runs 0x0A every channel tick and calls
  `InterruptCast(true)` on NO: AE 34407 / SE 33629). **Do NOT exempt the voice caster
  (`kOther`)** (review F1, DECIDED): a busy voice caster makes a hand's CheckCast return
  `kCastWhileShouting` (AE `0x5B19B6`), so an unclaimed shout would block the claimed hand
  from starting; it stays on the actor-wide floor. The deny line prints
  `hand=?(instant)` with ch.8b `n/a`, or `hand=?(other)` with the floor's answer;
  `CheckCast ADMITTED ... on the instant caster` marks a cast the pre-amendment read would
  have refused. EquipGate keeps the `kUnknown` actor-wide floor for its neither-hand slot.
  **WEAPON ENCHANTMENTS (2026-11-24, `IsWeaponOnHit`, rule in `core/WeaponEnchant.h`, host test
  `tools/weapon_enchant/`):** the engine's on-hit road (AE `0x6C2FF0` / SE `0x6310A0` / 1.7.104 `0x6D5AB0`) asks the
  weapon hand's caster 0x0A with the weapon's enchantment as the form. Where ch.8 / ch.8b would refuse, a form that
  IS the enchantment the engine reads off that hand's equipped entry (verified row `CastGate.GetEnchantment`) on a
  non-staff weapon passes (`[t2c ench]`, not a served claim). A staff's enchantment is a cast: do NOT widen the rule to it.
  Row refused = rule off, logged as an error at install, enchantments stay denied. ch.25 (above
  this in the thunk) is skipped for the same form (`onHit`, read once for both). The hand's FORM is tested first
  (`NeedsEntry`): a staff's entry is never read. Arrow enchantments never reach this slot (the projectile applies them), poisons use the instant caster.
  **ch.25 (ABI v21):** on a HAND caster the thunk asks `castguard::DenyCheckCast` right after resolving the hand and
  BEFORE the H1 override; a YES refuses with `kMultipleCast` (castobs `NoteCheckCast`, byApmf). `castgate::Installed()`
  (true once the thunk is written) gates every guard claim. See `core/CastGuard`.

### `native/core/CastGuard.{h,cpp}` + `native/channels/CastGuard.cpp` — ch.25 CAST GUARD (ABI v21, 2026-10-12)
`kIntent_CastGuard`: two per-actor guards on an NPC's OWN casts, moved under Harbinger from MFO's
CasterConsent hooks (MFO branch `fix/mfo-gates-client-only`): `kCastGuard_LineOfFire` (the friendly-fire hold)
and `kCastGuard_ChannelRight` / `kCastGuard_ChannelLeft` (MFO's Exact concentration bound, per hand). NO hook of
its own and no engine address beyond the verified `SpaceQuery.IsHostileToActor` row: it rides
`core/CastGate.cpp` 0x0A (`castguard::DenyCheckCast`, HAND casters only, called right after the hand is
resolved and BEFORE the H1 positive override, so claim-driven offensive casts are held too) and
`core/CastSeats.cpp` 0x06 (`castguard::HoldStartCast`, first thing after the original is recovered, claim or not).
The channel (`channels/CastGuard.cpp`, ch.25) only logs Engage / OnOwnerChanged / Release. The claim is bounded:
`ControlMap::ApplyRequest` grants `castguard::TtlMs(param.fval)` (seconds; 0 = `kCastDefaultTtlMs`, clamp
`kCastMaxTtlMs`) and the generic Repoint renewal keeps it; `EnqueueRequest` refuses by `castguard::RefuseReason`
(CheckCast gate not installed, no / unknown / zero bits, bad fval, the player, LineOfFire or Bystanders while unarmed).
The two ControlMap readers `TryGetCastGuard` / `CastGuardActors` are DEFINED in `core/CastGuard.cpp` (ControlMap.cpp
is near its size cap): best LIVE claim by basis, tie earliest, bits masked to `kCastGuard_All`.
THE MEASUREMENT: `castguard::Pump` (Arbiter::OncePerFrame, after `sightline::Pump`, main thread) refreshes the seats'
`g_anyGuard` pre-gate from the snapshot, then measures up to 8 guarded LineOfFire casters per frame (round robin):
the aim (the live driving cast claim's target when that claim's spell is offensive, else `currentCombatTarget`),
then every high actor + the player in the caster's worldspace / cell: within `kLinePad` (80u) of the
caster-to-aim segment (projecting between) and not read OCCLUDED from the caster by `sightline::Read` (asked, so the
pair stays measured; unknown counts), or nearest to the aim (within 4096u, for the seat's `area x kUnitsPerFoot + kBlastPad`
test: EFIT area is in FEET, 64/3 u per foot, review SEV-2 of d2d591d). A Repoint is refused by the same `RefuseReason`.
Friendly = `!other->IsHostileToActor(caster)`, plus the player and teammates for a teammate caster. Published per
caster in a 128-slot SEQLOCK table (main writes; readers lock-free); slots of casters no longer guarded are emptied.
Seats trust a measurement for `kFreshMs` (250 ms): 0x06 answers NO unless fresh and clear; 0x0A refuses only on a
fresh BLOCKED reading. The channel bound refuses a concentration `SpellItem` on a bounded hand at 0x0A unless
`allowance::CastClaimNamesForHand` admits it. Every would-be refusal goes through `Decide`: Engine on the Cast facet
gets a hit and an overruled (refusal stands: the guard's client priority > Engine's) or a stood (allowed, logged).
Logs: `[ch.25] ... REFUSED / would refuse, ALLOWED ...` (per actor, spell, reason, 1.5 s), a 30 s `[ch.25] HEARTBEAT`.
BYSTANDER HITS (`kCastGuard_Bystanders`, bit 3, ABI v32, 2026-11-02, marth's crime ruling + "Bystanders only" + "New flag
bit"). Its OWN bit: `kCastGuard_LineOfFire` keeps exactly its released meaning (offensive non-Self spells, the friend set
above). NO new hook or seat. A BYSTANDER (`Bystander`, `core/CastGuard.cpp:320`) is not hostile to the caster, not the player,
not a teammate, not commanded by the caster / player / a teammate (`GetCommandingActor`, as `channels/CombatEntry.cpp`
`ActivelyHostile` reads it). `Measure` (`:343`) takes the claim's bits: the LineOfFire part is the released code path
(spell aim, `Friendly`), the bystander part runs only with bit 3 and aims at the actor's OWN `currentCombatTarget`
(never a cast claim's target). The slot gained `selfArea` (nearest bystander to the caster), `weapon` (weapon aim +
the nearest exposed bystander within `kLinePad` of the line to it) and `meleeFriend` (the nearest exposed bystander no
farther than min(target distance, `kMeleeMaxReach` 250u) + `kMeleeReachPad` 48u, because the Attack act() runs at
end-point pick while the target can be far, and within `kMeleeConeCos` 0.819 = 35 degrees of the direction to it).
(a) `castguard::HoldWeaponAttack` (`:762`) is called from `core/ActionGate.cpp` `ActThunkBody` (`:1344`), BEFORE the
`leafCat == 0` early return so `AttackFromCover` (no ch.7 category) is covered. `g_weaponLeaf` (filled at `:1612`,
PAIRED leaves only): RangedAttack = ranged (line), Attack / AttackLow / Bash / SpecialAttack = melee (arc only, a swing
does not travel), AttackFromCover = both (melee only while its target is within 250u, the slot's `targetNear` bit).
A creature the player OWNS (its `ExtraOwnership` names the player base 0x7, a bought horse) is not a bystander. Denied with the SAME ForceFail act()/pop() pair (t_pending, PopThunk). FRESH
readings only: an unknown one allows the attack and counts it (heartbeat "weapon attack(s) allowed, reading unknown").
Attributed on the CombatAction facet (`Decide`'s facet argument, `:483`). Ground / Flying / Perch attack leaves are
not held. (b) a Self-delivered hostile area spell or cloak (`SelfAoeArea`, cloak = `EffectArchetypes::kCloak` + its
associated spell) is held at 0x0A (fresh) / 0x06 (unknown holds) while a bystander is within area + `kBlastPad` of the
CASTER, on the Cast facet. Runes are TargetLocation spells, so they are LineOfFire items (the blast test at the aim).
`RefuseReason` (`:565`) refuses an unknown bit (`kCastGuard_All` 0x3F) and bit 3 while the measurement is unarmed.
SELF BLAST, PARTY (`kCastGuard_SelfBlastParty` bit 4, `kCastGuard_SelfBlastSummons` bit 5, 2026-11-25, opt-in, no ABI bump): (c) a Self-delivered
harmful area spell held while the player, a teammate (bit 5: also a commanded creature of the caster / player / a teammate, a player-owned
creature) is inside its blast + `selfblast::kPartyPad` 160u. Pure rule `core/SelfBlast.h` (host test `tools/self_blast`), engine facts and the wall ray
`core/SelfBlast.cpp`, measured in `Measure`, asked by `HoldsParty` at 0x06 and 0x0A. To add a kind of member: `selfblast::CountsAsParty` + its
one call in `Measure`. To change the radius: `selfblast::BlastOf`. `SelfAoeArea` / `Bystander` are untouched in meaning (`OwnedByPlayer` and
`CommandedByParty` were lifted out of `Bystander`, same tests).
Evidence (1.6.1170 / 1.5.97 / 1.7.104): the cast that lands asks CheckCast and then FindTargets in ONE function (0x5BBD40 / 0x54C950 / 0x5CA880,
called by the `SpellFire` handlers 0x7B7BA0 / 0x7B7BF0), a NO runs InterruptCast (0x5BBFA0). FindTargets 0x5BC160 / 0x54CD10 / 0x5CACA0: area =
EFIT feet x GMST fMagicUnitsPerFoot (0 with MGEF flag bit 11), actors by ORIGIN distance to the blast point (the magic node, or, when the costliest effect has an
explosion, caster origin + height x EXPL vertical offset mult: 0x5BC9F5 / 0x54D5D3 / 0x5CB599; the ray starts there too), not dead, not the caster, and a ray
(0x5BF0F0 / 0x54FA70 / 0x5CDC40, layer 45, the target's group, to mid height) unless `MagicItem::IgnoreLOS` (slot 0x5C). Explosion 0x146140 (dual 0x1462B0,
AE), chain explosions (EXPL flag 7, 0x146220) skip the area pass.
Explosion radius: record, or EFIT area x fMagicUnitsPerFoot when the effect has an area (AE 0x7CF2CA), x dual scale (`selfblast::ExplosionUnits`, the larger).
Wall rays: only for a claim-driven blast, only members inside it, 8 members x 3 to 5 rays per caster measure (three round the magic node, one per claimed blast's
explosion point, published as `Reading::points`). A blast whose point is not among them, or whose effects disagree on it, believes no wall (`ThroughWalls`). `JudgeNow` reads
before it takes the clock. A blast claimed at another actor is a TargetActor proxy and not read; guard claims are not united (the client puts the bits in its one claim). STATED GAPS: an explosion's spawned projectile
is not followed, the dual-cast scale is applied to a harmful explosion only at 0x0A, knock-down force without damage is not harm.
STATED GAPS (proved in the field via the `[ch.25] ... Self area` and `attack leaf` log lines, not by this code): the
hold is at the leaf's act() only, so a draw already in progress (the leaf's update(), slot 0x04, has no ch.25 seat)
is not stopped mid-draw. The cloak / rune area figures (associated spell EFIT area x 64/3) are not field-verified.
Evidence that 0x0A covers the RELEASE: `ActorMagicCaster` slot 3 `RequestCastImpl` and slot 6 `StartCastImpl` both
`call [vt+0x50]` on 1.6.1170 (`0x5B0840` / `0x5B0A90`), 1.5.97 (`0x541A70` / `0x541CB0`) and 1.7.104 (`0x5BF370` /
`0x5BF5C0`); on NO, slot 6 runs the cannot-cast handler (AE `0x5B1C20`), which interrupts.
- **What breaks:** a refusal at 0x0A on an UNKNOWN measurement (it would interrupt a release or a channel tick on
  no evidence; the ONE exception is the opt-in self blast party hold, INVARIANTS ch.25 (b)); 0x06 answering clear by fallback (principle 7); moving the 0x0A consult after the H1 override (claim-
  driven offensive casts would escape the line of fire) or onto the instant / voice caster (the client's direct
  stream and shouts are out of scope by contract); a lock or a form lookup on the seat path (the seats read FormIDs,
  the seqlock and one RCU snapshot; `Decide`'s `ClaimPriority` shared lock is taken only on a would-be refusal); a
  ray or an actor walk off the main thread (Measure is main only; `sightline::Read` is the lock-free ask); dropping
  the `Decide` priority test (the controller's degrade rule: enforce only against an outranked source); a measurement
  slot outliving its caster's guard (Pump empties it); adding a decay or let-one-through in Harbinger (client
  policy, INVARIANTS #18 ch.25 (e)); reading EFIT area as units (it is feet). Open review items: REVIEW-BACKLOG
  APMF-B70 (hostility over-holds aggroed non-faction-hostile combatants; self area spells unguarded; other-hand aim
  at 0x0A; log-throttle map never cleared).

### `native/core/EquipPreference.{h,cpp}` + `native/channels/EquipPreference.cpp` — ch.26 EQUIP PREFERENCE (ABI v22, 2026-10-12)
**ABI v33 PER-ENTRY STATE (2026-11-08, MFO-B262):** `Record` also writes the scoring into `g_items` (key
`actor << 32 | form`, one `ItemHandState` per scoring hand R / L / '?', same leaf `g_stMx`, cleared with `g_state`
and at the 4096 cap), and `GetItemState(actor, form, slot, out)` (the `GetEquipPreferenceItemState` slot) reads it:
Right / Left that hand only, Default the newest in any hand, `lifts` / `withheld` per item, the force counters per
actor. What breaks: keying it by the `g_lines` XOR key (it can collide across actors), or reporting a record from
an older claim as the winning claim's state (the `owner != h` test answers Declared).
The weighting rework, phase 1 (MFO `Docs/WEIGHTING-INVENTORY.md` "PHASE 1 PLAN", marth D1-D5). `kIntent_EquipPreference`:
a client DECLARES preferred items per hand (`SetEquipPreference`, `APMF_EquipPrefEntry{form, slot, rank}`); in
combat the engine's own `CalculateScore` (0x0C) answer for a declared item is LIFTED, never replaced. NO new seat and
no new address: `OnScore` is called by both `core/AiCastSeats.cpp` 0x0C thunks (GROUP C weapon classes, GROUP A the
30 spell/staff items), which chain to the engine first. The same function is the ch.8b spell steer (W2): the form a
live cast claim drives on the item's hand is lifted the same way (rank 0, ranked on the Cast facet).
**THE LIFT (D1):** `max(engine, best * (1 + kEquipPrefStepRel) + kEquipPrefStepAbs)` (5 % + 0.01). `best` = the
highest `itemScore` (+0x18) the engine holds for another item of `inventoryItems[GetCategory()]`, read IN PLACE
(the caller is that list's rescore loop, AE 0x80F380 / SE 0x777A50 / 1.7.104 0x824260; the look-alike loop at AE
0x811A5E is a DEAD twin with zero callers, MFO ENGINE_NOTES §0.43); items this actor's preferences or cast claims lift at an equal or better rank are left out (no
chase). Layout read: `CombatController+0x10` inventory, `CombatInventory+0` parentController (checked == the
call's controller), `+8 + cat*0x18` the lists (size at +0x10), item `+0x18` score, vfunc 0x0B `GetCategory`
= `int(this)`, a leaf on every concrete item class of all three builds; all static_asserted where CommonLib
declares them and disassembled 2026-10-12 (file header). 5 % comes from the LoreRim 10-12 log: 3599 same-item
rescores two passes apart rose at most 3.94 % (scores >= 1), and a rival not yet rescored this pass may still
rise by that much. **NEVER LIFTED:** engine score <= 0 (a bow with no arrows), EXCEPT the explained zero (2026-10-27, marth Q1 "any
data-caused zero", 2026-10-28 "regardless of class"): the driven form of a live ch.8b claim, engine answer EXACTLY 0.0, and
either `castclassify::ExplainZero` proves every row term the engine keyed in that call is 0 by the spell's own data (no
magnitude / kNoMagnitude, cost 0, Script aiScore 0) or the combat style gives the item's category a 0 multiplier
(`StyleZero`); it is then lifted like any steer, still subject to D5 Outranks, and logs `[ch.8b zero] ... EXPLAINED ... LIFTED` (refusals
warn `[ch.8b zero] ... NOT lifted: <why>`; both per (actor, form, outcome) at most every 10 s; HEARTBEAT counts both). With no
rival (`best` 0) the target is the floor `kEquipPrefStepAbs`, not 0; a declared item for a hand a live
cast claim holds (`handblock::HeldFor`, D3); any item while the source beneath the seat
(`facetattr::InsideSource(orig)`) is not outranked (`facetattr::Outranks`, Equip facet; Cast facet for the
steer: D5); a list that fails validation (`Unreadable`). **FORCE (D4):** `kEquipPref_Force` in the claim's
`param.ival` (Repoint) makes `core/EquipSink.cpp` refuse a governed engine equip into a hand the claim prefers
something for, unless it is one of that hand's items (`ForcedFor` / `ForceRefusal`), ranked by `RankEquipDeny`;
a refusal the sliders do not allow is a FORCE ANOMALY (warn line, `NoteForceAnomaly`, menu + heartbeat +
`APMF_EquipPrefInfo::forceAnomalies`). Harbinger equips nothing for a preference. Refusal (`ControlMap::
EnqueueRequest` -> `RefuseReason`): actor 0, the player, before `Arm`, `EnableScoreSteer=0`, no score seat.
Declarations (review of 7cda290, F4: the header's contract): `ClientAPI` Request/RequestEx of intent 26 calls
`NoteClaim(h)`; `Set` is a silent no-op for any other handle and only QUEUES (`g_pending`); `Pump` (main thread)
`ApplyPending` type-checks every entry (`LookupByID` + `Categorize` hand bits: a weapon, staff, shield or torch;
a spell, body armor, ammo or unknown form is IGNORED and named once in that declaration's line) and publishes a
copy-on-write `unordered_map<Handle, Decl>` through `atomic<shared_ptr>` (writers under `g_writeMx`; the seats
take no lock on it). A declaration is dropped when its claim ends by ANY road: `ClientAPI` Release -> `Forget`;
anything else (Harbinger releasing it, the Drain sweep of an unloaded actor) -> `Prune`, once a second on the
main thread, asks `ControlMap::IsClaimLive` per tracked handle and drops one that was live and is not, or was
never live 10 s after its request; `plugin.cpp` OnRevert calls `ResetAll`. F7: `BestRival` notes whether the
list's FIRST item (the previous pass's winner, the list is re-sorted descending only after the loop) is a
competitor; a scoring of an item that was LIFTED last time with a competitor on top counts a lost pass
(heartbeat, menu; no ABI field). F1: the sink's force step gives the claim's own client a separate `own client`
verdict (info line, `NoteForceOwnClient`), never a FORCE ANOMALY. Per-actor state (`GetState`) + the `[ch.26]` line dedup sit under one LEAF mutex taken after
every engine read. The channel (ch.26) only logs Engage / OnOwnerChanged / Release (a force escalation at warn).
Logs: `[ch.26] <actor> LIFTED / leading / OUTRANKED ... item= hand= cat= rank= engineScore= best-competitor=
-> result (claim h=)` (on change, 15 s floor), `[ch.26] HEARTBEAT` (30 s, warn on a new anomaly), the
WEAPON-SCORE / SCORE-STEER lines name a lift; the Equip facet header on the Harbinger page shows the counters.
- **The combat style does NOT veto the explained-zero lift (marth 2026-10-28):** "Currently, pre Class Update, we raise
  what the gambit asks for regardless of class, then the HMS skew kicks. Post class update, when enabled the Gambit wont
  allow enabling off class gambits. But HMS skew will still affect the more advanced classes." The gambit's request wins.
  The lift explains DATA zeros (every row term the engine keyed is 0) AND STYLE zeros (the controller's combat style
  gives the item's category a 0 multiplier: `[CombatController+0x38]` +0x30 magic / +0x38 shout / +0x40 staff for item
  type 4 / 5 / 6, the scorer's own read on all three builds, `StyleZero` in `core/EquipPreference.cpp`). Data is tried
  first; a style zero logs `[ch.8b zero] ... EXPLAINED by term style (combat style 0x.. gives item type N a score
  multiplier of 0 ...)` and counts in the heartbeat's own "by a 0 combat-style multiplier" counter. So STATUS "Cause 2"
  (Auri, magicScoreMult 0) is lifted for a claim. Class gating lives in MFO's gambit availability, not in Harbinger's score.
- **What breaks:** an additive constant (D1: the wrong shape on LoreRim, 0.22 to 1320); lifting a 0 score the
  spell's own row terms or a 0 style multiplier do not explain; adding a combat-style veto to the explained-zero lift
  (contradicts the ruling above); lifting -1.0;
  counting a lifted item as a rival (two preferences chase each other upward every pass); reading the
  category list off the rescore thread or without the parentController check; a lock held across
  `GetCategory` / the list walk; dropping the `Outranks` test (D2/D5: the lift is a deny of the answer beneath
  the seat and ranks like one); the force step refusing APMF's own enforce equip or the player's menu equip;
  a force refusal applied when the source outranks the claim (that is the anomaly, never a deny); keying the
  rival on the item FORM only (per-hand clones of a one-hander are distinct items); widening `kMaxEquipPreference`
  without an ABI bump. Scroll / potion / shout items are visible as RIVALS (read from the engine list) but
  are never lifted (their 0x0C is not seated). Publishing a declaration off the main thread (the type check
  does a form lookup). **Open review items: REVIEW-BACKLOG APMF-B75 (RankOf excludes items that will not
  actually be lifted), APMF-B76 (CastClaimHandle ranks with the wrong client when two clients hold different
  hands), APMF-B77 (BestRival does not verify `a_this` is in its own list), APMF-B78 (a slot-less left-hand
  preference passes ForceRefusal; the ~2 s force delay is not enforced), APMF-B226 (the no-rival floor lifts (0, 0.01)
  scores), APMF-B227 (the [ch.8b zero] throttle keys on a pooled form id), APMF-B228 (the zero-model self-check does not
  cover the per-row step or the visitor) -- read them before editing.**

### `native/core/RestoreCensus.{h,cpp}` — phase 0b Restore-caster census (PASSIVE probe)
Read-only. `[Probe] bRestoreCensus` (code default 1 for the field; STATUS pre-release
checklist). Two feeds: `NoteRestoreSeat` from `core/CastSeats.cpp` `CensusNote` at seats
0x06/0x0A, **Restore caster vtable only** (combat thread, one leaf lock, never an engine
call under it); `Poll` from `Arbiter::OncePerFrame` after `castobserve::Poll` (game
thread, ~200 ms, engine reads first with no lock). A window = (actor, claimed hand, driven
form) of a live, driving, restore-shaped `kIntent_Cast` claim (costliest effect a
non-hostile Value/PeakValue/DualValue modifier on Health/Magicka/Stamina). Lines:
`[census] ... OPEN`, `ENGAGE`, `STILL ZERO` (2/5/10/20/40 s), `CLOSE ... VERDICT`,
`HEARTBEAT` (60 s, always). Budget 30 lines / 10 s (heartbeat exempt).
- **What breaks:** `CensusNote` must never change a seat's answer or its arguments. At
  0x06 it runs after the answer is decided (the claim path is always YES; the native path
  records `orig`'s value). At 0x0A it runs BEFORE `orig` and only reads `this`/`cc`
  (review F3, APMF-B37). It filters on `g_restoreVtable` so the Offensive caster is never
  counted. "Caster seen" means first seen at a seat (construction is NOT hooked). Hand
  state is read from `GetActorRuntimeData().magicCasters[src]`, NEVER
  `Actor::GetMagicCaster`, which allocates a caster when the slot is null (review F2; the
  same fix is in `core/CastObserve.cpp`). A self claim on a kSelf spell now carries the claimant's own
  `targetHandle` (APMF-B39, closed 2026-09-29), so its window should ENGAGE with `claim
  YES` like an ally's; a self window with `claim YES=0` after that fix is a regression,
  not the phase-0c finding. Census `self` = target 0 OR target == the actor, so both the
  old and the new shape read as self. Review items: REVIEW-BACKLOG APMF-B37..B39 (all closed), APMF-B41/B42 (self-claim review).

### `native/core/EquipGate.cpp` — T2a: CheckShouldEquip allowance (per-item equip gate)
**THE THUNK IS A WRAPPER (D1, 2026-12-22, NOT field run).** `EquipGateThunk` (the address in the 30 vtables) captures
`_ReturnAddress()`, asks `handblock::SelectionDenied` and returns NO on a ch.17 deny, else returns `EquipGateBody` (the old thunk,
unchanged but for the captured site, now a parameter). So the deny is ahead of the engine's original, the Restore seat's
non-chaining YES and every other YES. INVARIANTS #20 "a NO without asking". What breaks: capturing the return address in the body
(it is the wrapper's), or asking after any YES exit. A denied staff skips the body's `inventory->dirty = true` for a live cast
claim; his other magic and staff items and `AskRebuildForItemlessClaim` still ask for the rebuild.
**THE PRODUCT HOLD (2026-12-23, `fix/orders-never-start`, NOT field run).** `ProductHold(actor, item, competes, facet, src, playerMenu)` is the ONE answer to "may this item take a hand that holds a cast claim's conjured weapon": the rule is `productgrant::AskHold` / `HandsFilled`, the priority is the GRANT's client (the claim may be over). Callers: the equip sink on every path (`pHold`, step 1b, verdict "hand held by the product of a cast claim") and the weapon 0x0F seats (`ProductHoldRefuses`), so the AI is not told yes and then refused. Not refused: that client, the player's menu, an unnamed caller, any unequip. Off with `bHandClaimBlocksEquip=0`. `HoldsProduct` also makes the sink govern an actor with no claim left. `UnequipWatch` (`core/EquipSink.cpp`) names who took a conjured weapon out (the engine's equip event, passive). NOT covered: a SPELL put into the hand never enters the sink. The engine's outfit routine clears the hands without the sink too: `core/OutfitSeat.cpp` holds that one back. **What breaks:** a hold that asks for a live claim (the bow outlives it), or one that forgets `TwoHanded` (a bow shows in one hand and fills both).
**BOUND-BOW PLAN 1.3 / 2.4 (2026-12-15, NOT field run).** `ProductAdmission(actor, item, refusingClaim, blacked, allowGrant, heldNow)` is the ONE reader of "the client's own cast product": live case = `ControlMap::LiveCastClaims` + `IsClaimProduct` (called after the RCU copy-out), grant case = `core/ProductGrant.h` `Table` under the leaf `g_grantMx`, honoured only while held, NEVER erased by a read (review R2 of 188ad9ae: a combat-thread read may predate the equip), erased by the sink's `NoteProductEquip` (every non-player equip of the item while it is in neither hand, before the thunk's early return, order in `productgrant::SinkEntry`; gate = the relaxed `g_grantCount`; review R1) and `ForgetProductGrant` (a governed actor's BoundItem conjure that is not a live product, review F1 of 91c0e792): keyed by base form, so these are what end a grant with its instance, bounded 1024, emptied by `ResetProducts`. Same client (`sources::ClientForHandle`) and not `blacked` = admit. `RecordProductGrant` (sink only), `ProductSiteFirst` (per (actor, item, site) once-gate). The product cache now also holds the spell's `bothHands` (carrierlogic::ShapeOf on its equip slot) and `concentration` facts for `SpellShapeOf` / `HasWeaponProduct` (the charge guard). Callers: EquipSink (BoundItem path), HandBlock DeclaredSetAnswer + Ch15Refuses, EquipAuthority Enforce. What breaks: calling `IsClaimProduct` / `SpellShapeOf` under any APMF lock (it may LookupByID); widening the sink's live case beyond the BoundItem path; dropping the sink's `NoteProductEquip` or moving it behind the early return, or dropping the non-live `ForgetProductGrant` (a grant then answers for the AI's own later conjure of the same bow, the first for a ch.15-only or unclaimed actor); erasing a grant on a read; recording it on only one side of the worker. Also open: APMF-B331, APMF-B332, APMF-B333 (counters only). Open backlog: APMF-B330 (first match, not BetterClaim-best; also ChargeGuardHolds).
**ABI v46 (2026-11-23, `feat/seat-unseated-casters`, NOT field run): two blocks right after the engine's answer.**
(1) ROW EQUIP ADMISSION: on the 8 Stagger / Disarm / TargetEffect / Paralyze item vtables (`g_rowItemVts`, spell + staff),
the engine's NO becomes YES for the claim's driven form on its own hand (`castWins`), unless the actor is fleeing,
`castseats::EffectAlreadyOn(claim target, spell)`, or (a spell item) Magicka is not above `currentAV`, the item's cost.
Ward + Bound Item (2026-11-25, armed apart, `g_ownRowEquipOn`): decision `core/RowEquipLogic.h` `Decide`, floors kept; to add a row: one pair there / in Install. `g_rowItemVts` maps each item vtable to its row's coverage bit and the admission reads `castseats::CoverageMask()` at
each call (review S1). `[CastSeats] EnableRowEquipAdmission`, armed only with all 8 hooked,
`RowEquipAdmissionArmed()`. (2) SKILL-GATE DENY: after an engine YES, an item whose (actor, spell) pair the skill gate
ever admitted is refused while no live claim drives the form and `castclassify::SkillGateRefuses` still holds.
INVARIANTS #20 argues both. **To admit another row: add its two item vtables to the list in `Install` and the count check.**
`[Probe] bCarrierProbe` (`core/CarrierProbe.h`, P1 / P3) is called between the `bRowVerdict` block and block (1): it must stay above
the admission, it reports the ENGINE's answer.
- **What breaks:** moving block (1) above the deny-complete block (it would admit under another hand's claim); dropping
  the fleeing / already-applied tests (he equips and holds a spell the 0x06 seat refuses); ranking block (2) (it must
  withdraw what Harbinger let in whatever the priorities say); exempting by form alone in block (2) (review S4: the
  exemption is the claim on THIS hand that outranks the seat's source); dropping the `dirty` write there (review S3:
  it is what makes the engine drop the leftover item).
**ITEMLESS REBUILD ASK + THE CLAIM'S PRODUCT (card 1dfcuabcr7c, 2026-12-08, `fix/boundbow-skill-gate`, NOT field run;
plan `Docs/research/2026-12/boundbow-plan.md`).** Bottom of `EquipGate.cpp`, declared in `EquipGate.h`.
(H1) `AskRebuildForItemlessClaim(cc)`, called by the WEAPON 0x0F thunk (`core/HandBlock.cpp`, evaluate sites, before its
`!engine` return): for each hand's DRIVING cast claim (a target, so never a deny-only floor), driven form = proxy else spell
(a carrier copy is its proxy); walk `cc->inventory->inventoryItems` (`parentController == cc` cross-check, refused and logged
once otherwise); no item for the form -> `inventory->dirty = true`, at most once per `pure::kItemlessRebuildRetryMs` (2000,
a floor, not an expiry) per (actor, driven form, claim handle). Combat thread; the records (`g_rebuild`) under a LEAF mutex;
`[CastSeats] EnableItemlessRebuild` (default 1, read once at Install, atomic). Lines `[ch.8b rebuild]`: first ask, "item
exists <ms> ms after the first ask" (once), STILL no item (warn, once per claim, posted to the game thread:
`DescribeAdmission` + spell list). The census CLOSE line reads `ItemlessRebuildRecord`. The magic thunk's own `dirty`
write above is untouched (a need-based version is a backlog question, not this change).
(H2) `IsClaimProduct(spell, item)`: THE reader of "the claim's product": an effect of the claim's SPELL with archetype
`kBoundWeapon` whose `data.associatedForm` is exactly `item`. The spell answers for its proxy (a pool copy shares the
source's `Effect*`, `CastProxy.cpp` Acquire), so no pool form is read off the game thread. Spell -> products cache (FormIDs
only, no form pointer or name; `ClaimProductName` resolves the item on use) under a leaf mutex; one `TESForm::LookupByID` per
spell per load, outside every APMF lock (F1b read lock). Any thread. `ResetProducts` empties it at kPreLoadGame and in the
revert callback (`plugin.cpp`, main thread; a generation count drops a read begun before the reset), so no answer keyed by
an FF spell id crosses a load. Through `handblock::HeldFor` it serves FOUR callers: the 0x0F seat, the sink, the
EquipPreference D3 lift and the SubstrateEquip restore.
Pure parts (`pure::Step`, `pure::ProductOf`): host test `tools/itemless_rebuild`.
**To add a product kind (a summoned item, a torch spell): one more archetype test in `ReadProducts`; HeldFor needs nothing.**
**To change the ask's cadence: `pure::kItemlessRebuildRetryMs` and the test.**
Open backlog (read before editing): APMF-B316 (other-hand floor vs the product exemption), B317, B318, B319.
- **What breaks:** the ask after the `!engine` return (a pass where the engine refuses every weapon never asks); no floor
  (a form that can never get an item rebuilds every update); the walk at the pre-loop (ScanCarried's rule); matching "any
  bound weapon" in `IsClaimProduct` (another spell's bound weapon into a held hand must stay refused); reading a proxy's
  effects off the game thread (the pool re-points them on main).
**HARBINGER 1b CAST SLICE (2026-10-12):** every claim-driven refusal / substitution here is ranked on the Cast facet against the seat's displaced function (`core/FacetAttribution` "CAST SLICE"); never give a claim answer before that test, and never count it on the silent follow-on seats.
Hooks `CombatInventoryItem::CheckShouldEquip` (vtable slot **0x0F**) on the 30
concrete spell/staff `CombatInventoryItemMagicT<item,caster>` instantiations —
the identical set MFO's own `CombatStyle.cpp` equip gate patches (mirrored here
APMF-side, mutex-free). Resolver = `CombatController::attackerHandle` @0x28
(`static_assert`s pin it `<0x68`, AE-safe). Denies any spell/staff item whose
FormID isn't the winning `kIntent_SelectSpell` claim's `param.form`.
Refused off exactly 1.6.1170 / 1.5.97 / 1.7.104 (VR included; G1 2026-10-04), install-once.
- **What breaks:** deliberately NOT the design doc's aspirational 87-vtable /
  Melee-Ranged-Shield-Torch count — verified 2026-09-02 against the pinned
  upstream that those 4 categories have NO CONCRETE C++ CLASS in the pinned
  CommonLibSSE-NG headers (CORRECTED 2026-09-15: the VTABLE symbols DO exist —
  `VTABLE_CombatInventoryItem{Melee,Ranged,Shield,Torch}`, now used by
  `core/AiCastSeats.cpp` GROUP C; what is missing is the C++ class, so 0x0F's
  per-class semantics on those leaves remain unverified and this gate still does
  not hook them; 2026-10-06: `core/HandBlock.cpp` hooks 0x0F on those four leaves for the
  hand-claim block, with the slot functions read per build), and
  potion/scroll/shout are deliberately excluded on the SAME v1.0.32 gameplay
  lesson MFO's own gate already proved (denying them would only ever be a
  false-positive block on combat drinking/shouting). Widen only on new header
  evidence, never by guessing a symbol name.
  PER-HAND (feat/deny-perhand): `a_this` (`CombatInventoryItem`) carries its
  OWN `itemSlot.equipSlot` (`static_assert`'d @0x20); compared against
  `BGSDefaultObjectManager`'s Left/Right Hand default objects to resolve the
  hand, fed into `Allowance::AllowedCastForHand` for the ch.8b narrowing —
  same per-hand guarantee as CastGate above. RUNTIMES (CONFIRMED table
  2026-09-15): the 30 item VariantIDs (28 + the two `_CombatMagicCasterArmor_`
  rows) decode to RTTI-verified vtables on 1.6.1170 and 1.5.97 with slot 0x0F a
  per-instantiation function on both (and on 1.7.104, F2b); the hand slots 19/20 are
  read through the fork's DOBJ `GetObject` since F2b (init flags +0xB90 / +0xB80 /
  +0xBC0 per build); the `CallSiteName` 0x0F call-site label table (`0x80fcd0`
  pre-loop, `0x813af2/0x813d38/0x814270/0x8144b2` selector; 1.7.104 `0x824bb0`,
  `0x8289d2/0x828c18/0x829150/0x829392`) is consulted on those two builds only — on
  any other binary the live RVA still prints, labelled "unlabelled". Open:
  REVIEW-BACKLOG APMF-B46 (those literals are call sites, not return addresses, so
  they never match; log labels only).
  `kIntent_SelectSpell`/
  `kIntent_Equipment` (`Allowed`, not `AllowedCastForHand`) stay actor-wide —
  unchanged, per-hand was scoped to `kIntent_Cast` only.
  **ch.8b SEAT 0x0F (feat/ai-cast-seats-impl) — the FIFTH engine cast seat and the
  ONE NON-CHAINING ANSWER IN THE TREE.** This thunk now resolves actor/subject/hand
  BEFORE calling the original, so that while a `kIntent_Cast` claim stands it can
  return TRUE for the claim's DRIVEN form on a RESTORE item vtable without chaining.
  It must: the five Restore ITEM templates OVERRIDE `CheckShouldEquip` with the
  static `0x81f7c0`, which reads its target STRAIGHT off the `CombatController`
  (`kSelf ? attacker : combat TARGET`) and runs `ShouldRestore` on it — so for a
  healthy follower fighting a healthy foe the original always says NO, the heal never
  enters the equipment set, no magic context is built, and seats 0x06/0x0A/0x07/0x0D
  are NEVER CALLED. There is no interposable seat between it and those fields, so
  chaining is not a weaker answer, it is no answer. INVARIANTS #20 states the
  exception and its three conditions. **Everything else in this thunk still runs
  strictly engine-answer-first.** Scope, all required together: `g_restoreVtables`
  (recorded at install from the two NAMED Restore symbols, never inferred), the
  claim's DRIVEN form (proxy-when-one-exists — the ORIGINAL kSelf spell must never be
  forced, it would heal the caster), and the claim's own hand when resolvable. The
  same block also DENIES the original kSelf spell's item while its proxy is being
  driven (N4 exactness — `AllowedCastForHand` permits spell||proxy and would
  otherwise let the AI take the hand with the self-healing form).
  **0x0F COMPLETENESS FIX + SEAT 0 REBUILD TRIGGER (feat/seat0-classify, 2026-09-05,
  RE notebook J9 / INVARIANTS #18):** below the driven-form match, any Restore item
  whose spell delivery is NOT `kSelf` and is NOT the live claim's driven form is now
  denied OUTRIGHT (`item->GetDelivery() != kSelf → false`) — vanilla data never
  produces one (no table row exists for it, `core/CastClassify.cpp`'s own finding),
  so this changes nothing today; it closes the path a stale/foreign heal-OTHER item
  could reach the hands after Release, on the wrong hand, or from a future source
  (`0x81f7c0` aims a non-self Restore item at `ctrl.TARGET`, i.e. the FOE). Also: this
  thunk now sets `a_cc->inventory->dirty = true` (one lock-free RCU read of the cast
  claim, reused by both this write and the block above) whenever the deliberating
  actor holds a live cast-seat claim — the rebuild trigger `core/CastClassify.cpp`
  needs to reclassify the claim's spell; see that file's entry above for the scope
  note. Per-call trace log added (`[EquipGate] EnableEquipGateLog`, default OFF) —
  the 0x0F force/deny decisions above always log at the seat's own throttle
  regardless of that flag.

**ABI v50 CARRIER ROW (H-C1, 2026-11-30, NOT field run).** Two additions keyed on the hand claim's `carrier` field.
(a) CARRIER ADMISSION, after the row equip admission: on one of the two SCRIPT item vtables (`g_scriptItemVt`, resolved at
Install from the hooked set, NOT in `g_rowItemVts`, which also gates the bRowVerdict probe and the hostile-eight arm), for
the claim's carrier copy on its own hand, `carrier::Decide(fleeing, onTarget, broke)`: overrides the shared Script timer,
"applies to the target" and "already applied" on the foe, keeps fleeing, applied on the claim's target, afford. Tag
`[t2a carrier equip]`. The afford test is ONE reader for both admissions (`SpellItemBroke`). (b) CARRIER DENY, after
`if (!engineSays) return false;` and BEFORE the skill-gate deny, unranked: `castproxy::IsCarrierForm(subjectForm)` and no
live outranking carrier claim drives it on this hand -> NO (`[t2a carrier]`), driven but the item is not a Script item ->
NO plus one ERROR per (actor, form) (trap T1). No dirty write. The Restore non-chaining YES never answers a carrier copy.
`ScriptItemsHooked()` arms `castclassify::ArmCarrier`.
Extension point: to admit a carrier past one more engine reason, edit `carrier::Decide` in `core/CarrierLogic.h`. Open: REVIEW-BACKLOG APMF-B308.

### `native/core/ActionGate.{h,cpp}` — T1: the combat behavior-tree allowance (ch.7 ONLY)
**ch.8b CHARGE GUARD (bound-bow plan 2.3, 2026-12-15, NOT field run; the file header's SCOPE is amended).** In `ActThunkBody` after ch.25: while `castseats::ChargeGuardArmed()` and something is controlled, a melee kind of `g_weaponLeaf` (Attack, AttackLow, Bash, SpecialAttack, AttackFromCover whole) or `g_blockAttackVt` (paired leaves only) of an actor for whom `castseats::ChargeGuardHolds` answers yes fails at entry by the ForceFail pair (`t_pending`), ranked by `ClaimOutranksTree(castHandle, .., "ch.8b guard")`. Never a cast leaf. What breaks: an act()-only deny (BlockAttack's pop lowers a guard); moving it before the substrate block or after the ch.7 leafCat gate (AttackFromCover has no ch.7 category).
**ch.33 COMBAT STYLE (ABI v45, 2026-11-11, `core/CombatStyle.{h,cpp}` + `channels/CombatStyle.cpp`, `feat/melee-moves`):** `kIntent_CombatStyle`
(33), `param.form` = a TESCombatStyle, `param.ival` = `CombatStyleFlags` (`kCombatStyle_EquipChoiceOnly`). Two `write_call<5>` seats, both
or neither: **B** `ExtraGetThunk` at Actor::GetCombatStyle +0xD (the one call to ExtraDataList::GetCombatStyle; the actor is `rcx - 0x70`,
`static_assert` on `TESObjectREFR::extraList`): an actor-wide live claim's style is answered in the place of the engine's own per-reference
override; **A** `UpdateGetThunk` at CombatController::UpdateCombatStyle's call to Actor::GetCombatStyle (+0x70, 1.5.97 +0x8A): any live claim's
style lands in the controller's cached copy (+0x38). The seats read `g_slots[64]` only ({seq, FormID, style*, flags | kLive} atomics; every write goes through `WriteSlot`, which makes `seq` odd, stores the
three values and makes it even again, and `Claimed` takes them from one even, unchanged `seq` or answers no claim: review F5; `g_hi` bounds the scan; one relaxed load of `g_n` while no claim stands). The channel's
Engage / OnOwnerChanged call `SetClaim` (form lookup on the game thread; not a TESCombatStyle or a 65th actor = INERT, logged), Release calls
`ClearClaim`. `Heartbeat` (from `Arbiter::OncePerFrame`): for an undecided claim, or every 5 s, `facetattr::Decide` vs the Engine source on
CombatAction sets or clears `kLive`; after a change, and once after a release, `EngineRefresh` calls the ENGINE's own UpdateCombatStyle on
`actor->GetActorRuntimeData().combatController`. `ResetAll` at revert / kPreLoadGame. Rows `CombatStyle.Actor.GetCombatStyle`,
`CombatStyle.ExtraDataList.GetCombatStyle`, `CombatStyle.CombatController.UpdateCombatStyle` (raw rows on 1.7.104) + `ProveSite` byte windows.
INVARIANTS #0 (n). Deny audit row 33.
`EngineRefresh` holds the actor by a counted reference, requires loaded + alive + in combat, and reads the controller pointer immediately before
the one engine call; its comment carries the threading argument and names the unproven part (controller lifetime across the call, APMF-B298): review F4.
**THE OWED REFRESH (2026-11-17, `fix/ch33-refresh-retry`):** `EngineRefresh` answers `Refreshed::{kLanded, kNoController, kNoActor, kWaits}` and
never returns silently. `Heartbeat` step 2 (the rank) sets `Book::refresh` + `why` on a change; step 3 tries every owed refresh EVERY FRAME until
it lands or the actor has no controller, and every `kWatchMs` (250) compares the controller ADDRESS of each live claim that owes none with
`Book::cc` (the controller its last landed refresh wrote): a different non-null address owes a refresh ("new controller"). Step 1 does the same
for released claims (`g_released` = {id, tries}, requeued on `kWaits`, dropped when landed / no controller / no actor / a newer claim stands).
Log: one `cannot run yet: <reason>` line per owed refresh, one `refreshed ... (<why>, after N attempt(s) that could not run)` line at the
landing; the totals line carries `refreshes that had to wait` and `owed and waiting now`. To add a reason a refresh must wait, add one `else if`
to the `wait` ladder in `EngineRefresh`. Open findings to read before editing: REVIEW-BACKLOG APMF-B298 (controller lifetime across the call).
**What breaks if you change this:** answering in seat B for an `EquipChoiceOnly` claim makes it actor-wide. A slot store that bypasses `WriteSlot` breaks the seqlock (a reader can take a new style with old flags). Publishing a slot's FormID before
its style pointer hands a reader a null or a stale style. `kLive` must be set only by `Heartbeat` AFTER `TryGetOwningClaimBasis` finds the
claim (inside Engage the publish has not happened yet). Clearing `Book::refresh` anywhere but on `kLanded` / `kNoController` (or returning early from `EngineRefresh` without a result) brings back the
2026-11-17 failure: a claim that goes live while the controller is INACTIVE never reaches it and the follower fights by the engine's style
(bow never drawn). A retry that skips any of `EngineRefresh`'s reads (the `combatops::Pending` test, the gates, the pointer read right before
the call), or that dereferences the address kept in `Book::cc`, widens APMF-B298 into a use after free. Refreshing an INACTIVE controller is
NOT proven safe (the engine's function writes `[controller+0x10]+0x1C4` with no null test). `EngineRefresh` must stay a call of the engine's function: writing `cc->combatStyle`
ourselves skips the engine's inventory-dirty flag and is the write this channel exists to remove. A released claim that was ever live must be
queued in `g_released` or the controller keeps the claimed style until the engine's next refresh. `g_bmx` is a LEAF (no engine call, no log
under it). The thunks must hand a null actor / list to the original untouched (the engine passes what its handle resolved to). A slot is
keyed by FormID: `ResetAll` at every load boundary or the next world's actor with that id reads the old style. The seats are among the
hottest in the DLL (27 engine call sites reach B): nothing but the atomics there. Open: REVIEW-BACKLOG APMF-B298, APMF-B299.

**ch.32 AVERSION (ABI v41, 2026-11-11, `core/Aversion.{h,cpp}` + `channels/Aversion.cpp`):** `kIntent_Aversion`,
`param.fval` = weight in (0, 1). The channel only keeps `aversion::SetClaimant` / `ClearClaimant` (claimant reference handle
-> FormID, `g_mx` shared_mutex leaf, game-thread writers). The seats (three `write_call<5>`, `Install` at kDataLoaded after
ch.31): **C0** `FindBestThunk` at the standard selector's call to its scorer (slot 0x06 +0x68): original first, then `Shape`
when the pick's handle is a claimant (`ClaimOf`: table + `ControlMap::TryGetOwningClaimBasis`) and `Averted(foe, claimant,
weight)` (hash of the pair, the session seed and the 6 s window index) is true: `PassScope` arms `t_pass` (thread_local) and
the scorer runs again. **X** `IsValidThunk` (1.6.1170 / 1.7.104: false for an excluded candidate) or `ScoredLookupThunk`
(1.5.97: the null handle for an excluded one). **F** `FallbackLookupThunk` sets `t_pass.fallback` (the pass scored nobody:
the first answer stands). **Fitness test** (`UnfitReason`, review H2-1 of `0a052e1`): the second pass's answer is used only
when it passes the scorer's own four penalty tests, asked by CALLING the scorer's functions (`g_refLoc` RefLocation,
`g_inArea` InCombatArea with radius `[[controller+0x10]+0x1B8]` when under `*g_areaLimit` (the scorer's RIP constant,
1024) or in another space, `g_cross` CrossSpaceReach, the candidate's vfunc `+0x4C8` with false, `g_fleeing` IsFleeing);
a failed or untestable answer keeps the claimant (`g_keptUnfit`, line outcome 5). `Install` proves it read-only: four more
`SeatVerified` rows (`Aversion.RefLocation` / `InCombatArea` / `CrossSpaceReach` / `IsFleeing`), `ProveSite` on the four
penalty E8s inside FindBest and three byte windows (`FitSpec`: radius load, limit compare, dead vcall); any miss refuses the
whole seat. The Engine source is ranked on Target (`facetattr::Decide`). `Heartbeat` from
`Arbiter::OncePerFrame`; `ResetAll` at revert / kPreLoadGame; `RefuseReason` from `ControlMap::EnqueueRequest`.
**Open deferred findings:** `Docs/REVIEW-BACKLOG.md` APMF-B283 (extra claimants excluded without their own Target-facet
rank), APMF-B284 (attribution under the claimant's FormID).
**Depended on by:** MFO `apmf/AversionClaims.cpp` (class Conjurer / Healer, gated on ABI 41). **What breaks:** using the
second pass's answer without `UnfitReason` (the foe idles on an unreachable target or leaves a healer for a corpse);
calling the fitness functions with anything but the scorer's own arguments (the controller, a `RefLocation` of the
candidate, the radius the scorer loads); **also:** answering a
second-pass pick when `t_pass.fallback` is set or the pick is 0 (the claimant would lose to a lost target, or the foe to
nobody); leaving `t_pass.active` set after `Shape` (every later scoring pass on that worker would exclude stale handles:
`PassScope` and the catch both clear it); patching C0 before X and F; storing the originals after the patch; using the
1.6.1170 X site on 1.5.97 (IsValidTarget is inlined there, +0x2AC is mid-instruction); a weight of 1 (a cross-actor deny
with holes: INVARIANTS #0 (m) condition 3); reading a form or the group list in the thunks (they compare handles only; `UnfitReason` resolves just the attacker's and the answered handle, the two kinds the scorer itself resolves);
moving the draw back to per-re-score (the share of time then depends on fCombatSelectTargetUpdateTime). ch.20's slot 0x06
thunk calls the original slot (which holds C0) and THEN applies a pin, so a pin wins: keep that order. INVARIANTS #0 (m),
DENY-COMPLETENESS-AUDIT row 32. RE: `Docs/research/aversion-target-selector-re.md`.

**ch.7 HOSTILE OFFENSE (ABI v40, 2026-11-11, `core/CastLeafNature.{h,cpp}`):** `kCombatActionCat_Offense` means hostile
actions. In `ActThunkBody`, after the `(denyMask & leafCat) == 0` pass and BEFORE the ForceFail, a leaf that carries the
Cast bit under a mask that does NOT name Cast looks up `g_castLeafKind` (vt -> `castleafnature::LeafKind`, filled in
`Install` only for leaves whose read `castleafnature::Install` proved) and calls `PassesOffenseDeny(kind, thread, actor,
handle)`: true = EVERY effect of the spell the leaf is about to cast declares beneficial (`BenignArchetype` allow-list,
neither flag; any Script effect or unlisted archetype = undeclared = denied; `NatureOf`; NightEye always and Dispel only on a Self-delivered spell are on the list, Q92), the leaf runs. An UNDECLARED spell the same client holds a live cast claim for passes that client's own deny (`OwnClaimHolds`: `TryGetCastSeatClaimForForm` + `sources::ClientForHandle` equality on the deny handle and `CastSeatClaim::handle`, Q91; hostile never passes this way) The read: thread context
window (+0x128 header, +0x130 offset, bounded by header+0x0C), `MagicItem*` at context+0x08 (spell leaves), `TESShout*`
at +0x20 (shout leaf, judged over all variations). Proof per runtime in `castleafnature::Install`: six `CastNature.*`
rows (`SeatVerified`) + byte windows + the Enter's call landing on the verified helper. `Heartbeat` from
`Arbiter::OncePerFrame`. INI `[CombatAction] bHostileOnlyOffense`. **Depended on by:** MFO's G3 flee
(`apmf/Disengage.cpp` `DisengageDeny::HostileOffense`, gated on ABI 40). **What breaks:** consulting the nature when the
mask names Cast (Cast must deny every cast); answering true on any doubt (unreadable, undeclared and a throw all deny);
turning `NatureOf` back into a deny-list ("beneficial unless hostile" passed Self script-only spells: review F1), or adding
an archetype to `BenignArchetype` without a ruling;
moving the check before the substrate / ch.23 / ch.25 blocks or after `t_pending` is armed; adding a leaf to
`g_castLeafKind` without its proof; reusing 1.6.1170 offsets on 1.5.97 (the helper keeps the context in r15 there, the
shout Enter in rbx); calling `castleafnature::Install` after the cast leaves are classified (the map stays empty and
every cast is Offense, silently the old behaviour). `ActionGate.cpp` is at 2435 lines: the next brief that touches it
plans a split. INVARIANTS #17b. Open: REVIEW-BACKLOG APMF-B279 (the two `<bool>` cast leaves carry no ch.7 category),
APMF-B280 (no query of the effective Offense semantics), APMF-B281, APMF-B282.
**COMBAT SUBSTRATE (2026-10-13, S2a, #0 (j)):** `ActThunk` consults `combatsubstrate::ForLeaf` FIRST (after the
observe-only probes, before ch.23 and ch.7) when `combatsubstrate::AnyLive()`, passing the node (`a_this`; the
spell-equip path reads AcquireResource<2>'s resource name from it, `channels/SubstrateEquip.cpp`): a leaf of a holder under its substrate
that is not one of the cast leaves, the spell-equip path (both only with a driving cast claim) or a structural node is force-failed with the SAME ForceFail act()/pop()
pair, then `LeafDenied` counts it. `g_leafIdx` (vt -> 0..69 kLeaves / 70..73 kSearchLeaves / 74..94 kParamLeaves, only
paired nodes) is built at the end of `Install()`, which also installs act + pop on the 21 PARAMETERISED nodes
(`core/BehaviorTreeCatalog.h` `kParamLeaves`, review F1 of a512763) when `[CombatSubstrate] bCombatSubstrate=1`;
`SubstrateLeavesPaired()` must read 95 (every concrete NodeObject class on both runtimes; of the 21, 12 denied, 2 cast-gated, 7 pass incl. the two Idle waits, round 2) or the substrate refuses
(so ch.23's search-leaf install, `[PursuitLeash] bPursuitLeash`, is a substrate dependency). **What breaks:** never move the substrate
check after ch.7 / ch.23 (the allow-list must be whole); never deny without arming `t_pending` first.
**UNRESOLVED-ACT PROBE (2026-10-26, `fix/apmf-gate-probe-proxy-name`, PASSIVE):** when `ResolveDeliberatingActor` answers 0 for a
`g_leafIdx` node while `AnyLive()`, `ProbeUnresolvedAct` logs ONE `[substrate] GATE UNRESOLVED act` line per substrate window
(`combatsubstrate::WindowSerial()`, bumped by every `TakeSlot`): node index + name + vtable RVA, the control, `master_controller`,
both attackerHandle reads as RAW handle values (A +0x28, B [+0x20]+0x28) and the OS thread. It re-reads only the words the resolve
read, resolves no handle, and the act still goes on as kNotHolder. Never let it change the verdict or the resolve.
**THE MOVEMENT HOLD (2026-10-25, `fix/apmf-ooc-substrate`; the "MOVEMENT HOLD" block above `HoldAct`):** a FAILED child
fails its Parallel and the Parallel interrupts every sibling (AE 47425 `0x85B150`), so force-failing the movement leaves
failed the Combat Parallel and killed its Action half every frame (field 2026-10-20: no substrate cast was ever reached).
For a held holder `ForLeaf` answers `kHold` for the node NAMED "Movement Parallel" (BSFixedString at node+0x08; the
Movement tree's root, one construction per runtime); `ActThunk` then runs only the Parallel's own DATA PUSH
(`ActionGate.Hold.ParallelDataPush`, AE 47532 / SE 46278 / 1.7.104 raw `0x874BC0`: an empty Parallel), never its Enter,
records `{thread, node}` in `g_holds`, and the new slot-0x04 seat `HoldUpdateThunk` (Parallel vtable only) does nothing
while `combatsubstrate::HoldsMovement` stands, else ends the node through SetFailed + Ascend (one tree restart, native).
pop / interrupt / SaveGame / LoadGame stay the Parallel's OWN on its valid empty data; `PopThunk` drops the record.
**What breaks:** running the Parallel's original act (its Enter spawns the movement threads) or pushing anything but its
own 0x20 (its own pop / save / load read it); routing any slot but 0x04 (a save made while held must stay a valid empty
Parallel); calling `ForgetMovementHolds` while that controller lives (the hold is then lost: its next update is the
Parallel's own on an empty array, which completes it); the install check that the original act's +0x11 E8 targets the
verified push (another mod's hook in slot 0x02 refuses the hold). `[CombatSubstrate] bSubstrateMovementHold=0` turns it
off (the substrate opens with the hole logged); a hold that did not arm REFUSES the substrate. Backlog: APMF-B187 (stale hold records), APMF-B188 (the release restart). APMF-B186 is fixed by the explained-zero lift.
**HARBINGER 1b (2026-10-12):** every ch.7 deny (`ActThunk`) and ch.23 leash deny / end (`LeashAct`, `UpdateThunk`) is
decided by `ClaimOutranksTree` (`core/FacetAttribution` `Decide`, source Engine, facet CombatAction) after every
mechanism check: it enforces only when the claim (now read with `TryGetOwningClaimBasis` for its handle) outranks
Engine; otherwise the leaf runs (orig) and a `[ch.7]` / `[ch.23]` "leaf RUNS" line is logged (5 s per actor).
`Install()` (kDataLoaded, refused off exactly 1.6.1170 / 1.5.97 / 1.7.104 with VR included (G1
2026-10-04), install-once) hooks the 70
`VTABLE_CombatBehaviorTreeNodeObject_*` leaves (`apmf::cbt::kLeaves`) at vtable slot
**0x02 (act)** and slot **0x03 (pop)**, RTTI-verified through
`allowance::InstallOnVtables`. `ActThunk` resolves the deliberating actor from
`control+0x158` (both hypotheses, probe-proven), reads ONE lock-free RCU claim
(`kIntent_CombatAction`'s `ival` category mask) and, when the node's install-time
category is named, DENIES it as `CombatBehaviorForceFail`'s own act()+pop() **PAIR**:
it records `{node, control}` in a `thread_local` pending-pop and invokes ForceFail's
original `act()`; `PopThunk` then routes that node's very next `pop()` (same thread,
same step — the runner's protocol, `core/BehaviorTreeCatalog.h` "The node protocol") to
ForceFail's original `pop()`. Categories: offense leaves (12 names) and the four cast
leaves (Cast|Offense).
**ch.23 PURSUIT LEASH (ABI v16, `kIntent_PursuitLeash`) lives here too, on its own intent.**
14 leash leaves (`g_leashLeaves`): the ten pursuit leaves (`kPursuitLeafNames`, goal = the
combat target via the resolving controller's `targetHandle`) and the four search leaves
(`apmf::cbt::kSearchLeaves`, goal = the combat group's search centre, `CombatGroup+0x100`,
valid when `+0x110` is non-null -- the engine's own unlocked read). They carry NO ch.7
category; `ActThunk` routes them (`g_pursuitIdx`) to `LeashAct` BEFORE any ch.7 logic, which
reads the ch.23 winner only. `PursuitDenies()` = the per-actor leash (`g_leash`, anchor
HANDLE + radius, written on the game thread by `SetLeash`/`ClearLeash` from
`channels/PursuitLeash.cpp`, dropped by `ResetLeash` at load/revert) and denies only while
actor->anchor > radius and goal->anchor > actor->anchor (same cell/worldspace, live anchor).
Two seats: act() = the ForceFail pair (act/pop installed on the four search vtables by
Install, same thunks, same maps); slot **0x04** `UpdateThunk` on the 14 leaves ends an
already-running leaf with the engine's `SetFailed(thread,1)` + `Ascend(thread)` (verified rows
`ActionGate.Pursuit.SetFailed/Ascend`) after checking `cur_node == this && phase == 1`. Arms only
with INI `[PursuitLeash] bPursuitLeash`, the ForceFail pair, both rows and act+pop+update on all
14 (`PursuitArmed()`; ControlMap refuses ch.23 otherwise). `PursuitHeartbeat()` (Arbiter, ~30 s,
zeros included) prints per-leaf seen / denied-at-act / ended-at-update and the pass reasons.
**RETIRED 2026-09-05 (feat/ai-cast-seats-impl), do not re-add without re-reading why:**
the `CombatBehaviorContextMagic` CreateContextNode deny (`kCastContextNodes`) is GONE —
hooks and classification both — and so are the two IMPLICIT deny sources
(`kIntent_Cast` ⇒ Cast, and `kIntent_SelectSpell`+`kActFlag_Drive` ⇒ Cast). A cast
claim is now DELIVERED BY the AI's own magic branch (`core/CastSeats.cpp`); denying that
branch would silence the very cast being claimed. The context node was also the seat
whose act()-only deny caused the months-live data-stack CTD. `kIntent_Cast` is invisible
to this gate today; only an explicit `kIntent_CombatAction` claim arms anything.
- **What breaks:** the PAIR is the whole fix for the 2026-09-04 recurring deck CTD
  (INVARIANTS #18 "act()/pop() pair"): an act()-only ForceFail leaves the node's OWN
  `pop()` to pop `sizeof(node state)` for a 4-byte push — balanced by accident for the
  4-byte leaves, a data-stack corruption for CastImmediate/Concentration/RangedAttack
  (0xC), GroundAttack (0x18), FlyingAttack (0x30) and catastrophic for the ContextMagic
  node — which is why that one is now never hooked at all). Never classify a vtable that
  is not `Paired()` (both maps); never arm the deny when ForceFail's `act()` OR `pop()`
  failed to resolve (Install refuses both together). `t_pending` is `thread_local` on
  purpose — the runner calls `pop()` synchronously on the same OS thread with nothing in
  between; a global would race across combat threads. Thunks run on COMBAT threads (§5):
  no lock, no follower list, only the stored originals + ControlMap RCU reads.
  **Never make `kIntent_Cast` (or any future cast claim) contribute a Cast deny here** —
  it would suppress the AI's own cast branch, which is now the cast facet's delivery
  mechanism. COVERAGE TRADED by dropping the context node, stated plainly: an explicit
  `kIntent_CombatAction(Cast|Offense)` claim now suppresses only the four FIRING leaves,
  not the CONTEXT-BUILD path, so the AI may build a magic context and equip a spell it
  then cannot fire (Docs/DENY-COMPLETENESS-AUDIT.md, open gap).
  **ch.23 leash -- what breaks:** the update() half must END a running leaf only through the
  engine's `SetFailed` + `Ascend` pair, never a raw field write, never SetFailed alone, never a
  push/pop of its own (the node's OWN pop() must run after it -- INVARIANTS #18 "the update()
  half"); keep the `cur_node`/`phase` check in front of it. Never arm with only the act() half.
  Never give a leash leaf a ch.7 category, and never let ch.7's mask decide a leash leaf (ch.23
  is its own facet). The seats never look up a form: the anchor is a handle resolved on the
  game thread. The target distance comes from the SAME controller that resolved the actor
  (`ResolveController`). Open items: DENY-COMPLETENESS-AUDIT gap 14; REVIEW-BACKLOG APMF-B32.
  **HELD ENGAGEMENT + LEASH RETURN (2026-10-12, INVARIANTS #0 (i) condition 4):** `PursuitDenies` PASSES a pursuit leaf
  whose goal (`targetHandle`) is the actor's held target and a search leaf whose group searches for it (`CombatGroup+0xFC`,
  `cbt::kGroupTargetToSearchFor`) when `HeldOutranksLeash` (`ActionGate.cpp:526`, review F-3) finds the engagement claim's
  `ClaimPriority` on CombatAction >= the leash claim's (tie = engagement), counted `held-engagement=` / `leash outranked`.
  `LeashAct` / `UpdateThunk` stamp per leashed actor when a search leaf ran / was denied (`StampSearch`, `:311`; read by
  `SearchSeenAgeMs` / `SearchDeniedAgeMs` `:1658` for the hold's search-elsewhere drive); `LeashReturnPoll` (`:1673`,
  Arbiter, 250 ms, `[PursuitLeash] bLeashReturn`) gives a leashed, UN-held, in-combat actor whose search was leash-denied
  in the last 1.5 s a ch.24 internal bound (X = anchor, R = radius) until it has not searched for 3 s, holds an
  engagement, leaves combat or loses the leash; a return not carried for 3 s is RELEASED with a warning and not retried
  for 10 s (review F-6). **What breaks:** never exempt a goal that is not the held target or against a leash that
  outranks the engagement; never give a held actor a leash return (the hold drives it to its held target instead).
  **[Probe] bRangedSelect (2026-09-29, PASSIVE, default 0 since v0.9.10):** rides the existing
  act()/pop() thunks, no seat of its own (`RangedProbeInstall`, the RANGED-SELECT PROBE section above
  `ActThunk`). In `ActThunk`, BEFORE any deny: for a ch.17 claimant (`ControlMap::TryGetEquipSet`) it counts
  the leaf (only while the claim owns Right or Left) and, for `EquipObject` / `EquipRangedWeapon`, reads the
  context item (`thread+0x128` window, `+0x130` offset, CombatInventoryItem* at context+8 -- the bytes AE
  48124/48126 and SE 46955/46957 read) and logs it with `RangedProbeClassify`'s sink verdict (the sink's steps
  2-6 over `equipsink::Categorize`). In `PopThunk`, on the normal path only, for `CheckUnreachableTarget`: the
  thread state (`+0x148`) before the node's own pop() = its outcome. `RangedProbeHeartbeat` (Arbiter, game
  thread) prints per-actor leaf summaries ~15 s and a RULE C line ~30 s.
  - **What breaks:** the observer must stay read-only and must never sit on the denied-pair path of
    `PopThunk` (the pending ForceFail pop returns before it). `g_rsLeafIdx` and the three leaf vtables are
    written once in `RangedProbeInstall` and published by the `g_rsEnabled` release store; keep the thunks'
    acquire loads. The context offsets are measured, not CommonLib's; re-measure before reusing them.
    The window is read ONLY when the leaf's own attack-state test would read it (`RsEquipLeafWouldReadWindow`,
    review F1: AE 48124/48126 `cmp [actor+0xC8],0x10000000`, SE 46955/46957 `test [actor+0xC0],0xF0000000`)
    and only below the window header's top. Open review items: REVIEW-BACKLOG APMF-B36.

### `native/core/BehaviorTreeCatalog.h` — the combat behaviour tree catalog, `apmf::cbt` (clean room, 2026-10-27)
Replaces `core/CombatBehaviorRE.h` (removed 2026-10-27: its own comment said it was copied from a GPL-3.0
CommonLibSSE-NG fork; marth chose a clean-room re-derivation). Every value was re-derived from our three
executables; evidence per value in `Docs/BEHAVIOR-TREE-CATALOG.md`. Holds: the node protocol (runner phases,
act 0x02 / pop 0x03 / update 0x04 / slot 0x05 on an aborted result, the act/pop data-stack pair, ForceFail's
pair), the slot typedefs (`Act_t`, `Update_t`, `SetFailed_t`, `Ascend_t`), the thread offsets (`kThreadCurNode`
0x138, `kThreadPhase` 0x14C, ...) and `TreeControl` (+0x158 owner, whose +0x20 is the CombatController),
`ControllerMini` (combatGroup 0x00, attackerHandle 0x28, targetHandle 0x2C), the CombatGroup search fields
(`kGroupTargetToSearchFor` 0xFC, `kGroupSearchLoc` 0x100, `kGroupSearchLocSpace` 0x110),
`RTTI_CombatBehaviorTreeNode`, and the 95 `CombatBehaviorTreeNodeObject*` vtables: `kLeaves` (70
parameterless), `kSearchLeaves` (4), `kParamLeaves` (21, with the substrate's `ParamKind`), each sorted by name,
plus `ForceFailIndex()`.
- **Depended on by:** `core/ActionGate.cpp` (every act/pop/update seat, the ForceFail deny pair, ch.23 leash,
  the movement hold), `core/CastObserve.cpp` (leaf names), `channels/CombatApproach.cpp` (Attack / Bash /
  FindWeapon), `channels/CombatSubstrate.cpp` (the 95-entry allow-list; `static_assert` that the three
  tables sum to `kLeafCount`), `channels/SubstrateEquip.cpp` (keys on the name `CombatBehaviorAcquireResource<2>`
  and `CombatBehaviorEquipSpell`).
- **What breaks:** a name change breaks every name lookup above (they are by string: the offense / cast /
  pursuit / movement lists in ActionGate, the structural prefixes `CombatBehaviorChildSelector_` /
  `CombatBehaviorFallbackSelector_` in CombatSubstrate, the two SubstrateEquip names). `kLeaves` must stay 70
  (ActionGate's `std::array<REL::VariantID, 70>`). A new or changed vtable needs its row re-derived (method in
  the doc) and the matching `tools/verified_addresses/spec.json` row; never type an id in from anywhere else.
  The protocol block is what justifies the paired deny: re-measure before changing ActionGate's pairing.

### `native/core/PackageGate.{h,cpp}` — T3: the 0x49 package-offer gate (ch.9)
**(This entry replaces MAP's old `core/AliasPkgProbe.{h,cpp}` section, corrected
2026-09-07: that file NO LONGER EXISTS — the probe graduated into this gate on
2026-09-03 and MAP kept documenting the deleted throwaway for four days.)**
`Install()` ← `plugin.cpp` kDataLoaded: `write_vfunc` **0x49**
`CheckForCurrentAliasPackage` on `VTABLE_Character[0]` ONLY (never PlayerCharacter —
§0.38), refused off exactly 1.6.1170 / 1.5.97 / 1.7.104 with VR included (G1 2026-10-04). Thunk `TESPackage*(Actor*)`: if the actor holds the winning
`kIntent_OfferPackage` claim (lock-free RCU `TryGetOwningClaim`), return the package
FormID that claim NAMES (`APMF_Param::form`); a FormID that does not resolve falls back
to `original(self)` — NEVER a fabricated null (§0.25 "claimed with nothing = rooted").
`EvaluatePackage(actor)` is the engine nudge, POSTED by `channels/OfferPackage.cpp`'s
Engage/OnOwnerChanged/Release through `apmf::mainthread::Post` so it runs one hop PAST
`ControlMap::Publish()` — calling it inline asks the engine the 0x49 question while the
claim is still only in the writer's private copy, which is exactly the 0-of-6 bug. A
`[ch.9-redirect]` log line per transition, gated by `[PackageGate] EnableRedirectLog`
(default 1), deduped per actor on the answer tuple; `ForgetRedirect` (release edge —
POSTED through `mainthread::Post`, queued ahead of the release nudge, because an inline
erase sits in the pre-`Publish()` window where a combat-thread 0x49 consult re-inserts
the identical tuple) and `ForgetAllRedirects` (revert/new game) drop that memory so a
re-dispatch still prints.
**RANKED 0x49 (2026-10-18, feat/apmf-queued-0x49, ClickUp 86e3t1gfh / 86e3t1gfp; marth: "name AND ENFORCE",
"theyll stop winning if Auri.esp is actively doing anything").** `RankAndDecide` (anon ns, before `PkgHook`) runs
for a claimed actor whose named package resolves. `orig` (the engine's own answer: slot 0x49 AE 37398 0x66CB60 /
SE 0x5DB180 / 1.7.104 0x67F620, instruction-identical: null when dead or life-state 0x800000, else the FIRST quest
alias package whose conditions + schedule pass, AE 12057 -> 12721 0x182390 -> 29619) null or == the claimed package
= IDLE: served, nothing counted against a source. Otherwise ACTIVE: owner = `orig->GetFile(0)` plugin (`Register`
kPlugin), no file = Engine, failed register = Unattributed (degrade rule: never displaced unless `[UnknownSources]
Package=override`); owner == the claim's client (offer client, or ch.19 travel claim's client: `RankClaimPrio`, same
rule as PackageSources/SpectatorGate) = served + `NoteOwn`; else `NoteHit`, then claim prio STRICTLY > owner prio =
served + `NoteOverruled`, else the original stands + `NoteStood` (tie keeps the follower mod's package).
**Round 2/3 (marth "Plain following isn't active"; review 34f2779 fixes):** before ranking, `ClassifyPackage(orig)`
(cached per plugin package pointer, leaf `g_kindMx`) reads what the package DOES: PKDT `packData.packType` (+0x24;
NOT the derived +0xD8, which 29582 sets to 0x2E for every tree package); types 18/19 -> `TESCustomPackageData`
(+0x30) tree (+0x20, else the `templateParent` (+0x30) chain, 4 hops); nodes and procedures named by their own RTTI
through `RttiName`, which VALIDATES each hop (vtable and locator in .rdata, locator signature 1 + self-RVA,
TypeDescriptor in .data, name ".?A" and NUL-terminated in bounds) because the DLL has no /EHa and catch(...) cannot
catch an AV. Procedure node `procedure` +0x10, Sequence/Stacked/Simultaneous/Random children BSTArray +0x10/size
+0x20 (verified AE/SE/1.7.104, addresses in the code comment). Roles (`kProcKinds`): STANDING follow, wait, sandbox,
sit, sleep, eat, idle marker, wander, keep an eye on, done, guard, patrol (marth: routine posture); AUXILIARY
travel, lock/unlock doors, find, acquire; everything else ACTIVE. Any active -> active; else any standing ->
`kStanding` (served, nothing counted, logged `owner=<plugin> kind=<label> -> idle`); else auxiliary-only (a pure
Travel) -> active. Unknown node/procedure/unreadable -> active. Source counters (Hit, Overruled, Stood, Own) move
ONCE PER TRANSITION per actor; Served stays per consult (keeps the client seen for `Winner()`). `SourceForFile`
caches plugin -> SourceId per `TESFile*` (leaf `g_fileSrcMx`). `RankedAtSeat(actor, pkg)` lets
`core/PackageSources.cpp`'s poll leave a 0x49-ranked capture (not a scene) to this seat (no Hit/Stood/Observed
there, an info line pointing at `[ch.9-rank]`). What breaks: classifying by +0xD8; making an auxiliary procedure
active again (every vanilla follower template has Travel: 107 of Skyrim.esm's templates); dereferencing an RTTI
hop without the bounds checks; treating an unknown node as standing; caching a runtime-created package (address
reuse); counting per consult again (the poll and the menu count per transition). Spot left: a vanilla package
reused in a follower mod's alias is still owned by Skyrim.esm (the owning alias is not visible after the
original returns; attributing it means a second ExtraAliasInstanceArray walk under its lock).
`[ch.9-rank]` is logged per (claimForm, orig, owner, decision, kind) transition per actor (leaf `g_rankMx`, cap
4000, always on), cleared by `ForgetRedirect` / `ForgetAllRedirects`; the heartbeat gains `rankOutranks` /
`rankYields` (per consult). A registry throw serves the claim unranked and logs an error. Also: ranking against
`GetCurrentPackage()` instead of `orig` is tenure (the incumbent would always win); never count Served on a yield;
never take `g_rankMx` / `g_kindMx` / `g_fileSrcMx` across `Register` or a lookup.
- **What breaks:** the redirect only takes effect **when the engine ASKS**, and the field
  evidence is that it does not ask on a useful cadence of its own — every win so far
  reconciles to an explicit `EvaluatePackage` nudge (MFO `DIAG-2026-09-06-loot-travel.md`;
  `Docs/SPEC-PACKAGE-HOLD.md` §2.2). So the nudge's ORDERING relative to the claim's
  `Publish()` is load-bearing, not incidental — inline it again and the channel silently
  goes back to answering with the pre-claim package. Never touch alias/run-once state
  (INVARIANTS #3a); never return null.

### `native/core/SpectatorGate.{h,cpp}` — the Package facet's SPECTATOR seat (2026-10-12, ClickUp 86e3m5feu)
`Install()` <- `plugin.cpp` kDataLoaded (after `packagesources::Install`): `write_vfunc` **0xDC**
`InitiateSpectator(Actor* target)` on `VTABLE_Character[0]` (AE 0x7270E0 / SE 0x6932D0 / 1.7.104 0x739C10;
1.7.104 instruction-identical to AE), VR-refused, exact-runtime gated, `SeatVerified` on the Character row,
census-registered on the Package facet. The engine's only live creator of a Spectator package (procedure 24):
detection reaction (AE 0x70B6F0) -> spectate predicate (AE 0x70AF90: self out of combat, the other in combat)
-> spectator dispatcher (AE 0x83D5F0 / SE 0x7A62E0 / 1.7.104 0x8524D0, one vcall to 0xDC) -> SpectatorPackage
built and PUT with 0xDF. 0x49 is never asked, which is why it beat MFO's retreat offer (field 1006d). Thunk: an
actor with a winning ch.9 claim whose package resolves and whose client (ch.19's internal offer: the travel
claim's client, as `PackageSources`) outranks `Priority(Engine, Package)` is NOT forwarded (enforce) or
forwarded with a "WOULD DENY" line (observe); Engine hit / overruled / stood counted on the Package facet.
`[PackageGate] iSpectatorSeat` 0 off / 1 observe / 2 enforce (default). Logs: `[spectator]` one line per
(actor, claimed package, decision) transition with the engine call-site RVA (expected AE 0x83D637), `[spectator] H`
totals every 30 s (zeros included), `ResetAll()` at revert and kPreLoadGame.
- **What breaks:** never move the deny to 0xDF (the package is allocated by then: leak / double free); never
  deny without the claim+priority test (a Spectator package is legitimate engine behaviour for every other
  actor); the thunk may run off the main thread, so it reads only the RCU snapshot, the lock-free registry and
  atomics (the transition map takes its own mutex). A Spectator package already running when the claim
  engages is not evicted (`Docs/DENY-COMPLETENESS-AUDIT.md` gap 15). NOT field-proven yet.

### `native/core/FacetAttribution.{h,cpp}` — HARBINGER 1b: attribution at the pre-registry seats (2026-10-12)
**CAST SLICE (2026-10-12):** `InsideSource(prevFn)` (the source a seat replaces = the function it displaced on THAT
vtable: engine / another APMF layer -> Engine; a foreign module -> that module as a hook (skse64 by name, never
DirectCalls); a module that is also a CLIENT -> Engine (its hook only wraps the engine's answer); no module ->
kNoSource, the degrade rule; cached per address), `CastClaimHandle(actor)` (highest-basis live kIntent_Cast claim via
`ControlMap::CastFacetOutranks(-inf)`; approximate with two different clients' cast claims on one actor),
`SelectClaimHandle(actor)` (ch.8), `Outranks(...)` (Decide's rule with no counter / alert / log, for the silent
follow-on seats). Users: `core/CastGate.cpp` (the final 0x0A refusal; both narrowings refusing -> the higher-priority
claim decides), `core/EquipGate.cpp` (`claimWins` lambda: Restore seat YES, N4, deny-complete, engine-first ch.8 and
ch.8b refusals; one counted decision per claim kind per call; NOT the completeness fix; the ch.15 refusal is ranked
on the EQUIP facet since D2, 2026-10-12, `Decide` with the ch.15 claim's handle), `core/HandBlock.cpp` (D2: the 0x0F
hand block, Equip facet), `core/EquipSink.cpp` (D2: `RankEquipDeny`, Decide's rule without the second hit),
`core/EquipPreference.cpp` (ch.26: `Outranks` for the score lift), `core/CastSeats.cpp`
(`ClaimNamesThisCast(..., prevFn, count)`: EVERY seat decides against the 0x06 slot's displaced function on that
vtable (`StartSlotPrev`, review SEV-3), 0x06 counts, 0x0A / 0x07 / 0x0D silent, so a cast is wholly claim-driven or
wholly the engine's), `core/CastClassify.cpp` (`ClaimOutranksClassify`: the force site counts, the two serves are silent).
Every one keeps the claim's answer on a throw: the handle reads, `InsideSource`, `ClaimPriority` and the registry all
run inside the try; a throw in the "STANDS" line itself is caught separately and keeps the stand. Every "STANDS" line
uses `WhyStands` (an unknown source with the override off says unknown sources are ALLOWED by `[UnknownSources]`). APMF-B71 folds: `Sources` `ModuleOf` negative cache (4 KiB page, 60 s,
256 cap) and `ActionGate` `ClaimOutranksTree` try/catch. ch.25 CastGuard untouched.
Shared by the Combat and CombatAction facets' existing seats (no new seat, no new address, no ABI change).
`Decide(facet, claimHandle, src, actor, unknownDetail)` = NoteHit + the priority test (`ClaimPriority(handle)` >
`Priority(src)`, STRICT: a tie stands; a source that IS the claim's client ranks at the claim's priority) +
NoteOverruled / NoteStood; `src == kNoSource` runs the degrade rule (`Sources::Unattributed`; allowed unless
`OverrideUnknown(facet)`, then ranked at the Unattributed row). `Observe(...)` = hit + stood (seats with no
enforcement). `CallerBelow(siteRet)` = STACK SCAN (`RtlCaptureStackBackTrace`, 16 frames): the frame after the one
equal to a known engine return site is that engine function's caller, resolved by `Sources::ForAddress(kPlugin)`
(exe -> Engine, skse64 -> DirectCalls, APMF -> `self`). `PapyrusOwnerOr(src, facet, addr)` (ClickUp 86e3q082a step 2)
turns a DirectCalls source into the plugin owning the calling Papyrus script (core/PapyrusCaller.h `ScriptSource`).
`LineDue(facet, actor, key)` = the 5 s per-key rate limit
for the attribution lines (bounded map). Users: `channels/CombatReentryDeny.cpp` (ch.22 decision + ch.21
`ObserveEntryClaim`), `channels/CombatEntry.cpp` (engine refusal), `core/ActionGate.cpp` (`ClaimOutranksTree`, ch.7 /
ch.23), `channels/CombatApproach.cpp` (S1 decision, `AttributeYield`, the drift detector).
- **What breaks:** any thread (combat jobs, BSJobs detection jobs, the game thread): never add an engine call or a
  form lookup here. `Decide` must be called only AFTER every mechanism check at the seat passed (so "overruled"
  counts a real enforcement). `CallerBelow` is only meaningful for a seat reached from ONE verified call site
  (`g_siteRet`); a seat reached through a foreign wrapper that CALLS (not tail-jumps) never sees that return
  address at all. Papyrus natives inside SkyrimSE.exe resolve to Engine, not DirectCalls (KNOWN LIMIT; needs
  per-runtime caller rows).
  Open review findings: Docs/REVIEW-BACKLOG.md APMF-B72 (cast slice: actor-wide CastClaimHandle; client hook ranked as
  Engine; hit-count noise) and APMF-B71 (no negative ModuleOf cache under the loader lock; `found=false`
  counted as unattributed; Papyrus/console StartCombat named Engine; ActionGate ClaimOutranksTree lacks try/catch).

### `native/core/MoveOrder.{h,cpp}`, `core/MoveOrderLogic.h` — the STRICT MOVEMENT ORDER (ch.24 `kApproach_Strict`, ABI v48, H-M1 P-A, 2026-11-24)
Spec MFO `Docs/research/2026-11/hm1-seat-brief.md`. Six `write_vfunc` seats, all or nothing: B1 / B2 on the selector vtable (0x02 / 0x04,
`SelActThunk` / `SelUpdateThunk`: the thread-local pick bracket) and V0 / V2 / V3 / V4 on the Essential Down / Flee / Hide / Return links (0x0A,
`ValueThunk<I>`). `IsMovementSelector` = structure, never vtable or name alone. `DecideNow` (actor's combat thread): slot -> Flight and
Exit Water asked -> `combatapproach::CarryOf` -> `movelogic::Step` (pure, `tools/move_order`). Slot table: 64 seqlock slots written on the game
thread by ch.24 (`Publish` from Poll, `Clear` from Apply / End / Release / Poll, `ResetAll`), runtime block written by the actor's combat thread.
`Uncarried(outranked, rank)` (`fix/free-flee-hole`, 2026-12-08; was `feat/hm1-pa2`'s isFleeing latch, `FleeLatched` / `kFleeLatchMs`, removed):
EVERY uncarried pick of an order in force answers `kDenyOnly` (the engine's Flee / Hide refused, every mode, Free included, a passed Flight /
Exit Water included since Exit Water is child 5, after Flee and Hide); `kOrig` only under a higher-priority area (`movelogic::PickCarry` keeps
`kOutranked` on a passed pick too, F2) or `Snapshot::rank` = `Rank::kStood` (Harbinger 1b stood the claim down). `Rank` = `RankOf(kSeatRanked,
kSeatStood)` published by ch.24 Poll under the UNIQUE `g_entryMx` (S1 rebuilds the flags under the shared lock, so Poll never sees a half
verdict); Apply (Engage / OnOwnerChanged) zeroes both = `kUnjudged`, which REFUSES (marth 2026-12-08: a NEW order refuses from its first pick
until the claim actually loses); SetMoveOrder never touches them. **What breaks:** treating `kUnjudged` as "not in force" again (the ~1 s
window (a) reopens); making `kSeatStood` sticky across S1 updates or clearing it anywhere but S1 / Apply (a stale verdict); computing carry
only on unpassed picks (F2's passed + outranked case refuses again), `Step`'s short stop (`a_returnEnded` = asked from the selector's ACT with a travel answer behind it), `PhaseNow` (a
phase is not reported 1 s after the last pick). Line throttles: `kChangeLineMs` per order, `kRepointLineMs` per actor (`g_gate`).
`fix/strict-1125` (2026-11-25): `core/MoveSuppress.{h,cpp}` + `MoveSuppressLogic.h` = no new melee attack while travelling / returning. `DecideNow`
and the Essential Down value call `NotePick`; `ActionGate.cpp` ActThunkBody asks `SuppressAttack` after ch.25's hold, `CombatMove.cpp` Run
asks `SuppressCombatMove` (answer OffenseDenied, blocker = the strict claim).
**THE CHAIN SEAT (`feat/chain-sneak`, 2026-12-22):** `ProcessThunk` on `TESActionData::Process` (`VTABLE_TESActionData[0]` slot 5, row
`CombatMove.TESActionData`, head `48 8B D1 48 8B 0D` on all four builds or another module's hook, chained). Combo frameworks (SCAR) start the
next swing from a clip event through `AIProcess::PlayIdle`, never through a tree leaf; that road and StartAttack both call Process virtually.
While the order travels a melee start (`movelogic::MeleeStart`: the event is a key of his own attack data, or an attack default object with a
melee weapon / fists) is answered false WITHOUT chaining, before the dry run: nothing plays, the swing he is in ends by itself.
To add an attack action: `kActions` in `SuppressInstall`. `NotePick` keeps his hands for it. Refused seat = strict orders still served, one
ERROR. **The back-off of a failed path** (`HoldsBlocked`): outside the leash the refusals stand; `a_busy` = a swing or stagger is no stall.
**Failed path back:** M3 -> `NoteFailedPath` (`moveprobe::events::ReadFailed`, always on: the controller's answer, the request's start +0x10 and
goal +0x58) and `PollLines` (`travel::NavmeshText` at both ends, game thread, once per 10 s). **What breaks:** asking the engine first at the
chain seat (asking IS the swing); refusing by the graph (`NotifyAnimationGraph` is output side); reading `clock` from the seat's thread. `WalkBack` = the SUMMARY's mean. `combatapproach::HurryArea` =
the standard area's period once per order (the engine's own Update rewrites it). To add a leaf: `g_weaponLeaf` (ActionGate Install). Bounds:
`SuppressTuning`. **What breaks:** a clock per ORDER (a re-point would restart the stall and leg bounds and strand him); cutting a running swing;
handing a `MoveSuppress` entry to another actor (its clock is plain data of one combat thread); writing the period on a non-standard area.
`feat/hm1-pb` (H-M1 P-B, 2026-12-08): the SEVENTH seat **M3** = `ReturnUpdateThunk` on the Return To Combat Area leaf's update (0x04),
installed in the same all-or-nothing `Install` (row = the leaf vtable P2 already verifies, no byte guard: it chains over whatever holds
the slot; `moveprobe::Install` runs later and chains over M3, so P2's `RETURN PATH STATUS 5` line then reads `area still active`).
After the leaf's own update: status 0 / 4 -> `Run::returnDone` (the short stop's `a_returnEnded`, replacing P-A's "selector act after a
travel pick", which a failure re-entered too; read through `movelogic::ReturnEnded`, so only after our Travel pick, with `returnSeen`
caught up on every carried pick); status 5 on a strict actor whose area ch.24 carries (`combatapproach::ActiveByte` /
`RepairActive`: S1's record, bit-equal, shared `g_areaMx`) -> the active byte back to 1 and, only when the last pick was our Travel (`movelogic::TravelOwned`, else `heartbeat M3` "no block"),
`movelogic::Block`. `Block` (pure, host
tested): counted -> `retryAtMs` (Step answers Stand, phase Blocked, for `kBlockBackoffMs`), a ring of the last `kBlocksToUnreachable`
(time, dist); three inside `kBlockWindowMs` with under `kBlockProgress` of progress -> phase Unreachable (sticky in `PhaseNow`), ch.24
Poll ends the claim `kApproachState_Unreachable` (warn). Excused (`BodyBits`: MELEE attack states 1-6, knock, stagger, scripted move
mirrored by Poll through `NoteAnimDriven`; a drawn bow or a spell is NOT busy) -> `excusedBlocks`, no back-off, never counted. Step's
short stop OUTSIDE the leash is now a ShortPath block (P-A's 1 s wait is the back-off). Lines: `[move] ... BLOCKED (#n counted ...)`,
`EXCUSED block`, `seat OBSERVED: M3 ...` (two), `heartbeat M3`. **What breaks (P-B):** repairing an area that is not S1's record for
THIS actor (another claim's, a finished claim's = F3's job); writing it off the actor's own thread; reading the frame after the offset
moved; counting a failed path as an ended one (a false short stop) or an excused one toward Unreachable; dropping the `lastPick ==
kTravel` guard (an engine-picked return path that ended or failed during an uncarried stretch then short-stops or blocks the order); a lock other than the shared
`g_areaMx` in M3, or taking it on any status but 5. Open review findings (P-B, Docs/REVIEW-BACKLOG.md): APMF-B311 (block window vs
the unread path timeout), B312 (spec.json traceability), B313 (shared t_foreign), B314 (CombatApproach.cpp size), B315 (strict.blocked roads).
`feat/hm1-pc` (H-M1 P-C, 2026-12-08): **`SetMoveOrder` serves Free, Stand, GoTo, Kite** (`SetOrder`; Disengage, Path answer
`ModeNotServed`; every refusal is a `[move] SetMoveOrder REFUSED` warn, one per result per 2 s). Game thread: `Validate` -> `combatapproach::StoreOrder`
(the order on the ch.24 `Entry`: `orderSet` / `orderMode` / `orderFlags` / `orderLeashR` / `orderArriveR` / `orderPoint`, a new `moveGen`; `Apply`
clears it = the implicit Stand again) -> Poll publishes it (goal = the order's point through the ch.23 clamp, `want.radius` = leashR, R stays the
ch.23 test's radius). `Publish` keeps the slot's `Snapshot::chain` across in-place replacements (a fresh publication starts one) and logs the
replaced order's SUMMARY ("replaced by SetMoveOrder", gated like a re-point). Combat thread: `Begin` (every reader that used to `Reset`) runs
`movelogic::Renew` before the reset: same chain + same point + was Standing -> `kRenewKeepStanding` (first carried pick stands inside the new
leash, the wait leaf is never interrupted; GoTo / Kite keep standing ONLY inside arriveR, where they count the arrival, and travel in from
anywhere farther: review F1 of 214285c); same chain + point moved + our Travel ran -> `kRenewInterrupt` (ONE
Stand pick interrupts the return leaf, which read the OLD centre at enter, then Travel; `Runtime::interrupts`).
**kMove_Free** (marth 2026-12-08: "Free at the new spot"): he fights free but stays leashed around the LAST order's point with the CLAIM'S R.
`Validate` fills leashR = the claim's R and refuses any radius on Free (BadRadii; pos is not read). `StoreOrder` keeps the centre through
`movelogic::NextOrderAt` (a point mode names its own; Free keeps the last order's; Free with no earlier order = the claim's own point:
`Entry::orderOwnPoint` false, Poll then uses `point` / the target's position). The slot carries mode Free; `DecideNow` runs `Begin` and answers
the engine's own value at every seat BUT Flee and Hide, which it refuses as a strict order does (marth 2026-12-08: "Not the engines, yes to
sentient AI or Gambits"; review F3 of 69e5e6d): a carried pick returns `movelogic::FreeStep`'s `Pick::kDenyOnly` (V0 / V4 the engine's own),
an uncarried one answers `Uncarried` exactly as the strict modes (Flee / Hide refused on every uncarried pick in force: review-hm1-pc-3 F1); the
seat mapping is `movelogic::FleeHideAnswer` (no CarryNow, an uncarried pick only hurries S1: the deny does not depend on carrying). `FreeStep` keeps the phase. **GetMoveOrderState under Free:** Pending (no pick yet); Yielded / NotCarried as under the strict modes; carried:
Standing = inside the claim's R (fighting free there, not a stand-still), Returning = outside it (the engine's own Return To Combat Area walks
him back; `displacedCount` counts Standing -> Returning); never Travelling / Blocked / Unreachable; `arrivedCount` stays 0. MoveSuppress and M3
see no strict order under Free (`Strict(mode)` false: attacks are never refused, an engine return path is no block). A later order after Free:
`Run::seenMode` -> `Renew(..., a_prevFree)`: moved point -> `kRenewInterrupt` (the engine's own return may be running to the old centre), same
point -> by distance, never KeepStanding. `DecideNow` step 4: `CarryOf`
kNot -> `combatapproach::CarryNow` (S1's steps without the engine update: live strict entry under shared `g_entryMx`, S1's last 1b verdict
`kSeatRanked` then a fresh `facetattr::Decide`, `CarryLocked` under unique `g_areaMx`, an existing record's vanilla kept) -> `CarryOf` again.
`CarryLocked` is S1's write block, factored (S1 calls it). `IsCarriedArea` of the brief = P-B's `RepairActive` test (no second reader). Kite is
GoTo with the engine's own aim kept (nothing extra; MoveSuppress refuses only MELEE entries, a bow shoots). Lines: `PUBLISHED ... replacing order
#N in place`, `took over from order #N in place: ...`, `RE-POINT IN FLIGHT`, `seat OBSERVED: CarryNow ...`, `heartbeat P-C`; SUMMARY gains
`re-point interrupts`. **What breaks (P-C):** a second writer of the slot (SetOrder must only store; Poll's `Publish` writes); resetting the runtime
anywhere but `Begin` (the renewal is read before the reset); comparing the chain by serial (`prevSerial`: two SetMoveOrder calls between two picks
would lose the interrupt); answering the interrupt Stand more than once per order; reporting a GoTo / Kite arrival outside arriveR (F1);
under Free, answering anything but the engine's own value at V0 / V4 or letting the engine's Flee / Hide through on ANY pick (carried or not) of an
order in force (any mode: gating `Uncarried` on isFleeing again re-opens the Hide hole, Hide never latches it), reading the Free order's `pos`, or a Free re-centring on the claim's point while an
earlier order's point exists; CarryNow writing an area whose record is not ours as written
(drift is S1's to name) or without the 1b verdict; dropping the record's vanilla (S1's put-back would restore our old bound).
  **Internal readers of the phase (they must read the MODE too, because Free reuses Standing / Returning as LEASH states):**
  `channels/CombatEntry.cpp` ch.21 hold watchdog (`strict = moveInfo.mode != kMove_Free && phase in {Travelling, Standing,
  Returning}` suspends the no-progress and arrived-idle ends; Free behaves as a plain ch.24 area there: review F1 of 69e5e6d) and
  `channels/CombatApproach.cpp` Poll's approach state (`movePhase` Standing -> Holding, Travelling / Returning / Blocked -> Approaching; right
  under Free too, no mode test needed). A new reader of `PhaseOf` / `GetState` decides the same question. **TRAP: `kMove_Free` == 0 == zero-init:**
  `GetState` fills the block only when `size >= kMoveOrderInfoV48Size` (the v51 field from `kMoveOrderInfoV51Size`), and an actor with NO order also leaves `mode` 0, so set `size` and test
  the phase before reading mode 0 as Free (a missing `size` reads every order as Free and silently kills the ch.21 strict suspension; comments at
  `MoveOrder.h` GetState and the CombatEntry.cpp watchdog). Client side: MFO's `StrictOrderMoving`
  must read the mode (STATUS M-1 to-build).
  Open review findings (P-C, Docs/REVIEW-BACKLOG.md): APMF-B320 (ch.23 clamp drift: no interrupt, CarryNow per pick), B321 (CarryNow Decide
  per pick while stood), B322 (refusal lines: no suppressed count), B323 (Free with a moving centre: NotCarried most picks; a reporting issue only
  since fix/free-flee-hole), B324 (carried Free picks book to `engine`, not deny-only).
- **To add:** a mode = `Strict` / `Counts` in `MoveOrderLogic.h` (served through SetMoveOrder = the list in `SetOrder`). How an in-place order
  starts = `Renew`. Where an order's centre comes from = `NextOrderAt`; Free's phase = `FreeStep`. A child that passes = `kAskChildren`. A denied child = one `ValueThunk`
  row (`kValueSeats` + `InstallValue`). A tunable = `MoveTuning` (P-B: `kBlockBackoffMs`, `kBlockWindowMs`, `kBlocksToUnreachable`,
  `kBlockProgress`). A block cause = a `MoveBlockWhy` (append-only) + `FailWhy` / a `Block` call; an excuse = a `BodyBits` bit. Lifecycle = `Publish` / `Clear` callers in `channels/CombatApproach.cpp`.
- **Depended on by:** `channels/CombatApproach.cpp` (Poll, Apply, End, Release, ResetAll, `StrictRefusal`; P-C: `StoreOrder`, `CarryNow`), `core/ControlMap.cpp` (the sync refusal),
  `core/ClientAPI.cpp` (two slots, `moveCaps`).
- **What breaks:** installing AFTER `actiongate::Install` (its substrate list hooks the selector's 0x02, the byte guard then refuses);
  answering travel on an area that does not carry the target (he paths to another centre); answering outside the bracket or for another
  node (the Hide link vtable is shared with LowCombat); failing a movement child instead of answering its value (act / pop imbalance); writing
  the slot table off the game thread; a lock in a seat. `cbt::ResolveController` (moved from ActionGate to `BehaviorTreeCatalog.h`, the one
  reader for ActionGate, MoveProbe and this) may return its hypothesis A, which is not a CombatController: `WhoIs` rejects that. Writing
  `isFleeing` (the engine's context pop owns it; since fix/free-flee-hole it is not even read); denying on `kSeatStood` alone (a fleeing actor's area is disabled, S1 returns before that bit).

- **THE OLD WALK'S TAIL, THE AREA FOUND OFF, THE ORDER THAT CANNOT START (`fix/orders-never-start`, 2026-12-23, NOT field run).** An area whose
  active byte (+0x2C) is 0 is never updated and never picked again (UpdateAreas AE `0x55BF50` / SE `0x5004E0` / 1.7.104 `0x563DC0`), and the
  one writer of that 0 is the return leaf when its path fails (AE `0x8AD2F2` / SE `0x81040A` / 1.7.104 `0x8C2862`). All state in
  `channels/CombatApproach.cpp`, all rules in `core/MoveOrderLogic.h`. `g_foundOff` is under `g_areaMx`; `g_tails` is lock-free (atomic
  slots), opened under unique `g_entryMx`. **Lock order: `g_entryMx` -> `g_areaMx`, `g_intMx` -> `g_areaMx`, `g_entryMx` and `g_intMx` never
  together, neither taken under `g_areaMx`.**
  - `TailTable`: the end of a carried claim, strict or plain (`OpenTail` in Release / Apply / End / the leash, in the SAME `g_entryMx` section as `SetLive(false)`) leaves the
    walk it started watched until he arrives, starts a new one (`NoteReturnAct`, from the act seat) or stops fighting. A failure inside it is
    M3's repair. `FinishedBound` says when an area still carries the finished bound, `LiveClaimsOwn` when it is the live claim's (carried
    once since it was declared, or the same geometry: a plain claim's `want` moves between two S1 writes). No tail without the act seat
    (one warning at start-up).
  - `FoundOffTable`: S3 finds the area off at a claim's start: switched on ONCE per claim (`MendOff`), saved, switched off again at the end
    (`kMend`; a new claim that goes live before S3 ran `Inherit`s it, so it goes off at THAT one's end), or kept on when the actor's own previous bound broke it (`kMendOwn`). `RestoreBeforeSave` puts the engine's 0 in the save.
  - Poll: `CannotStart` (`kDeadAreaMs` and `kDeadAreaPicks` of NoArea / Off that nothing mended) ends the claim EngineDropped; `ExcuseHolds`
    takes the scripted-move excuse away once his movement is picked while S1 stays silent. Strict orders only.
  - `ReportedWhy` / `InfoBytes`: `APMF_MoveOrderInfo::notCarriedWhy` (ABI v51). A caller's 64 bytes are never overrun. NoArea / Off read
    Waiting until S3 has looked in this run of dead picks and refused (`RepairRefused`, `NoteRepairRefused`): a client gives up on them.
  - **What breaks:** opening the tail in a second lock section (a failure in between is nobody's); closing it outside the shared
    `g_entryMx` section `CarriesFinishedBound` was asked in (a claim that ends in between loses its watch); repairing on every pick (a watchdog: an area that
    goes off again under a live claim is M3's to name); ending a claim on `kWaiting` (every healthy order waits for one update).
  - **To add** a reason: `NotWhy` + `MoveNotCarriedWhy` (static_asserts tie them) + `NotCarriedText`. A threshold: `MoveTuning`.
### `native/core/MoveProbe.{h,cpp}` — `[Probe] bMoveProbe`: movement probes P1 / P2 / P3 (PASSIVE, 2026-11-24)
MFO `Docs/research/2026-11/tight-movement-plan.md` section 9. Default OFF (installs nothing, `On()` / `Watching()` false). A
record per live ch.24 claim, made by `Sample` (ch.24 `Poll`, game thread, live + in combat), closed by `Finish` (ch.24 `End`
and channel `Release`), dropped by `Reset` (ch.24 `ResetAll`). `g_mx` is a leaf lock; combat threads take it shared.
- **P1:** `actiongate::ActThunk` -> `NoteAct` after the act (a force-failed act counts as entered and sets no state) plus displacement per Poll sample,
  split by body state and by the running movement leaf (cleared at its pop). One `[moveprobe P1] ... SUMMARY` per claim.
- **P2:** the ONE new seat: Return To Combat Area leaf `update()` 0x04, chaining, observe-only (`ReturnUpdateThunk`). After the
  original, on status 5, it reads the leaf frame (`[thread+0]+[thread+0x120]`), the `CombatPath` and its request. Offsets are in
  the file header and `VERIFIED-ADDRESSES.md`; frame offset must be unchanged across the call or nothing is read.
- **P3:** S1 -> `NoteAim` (the controller's current aim controller, its vtable class), `PopThunk` -> `NotePop` (the attack or
  movement leaf ended); the text goes on the ch.24 gait line.
- **What breaks:** NoteAim is only safe inside the controller's own update (S1). P2 chained under any later 0x04 hook (the
  strict order's M3 seat takes this slot first, `moveorder::Install` runs before this one: P2 chains over M3, never instead of it).

### `native/core/RangedProbe.{h,cpp}` + `RangedProbeLogic.h` — `[Probe] bRangedShot`: why an archer in range does not shoot (PASSIVE, 2026-12-23, `feat/outfit-hold`)
**What it does (default 0):** (1) `[ranged-probe] .. NO SHOT` when a run of the engine's `RangedAttack` leaf ends without a released arrow, at most one
a second per actor, the ends in between counted on it: distance, the ranged item's min / max / optimal, the ranges the combat inventory settled
on, the style's cap, whether the aim's computed impact lies on the foe, arrow and weapon speed, the eleven settings. (2) On each `[hold]` window line
of a follower with a bow or crossbow in hand (conjured or not, claimed or not): units closer / farther by the movement leaf running and by the foe.
**The leaf, read on three builds:** its enter (AE 0x556130) asks four things: may he attack now, is the fight in the right state, is the aim ON TARGET (the
computed impact within the actor's extent plus a tolerance of the point aimed at, AE 0x7F6D40), does the draw start. A NO fails it at once. Its
update (AE 0x556390), once the bow is drawn, asks four things every 0.25 s and releases when all say YES: the combat state's byte +0x07 (0 = no),
the aim on target, the yaw within 15 degrees of the foe, and the projectile's PATH clear (the last two in the aim's slot 0x07, AE 0x7F6DA0). The line
prints all four. A fifth can still say no: the release action itself (6, AE 0x5565F5), which other DLLs and ch.7's swing-chain seat may refuse; the line
then reads `ALL FOUR SAY YES`. The path test writes, so the probe never calls it: it reads the answer the aim keeps (clear, or blocked for how long). After 10 s with
a drawn bow the leaf cancels, which also clears the mark of an arrow released earlier: that end is its own word (RAN OUT OF TIME), read from the leaf's
frame; a bow armed again after it shows as a run `OVER 10 s`. No distance test is in the leaf: the ranges of (1) act where the leaf is CHOSEN, and the path test grows harder with the distance.
**Seats:** none of its own. `NoteAct` / `NotePop` from ch.7's `ActThunk` / `PopThunk` (after the act, before the pop), `Sample` / `WindowText` from the
`[hold]` poll. Rows `RangedProbe.*` prove the offsets; a failed one gives `not verified on this build`, never a read.
**To add a value:** one read in `NoShotLine`, its offset in the file's head comment and the layout fact in `spec.json`. **To add a mover or an attack
leaf:** `moveprobelogic::LeafKindOf`, the one list, also bMoveProbe's. Host test `tools/ranged_probe`.
**What breaks:** calling `NotePop` after the pop (the leaf's exit clears the released bit); reading the context outside act / pop (it is the
running leaf's); any engine call or log under `g_mx`.

### `native/core/MoveProbeEvents.{h,cpp}` + `MoveProbeLogic.h` — the same switch: P4 / P5 / P6, one line per event of a STRICT order (PASSIVE, 2026-12-21)
Answers why a path back to the spot is refused (P5) and how long an accepted order takes to move him (P6). P4 is the displacement of
each attack. NO SEAT. A record per actor with a strict order, made by `NoteOrder` (ch.24 `Apply`, `StoreOrder`), closed by `Finish`
(lines for the events still open, a travel included, then the SUMMARY), by `Reset` on load and revert (the same lines, own memory only) or by an
owner change without a Release (`TakeOver`), all through `core/MoveProbe.cpp`. `g_mx` is a leaf mutex: no engine call and no log under it. Time = the ch.24 world clock.
- **P5** rides the P2 thunk: `TravelBefore` asks the actor's movement controller for the state of the path's request just before the leaf's
  update asks the same, `TravelAfter` reads the status it left and, while the path is followed, reads the path again about once a second (printed
  only in the TRAVEL STILL OPEN line). `NoteAct` / `NotePop` open and close a travel. Short path blocks come from `Tick`.
- **P4 / P6** ride `Tick`: ch.24 `Poll`, every frame, BEFORE its 100 ms throttle. P6 counts a step only after the engine was sent (phase
  TRAVELLING or RETURNING; a Free order apart); an earlier one is counted apart.
- **P7** (2026-12-23, in `MoveProbe.cpp`, `StandProbe` from `Sample`): one line every 5 s of an unbroken Stand: the action leaf, ms since an
  attack leaf, the foe's distance and his reach, allies on the same foe, the style's offensive values. The engine reads the GROUP offensive
  value only when the foe is the player (AE `0x8DBFD0` / SE `0x844C70` / 1.7.104 `0x8F1AD0`).
- **To add or change** a cap or threshold: `ProbeTuning` in `MoveProbeLogic.h`. Host test `tools/move_probe`.
- **What breaks:** reading an interface without `IsClass` (the flight follower has another layout); reading the path nodes outside the
  follower's own reader lock (+0xE8), or calling anything while it is held; calling the interfaces' `VisitNodes` (takes no lock); moving
  `Tick` below the throttle (an attack starts and ends inside 100 ms steps); `NoteOrder` before `g_entryMx` is released in `StoreOrder`; putting P5 on another leaf without unwrapping the request: the engine
  asks with a `CombatPathingRequestAdapter`'s inner request ([+0x118]), the probe with the path's own, which is the same only because the return
  leaf's path holds no adapter; an engine read in `Close` (it runs at a load). Open findings: REVIEW-BACKLOG APMF-B338 to APMF-B343.
- **`[Probe] bRowVerdict`** lives in `core/EquipGate.cpp` (the engine's 0x0F for a claim's driven form, no-admission rows).

### `native/core/CarrierProbe.{h,cpp}` + `CarrierProbeLogic.h` — `[Probe] bCarrierProbe`: the double proxy plan's probes P1 / P2 / P3 (PASSIVE, 2026-11-29)
MFO `Docs/research/2026-11/double-proxy-plan.md` section 8, research in `Docs/research/carrier-probes-re.md`. Default OFF
(`Install` reads the key, installs nothing, every feed returns on one relaxed load). Pure half `CarrierProbeLogic.h`, host
test `tools/carrier_probe`. `g_mx` is a leaf lock. Line budgets are per probe (the one table `kLinesPerSecond`: P1 item 8, P1
Script 0x0F 8, P2 10, P3 6 lines/s), each with its own dropped count (fix round F5).
- **P1 item / Script 0x0F:** `equipgate::EquipGateThunk` calls `NoteShouldEquip` after the `bRowVerdict` block and BEFORE the
  row admission (the ENGINE's answer), only for a live claim's driven form on its hand (`hasHandSeat`). It calls the item's
  slot 0x0B `GetCategory` (a leaf read on all 30 spell / staff item classes, three runtimes). On the two Script item vtables
  it replicates the engine's own order (fleeing, timer, afford, already applied) and puts an unexplained NO on the applies
  test BY ELIMINATION, only when every replicated test was readable (else "NOT EXPLAINED"). Afford (F2) is the engine's:
  cost = item `+0x40`, resource = `ResourceFor` (the 0x5C6670 body: Magicka, or a staff's Left / RightItemCharge by the item's
  casting source). `EngineCastingSource` (the 0x14E150 body over the LeftHand / RightHand / Voice default objects) is the ONE
  reader of an item's casting source: the afford and the P3 / P2 dual-chance text (F3) both call it.
- **P1 timer seat (the ONE seat):** `CombatMagicCasterScript` slot 0x0C `NotifyStopCast`, chained FIRST, records
  `{AI clock now, inventoryItem->effect->baseEffect->data.aiDelayTimer}` per CombatController (the engine's timer lives on
  the controller's blackboard). The clock is the engine's AI clock, its address read from the 0x0C body itself (`movss
  xmm0, [rip+disp]` at fn+0x0D, `DecodeRipMovssLoad`) and cross-checked per runtime (AE `0x319B05C` / SE `0x2F3A644` /
  1.7.104 `0x324430C`); the replica compares in AI-clock seconds (`TimerRuns`, the engine's strict float test). Installed
  only when the slot still holds the engine's own function (AE `0x823080` / SE `0x786C30` / 1.7.104 `0x838570`) AND the
  clock decodes, else refused by name and the timer reads "not observed".
- **P2 / P3 feeds:** `castobserve` calls `NoteAnimTag` (anim sink, watched actors only), `NoteCaster` (the census's
  CheckStartCast / NotifyStartCast record), `NoteLeaf` (ch.7's leaf act, watched actors) and `Poll` (game thread, every
  frame, top of `castobserve::Poll`). Windows open on `BeginCastLeft` / `BeginCastRight` (one hand) and on the both-hands
  starts `DualMagic_*Start`, `RitualSpell*Start`, `IdleRitualSpellStart` (F4, `StartHand`), and close on that hand's (either
  hand's) `SpellFire_Event`, `CastStop`, `InterruptCast`, 10 tags or 4 s. A Dual / Ritual-named tag that opens no window
  prints one `[carrier P2] unseen tag` line per name (16 a session). To add a start tag: `BothStart` in CarrierProbeLogic.h.
- **What breaks:** the 0x0F call must stay before the admission (it reports the engine's answer). The Script 0x0C seat must
  keep chaining first (the engine's timer write is the thing observed). P2 / P3 read only on the game thread
  (`magicCasters[]` slot read, never `GetMagicCaster`). Caster types come from the census: `bCasterTypeCensus=0` leaves
  P2's caster column "none".

**H-C1 (2026-11-30):** the P1 capacity line at census OPEN now prints the REAL cost and the verdict through
`castclassify::CapacityRefuses` (the one reader, the carrier copy's factor is the Script row's), so "item expected:
yes / NO / not judged". The P1 Script timer line is a WARN starting `[carrier P1] Script timer NONZERO (hole H1)` when the
written delay is above 0 (amendment 3). `NotifyStopCastThunk` and its install are untouched.

### `native/core/AttackSelectProbe.{h,cpp}` — `[Probe] bAttackSelect`: the attack-selection probe (PASSIVE, 2026-10-27)
ClickUp 86e3bw775, the combat-behaviour facet's design pass (principle 5: watch the engine's attack-selection points run
before any seat is built on them). Default OFF (`bAttackSelect=0` installs nothing); `iAttackSelectScope` 0 = player
teammates, 1 = every combatant. Three feeds, all read-only:
- **Leaves (no seat of its own):** `actiongate::ActThunk` is now a wrapper around `ActThunkBody` (ch.7's old body,
  unchanged) that, while `atkprobe::Armed()`, calls `BeforeAct` / `AfterAct` around it for the 15 `kWatched` leaves
  (Attack, AttackLow, AttackFromCover, SpecialAttack, Bash, BlockAttack, Block, RangedAttack, Ground/Flying/PerchAttack,
  FallbackToRanged, the three cast leaves). Outcome per act(): running (`curNode` still the leaf),
  done / failed / aborted (result word +0x148 = 0 / 1 / 2+), or denied (Harbinger's ForceFail ran: the wrapper passes
  `t_pending` == {node, control} as `a_denied`). Every pick from a running / done leaf is counted (repeats too);
  new / unchanged is a separate tally. `ResetForLoad` (kPreLoadGame) clears the per-actor stats. Backlog APMF-B220..B224.
- **The pick:** after a started attack-type leaf, the actor's `currentProcess->high->attackData` (the read the engine's
  own attempt makes right after StartAttack: AE 0x6B77F0 / SE 0x625FE0 / 1.7.104 0x6CA270), its ATKE event and flags,
  and whether the pointer changed across the act(). For a started Attack, the current context through the window
  (`thread+0x128/+0x130`, bounded by the header top `+0x0C`): `ctx+0x04` ATTACK_TYPE, `ctx+0x28` pool.
- **Context seats (new, rows CtxNode.Melee / CtxNode.Block):** pass-through `CtxActThunk` at slot 0x02 of the two
  `CombatBehaviorTreeCreateContextNode2<ContextMelee|ContextBlock, EquipContext::GetItem, ATTACK_TYPE>` vtables:
  node+0x30 ATTACK_TYPE (0 Right, 1 Bash, 2 Left: the gather keeps bash-flag entries for 1 and left-flag entries for 2),
  and for the melee node the pool it gathered (ctx+0x28, only when ctx+0x04 equals the node's type).
Records go to a bounded queue under a leaf lock (no engine call, no log, no form lookup under it); `Heartbeat`
(Arbiter, game thread) prints `[atk-sel]` detail lines (24 per actor per fight, 4000 per session), per-actor `SUMMARY`
~20 s, and an `H` totals line ~30 s (zeros included). Install also prints a `frameworks` line (SCAR / BFCO / Valhalla /
Precision / OAR / DAR / PayloadInterpreter loaded or not).
- **What breaks:** the observer must never change ch.7's call: `ActThunkBody` runs exactly as before, and nothing runs
  between it and the runner's pop() except reads (the ForceFail pending-pop stays intact). The context thunk must
  ALWAYS call the original act() (a skipped act() unbalances the data stack, INVARIANTS #18): the originals are read
  BEFORE the slot is written. The context offsets are measured on all three runtimes (spec.json layout_facts), not
  CommonLib's; re-measure before reusing them. Set `bAttackSelect=0` before a release cut.

### `native/core/ActorValueObserve.{h,cpp}` — HARBINGER 1b: the OBSERVE-ONLY actor-value seat (2026-10-12)
`Install()` <- `plugin.cpp` kDataLoaded: `write_vfunc` 0x04 SetBaseActorValue / 0x05 ModActorValue / 0x06
RestoreActorValue on Character's ActorValueOwner sub-object vtable `VTABLE_Character[5]` (1.6.1170 id 207896
0x18A5FE8, COL 0xB8; 1.5.97 id 261402 0x165E4D0, COL 0xB0; 1.7.104 0x1923CE8, COL 0xB8), spec rows
`Character.ActorValueOwner` (AE, carries 1.7.104) / `Character.ActorValueOwner.SE`, `SeatVerified` on the running
build's row, exact-runtime gated, VR-refused, `[ActorValueObserve] iActorValueSeat` (1 observe default / 0 off).
Slot shapes read off all three images (this = the sub-object; edx av + xmm2 value for 0x04 / 0x05; edx modifier,
r8d av, xmm3 value for 0x06); 0x07 SetActorValue is the base `jmp [rax+0x20]` tail jump into 0x04, so it is seen there.
Each thunk runs the ORIGINAL FIRST and always, then `Note`: for an AV a claim channel holds (ch.16
MovementNoiseMult / DetectLifeRange -> facet Detection; ch.1a SpeedMult, ch.11 Aggression / Confidence / Assistance /
Morality -> facet ActorValue) on an actor holding that intent's WINNING claim, the caller (`_ReturnAddress()`) goes
through `Sources::ForAddress` (exe -> Engine, skse64 -> DirectCalls, since ClickUp 86e3q082a step 2 the plugin
owning the calling script via `facetattr::PapyrusOwnerOr`, a DLL -> that DLL, APMF's own AvLedger writes skipped) and `FacetAttribution::Observe` (hit + stood). `[avobs]` first-call OBSERVED line, 5 s per (actor, av) line,
30 s heartbeat (`Arbiter::OncePerFrame`).
- **What breaks:** OBSERVE ONLY at any priority: never return early before the original, never change an argument.
  The thunk runs on any thread for EVERY Character AV write (health regen included): keep the AV switch first and
  read nothing but the ControlMap snapshot, the registry and the FormID. The `this` rebase (0xB8 AE / 1.7.104, 0xB0 SE)
  is the COL offset of the row, not a guess. A Papyrus SetAV / ModAV resolves to Engine (APMF-B71 limit).
  COVERAGE LIMIT: engine-internal actor-value paths that do not go through these virtual slots (non-virtual helpers
  called directly inside the exe) bypass the seat and are not seen. A hook layered over the seat is handled by
  `LayerOver` + `CallerBelow` (unrecoverable -> "through hook X", not attributed); the 0x04-0x06 originals are read
  and stored in `func` BEFORE each thunk is written (safe_write), so no thunk can run with a null original.
  Open review findings: Docs/REVIEW-BACKLOG.md APMF-B73.

### `native/core/PackageData.{h,cpp}` — read a templated package's inputs, point its Location (ch.19 travel)
`SetTravelTarget(pkg, ref, radius)` and `SetTravelCell(pkg, cell, radius)`: resolve the vanilla
Travel template's `"Place to Travel"` input BY NAME, guard the recovered pointer by the
input's own `GetTypeName()`, then write the locType, the payload and `rad`.
- **TWO ENTRY POINTS BECAUSE THE TWO KINDS READ DIFFERENT UNION MEMBERS**, and that is read
  off the engine, not assumed: `PackageLocation::AllocateLocation` (vtable slot 1) switches on
  locType through a 13-entry jump table, and case 0 does `mov eax, DWORD [rsi+0x10]` (a 4-byte
  HANDLE) while case 1 does `mov rcx, QWORD [rsi+0x10]` (an 8-byte POINTER, null-checked, used
  as `this`). Writing one where the other is read hands the engine a truncated or garbage
  pointer. Decoded on both unpacked images, SE `0x441BE0`/table `0x442194`, AE
  `0x49C9E0`/table `0x49CF94`. **A PORT of MFO's field-run accessor** (`marth-follower-overhaul/native/Packages.cpp`
`FindInput`/`ReadLocation`/`SetAPMFLootTravelTarget`, plus the RTTI layout derivation at the top of
that file), carried over with its guards AND its reasoning rather than re-derived.
- **The recovered constant:** `pointer = IPackageData* + 0x10`, correct for BOTH the single- and
  multiple-inheritance package-data shapes because the stored pointer is already base-adjusted.
  The full derivation is reproduced in the .cpp — do not summarize it away; it is the whole
  memory-safety argument. Five `static_assert`s pin the CommonLib layouts it rests on, so a
  CommonLib bump that moved one fails the BUILD instead of the game.
- **`"Place to Travel"` is the TEMPLATE's BNAM parameter name and is FIELD-PROVEN, not guessed**
  (deck 2026-09-03: MFO shipped `"Location"` — the ANAM TYPE — for three versions, missed both
  name maps every time, and its runtime write never ran at all). Do not "tidy" it.
- **What breaks:** GAME THREAD ONLY (it walks engine-owned package data and mutates a form).
  A guard failure must keep DECLINING LOUDLY and writing NOTHING — a half-mutated package sends
  an actor to the wrong place, and reading `+0x10` off a `BGSPackageDataBool` (0x10 bytes TOTAL)
  is a read past the end of the object. No Address-Library id, no vtable index, nothing
  per-runtime: it is pure struct arithmetic over layouts the pin asserts identically on
  1.6.1170 and 1.5.97.

### `native/core/PapyrusCaller.{h,cpp}` — the PAPYRUS CALLER SEAT, the per-plugin attribution + the equip probe (ClickUp 86e3q082a, step 1 2026-10-27, step 2 2026-11-01)

**Responsibility.** Learns, per thread, which Papyrus native is running, so a seat can name the SCRIPT (and its plugin)
behind an engine write instead of one "DirectCalls" bucket. STEP 2: `ScriptSource(facet, callerAddr)` returns the
owning plugin as a `Sources::Register(<file>, kPlugin)` source (default = the unregistered default, 20) or kNoSource.
`FacetAttribution::PapyrusOwnerOr(src, facet, addr)` swaps a DirectCalls source for it. Callers: `EquipSink.cpp`
(skse64 branch, the engine Script path, and an External(X) caller while an equip native runs = sees through an
entry detour), `CombatReentryDeny.cpp` (both `CallerBelow` sites), `ActorValueObserve.cpp` (the final source).
**Acting rule (APMF-B210).** Equip facets: the running native must be `Actor.EquipItem` / `EquipItemEx` /
`EquipItemById` (`kEquipNatives`). Other facets: the running native's vtable must lie in the module of the seat's
caller address (`Sources::ModuleRange`). Else DirectCalls, with a rate-limited "stays DirectCalls" line.
**Owner rule (`OwnerOf`, marth ruling 2).** VMAD is read into the bind policy under the record's OWN form handle
(1.6.1170: form Load 'VMAD' -> 14654 -> GetHandleForObject -> 104189), the live record is GetFile(-1). Alias -> quest
GetFile(-1). Effect -> MGEF GetFile(-1). Non-reference form -> GetFile(-1). Created reference -> base GetFile(-1).
`[Harbinger] iPapyrusOwnerFile=1` names GetFile(0) of the owner form instead. Equip facets also require the equip to be
the native's own request (`NativeTarget`: frame self = actor, argument 0 at frame+0x40 in the frame's page = item). Reads:
forms under the all-forms read lock + `TryAddRef` on a reference, an ActiveEffect only on the main thread (`g_mainTid`).
Placed reference: ref winner == base winner -> it, else AMBIGUOUS -> ref GetFile(0), the ruling's fallback (which record
lists the script would need the bind policy's private parsed VMAD, no verified layout). STEP 1's `ProbeEquip` stays as
the per-equip probe line.
**Seat.** `write_vfunc` slot 0x0F (`IFunction::Call`) on every Papyrus native function's OWN vtable (engine template
instantiations, skse64's, each CommonLib plugin's), collected from the VM's `objectTypeMap` (+0x158, under `typeInfoLock`
+0xC0: global + empty-state member funcs, and the unlinked natives of an unlinked type). `Install(why)` at kDataLoaded,
kPostLoadGame, kNewGame seats only vtables not seated yet. The VM pointer comes from SKSE's Papyrus interface (`Init()`
at SKSEPluginLoad), no id. Vtable -> previous slot-0x0F value lives in an append-only open-addressed table (cap 2048
vtables, refused loudly past it); the thunk records `{fn, stack, vm}` thread_local, calls the previous value, restores.
**Gates.** VR refused; exact 1.6.1170 / 1.5.97 / 1.7.104; `SeatVerified` on row `PapyrusCaller.NativeFunctionBase.Call`
(signature runs through Stack+0x60 / frame+0x28 / Stack+0x80); `[Harbinger] bPapyrusAttribution` (default 1: the seat and
the ranking) and `[Probe] bPapyrusCaller` (default 0: the probe line). The seat installs when either is 1.
**Resolution (`Describe`).** `stack->top` must be the native's own frame (logged `top-frame=MISMATCH` otherwise);
`previousFrame` = the calling script; walks up to 8 frames to the first frame bound to an object; `Object+0x20` handle
read raw; handle top-16-bits set -> ActiveEffect via the policy (MGEF's files), else low 32 = FormID (an alias's quest).
Files: `GetFile(0)` (definer) and `GetFile(-1)` (winning override); a created reference falls back to its base.
**What breaks if you change this.** The thunk must stay record-call-restore (it runs for EVERY native call on every VM
thread: no lock, no allocation, no log after the first call). Removing a table entry while its vtable still holds the
thunk = the DEFECT path (engine Call fallback, logged at error). `Describe` reads only the calling thread's own stack:
calling it from another thread than the native's reads a stack another thread is running. The same holds for
`ScriptSource` (call it only from the seat's own thread, never from a deferred task). Widening the acting rule (more
natives, or dropping the same-module test) re-opens APMF-B210's misattribution. The seat is ON by default since step 2,
so the thunk's per-call cost now lands on every user. **Open review findings: `Docs/REVIEW-BACKLOG.md` APMF-B208,
B209, B211 to B214** (raised against `7f1faa4`. B210 is closed by the step-2 acting rule).

### `native/core/EquipSink.{h,cpp}` — THE #17a CALL-SITE SEAT: the engine-equip sink (ch.17)
**LOOP TRIPWIRE + DENY WORDING (D1, 2026-12-22, NOT field run).** `NoteLoop`: more than 3 refusals of one (actor, item) from the
CombatNode path in 10 s logs `[equip sink] LOOP ... refused 4x in 10 s from the combat AI: a selection seat is not asking the deny
(class ...)`, once a minute per pair. Log only, own leaf lock, taken for a CombatNode refusal alone. It means a hole in
`Docs/HOOK-SITE-COVERAGE.md` 1b: fix the seat, never the line. The verdict now says which deny: `deny (on the item deny list)`,
`deny (a denied category)`, plain `deny` = off the declared set. Every deny text still starts with `deny`, a literal
(`castobserve::NoteEquip` keeps the pointer). Open: APMF-B344 (scrolls), APMF-B345 (ammo has no selection answer).
**THE ONE EQUIP COUNT (D3, 2026-12-22, NOT field run).** `EquipCountFor(actor, obj)` answers how many of an object one
Harbinger equip puts on, for all three `EquipObject` calls in the tree (`channels/EquipAuthority.cpp` enforce pass,
`channels/SubstrateEquip.cpp` give-back, `channels/Equipment.cpp` ch.15 release). AMMO = the carried stack (floor 1), as the
engine's own ranged leaf passes it (AE 48126 / SE 46957). Anything else = 1. To change how many of a kind are worn, edit
this function only. What breaks: a literal 1 for ammo at any equip call. The engine then splits off a worn stack of one arrow
(AE 0x22C0BD), the first shot empties it (`Actor::UseAmmo`, slot 0xD2, AE 0x6B6000: worn ammo cleared, unequipped, nothing
re-equips) and the archer stands with a drawn bow. Game thread (it walks the inventory, ammo only).
**2026-12-23:** every OTHER path asks `ProductAdmission` too, with the grant (weapons only, `admit` only), as the 0x0F seats do: the sink no longer refuses the bow its selection seat admitted.
**BOUND-BOW PLAN 1.3 (2026-12-15, NOT field run).** Before the verdict: on the `BoundItem` path only (`caller.known`, not external, not self), `equipgate::ProductAdmission` (live case). Same client and not `blacked`: step 5 is skipped (`productAdmit`, verdict `allow (the product of the client's own cast claim)`, no ranking). Another client: the ch.17 declared-set step ONLY is ranked with the cast claim's client as the source (`ch17Src`; the hand-claim block and the ch.26 force step keep `eqSrc`, review F2 of 91c0e792). A let-through of a live product records the grant before AND after the worker (`RecordProductGrant`, review R2 of 188ad9ae); a governed actor's BoundItem conjure that is not a live product forgets it (`ForgetProductGrant`, review F1); every non-player equip runs `NoteProductEquip` before the thunk's early return (`productgrant::SinkEntry`, review R1); one `[apmf][equip-obs] ... path=BoundItem: the product of the live cast claim` line per (actor, item). **`channels/EquipAuthority.cpp` Enforce:** a declared entry of any type that competes for a hand holding the same client's product (weapon, shield, torch: `competes & (Right|Left)`, review F3) is skipped (`skipped-own-product` on the pass line). The ch.26 force step is unchanged (the one same-client conflict left, DENY-COMPLETENESS-AUDIT "The claim's product").
**ABI v33 PER-ITEM DENY (2026-11-08, ClickUp 86e3t8w23):** `SetEquipDenyItems` stores up to `kMaxEquipDeny` (16)
base forms on the ch.17 claim (`Claim::equipDenyForms`, `PendingOp::kSetEquipDeny`, `ControlMap::ApplySetEquipDeny`:
a CHANGED list on the owner fires `OnOwnerChanged`, an overflow is logged once per handle per distinct count), copied
into `EquipSetView::denyForms` by `TryGetEquipSet` in the same read as the set and scope. `DeclaredSetVerdict` sets
`itemDenied` and folds it into `blacked`, so the sink, `core/HandBlock.cpp`'s 0x0F answer and
`channels/EquipAuthority.cpp`'s `UnequipDenied` (its gate now `denied == 0 && denyCount == 0`) all treat a listed form
as a denied-category item, and the equip pass skips a declared one as denied. `core/ActionGate.cpp`'s ranged probe
mirrors it. What breaks: a second per-item test outside `DeclaredSetVerdict` (the three seats would disagree), or an
early return on `set.denied == 0` alone (a deny list with no denied category would never be stripped).
**RANK ONCE AS REQUESTER (2026-10-18, feat/apmf-queued-0x49, marth ruling (a)):** a queued equip (q=1) passes the
sink twice: leg 1 from its requester, then (when worker +0x272 -> 37684 queued it rather than applying at once)
leg 2 from QueuedApply (AE 38906/39814, SE 37950/38789; 39814/38789 read the 0x48 node: +8 obj, +0x10 extra, +0x18
count, +0x20 slot, EquipObject(queue=0)). `recordIfQueued` (after the worker call, both worker call sites in the
thunk; after because the worker nulls an empty `data->extra` at +0x25C before queuing) stores {actor, item, extra,
eqSrc, ch.17 handle, time, caller kind, selfPath, attributed} in `g_queued` (leaf `g_queuedMx`, cap 128, append
order). At a QueuedApply leg the recovery branch `ConsumeQueued`s the NEWEST live record for (actor, item),
preferring the same extra (newest because an immediately applied leg 1 leaves a record no leg 2 consumes) and
ranks as that requester (eqSrc, selfPath, attributed, caller.kind all restored: the script / console / player-menu
exemptions carry). Leg 2 adds no hit, stood, own, force-own/anomaly or Unattributed count (an applied deny still
counts). TTL `kQueuedTtlMs` 5000 = a FLOOR, ~3x the field max (1994 lines 2026-10-18: p99 305 ms, max 1.7 s); a
miss ranks as Engine as before and logs once per (actor, item) (`req=none`). Log field `req=<source|self|
unattributed|none>` before `verdict=`. What breaks: recording before the worker (extra mismatch), recording a
refused leg 1 (nothing queued), counting leg 2's hit again (the double count this fixes).
**ABI v25 INSTANCE (2026-10-14):** for a form the set declares ONLY by uid (`InstanceOnly`), the thunk reads
the instance the equip names from `EquipData::extra` (`ExtraUid`: `GetByType<ExtraUniqueID>`, the list's read
lock, which EquipObject took on this thread just before) and calls the 4-argument
`DeclaredSetVerdict(set, item, competes, EquipInstance)`: named + same uid = in-set; another / no uid / NULL
extra = off-set. The 0x0F seat (`core/HandBlock.cpp DeclaredSetAnswer`) passes `held` instead (the hand
already holds the form, `GetEquippedObject`), since a CombatInventoryItem has no extra list and its equip
passes NULL. The 3-argument verdict is the base-form one, kept for `blacked`-only callers (the denied-
category unequip, `WornDeniedRefused`). Log field `inst=none|nouid|uid:0x....` before `verdict=`.
What breaks: reading the extra for every equip (keep the `InstanceOnly` gate), treating a NULL extra as
in-set for a uid-only form (the engine would pick any copy), and adding a runtime to the install gate
without re-verifying EquipData+0, the list lock offset and ExtraUniqueID+0x14 on it.
**D2 (marth 2026-10-12): every deny here is RANKED.** The caller's source (`eqSrc`: a named engine path or the
player's menu -> Engine, console -> DirectCalls, Papyrus (Script path / skse64 / External(X) while an equip native runs)
-> the plugin owning the script (ClickUp 86e3q082a step 2, `PapyrusOwnerOr` / `ScriptSource`, else DirectCalls), a
named external module -> that plugin, APMF itself ->
`selfPath`, unranked) is ranked by `RankEquipDeny` (Decide's rule without a second hit) against the claim behind
each deny: the hand block against `facetattr::CastClaimHandle`, the ch.17 set against `EquipSetView::handle`
(new, same snapshot read), the ch.26 FORCE step (ABI v22) against the forced preference. A source that outranks
the claim keeps its equip (`allow (the source outranks the claim: its equip stands)`, a rate-limited STANDS
line, `NoteStood`); an applied deny counts `NoteOverruled`. Unattributed stays allowed unless `[UnknownSources]
Equip=override`. Behaviour at the default priorities: Engine/other mods (20) still lose to a client (50);
a client's OWN equip now stands against its own claim. Since step 2 a script equip ranks as its plugin (20) and a
console equip as DirectCalls (75) on every step, with no exemption (bEquipDenyScript retired, `g_denyScript` gone). The force step sits after ch.17, ignores the observe-only
switch (it is the client's explicit escalation), exempts the player's menu and APMF's own equips, and a
refusal the sliders forbid is a FORCE ANOMALY (core/EquipPreference.h); the claim's own client's equip is a
separate `own client` verdict (review F1). Open: REVIEW-BACKLOG APMF-B76 (the hand block ranks with
`CastClaimHandle`, the highest-basis cast claim on ANY hand), APMF-B78 (force and slot-less left-hand items).
**HARBINGER 1a (2026-10-11): WHO ASKED is a STACK SCAN now.** UAPNG.dll and
EquipmentDurabilitySystem-NG.dll re-patch both E8s after our kDataLoaded verify (LoreRim diag
2026-10-10), so the thunk is reached from THEIR stub and the old `_ReturnAddress()-5` site test +
fixed-depth caller read produced 81 refusals at `path=Unknown(0)`. The thunk now runs
`RtlCaptureStackBackTrace` (16 frames): the frame equal to one of our two sites + 5 is
EquipObject's (an interposer's own E8 sits at the same address), the next frame is its caller
(`Classify` as before); foreign frames in between are INTERPOSER sources (Equip facet). The fixed
depth survives only as a once-logged cross-check on the direct path. A caller that cannot be
recovered (no site frame, or Unknown(0), or an unnamed external module) is UNATTRIBUTED: verdict
`allow (unattributed: caller not recovered)`, `path=Unattributed`, `sources::Unattributed` — never
denied, hand block included (the degrade rule). Both E8s are census call-site rows (re-read at
kPostLoadGame / kNewGame / 60 s; an interposer on top is named there). No new deny anywhere.
**The one non-vtable seat in the tree, licensed by INVARIANTS #17a and NOTHING else.**
Every engine equip funnels through the `ActorEquipManager` worker (AE 38929 → RVA
0x6CBE30 / SE 37974 → 0x639E20), reached from exactly TWO internal E8 sites — `EquipObject`
38894+0x170 / 37938+0xE5 and the list sibling 38893+0xBC / 37937+0xBC (full .text E8 scan
plus E9/lea/pointer scans on both unpacked binaries, 2026-09-15: nothing else reaches it;
`Actor::AddWornItem` is devirtualised, so no vtable seat exists for this facet). `Install()`
← `plugin.cpp` kDataLoaded: VR-refused, install-once, INI `[EquipAuthority] bEquipAuthority`
(default 1); resolves the worker via `REL::ID`, then BYTE-VERIFIES all sites BEFORE writing
any (`E8 rel32` whose target == the library-resolved worker on the running binary); ANY
mismatch refuses the WHOLE seat with `[apmf][equip-sink] site-verify FAILED …` (a SCAR-class
collision is a refusal, never a CTD); on success logs `site <id>+<off> verified E8-><rva>`
per site, builds a sorted `REL::IDDatabase::Offset2ID` copy of the Address Library (the
caller classifier), `SKSE::AllocTrampoline(64)` and `write_call<5>` both sites onto ONE thunk.
**Thunk** (worker signature `(ActorEquipManager*, Actor*, TESBoundObject*, EquipData*)`;
`EquipData{extra@0,count@8,slot@0x10,0@0x18,queue@0x20,force@0x21,sounds@0x22,applyNow@0x23}`,
`static_assert`-pinned): player / null / UNCLAIMED actor (`ControlMap::TryGetEquipSet` false)
→ call the worker, unlogged (#17a-5, #13). Claimed actor → classify the caller by reading
`EquipObject`'s CALLER's return slot at the per-site, per-runtime depth measured from the
bytes (AE 38894 = 5 pushes + `sub rsp,0x50` → `[rsp+0x80]`; AE 38893 = 3 pushes → `[rsp+0x70]`;
SE 37938 = `push rdi` → `[rsp+0x60]`; SE 37937 = 3 pushes → `[rsp+0x70]`; the site is
identified from `_ReturnAddress()-5`), map the RVA to the containing function's library id
(greatest offset ≤ RVA via `upper_bound-1` over the public iterators — NEVER `Offset2ID::
operator()`, which `report_and_fail`s on a miss), name it from the per-runtime path table
(OutfitApply / AddWornOutfit / AiCommand / RemoveItemReequip / CombatNode / Script / Console /
PlayerMenu / WorkerReentry / QueuedApply — the last is the deferred apply of a queued equip,
38906,39814 / 37950,38789, which is how APMF's OWN queued equips come back one actor-update
later with tls=0 — plus, from the 2026-09-16 Tier-C sweep, AiCommand for the DISPATCHER
39637/38606 itself (+0xF47/+0xCCD → EquipObject, the first v8 deck log's `Unknown(39637)`) and
its family 39948,39655,39645,37510 / 38902,38624,38614,36510 (39948 / 38902 relabelled `TorchUpdate` 2026-10-20, the torch updater; see TorchSeat below), DropObject 37520/36520 (Actor
vtable 0xCB), PickUpObject 37521/36521 (0xCC), BoundItem 38898/37942 (← BoundItemEffect slot 4),
ProcedureEat 28422/27700 (← BGSProcedureEat slot 0xC), InventoryReequip 41244/40241, StartCombat
38561/37608; 16104/15864 and the orphan 52410/51535 stay Unknown on purpose — AUDIT row 17 has the
evidence per id), `External(<module.dll>)` for a return address outside the exe (skse64*
counts as Script), `Unknown(<id>)` otherwise. **Governed types (ABI v8), checked right after `TryGetEquipSet`:** only
ARMO / WEAP / AMMO / LIGH are governed (`IsGovernedType`); any other `GetFormType()` on a
claimed actor calls the worker at once, logged ONCE per (actor, formType) at debug
(`FirstUngovernedSight`, a bounded set under `g_logMx`), never per event — `DrinkPotion`
and the AI's own potion/food/scroll use are never refused. **Categories (ABI v9):** `Categorize(obj, data->slot)` — THE ONE category map, a public
function in this TU shared with `channels/EquipAuthority.cpp` (which calls it with the DECLARED
hand's EQUP) — maps the item to `APMF_API::EquipCategory` bits from member reads only (ARMO
`GetSlotMask`: `kShield` → Shield+Left, any OTHER bit (or none) → Armor, BOTH kinds of bits →
Shield+Left+Armor — a modded shield-on-back piece must not slip under an Armor-only scope; WEAP `IsTwoHandedSword/IsTwoHandedAxe/IsBow/
IsCrossbow` → Right+Left; a one-hander (incl. staff) by the slot's FormID 0x13F42 → Right /
0x13F43 → Left / anything else incl. null → Right+Left CONSERVATIVE; AMMO → Ammo; LIGH →
Light+Left); `competes & set.denied` = `black`, `competes & set.owned` = `owned`.
**Verdict, in order (v9 steps 0-6):** step 0, the Script/
Console exemption, is RETIRED (ClickUp 86e3q082a step 2: ranked like any source). `PlayerMenu`
(`PathKind::kPlayerMenu`, the three per-runtime ids) without the claim's
`kEquipAuth_DenyPlayerMenu` → `allow (player agency)` (v8: player agency, no INI twin) — the
exemption sits ABOVE the masks; **step 1a (2026-10-06, the hand-claim block):** the item's
`Categorize` hand bits hit a hand a live `kIntent_Cast` claim holds (`handblock::HeldFor`, the
claim's own spell/proxy excepted) → `deny (hand R|L|R+L held by a cast claim)`, worker not
called, EVEN IF IN-SET and whatever observe-only says (an actor with NO ch.17 claim reaches the
verdict only through this step's `AnyHandHeld` pre-gate, with an emptied view, owned=0, and leaves
untouched and unlogged when its equip hits no held hand; INVARIANTS #17a(5) as amended); `black` → refuse EVEN IF IN-SET; `owned` → no declaration
(`count==0`) or item in the declared set (FormID compare — the v8 hand is NOT consulted here) →
allow, else refuse; neither owned nor denied → allow (`owned=0`, the engine's category).
A refusal is `would-deny` + call under observe-only
(INI `bEquipObserveOnly`, default 0 since 2026-10-13 -- every category enforced, the armor-only
`bEquipEnforceArmor` retired -- or the claim's `kEquipAuth_ObserveOnly`). The verdict rules 2-6 are
ONE function, `equipsink::DeclaredSetVerdict` (EquipSink.h), shared with the 0x0F selection step
(core/HandBlock.cpp `DeclaredSetAnswer`) and the enforce pass's denied-category unequip
(channels/EquipAuthority.cpp `UnequipDenied`); change it there, never in one caller. The ch.17
ranking passes `bindsOwner` to `RankEquipDeny`: the claim's own client does NOT tie with its claim
(ch.17 only; the hand block and the force step keep the tie). A DENIED-category item is refused from EVERY route (player menu, script /
console, unattributed ranked as Unattributed; review F1 2026-10-13), still ranked; a denied-category equip the sink
lets STAND records its source (`RecordStood`), and the enforce pass strips only via `WornDeniedRefused` (that
source, else Engine). HandBlock `NoteHandAnswer` warns once per (actor, hand, claim) when a hand saw only ch.17
NOs for 5 s at selection (review F2); else `deny` = RETURN WITHOUT CALLING the worker (nothing queued, no
re-entry; the caller's own spin-lock/epilogue run as if the worker returned — both callers
discard its return value, verified). The default scope `{All, 0}` makes the v9 table collapse
to v8's. `tls` (the `ApmfEquipScope` depth) is a LOG FIELD, never
a bypass: APMF's own equips pass by being in-set. Install also inspects the PUBLIC entry of
both site functions for a third-party inline detour (E9 / FF 25 / 48 B8 / E8) and, if found,
logs `entry <id> detoured by <dll>: attribution degraded` — the seat still installs, but every
caller then classifies `External(<that dll>)` and the Script exemption is unavailable.
Runtime gate is EXACT-VERSION (`1.6.1170 || 1.5.97`, the same predicate as CastClassify /
plugin.cpp's `[runtime]` line), never `IsAE()`; other builds log `runtime <v> gated`. The
`[runtime] … equip-sink open|gated` field is that VERSION PREDICATE ONLY — the
`[apmf][equip-sink] INSTALLED … entries=clean|DETOURED` line is the truth about whether the
seat is live (INI off, a site-verify refusal, or VR all leave `open` on the runtime line). The
entry-detour inspection is re-run at kPostLoadGame / kNewGame (`ReinspectEntries`) and logs
only on a change of verdict, because a plugin later in load order may detour after our
kDataLoaded.
One `[apmf][equip-obs] actor= item= op=equip path=
site=<id>+<off> ret=<rva> q= f= s= a= tls= cat=<+-joined> owned=<0|1> black=<0|1>
eslot=<none|R|L|E|hex> verdict=` line per decision (`E` = EitherHand 0x13F44, a LOG LABEL only), deduped 2 s per
(actor,item,path), capped 100/s with a per-minute dropped-count line, wrapped in
`try/catch` so logging can never unwind into the engine frame.
- **What breaks:** (1) **#17a's five conditions are the ONLY licence** — a third site, a
  public entry, a "warn and install anyway" on a byte mismatch, an equip the client did not
  declare, or a touch on an unclaimed actor each voids it; a NEW call-site seat anywhere
  needs its own explicit #17a argument, not an appeal to this one. (2) **The depths are
  per-site AND per-runtime**: a new runtime (1.7.x) needs its ids, offsets AND frame shapes
  re-measured from its bytes (rule 11); never carry AE's `0x80` to a binary you have not
  disassembled. (3) **The TLS bracket** is what lets `channels/EquipAuthority.cpp`'s own
  equips through AND what proves them in the log (`tls=1`); enforce without it and the
  probe criterion "zero would-deny with tls>0" cannot be read. (4) The seat reads ONLY the
  RCU snapshot (FormID compares; never `LookupByID`, never client state) — it runs on
  whatever thread equips; a form lookup there takes the engine's forms-map lock on the
  combat thread. (5) `Offset2ID` is built BEFORE the patch (the thunk must never see a
  half-built table) and is immutable after. (6) UNEQUIPS are not seated (the twin
  `UnequipObject` 38901/37945 → worker 38934/37979, single caller 38901+0x1B9 / 37945+0x138)
  — `kEquipAuth_DenyUnequip` is RESERVED and refused; seating it is its own #17a argument.
  (7) ONE path runs BELOW the seat and is not a decision: the worker's apply function 38001
  (worker +0x289) is also reached from 16073+0xf0 (InventoryChanges family ← 40746 ← 40655),
  the persisted-ExtraWorn RESTORE when an actor's 3D loads; it re-applies a state the seat
  governed when it was chosen, never chooses. 38919 is an orphan copy of the worker's tail
  (no references). Do not write "every engine equip" — write "every engine equip DECISION".
  (8) Never re-add a `tls>0` short-circuit to the verdict: 38913 re-equips the SAME object it
  was handed, so a second copy of a displaced off-set item could ride back in on it, and
  probe criterion 2 would be vacuous. (8b, v9) **The category map is ONE function** —
  `Categorize` — and both halves MUST keep calling it: a second map in the channel, or a
  seat-side special case, lets the seat refuse what the pass equips (or the reverse) for a
  shield or a torch. **The either-hand rule is conservative ON PURPOSE** (a one-hander with
  a null/EitherHand slot competes for BOTH hands): narrowing it to one hand lets an engine
  equip that the engine later lands in the OTHER hand slip past a claim that owns only that
  other hand. **`owned`/`denied` ride the same snapshot read** as the set (`TryGetEquipSet`),
  never a second read. The script/player-menu exemptions stay ABOVE both masks. (9) The `channels/EquipAuthority.cpp` pass holds an
  item it already queued for 3 s from its issue before queuing it again — that is what keeps a
  per-tick client from piling up the engine's equip queue; keep the hold if you touch `Enforce`. **CORRECTED (Fable round 2 on 123d50e):** the
  1 s coalesce is GONE — there is no signature/time guard at all; the inventory walk (the
  real dedupe) always runs, so a "give it back" re-declaration right after a script unequip
  is honoured, and the pass line marks an identical re-declaration. A held item
  keeps its ORIGINAL issue time across passes (the 3 s window is real). (11) **The governed-type set is
  mirrored in TWO places** — `core/EquipSink.cpp IsGovernedType` (the deny) and
  `channels/EquipAuthority.cpp IsGovernedType` (the equip pass skips a declared non-governed
  form; equipping a potion drinks it) — change both or a declared potion is drunk per pass
  while the seat lets every potion through. (12) **The hand (v8) lives ONLY in the equip
  pass**: `EquipSetView::slots[]` → `Enforce` resolves `BGSEquipSlot` 0x13F42/0x13F43 by
  `LookupByID` (NEVER `BGSDefaultObjectManager::GetObject` — CommonLib 3.7.0's
  `IsObjectInitialized` reads +0xB80 as a `bool*`, always-null on 1.6.1170 and a fault on
  1.5.97), tests "worn" per hand via `Actor::GetEquippedObject(left)`, keys the 3 s hold by
  (form, slot), and counts same-form instances per hand against the inventory count. Never
  let a null slot lookup degrade to a slot-less equip (it is skipped + logged). (14) **Every path-table row is
  a PROVEN chain, not a guess** — the 2026-09-16 rows were named from an E8 sweep of both unpacked
  images (address-library bounds, RTTI vtable slots, caller chains; tooling was scratch, the
  evidence is in AUDIT row 17). Adding a row from a design table alone is how `Unknown(39637)`
  cost a field cycle: the table named the dispatcher's executors and missed the dispatcher's own
  direct call. Name a new id only after reading its E8 in the image. (13)
  `NotInstalledReason()` must be a string LITERAL set at every refusal point in `Install()`
  and cleared to "" on success — `ControlMap::EnqueueRequest` reads it from any thread to
  refuse ch.17 claims; a new refusal point that forgets to set it leaves the stale
  "not yet installed" text in the log. `Enforcing()` (= `IsEquipAuthorityEnforced`) is
  installed AND NOT INI-observe-only; a claim's own ObserveOnly bit is deliberately not
  folded in. (10) **Open review
  findings live in `Docs/REVIEW-BACKLOG.md` APMF-B2..B4 and, for the v8 round on a369e9f,
  APMF-B5..B10** (CLOSED 2026-10-06: B5, B6, B8, B9 superseded by ClickUp 86e3jwmk7 (B7 REOPENED 2026-10-06), the weighting rework retires the ch.17 declaration road; B10 done; B11/B12 likewise) (B5 Engage log names only v7; B6 the hand-EQUP resolve error over-claims;
  B7 the once-logged claim-refusal reason can be stale; B8 Enforce's seat-missing branch is
  unreachable under the v8 refusal; B9 queued-slot carriage unobserved — INTEGRATION criterion
  7; B10 `MinReleaseForAbi`'s v7/v8 placeholder must be named at the cut) (ch.15's probe re-equip is
  `External(APMF.dll)` on a ch.17 actor; a detour target inside a trampoline page prints
  `detoured by ?`; the truncation log fires at Apply) — read them before editing this seat.

### `native/core/OutfitSeat.{h,cpp}` + `core/OutfitHold.h` — the OUTFIT SEAT: a conjured weapon keeps the hand (#17a, 2026-12-23, `feat/outfit-hold`, NOT field run)
**What it does:** `write_call<5>` on all 12 callers of the engine's outfit routine (`void(TESNPC*, TESObjectREFR*, bool, bool, bool, bool)`,
AE 418622 / SE 24234 / 1.7.104 0x3C4440), which strips the worn marks, clears both hands and dresses the actor again. The hand clear
raises no equip event and ends a bound weapon's effect, and a conjured bow causes the call itself (its effect script adds arrows, a script
AddItem asks for a gear re-evaluation, the next 3D update runs it). `Thunk`: while `equipgate::HoldsProduct(actor)` or a live cast claim's
conjuring spell (`LiveCastClaims` + `HasWeaponProduct`) is in a hand or on a hand's caster (`OnItsWay`: a claim alone holds nothing), the call is
recorded as OWED and not made. `OnActorUpdate` (`Arbiter::OnActorUpdate`, the actor's own update) looks at his owed call each update and makes it ONCE,
with the same arguments and the NPC base he has THEN, by calling the routine directly, when neither holds any more. A newer call for the same actor
replaces the older one, also when the newer one runs at once (SUPERSEDED). Never dropped for a living, loaded actor, also under a ch.17 claim
(what the routine then equips still passes the equip sink).
**Rules (pure, `core/OutfitHold.h`):** `kCallers` (caller -> always passes: `InitLoadGame`, and `ResetInventory` and the console `SetLevel`, which have
stripped him before they call), `Decide`, `OnItsWay`, `Due` (wait / replay / drop: gone, dead; the seat that asks), `Table` (`Enter` at a site, `Find`, `Take`
of exactly the call that was looked at, by its serial). An unloaded actor (no 3D or no AI process) keeps his owed call until he is back; an ordinary 3D load runs
the routine itself, which then answers for the owed one. No timer and no expiry anywhere. `ResetAll` at kPreLoadGame and revert; `BeforeSave` (kSaveGame) makes what is due.
**Not saved (decided 2026-12-23):** a load forgets an owed call. He then wears what he wore at the save until the engine dresses him again. He cannot be left
undressed by it: a held call was skipped whole, before the routine's strip, and a caller that strips by itself passes. He cannot keep the conjured weapon by it:
no claim and no grant survives a load, so nothing is held, and the weapon ends with its spell, whose effect the engine saves and loads itself.
**To rule on a caller:** its row in `kCallers`. **To add one:** a row there, one in `kSites` (`OutfitSeat.cpp`), a spec row `OutfitSeat.Site.N` (and its
raw row `.1_7_104`: none of the 12 ids is in the MIT id table).
**Thread:** the thunk runs on ANY thread (the "Post process" job drains the 3D-update message; rows 5 to 8 are the per-actor AI update), so a
main-thread test in front of the hold would switch the seat off. It reads what the equip sink reads there. `g_mx` is a LEAF, taken after those
reads. **The replay runs in the actor's own "Actor update" job**, the last thing in it (vfunc 0xAD, called after the AI update in which the engine makes rows 5 to 8
for him, same job, same thread; read on all four builds). The engine waits for all of these jobs before the later lists ("Combat and magic", detection, script)
start. The player's update seat (`Poll`, the pump) is not such a place, see the P0 OVERLAP PROBE: `Poll` only drops and prints the heartbeat. `BeforeSave` runs on
main where the job graph is idle (INVARIANTS "THE SAVE-TIMING RULE"). `Find` and `Take` are two locks: a worker may record a newer call in between, the serial keeps it.
**Depended-on-by:** the product hold (its grants are the input; without the equip sink only the cast itself is covered, said at install).
**What breaks if you change this:** calling `HoldsProduct` / `HasWeaponProduct` under `g_mx` (grant lock, LookupByID); replaying through a site
or the thunk (it would be asked again); a hold that expires (the bow is lost after that time); returning without the call AND without a record
(the actor stays undressed); holding `InitLoadGame` (a loading actor is never dressed) or a caller that has already
stripped him; replaying from `Poll` (engine jobs run beside it); keeping the older call when a newer one ran (its arguments are stale); a hold on the claim alone
(clients renew claims for minutes); patching a site whose E8 does not reach the verified
routine (`g_orig` is that one routine for all 12). Dismissal is a client's idea: a dismissed follower gets his owed change like any NPC.
Host test `tools/outfit_hold`.

### `native/core/TorchSeat.{h,cpp}` — the TORCH SEAT: a second #17a call-site seat (ch.17, 2026-10-20, `feat/apmf-torch-seat`)
**What it does:** `write_call<5>` on the per-actor AI update's ONLY call to the engine's torch updater
(`void(AIProcess*, Actor*)`, AE 39948 0x713A80 / SE 38902 0x6801D0 / 1.7.104 0x7265C0; site AE 39637+0x8B1
0x6F2951 / SE 38606+0x798 0x65F7D8 / 1.7.104 0x704C70+0x8B1 0x705521; rows `TorchSeat.UpdateTorch` and
`TorchSeat.Site.AiUpdate`, verified on all three, 1.7.104 through the MIT id table, no raw row). `Thunk`:
player / no ch.17 claim (`ControlMap::TryGetEquipSet` false) -> the updater, unlogged (#17a(5)). Claimed ->
`Decide`: Light owned AND not denied AND `count != 0` (the sink's rule 5) -> rank the Engine source against
`set.handle` on `FacetForEquipCats(Light|Left)` = EquipWeapon (`ClaimPriority > Priority(kEngineSource)`, the
`RankEquipDeny` rule) -> observe-only (`equipsink::ObserveOnly()` or the claim's `kEquipAuth_ObserveOnly`) gives
`would-deny`, else DENY = return without calling the updater (both branches: the furniture/sit stow and the
5 s light evaluator). `NoteVerdict` logs a streak's start / end once per (actor, handle) and counts the
Engine source's hit + overruled / stood once per streak. Not owning Light -> the updater runs; when the left
hand held a LIGH before and not after, `NoteStow` logs `engine torch updater UNEQUIPPED` (10 s per actor,
30 a minute). `Install()` <- plugin.cpp kDataLoaded right after `equipsink::Install`: VR /
non-exact runtime / `[EquipAuthority] bTorchDeny=0` refuse; SeatVerified on both rows; E8 re-read; the
original stored BEFORE the patch; own `SKSE::Trampoline("APMF.TorchSeat")`; `RegisterCallSeat(kEquipWeapon)`.
**Thread:** the engine's actor-update thread for that actor (Character 0xAD is multi-threaded, core/Hook.cpp
threadcheck; logged once at the first claimed actor). Reads: the RCU snapshot, the source registry (its
shared lock), the AIProcess middleHigh leftHand (`static_assert` 0x08 / 0x220, the updater's own read), and
its leaf mutex `g_mx` (nothing called while held). Every throw degrades to "run the engine".
**Depended-on-by:** MFO's torch rule (owns `kEquipCat_Light` only while its torch declaration holds, and does
not declare a torch while seated / sleeping / in furniture). The sink still refuses the evaluator's equip
(path label `TorchUpdate`, was `AiCommand`).
**What breaks if you change this:** calling the updater for a denied actor (the stow returns, the 2026-10-18
field bug); denying when the claim does not own Light (the engine's torch logic must be untouched then, marth
2026-10-20); dropping the `count != 0` or the ranking step (diverges from the sink's verdict for the same
torch); reading the follower lists here (off-main thread); a 1.5.97 offset change without re-reading the SE
body (the SE updater reads an actor-state field at +0xC4 where AE reads +0xCC, and has one extra null test). Open: a generic unequip of a torch and a Left
equip displacing it are not this seat's (DENY-COMPLETENESS-AUDIT row 17 open item (a)).
**Open review findings (read before editing):** `Docs/REVIEW-BACKLOG.md` APMF-B166 (seat not gated on the sink being
installed), B167 (no ENDED line on a full release), B168 (stale spec label), B169 (stow log only on kRun), B170 (the
default scope owns Light: document), B171 (per-streak counters: document), B172 (Left displacement, generic unequips).

### `native/core/ProjectileAim.{h,cpp}` + `native/channels/ProjectileAim.cpp` — ch.29 PROJECTILE AIM: a fourth #17a call-site seat (ABI v36, card H5, 2026-11-10, `feat/projectile-aim`)

The miss budget for an NPC's own arrows and bolts. Seat: `write_call<5>` at `TESObjectWEAP::Fire`'s ONE call to `Projectile::Launch` (AE 18102+0xE60 / SE 17693+0xE82 / 1.7.104 raw 0x28C450+0xE70). `Thunk(out, LaunchData*)`: for a non-player shooter whose winning `kIntent_ProjectileAim` claim's budget (param.ival) is spent (window misses + shots in flight >= budget), the launch angles (+0x48 / +0x4C) are recomputed from the weapon's `CombatProjectileAimController` (found in `CombatController+0x50[0..+0x60)` by `+0x10 == weapon`, vtable-checked): raw lead point +0x74, launch speed +0x50, projectile gravity (`BGSProjectile+0x84`, 1.0 for a grenade type) x the engine's gravity scale (the ripref global), the engine's own low-arc formula, then Fire's own direction-to-angles (`angleZ = atan2(dx, dy)`, `angleX = -asin(dz/len)`). After `Launch` the shot is recorded (handle, target = `ctl+0x30` override else `CombatController+0x2C`, projectile form); the `TESHitEvent` sink resolves hits, `Heartbeat` resolves misses at `iShotWindowMs`. State: one leaf mutex `g_amx` (per-actor ring of 10 outcomes, pending shots, counters), RCU read for the claim, atomics for totals. Rows: `ProjectileAim.WeaponFire`, `.ProjectileLaunch`, `.Site.Launch`, `.AimSolve` (ripref -> `.GravityScale`), `.CombatProjectileAimController` (vtable); on 1.7.104 `.WeaponFire.1_7_104`, `.Site.Launch.1_7_104`, `.AimSolve.1_7_104` (raw-RVA rows, `spec.json` raw_rvas + `idmap-1.7.104-apmf.csv`) with the id rows `.ProjectileLaunch` and the vtable; the ScriptEventSourceHolder row shared with the substrate sinks. INI `[ProjectileAim]` `bProjectileAim` (1), `bObserveOnly` (0), `iShotWindowMs` (4000), `bProbe` (0). The channel only logs (Engage re-checks `SiteIntact`). API: `GetProjectileAimState` (ClientAPI), `RefuseReason` (ControlMap, synchronous), `ResetAll` (plugin: revert + kPreLoadGame), `Heartbeat` (Arbiter::OncePerFrame).

**What breaks if you change this:** the offsets (`LaunchData` +0x08/+0x20/+0x28/+0x30/+0x38/+0x48/+0x4C/+0x58, `CombatController` +0x2C/+0x50/+0x60, the aim controller +0x10/+0x18/+0x30/+0x3C/+0x50/+0x74/+0x8C/+0xA0, `BGSProjectile` +0x80/+0x84) were read off all three executables (agentlog fable-h5-aim.md, dumps scratchpad/h5re); the solve is instruction-identical on AE / 1.7.104 and has the same object offsets on SE. The ballistic formula MUST stay the engine's (AE 0x852690: `disc = v^4 - g(2 dz v^2 + g d^2)`, `tan = (v^2 - sqrt(disc)) / (g d)`, pi/4 when out of range; aim z = origin.z + tan x d), or a corrected shot lands elsewhere than the engine's own would. The hit sink matches by (cause, source == the shot's weapon, projectile == the shot's form, oldest pending; bashes skipped; a same-target event within 50 ms is the same hit): a second sink that consumes or re-orders TESHitEvents does not affect it, but a change to the window (`iShotWindowMs`, counted in unpaused game time from the frame delta the engine hands PlayerCharacter::Update, passed down from the 0xAD seat through `Arbiter::OncePerFrame(a_delta)`: world time x the killcam factor, no new address read) shorter than a real flight time turns hits into misses (principle 9). The per-actor table (256) logs once and counts `capDrops` when full and prunes unclaimed idle actors at the 60 s beat. The AimSolve row (ripref) verifies the USE SITE, `solve + gravityOff` (the gravity `mulss`, AE / 1.7.104 +0x2A6, SE +0x2E5; the solve's start is in no row): `Install` must ask `SeatVerified` about that address, never the function start (asking the start refused the seat on every runtime from H5 until `fix/aimsolve-seat`, 2026-12-07). 1.6.1170 and 1.7.104 hold a second identical `mulss` 0x14 earlier; the row and the code use the second. On 1.7.104 the gravity global has no row (data with no id; the raw road proves code only): it is proven at run time like the SubstrateBark 1.7.104 AI clock, by the verified reader row plus the opcode, tail and decoded displacement == 0x3254BC0; the `GravityScale` row check is skipped on 1.7.104 only. Client: MFO `apmf/AimClaims.cpp` (per-class budgets).
### `native/core/PotionAllowance.{h,cpp}` + `native/channels/PotionAllowance.cpp` — ch.30 POTION ALLOWANCE: a selection seat and a drink seat, both write_vfunc (ABI v37, ClickUp 1dfcuabcqpf, 2026-11-10, `feat/potion-allowance`)

Which potions an NPC may drink, declared with no cast claim (`SetPotionAllowance`: Harmful / Potions / Food bits, up to 8 keywords on the item or its effects). Seat 1: `write_vfunc` slot 0x0F on the 15 `CombatInventoryItemMagicT<CombatInventoryItemPotion, *>` vtables, engine first, YES -> NO for a matching potion (the combat AI's selection; ch.24's 0x0F bracket sits beneath it on the Invisibility and BoundItem ones, so `combatapproach::Install` must run first). Seat 2: `write_vfunc` Character slot 0x10F `Actor::DrinkPotion` (AE 38746 / SE 37797): a matching potion returns false WITHOUT calling the engine. The drink's source is read from the return address: the leaf's site + 6 (AE 49928+0xE6 / SE 48984+0xBE, Engine), the equip apply step's site + 6 (AE 38001+0x7B7 / SE 36976+0x82F; when its caller is the worker's call + 5, AE 38929+0x289 / SE 37963+0x4D, the source is EquipObject's caller via `facetattr::CallerBelow` on EquipSink's two worker sites, classified by the `.pdata` row containing it: Script / Console -> DirectCalls, PlayerMenu -> pass), else its module. Ranked on the Cast facet with `facetattr::Decide`. The declaration is a published snapshot (writer mutex, atomic shared_ptr), the counters a leaf mutex. ClientAPI notes the claim (`NoteClaim` / `Forget`), ControlMap refuses it while the seats are down (`RefuseReason`), plugin.cpp installs it after ch.24 and resets it at revert / kPreLoadGame.

**What breaks if you change this:** the return-address compares are exact (`g_leafRet`, `g_applyRet`, `g_workerRet`, EquipSink's `g_eqObjRet` / `g_eqListRet` + 5): a moved call shifts a drink to the `Direct` road and names the wrong source, so every one is a verified callsite row (`PotionAllowance.Site.*`, `EquipSink.Site.*`) and a changed byte refuses the whole seat set. The caller classification needs each of Papyrus EquipItem (AE 54661 / SE 53861), the console (22351 / 21869) and the three player-menu functions to own a `.pdata` row that BEGINS at its id (checked offline on both builds; Install refuses if one does not). Slot 0x10F is the same index on AE and SE (0x6C2DD0 / 0x630E80); the player has its own override and never reaches it. The drink seat must NOT call the engine for a refused potion (calling it and then "undoing" would cast the potion); it must call it for everything else (it is every NPC's drink, food included). 1.7.104 is refused BEFORE any `RELOCATION_ID` is built (an id missing from the fork's MIT table is fatal there). `g_origShouldEquip` is written only BEFORE the first slot write (a live thunk reads it with no lock; the post-write check is read-only). Open review findings (Docs/REVIEW-BACKLOG.md): APMF-B258 (a QUEUED EquipObject drink ranks as Engine, not as its requester: EquipSink's leg records are not consulted), APMF-B259 (the base `CombatInventoryItemPotion` vtable is not seated at 0x0F: a composition gap only, the drink seat still refuses).

### `native/core/CombatMove.{h,cpp}` — ch.31 COMBAT MOVE: one bash / power bash by the engine's own action road, a one-shot, NO seat (ABI v38, 2026-11-11, `feat/combat-move`)

`kIntent_CombatMove` (31) is diverted in `ClientAPI.cpp` (`RequestCombatMove`, beside `RequestPlace`) BEFORE the control map: no channel, no claim. `Enqueue` (any thread: call-time checks, a Queued record, one `mainthread::Post`), `Run` (game thread: the engine's own bash test, the ch.7 Offense / substrate yield, `facetattr::Decide` vs Engine on CombatAction, `PickEntry` over the ACTOR BASE's attack data map, `ProcessAttackAction`, the read-back), `GetState`, `ResetAll` (revert + kPreLoadGame in `plugin.cpp`). `ProcessAttackAction` builds the action data ON THE STACK: BGSActionData's default constructor (row `CombatMove.BGSActionData.Ctor`), the TESActionData vtable written over it (row `CombatMove.TESActionData`), `source`, `unk20 = 2` (the priority), `action` = the Right Attack default object (`g_action`, read once at Install behind row `CombatMove.BGSDefaultObjectManager.GetSingleton`; the engine's wrapper AE 44436 stores table[0] = 49 there), `animEvent`, then the virtual `Process()` (slot 5) and slot 0 with flags 0 (destroy, no free). `Process()` is called through the object's vtable, NOT the engine's thunk (AE 0x7F9470) that SCAR-class frameworks patch: on purpose, so the declared move is the one that runs. The `[Probe] bCombatMove` line is built on the game thread (`ProbeLine`, posted from the sink with FormIDs and flags only). A `TESHitEvent` sink marks `kCombatMoveInfo_HitSeen` and writes the `[Probe] bCombatMove` hit lines. INVARIANTS #0 (l).

**What breaks if you change this:** the action road is the POINT. `NotifyAnimationGraph("bashStart")` instead of `Process()` plays the swing without the engine's attack data and Bash attack state (the one setter, AE 39541 / SE 0x65B330, has exactly one caller: the mediator's post-action step). Slot 0 must be called with flags 0: flags 1 would hand OUR stack buffer to the engine's free. The buffer must be exactly a `TESActionData` (0x60): the engine's Clone copies that size. `unk20` is the priority: 2 is what StartAttack passes, another value changes how the mediator queues the action. `PickEntry` reads the actor BASE's map (TESNPC `BGSAttackDataForm`), the map the engine's gather and setter read, never the race's directly. The hit sink runs on whatever thread dispatches the hit: the leaf mutex, FormIDs, the event's own flags and atomics only, never an actor dereference (review F1-2). `ad->action` must stay the Right Attack form for every move this file builds (StartAttack passes index 0 for attack and bash alike); a block would be index 3 / 4 (Left Attack / Left Release). No id of this file may be resolved before the exact-runtime gate in `Install` (an id miss is fatal in the fork). **ABI v44 `kCombatMove_PowerAttack`** runs in the same `Run`: `GatherPower` (the base's right-hand power entries, descending attack chance, at most 8, each held by a reference) and one `ProcessAttackAction` per candidate until the engine accepts one; read-back = the accepted entry and attack state Draw (1) or Swing (2). It is refused without a drawn weapon and while `BlockHeld(actor)`. The hit sink matches a hit to a record BY MOVE KIND (Bash flag -> bash moves, PowerAttack flag without Bash -> power attacks; a block record never takes a hit by the actor): removing that match lets a bash hit close a power attack's record. Do not add a weapon-type filter or a weight to `GatherPower`: the engine's acceptance is the filter (INVARIANTS #0 (l) power attack amendment). `kCombatMove_Block` is built since ABI v43 in `core/CombatMoveBlock.cpp` (next entry): the helpers it shares (`Finish`, `MarkInfo`, `EndHold`, `ProcessAction`) live in namespace `detail` here and are declared in `core/CombatMove_internal.h`.

### `native/core/CombatMoveBlock.cpp` + `native/core/CombatMove_internal.h` — ch.31 BLOCK: a held guard (ABI v43, 2026-11-11, `feat/melee-moves`)

`kCombatMove_Block` / `kCombatMove_BlockEnd` enter through `combatmove::Enqueue` (`core/CombatMove.cpp`: `BlockNotAvailableReason`, the window from `param.fval`, clamp) and `Deliver` dispatches them to `detail::RunBlock` / `RunBlockEnd` here. `RunBlock` (game thread): `CannotGuard`, the substrate yield, `facetattr::Decide` vs Engine on CombatAction, `HandsWouldNotBlock`, renew of the same client's hold, then ONE `detail::ProcessAction(actor, Left Attack, no event)` and the read-back of `actorState2.wantBlocking`. A hold is a row of `g_holds` (game thread, leaf mutex `g_hmx` for the load boundary) plus a slot of `g_heldFid[16]`, the lock-free mirror `BlockHeld(fid)` reads on the combat thread. `HoldPoll` (from `Arbiter::OncePerFrame`, self-throttled 100 ms): expiry sends Left Release, the broken tests end the hold, a dropped guard is re-raised at most every `kCombatBlockReRaiseMs`. `core/ActionGate.cpp` `ActThunkBody` fails the held actor's Offense, Block and BlockAttack leaves with the ForceFail pair BEFORE its `leafCat == 0` gate (the two guard leaves have no category); `g_blockVt` / `g_blockAttackVt` are set at Install for PAIRED leaves only and `BlockHoldDenyArmed()` gates the whole move. `core/CombatMove_internal.h` is the subsystem's internal header (`detail::Sent`, `Finish`, `MarkInfo`, `EndHold`, `ProcessAction`, the two action forms). `Terminal(rec)` in `core/CombatMove.cpp` treats a Started record with `HoldLive` as NOT terminal, so a live hold's record is never expired or evicted. INVARIANTS #0 (l) block amendment. Deny audit row "31 block".

**What breaks if you change this:** the deny in `ActThunkBody` must use the same `t_pending` + ForceFail act() shape as ch.7 (the leaf's own pop() must never run for a failed entry: its push sizes differ). It must stay ABOVE the `leafCat == 0` early return or the Block and BlockAttack leaves are never seen. `g_heldFid` is written only under `g_hmx` on the game thread; a slot is the actor's FormID, so a hold must be cleared at every load boundary (`ResetHolds` from `ResetAll`) or the next world's actor with that FormID is denied his offense. A hold without its record is illegal (`Finish` false means take the hold back). `SendRelease` is skipped when want-block is already clear: sending Left Release to a non-blocking actor is a left-hand release of whatever he holds. `HandsWouldNotBlock` runs before EVERY Left Attack (raise and re-raise): with a weapon or spell in the left hand that action attacks or casts. `GetEquippedObject` answers the BASE form, so `left == right` is a two-handed weapon OR the same one-hander twice; the one-hander case must stay refused (review F1 of 6f8f156: it swung the left weapon, again at every 250 ms re-raise). The re-raise must keep its `able` test (attack state, stagger, recoil, knock state) and the 250 ms floor, or it fights the engine every poll. Nothing here may send an animation event or write `wantBlocking`. Open: REVIEW-BACKLOG APMF-B300 (1.7.104), APMF-B295 (`ActionGate.cpp` is at 2484 lines: no further growth without a split brief), APMF-B296 (field unknowns).

### `native/core/AttackSelect.{h,cpp}` + `native/channels/AttackSelection.cpp` — ch.18 ATTACK SELECTION: a third #17a call-site seat (ABI v34, 2026-11-09, `feat/apmf-ch18-attack-select`)
**kAtkMix_Prospective (2026-12-15, bound-bow plan 3.3, no ABI bump per #14b).** With the bit, `EvaluateRoll`'s share step calls `core/AttackMixRule.h` `Prospective` (the per-actor ring copied newest first) instead of the full-window test: Power denied when power(last min(fill, W-1)) + 1 > floor(max x W + 1e-6), Normal when normal(..) + 1 > W - ceil(min x W - 1e-6), from the first recorded start. Without it, byte for byte the old code. The flag mask accepts both known bits. `Set` refuses a prospective pair whose budgets cover fewer than W (`attackmix::BudgetsCover` false: both shares ignored, problem bit 2048, logged; review F5 of 91c0e792). `GetState` unchanged (`powerShare` still -1 until full). **The header is byte-shared with MFO's `tools/iaus_sim/AttackMixRule.h` (md5 equal); its vector table is `tools/attack_mix/attack_mix_test.cpp`.** What breaks: editing the rule in one repo only.
**What it does:** `write_call<5>` on StartAttack's one call to the attack weight function
(`float W(Actor*, Actor*, BGSAttackData*)`): StartAttack AE 49170 0x8A28B0 / SE 48139 0x80C020 / 1.7.104 raw
0x8B7D60, W AE 50675 0x8DCD30 / SE 49748 0x845B30 / 1.7.104 raw 0x8F2830, site AE / 1.7.104 +0x28D, SE +0x2AE.
Rows `AttackSelect.StartAttack`, `AttackSelect.AttackWeight` (all three; 1.7.104 as `raw_rvas` because neither id is
in the MIT table) and `AttackSelect.Site.Weight` (1.6.1170 / 1.5.97 only; on 1.7.104 the E8 and its target are
proven by the in-code byte checks). The call goes to a 17-byte stub (`mov r9, r13|r12; jmp [rip+0]`) so `Thunk`
gets the roll's context (pool at ctx+0x18, count ctx+0x28, 0x30-byte entries, entry+0 = BGSAttackData*). `Thunk`:
the engine's W first; untouched unless W > 0, a winning `kIntent_AttackSelection` claim (`TryGetOwningClaimBasis`)
has a declaration (`g_decls`, published atomic shared_ptr), and the candidate's class (ATKD flags: bash bit 1,
power bit 2, left bit 3; one class per entry) is governed and in the ACTIVE deny (`denied` | Power over the
`powerShareMax` ceiling | Normal under the `powerShareMin` floor, the share over a full window of sampled starts).
The candidate must be found in the pool (else NOT denied, `poolMiss`, warn). `EvaluateRoll` runs ONCE per roll
(thread-local `t_roll`: same ctx, actor, handle, `now`, and a rising pool index = the same roll): it samples the
window, then marks each pool entry drawable by the engine's own tests (`EntryPassesEngineTests`: entry+0x24 > 0,
cooldown `now - [+0x28] > [+0x2C]` with `now` decoded from StartAttack's RIP-relative read; with stamina AV <= 0 a
bash or power entry is unable, the cost function is not called) and W > 0. EVERY Normal deny lifts for a roll with
no undenied drawable Power entry (marth 2026-11-09); the floor rule needs >= 1 undenied drawable entry, else the
roll stands (`floorStood`, per roll, warn). Then `facetattr::Decide` on CombatAction vs Engine
(`rankStood`); observe-only (`[AttackSelect] bObserveOnly` / `kAtkMix_ObserveOnly`, `wouldDeny`); else 0.0f.
`Install()` <- plugin.cpp kDataLoaded after `torchseat::Install`: VR / non-exact runtime / `bAttackSelect=0`
refuse; SeatVerified rows; then per runtime the E8 + target, the argument window, the pool-walk and count bytes
(they name the context register), the availability / cooldown / stamina test bytes; any mismatch refuses. The
channel's Engage and the heartbeat re-check the site (`SiteIntact`, a re-patch is logged once at error).
**Thread:** the combat AI thread running the actor's tree. Reads: the RCU snapshot, `g_decls`, the roll's context
in place, the actor's HighProcessData attackData (the engine's own read after a start), its ActorValueOwner
(CommonLib `AsActorValueOwner`, +0xB8 / SE +0xB0 as the engine's `lea`). Leaf mutexes `g_amx` (windows, counters)
and `g_wmx` (declarations, any-thread writers); nothing is called while either is held. Every throw keeps W.
**Depended-on-by:** nothing yet. MFO adoption (class update: Warrior power floor 0.4, Mercenary) is the next step,
with MFO's APMF_API.h mirror.
**What breaks if you change this:** answering anything but the engine's W or 0 (it would ADD weight: never);
denying an undeclared class; dropping the floor rule (a roll with nothing drawable left) or the stamina gate on
Normal denies (marth 2026-11-09); counting raw pool entries instead of drawable ones (review SEV-2 on 496243e);
breaking the per-roll cache key (a stale verdict across rolls); reading the pool without the candidate-found check (it is the only runtime proof that the
stub's register is the context); changing the stub register or any offset without re-reading THAT runtime's
StartAttack (SE keeps the context in r12 and the actor in r13); calling the follower lists here (off-main);
reading `now` through an id (fatal on 1.7.104: not in the table). Open: S-D5 (SCAR / Valhalla post-pick veto, not
built), DualWield unclassifiable, share misses exact repeats (DENY-COMPLETENESS-AUDIT row 18).
**Open review findings (read before editing):** `Docs/REVIEW-BACKLOG.md` APMF-B259 (Decide counted per candidate),
B260 (the active-deny line can be lost), B261 (stale declaration after an internal claim end), B262 (generator lists the
raw-placed 1.7.104 rows as not verified), B263 (no FlushInstructionCache). B258 resolved by the per-roll cache.

### `native/core/HandBlock.{h,cpp}` — the HAND-CLAIM BLOCK (2026-10-06, `fix/apmf-hand-claim-blocks-equip`)
**BOUND-BOW PLAN 1.3 (2026-12-15, NOT field run).** `DeclaredSetAnswer`: after the verdict refuses, the same client's cast product (live, or a grant while it is in either hand: `GetEquippedObject` R/L, the actor-local read the seat already makes) answers YES, never when `blacked`. `Ch15Refuses`: before "A competitor for a claimed hand", the same client's product -> `ADMIT (the product of the client's own cast claim 0x<spell> ...)`; another client's product is ranked with the cast claim's client as the source instead of the inside source. `HeldFor`'s own product rule is unchanged.
marth: "harbinger taking a hand for an action means other actions on that hand are blocked for the
duration". A hand held by a LIVE `kIntent_Cast` claim (driving, or a `kCastFlag_DenyHandOnly` floor;
`ControlMap::TryGetCastClaimForHand`, lapsed claims excluded) refuses every other weapon / shield /
torch equip into it. Spells/staves were already refused per hand at `core/EquipGate.cpp`; this closes
the weapon half (DENY-COMPLETENESS-AUDIT gap 10). Field origin: `_research/field-1006-heal-diagnosis.md`
cause 2 (a dagger equipped into the deny-only right hand 32 ms before the left heal was interrupted).
- **The 0x0F seat (this file).** `CheckShouldEquip` (slot 0x0F, `bool(CombatInventoryItem*,
  CombatController*)`, scalar return) on the four weapon-class item vtables Melee / Ranged / Shield /
  Torch AND the unarmed `OneHandedBlock` item (review F1: built over the unarmed weapon with slot
  kLeftHandEquip; its own 0x0F AE 0x819300 / SE 0x77EF60 / 1.7.104 0x82E1E0) (VerifiedAddresses rows
  `CombatInventoryItem*`, `SeatVerified` per vtable). CombatInventory's
  evaluate (AE 44899 / SE 43666) and pre-loop (AE 44868 / SE 43637) skip a candidate on NO, so the
  item never enters the equipment set and the EquipObject leaf (AE 48124) never gets it. Engine answer
  first; only YES turns to NO, for an item whose `equipsink::Categorize(item, itemSlot.equipSlot)` hand
  bits (2H / bow -> both; a one-hander by its own slot [at this seat EitherHand / null never
  arrives: AddItem splits a multi-parent slot into a RightHand item plus a LeftHand clone, APMF-B66 F10;
  the sink's Categorize still treats it as both]; shield / torch -> left) hit a held hand. Slot functions per build: Melee/Ranged/Shield `!IsFleeing` base AE 0x817FC0 /
  SE 0x77DC90 / 1.7.104 0x82CEA0; Torch OVERRIDES the slot, AE 0x819760 / SE 0x77F350 / 1.7.104
  0x82E640 (1.7.104 raw rows `AiCastSeats.kCheckShouldEquipBaseAE` / `HandBlock.Torch.CheckShouldEquip`,
  `HandBlock.OneHandedBlock.CheckShouldEquip`; the two HandBlock rows are proven through the committed
  `tools/verified_addresses/idmap-1.7.104-apmf.csv`, backlog APMF-B63, CLOSED 2026-10-06: superseded by ClickUp 86e3jwgvy). Line: `[handblock 0x0F] <actor>
  CheckShouldEquip <class> item=... competes=... -> NO (hand R held by a cast claim: R=... L=...)
  site=pre-loop|evaluate`, 1.5 s per (actor, item) and a global 100/s cap (dropped lines counted on
  the next one). `EngineAnswerFor` / `IsThunk` let the Ranged probe (chained OUTSIDE this seat) log
  `engine=` (the engine's own answer) and `handblock=` separately and name this thunk at install.
- **The sink step.** `core/EquipSink.cpp` verdict step 1a calls `HeldFor` (`AnyHandHeld` pre-gate for an
  actor with no ch.17 claim): `verdict=deny (hand R held by a cast claim)`, worker not called, enforced
  whatever `bEquipObserveOnly` says. INVARIANTS #17a(5) as amended.
- `[HandBlock] bHandClaimBlocksEquip` (default 1) switches both halves.
- **ch.17 at SELECTION (2026-10-13).** The same 0x0F thunk also answers NO for a candidate the actor's
  ch.17 declaration refuses (`DeclaredSetAnswer` -> `equipsink::DeclaredSetVerdict`, the candidate's own
  `itemSlot`), ranked by `facetattr::Decide` against `InsideSource(orig)`; observe-only logs and keeps YES.
  So the seat installs when `bHandClaimBlocksEquip=1` OR `[EquipAuthority] bEquipAuthority=1` (read
  directly: `handblock::Install` runs before `equipsink::Install`). Combat-only by nature; out of combat
  the equip sink alone refuses.
- **`SelectionDenied`: THE ch.17 ANSWER FOR AN ITEM ANOTHER SEAT OWNS (D1, 2026-12-22, NOT field run).** The staff's 15 item
  classes belong to `core/EquipGate.cpp`, which never asked the ch.17 declaration, so a denied staff was chosen, refused at the
  sink and chosen again every 2 s (field 12-22: 399 refusals, the follower stood still). Its registered thunk now calls this
  first. Same reader (`DeclaredSetAnswer`, `a_preEngine`), ranking (`a_below` = that vtable's displaced function), observe-only,
  product admission and `[equipauth 0x0F] ... CheckShouldEquip Staff ... -> NO` line. Asked BEFORE the engine, so it feeds
  neither the empty-hand watch nor `t_last`. Spell items leave on the form type. `[HandBlock] bStaffAsksEquipDeny` (1); Install
  says ON, or ABSENT with the count when EquipGate did not seat all 15 (`equipgate::StaffSeats`). **To add an item class to
  the deny:** call it first in the seat that owns the class's 0x0F, and set the row in `Docs/HOOK-SITE-COVERAGE.md` 1b
  (`tools/item_road_census.py` fails otherwise). What breaks: a second deny reader in EquipGate, or feeding the watch (a staff the
  engine would refuse anyway would hide or fake an empty hand). Open: APMF-B344 (scrolls), APMF-B345 (ammo).
- **ch.15 WEAPON ADMISSION (2026-10-20, `feat/apmf-weapon-admission`, ClickUp 86e394134).** After the hand
  block and BEFORE the ch.17 step (`AfterHandBlock` -> `Ch15Refuses` -> `DeclaredSetAnswer`), a winning
  `kIntent_Equipment` claim with `param.form = W` (`TryGetOwningClaimBasis`, lock-free) refuses a candidate
  whose `Categorize` hand bits hit a hand W holds and whose form is not W; W and a candidate for an unclaimed
  hand pass (logged ADMIT / UNTOUCHED). Hands (`ClaimedHands`): the worn object first (actor
  `GetEquippedObject` R/L == W: a one-hander holds the hand(s) it is worn in, 2H/bow/xbow both, shield/torch
  left), else the shape cached by `NoteEquipmentClaimForm` (called from `channels/Equipment.cpp` Engage +
  OnOwnerChanged on the game thread, the only `LookupByID`; one-hander not worn -> right); uncached and not
  worn -> no hand, nothing refused (logged). Ranked by `facetattr::Decide` with the ch.15 handle against
  `InsideSource(orig)`. Lines `[ch.15 0x0F]` (same 1.5 s / 100/s cadence); `NoteCh15Answer` warns once per
  (actor, hand, claim) when a claimed hand refused candidates and was never offered W for 5 s (the
  over-suppression signal). INI `[HandBlock] bEquipmentWeaponAdmission` (1) and `bEquipmentWeaponObserveOnly`
  (0); the seat also installs for this rule alone. No new seat, no new address row. Why not the weapon
  context nodes: DENY-COMPLETENESS-AUDIT row 15 (the swap is the "Equip weapon" leaf, AE 48124/48126, before
  the Melee/Ranged context, which wraps only the attacks). **What breaks:** reordering the steps changes which
  claim's refusal is logged; the cache is keyed by FORM (shape is static data), so a stale entry is harmless,
  but removing the Engage/OnOwnerChanged calls leaves an unworn W unresolved (rule silent, logged).
  **Stand-down (APMF-B177, 2026-10-20, `feat/apmf-weapon-standdown`):** before refusing a competitor, `ScanCarried`
  looks for W in `a_cc->inventory->inventoryItems[0..6]` (static_asserts: inventory +0x10, parentController +0x00,
  inventoryItems +0x08, BSTArray 0x18; same layout measured on 1.6.1170 / 1.5.97 / 1.7.104, file comment has the
  sites) -- ONLY at an `evaluate` site (`SiteName`), with a runtime `parentController == cc` cross-check; other sites
  reuse the last evaluate verdict for the same (claim, W) (`g_carry`, combat-thread leaf lock), none -> rule
  applies. Not carried -> return false (no refusal), one `STAND-DOWN` warn per claim; changes logged once.
  **What breaks:** scanning at the pre-loop (reached through un-traced function pointers 44866/44867) is unproven;
  keep it evaluate-only.
- **D2 (2026-10-12): ranked on the Equip facet.** The 0x0F NO stands only while the holding cast claim
  (`facetattr::CastClaimHandle`) outranks `InsideSource(orig)` (`facetattr::Decide`, Equip facet); else the
  engine's YES stands (`[handblock 0x0F] ... STANDS`, 5 s per actor). The sink step ranks the same way.
- **Spells-only floors (ABI v20, 2026-10-06, `fix/apmf-floor-spells-only`).** A floor carrying
  `kCastFlag_DenyHandOnly | kCastFlag_FloorSpellsOnly` holds its hand in `HeldFor` ONLY when the
  competing item is `SpellLike` (a spell, a scroll, or a staff via `TESObjectWEAP::IsStaff`), so a
  one-handed weapon / shield / torch in the floored hand passes both halves for it; a two-hander, a bow
  or a no-hand item (unarmed, EitherHand / null slot) still competes for BOTH hands (`Categorize`) and
  is refused while a driving claim holds the other hand (the field's bow 32 and Unarmed 22 refusals
  continue; correct by marth's rule). Field origin: Cicero's floored right
  hand refused his bow, swords and fists 119 times in 40 s. The spell side of the floor is NOT here
  and is unchanged (CastGate 0x0A, EquipGate 0x0F on the magic/staff items). A driving claim and a
  floor without the bit keep the full block. Lines say WHAT holds the hand: the 0x0F line's
  `R=` / `L=` are `HoldDesc` ("claim (spell 0x...)", "deny-only floor", "spells-only floor"), the sink
  verdict is `deny (hand R held by a cast claim | a deny-only floor | a spells-only floor: a staff)`.
- **What breaks:** (1) **Install order**: `plugin.cpp` calls `handblock::Install()` right after
  `equipgate::Install()` and BEFORE `aicastseats::Install()`, because the install REFUSES a class whose
  slot 0x0F does not hold this build's disassembled engine function (APMF-B36 F2: a deny must know what
  it wraps). Moving it after AiCastSeats' Ranged probe / Shield TASK2 would refuse Ranged/Shield
  whenever those probes are on. (2) The hand map is `equipsink::Categorize` -- never a second map (MAP
  EquipSink 8b). (3) The claim's own spell/proxy is never refused (`HeldFor`'s `a_item`); a client that
  ever drives a staff through a cast claim relies on that. Since 2026-12-08 (card 1dfcuabcr7c H2) neither is the claim's
  PRODUCT, `equipgate::IsClaimProduct(spell, a_item)` (the exact weapon a Bound Weapon effect of the claimed spell conjures;
  line `[handblock] ... is the product of the claim's own spell ...`, once per actor and item), on all four callers
  (0x0F, the sink, the D3 lift, the substrate restore). **To add a product kind: `ReadProducts` in EquipGate.cpp.**
  The same thunk calls `equipgate::AskRebuildForItemlessClaim` (H1) at evaluate sites, after `orig()` and BEFORE the
  `!engine` return; Install warns `[ch.8b rebuild] ... ABSENT` when the seat (or its Melee vtable) cannot carry it.
  (4) Thread: combat thread at 0x0F, any thread
  at the sink; RCU reads and member reads only, no form lookup here (the product reader's one lookup per spell per
  load lives in EquipGate.cpp, outside every APMF lock). (5) Torch's literal differs from the
  base; a new build needs both columns. (6) The script / console / player-menu exemptions stay above
  the sink step (a quest script or the player can still arm a held hand). (7) `SpellLike` is the ONE
  definition of "spell-like" for the spells-only floor at both halves; a staff MUST stay spell-like
  (it starts a spell in the hand, which is what the floor exists to stop). `AnyHandHeld` asks with
  `a_spellLike = true` because it is only the sink's pre-gate. (8) The sink's verdict texts are
  stored as POINTERS by `castobserve::NoteEquip`: literals only. Open backlog: APMF-B67 (spells-only
  floor review: CHANGELOG heading, `MinReleaseForAbi` text, INVARIANTS #14b stale bullet, mixed-hold
  sink label).

### `native/core/CastObserve.{h,cpp}` — passive cast observation, `[castobs]`
The 0xAD-era observe-and-replicate probe (CASTER state transitions every 100 ms, the per-actor anim sink
that also feeds `castertypecensus::NoteAnimEvent`), plus, since 2026-10-06, two always-on, rate-limited
diagnosis lines for WATCHED actors (a live `kIntent_Cast` claim, refreshed every 100 ms, at most 16):
- `[castobs] INTERRUPT-ATTRIB`: on an `InterruptCast` anim tag, printed on the game thread at the next
  frame: each hand's claim (spell / proxy / deny-only), each hand's and the instant caster's MagicCaster
  state + spell, whether a CombatController exists, the behaviour-tree leaves entered in the last 1 s,
  the CombatMagicCasters built / fired in the last 1 s, CheckCast NOs in the last 500 ms (engine or
  Harbinger, with the reason) and the governed equips in the last 100 ms (path + sink verdict).
- `[castobs] CHANNEL-END`: for a claim whose driven form is a concentration cast, the claimed hand's
  caster is read every frame; when it returns to 0 after running (state >= 4 holding the driven form):
  the state transitions with ms offsets, seat 0x07 STOP reasons, CheckCast NOs on that hand, cast anim
  tags, the behaviour-tree leaves entered in the last 1 s (the same ring INTERRUPT-ATTRIB prints,
  added 2026-10-06 `fix/apmf-floor-spells-only`), whether the claim still stood, magicka %,
  Harbinger's stored own-LoS reading, and "engine LoS re-check: not seated" (that engine check has no
  seat; it is not guessed). The CALLER of the InterruptCast / NotifyStopCast that ended the channel is
  NOT printed: this line is a per-frame poll of caster state and InterruptCast reaches Harbinger only as
  an anim-graph output event, so no frame of that call is ever on the stack here; naming it needs a new
  seat on `MagicCaster::InterruptCast`, which has not been built.
Recorders (`NoteEquip` / `NoteLeafAct` / `NoteCaster` / `NoteCheckCast` / `NoteStopCast`, any thread,
leaf lock, no engine call) are fed by one line each in `core/EquipSink.cpp`, `core/ActionGate.cpp`
`ActThunk`, `core/CasterTypeCensus.cpp` `Observe`, `core/CastGate.cpp` (engine NO and Harbinger deny) and
`core/CastSeats.cpp` seat 0x07. The sink, `NoteCaster`, `NoteLeafAct` and the top of `Poll` also feed `core/CarrierProbe` (P2 / P3,
no-ops with `[Probe] bCarrierProbe=0`).
- **What breaks:** the recorders must stay observe-only and lock-leaf (never log or call the engine
  under `g_recMx`); string arguments are stored as pointers, so they must stay literals. The sink never
  reads the actor off its thread: the attribution is formatted on the game thread. The leaf-name map
  resolves ch.7's VariantIDs only on the three supported builds (an id miss is fatal in the fork).

### `native/core/NonAliasProbe.{h,cpp}` — OBSERVE-ONLY 0xDF hook + 0x49 assist + RTTI dumper
Docs/PROBE-NONALIAS-PACKAGE.md's runtime probe: does `Actor::CheckForCurrentAliasPackage`
(0x49, `core/PackageGate.cpp`'s existing hook) fire for a NON-alias package actor (Cicero,
`0009BE51`) at all, and does `Actor::PutCreatedPackage` (0xDF, RTTI-verified via
`core/Allowance.h::InstallOnVtables` on `VTABLE_Character[0]`) ever carry that same package?
Pure logging, chained to the original unconditionally, no decision/denial (INVARIANTS #17).
**`[Probe.NonAlias] EnableObserveLog`** (INI, default 0/OFF, read once at `Install()`)
is the switch for the 0x49/0xDF observe log; `core/PackageGate.cpp`'s thunk checks
`IsEnabled()`/`RateLimitOK()` from here to add its own line on the same switch. The
`0x45` NumLock toggle and the `0x46` ScrollLock one-shot vtable/RTTI dump
(module-relative RVAs + best-effort RTTI type name, mirroring `Allowance.cpp`'s
`DerivesFrom` walk, of the crosshair-aimed actor — the reusable "find sites ourselves"
tool) still exist but are **unreachable unless the keyboard test surface is armed**
(`[Input] EnableTestSurface=1`, default OFF — see `core/Input.{h,cpp}`).
- **What breaks:** THROWAWAY/instrumentation-only, same class as `native/core/
  NativeBitProbe.{h,cpp}` (which is itself gated by `[Probe.NativeBit] Enable`, default
  0, because it MUTATES live actor flags) — not wired to any client. Never re-arm either
  probe by default: CLAUDE.md's rule is passive, config-gated, OFF. Never touch
  alias/run-once state (#3a).
  0xDF is a 1.6.1170-pinned raw index (Docs/PROBE-NONALIAS-PACKAGE.md §2) — no named
  CommonLib binding exists to prefer over it today. CONFIRMED on 1.5.97 (table
  2026-09-15, `VTABLE_Character` row): 298-slot `Character` vtable on 1.6.1170, 1.5.97
  and 1.7.104, slot 0xDF the same 12-callee function id-for-id on SE. G1 (2026-10-04):
  the 0xDF hook is now exact-version gated anyway (`allowance::RuntimeSupported()`);
  F2b (2026-10-05) reopened it on 1.7.104 (slot 0xDF `0x691590`, identical). The INI
  switch and the 0x49 assist are not gated.

### `native/channels/*.cpp` — one module per facet (FULL documented catalog)
Each: a `Channel` subclass + `APMF_REGISTER_CHANNEL`, per-NPC `Engage`/`Release`.
The first release shipped the documented catalog of 13 channels as a baseline
benchmark; the table below is the CURRENT set — 26 files, 26 rows (plus `AnchorGuard.{h,cpp}`, 2026-10-19, NOT a channel and registers nothing: the combat substrate's anchor-leak guard, documented in the ch.22 and ch.27 rows (H1, 2026-11-16: its `StopAndRepick` queues the ranked StopCombat and makes the re-pick the completion; its RemoveTarget goes through the substrate's group-write-locked `RemoveAnchorFromGroup`); plus `SubstrateBark.{h,cpp}` and `SubstrateAggressor.{h,cpp}`, 2026-10-20 (round R5), NOT channels: the substrate's bark deny and aggressor-bit clear, their own ch.27 rows; plus `SubstrateEquip.{h,cpp}`, 2026-10-19, NOT a channel: the substrate's spell-equip path, its own ch.27 row; the combat substrate `CombatSubstrate` added 2026-10-13 (ABI v23, slice S2a); ch.26 `EquipPreference` added 2026-10-12 (ABI v22); ch.25 `CastGuard` added 2026-10-12 (ABI v21); ch.24 `CombatApproach` added 2026-10-05 (ABI v19); ch.23 `PursuitLeash` added 2026-09-25 (ABI v16); ch.22 `CombatReentryDeny`, ch.21 `CombatEntry` and ch.20 `TargetPin` added 2026-09-25; ch.7 **2026-11-11 (Q92, `feat/h3-disengage`): `AnchorGuard.cpp` also refuses a HELD holder's group join into a non-substrate group (the engine's group MERGE, AE `0x6B6D78 -> 0x83D2C0 -> 0x804A80`; `bSubstrateHolderJoinGuard`) and its sweep keeps a clean-controller history (`g_clean`) so a GENUINE fighter is never StopCombat'ed: the held holder in his group drops instead (`combatsubstrate::DropForGenuineFight`, drop reason `kWhyMerged`). What breaks: making `Treat` call `StopAndRepick` without the `genuine` test ends a real fight again (the 2026-11-11 field defect); refusing a REAL holder's join strands it outside its own fight; `kWhyName` is indexed by the drop reason (5 entries).**
`CombatAction` and ch.9 `OfferPackage` were missing from it until 2026-09-07; ch.17
`EquipAuthority` added 2026-09-15; ch.19 `Travel` added 2026-09-22 — ch.18 is RESERVED
for an attack-selection design that is NOT YET ON MAIN, so the intent numbers skip it). Each `ServesIntent()` maps to an `APMF_API::Intent`. Test keys in
parentheses.

| File | Ch | Facet | Gate / mechanism | Kind |
|------|----|-------|------|-----------|
| `MovementDeny.cpp` | 1 | movement FULL block (Num1) | `KeepOffsetFromActor(self)` + `SetDontMove(true)` (both Address-Library bound) | source-block |
| `Speed.cpp` | 1a | gait/speed (Num7) | `kSpeedMult` AV (arbitrary factor, default x0.5) | source-block |
| `Stance.cpp` (+ `Stance.h`: the SOURCE WRITE, see below the table; two PASSIVE probes, 2026-11-15: `LogAtSave` in `kSaveGame`, `LogAfterLoad` on the first pump after a load and 5 s later, measuring whether a graph crouch survives a load unowned; they send nothing) | 3 | sneak/crouch (Num9) | the two inputs of the engine's sneak reconciler (`[Stance] bSneakSourceWrite=1`); fallback `NotifyAnimationGraph("SneakStart/Stop")` | source write; fallback: one-shot promote; Release confirms graph var `IsSneaking` and re-sends SneakStop (<=10, 200 ms apart, via mainthread::Post) |
| `WeaponDraw.cpp` | 4 | draw/sheathe (Num5) | `DrawWeaponMagicHands(bool)` | one-shot (sticky) |
| `Headtrack.cpp` | 5 | look-at (Num3) | `AIProcess::SetHeadtrackTarget` (own point slot) | **known-incomplete block (Tick re-assert; loses to a package-locked follower)** |
| `CombatTarget.cpp` | 6 | combat-target CLAIM (Num-) | **ARBITRATION-ONLY** — records the owner; makes NO engine combat call (no `StartCombat`, no `currentCombatTarget` write). The CLIENT commands the target. Release relinquishes | arbitration-only (#0); client executes |
| `CastingSelect.cpp` | 8 | casting CLAIM (Num4) | Log-only + a REAL allowance one layer down: `core/CastGate.cpp` (T2c CheckCast) + `core/EquipGate.cpp` (T2a CheckShouldEquip) deny any spell/item that isn't the claimed `param.form`. Makes NO engine write. The `+ACT` drive opt-in it briefly carried is RETIRED (`ival`/`target`/`pos` accepted-and-ignored, bits stay RESERVED in the byte-frozen ABI) — for a cast APMF should MAKE happen, use `kIntent_Cast` (ch.8b) | claim + T2 enforcement; client's own AI executes |
| `CastCompose.cpp` | 8b | cast EXECUTION claim (`RequestCast`, ABI v5) | Log-only. (The delivery-flip proxy is ref-counted per claim and given back by `core/ControlMap.cpp`'s claim-removal paths, one `mainthread::Post` hop after the removal publishes — INVARIANTS #20.) The claim's real effect is the FIVE ENGINE SEATS (`core/CastSeats.cpp` 0x06/0x07/0x0A/0x0D + `core/EquipGate.cpp` 0x0F) — the NPC's own AI performs the cast | claim + seat answers; the ENGINE executes |
| `Dialogue.cpp` | 10 | dialogue (Num6) | `PauseCurrentDialogue()` | one-shot |
| `Attribute.cpp` | 11 | disposition (Num2) | 4 AVs: aggression/confidence/assistance/morality | source-block |
| `Idle.cpp` (+ `Idle.h`) | 12 | idle/anim (Num+) | v1: `NotifyAnimationGraph("IdleForceDefaultState")`. v2 (ABI v17, `param.form` != 0): `AIProcess::PlayIdle(actor, idle, target)` posted past Publish + re-validated (`Play`), ends the claim on a refusal / owner death (`EndClaim`, `apmf::idle::Poll` from `Arbiter::OncePerFrame`), per-actor anim sink records `IdleStop` = not held; `Release` sends `IdleForceDefaultState` only when held. Gate `apmf::idle::Install` (kDataLoaded, SeatVerified `Idle.AIProcess.SetupSpecialIdle`); sync refusal in `ControlMap::EnqueueRequest`; `ResetAll` at kPreLoadGame / revert (`plugin.cpp`). **What breaks:** never call PlayIdle for an actor with no process or no high process data (the engine returns false on a null high; keep the named check); never re-play on a timer or when the idle ends (#0 (c): one call per declaration); never send IdleForceDefaultState at Release for an idle whose graph raised IdleStop (it would pop an actor out of whatever it is doing now); never drop the sit/sleep != kNormal guard in `ResetIfHeld` (shared by Release and a form-0 owner change; review F1: a false "held" must not eject an actor from furniture); keep `[Idle] bIdleV2` feeding `g_notInstalledReason` (review F2); never make an engine call from the anim sink (it runs on the graph-update thread; plain values under `g_obsMx` only); never EnqueueRelease from inside Drain; keep v1 (`param.form` 0) byte-for-byte: no gate, no Release action. **Entry confirmation (fix/apmf-idle-confirm):** an accepted play counts as PLAYED only when the actor's graph raises one of the idle's own ENTRY events (destination enterNotify + nested start-state enter; source exitNotify only when no enter event exists), resolved per play by `ResolveEntry` / `EntryWalk`, a read-only walk of the behaviour TEMPLATES (vtables BShkbAnimationGraph / hkbBehaviorGraph / hkbStateMachine self-checked, every other Havok object identified by its RTTI name before a member is read; Havok 2010 x64 in-place offsets documented in the file header). None in 3000 ms of WORLD time (+30 frames; `g_worldMs`, Poll-to-Poll gaps clamped to 100 ms) = ANIMATION NOT CONFIRMED and `EndClaim`; NO TRANSITION (only after a COMPLETE walk) = `EndClaim`; otherwise UNCONFIRMABLE (claim kept, legacy held rule). `[Idle] bIdleConfirm` (default 1) is the kill switch. **What breaks:** never count ANY graph event as confirmation again (the 2026-09-28 lockpick); never answer NO TRANSITION from a walk with a blind spot (unknown class, unlinked reference, out-of-range event id, unresolved target, wrong-class object, unwalked graph -- `EntryInfo::Blind`); an out-of-range event id makes the play UNCONFIRMABLE (id space broken), never judged; never read a Havok member before the object's class is identified; never time the window on wall clock (a menu pause would end live claims); an IdleStop before any entry event is not the idle's end; an entry event other transitions raise too is logged WEAK evidence (IdleOffsetStop: ~105 others). Open findings: `Docs/REVIEW-BACKLOG.md` APMF-B34 (round 1) and APMF-B35 (round 2; R2-4 SEV-3 OPEN: WEAK is a label only, a false CONFIRMED on a shared entry event keeps the claim live). **Idle state (ABI v24, feat/apmf-idle-state):** a per-HANDLE record table `g_states` behind the LEAF mutex `g_stateMx` (nothing acquired under it, no engine call under it). Pending from the client's thread (`NoteFiled` after `RequestEx`, insert-only; `NoteRepoint` before `EnqueueRepoint`; `NoteReleased`); game-thread transitions: `Play` learns the claim's handle with `TryGetOwningClaimBasis`, marks the previous handle `Superseded`, `StateBegin`, then NotPlayed / Refused / NoTransition / Unconfirmable (code from `EntryInfo::unreadableWhy` / `Entry::unconfWhy`) / Accepted; `Poll` sets Confirmed / ConfirmedWeak (judged on the RAW fresh `Obs::enterTag`) and NotConfirmed; `Arm` carries only for the SAME handle and idle (`Obs::handle`, raw `carriedEvent`, `entered` stays false so a fresh entry still counts): the play reads `Carried` (10), a fresh entry upgrades it only inside the window (before the verdict line; after it an entry is not this play's evidence, R2-1), an IdleStop sets `kIdleInfo_CarryEnded` (`Entry::carriedOpen` keeps Poll watching), and a carry never ends the claim, as before (review idle-state F1/F2); `EndClaim(cause)` / `Release` / form-0 `OnOwnerChanged` set `endCause` (the first FINAL cause wins, Superseded is not final). Records stay while `IsClaimLive`, a not-live record with no final cause (None / Superseded) is stamped `kIdleEnd_Gone` after `kStateGoneFloorMs` (1000) and its grace restarts (F3), then `kStateGraceMs` (10000) of WORLD time from the last change (`g_worldMsPub`, the atomic mirror of `g_worldMs`); `PruneStates` runs from Poll every 250 ms before the `g_count` pre-gate with `IsClaimLive` OUTSIDE the lock; cap 1024 (oldest ended first). `ResetAll` clears it. **What breaks:** never take another lock or call the engine under `g_stateMx`; never move `NoteRepoint` after the enqueue (a fast drain + play would be overwritten back to Pending); never let `NoteFiled` overwrite (the game thread may have played first); never time the grace on wall clock (a paused client would lose the terminal state); never carry an entry across handles or report a carry as Confirmed (F1); never judge evidence from a log string (F2); open findings APMF-B102 / APMF-B103; a StateUpdate must carry the play's `gen` (a late Poll verdict for an older play must not land on a newer one). | one-shot promote (#0c) |
| `ShoutPower.cpp` | 14 | shout/power select (Num*) | **ARBITRATION-ONLY** — records the voice-slot owner and the chosen shout in `param.form`; makes NO engine write. It previously called `ActorEquipManager::EquipShout` directly (the #0 anti-pattern ch.6/ch.8 were fixed for); the CLIENT issues its own `EquipShout`. `Release` has nothing to undo (corrected 2026-09-07) | arbitration-only (#0); client executes |
| `CombatAction.cpp` | 7 | combat-action category deny (NumpadEnter) | Arbitration + claim lifecycle only; the deny is `core/ActionGate.cpp`'s T1 paired act()/pop() on the 70 combat behavior-tree leaves, for the categories named in `param.ival` (`kCombatActionCat_Offense` today). The test key carries no category, so a test claim denies nothing | claim + T1 enforcement |
| `OfferPackage.cpp` | 9 | package-procedure activity (NumpadSlash) | Arbitration + claim lifecycle + the `EvaluatePackage(true,false)` nudge, `mainthread::Post`ed so it lands PAST the claim's publish; the redirect itself is `core/PackageGate.cpp`'s T3 0x49 hook returning the claim's `param.form`. The test key carries no package, so a test claim offers nothing | claim + T3 enforcement; the ENGINE runs the package natively |
| `Equipment.cpp` | 15 | equip/unequip (Num.) | `GetEquippedObject` + `UnequipObject`/`EquipObject` (melee-vs-ranged lever) | source-block |
| `Detection.cpp` | 16 | stealth (Num8) | `kMovementNoiseMult` + `kDetectLifeRange` AVs | source-block |
| `EquipAuthority.cpp` | 17 | ENGINE-EQUIP facet, WHOLE by default, SCOPED by category from ABI v9 (`kIntent_EquipAuthority`, ABI v7/v8/v9; no test key) | Arbitration + claim lifecycle (standing, no TTL) + the ONE #17a-licensed equip: on every applied `SetEquipSet`/`SetEquipSetEx` for the owning claim (and on a win/repoint, and on a CHANGED `SetEquipScope`) it POSTS one `mainthread` hop that lands after `Publish()` and equips each declared item the actor is not wearing via `ActorEquipManager::EquipObject` (queued, not forced, count from `equipsink::EquipCountFor`; v8: with the declared hand's `BGSEquipSlot` 0x13F42/0x13F43 by `LookupByID`, "worn" = in THAT hand, same form allowed once per hand) inside `equipsink::ApmfEquipScope`; skips a declared non-governed form type (ARMO/WEAP/AMMO/LIGH only); v9: skips (counts `skipped-unowned`/`skipped-denied`, names once per actor+set signature) any entry whose `equipsink::Categorize(obj, declaredHandEQUP)` bits are not ALL owned or ANY denied — never equips or evicts into an unowned category; since 2026-10-13 the pass UNEQUIPS (`UnequipDenied`, `ActorEquipManager::UnequipObject`, queued, held 3 s per (form, hand)) every worn item whose category the claim DENIES (`DeclaredSetVerdict().blacked`; `would-unequip` under observe-only), also with no declared set; nothing else is unequipped; no re-assert (every declaration walks the inventory; an item APMF already queued is held 3 s from its issue before it is queued again, per (form, hand, uid)); ABI v25: an entry with a uid equips THAT copy (the inventory extra list whose `ExtraUniqueID` matches, passed as `EquipObject`'s extra), "worn" = that list carries `ExtraWorn` (Default/Right) / `ExtraWornLeft` (Default/Left), a copy not carried is `instance-missing`, one worn in the other hand `instance-other-hand` (EquipObject ignores a worn list), never another copy; uid entries do not count toward the per-hand copy count. The deny is `core/EquipSink.cpp`'s call-site seat. `Release` relinquishes (nothing to undo). Refuses `kEquipAuth_DenyUnequip` (reserved). Review findings APMF-B5, B6, B8, B9, B11, B12 in `Docs/REVIEW-BACKLOG.md` are CLOSED (APMF-B7 REOPENED, stays LIVE) 2026-10-06 (superseded by ClickUp 86e3jwmk7, the weighting rework retires the declaration road) | claim + #17a seat; APMF equips the DECLARED set, the ENGINE keeps its hands off |
| `Travel.cpp` | 19 | WALK this actor to a destination — an object REFERENCE (arrival = distance <= radius) or a CELL (arrival = parent-cell identity; the radius is not consulted) — (`kIntent_Travel`, ABI v10; no test key — the crosshair surface can name only ONE ref and ch.19 needs an actor AND a destination, so a hotkey would mean APMF inventing intent) | **ADDS NO SEAT; CLAIMS NO OTHER INTENT.** One `mainthread::Post` hop past `Drain`'s `Publish`, it files ONE internal ch.9 `kIntent_OfferPackage` claim naming an APMF-OWNED Travel package from `Data/APMF.esl`, whose `Place to Travel` Location input `core/PackageData.cpp` points at the destination. TWO kinds, chosen by the FormID's own record type: an object REFERENCE (`kNearReference`, a 4-byte handle -- `SetTravelTarget`) or a CELL (`kInCell`, an 8-byte form POINTER -- `SetTravelCell`). The two write DIFFERENT members of the same 8-byte union, which is why they are separate functions with separate types; both member choices were read off the engine's own locType switch on both unpacked images. Every other locType is REFUSED -- see `Docs/DENY-COMPLETENESS-AUDIT.md` row 19 (h). A world POSITION is REFUSED unless the claim sets `kTravel_ToPosition` (ABI v11), in which case APMF places its own XMarker and runs a REFERENCE leg to it (see What breaks (7)). That offer is travel's IMPLEMENTATION, not a composed client intent; it is filed at the CLIENT's basis (read back through `ControlMap::TryGetOwningClaimBasis`) and RE-FILED — request-new-then-release-old, in one `Drain` — when the winner's basis moves, because a claim's basis is immutable. **A CELL leg HOLDS after arrival (2026-10-20, marth: "mfo claims need to hold for the duration of the mfo event"; field: Markarth inn doors):** `Poll` sees parent cell == destination and calls `HoldAtCell` (records `kLeg_Arrived`, keeps the ch.9 offer and slot, `legLive` stays true, `Leg::held`); a held leg is ended only by the actor's death / loss, the cell ceasing to resolve, a refused re-point, or the client's Release, and a Repoint of a held leg, or of a LIVE leg to a DIFFERENT destination (`Leg::destChanged`, 2026-10-21), runs on a FRESH slot (`ComposeLeg`'s fresh-slot branch: `StartLeg` first, then `DropOfferAndFreeSlot` of the old offer; a same-destination Repoint stays in place). A passive `OnPackageEnd` sink (`PackageEndSink`, all three builds) feeds the `DONE-WHILE-WALKING` log and the STUCK wording. An UNLOADED living actor whose handle resolves is NOT `kLeg_ActorGone` on any leg (the `Is3DLoaded` end is gone; arrival is decided from the parent cell; BLOCKED and gait reads are skipped while unloaded; the stuck net still runs). The leg is otherwise ENDED (offer released, package slot freed) by the per-frame monitor `travel::Poll()` on `Arbiter::OncePerFrame` on ARRIVAL at a REFERENCE (distance), on `Actor::IsInCombat() && !combatsubstrate::Suppressing(id)` (a HELD substrate is not a fight, 2026-10-19; one `[travel] ... substrate-held, not combat` line per leg; `Travel.cpp` `Poll`, the only raw `IsInCombat` site in the file; open: APMF-B129, a re-pointed leg does not re-log), or on the destination being gone — plus a 120 s STUCK safety net that logs a failure and retries nothing. **BLOCKED and STUCK ends KEEP the offer and slot while the claim stands (`HoldAfterFailure`, 2026-10-26), and a ref leg the engine ends DONE outside the radius is re-issued on a fresh slot up to 3 times (`RestartAfterDone`), What breaks (6c).** **No LOS test, no detection test, no `StartCombat`, no 0xE4 PIN, so INVARIANTS #0 is untouched.** 8 concurrent legs; a 9th is refused and logged. Ships OBSERVE-ONLY | one internal ch.9 offer; the ENGINE runs the package natively |
| `TargetPin.cpp` (+ `TargetPin.h`) | 20 | PIN this actor's combat target (`kIntent_TargetPin`, ABI v13; no test key -- the crosshair surface names one ref and a pin needs an actor AND a target) | **SOURCE DENY:** write_vfunc slot 6 (`SelectTarget`) on `VTABLE_CombatTargetSelectorStandard` and `...Fixed`, chaining; the answer is replaced with the winning claim's target only when the engine answered non-zero and the target is in `combatGroup->targets` (group read lock) and not `kTargetLost`. `targetpin::Poll()` on `Arbiter::OncePerFrame` ENDS the claim (EnqueueRelease, reason logged) when the target is dead / disabled / unloaded / unresolvable or the owner dies; **HELD ENGAGEMENT (2026-10-12, marth: "once an engagement is called in harbinger its move-to, it cannot be lost", INVARIANTS #0 (i)): with the knowledge seats installed, a group entry flagged kTargetLost no longer ends the pin -- the seat declines that update (`TargetPin.cpp:322`); DEGRADED (seats not installed, or `[EngagementHold] bEngagementHold=0`) the old end-on-lost applies (review F-4); in every config a target that WAS a group target and is not any more ends the pin (`kReasonAbsent` `:172`, trusted by Poll like "lost"); Apply / Release / ResetAll register the pin with `combatentry::hold::SetPin/ClearPin`; `targetpin::EndHeld` (`:1123`) is the hold watchdog's end path; open items APMF-B83, APMF-B84**. Character slot 0xE4 = the HARBINGER 1a LAYERS: layer 0 installed at APMF's own SKSEPluginLoad (`targetpin::InstallLayer0`, plugin.cpp, right after `sources::Init`) so later 0xE4 hooks land above it, and a new layer directly above EVERY foreign hook the census finds (`RehookOnTop`, up to 7, census at kPostLoad / kPostPostLoad / kInputLoaded / kDataLoaded / load / 60 s). Each segment is PROVEN single-module (segment 0: layer 0 displaced the engine's own function; segment i: layer i-1 was called from inside the module layer i wraps) or it is a loud ATTRIBUTION DEFECT (allowed + alerted, never enforced). An OVERWRITTEN after the seat answered is attributed to the proven writer of each segment; when the pin claim's priority ([Target]) is strictly higher than every writer's the pin is RESTORED at the outermost layer through the engine's own `CombatController::SetTarget` (AE 33235 / SE 32488 / 1.7.104 raw 0x5614A0, verified rows) plus a plain store of `previousTargetHandle`'s pre-update value (`captured <src> overruled`), else `captured <src> stands`; `Install()` (kDataLoaded, selectors) refuses the pin when layer 0 did not install; an unverified SetTarget = capture without restore. INVARIANTS #0 (f) condition 4 AMENDED 2026-10-11. Open: REVIEW-BACKLOG APMF-B69. Per-actor handle map (`shared_mutex`) filled on the game thread; `ResetAll` at revert + kPreLoadGame. All three seats verified before any is written. ABI v18 `kTargetPin_OwnLineOfSight` (param.ival bit 0): after the lost / absent checks, the pin PAUSES (declines, `notInSight` counted, `[ch.20] ... PAUSED` rate-limited) unless `sightline::Read(actor, target)` is a fresh VISIBLE; refused at the request when the line-of-sight service is not armed, and a Repoint that adds it then is refused too (`ControlMap::ApplyRepoint`, whole Repoint dropped). Open review item APMF-B51 (a) (pin cold start). **What breaks:** the raw selector offset +0x10 is guarded only by the per-call vtable-identity test -- never read it without that test; the only after-the-update write is the Harbinger 1a RESTORE (marth Q1), and it runs ONLY when the seat ANSWERED with the pin this update and a NAMED writer is outranked -- never on a SOURCE SEAT MISS and never against an unattributed writer (that would mask a miss, principle 7); every restore is logged; open review items `Docs/REVIEW-BACKLOG.md` APMF-B26 (cross-thread StopCombat: Harbinger's OWN StopCombats CLOSED 2026-11-16 by `core/CombatOps.h`: since v0.20.5 the ENGINE runs them from its task queue, and this file's outermost layer `E4Outer` only brackets the P0 counter (0.20.4 drained them there, on the combat job, and hung: INVARIANTS #4a); a script / kill StopCombat on another thread stays the engine's own exposure), APMF-B28, APMF-B29 (APMF-B27, MFO hook order, CLOSED 2026-10-06: MFO retired its own write on the pin route). `INVARIANTS #0 (f)` **R5 (2026-10-20):** layer 0's thunk (`UpdateCombatObserver::thunk`) first calls `substratebark::BeforeUpdateCombat(a_this)` (the combat substrate's bark deny: one relaxed load while nothing is pending), and `Layer0Installed()` tells the bark deny the seat is in place; never move that call below `LayerBody` (it must precede the engine's update). | source-block (DENY) |
| `CombatEntry.cpp` (+ `CombatEntry.h`) | 21 | ENTER COMBAT against a named target (`kIntent_CombatEntry`, ABI v14; no test key -- it needs an actor AND a target) | **H1 (2026-11-16):** the held engagement's `StopCombatRanked` decides the rank on main and POSTS the StopCombat to the engine's task queue (`core/CombatOps.h`, v0.20.5: the engine runs it; 0.20.4 ran it on the actor's own combat update and hung); it returns "combat END QUEUED (...)" (inline in a save: "combat ENDED (...)"), refuses "NOT queued again" while one is pending, and takes an `after` completion (the caller's package re-pick, run once the stop ran); `StopCombatAvailable()` includes `combatops::Available()`. The old "combat jobs believed quiescent at the player seat" note was wrong (the graph is kicked before the player update). | **ONE ENGINE CALL, NO SEAT:** `Engage` / `OnOwnerChanged` resolve the target on the game thread and `mainthread::Post` ONE task that re-validates the published claim and calls `actor->StartCombat(target, nullptr)` (fork binding, `RELOCATION_ID(37608, 38561)`, 3-arg form verified on both images). Gates in the task: actor loaded, alive, `currentProcess != null` (StartCombat dereferences it unchecked), target loaded / enabled / alive. Release calls NO StopCombat. NEVER live and inert: `EndClaim` (from Pump / Poll, never inside Drain) releases the claim on an engine refusal, an entry that cannot be attempted, "combat ended" (controller POINTER null after a successful entry), owner dead, target dead / disabled / unloaded / unresolvable. Per-actor map touched on the main seat only (no lock); `ResetAll` at revert + kPreLoadGame. Passive rate-limited entry log (entered / group member on a new fight / whether a ch.20 claim names the target). **What breaks:** never call StartCombat with two arguments (garbage R8 = the ch.6 CTD) or for an actor with no process; never re-enter on a timer or when the engine ends combat (that is SUSTAINING a decision, #0); never add a StopCombat on release (an undo, #0 (g) condition 4); never dereference the controller or group here (use the pointer; `IsInCombat` reads [cc+0x43]) -- APMF-B26 (`Docs/REVIEW-BACKLOG.md`); never EnqueueRelease from inside Drain; keep `engineGaveUp` across Apply (a rival claim naming the same target must not re-enter after "combat ended" / "engine refused", #0 (g) condition 3). Open review items: APMF-B26, APMF-B30 (StopCombat+StartCombat inside one Poll window), APMF-B31 (brief 3D loss ends the claim). `INVARIANTS #0 (g)`. **THE HELD ENGAGEMENT (2026-10-12, `CombatEntry.cpp:518`, `namespace apmf::combatentry::hold`, INVARIANTS #0 (i)) lives in this file too:** the hold map (actor -> ch.21 entry target + range, ch.20 pin target, the holder's own handle; `shared_mutex`, written by ch.20/ch.21 Apply/Release/ResetAll on the game thread); the two KNOWLEDGE seats `DetectThunk<0/1>` (`:717`, own `SKSE::Trampoline` write_call<5> post-call at `CombatGroup::UpdateTargetDetection`'s two call sites, rows `EngagementHold.*`, exact 1.6.1170 / 1.5.97, on 1.7.104 the raw rows `EngagementHold.*.1_7_104` (`k17UpdateTargetDetection` 0x819EF0, sites 0x818025 / 0x821E23, 2026-10-20; the StopCombat 0xE5 path opens there too); the verified function is stored as the original BEFORE the patch) that, after ANY member's event in a group where a member holds the target (review F-1: the entry is the group's), un-lose it the engine's own way (+0x90 = max(+0x90,+0x94)) and write its real last-known location (the holder-in-this-group test walks EVERY hold naming the target, after the engine's call, no cap -- taunt audit 2026-10-12: holders of one target can sit in two groups); `hold::Poll` (`:1241`, Arbiter, 250 ms) = per-hold `[hold]` telemetry every 5 s, the WINDOWED no-progress watchdog (suspended while the target `IsFlying()`: samples restart each poll; `Track::targetFlying`, 2026-10-18) and the arrived-not-fighting watchdog (`kNoProgressMs` `:848`; only attacks / casts on the HELD target count), marth's RANGE RULE (ch.21 `param.fval` = the client's engage range; out of range and not hostile, no debounce -> `DropNotEngaged` (`:1047`): both claims released + `StopCombatRanked` (`:991`, Character slot 0xE5, ranked, not while another group target attacks the party) + every internal effect cleared in the same pass), the drives (bleed-out, search-elsewhere: a ch.24 internal bound; released loudly when not carried); **NO PATH PROGRESS = NOT ENGAGED (marth 2026-10-27):** the no-progress watchdog ends through the SAME `DropNotEngaged` (`DropWhy::kNoPathProgress`; ranked StopCombat, ranked for the entry claim, else the pin) and records `kClaimEnd_NoPathProgress`; arrived-idle still uses `EndHold` (claims only); **HOLD GENERATION (2026-10-27):** `Hold::pinGen` / `entryGen` from the global `g_holdGen`, bumped in `SetSlot` when that side gets a target it did not hold or any target after `EndHold` marked it ended (`pinEnded` / `entryEnded`); `Track::gen`; Poll starts a fresh Track (and its HELD line) on `target != || gen !=` -- a same-target re-engage inside one 250 ms poll must never reuse an ended Track (the Auri immortal stall), and a same-target Repoint of a live claim must never restart the window; NO re-engage cooldown (marth 2026-10-12), each end logged with "End #N"; `hold::HeldVia` (`:1222`) is what ch.23 asks. **What breaks (hold):** never write the CombatTarget except AFTER the engine's own update and only the three facts; never key the fix by the event's member (the entry is the group's -- key by "a holder is a member of this group"); never cap or sample the holds naming the target before the group test (a target held from two groups would be lost in one); never hold g_holdMx across the engine's call; never take the group lock in the seat (the listener path runs unlocked in the "Non render-safe AI" job, the group pass under the engine's own WRITE lock -- a lock of ours could invert); never compute the seat ids (RELOCATION_ID 44725 / 44699 / 44804) on 1.7.104 (absent from the MIT table: a fatal id miss; the `on17` branch uses the raw `k17*` RVAs); never store the original after the patch; never refuse a request synchronously in ControlMap for a hold reason (MFO reads a synchronous refusal as "seat not installed" and drops its route for the session); never add a re-engage wait (marth: "No waiting ever"); a not-engaged drop must leave nothing re-armed (hold slots, internal bound, ch.23 stamps all cleared in the pass); never end a hold on "lost" while the seats are installed; never StopCombat when another live group target is attacking the party (review R-1: `StopCombatRanked` reads the group under its READ lock first). Open review items: REVIEW-BACKLOG APMF-B82 (internal-bound slot has no owner token), APMF-B83 (moot: no cooldown), APMF-B84 (mid-fight group merge ends the pin). | one-shot engine call (#0 (g)) + held knowledge (#0 (i)) **`fix/strict-1125` (2026-11-25):** what counts as fighting is `core/HoldActivity.h` (pure; a None edge alone dropped archers and chains), and both watchdogs stand still while `moveorder::PhaseOf` != None. |
| `CombatReentryDeny.cpp` (+ `CombatReentryDeny.h`) | 22 | DENY every engine `StartCombat` for an actor during a bounded window (`kIntent_CombatReentryDeny`, ABI v15; no test key) | **SOURCE DENY at `Actor::StartCombat`'s own self-check:** `IsDeadHook` = write_vfunc on Character slot 0x99 (`IsDead`), chaining; `AnswerSelfCheck` runs only when `_ReturnAddress()` == `g_siteRet` (the verified call-site row `ReentryDeny.StartCombat.SelfIsDeadCall` + 11: AE `0x6B69CA` / SE `0x625248`) and answers "dead" (StartCombat refuses before its spinlock / equip / anything) for the WINNING claim inside its window, EVERY call (new entry and in-combat target-add, closing-round option (a)) except ch.21's own entry (`ClientEntryScope`, thread-local, held by `CombatEntry.cpp::Enter` around its StartCombat). The seat reads no actor state. **HARBINGER 1b:** before refusing, `facetattr::CallerBelow(g_siteRet)` names StartCombat's CALLER (stack scan: Engine / DirectCalls, or since ClickUp 86e3q082a step 2 the plugin owning the calling script via `facetattr::PapyrusOwnerOr` / the calling DLL) and `facetattr::Decide(Combat, winning handle, caller)` refuses only when the claim outranks it; otherwise it passes (`sourcePass`, a `[ch.22] ... PASSES` line); an unnamed caller is the degrade rule (allowed unless `[UnknownSources] Combat=override`). `ObserveEntryClaim` names any non-ch.21 StartCombat on an actor holding a winning ch.21 claim and no ch.22 claim (attribution only). WINDOW: `param.fval` s (0 = 10, clamped 120) from the claim's OWN request / last Repoint -- `NoteRequest` / `NoteRepoint` (called from `ControlMap::EnqueueRequest` / `EnqueueRepoint`, any thread, `g_reqs` under its own mutex); `Apply` (inside Drain) sets a provisional deadline and posts `Settle`, which after Publish reads the winning handle and sets the real deadline (ending a takeover with no time left). Map under `shared_mutex` (unique on the game thread, shared in the seat, which may run on ANY thread). `Poll` (Arbiter seat, 250 ms) ends the claim on "window elapsed" / "owner dead" via `EndClaim` (EnqueueRelease, never inside Drain) and runs the DENY-MISS detector (controller appeared under a live window with no ch.21 pass and no 1b `sourcePass`). `g_siteSeen` + the one-time `seat OBSERVED` log (principle 5); every Engage / Repoint line names the slot-0x99 owner. `ResetAll` at revert + kPreLoadGame (also clears `g_reqs`). **THE SUBSTRATE'S SECOND SITE (2026-10-13, S2a, #0 (j)):** the slot holds a 17-byte stub (`BuildRdiStub`: `mov r8, rdi; jmp [rip+0]; &thunk`, own `SKSE::Trampoline`) so the 3-argument thunk also gets StartCombat's own `this` (rdi); at the TARGET-check return site (`g_targetRet`, verified row `Substrate.StartCombat.TargetIsDeadCall` + 14: AE `0x6B6A0A` / SE `0x625288`) `AnswerTargetCheck` asks `combatsubstrate::RefuseAnchorTarget` (refuse a StartCombat against the ANCHOR by a non-holder). Row or stub refused = the seat is exactly ch.22's (the thunk in the slot) and `TargetSiteInstalled()` is false (the substrate refuses). **THE ANCHOR JOIN GUARD (2026-10-19, SEV-1, `channels/AnchorGuard.{h,cpp}`):** when `anchorguard::InstallSeat(startCombat)` verifies row `AnchorGuard.StartCombat.TargetGroupRegs` (AE +0x23 / SE +0x24 `mov rbp,r8; mov rsi,rdx; mov rdi,rcx`; exact 1.6.1170 / 1.5.97 / 1.7.104, 1.7.104 at the AE +0x23 (StartCombat identical, 2026-10-20); `[CombatSubstrate] bSubstrateJoinGuard`), `BuildRdiStub(true)` writes the WIDENED 53-byte stub (`mov rax, g_siteRet; cmp [rsp], rax; jne generic; mov r8, rsi; mov r9, rbp; jmp thunk; generic: mov r8, rdi; jmp thunk`) and `g_joinStub` is set before the slot write; the thunk takes 4 args (r8 / r9); at the SELF site, after `AnswerSelfCheck` did not refuse, `AnswerJoinCheck` -> `anchorguard::AnswerJoin` (refuse a NULL-target join into a published substrate group by a non-holder; passive `[substrate] ENTRY StartCombat` trace). Otherwise the 17-byte stub stands, byte for byte. **What breaks:** never make the widened stub's branches anything but JUMPS (the return-address compares, as above); never read r8 / r9 as rsi / rbp unless `g_joinStub` and the return address is the SELF site (elsewhere r8 = rdi and r9 is garbage); never let `AnswerJoin` dereference the group (address compare only: no refcount, any thread) or take an engine lock; never set `g_joinStub` without the row verified (the registers are only proven on the two exact runtimes); never answer at any return address but StartCombat's SELF check and (for the substrate's anchor ONLY) its TARGET check (any other target is another actor's facet; any other site would lie to the whole engine); never read the third argument at any other return address (it is whatever rdi held); never change the stub to a `call` (the return-address compares would see the stub); never read the controller in the seat (the cross-thread StopCombat race the closing round removed); never let the seat call an engine function or take an engine lock (it can run inside a BSJobs detection job); never drop the `ClientEntryScope` in ch.21 (a client's declared entry would be refused by its own deny); never drop `NoteRequest` / `NoteRepoint` from ControlMap (every window would run from apply time again, F3); never add a StopCombat here (the client's call, #0 (h) condition 1); never EnqueueRelease from inside Drain; keep the call-site row's 11-byte check (it is what pins the exact instruction). `INVARIANTS #0 (h)` | source deny (#0 (h)) |
| `PursuitLeash.cpp` | 23 | LEASH an actor's in-combat pursuit + search to an anchor actor (`kIntent_PursuitLeash`, ABI v16; no test key) | Arbitration + claim lifecycle only: `Engage` / `OnOwnerChanged` hand `param.target` (anchor) + `param.fval` (radius) to `actiongate::SetLeash`; `Release` calls `ClearLeash`. The enforcement is `core/ActionGate.cpp` (the ch.23 block: act/pop ForceFail pair + the slot-0x04 update seat on 14 leaves; 2026-10-12: the HELD target's approach is exempt, and the LEASH RETURN walks an un-held, search-denied actor back). Synchronous refusals in `ControlMap::EnqueueRequest`. **What breaks:** see ActionGate's ch.23 note | claim + T1 enforcement |
| `CombatApproach.cpp` (+ `CombatApproach.h`) | 24 | CLOSE to within R of X WHILE IN COMBAT, the in-combat movement goal (`kIntent_CombatApproach`, ABI v19; no test key) | **SUBSTITUTE one unweighted engine input, the actor's standard COMBAT AREA,** through its own vtable (write_vfunc, chaining): S1 vfunc 0x0B Update (restore the engine geometry, run the original, write X/space/R, period 0.25 s), S2 0x05 IsInside(WorldLocation) (engine geometry inside a deny bracket), S6 0x06 observe-only (the engine's own inside/outside verdict for the actor); deny brackets S3 CombatTargetSelectorStandard 0x06, S4 ten invisibility/bound-item CheckShouldEquip 0x0F and S5 CombatBehaviorAttack / Bash act 0x02 (CheckUnreachableTarget deliberately NOT bracketed: part of the movement facet, review R2-1); S3 also puts back (and re-activates) the area of a finished claim on the actor's own thread. `Poll` (Arbiter, game thread) resolves X, decides the state, ends + releases a finished claim; `RestoreBeforeSave` (kSaveGame) | the engine's Movement half walks the actor back into the area (Return To Combat Area) and clamps its moves to it; nothing else is touched **2026-11-11 H3 gait probe (`GaitSample`, `[CombatApproach] bApproachGaitProbe`): passive, game thread in `Poll`, `Entry::gait*` under `g_entryMx`; one line per second while the bound is carried and the actor moves, one SUMMARY in `End`. Reads position, `GetAngleZ` and `ActorState::actorState1` only.** |
| `EquipPreference.cpp` | 26 | PREFER items for an actor's hands in combat by LIFTING the engine's own score (`kIntent_EquipPreference`, ABI v22; no test key) | Arbitration + claim lifecycle only (log lines; a force escalation at warn). The LIFT lives in `core/EquipPreference.cpp` `OnScore`, called by both `core/AiCastSeats.cpp` 0x0C thunks; the force deny in `core/EquipSink.cpp` | nothing: the engine scores its items as it does |
| `CombatSubstrate.cpp` (+ `CombatSubstrate.h`) | 27 | COMBAT AS A SUBSTRATE for an out-of-combat animated cast (`kIntent_CombatSubstrate`, ABI v23, slice S2a, `[CombatSubstrate] bCombatSubstrate` default 0; test surface `bSubstrateDryRun`) | **H1 (2026-11-16): THE CLOSE IN FLIGHT.** `CloseSub` returns `bool` (true = in flight): it runs everything that came BEFORE the StopCombat, then POSTS the holder's StopCombat to the engine's task queue (`core/CombatOps.h`) with `Sub::closing` set; `CloseStopped` (the completion, main) marks the Sub, Poll's `WaitClose` runs `FinishClose` (everything that came AFTER the StopCombat: the anchor guard on the members read before it, the floors, the slot and its denies, the anchor home, the re-pick, the claim), so the denies stand until the controller is gone. A Declare during a close sets `reopen` (begun again for a DIFFERENT winning claim once closed); a Release withdraws it. Inside a save (plugin.cpp's flush + SyncScope) it all runs inline; `RestoreBeforeSave` finishes a close the flush answered. `PartyPoll` / `DropForGenuineFight` skip a closing holder. Every `CombatGroup::RemoveTarget` goes through `RemoveTargetLocked` (the group's WRITE lock, the engine's own order: group, then CombatManager +0x18); `DropSub`'s empty-fight and `AfterLoad`'s StopCombat are queued too (a re-pick is the completion). StartCombat and the anchor's MoveTo / SetPosition stay on main (the engine's StartCombat runs under its own global spinlock, AE 0x6B6A85..0x6B6D88; a cell move is main's) and are P0-sampled. **What breaks:** a step that needs the controller gone placed before the completion; a CloseSub caller that ignores the bool (it would erase a Sub whose StopCombat is still queued -- the completion then finds nothing, the slot is never cleared). | **One `StartCombat(anchor)` + Harbinger's own deny set (#0 (j)).** The ANCHOR = `APMF.esl` NPC_ 0x808 / ACHR 0x80A (Nazeem clone, NAMELESS: no FULL, ghost + essential on the base) in holding CELL 0x809, home XMarker 0x80B; reference-counted, AI off (boolBits kProcessMe), `SetAlpha(0)` per move, 72 u BEHIND the shortest-range holder (`BehindOf`, `PlaceAnchor`); collision NOT switched off (CommonLib's `SetCollision` writes form flag 1<<4, marked unverified "?" there -- never write it). Lock-free holder table `g_slots` (16, atomics, id re-read after state) read by: ch.7's act thunk (`ForLeaf` / `LeafDenied`: the ALLOW-list, 3 cast leaves only while a driving cast claim stands, and under the same condition the SPELL-EQUIP PATH (`LeafClass::kEquip`, EquipSpell + the "Action" AcquireResource<2>, decided by `channels/SubstrateEquip.cpp` from the node pointer ActionGate passes), structural nodes pass), ch.22's slot-0x99 target site (`RefuseAnchorTarget`), the hold's detection seat (`AnchorKnowledge`, trigger (a) `NoteGroupTarget`), the census 0x0B seat (`NoteCastFired`: marks RELEASING) and its 0x06 seat on a YES (`NoteCastBuilt`: a caster built while `treeStartMs` is 0; since 2026-10-26 also a PASSIVE `[substrate] CAST BUILT` line for the first build per window, inside or outside the gate: the engine's controller, its attacker handle, the holder's live `combatController` (via `GetActorRuntimeData`: SE +0x158 / AE and 1.7 +0x160; compared, never dereferenced) SAME / DIFFERENT, the thread; `Slot::builtProbeLogged`; `WindowSerial()` = `g_windowSerial`, bumped by `TakeSlot`, read by ActionGate's unresolved-act probe), the hit / combat / spell-cast (`SpellCastSink`, the release evidence) event sinks. Game thread (`Poll`, Arbiter after Pump): `Begin` (validate, rank on CombatAction / Combat / Equip / Detection / Cast (Cast since review F3 of a0112b24), `substrateequip::OpenRefusal` for a client sub, slot, anchor, two internal deny-only floors at basis -1e9 with `sources::InheritClient`) -> `Enter` (floors published, one `StartCombat`, `EvaluatePackage(false,false)` FIRST) -> `Serve` (`WriteBitAfterRepick`: `AIProcess+0x139` ONCE after kEvpBuffered clears + one Poll, review F2; floors renewed by Repoint every 10 s, a lapsed floor CLOSES it, F5; `SetAlpha(0)` on the anchor every Poll, F3; close on a RELEASED fire (fix/apmf-substrate-release-close, APMF-B93 resolved: 0x0B NotifyStartCast is the hand's Charged -> Casting, the release REQUEST, so it only marks the window RELEASING (`Sub::releasing`); `fired` needs the holder's TESSpellCastEvent for the driven form; the hand (`HandStateFor`, slot read) back to None after reading a release state 4-6 = a WARN `RELEASED-UNCONFIRMED` close (review F1 of 608df67: an interrupt reads the same); none within `kReleaseWaitMs` 3 s = a WARN `FIRED-NOT-RELEASED` close; the TTL and the start floor DEFER while releasing) / claim end / release / TTL / death / `tree-outside-gate` (a WARN close: `NoteCastBuilt` saw a caster built while the leaf gate never saw the tree; census-less fallback: the hand charging the driven form); `CloseSub` prints a per-window `LEAF GATE` line (ForLeaf's holder early returns by failed bit kStLive / kStReal / kStRankAction / index, the first one's leaf + node) and the WINDOW line's `release:` part; P3 / P6 lines with the reset attribution) / `DropSub` (REAL bit: bit restored, `CombatGroup::RemoveTarget`; NO StopCombat while the real foe is in the group, an EMPTY group is ended once through `combatentry::hold::StopCombatRanked`, marth 2026-10-13 F6) / `CloseSub` (bit restored, StopCombat once, floors released, anchor home on 1 -> 0). `ResetAll` (revert / kPreLoadGame), Install also requires `combatentry::hold::StopCombatAvailable()` (the empty-fight end; round 2), and the empty-fight StopCombat is followed by `EvaluatePackage(false,false)`. `AfterLoad` (posted at kPostLoadGame / kNewGame: anchor home, the save's anchor targets removed; APPROVED by marth 2026-10-13, review F8). `g_served` is ATOMIC (read by the combat-thread refusal's log, F4). **MUSIC (2026-10-19, ClickUp 86e3pu939; seat form after the tier-3 review of b1c78b2):** the deny and the put-back run ONLY inside the engine's own write-locked update of the group, in the held engagement's detection seat (`CombatEntry.cpp` `DetectThunk` -> `AnchorKnowledge` -> `SeatMusicAnchor`, `NoteGroupTarget` -> `SeatMusicRealTarget`), gated by `WriteLockedHere` (the lock's +0 writer thread == this thread, +4 writer bit). `SeatMusicAnchor`: pure group (every member a live non-real holder, every target the anchor) reading 0xFF -> 0, each member's slot gets `kMusWrote` and a DEBT (`g_debts`, per holder handle, leaf `g_debtMx`); a holder joining a denied group co-owns it (F2). `SeatMusicRealTarget`: a group with a real target, reading 0, holding a debtor -> 0xFF (the merge carries the 0 into an ally's fight, F1; matched by membership, never a stored pointer, F4). Debts: open = no expiry, `DropSub` gives 30 s, `CloseSub` forgets, `AfterLoad` owes one per actor whose saved group kept a real target (F3: +0x15C is saved), `Poll` expires them, `ResetAll` clears. `DetectThunk` stays armed while `MusicDebtPending()` or `substratebark::DebtPending()` (R5, review F1 of e6f5607c: a dropped holder's owed bark put-back). The game thread never dereferences a group for music (F6); `Serve` logs the first decided state from `Slot::music`. `MusicProbe` (Poll) logs every BSMusicManager change while a substrate is open + 15 s tail. Install: six rows (`Substrate.CombatGroup.MusicWriteLock` / `DetectionPassInUpdate` / `MusicUndecided`, `Substrate.CombatManager.MusicPlayTest`, the two lock-layout rows) on exactly 1.6.1170 / 1.5.97, on 1.7.104 the four `....1_7_104` raw-RVA rows (`k17*` + `CallsTo17` / `BytesAt17` re-reads, 2026-10-20), plus `hold::KnowledgeInstalled()`, or the SUBSTRATE refuses; `[CombatSubstrate] bSubstrateMusicDeny=0` = off with a logged hole per OPEN. **ABI v26 `StateOf`** (any thread, the slot table only): Held = live & !real, Real = live & real, Anchor = the anchor's FormID. `LeaveSlotAndAnchor` names the holder the placement pass will pick when the anchor stood at the leaving one (the old "stays for 0x00000000" log bug). Open review items: REVIEW-BACKLOG APMF-B91..B100 (S2a rounds 1-2), APMF-B122 (music purity gap), APMF-B123 (file split), APMF-B124..B128 (music debt edges, seat logging), APMF-B132..B136 (R1 probes), APMF-B141..B148 (spell equip + hands), APMF-B149..B152 (place facet). **2026-10-19 (field: every ch.19 walk ended `kLeg_CombatCancelled` as the dry run opened):** `Suppressing` is now ALSO read by ch.19's `travel::Poll` (a HELD substrate no longer cancels a travel leg; the REAL bit makes it false, so real combat still does). `DryRunSchedule` picks only truly idle teammates (`NotIdleReason`: no ch.19 / ch.9 / ch.1 / ch.12 owning claim from any client, `GetSitSleepState() != kNormal`, in dialogue with the player (`MenuTopicManager::speaker` +0x68 == the actor's handle, the engine's own IsInDialogueWithPlayer test; verified rows `Substrate.MenuTopicManager.Reader` / `.Singleton`; on 1.7.104 the raw row `Substrate.MenuTopicManager.Reader.1_7_104` + `ReaderReads17` (its RIP displacement must land on the MIT-table singleton); a failed row makes every teammate count as "dialogue unknown, not idle"; NPC-to-NPC talk is NOT tested), `GetOccupiedFurniture()`); skips are logged once per round. `BystanderCensus` (Poll, `[CombatSubstrate] bSubstrateBystanderCensus`, default 1): PASSIVE change-only `[substrate] CENSUS` lines for actors that are not the player, the anchor or a live holder (non-holder TEAMMATES included since 2026-10-19), within 2048 u of a holder or (any distance) whose controller targets the anchor (`target-is-anchor` field; such an actor keeps the window open), window = open + 10 s, 60 lines per window; plain member reads only (no hook, no write, no address id). **THE ANCHOR GUARD (2026-10-19, SEV-1: a non-holder teammate fought the anchor; `channels/AnchorGuard.{h,cpp}`, NEW):** `Poll` calls `anchorguard::Sweep(now)` in BOTH branches (after `MusicProbe`): game thread, every frame while `AnyLive()` and 10 s after; `ForEachHighActor`, each controller's target and its group's targets / members read under `BSReadLockGuard(g->lock)` (handles copied, resolved after the lock), no group pointer kept past the frame; it PUBLISHES the substrate groups (no non-anchor target; a Held holder member or the anchor listed) into 32 atomics the join guard's seat compares by address, and treats every non-holder whose controller targets the anchor or whose group lists it: ERROR `[substrate] ANCHOR LEAK`, `RemoveAnchorFromGroup` (this file's `g_removeTarget`) ONLY when no Held holder shares the group, `combatentry::hold::StopCombatRanked(actor, kInvalidHandle, anchor)` when nothing but the anchor is left (in a holder-shared group: StopCombat only); no StopCombat while a real target is in the group, but a HOLDERLESS group loses the anchor entry whatever else it fights (review F1 of ace1d8b; a holder-shared real group waits for the holder's drop); a StopCombat that ended the fight is followed by `EvaluatePackage(false,false)` (`StopAndRepick`, the substrate's verified row, F3); a leak extends the tail; the stub pool is 128 bytes (both stubs fit; `Trampoline::allocate` report_and_fails, F2); open review items APMF-B137..B140; the player is logged only; one attempt per actor per 500 ms, lines every 5 s. `CloseSub` reads `anchorguard::GroupMembers(actor)` BEFORE the holder's StopCombat and calls `anchorguard::AfterClose` after it; `ResetAll` calls `anchorguard::ResetAll`. **SAVE (2026-11-15):** `RestoreBeforeSave` (plugin.cpp `kSaveGame`, before the proxy sweep) ENDS every substrate (`CloseSub`, or `DropSub` for a holder whose real fight was seen; an unbegun one only has its claim released; a client substrate whose winning handle `Poll` has not read yet gets it read there first through `TryGetOwningClaimBasis`, or its claim would outlive its record), puts a debtor group's +0x15C back from Harbinger's 0 to 0xFF under the group's write lock (only where the music deny installed), cleans any group still listing the anchor and sends the anchor home, so a save holds no substrate; `AfterLoad` is the backstop for older saves. Never move it to the co-save callback (after the actor records: INVARIANTS "THE SAVE-TIMING RULE"), and never re-enter a substrate from Harbinger after the save (the client asks again). The stowed hands are NOT restored there. **What breaks:** never author a FULL on NPC_ 0x808 (`APMF_GenerateESL.py` `build_anchor_npc`) and never call `SetDisplayName` on 0x80A: the engine's crosshair pick (AE id 26130 / SE id 25593) refuses a reference with an empty display name, and Better Third Person Selection's scan does too, so the empty name IS the selection deny (Install WARNs and clears a name a stale `APMF.esl` or another plugin left, and prints the name state in the INSTALLED line); never clear form flag 4 (REC_NOT_PLAYABLE, `build_anchor_ref`) on ACHR 0x80A: it makes `GetPlayable` false (TESForm vtable slot 25, not overridden by REFR / Actor), the second, name-independent deny for BTPS's scan, enforced by `EnforceAnchorUnplayable` at Install and `AfterLoad` and printed in the INSTALLED line (`Docs/research/2026-12/anchor-selectable.md`); to change how the anchor is hidden, edit `build_anchor_npc` / `build_anchor_ref` + the Install checks; known holes (Stage 2, separate card): the pick's `targetActor` through the anchor's collision (APMF-B96), a mod that hooks `GetDisplayFullName` to invent names (NPCs Names Distributor); never close as `fired` on 0x0B alone (APMF-B93: the StopCombat freed the controller before the spell left the hand, 3 of 3 windows on 2026-10-26), never let the TTL cut a RELEASING window, and never let a `fired-not-released` or a hand-only `released-unconfirmed` close read as fired (principle 7); APMF-B200..B203 FIXED (fix/backlog-b35-b200): a TESSpellCastEvent with no 0x0B seen (census seat installed) closes as `fired-no-start-seen`, not `fired`; a claim ending inside the release wait closes `fired` when the event is already in, else a WARN `claim ended mid-release`; a Repoint to a concentration spell clears `releasing` (the TTL applies again), `SpellCastSink` keeps the LATEST event per window and Serve also accepts the event of the form being released; `tree-outside-gate` also fires on the hand charging the driven form with `treeStartMs` 0 WITH the census seat (not only without it) -- never go back to a first-only event record or to `fired` on an event alone; open items APMF-B204 / B205 (Docs/REVIEW-BACKLOG.md, raised against 608df67); open review items APMF-B129 / B130 / B131 (census and ch.19 SEV-5s, see Docs/REVIEW-BACKLOG.md); the census is another reader at the APMF-B26 seat; never let ch.19 (or any consumer of "in combat") go back to a raw `IsInCombat()` while a HELD substrate can stand; never turn the census into a write or give it a new address id (it must stay passive); never read through a `CombatGroup*` in the census (addresses are only compared); never let a combat-thread seat read a controller or the game-thread map (the slot table only); never set the REAL bit anywhere but `MarkReal` (it must be the FIRST write: every deny reads it first); never StopCombat on the drop path (#0 (j) condition 5); never call StartCombat before both floors are PUBLISHED (StartCombat's re-arm equip runs inside the call); never deny a structural node (the cast leaves sit under the selectors, AE `0x8A0720`); never re-assert the ignoring bit in S2a (that is S2b, after P6); never file the floors from inside Drain (Engage only records; `Begin` runs from Poll); never add a raw call-site probe for the ignoring-bit readers (#17: the OBSERVED line says "not instrumented"); never read or write +0x15C anywhere but the seat under `WriteLockedHere` (a CombatGroup has no refcount: only the engine's own locked update of it proves it alive), on a group with a member that is not a live holder or a target that is not the anchor, or over a value that is not 0xFF (overwriting a decided 1 would mask a real fight's music); never put back anything but a 0 in a group with a real target and a debtor member; never key a debt on a group pointer (the merge moves the 0; a freed address is reused); never drop `MusicDebtPending()` or `substratebark::DebtPending()` from `DetectThunk`'s gate (a dropped holder's debt would never be paid); never build a RELOCATION_ID of 44703 / 44705 / 46888 / 36550 / 56194 (or the hold's 44725 / 44699 / 44804) on 1.7.104 (no MIT-table row: an id miss is FATAL there; the `on17` branches use the raw `k17*` RVAs, `Docs/VERIFIED-ADDRESSES.md` "Combat substrate on 1.7.104"), and never drop the 1.7.104 byte / call-target / RIP re-reads (a raw row carries no runtime byte check); `StateOf` must stay lock-free (MFO calls it per actor per tick on its worker). **SPELL EQUIP (2026-10-19, `SubstrateEquip.cpp`, the row after next):** one-line call-outs only: `Begin` + (client subs) `Stow` after `TakeSlot`, `StowSettled` in `Enter` before StartCombat (waits / refuses the entry), `Serve` in Serve's driving-claim branch, `Closing` + `RestoreWhenFree` at the top of `CloseSub` / `DropSub`, `PollHands` in `Poll` before its early return, `Reset` + `ResetHands` in `ResetAll`; open items APMF-B141..B143, APMF-B145..B147 (no-uid restore by form, a save inside the window, cross-repo noise); the spell equip runs only with `kStEquipOk`, set by `Enter` after `StowSettled` reads the hands clear for a CLIENT Open, or by `EquipTakeover` (Serve) when a client takes over a dry run (RankRefusal + Stow + StowSettled in place) -- never for a dry run, never on `kStCast` alone; `Install` classifies the two nodes (`Classify`, `g_equipNode`) and errors when it finds fewer than 2. Never let `ForLeaf` allow a `kEquip` node without BOTH `kStCast` and `kStEquipOk` (a dry run, or a dry run with a stray claim, must equip nothing; review of 1f99de2b), and never classify AcquireResource<2> as kEquip without the node-name test (its Movement instance would run). **R5 (2026-10-20, `SubstrateBark.cpp` / `SubstrateAggressor.cpp`, their own rows below):** one-line call-outs only: `Install` runs `substratebark::Install()` then `substrateaggressor::Install()` after the music block (a non-null answer REFUSES the substrate); `Enter` calls `substratebark::Arm` BEFORE the StartCombat (the record must be pending before the UpdateCombat job can run), `Disarm` on a refused entry, `substrateaggressor::AfterEntry` right after a successful one (the ONE clear; there is no re-clear, review F2 of e6f5607c); `CloseSub` calls `substratebark::Closing` (or `Disarm` before the entry) and logs `substrateaggressor::Closing`; `DropSub` the same with dropped = true (an unpaid put-back becomes a DEBT, no game-thread group write, review F1 of e6f5607c); `Poll` calls `substratebark::Poll` before its early return (debt paid / expired lines); `NoteGroupTarget` calls `substratebark::SeatRealTarget(g, WriteLockedHere(g))` at its top (before `AnyLive`), `AnchorKnowledge` calls `SeatAnchorPass(g, WriteLockedHere(g))`; `ResetAll` resets both. **F-5:** `WriteBitAfterRepick` counts the re-pick wait in UNPAUSED time (`Sub::repickRunMs`; a Poll while `UI::GameIsPaused` adds to `repickPausedMs`, a gap > `kPollGapMs` 500 ms to `repickGapMs`, logged as "stalled or paused (menu)": the Poll itself stops in a pausing menu, review F8 of e6f5607c). The entry log no longer calls StartCombat's AE `0x6B6CFB` block a "topic" (F-1: a scene notification and a head-track clear). The file is at 2584 lines: the next brief that touches it is the split (APMF-B123). (2026-10-26: 3051 lines after fix/apmf-substrate-release-close, which was not a split brief; the split is still owed.) **R1 probes (2026-10-19, `SubstrateProbe.cpp`, next row):** this file makes ONE-LINE call-outs only (`BeforeDryRound` / `Requested` in `DryRunSchedule`, `BeforeEntry` before the entry `StartCombat`, `Opened` after the OPEN, `RepickNotRun` in `WriteBitAfterRepick`'s blind-write branch, `OtherReset` at Serve's OTHER reset attribution, `Closing` at the top of `CloseSub` / `DropSub`, `Poll` right after `DryRunSchedule` (before the early return), `Reset` in `ResetAll`, `Install(g_dialogueOk)` in `Install`); the probes never see `Sub` or the slot table. Never move probe logic into this file (it is over the planning limit, APMF-B123), never make a call-out depend on the probe's answer, and keep `Poll`'s call before the early return (the post-close timers run with nothing open). **F-6 (2026-10-20, `SubstratePackage.cpp`, its own row below):** call-outs: `if (!why) why = substratepackage::Install()` after the aggressor's (a refused override seat REFUSES the substrate; INI off returns nullptr), `Opening(id, proc)` right after `BeforeEntry` (the pre-substrate package, BEFORE StartCombat), `Closing(id, actor, dropped)` at the top of `CloseSub` / `DropSub` (DropSub keeps its returned denied count and, after restoring the bit, calls `EvaluatePackage(false, false)` when it is non-zero, so the real fight gets the override pick), `Reassert(id, proc, restart, sinceOpen)` in Serve's reset block after the attribution, then `bitWasOn` is RE-READ from `proc->ignoringCombat` (S2b may have written it back), `Reset()` in `ResetAll`. The rule "never re-assert the ignoring bit in S2a" now reads: only `SubstratePackage.cpp`'s `Reassert` re-asserts it (S2b, `bSubstrateBitReassert`, default 0), only from Serve's reset block, only while held, only to 15 s. | Harbinger-owned substrate; the engine's own cast road + the actor's own package |
| `SubstrateProbe.cpp` (+ `SubstrateProbe.h`) | 27 | PASSIVE field probes for the substrate (round R1, `[CombatSubstrate] bSubstrateProbes`, default 1 while in test) | **Reads only: no write, no hook, no address id (#17).** Game thread, from `combatsubstrate::Poll`'s seat (APMF-B26 quiescence). Own state: `g_win` (per-holder window, at most 32: stage before / open / after, 250 ms position samples -> speed + distance-to-player Stats per stage, the package id / start time of this and the previous Poll, the aggressor bit before the entry / close / +1 s / +5 s, the weapon state after the close) and `g_pre` (the last second before a dry-run round: every loaded teammate sampled every 250 ms, at most 16 actors x 8 samples; a pick's samples become its "before" stage). Lines: `MOVE-BASELINE` at close + 3 s, `PROBE after-close` when the +5 s read and the sheathe watch (until sheathed or 10 s) finish, `PROBE re-pick NOT run` once per window, `PROBE other ignoring-bit reset` at most 8 per window. Fields and how each was verified: the file header (processLevel +0x137 and the ActorPackage +0x24 / TESPackage +0x20 flag words from the AE / SE disassembly, weaponState at ActorState +0x0C bits 5..7 from both binaries; static_asserts at the bottom of the anonymous namespace). **R5 (2026-10-20):** `OtherReset` adds the ActorPackage procedure fields (+0x1C index, +0x10 data, and the +0x24 / +0x28 / +0x2B fields every tree-node begin rewrites, AE 38970 / SE 38015) now and at the previous Poll (`Window::curProc` / `prevProc`, sampled in `Poll`); `Poll` logs `PROBE package SWAP while held` (at most 4 per window) against the package at the entry (`BeforeEntry` records it); `RepickNotRun` takes the run / paused / stalled split and logs `UI::GameIsPaused`, numPausesGame and the open menus (`menuMap` entries `OnStack`, `*` = PausesGame); `Opened` reads the anchor's form flag 0x10 once; `CombatEventSinkOrder` (Install, once) logs the TESCombatEvent sink array under the source's own spin lock with each sink's module (`GetModuleHandleExA` FROM_ADDRESS on the VTABLE, not `sources::ModuleRange`, which follows code stubs) and its complete-object RTTI name (bounds-checked COL walk inside that image). The two dialogue timers are NOT read here (no group dereference): `SubstrateBark.cpp`'s result line carries them. **What breaks:** never add a write, a hook or an address id here (it must stay passive); never dereference a `CombatGroup` (the controller pointer is only null-tested); never read MenuTopicManager unless `Install` was told its rows verified; never call it off the game thread (no locks); never follow jmp stubs from a data address (the sink probe's vtables); a window must always end (the unopened 5 s and no-close 60 s expiries) or the 32-window cap fills. | none (observation only) |
| `SubstrateBark.cpp` (+ `SubstrateBark.h`) | 27 | THE COMBAT-START BARK DENY (round R5 F-2, `[CombatSubstrate] bSubstrateBarkDeny`, default 1; INVARIANTS #0 (j) 2 (f)) | **One engine-memory write per substrate: the holder group's `detectionDialogueTimers[2]` / `[4]` (CombatGroup +0x68 / +0x78) = {the AI clock, TTL + 2 s}.** Evidence (file header): the bark is requested only on the controller's first update (AE 33231 / SE 32484 -> 44672 / 43466 -> 44673 / 43467), reached only through Actor::UpdateCombat (Character 0xE4); the core skips a detection line while its group timer runs and takes no lock. Records: 16 lock-free `Rec` (atomics, a generation re-read before any engine write), indexed by the substrate slot. `Arm` (game thread, Enter, BEFORE StartCombat: kPending) -> `BeforeUpdateCombat` (ANY UpdateCombat job, called by `TargetPin.cpp` `UpdateCombatObserver::thunk` before `LayerBody`; one relaxed load while nothing is pending: reads the holder's controller and group like the engine's own update a few instructions later, saves the two timers' "before" values (a co-holder's write is recognised and its "before" values adopted), writes, kArmed; kLate if `startedCombat` was already 1) -> `SeatAnchorPass` (combat-manager job, `WriteLockedHere` only: the first read, and a change that is no longer any armed record's values = the engine armed it = the line was SAID) / `SeatRealTarget` (same seat via `NoteGroupTarget`: the "before" values put back when the timers still read Harbinger's) -> `Closing` (game thread: one `BARK DENY result` line; a normal close forgets the record, a DROP before the put-back keeps it as a DEBT (`kDebt`, `debtUntilMs` = the arm + the duration written) that `SeatRealTarget` pays inside the engine's locked update; `DebtPending()` keeps `CombatEntry.cpp` `DetectThunk` calling `NoteGroupTarget`; `Poll` logs the paid / expired-unpaid debt and forgets it). 32 records (16 slots + room for debts), found by slot + holder. Rows: `Substrate.Bark.ControllerStartTopicCall` / `.DialogueCoreCall` / `.DetectionTimerSlot` / `.TimerGate` / `.AIClock` on 1.6.1170 / 1.5.97; on 1.7.104 the raw rows `Substrate.Bark.*.1_7_104` (k17StartTopicCall 0x561199, k17DialogueCoreCall 0x81708B, k17TimerSlot 0x817216, k17TimerGate 0x817228) with the E8 targets / 13 slot bytes / the reader encoding re-read (`Calls17` / `Bytes17`) and the AI clock taken from the verified reader's displacement; and `targetpin::Layer0Installed()` (APMF-B160). Open items APMF-B157..B160. **What breaks:** never write the timers anywhere but the holder's own UpdateCombat before the chain (the engine's own unlocked access point; a CombatGroup has no refcount) or the locked seat (never from the game thread: the drop leaves a debt instead); never write any other group field; never put back values that are not exactly an armed record's (the engine's own later arm must stand); never build the ids on 1.7.104 (an id miss is fatal); keep the arm BEFORE the StartCombat call; `BeforeUpdateCombat` runs on every actor's UpdateCombat: keep its pre-gate a single relaxed load, no lock, no log. | Harbinger-owned substrate; the engine's own dialogue gate |
| `SubstrateAggressor.cpp` (+ `SubstrateAggressor.h`) | 27 | THE AGGRESSOR-BIT CLEAR (round R5 F-3, `[CombatSubstrate] bSubstrateAggressorClear`, default 1; INVARIANTS #0 (j) 2 (g)) | **The engine's own setter (AE 39145 / SE 38185 / 1.7.104 0x6E9860) with false; the getter (AE 39144 / SE 38184 / 0x6E9840) to read.** Game thread only, a map per holder. `AfterEntry` (Enter, right after a successful StartCombat: the ONE clear, logs the bit before / after), `Closing` (the summary for the close line), `Reset`. Rows `Substrate.AIProcess.SetAggressor` / `GetAggressor`; on 1.7.104 the `.1_7_104` raw rows with both bodies re-read (`Body17`). Open item: APMF-B26's R5 note (the setter's byte read-modify-write). **What breaks:** never re-clear it after the entry (review F2 of e6f5607c: a later 1 is a real event's, a script's StartCombat or a join, and no reader tells them apart); never clear it on a REAL holder; never write the byte directly (the setter is the engine's own read-modify-write of +0x136, the same exposure StopCombat has); never call it off the game thread. | Harbinger-owned substrate |
| `SubstrateEquip.cpp` (+ `SubstrateEquip.h`) | 27 | THE SPELL EQUIP: the engine's own combat AI puts the claimed spell in the claimed hand while a substrate holds the actor (`[CombatSubstrate] bSubstrateEquip`, default 1; 2026-10-19, MFO S3 review F1) | **No hook, no new address id, no engine call: it classifies two allow-list nodes and logs.** The path (file header, AE / SE): the tree reaches a cast only through `CombatBehaviorTreeAction` (AE 47687 / SE 46460: Repeat > AcquireResource<2> "Acquire Action Resource" > SpawnParallel > CreateContextNode1<EquipContext> > link) and `CombatBehaviorTreeActionEquipmentSelector` (AE 47688 / SE 46461: Magic Sequence = [EquipSpell "Equip magic", Magic Link]); the EquipSpell leaf (Enter AE 48127 0x878260 / SE 46958 0x7E0BB0) equips the equip context's item (the CombatInventory's selected item for that slot, +0x148) into that item's own equipSlot (AE 38896 / SE 37940) and draws the hands for magic (vfunc 0xA6). **THE HANDS (review F1 / F2 of a0112b24):** `OpenRefusal` (Begin, client subs: the 0x0F deny-complete `equipgate::DenyCompleteActive`, `handblock::Enabled`, `equipsink::Installed`); `Stow` (after TakeSlot, client subs: every WEAP / ARMO / LIGH in either hand off through a queued `ActorEquipManager::UnequipObject` with the worn copy's list and the hand EQUP, recorded by form + `equipsink::ExtraUid`); `StowSettled` (Enter, before StartCombat: waits <= 1.5 s, else the entry is refused); `RestoreWhenFree` (CloseSub / DropSub) + `PollHands` (Poll, before its early return: a queued `EquipObject` of the uid's list inside `equipsink::ApmfEquipScope` once `handblock::HeldFor` says no claim holds the item's hand, verified worn within 3 s); `ResetHands` (ResetAll: drop with a line). Records: game-thread map, one per actor; dead = dropped, unloaded = kept until loaded, load / revert = dropped. `Classify` (Install, game thread) names `CombatBehaviorEquipSpell` -> kEquipSpell and `CombatBehaviorAcquireResource<2>` -> kActionResource; `Allows` (COMBAT thread, from `ForLeaf`, only with `kStCast`) answers yes for EquipSpell and, for AcquireResource<2>, only when the node's resource name (BSFixedString at node+0x28, written by the node's only two constructions per runtime: AE 0x865385 "Action" / 0x8ADEF9 "Movement", SE 0x7CDF65 / 0x816B95) is "Action" (case-insensitive); `NoteAllowed` counts per slot (lock-free records keyed by the substrate's slot index + the holder id). Game thread: `Begin` (TakeSlot), `Serve` (logs `[substrate] 0x<f> EQUIP allowed: <node> for claimed spell 0x<s> hand <L/R>` once per node per window; samples whether every claimed hand holds the spell or its proxy), `Closing` (`EQUIP window end (<why>): ... REACHED the hand at +<ms>` or a WARN `did NOT reach the hand` with both hands and which node never ran), `Reset`. Exactly 1.6.1170 / 1.5.97 / 1.7.104 (1.7.104 since 2026-10-20: EquipSpell enter / act and both AcquireResource<2> constructions identical), else every node stays denied (logged). **What breaks:** never allow any other equip leaf (EquipObject / EquipRangedWeapon / EquipShout would put a weapon, shield, staff, scroll or shout in a hand); never allow the "Movement" AcquireResource<2> (the Movement half would drive the body); never fire a SPELL equip from here (gate the source: the 0x0F seats in `core/EquipGate.cpp` / `core/HandBlock.cpp` decide WHAT may be selected, per hand; the only equips this file issues are the restore of the copies it stowed); never restore while `HeldFor` says a claim holds the hand (the sink's step 1a would refuse it, and the floors must keep the stow); never record a list POINTER across frames (the uid is the identity); never call StartCombat before `StowSettled` says kClear (its re-arm equip runs inside); never read node+0x28 for any class but AcquireResource<2> (the offset is that class's first parameter only); `Allows` / `NoteAllowed` run on combat threads: no lock, no lookup, no log; keep `kSlots <= kMaxSlots` (static_assert in CombatSubstrate.cpp). | none (classifies allow-list nodes; the engine equips) |
| `SubstratePackage.cpp` (+ `SubstratePackage.h`) | 27 | F-6 (marth 2026-10-20): a HELD substrate holder keeps the package it had before -- the combat-override package swap is DENIED (`[CombatSubstrate] bSubstrateOverrideDeny`, default 1); plus S2b, the ignoring-bit re-assert (`bSubstrateBitReassert`, default 0 until P6 + marth's go) | **ENGINE SEAT (tier A): `write_call<5>` at the package selector's `GetEnterCombatOverridePackage` call** (AE 37172 `0x65DE90` +0xF3 / SE 36193 `0x5CD930` +0xEA / 1.7.104 raw `0x670880` +0xF3; target AE 24673 `0x3B79C0` / SE 24169 `0x35EE70` / 1.7.104 `0x3BEA80`). The selector asks Character slot 0x49 (`core/PackageGate.cpp`, ch.9) at +0x3E BEFORE this swap, so the 0x49 seat cannot deny it. Rows: `Substrate.PackageSelector.CombatOverrideCall` (callsite, E8 -> 24673/24169), `Substrate.Npc.GetEnterCombatOverridePackage` (function), `Substrate.PackageSelector.1_7_104` + `Substrate.Npc.GetEnterCombatOverridePackage.1_7_104` (raw RVAs, `tools/verified_addresses/idmap-1.7.104-apmf.csv`); `Install` re-checks the E8 lands on the verified target NOW (also the 1.7.104 call-site proof) and returns the refusal, which REFUSES the substrate (`bSubstrateOverrideDeny=0` returns nullptr: the one by-name hole, warned per OPEN by `Opening`); own trampoline (`APMF.SubstratePackage`, 32 bytes, branch pool first); `sources::RegisterCallSeat(kPackage)`. `OverrideThunk` (ANY THREAD, engine package evaluation): calls the verified original, then answers nullptr ONLY when the answer is non-null, the seat is on, `combatsubstrate::AnyLive()` and `StateOf(actor) == kSubstrateState_Held`; `NoteDenied` counts under the LEAF `g_mx` and logs `[substrate] 0x<f> combat-override package 0x<p> DENIED -- pre-substrate package was 0x<prev>` once per package per window, after the lock. Game thread: `Opening` (records `proc->currentPackage.package` before StartCombat), `Reassert` (S2b, only with the switch on: writes `AIProcess+0x139 = 1`, logs each undone reset, 30 lines per window, stops at 15 s with one WARN), `Closing` (`package hold (...)` summary; returns the denied count for DropSub's re-pick), `Reset`. **What breaks:** never deny for a REAL holder or a non-holder (StateOf must say Held; the REAL bit is the stand-down); never fabricate a package (null is the engine's own no-override answer; anything else would substitute, principle 3); never drop DropSub's re-pick (the denied OOC pick would carry into the real fight, #0 (j) 5); never seat 39360 / 40079 without a ruling (39360 is the flee answer; 40079 is closed by the held bit); never take `g_mx` around an engine call or spdlog (the thunk runs on engine AI threads); never build `RELOCATION_ID(36193, 37172)` / `(24169, 24673)` on 1.7.104 (absent from the MIT table: a fatal id miss); never re-assert outside Serve's reset block or past 15 s, and never default S2b on before P6 + marth's go (#0 (j) 3). Open review items: REVIEW-BACKLOG APMF-B163..B165. | the engine's own package selector (its own pick stands) |
| `CastGuard.cpp` | 25 | GUARD an actor's own casts: hold OFFENSIVE casts while a friendly is in the line of fire, bound the AI's own concentration channel per hand (`kIntent_CastGuard`, ABI v21; no test key) | Arbitration + claim lifecycle only (log lines). The DENY lives in `core/CastGate.cpp` 0x0A (hand casters) and `core/CastSeats.cpp` 0x06 through `core/CastGuard` (see that section) | nothing: the engine's own cast simply does not start, or its release / channel tick is refused |

**ch.3 THE SNEAK SOURCE WRITE (`feat/chain-sneak`, 2026-12-22, plan `Docs/research/2026-12/deny-sneak-bow-plan.md` S3).** `channels/Stance.cpp`:
64 slots, each with a short spin flag. `Engage` / `Release` (game thread) only set `want`; `PreUpdate` (Hook.cpp's pre-step, the NPC's own
update thread, a job) sets or restores the inputs: `forceSneak` = actorState2 bit 2 (interlocked) and `combatController->byte[+0x34]`. The
engine's reconciler in the same `Actor::Update` runs ActionSneak itself. `PostUpdate` (Arbiter::OnActorUpdate) reads `IsSneaking` back: lines
`sneaking by the engine after <n> updates`, `NOT sneaking after 120 updates`, `stood up by the engine after the release`. Offsets come out of the
engine's own instructions (rows `Stance.Reconciler.CcHide / .ForceSneak`, `.SE`, `.1_7_104`), never from a header; a refused row = the graph event.
SAVE: `SweepForSave` at kSaveGame clears both inputs of every slot and holds `PreUpdate`; `ResumeAfterSave` in the co-save callback (backstop: a
pump task). LOAD: kPreLoadGame puts the inputs back and forgets, revert only forgets. **What breaks:** writing the inputs after the original;
keeping the controller pointer; sweeping in the co-save callback (the actor records are written by then); taking a slot's plain fields without
its flag; sending SneakStop in this mode (the engine owns the stand-up).

- **Harbinger-internal bounds (open item APMF-B82: one slot per actor, no owner token) (2026-10-12, `CombatApproach.cpp:290`, `ApplyInternal` `:410`, `SetInternalBound` `:1337`,
  `ClearInternalBound` `:1354`):** the held engagement's bleed-out drive and ch.23's leash return ask S1 to carry "within R
  of X" through the same write + `g_touched` record (so the same deny brackets, put-back, F3 re-activation and save
  restore). S1 consults them ONLY when the actor has no live ch.24 claim (the client's declared area wins); 1b ranks the
  owner claim handle against the area's source. **What breaks:** never hold `g_entryMx` and `g_intMx` together in S1 (it
  unlocks the entry map before `ApplyInternal`); `ClearInternalBound` marks F3 only when no client claim is live.
- **What breaks (ch.24 `CombatApproach.cpp`, ABI v19):** (1) S1 MUST put the engine geometry back BEFORE calling the
  original Update (the standard area's centre is STICKY: the engine recomputes it only under conditions, so it must
  always run on its own last values) and only when the area still carries exactly what S1 wrote (bit-exact + the same
  controller); never write a field without the per-call vtable check (`== g_vtStd`). (2) The deny brackets are what
  keep the bound out of the TARGET and CAST facets: S2 answers from the engine geometry only while `t_view > 0`, and the
  seat set installs ALL or NOTHING (a bound without its brackets is a leak). (3) Never put an APMF object into the
  controller's areas array or its current-area pointer: the area is saved by index and by its own fields, which is why
  `RestoreBeforeSave` runs at kSaveGame. (4) The seats never look up a form: X is a position + cell space resolved by
  `Poll`. (5) The stall end (3 s, a floor over the 0.25 s period) is the principle-7 report of an engine that stopped
  carrying the bound; do not turn it into a retry. Addresses and the 1.7.104 compare: `Docs/VERIFIED-ADDRESSES.md` "ch.24";
  RE log: scratchpad `agentlogs/apmf-combat-moveto.md`. Shared slots: ch.20 also hooks selector 0x06, EquipGate also
  hooks four of the 0x0F slots, ActionGate the Attack / Bash / FindWeapon act() 0x02 (it hooks all 70 leaves); all chain, any order. (6) Every NON-movement
  reader of the area must stay inside a deny bracket (S3 target score, S4 inv/bound casts, S5 attack/bash pick and (APMF-B57) the FindWeapon act() search;
  CheckUnreachableTarget is movement, review R2-1); the full reader list by tree half is `Docs/DENY-COMPLETENESS-AUDIT.md` row 24 --
  a new reader found later is a deny hole until bracketed. (7) Stall / verdict / purge run on the WORLD-TICK clock (a
  menu pause must not end a claim). (8) An area of a FINISHED claim is put back (and re-activated, if the engine's failed
  path deactivated it) only by S3 on the actor's own combat thread, or by RestoreBeforeSave. (9) HARBINGER 1b: S1 writes the bound only
  when `facetattr::Decide(Combat, e.owner, g_s1Src)` enforces (`g_s1Src` = the census's displaced module on the Update
  seat, else Engine); otherwise `kSeatStood` (Poll reports YIELDED, the heartbeat counts "not written by priority").
  A yield to a higher-priority area is named by `AttributeYield` (Poll, game thread) after the RUNNING package's plugin.
  Step 1's mismatch on the same controller is the DRIFT DETECTOR (`Unattributed`, not undone). Open review items:
  `Docs/REVIEW-BACKLOG.md` APMF-B55 (leash graze: DECIDED 2026-10-11, Poll clamps the goal point to `kLeashClampMargin` inside the leash when X is outside it but the R-disc touches it), APMF-B56 (save thread), APMF-B57 (FindWeapon: DECIDED 2026-10-11, exempt via an S5 bracket on its act(); the path to the weapon is still confined),
  APMF-B60 (slow-time stall floor), APMF-B61 (put-back waits on the selector; its exclusive-lock scan).
- **What breaks (all channels):** each must (1) keep the package coherent — none
  substitutes the package (§5); (2) capture-and-restore engine state in `Release`,
  keyed by the per-NPC state map (guard `actor` null — it may have unloaded); (3)
  guard every struct-member write. **A channel MUST NOT generate behavior (#0):** no
  `StartCombat`, `CastSpellImmediate`, movement drive-feed, or anim trigger — only
  arbitrate + DENY. `Engage`/`Tick`/`Release` are game-thread only (#12). Only
  `Headtrack` overrides `Tick` (flagged known-incomplete, #2; ch.6/ch.8 are now
  arbitration-only, no `Tick`; **ch.19 deliberately does NOT override `Tick` either** —
  its monitor runs on the confirmed-main `OncePerFrame` seat because `Tick` is
  multi-threaded and the monitor makes engine LOS/detection calls). Movement FULL block +
  KeepOffset (the DENY gate) use Address-Library IDs (#8), refused at Engage (loud) and a
no-op at Release off exactly 1.6.1170 / 1.5.97 / 1.7.104, VR included (G1 2026-10-04).
- **What breaks (ch.19 specifically — it is the ONE channel that files an internal claim on
  another channel; `core/ControlMap.h`'s `TryGetOwningClaimBasis` exists only for it):**
  (1) THE INTERNAL ch.9 OFFER IS TRAVEL'S IMPLEMENTATION, NOT A COMPOSED CLIENT INTENT — do
  not grow it back into one. An earlier cut also filed a ch.6 combat-target claim on the
  client's behalf and it was DELETED (marth, 2026-09-22: "We should avoid combining intents
  anyway"); a client that wants ch.6 claims ch.6. (2) The offer must stay at the CLIENT's
  basis (an invented basis steals, or loses, a facet the client did not bid on) and must be
  RE-FILED — request the new one, THEN release the old, in one `Drain` — when the winner's
  basis moves: a claim's basis is immutable, `ApplyRepoint` updates the param only, so a
  re-point alone leaves the offer arbitrating at the FIRST owner's basis. (3) Every
  ControlMap write must stay POSTED (a lifecycle call runs BEFORE `Publish`). (4) The package
  SLOT must stay owned until the posted teardown runs, or a release-then-re-request inside
  ONE `Drain` hands the new leg the very record the outgoing ch.9 claim is still offering.
  (5) The arrival radius written into the package must stay equal to the one the monitor
  tests, or "the engine thinks it arrived" and "APMF thinks it arrived" can disagree forever.
  (6) The end conditions are ARRIVAL, `IsInCombat()` and destination-gone — do NOT re-add a
  line-of-sight or detection test; the LOS one was removed because it fires before the actor
  moves in the case this facet exists for (`Docs/DENY-COMPLETENESS-AUDIT.md` row 19 (d)).
  (6a) **THE CELL HOLD + UNLOADED ACTORS (2026-10-20, `feat/apmf-ch19-cell-hold`; INVARIANTS #3
  "A client's offer HOLDS").** A cell ARRIVAL goes to `HoldAtCell`, never `EndLeg`: the offer and
  slot stay, the state reads `kLeg_Arrived`, `legLive` stays true with `Leg::held` set. Putting it
  back into `EndLeg` re-creates the Markarth field failure (the offer release + ch.9's release
  nudge handed the follower back to his follow package ~70 ms after he entered the inn). The
  `Is3DLoaded()` end is GONE from `Poll`: an unloaded living actor whose handle resolves keeps his
  leg, arrival comes from the parent cell before any 3D read, and only the running-package reads
  (BLOCKED, gait) are skipped while unloaded; re-adding a 3D end makes every cell leg into an
  interior unreachable again. A held leg is skipped by every detector (combat, BLOCKED, stuck);
  leaving the cell is logged once per departure and never acted on (no re-assert). A Repoint of a
  held leg MUST go to a fresh slot (`ComposeLeg` held branch): the engine keeps a package that is
  current in DONE when an evaluation selects the same package (no restart; disassembly note at
  `HoldAtCell`), so an in-place re-point of the held record would leave the actor standing. A held
  leg occupies one of the 8 slots until the client releases it. The held offer OUTRANKS a later
  same-basis ch.9 offer from the same client (tie keeps the earliest). Open review items:
  REVIEW-BACKLOG APMF-B173 (slot pressure), APMF-B174 (holes: script package overrides, MoveTo),
  APMF-B175 (optional package log), APMF-B176 (ch.24 still releases on a 3D unload).
  (6b) **CROSS-CELL REF LEGS (ABI v30 `kTravel_CrossCells`, 2026-10-25, `feat/apmf-ch19-cross-cells`).** `CrossCells(leg)`
  = a FORM ref destination (not a cell, not `toPosition`) whose flags carry bit 5; every other leg runs the code
  above byte-for-byte (the flag is stored and logged IGNORED on a cell or a point, `NoteCrossCellsFlag`). The PACKAGE
  is unchanged (kNearReference by handle, `PointPackage`). In `Poll`'s ref branch the distance arrival is replaced by
  `XArrival` (interior destination: actor's parent cell == the destination's CURRENT parent cell AND dist <= radius;
  exterior: actor outdoors in the same worldspace AND dist <= radius; an exterior destination whose cell is not
  `IsAttached()` and that has no 3D returns kWait, logged once per wait), and an arrival goes to `HoldAtRef`
  (`held` + `heldRef`, `kLeg_Arrived`, offer and slot kept), never `EndLeg`. A held ref leg is handled by its own
  branch at the top of `Poll`'s held section: it ends only on the actor's death / loss (above it) or the
  destination's own DestGone ends (deleted, disabled, died after alive-at-target), logs a departure once
  (`heldOutside`), and is skipped by combat, BLOCKED and the stuck net exactly like a held cell leg; a Repoint of
  it takes `ComposeLeg`'s fresh-slot branch (keyed on `held`). Reads: parentCell, cellFlags, cellState, the cell's
  runtime-data worldSpace, data.location, Is3DLoaded: no new address, no write. `TESWorldSpace::persistentCell` is
  deliberately NOT read (no verified read in this DLL). Passive `[travel-xcell]` lines (`XLogCells`): leg start,
  every parent-cell change of either end, the wait. **What breaks:** routing a cross-cell arrival into `EndLeg`
  (the follower is handed back to his own package at the vendor, the Markarth failure shape); testing `leg.held`
  alone in the cell-hold branch (a held REF leg would be looked up as a CELL and end DestGone at once: the ref
  branch must stay first and test `heldRef`); letting distance alone arrive a cross-cell leg; applying the rules
  to a leg without the flag (the no-flag path is the shipped contract). **Progress net (review F1 of c206088):** a
  flagged leg's stuck net fires `kLegMaxMs` after `Leg::xProgressMs` (actor parent-cell change from `XLogCells`'s
  return, same-space distance beating `xBestDist` by `kXProgressUnits` 128u, or `XArrive::kWait`), never after
  `legStartedMs`; reset in `ResetCrossCellLog` (StartLeg, in-place re-point). The cell-hold branch tests
  `destKind == kCell` (F5). Open: REVIEW-BACKLOG APMF-B193 (engine DONE before a moving vendor; fixed by the DONE-while-walking restart, 42b0e2b), APMF-B194
  (unloaded actor in the interior).
  (6c) **KEEPING CONTROL (2026-10-26, `fix/apmf-ch19-keep-control`; marth: "Still some issues with maintaining
  control").** (i) DONE-WHILE-WALKING RESTARTS: `NoteDoneWhileWalking` marks a ref leg whose own package sent
  OnPackageEnd outside the radius; on the NEXT poll whose arrival test still fails, `RestartAfterDone` re-issues the
  leg through `StartOnFreshSlot` (the fresh-slot body extracted from `ComposeLeg`: StartLeg on a record that is not
  the actor's current package, then `DropOfferAndFreeSlot` of the old one, ch.9 1 -> 2 -> 1), at most
  `kDoneRestartMax` (3) per client-composed leg (`Leg::doneRestarts`, reset by `ComposeLeg`, NOT by `StartLeg`);
  with the budget spent the leg ends STUCK at once (`DoneStuckWhy` text). Review round 1 of 42b0e2b: restart and
  marking only OUTSIDE the radius (`outside`, never on a cross-cell kWait; F1), and a restart only when the
  destination moved >= `dist - radius` since `StartLeg` recorded `Leg::destPosAtStart`, else STUCK "destination
  static" (F2; no radius margin). Backlog APMF-B197 (held-failure slot pressure), B198, B199. A restart that cannot start keeps the old
  offer (`a_keepOldOnFail`) and ends STUCK, held. `ComposeLeg` also sends a live leg with `doneWhileWalking` to the
  fresh slot (an in-place re-point would keep the DONE package). (ii) THE FAILURE HOLD: BLOCKED and the stuck net
  call `HoldAfterFailure` (state `kLeg_Blocked` / `kLeg_StuckTimeout` as before, `held` + `heldFailed`, offer and
  slot kept, legLive true), never `EndLeg`. `Poll` skips a failure hold right after the actor checks and BEFORE the
  cell-hold branch (which would read a failed CELL leg as arrived); `ComposeLeg`'s held branch takes any Repoint of
  it to a fresh slot, the same destination included (MFO's retry); Release drops it. A DONE package holds the actor
  still (HoldAtCell's disassembly note); a BLOCKED one does not: the actor stands in the engine's Movement Blocked
  package while it lasts, then the travel package resumes the declared walk (the healthy blips of the 2026-09-24
  deck). **What breaks:** routing BLOCKED / STUCK back into `EndLeg` (the follower's own package runs under a live
  claim: Sven, 2026-10-26); moving the failure-hold skip below the cell-hold branch; resetting `doneRestarts` in
  `StartLeg` (the restarts would never end); restarting in place on the same record (the engine keeps a current
  DONE package without a restart); a restart that drops the old offer when it cannot start. `APMF_API.h`'s
  `TravelLegState` / `kLeg_StuckTimeout` comments say this (comment-only, F3).
  (7) **ABI v11 position legs (`kTravel_ToPosition`, 2026-09-23).** `Engage`/`OnOwnerChanged`
  record the POINT; `Compose` places APMF's XMarker through `poscast::PlaceMarker` and the
  leg is then an ordinary ref leg to it (`destAliveAtTarget = false`: a marker never dies).
  `StillOurs` identifies a position leg by its POINT (its destId is the marker, which the
  client never sees). The marker's lifetime IS the leg: `EndLeg` (arrival, combat, actor
  gone/dead/3D, stuck, a declined re-point) and `Release` delete it via `RetireMarkerLater`
  (one posted hop, so the ch.9 release applies first; `poscast::DeleteMarker` re-checks
  handle, FormID, base); `Compose` deletes a marker the claim no longer names (a Repoint to a
  form or another point) AFTER re-pointing the package, and any marker on a leg that did not
  start. `ResetAll` forgets markers and `RestoreMarkerSlots` points every record that last
  aimed at a marker back at its PlayerRef placeholder (`g_slotAtMarker`). Break any of those
  and a marker outlives its leg or a record carries a stale marker handle across a load.
  Not rule #0 (e): no cast, only a package destination.
  (8) **ABI v12 (2026-09-24): BLOCKED end, leg-state mirror, gait, gate probe.** `Poll` reads
  the running package's `packData.packType` (TESPackage+0x24) every 250 ms through
  `ReadRunningPackage`, UNDER that ActorPackage's `packageLock` (review F7); 36 = Movement
  Blocked (the engine's own type-name table, both images). The clock counts RUNNING time
  (review F1): each MB poll adds `min(since last poll, kMbMaxStepMs = 500)`, so a menu pause
  adds at most one step; ONE non-MB poll in a run is tolerated, two end it (F6).
  `ResetBlockedClock` at every `StartLeg`, live re-point and `EndLeg`. At `kBlockedEndMs`
  (3000, sized from the deck: ~1 s healthy blips vs 39-45 s gate freezes) the leg ends
  `kLeg_Blocked` AFTER the arrival/destination checks and BEFORE the stuck net, and
  `FindBlocker` names the nearest live actor in front (192u ground plane, |dz| <= 128,
  +-60 deg of facing OR goal bearing; player / teammate / actor) into the leg info (F3).
  `leg.ownerHandle` comes from `TryGetOwningClaimBasis`'s optional handle out (Compose).
  A REFUSED re-point (`OnOwnerChanged`) or a re-pointed ref that no longer resolves at
  Compose ENDS the old leg and records `kLeg_Failed` with the refused destination (F2);
  nothing on the leg is mutated before the refusal is decided. `seq` comes from one
  process-wide `g_seqCounter` that ResetAll does not reset (F5). Never
  deny or fight MB. Every state change goes through `SetLegState[For]` into `g_state` under
  `g_stateMx` — the ONE any-thread structure besides the probe's `g_watches`; `GetLegState`
  copies it out and touches nothing else. **What breaks:** an `EndLeg` without its
  `TravelLegState` (the client then reads a stale state and treats an ended leg as a theft), a
  new end path that skips `SetLegState`, or an engine call made while `g_stateMx`/`g_watchMx`
  is held. GAIT: `ApplyGait` writes `packData.maxSpeed` (+0x26) and `kPreferredSpeed` (0x2000)
  into the slot's record right after `PointPackage` and BEFORE the ch.9 offer is queued; a
  leg without `kTravel_SpeedSet` restores the record's AUTHORED values (`g_authoredSpeed`/
  `g_authoredPrefSpeed`, captured at Install), or a previous leg's gait leaks. The engine copies
  the speed at package START (1.6.1170 0x6CE2C0 / 1.5.97 0x63BD40), so a live re-point's gait
  change is logged, not applied to the running copy. Exact-build gated (`g_gaitVerified`).
  `ObserveGait` reads the running ActorPackage under its `packageLock`, log only. GATE PROBE:
  `GateProbe` at a BLOCKED end (DOOR/ACTI refs within 1024u, parent cell + `TES::GetCell`
  corners outdoors), then `GateEventSink` (TESOpenCloseEvent +0x8F0 / TESActivateEvent +0x58)
  logs events near a watched stall for 10 min; sinks run on engine threads and only read plain
  fields + `mainthread::Post` the `GetOpenState` re-reads. Armed only when the self-check
  verifies `Travel.GetOpenState`, `Travel.ScriptEventSourceHolder.GetSingleton` and TES::GetCell
  on an exact build. Passive: it must never write anything. GATE PROBE 2 (`[Travel] bGateProbe2`,
  Travel.cpp:1360 header, `P2Locate`:1449, `P2Graph`:1564, `P2Collision`:1591, `GateProbe2`:1626, armed
  :2251, called :2610 right after `GateProbe`; the destination is captured BEFORE `EndLeg` because EndLeg
  deletes a point leg's marker): navmesh at stall and destination (safe by GAME-THREAD serialisation, not the
  cell `spinLock`, which guards only the mesh array; obstacle cuts are copy-on-write into a NEW NavMesh; each
  mesh is held by a `BSTSmartPointer` while read; ONE 262144 triangle+vertex budget per probe), then DOOR/ACTI/Obstacle refs near the stall->destination segment by bound box (collected under the
  cell lock, measured after), with graph state and Havok body. Raw offsets: spec.json layout_facts (the five
  probe-2 rows); every object is vtable-checked against a self-check row before a member read. Travel.cpp is
  3245 lines after the keep-control fix (2026-10-26; 2689 after the cell hold, 2026-10-20): marth relaxed the 2500 cap until the next major release
  (never split inside a task), so the split stays its own brief (REVIEW-BACKLOG APMF-B33). Deferred review items:
  REVIEW-BACKLOG APMF-B24 and APMF-B25 (read B25 R2-2 before touching `OnOwnerChanged`'s refusal
  teardown). `GetLegState` tests the caller's size against the FROZEN `kTravelLegInfoV12Size`
  (72), never `sizeof` — appended fields are written only inside the caller's size.
  Its open review findings are `Docs/REVIEW-BACKLOG.md` APMF-B13..B18 — read them before
  editing. Its deny holes are stated in
  `Docs/DENY-COMPLETENESS-AUDIT.md` row 19 — read them before editing.

### NOT built (probe-gated GAPs — do not add without a live probe)
**Harbinger 1b observe slice (2026-10-12), facets with NO virtual seat -- "no seat; poll-only later":**
(a) MOVEMENT (ch.1): `Actor::SetDontMove` (AE 37489 / SE 36490) and `KeepOffsetFromActor` (37894 / 36870) are
non-virtual engine functions (the fork's Actor.h declares no virtual setter for either; `MovementControllerNPC`
exposes only unnamed vfuncs, INVARIANTS #8). Attributing their callers needs a call-site patch (INVARIANTS #17,
the 1a DetectionProbe precedent), so there is no seat. (b) the DETECTION VALUE producer (SmartNPC H2 shape, the E8 at
AE 0x7B0D8B / SE 0x719EB6) is a direct call, no vfunc: no seat (its removal is the 1a review's). The detection
ACTOR VALUES ch.16 writes ARE seen, by `core/ActorValueObserve`. (c) The other poll-only rows of the plan (stance,
draw, headtrack, dialogue, idle, shout) were out of this slice's scope.
Movement PROMOTE feed (ch.1, `IMovementDirectControl` unnamed),
the DENY of a COMPETING framework's combat-target selection at the hook (ch.6 —
still arbitration-only; the CLIENT commands the target, no T-hook yet), body
commands (T4, PROBE-gated), headtrack all-types full block (ch.5), sustained
package procedures (ch.9), facial-expression setter (ch.13). ch.8 (casting
selection) GAINED its deny 2026-09-02 (Phase 2): `core/CastGate.cpp` (T2c
CheckCast) + `core/EquipGate.cpp` (T2a CheckShouldEquip) — see those entries
above; ch.8 is no longer arbitration-only. ch.7 combat ACTIONS graduated 2026-09-03
(`core/ActionGate.cpp`, paired act/pop 2026-09-04). **CORRECTED 2026-09-07:** this
paragraph used to end "T3 (`AliasPkgProbe.cpp`'s 0x49 hook) is built as a probe but not
yet folded into the Allowance template / wired to a client". T3 GRADUATED on 2026-09-03
into `core/PackageGate.cpp` + `channels/OfferPackage.cpp` (ch.9), the probe file is
deleted, and MFO ships on it. What remains open is narrower and different: the redirect
answers only when the engine ASKS, and the engine does not ask on a useful cadence of
its own — holding a package against an outranking framework therefore depends on
nudging at the right moment (MFO `DIAG-2026-09-06-loot-travel.md`), and the non-alias
/ procedure tier (`BGSProcedureTreeProcedure`) still has no hook at all
(HOOK-SITE-COVERAGE §5).
See `Docs/CHANNEL-MAP.md` "Need live probing" and STATUS "post-first-release gap work".

## How to add a channel (the whole recipe)
1. Copy `channels/Speed.cpp` to `channels/<Facet>.cpp`.
2. Rename the class; set `Name`/`ChannelNo`/`ServesIntent`/`Hotkeys`; capture+apply
   in `Engage(id, actor, param)`, restore+erase in `Release(id, actor)` (override
   `OnOwnerChanged(id, actor, param)` only if the channel is PARAMETERIZED; `Tick`
   only if a
   flagged known-incomplete block).
3. End with `APMF_REGISTER_CHANNEL(<Class>);`.
4. Nothing else — CMake GLOBs it, the registry picks it up, the help log lists it.
   (A NEW client intent = APPEND one value to `APMF_API.h`'s `Intent` enum, #14.)
