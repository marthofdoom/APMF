#include "PCH.h"
#include "core/Log.h"
#include "core/LogDedupe.h"
#include "core/ControlMap.h"
#include "core/EquipSink.h"
#include "core/Registry.h"
#include "core/Clock.h"
#include "channels/CastCompose.h"   // castcompose::ExtractFromPackage (ch.8b FromPackage read)
#include "core/CastClassify.h"       // IsPlacementSpell (summon / reanimate self-claim match)
#include "core/CastSeats.h"           // ABI v47 kCastFlag_FireOnce: FireOnceArmed (refusal), FireOnceSpent (Repoint)
#include "core/ReanimateSeat.h"       // ABI v42 kCastFlag_CorpseTarget: Installed (call-time refusal)
#include "core/CastProxy.h"         // castproxy::Acquire/Unref (ch.8b kSelf delivery-flip, writer thread)
#include "core/CarrierLogic.h"      // ABI v50 kCastFlag_CarrierRow: RefuseFlags (call time), CarrierRowFor (the line)
#include "core/MainThread.h"        // mainthread::Post (defer proxy teardown past this Drain's Publish)
#include <cstring>                  // std::memcpy (ABI v25 instance bytes)
#include "channels/Travel.h"  // ch.19 Installed()/NotInstalledReason() for the synchronous refusal
#include "core/Allowance.h"    // RuntimeSupported(): APMF-B45 refusal on an unsupported runtime
#include "core/Hook.h"         // hook::RefusedReason(): APMF-B45 refusal when nothing will drain
#include "channels/TargetPin.h"  // ch.20 Installed()/NotInstalledReason() for the synchronous refusal
#include "channels/CombatEntry.h"  // ch.21 Installed()/NotInstalledReason() for the synchronous refusal
#include "channels/Idle.h"  // ch.12 v2 V2Installed()/NotInstalledReason() for the synchronous refusal
#include "channels/CombatReentryDeny.h"  // ch.22 Installed()/NotInstalledReason() for the synchronous refusal
#include "core/ActionGate.h"  // ch.23 pursuit leash (ABI v16) PursuitArmed()/PursuitNotArmedReason() for the synchronous refusal
#include "channels/CombatApproach.h"  // ch.24 combat approach (ABI v19) Installed()/NotInstalledReason() for the synchronous refusal
#include "channels/CombatSubstrate.h"  // combat substrate (ABI v23) RefuseReason for the synchronous refusal
#include "core/PositionCast.h"  // ABI v11 position cast: poscast::Enqueue (one-shot, never a claim); MarkersSupported (ch.19)
#include "core/Sightline.h"  // ABI v18 own line of sight: Armed()/NotArmedReason() for the synchronous refusal
#include "core/CastGuard.h"  // ch.25 cast guard (ABI v21): RefuseReason()/TtlMs() for the refusal and the TTL grant
#include "core/EquipPreference.h"  // ch.26 equip preference (ABI v22): RefuseReason() for the synchronous refusal
#include "core/AttackSelect.h"     // ch.18 attack selection (ABI v34): RefuseReason() for the synchronous refusal
#include "core/ProjectileAim.h"    // ch.29 projectile aim (ABI v36): RefuseReason() for the synchronous refusal
#include "core/PotionAllowance.h"  // ch.30 potion allowance (ABI v37): RefuseReason() for the synchronous refusal
#include "core/Aversion.h"         // ch.32 aversion (ABI v41): RefuseReason() for the synchronous refusal
#include "core/CombatStyle.h"      // ch.33 combat style (ABI v45): RefuseReason() for the synchronous refusal

#include <cmath>
#include <map>                      // ABI v50 carrier line throttle
#include <tuple>

namespace apmf {

    namespace {
        constexpr std::uint64_t kObsEvery = 60;   // per-NPC observability ~1/s @ 60fps

        // Per-(actor, spell) log throttle for the self-claim warning in
        // ApplyRequest (APMF-B39 review F1/F5). Same shape and cadence as the
        // seats' LogDue (core/CastClassify.cpp, core/CastSeats.cpp): a client
        // re-requesting every frame must not flood the log.
        constexpr std::uint64_t kSelfClaimLogThrottleMs = 1500;

        std::mutex                                       g_selfClaimLogMx;
        std::unordered_map<std::uint64_t, std::uint64_t> g_selfClaimLastLogMs;

        bool SelfClaimLogDue(RE::FormID a_actor, RE::FormID a_spell) {
            const auto now = apmf::clock::MonotonicMs();
            const auto key = (static_cast<std::uint64_t>(a_actor) << 32) | static_cast<std::uint64_t>(a_spell);
            std::scoped_lock lk(g_selfClaimLogMx);
            auto& last = g_selfClaimLastLogMs[key];
            if (now - last < kSelfClaimLogThrottleMs) return false;
            last = now;
            return true;
        }

        // ABI v50: the carrier lines of ApplyRequest, once per (actor, spell, which line) on the same cadence.
        std::map<std::tuple<RE::FormID, RE::FormID, std::uint8_t>, std::uint64_t> g_carrierLastLogMs;   // g_selfClaimLogMx
        bool CarrierLogDue(RE::FormID a_actor, RE::FormID a_spell, std::uint8_t a_line) {
            const auto       now = apmf::clock::MonotonicMs();
            std::scoped_lock lk(g_selfClaimLogMx);
            auto& last = g_carrierLastLogMs[{ a_actor, a_spell, a_line }];
            if (last != 0 && now - last < kSelfClaimLogThrottleMs) return false;
            last = now;
            return true;
        }

        const char* PkgTypeName(RE::TESPackage* pkg) {
            if (!pkg) return "<none>";
            const char* n = pkg->GetObjectTypeName();
            return n ? n : "<unnamed>";
        }

        // feat/per-hand-cast-claims: does a claim carrying `castFlags` occupy
        // `hand`? A kCastFlag_DualCast claim occupies BOTH hands at once (matches
        // either query); otherwise the claim's own hand hint decides (default
        // right, per APMF_API.h's CastFlags comment) -- never anything the QUERIER
        // does. Never called with `hand == CastHand::kUnknown` -- every call site
        // forwards that case to the unscoped (any-hand) reads before reaching here.
        bool ClaimOccupiesHand(std::uint32_t castFlags, CastHand hand) {
            if (castFlags & APMF_API::kCastFlag_DualCast) return true;
            const CastHand claimHand =
                (castFlags & APMF_API::kCastFlag_LeftHand) ? CastHand::kLeft : CastHand::kRight;
            return claimHand == hand;
        }

        // feat/per-hand-cast-claims: does `castFlags` describe a kCastFlag_DualCast
        // claim? Small shared predicate for the dual-vs-single-hand mutual
        // exclusivity check in ApplyRequest below.
        bool IsDualCastFlags(std::uint32_t castFlags) {
            return (castFlags & APMF_API::kCastFlag_DualCast) != 0;
        }

        // Give back a removed claim's ref on its pooled delivery-flip proxy
        // (core/CastProxy.h Unref). Deferred one main-thread hop: Drain runs every
        // removal on its PRIVATE working copy and Publish()es it before returning,
        // and Arbiter::OncePerFrame pumps the main-thread queue strictly after that,
        // on the same seat -- so the un-teach can never land while a seat still sees
        // the claim (Docs/INVARIANTS.md #20). Any Acquire made in the same Drain has
        // already incremented by then, so a re-aim's new claim keeps the form.
        void PostProxyUnref(RE::FormID a_owner, RE::FormID a_proxy) {
            apmf::mainthread::Post([a_owner, a_proxy] { apmf::castproxy::Unref(a_owner, a_proxy); });
        }

        // ABI v50 (trap T1): teach a CARRIER copy only once a PUBLISHED claim drives it. Posted by ApplyRequest on
        // the same road as PostProxyUnref, so it runs on the pump after this Drain's Publish; it re-reads the
        // published snapshot, so a claim added and removed inside one Drain (never published) never teaches.
        void PostCarrierTeach(RE::FormID a_owner, RE::FormID a_proxy) {
            apmf::mainthread::Post([a_owner, a_proxy] {
                CastSeatClaim seat{};
                if (ControlMap::Get().TryGetCastSeatClaimForForm(a_owner, a_proxy, seat) && seat.carrier) {
                    apmf::castproxy::TeachIfLive(a_owner, a_proxy);
                } else {
                    spdlog::info("[castproxy] 0x{} carrier copy 0x{} NOT taught: no published live claim drives it "
                                 "(it ended before the teach ran).",
                                 apmf::log::Hex(a_owner), apmf::log::Hex(a_proxy));
                }
            });
        }
    }

    ControlMap& ControlMap::Get() {
        static ControlMap s_instance;
        return s_instance;
    }

    bool ControlMap::SnapshotIsLockFree() {
        // Query on a throwaway instance -- is_lock_free() only depends on the atomic
        // specialization (the platform's shared_ptr atomic implementation), not on
        // the pointee, so this is representative of m_published without touching it.
        std::atomic<std::shared_ptr<const MapType>> probe;
        return probe.is_lock_free();
    }

    // ---- Writer-thread-only RCU publish. The ONE place m_current/m_published/
    // m_anyControlled are written. See ControlMap.h for the full model. ----
    void ControlMap::Publish(MapType&& next) {
        const std::size_t n = next.size();
        m_current = std::make_shared<const MapType>(std::move(next));
        m_published.store(m_current, std::memory_order_release);   // pairs with OnActorUpdate's acquire load
        m_anyControlled.store(n, std::memory_order_relaxed);
    }

    // ---- Client/API side (ANY thread): enqueue only, never touch the map. ----

    // APMF-B45 (raised against 53555c9, fixed in F2b): a claim is REFUSED (kInvalidHandle)
    // when nothing will ever drain or engage it -- an unsupported runtime (known from load),
    // or the 0xAD arbiter seat refused at kDataLoaded (VR, runtime, self-check). Before this a
    // handle was handed out and silently never served. Logged once; the reason cannot change.
    // Any thread (an atomic read and an exact-version compare).
    static const char* NoDrainReason() {
        if (!apmf::allowance::RuntimeSupported())
            return "unsupported runtime (only exactly 1.6.1170, 1.6.1179, 1.5.97 and 1.7.104 are)";
        return apmf::hook::RefusedReason();
    }
    static Handle RefuseNoDrain(RE::FormID actor, const char* what, const char* why) {
        static std::atomic<bool> s_logged{ false };
        if (!s_logged.exchange(true))
            spdlog::error("[api] {} REFUSED (actor 0x{}): {} -- nothing would ever drain or engage the claim, "
                          "so no handle is issued and the client's own degrade path runs. (Logged once; every "
                          "later request is refused the same way.)",
                          what, apmf::log::Hex(actor), why);
        return APMF_API::kInvalidHandle;
    }
    // ABI v35 (CanServe): a refusal site in CHECK mode records its code and reason and returns before its log.
    static Handle DryRefuse(ServeCheck* dry, std::uint32_t refusal, const char* why) {
        dry->Refuse(refusal, why);
        return APMF_API::kInvalidHandle;
    }
    // ABI v35 (CanServe): what ApplyRequest (below, the next Drain) and the channel's Engage can still decide for a
    // claim that passed every call-time check. NAMED, never evaluated (the working map at that Drain is not the map
    // now). Mirrors ApplyRequest's three drop sites, keep them in step: the actor lookup (every claim), the dual-vs-single
    // hand collision (kIntent_Cast, skipped for kCastFlag_DenyHandOnly) and the package read (kIntent_Cast
    // with kCastFlag_FromPackage, the deny-only branch first). `castFlags` = req.flags (RequestCast) or
    // param.ival (the degenerate RequestEx form), exactly as ApplyRequest reads them.
    // The two kIntent_Cast drop predicates of ApplyRequest, SHARED with DrainPending below so the dry run's names
    // cannot drift from the Drain's branches (review F1 on ed7b58b). `castFlags` as ApplyRequest reads them.
    // A deny-only claim arms nothing, so it never collides and never reads a package (the deny-only branch first).
    static inline bool CastDrainCollides(std::uint32_t castFlags) {
        return (castFlags & APMF_API::kCastFlag_DenyHandOnly) == 0;
    }
    static inline bool CastDrainReadsPackage(std::uint32_t castFlags) {
        return CastDrainCollides(castFlags) && (castFlags & APMF_API::kCastFlag_FromPackage) != 0;
    }
    static std::uint32_t DrainPending(Intent intent, std::uint32_t castFlags) {
        std::uint32_t p = APMF_API::kServePending_ActorLoaded | APMF_API::kServePending_Arbitration |
                          APMF_API::kServePending_ChannelEngage;   // the channel's Engage (form lookups) is not run
        if (intent == APMF_API::kIntent_Cast) {
            if (CastDrainCollides(castFlags)) p |= APMF_API::kServePending_CastHandCollision;
            if (CastDrainReadsPackage(castFlags)) p |= APMF_API::kServePending_CastFromPackage;
        }
        return p;
    }

    Handle ControlMap::EnqueueRequest(RE::FormID actor, Intent intent, float basis,
                                      const APMF_API::APMF_Param* param, ServeCheck* dry) {
        if (const char* why = NoDrainReason()) {
            if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_NoDrain, why);
            return RefuseNoDrain(actor, "Request", why);
        }
        // Registry is immutable after load, so this read is thread-safe.
        if (!Registry::Get().ChannelForIntent(intent)) {
            if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_NoChannel, "no channel serves the intent");
            spdlog::warn("[api] Request REFUSED -- no channel serves intent {} (actor 0x{}).",
                         static_cast<std::uint32_t>(intent), apmf::log::Hex(actor));
            return APMF_API::kInvalidHandle;
        }
        // ch.17 (ABI v8, MFO wiring review SEV-2 F1): a kIntent_EquipAuthority claim
        // is REFUSED while the equip seat is not installed (INI off, VR, runtime
        // gated, site-verify refused, or before kDataLoaded). The channel used to
        // accept it and enforce nothing -- and a client that turns its OWN equips
        // off on a successful claim then equipped nothing all session. A refusal
        // here is synchronous (kInvalidHandle), so the client's documented degrade
        // path runs. Logged once (the reason cannot change after Install).
        if (intent == APMF_API::kIntent_EquipAuthority && !apmf::equipsink::Installed()) {
            if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_NotInstalled, apmf::equipsink::NotInstalledReason());
            static std::atomic<bool> s_logged{ false };
            if (!s_logged.exchange(true))
                spdlog::warn("[apmf][equip-auth] claim refused: seat not installed ({}) -- actor 0x{}; the client keeps "
                             "its own equips. (Logged once.)",
                             apmf::equipsink::NotInstalledReason(), apmf::log::Hex(actor));
            return APMF_API::kInvalidHandle;
        }
        // ch.19 (ABI v10): a kIntent_Travel claim is REFUSED synchronously when the
        // channel cannot do anything -- VR, [Travel] bTravel=0, or Data/APMF.esl
        // missing -- and when it names NO DESTINATION. Same "seat down = claim
        // refused" contract ch.17 uses above, and for the same reason: a claim that is
        // accepted and then silently does nothing is worse than a refusal, because the
        // client's documented degrade path never runs. A zero param.form is refused
        // HERE rather than at Engage so the client learns at the call.
        if (intent == APMF_API::kIntent_Travel) {
            if (!apmf::travel::Installed()) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_NotInstalled, apmf::travel::NotInstalledReason());
                static std::atomic<bool> s_logged{ false };
                if (!s_logged.exchange(true))
                    spdlog::warn("[apmf][travel] claim refused: channel not installed ({}) -- actor "
                                 "0x{}. (Logged once.)",
                                 apmf::travel::NotInstalledReason(), apmf::log::Hex(actor));
                return APMF_API::kInvalidHandle;
            }
            // ABI v11: kTravel_ToPosition -- the destination is param.pos, and APMF
            // walks the actor to its OWN XMarker there (channels/Travel.cpp). The form
            // must then be 0 (a form AND a point is ambiguous), the point finite, and
            // the runtime one the marker helpers are verified on.
            if (param && (static_cast<std::uint32_t>(param->ival) & APMF_API::kTravel_ToPosition) != 0) {
                const char*   why     = nullptr;
                std::uint32_t whyCode = APMF_API::kServeRefusal_BadRequest;   // ABI v35 (CanServe)
                if (!apmf::poscast::MarkersSupported()) {
                    why = "XMarker placement is not available (VR, a runtime other than 1.6.1170 / 1.6.1179 / 1.5.97 / 1.7.104, or "
                          "before kDataLoaded)";
                    whyCode = APMF_API::kServeRefusal_NotInstalled;
                } else if (param->form != 0)
                    why = "param.form is set as well as kTravel_ToPosition -- a destination is a form OR a point, "
                          "never both";
                else if (!std::isfinite(param->posX) || !std::isfinite(param->posY) || !std::isfinite(param->posZ))
                    why = "param.pos is not a finite point";
                if (why) {
                    if (dry) return DryRefuse(dry, whyCode, why);
                    spdlog::warn("[apmf][travel] position claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor),
                                 why);
                    return APMF_API::kInvalidHandle;
                }
            } else if (!param || param->form == 0) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_BadRequest, "no destination (param.form is 0)");
                spdlog::warn("[apmf][travel] claim refused: no destination (param.form is 0) -- actor "
                             "0x{}. kIntent_Travel REQUIRES param.form = the destination's FormID (an "
                             "object reference or a cell).",
                             apmf::log::Hex(actor));
                return APMF_API::kInvalidHandle;
            }
            // A WORLD POSITION IS NOT EXPRESSIBLE IN A PACKAGE, so a claim that carries
            // one WITHOUT kTravel_ToPosition (which makes APMF place the marker) is
            // REFUSED rather than silently ignored. `PackageLocation` has no coordinate
            // storage at all -- it is an 8-byte union of a form pointer and a ref
            // handle -- the on-disk PLDT is 12 bytes in all 1988 vanilla Travel
            // instances, and no case of the engine's own locType switch reads
            // coordinates out of it (channels/Travel.cpp's header has the full
            // derivation). Vanilla's idiom for "go to this spot" is a marker
            // REFERENCE, so that is what a client passes.
            else if (param->posX != 0.0f || param->posY != 0.0f || param->posZ != 0.0f) {
                if (dry)
                    return DryRefuse(dry, APMF_API::kServeRefusal_BadRequest,
                                     "param.pos is set without kTravel_ToPosition");
                spdlog::warn("[apmf][travel] claim refused: param.pos is set without kTravel_ToPosition -- "
                             "actor 0x{}. A package's location carries a form or a handle and no "
                             "coordinates. Either set kTravel_ToPosition (ABI v11: APMF places its own "
                             "marker at the point, form = 0) or pass a MARKER REFERENCE in param.form.",
                             apmf::log::Hex(actor));
                return APMF_API::kInvalidHandle;
            }
        }

        // ch.20 (ABI v13): a kIntent_TargetPin claim is REFUSED synchronously when its
        // seat is not installed (VR, a runtime other than 1.6.1170 / 1.5.97, [TargetPin]
        // bTargetPin=0, a self-check refusal, or before kDataLoaded), when it names no
        // target or names the actor itself, and for the player (ch.20 pins NPC combat
        // targets only). Same "seat down = claim
        // refused" contract as ch.17 / ch.19 above. Whether param.form is an ACTOR
        // needs a form lookup, which RequestEx does not do off the game thread, so that
        // one is decided at Engage (channels/TargetPin.cpp) and logged there.
        if (intent == APMF_API::kIntent_TargetPin) {
            if (!apmf::targetpin::Installed()) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_NotInstalled, apmf::targetpin::NotInstalledReason());
                static std::atomic<bool> s_logged{ false };
                if (!s_logged.exchange(true))
                    spdlog::warn("[apmf][target-pin] claim refused: seat not installed ({}) -- actor 0x{}; the "
                                 "client keeps its own targeting. (Logged once.)",
                                 apmf::targetpin::NotInstalledReason(), apmf::log::Hex(actor));
                return APMF_API::kInvalidHandle;
            }
            const char*   why     = nullptr;
            std::uint32_t whyCode = APMF_API::kServeRefusal_BadRequest;   // ABI v35 (CanServe)
            if (!param || param->form == 0)
                why = "no target (param.form is 0) -- kIntent_TargetPin REQUIRES param.form = the target actor";
            else if (param->form == actor)
                why = "the target is the actor itself";
            else if (actor == 0x14) {
                why     = "the actor is the player (ch.20 pins NPC combat targets only)";
                whyCode = APMF_API::kServeRefusal_Player;
            }
            // ABI v18: kTargetPin_OwnLineOfSight asks for a judgment Harbinger cannot give while
            // the line-of-sight service is down -- refused, so the client keeps its own test.
            if (!why && (static_cast<std::uint32_t>(param->ival) & APMF_API::kTargetPin_OwnLineOfSight) != 0 &&
                !apmf::sightline::Armed()) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_NotInstalled, apmf::sightline::NotArmedReason());
                spdlog::warn("[apmf][target-pin] claim refused -- actor 0x{}: kTargetPin_OwnLineOfSight is set but the "
                             "line-of-sight service is not armed ({}); the client keeps its own test.",
                             apmf::log::Hex(actor), apmf::sightline::NotArmedReason());
                return APMF_API::kInvalidHandle;
            }
            if (why) {
                if (dry) return DryRefuse(dry, whyCode, why);
                spdlog::warn("[apmf][target-pin] claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor), why);
                return APMF_API::kInvalidHandle;
            }
        }

        // ch.21 (ABI v14): a kIntent_CombatEntry claim is REFUSED synchronously when the
        // channel is not available (VR, a runtime other than 1.6.1170 / 1.5.97, [CombatEntry]
        // bCombatEntry=0, the StartCombat self-check refused, or before kDataLoaded), when
        // it names no target or names the actor itself, and for the player as the ACTOR (the
        // player may be the target). Same contract as ch.20 above; "is param.form an Actor"
        // is decided at Engage (channels/CombatEntry.cpp) and logged there.
        if (intent == APMF_API::kIntent_CombatEntry) {
            if (!apmf::combatentry::Installed()) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_NotInstalled, apmf::combatentry::NotInstalledReason());
                static std::atomic<bool> s_logged{ false };
                if (!s_logged.exchange(true))
                    spdlog::warn("[apmf][combat-entry] claim refused: channel not available ({}) -- actor 0x{}; "
                                 "the client starts the fight its own way. (Logged once.)",
                                 apmf::combatentry::NotInstalledReason(), apmf::log::Hex(actor));
                return APMF_API::kInvalidHandle;
            }
            const char*   why     = nullptr;
            std::uint32_t whyCode = APMF_API::kServeRefusal_BadRequest;   // ABI v35 (CanServe)
            if (!param || param->form == 0)
                why = "no target (param.form is 0) -- kIntent_CombatEntry REQUIRES param.form = the target actor";
            else if (param->form == actor)
                why = "the target is the actor itself";
            else if (actor == 0x14) {
                why     = "the actor is the player (ch.21 puts NPCs into combat only; the player may be the target)";
                whyCode = APMF_API::kServeRefusal_Player;
            }
            if (why) {
                if (dry) return DryRefuse(dry, whyCode, why);
                spdlog::warn("[apmf][combat-entry] claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor), why);
                return APMF_API::kInvalidHandle;
            }
        }

        // ch.12 v2 (ABI v17): a kIntent_Idle claim that carries a FORM (param.form != 0: play
        // this IDLE at param.target) is REFUSED synchronously when the v2 path is not available
        // (VR, a runtime other than 1.6.1170 / 1.5.97, [Idle] bIdleV2=0, the SetupSpecialIdle
        // self-check refused, or before kDataLoaded) and when param.target names the actor itself. A form-free
        // claim (v1) is never refused here. Whether param.form is an IDLE record and
        // param.target a loaded reference needs a form lookup, so it is decided on the game
        // thread (channels/Idle.cpp) and logged there.
        if (intent == APMF_API::kIntent_Idle && param && param->form != 0) {
            const char*   why     = nullptr;
            std::uint32_t whyCode = APMF_API::kServeRefusal_BadRequest;   // ABI v35 (CanServe)
            if (!apmf::idle::V2Installed()) {
                why     = apmf::idle::NotInstalledReason();
                whyCode = APMF_API::kServeRefusal_NotInstalled;
            } else if (param->target == actor)
                why = "param.target is the actor itself";
            if (why) {
                if (dry) return DryRefuse(dry, whyCode, why);
                spdlog::warn("[apmf][idle] idle v2 claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor), why);
                return APMF_API::kInvalidHandle;
            }
        }

        // ch.23 (ABI v16): a kIntent_PursuitLeash claim is REFUSED synchronously when the leash
        // is not armed (VR, a runtime other than 1.6.1170 / 1.5.97, [PursuitLeash] bPursuitLeash=0,
        // a self-check refusal, before kDataLoaded), when it names no anchor (param.target 0) or
        // the actor itself as the anchor, when the radius (param.fval) is not a positive number,
        // and for the player (who runs no combat behaviour tree). Same "seat down = claim refused"
        // contract as ch.20 / ch.22. Whether param.target is a loaded Actor needs a form lookup and
        // is decided at Engage (core/ActionGate.cpp SetLeash) and logged there.
        if (intent == APMF_API::kIntent_PursuitLeash) {
            const char*   why     = nullptr;
            std::uint32_t whyCode = APMF_API::kServeRefusal_BadRequest;   // ABI v35 (CanServe)
            if (!apmf::actiongate::PursuitArmed()) {
                why     = apmf::actiongate::PursuitNotArmedReason();
                whyCode = APMF_API::kServeRefusal_NotInstalled;
            } else if (!param || param->target == 0)
                why = "no anchor (param.target is 0) -- kIntent_PursuitLeash REQUIRES param.target = the anchor actor";
            else if (param->target == actor)
                why = "the anchor is the actor itself";
            else if (!std::isfinite(param->fval) || !(param->fval > 0.0f))
                why = "param.fval (the leash radius, game units) is not a positive number";
            else if (actor == 0x14) {
                why     = "the actor is the player (the pursuit leash is for NPCs)";
                whyCode = APMF_API::kServeRefusal_Player;
            }
            if (why) {
                if (dry) return DryRefuse(dry, whyCode, why);
                spdlog::warn("[apmf][pursuit-leash] claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor), why);
                return APMF_API::kInvalidHandle;
            }
        }

        // ch.24 (ABI v19): a kIntent_CombatApproach claim is REFUSED synchronously when its seats are
        // not installed (VR, a runtime other than 1.6.1170 / 1.5.97 / 1.7.104, [CombatApproach]
        // bCombatApproach=0, a self-check refusal, before kDataLoaded), when it names no target
        // (param.target 0) or the actor itself, when the radius (param.fval) is not a positive finite
        // number, and for the player (who runs no combat behaviour tree). Whether param.target is a
        // loaded reference needs a form lookup: decided on the game thread (channels/CombatApproach.cpp
        // Poll ends such a claim as kApproachState_TargetLost, logged).
        if (intent == APMF_API::kIntent_CombatApproach) {
            const char*   why     = nullptr;
            std::uint32_t whyCode = APMF_API::kServeRefusal_BadRequest;   // ABI v35 (CanServe)
            if (!apmf::combatapproach::Installed()) {
                why     = apmf::combatapproach::NotInstalledReason();
                whyCode = APMF_API::kServeRefusal_NotInstalled;
            } else if (param && (static_cast<std::uint32_t>(param->ival) & APMF_API::kApproach_Point) != 0) {
                // ABI v39: the centre is param.pos. No reference is named, and none may be.
                if (param->target != 0)
                    why = "kApproach_Point with a non-zero param.target (the centre is param.pos; target must be 0)";
                else if (!std::isfinite(param->posX) || !std::isfinite(param->posY) || !std::isfinite(param->posZ))
                    why = "kApproach_Point with a param.pos that is not a finite point";
                else if (!apmf::combatapproach::PointInBounds(param->posX, param->posY, param->posZ))
                    why = "kApproach_Point with a param.pos coordinate beyond 4,000,000 units (no world point is there)";
                else if (!std::isfinite(param->fval) || !(param->fval > 0.0f))
                    why = "param.fval (the radius R, game units) is not a positive finite number";
                else if (actor == 0x14) {
                    why     = "the actor is the player (the combat approach is for NPCs)";
                    whyCode = APMF_API::kServeRefusal_Player;
                }
            } else if (!param || param->target == 0)
                why = "no target (param.target is 0) -- kIntent_CombatApproach REQUIRES param.target = X, the "
                      "reference to close on (or kApproach_Point and param.pos, ABI v39)";
            else if (param->target == actor)
                why = "the target is the actor itself";
            else if (!std::isfinite(param->fval) || !(param->fval > 0.0f))
                why = "param.fval (the radius R, game units) is not a positive finite number";
            else if (actor == 0x14) {
                why     = "the actor is the player (the combat approach is for NPCs)";
                whyCode = APMF_API::kServeRefusal_Player;
            }
            if (!why && param && (static_cast<std::uint32_t>(param->ival) & APMF_API::kApproach_Strict) != 0) {   // ABI v48
                if (apmf::combatsubstrate::Suppressing(actor))
                    why = "kApproach_Strict on a combat substrate holder (his movement is held)";
                else
                    why = apmf::combatapproach::StrictRefusal(actor, static_cast<std::uint32_t>(param->ival), param->fval, whyCode);
            }
            if (why) {
                if (dry) return DryRefuse(dry, whyCode, why);
                spdlog::warn("[apmf][combat-approach] claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor), why);
                return APMF_API::kInvalidHandle;
            }
        }

        // ch.22 (ABI v15): a kIntent_CombatReentryDeny claim is REFUSED synchronously when its
        // seat is not installed (VR, a runtime other than 1.6.1170 / 1.5.97, [CombatReentryDeny]
        // bCombatReentryDeny=0, a self-check refusal, or before kDataLoaded), when param.fval
        // (the window in seconds) is negative or not a number, and for the player. fval 0 is
        // the 10 s default; above 120 s it is clamped at Engage (logged there).
        if (intent == APMF_API::kIntent_CombatReentryDeny) {
            if (!apmf::reentrydeny::Installed()) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_NotInstalled, apmf::reentrydeny::NotInstalledReason());
                static std::atomic<bool> s_logged{ false };
                if (!s_logged.exchange(true))
                    spdlog::warn("[apmf][reentry-deny] claim refused: seat not installed ({}) -- actor 0x{}; the "
                                 "client keeps the actor out of combat its own way. (Logged once.)",
                                 apmf::reentrydeny::NotInstalledReason(), apmf::log::Hex(actor));
                return APMF_API::kInvalidHandle;
            }
            const char*   why     = nullptr;
            std::uint32_t whyCode = APMF_API::kServeRefusal_BadRequest;   // ABI v35 (CanServe)
            if (param && (std::isnan(param->fval) || param->fval < 0.0f))
                why = "param.fval (the window in seconds) is negative or not a number (0 = the 10 s default)";
            else if (actor == 0x14) {
                why     = "the actor is the player (ch.22 keeps NPCs out of combat only)";
                whyCode = APMF_API::kServeRefusal_Player;
            }
            if (why) {
                if (dry) return DryRefuse(dry, whyCode, why);
                spdlog::warn("[apmf][reentry-deny] claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor), why);
                return APMF_API::kInvalidHandle;
            }
        }

        // ch.25 (ABI v21): a kIntent_CastGuard claim is REFUSED synchronously by the rules in
        // core/CastGuard.cpp RefuseReason (gate not installed, bad ival / fval, the player, ...).
        if (intent == APMF_API::kIntent_CastGuard) {
            if (const char* why = apmf::castguard::RefuseReason(actor, param)) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_IntentRule, why);
                spdlog::warn("[apmf][cast-guard] claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor), why);
                return APMF_API::kInvalidHandle;
            }
        }

        // Combat substrate (ABI v23): refused synchronously by channels/CombatSubstrate.cpp RefuseReason.
        if (intent == APMF_API::kIntent_CombatSubstrate)
            if (const char* why = apmf::combatsubstrate::RefuseReason(actor, param)) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_IntentRule, why);
                spdlog::warn("[substrate] claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor), why);
                return APMF_API::kInvalidHandle;
            }

        // ch.18 (ABI v34): refused synchronously by core/AttackSelect.cpp RefuseReason (seat not installed, the player).
        if (intent == APMF_API::kIntent_AttackSelection) {
            if (const char* why = apmf::attackselect::RefuseReason(actor)) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_IntentRule, why);
                spdlog::warn("[ch.18] claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor), why);
                return APMF_API::kInvalidHandle;
            }
        }

        // ch.29 (ABI v36): refused synchronously by core/ProjectileAim.cpp RefuseReason (seat not installed, the player).
        if (intent == APMF_API::kIntent_ProjectileAim) {
            if (const char* why = apmf::projectileaim::RefuseReason(actor)) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_IntentRule, why);
                spdlog::warn("[ch.29] claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor), why);
                return APMF_API::kInvalidHandle;
            }
        }

        // ch.30 (ABI v37): refused synchronously by core/PotionAllowance.cpp RefuseReason (seats not installed, the player).
        if (intent == APMF_API::kIntent_PotionAllowance) {
            if (const char* why = apmf::potionallowance::RefuseReason(actor)) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_IntentRule, why);
                spdlog::warn("[ch.30] claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor), why);
                return APMF_API::kInvalidHandle;
            }
        }

        // ch.32 (ABI v41): refused synchronously by core/Aversion.cpp RefuseReason (seats not installed, the player,
        // no weight or a weight outside (0, 1)).
        if (intent == APMF_API::kIntent_Aversion) {
            if (const char* why = apmf::aversion::RefuseReason(actor, param)) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_IntentRule, why);
                spdlog::warn("[ch.32] claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor), why);
                return APMF_API::kInvalidHandle;
            }
        }

        // ch.33 (ABI v45): refused synchronously by core/CombatStyle.cpp RefuseReason (seats not installed, the player,
        // no param, form 0, an unknown flag bit).
        if (intent == APMF_API::kIntent_CombatStyle) {
            if (const char* why = apmf::combatstyle::RefuseReason(actor, param)) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_IntentRule, why);
                spdlog::warn("[ch.33] claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor), why);
                return APMF_API::kInvalidHandle;
            }
        }

        // ch.26 (ABI v22): refused synchronously by core/EquipPreference.cpp RefuseReason.
        if (intent == APMF_API::kIntent_EquipPreference) {
            if (const char* why = apmf::equippref::RefuseReason(actor, param)) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_IntentRule, why);
                spdlog::warn("[ch.26] claim refused -- actor 0x{}: {}.", apmf::log::Hex(actor), why);
                return APMF_API::kInvalidHandle;
            }
        }

        // ABI v18 (review SEV-3): kCastFlag_OwnLineOfSight on the DEGENERATE RequestEx(kIntent_Cast)
        // form is REFUSED, always. That form carries no target (castTarget stays 0), so the seats
        // have no line to judge and the bit would be a silent no-op: the casts would fire with no
        // test and nothing said. The bit needs RequestCast with req.target set.
        if (intent == APMF_API::kIntent_Cast && param &&
            (static_cast<std::uint32_t>(param->ival) & APMF_API::kCastFlag_OwnLineOfSight) != 0) {
            if (dry)
                return DryRefuse(dry, APMF_API::kServeRefusal_BadRequest,
                                 "kCastFlag_OwnLineOfSight on RequestEx(kIntent_Cast): that form carries no target");
            spdlog::warn("[api] cast claim REFUSED (actor 0x{}): kCastFlag_OwnLineOfSight on RequestEx(kIntent_Cast). "
                         "That form carries no target, so there is no line to judge. Use RequestCast with "
                         "req.target set.",
                         apmf::log::Hex(actor));
            return APMF_API::kInvalidHandle;
        }

        // ABI v47: kCastFlag_FireOnce on that same degenerate form is refused for the same reason: no target, so no
        // seat answers the claim and nothing would bound it.
        if (intent == APMF_API::kIntent_Cast && param &&
            (static_cast<std::uint32_t>(param->ival) & APMF_API::kCastFlag_FireOnce) != 0) {
            if (dry)
                return DryRefuse(dry, APMF_API::kServeRefusal_BadRequest,
                                 "kCastFlag_FireOnce on RequestEx(kIntent_Cast): that form carries no target");
            spdlog::warn("[api] cast claim REFUSED (actor 0x{}): kCastFlag_FireOnce on RequestEx(kIntent_Cast). That form "
                         "carries no target, so no seat answers it and nothing would bound it. Use RequestCast.",
                         apmf::log::Hex(actor));
            return APMF_API::kInvalidHandle;
        }

        // ABI v50: kCastFlag_CarrierRow on that same degenerate form: no target, so no claim to carry. RequestCast only.
        if (intent == APMF_API::kIntent_Cast && param &&
            (static_cast<std::uint32_t>(param->ival) & APMF_API::kCastFlag_CarrierRow) != 0) {
            if (dry)
                return DryRefuse(dry, APMF_API::kServeRefusal_BadRequest,
                                 "kCastFlag_CarrierRow on RequestEx(kIntent_Cast): that form carries no target");
            spdlog::warn("[api] cast claim REFUSED (actor 0x{}): kCastFlag_CarrierRow on RequestEx(kIntent_Cast). That "
                         "form carries no target. Use RequestCast.",
                         apmf::log::Hex(actor));
            return APMF_API::kInvalidHandle;
        }

        // ABI v11: a kIntent_Cast RequestEx carrying kCastFlag_AtPosition is a
        // POSITION CAST -- a one-shot remote cast at param.pos (core/PositionCast.h).
        // It NEVER enters the control map: no claim is published, so no engine seat
        // can read it as an actor target, and it holds no facet. The handle is only a
        // label for its log lines (IsClaimLive is false for it; Release/Repoint on it
        // find nothing and do nothing). A synchronous refusal returns kInvalidHandle.
        if (intent == APMF_API::kIntent_Cast && param &&
            (static_cast<std::uint32_t>(param->ival) & APMF_API::kCastFlag_AtPosition) != 0) {
            // CONDITION 7 of INVARIANTS #0 (e) (review F2): the position cast respects the
            // ownership of the actor's cast facet. A live cast claim that would outrank a
            // driving request at this basis (a deny-only floor above it included) owns
            // the facet, and the request is REFUSED by name, synchronously.
            // A non-finite basis would compare false against every claim and slip past the
            // check below (review R2-3b), so it is refused by name first.
            if (!std::isfinite(basis)) {
                if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_BadRequest, "basis is not a finite number");
                spdlog::warn("[poscast] request REFUSED (actor 0x{}): basis is not a finite number.",
                             apmf::log::Hex(actor));
                return APMF_API::kInvalidHandle;
            }
            {
                Handle        bh = APMF_API::kInvalidHandle;
                float         bb = 0.0f;
                std::uint32_t bf = 0;
                if (CastFacetOutranks(actor, basis, bh, bb, bf)) {
                    if (dry)
                        return DryRefuse(dry, APMF_API::kServeRefusal_FacetOwned,
                                         "the actor's cast facet is owned by a claim that outranks this basis");
                    spdlog::warn("[poscast] request REFUSED (actor 0x{}, basis {}): the actor's cast facet is owned by "
                                 "{}claim h={} at basis {} -- a position cast never casts over the facet's owner. "
                                 "Release that claim, or ask at a higher basis.",
                                 apmf::log::Hex(actor), basis,
                                 (bf & APMF_API::kCastFlag_DenyHandOnly) ? "DENY-ONLY " : "", bh, bb);
                    return APMF_API::kInvalidHandle;
                }
            }
            if (dry) {   // ABI v35: the one-shot's own call-time checks, in CHECK mode (no handle, no post)
                if (apmf::poscast::Enqueue(APMF_API::kInvalidHandle, actor, basis, *param, dry))
                    dry->pending = APMF_API::kServePending_OneShot;
                return APMF_API::kInvalidHandle;
            }
            const Handle ph = m_nextHandle.fetch_add(1, std::memory_order_relaxed);
            return apmf::poscast::Enqueue(ph, actor, basis, *param) ? ph : APMF_API::kInvalidHandle;
        }

        // ABI v35: every call-time check passed. What ApplyRequest decides at the next Drain is NAMED, not guessed.
        if (dry) {
            dry->pending = DrainPending(intent, param ? static_cast<std::uint32_t>(param->ival) : 0u);
            return APMF_API::kInvalidHandle;
        }
        const Handle h = m_nextHandle.fetch_add(1, std::memory_order_relaxed);
        PendingOp op{};
        op.kind   = PendingOp::Kind::kRequest;
        op.handle = h;
        op.actor  = actor;
        op.intent = intent;
        op.basis  = basis;
        if (param) op.param = *param;   // COPY synchronously; never retain the client pointer
        // ch.22 (review F3): the claim's window runs from its own request time. Recorded before
        // the op is queued, so it exists when the claim is applied.
        if (intent == APMF_API::kIntent_CombatReentryDeny) apmf::reentrydeny::NoteRequest(h, actor);
        {
            std::scoped_lock lock(m_qmx);
            m_queue.push_back(op);
        }
        return h;
    }

    void ControlMap::EnqueueRelease(Handle handle) {
        if (handle == APMF_API::kInvalidHandle) return;
        PendingOp op{};
        op.kind   = PendingOp::Kind::kRelease;
        op.handle = handle;
        {
            std::scoped_lock lock(m_qmx);
            m_queue.push_back(op);
        }
    }

    void ControlMap::EnqueueRepoint(Handle handle, const APMF_API::APMF_Param* param) {
        if (handle == APMF_API::kInvalidHandle || !param) return;
        PendingOp op{};
        op.kind   = PendingOp::Kind::kRepoint;
        op.handle = handle;
        op.param  = *param;   // COPY synchronously; never retain the client pointer
        apmf::reentrydeny::NoteRepoint(handle);   // ch.22 (F3): a Repoint restarts that claim's window; others ignored
        {
            std::scoped_lock lock(m_qmx);
            m_queue.push_back(op);
        }
    }

    // ABI v4 (ch.8's SetSpellAllowList): attach a bounded allow-set to an existing
    // claim. `forms` is READ AND COPIED synchronously here -- APMF never retains
    // the client's pointer, same contract as RequestEx/Repoint's `param`. Clamped
    // to kMaxSpellAllowList at enqueue time (not in Apply) so the queued op itself
    // is already bounded -- no unbounded write possible downstream.
    void ControlMap::EnqueueSetSpellAllowList(Handle handle, const RE::FormID* forms, std::uint32_t count) {
        if (handle == APMF_API::kInvalidHandle) return;
        PendingOp op{};
        op.kind   = PendingOp::Kind::kSetAllowList;
        op.handle = handle;
        if (forms && count > 0) {
            op.altCount = (count < APMF_API::kMaxSpellAllowList) ? count : APMF_API::kMaxSpellAllowList;
            for (std::uint32_t i = 0; i < op.altCount; ++i) op.altForms[i] = forms[i];
        }
        // else: altCount stays 0 -- CLEARS the allow-set on Apply (forms==nullptr
        // or count==0 both mean "no allow-set").
        {
            std::scoped_lock lock(m_qmx);
            m_queue.push_back(op);
        }
    }

    // ABI v7 (ch.17's SetEquipSet): DECLARE the worn set on an existing claim.
    // Same shape and same contract as EnqueueSetSpellAllowList above: `forms` is
    // READ AND COPIED synchronously here (APMF never retains the client's pointer),
    // clamped to kMaxEquipSet at enqueue time so the queued op is already bounded.
    // forms == nullptr or count == 0 -> equipCount stays 0 -> CLEARS the
    // declaration on Apply.
    // ABI v8: the v7 form IS the v8 form with every slot = kEquipSlot_Default.
    // Packed into a bounded local (kMaxEquipSet entries -- the clamp happens here
    // too, so the local can never overflow) and handed to the one enqueue path.
    void ControlMap::EnqueueSetEquipSet(Handle handle, const RE::FormID* forms, std::uint32_t count) {
        if (handle == APMF_API::kInvalidHandle) return;
        if (!forms || count == 0) { EnqueueSetEquipSetEx(handle, nullptr, 0); return; }
        APMF_API::APMF_EquipEntry entries[APMF_API::kMaxEquipSet]{};
        const std::uint32_t n = (count < APMF_API::kMaxEquipSet) ? count : APMF_API::kMaxEquipSet;
        for (std::uint32_t i = 0; i < n; ++i) {
            entries[i].form = forms[i];
            entries[i].slot = APMF_API::kEquipSlot_Default;
        }
        // `count` (unclamped) is what the truncation log reports, so pass it on,
        // not n: EnqueueSetEquipSetEx reads only the first kMaxEquipSet entries.
        EnqueueSetEquipSetEx(handle, entries, count);
    }

    // ABI v8 (ch.17's SetEquipSetEx): the ONE enqueue path for a declaration.
    // `entries` is READ AND COPIED synchronously here (APMF never retains the
    // client's pointer), clamped to kMaxEquipSet at enqueue time so the queued op
    // is already bounded. The slot byte is copied RAW (validated at Apply, on the
    // writer thread, where the once-per-handle log lives); so are the three reserved
    // bytes, which carry an INSTANCE since ABI v25 (kEquipEntry_HasUid + a uid).
    // entries == nullptr or count == 0 -> equipCount stays 0 -> CLEARS the
    // declaration on Apply.
    void ControlMap::EnqueueSetEquipSetEx(Handle handle, const APMF_API::APMF_EquipEntry* entries, std::uint32_t count) {
        if (handle == APMF_API::kInvalidHandle) return;
        PendingOp op{};
        op.kind   = PendingOp::Kind::kSetEquipSet;
        op.handle = handle;
        op.equipRequested = entries ? count : 0;
        if (entries && count > 0) {
            op.equipCount = (count < APMF_API::kMaxEquipSet) ? count : APMF_API::kMaxEquipSet;
            for (std::uint32_t i = 0; i < op.equipCount; ++i) {
                op.equipForms[i] = entries[i].form;
                op.equipSlots[i] = entries[i].slot;
                std::memcpy(&op.equipInst[3 * i], entries[i].reserved, 3);   // ABI v25: the instance, raw
            }
        }
        {
            std::scoped_lock lock(m_qmx);
            m_queue.push_back(op);
        }
    }

    // ABI v9 (ch.17's SetEquipScope): SCOPE an existing claim's authority. `scope`
    // is READ AND COPIED synchronously here (APMF never retains the client's
    // pointer); nullptr == reset to the defaults {kEquipCat_All, 0}. The masks
    // are copied RAW (unknown bits are masked at Apply, on the writer thread,
    // where the once-per-handle log lives); the reserved words are ignored.
    void ControlMap::EnqueueSetEquipScope(Handle handle, const APMF_API::APMF_EquipScope* scope) {
        if (handle == APMF_API::kInvalidHandle) return;
        PendingOp op{};
        op.kind   = PendingOp::Kind::kSetEquipScope;
        op.handle = handle;
        if (scope) {
            op.equipOwned  = scope->owned;
            op.equipDenied = scope->denied;
        }
        // else: the PendingOp defaults ARE the reset values.
        {
            std::scoped_lock lock(m_qmx);
            m_queue.push_back(op);
        }
    }

    // ABI v33 (ch.17's SetEquipDenyItems): the PER-ITEM DENY list of an existing claim. `forms` is READ
    // AND COPIED synchronously here (APMF never retains the client's pointer), clamped to kMaxEquipDeny
    // at enqueue so the queued op is already bounded. forms == nullptr or count == 0 -> equipDenyCount
    // stays 0 -> CLEARS the list on Apply.
    void ControlMap::EnqueueSetEquipDenyItems(Handle handle, const RE::FormID* forms, std::uint32_t count) {
        if (handle == APMF_API::kInvalidHandle) return;
        PendingOp op{};
        op.kind               = PendingOp::Kind::kSetEquipDeny;
        op.handle             = handle;
        op.equipDenyRequested = forms ? count : 0;
        if (forms && count > 0) {
            op.equipDenyCount = (count < APMF_API::kMaxEquipDeny) ? count : APMF_API::kMaxEquipDeny;
            for (std::uint32_t i = 0; i < op.equipDenyCount; ++i) op.equipDenyForms[i] = forms[i];
        }
        {
            std::scoped_lock lock(m_qmx);
            m_queue.push_back(op);
        }
    }

    // ABI v5 (ch.8b, kIntent_Cast): claim the cast-EXECUTION facet for a bounded
    // window. Mirrors EnqueueRequest's shape (allocate a handle synchronously,
    // enqueue a POD op applied at the next Drain) but carries the rich cast payload.
    // `req` is COPIED synchronously here -- APMF never retains the client pointer.
    // Any FromPackage extraction happens LATER on the writer thread inside
    // ApplyRequest (form lookups are legal there, not here off-thread).
    Handle ControlMap::EnqueueCast(RE::FormID actor, float basis,
                                   const APMF_API::APMF_CastRequest* req, ServeCheck* dry) {
        if (const char* why = NoDrainReason()) {
            if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_NoDrain, why);
            return RefuseNoDrain(actor, "RequestCast", why);
        }
        if (!Registry::Get().ChannelForIntent(APMF_API::kIntent_Cast)) {
            if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_NoChannel, "no channel serves kIntent_Cast");
            spdlog::warn("[api] RequestCast REFUSED -- no channel serves kIntent_Cast (actor 0x{}).",
                         apmf::log::Hex(actor));
            return APMF_API::kInvalidHandle;
        }
        // ABI v11: APMF_CastRequest has no position field, so a position cast cannot
        // ride RequestCast. Refused by name rather than run as an actor-target claim.
        if (req && (req->flags & APMF_API::kCastFlag_AtPosition) != 0) {
            if (dry)
                return DryRefuse(dry, APMF_API::kServeRefusal_BadRequest,
                                 "kCastFlag_AtPosition on RequestCast (APMF_CastRequest has no point)");
            spdlog::warn("[api] RequestCast REFUSED (actor 0x{}): kCastFlag_AtPosition needs a point, and "
                         "APMF_CastRequest has none. Send a position cast through RequestEx with "
                         "param.form = the spell, param.ival = kCastFlag_AtPosition, param.pos = the point.",
                         apmf::log::Hex(actor));
            return APMF_API::kInvalidHandle;
        }
        // ABI v18: kCastFlag_OwnLineOfSight needs the line-of-sight service (see EnqueueRequest).
        if (req && (req->flags & APMF_API::kCastFlag_OwnLineOfSight) != 0 && !apmf::sightline::Armed()) {
            if (dry) return DryRefuse(dry, APMF_API::kServeRefusal_NotInstalled, apmf::sightline::NotArmedReason());
            spdlog::warn("[api] RequestCast REFUSED (actor 0x{}): kCastFlag_OwnLineOfSight is set but the "
                         "line-of-sight service is not armed ({}); the client keeps its own test.",
                         apmf::log::Hex(actor), apmf::sightline::NotArmedReason());
            return APMF_API::kInvalidHandle;
        }
        // ABI v42: kCastFlag_CorpseTarget is served by the Reanimate caster's seats only (core/ReanimateSeat.cpp).
        if (req && (req->flags & APMF_API::kCastFlag_CorpseTarget) != 0) {
            const char* bad = !apmf::reanimateseat::Installed()                              ? apmf::reanimateseat::NotInstalledReason()
                              : req->target == 0 || req->target == actor                     ? "kCastFlag_CorpseTarget needs target = the corpse (not 0, not the actor)"
                              : (req->flags & APMF_API::kCastFlag_DenyHandOnly) != 0         ? "kCastFlag_CorpseTarget with kCastFlag_DenyHandOnly (a deny-only claim drives nothing)"
                                                                                             : nullptr;
            if (bad) {
                const auto code = apmf::reanimateseat::Installed() ? APMF_API::kServeRefusal_BadRequest
                                                                   : APMF_API::kServeRefusal_NotInstalled;
                if (dry) return DryRefuse(dry, code, bad);
                spdlog::warn("[api] RequestCast REFUSED (actor 0x{}): kCastFlag_CorpseTarget -- {}.",
                             apmf::log::Hex(actor), bad);
                return APMF_API::kInvalidHandle;
            }
        }
        // ABI v47: kCastFlag_FireOnce (core/CastSeats.cpp FIRE ONCE).
        if (req && (req->flags & APMF_API::kCastFlag_FireOnce) != 0) {
            const bool  armed = apmf::castseats::FireOnceArmed();
            const char* bad   = !armed ? apmf::castseats::FireOnceNotArmedReason()
                                : (req->flags & APMF_API::kCastFlag_DenyHandOnly) != 0
                                    ? "kCastFlag_FireOnce with kCastFlag_DenyHandOnly (a deny-only claim drives nothing)"
                                    : nullptr;
            if (bad) {
                if (dry) return DryRefuse(dry, armed ? APMF_API::kServeRefusal_BadRequest : APMF_API::kServeRefusal_NotInstalled, bad);
                spdlog::warn("[api] RequestCast REFUSED (actor 0x{}): kCastFlag_FireOnce -- {}.", apmf::log::Hex(actor), bad);
                return APMF_API::kInvalidHandle;
            }
        }
        // ABI v50: kCastFlag_CarrierRow (core/CarrierLogic.h RefuseFlags; flags and atomics only, any thread).
        if (req && (req->flags & APMF_API::kCastFlag_CarrierRow) != 0) {
            const bool  armed = apmf::castclassify::CarrierArmed();
            const char* bad   = !armed ? apmf::castclassify::CarrierNotArmedReason() : apmf::carrier::RefuseFlags(req->flags);
            if (bad) {
                if (dry) return DryRefuse(dry, armed ? APMF_API::kServeRefusal_BadRequest : APMF_API::kServeRefusal_NotInstalled, bad);
                spdlog::warn("[api] RequestCast REFUSED (actor 0x{}): kCastFlag_CarrierRow -- {}.", apmf::log::Hex(actor), bad);
                return APMF_API::kInvalidHandle;
            }
        }
        if (dry) {   // ABI v35: every call-time check passed; ApplyRequest's Drain-time refusals are named
            dry->pending = DrainPending(APMF_API::kIntent_Cast, req ? req->flags : 0u);
            return APMF_API::kInvalidHandle;
        }
        const Handle h = m_nextHandle.fetch_add(1, std::memory_order_relaxed);
        PendingOp op{};
        op.kind   = PendingOp::Kind::kCast;
        op.handle = h;
        op.actor  = actor;
        op.intent = APMF_API::kIntent_Cast;
        op.basis  = basis;
        if (req) {
            op.param.form  = req->spell;                        // form = spell (or the package if FromPackage)
            op.param.ival  = static_cast<std::int32_t>(req->flags);   // keep param.ival == castFlags (degenerate-form parity)
            op.castProxy   = req->proxy;
            op.castTarget  = req->target;
            op.castFlags   = req->flags;
            op.ttlMs       = req->ttlMs;
        }
        {
            std::scoped_lock lock(m_qmx);
            m_queue.push_back(op);
        }
        return h;
    }

    // ---- Writer thread ONLY (Drain/ApplyRequest/ApplyRelease/ApplyRepoint/
    // ApplySetSpellAllowList/ReleaseAll/Clear). OnActorUpdate below is the
    // exception -- ANY thread. ----

    void ControlMap::Drain() {
        // Move the queued ops out under the lock, then apply them lock-free.
        std::vector<PendingOp> ops;
        {
            std::scoped_lock lock(m_qmx);
            if (m_queue.empty()) { /* fall through to the sweep */ }
            else ops.swap(m_queue);
        }

        // Cheap READ-ONLY pre-check against the currently-published map: is there
        // any work at all this frame? Avoids the deep copy-on-write below on the
        // (common) no-op frame -- ops empty AND nothing unloaded -- so a truly quiet
        // frame allocates nothing at all, not even the working copy.
        if (ops.empty()) {
            bool anyWork = false;
            const auto nowMs = apmf::clock::MonotonicMs();
            for (const auto& kv : *m_current) {
                if (!kv.second.handle.get()) { anyWork = true; break; }   // unloaded -> sweep
                // A bounded cast claim whose window elapsed needs an auto-release pass
                // even with no queued op (design.md §5a TTL, NOT a re-assert loop).
                for (const auto& cc : kv.second.channels) {
                    for (const auto& cl : cc.claims) {
                        if (cl.expiresMs != 0 && nowMs >= cl.expiresMs) { anyWork = true; break; }
                    }
                    if (anyWork) break;
                }
                if (anyWork) break;
            }
            if (!anyWork) return;
        }

        // RCU: build a private working copy of the last-published snapshot -- only
        // reached when there's real work (an op arrived, or something unloaded).
        // Deep-copies the (small, controlled-NPCs-only) map -- cheap -- and is
        // published ONLY if something actually changed.
        MapType next = *m_current;
        bool changed = false;
        for (const auto& op : ops) {
            switch (op.kind) {
            case PendingOp::Kind::kRequest:      changed |= ApplyRequest(op, next);                  break;
            case PendingOp::Kind::kRelease:      changed |= ApplyRelease(op.handle, next);           break;
            case PendingOp::Kind::kRepoint:      changed |= ApplyRepoint(op.handle, op.param, next); break;
            case PendingOp::Kind::kSetAllowList: changed |= ApplySetSpellAllowList(op.handle, op.altForms, op.altCount, next); break;
            case PendingOp::Kind::kCast:         changed |= ApplyRequest(op, next);                  break;   // ch.8b -- ApplyRequest handles the cast branch
            case PendingOp::Kind::kSetEquipSet:  changed |= ApplySetEquipSet(op.handle, op.equipForms, op.equipSlots, op.equipInst, op.equipCount, op.equipRequested, next); break;   // ch.17
            case PendingOp::Kind::kSetEquipScope: changed |= ApplySetEquipScope(op.handle, op.equipOwned, op.equipDenied, next); break;   // ch.17, ABI v9
            case PendingOp::Kind::kSetEquipDeny:  changed |= ApplySetEquipDeny(op.handle, op.equipDenyForms, op.equipDenyCount, op.equipDenyRequested, next); break;   // ch.17, ABI v33
            }
        }

        // TTL expiry pass (ch.8b, design.md §5a): auto-RELEASE -- the opposite of a
        // re-assert -- every bounded cast claim whose window has elapsed, so a
        // crashed/forgetful client can never leave a standing cast hold. Collect
        // first (do not mutate `next` while iterating it), then ApplyRelease each.
        {
            const auto nowMs = apmf::clock::MonotonicMs();
            std::vector<std::pair<Handle, RE::FormID>> expired;
            for (const auto& [fid, ctl] : next) {
                for (const auto& cc : ctl.channels) {
                    for (const auto& cl : cc.claims) {
                        if (cl.expiresMs != 0 && nowMs >= cl.expiresMs)
                            expired.emplace_back(cl.handle, fid);
                    }
                }
            }
            for (const auto& [h, fid] : expired) {
                if (ApplyRelease(h, next)) {
                    changed = true;
                    spdlog::info("[ch.8b] cast claim 0x{} expired (h={}) -- auto-released.",
                                 apmf::log::Hex(fid), h);
                }
            }
        }

        // Sweep controlled NPCs that have unloaded (they stop calling OnActorUpdate,
        // so only this periodic pass reclaims them). Cheap: iterates the (small)
        // control map, never all NPCs.
        for (auto it = next.begin(); it != next.end();) {
            auto& ctl = it->second;
            if (ctl.handle.get()) { ++it; continue; }
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(it->first);   // may be null
            for (auto& cs : ctl.channels) {
                if (cs.channel) cs.channel->Release(it->first, actor);
                for (auto& c : cs.claims) {
                    m_index.erase(c.handle);
                    if (c.castProxyRef) PostProxyUnref(it->first, c.castProxy);   // every claim gives back its own ref
                }
            }
            spdlog::info("[ctl] 0x{} unloaded -- released {} channel(s), dropped from control.",
                         apmf::log::Hex(it->first), ctl.channels.size());
            it = next.erase(it);
            changed = true;
        }

        if (changed) Publish(std::move(next));
        // else: `next` is discarded here -- zero reader-visible churn, no publish.
    }

    bool ControlMap::ApplyRequest(const PendingOp& op, MapType& map) {
        auto* channel = Registry::Get().ChannelForIntent(op.intent);
        if (!channel) return false;   // (already checked at enqueue; defensive) DRAIN-DROP SITE: keep DrainPending in step

        auto* actor = RE::TESForm::LookupByID<RE::Actor>(op.actor);
        if (!actor) {
            spdlog::warn("[ctl] request h={} ignored -- actor 0x{} not found/loaded.",
                         op.handle, apmf::log::Hex(op.actor));
            return false;   // DRAIN-DROP SITE: keep DrainPending in step (kServePending_ActorLoaded)
        }

        // ch.8b (kIntent_Cast): resolve the effective spell/target, extract a
        // FromPackage request, and stamp a bounded TTL -- all BEFORE map[op.actor]
        // creates an entry, so a refusal leaves NO spurious NpcCtl behind. APMF makes
        // NO cast write here; it only records the claim the gates will read.
        APMF_API::APMF_Param effParam   = op.param;
        RE::FormID           castProxy  = 0;
        RE::FormID           castTarget = 0;
        std::uint32_t        castFlags  = 0;
        std::uint64_t        expiresMs  = 0;
        // The clamped TTL actually granted below -- stored on the Claim so
        // ApplyRepoint can renew the window with this claim's OWN length (see
        // Claim::ttlMs in core/ControlMap.h). 0 for every non-cast claim.
        std::uint32_t        castTtlMs  = 0;
        RE::ActorHandle      castTargetHandle{};
        // The form the CLIENT named, when the claim ends up storing a DIFFERENT one
        // (kCastFlag_FromPackage only -- see Claim::castSrcForm in core/ControlMap.h).
        // 0 for every other claim, whose stored form IS the client's own.
        RE::FormID           castSrcForm = 0;
        // True once castproxy::Acquire handed this claim a pooled proxy: the claim
        // then owns one ref on it (Claim::castProxyRef in core/ControlMap.h).
        bool                 castProxyRef = false;
        // ABI v50: true once a CARRIER-kind pool copy was acquired for this claim (Claim::castCarrier).
        bool                 castCarrier  = false;
        // feat/per-hand-cast-claims: handles of conflicting kIntent_Cast claims a
        // WINNING dual-vs-single-hand collision (below) must evict once the new
        // claim is actually inserted -- populated in the early conflict check,
        // consumed right before `cc->claims.push_back(newClaim)` (Phase 2), AFTER
        // the new claim's own proxy Acquire, so a proxy the two share keeps a ref
        // throughout (core/CastProxy.cpp's pool is ref-counted per owner + spell + hand).
        std::vector<Handle> toEvict;
        if (op.intent == APMF_API::kIntent_Cast) {
            // Flags: the kCast op carries them in castFlags; a degenerate
            // RequestEx(kIntent_Cast) carries them in param.ival (kept in parity).
            castFlags  = (op.kind == PendingOp::Kind::kCast) ? op.castFlags
                                                             : static_cast<std::uint32_t>(op.param.ival);
            castProxy  = op.castProxy;
            castTarget = op.castTarget;
            RE::FormID spell = op.param.form;

            // ---- DENY-ONLY HAND CLAIM (kCastFlag_DenyHandOnly, 2026-09-06) ----
            // The client claimed this hand purely to DENY it: it drives nothing
            // there and the engine is never asked to arm anything. DECLARE ->
            // ENFORCE (CLAUDE.md principle 4): the driven form, the proxy and the
            // target are forced to NONE here, at the one place a claim is built, so
            // "drives nothing" is a property of the stored claim rather than a rule
            // every downstream reader has to remember. That single fact is what
            // makes every cast SEAT skip this claim for free -- they all key on a
            // driven form (TryGetCastSeatClaimForForm ignores a 0 driven form) or on
            // a resolved target handle (which stays invalid because castTarget is 0),
            // so none of them can ever seat, drive or classify for it. No
            // delivery-flip proxy is minted either (the mint below is gated on a
            // resolved target). The DENY half is the whole point and is untouched:
            // the claim still occupies its hand, so core/Allowance.cpp's per-hand
            // reads deny every other spell/staff competing for that hand.
            const bool denyHandOnly = (castFlags & APMF_API::kCastFlag_DenyHandOnly) != 0;
            if (denyHandOnly) {
                if (spell != 0 || castProxy != 0 || castTarget != 0) {
                    spdlog::info("[ch.8b] 0x{} deny-only hand claim (h={}) also carried spell 0x{} / proxy "
                                 "0x{} / target 0x{} -- all IGNORED. A kCastFlag_DenyHandOnly claim drives "
                                 "NOTHING by definition; it only denies the hand to everything else.",
                                 apmf::log::Hex(op.actor), op.handle, apmf::log::Hex(spell),
                                 apmf::log::Hex(castProxy), apmf::log::Hex(castTarget));
                }
                spell      = 0;
                castProxy  = 0;
                castTarget = 0;
            } else if (CastDrainReadsPackage(castFlags)) {   // == FromPackage here (denyHandOnly is false)
                RE::FormID outSpell = 0, outTarget = 0;
                if (!apmf::castcompose::ExtractFromPackage(op.param.form, outSpell, outTarget)) {
                    spdlog::warn("[ch.8b] cast-from-package: no spell input on 0x{} -- REFUSED "
                                 "(op dropped; package never run/offered/evaluated). The client "
                                 "should pass the spell directly.", apmf::log::Hex(op.param.form));
                    // DRAIN-DROP SITE: keep DrainPending in step (kServePending_CastFromPackage)
                    return false;   // handle was never registered in m_index -> never dangling
                }
                spell = outSpell;
                if (castTarget == 0) castTarget = outTarget;   // client's own target wins if it named one
                // Remember the PACKAGE the client named. The claim is about to store
                // the EXTRACTED spell instead, a FormID the client never sees, so
                // without this a plain Repoint heartbeat -- which necessarily carries
                // the package -- reads as a spell SWAP in ApplyRepoint and is refused
                // loudly on every call (F5-2). See Claim::castSrcForm.
                castSrcForm = op.param.form;
            }
            effParam.form = spell;
            std::uint32_t ttl = (op.kind == PendingOp::Kind::kCast) ? op.ttlMs : 0;
            if (ttl == 0) ttl = APMF_API::kCastDefaultTtlMs;
            if (ttl > APMF_API::kCastMaxTtlMs) ttl = APMF_API::kCastMaxTtlMs;
            expiresMs = apmf::clock::MonotonicMs() + ttl;
            castTtlMs = ttl;   // the GRANTED (already-clamped) length ApplyRepoint renews with

            // ---- DUAL vs SINGLE-HAND MUTUAL EXCLUSIVITY (feat/per-hand-cast-claims)
            // Two concurrent kIntent_Cast claims on one actor now coexist when they
            // occupy DIFFERENT hands (kCastFlag_LeftHand vs the right-hand default) --
            // see ApplyRequest's tail and the *ForHand/*ForForm reads below. A
            // kCastFlag_DualCast claim occupies BOTH hands at once, so it can NEVER
            // coexist with a left- or right-hand single-hand claim: arbitrate the
            // collision by basis (same rule as everywhere else), but the LOSER is
            // REFUSED outright here -- never left in the claims list as a non-owning
            // claim waiting for the winner to release (that would be the same
            // silent-coexistence-of-incompatible-claims bug class this whole pass
            // exists to close). Same-shape claims (two lefts, two rights, or two
            // duals) are NOT touched by this block -- they keep the normal
            // non-exclusive basis arbitration every other channel already uses.
            // Checked BEFORE the target-resolve/proxy-mint work below so a claim
            // that is about to be refused never wastes a delivery-flip mint.
            //
            // DENY-ONLY CLAIMS ARE OUTSIDE THIS COLLISION, IN BOTH DIRECTIONS
            // (2026-09-06). The exclusivity above is about two claims wanting the
            // engine to ARM different things in overlapping hands. A
            // kCastFlag_DenyHandOnly claim asks the engine to arm nothing at all --
            // its spell, proxy and target are 0 by construction -- so it cannot
            // collide with anything, and treating it as a single-hand claim produced
            // two real breakages:
            //   * a higher-basis DUAL claim marked the standing floor `toEvict`, and
            //     Phase 2 erased it -- so the floored hand REOPENED for a full client
            //     tick after every dual cast, which is precisely the recurring
            //     unclaimed-gap class (RC2) the floor exists to remove;
            //   * a floor requested while a dual claim stands was REFUSED at
            //     `op.basis <= bestConflictBasis`, and (mirror image) a standing floor
            //     REFUSED an incoming dual claim outright at the same test -- so with a
            //     client using one uniform basis for every claim, a follower with a
            //     floor standing could never dual-cast at all.
            // Coexistence is harmless because the per-hand readers already rank the
            // two correctly with the shared comparator: on the hand the dual claim
            // occupies it outranks (or, at an equal basis, displaces) the floor, and
            // when it ends the floor is still standing underneath with no gap.
            {
                const bool newIsDual = IsDualCastFlags(castFlags);
                if (auto npcIt = map.find(op.actor); CastDrainCollides(castFlags) && npcIt != map.end()) {
                    for (const auto& cc2 : npcIt->second.channels) {
                        if (cc2.channel != channel) continue;
                        float bestConflictBasis = 0.0f;
                        bool  anyConflict       = false;
                        for (const auto& cl : cc2.claims) {
                            if (cl.castFlags & APMF_API::kCastFlag_DenyHandOnly) continue;   // drives nothing -- cannot collide
                            if (IsDualCastFlags(cl.castFlags) == newIsDual) continue;   // same shape -- not this collision
                            if (!anyConflict || cl.basis > bestConflictBasis) bestConflictBasis = cl.basis;
                            anyConflict = true;
                        }
                        if (!anyConflict) break;
                        if (op.basis <= bestConflictBasis) {
                            spdlog::warn("[ch.8b] 0x{} {}-cast claim (h={}, basis {:.1f}) REFUSED -- conflicts "
                                         "with an existing {}-cast claim (basis {:.1f}); a dual-cast and a "
                                         "single-hand claim cannot coexist on one actor (arbitrated by basis, "
                                         "the loser is refused outright, never silently merged/replaced).",
                                         apmf::log::Hex(op.actor), newIsDual ? "dual" : "single-hand", op.handle,
                                         op.basis, newIsDual ? "single-hand" : "dual", bestConflictBasis);
                            // DRAIN-DROP SITE: keep DrainPending in step (kServePending_CastHandCollision)
                            return false;   // handle was never registered in m_index -> never dangling
                        }
                        // The new claim wins the collision -- remember every conflicting
                        // claim's HANDLE (not index: nothing reorders `cc2.claims` between
                        // now and Phase 2, but a handle survives that better than an index
                        // would if this logic ever moves) for eviction in Phase 2, once the
                        // new claim's own castProxy is finally resolved.
                        for (const auto& cl : cc2.claims) {
                            if (cl.castFlags & APMF_API::kCastFlag_DenyHandOnly) continue;   // never evict a floor
                            if (IsDualCastFlags(cl.castFlags) != newIsDual) toEvict.push_back(cl.handle);
                        }
                        break;
                    }
                }
            }

            // ---- DENY-ONLY BASIS: THE TIE IS NOW ENFORCED; A STRICT INVERSION
            // IS STILL THE CLIENT'S CALL, AND IS STILL SAID OUT LOUD (2026-09-06) ----
            // The EQUAL-basis case is no longer a contract the client has to remember:
            // ControlMap.h::BetterClaim -- the ONE comparator every winner-selection
            // in this class now uses -- makes a deny-only claim LOSE to a driving one
            // at an equal basis. That is enforcement of a fact the client declared
            // (the flag says this claim drives nothing), not a rank APMF invented, and
            // it is what makes the flag usable by a client that issues every claim at
            // one uniform basis: a floor issued FIRST no longer denies the gambit that
            // follows it.
            //
            // What is NOT decided for the client is a STRICT inversion -- a floor
            // requested at a basis genuinely ABOVE a driving claim. There the client
            // really did say "this hand stays shut, outranking that cast", so the
            // floor wins and APMF re-ranks nothing. But that is also EXACTLY the
            // failure that is hardest to read from a log (a follower with two valid
            // gambits casting one and then standing still, because its own floor
            // outranks its own cast), so it is detected here, at claim time, and said
            // loudly (CLAUDE.md principles 5 and 7 -- observe it, never mask it). The
            // outcome is DEFINED in both cases; this warn reports a defined outcome
            // the client is unlikely to have wanted, it does not report an undefined
            // one.
            //
            // The check is deliberately NOT hand-scoped: the actor-wide seat reads
            // (TryGetCastSeatClaim -- core/EquipGate.cpp's rescore-dirty trigger,
            // core/CastClassify.cpp's diagnostic) pick the actor-wide best claim, so a
            // floor that outranks a DRIVING claim on the OTHER hand masks those too.
            {
                const auto nowMs = apmf::clock::MonotonicMs();
                if (auto npcIt = map.find(op.actor); npcIt != map.end()) {
                    for (const auto& cc2 : npcIt->second.channels) {
                        if (cc2.channel != channel) continue;
                        for (const auto& cl : cc2.claims) {
                            if (cl.expiresMs != 0 && nowMs >= cl.expiresMs) continue;   // already gone
                            const bool clDenyOnly = (cl.castFlags & APMF_API::kCastFlag_DenyHandOnly) != 0;
                            if (clDenyOnly == denyHandOnly) continue;   // only a floor-vs-driver pair matters
                            const float floorBasis  = denyHandOnly ? op.basis : cl.basis;
                            const float driveBasis  = denyHandOnly ? cl.basis : op.basis;
                            // <= : an EQUAL basis is now DEFINED in the driver's favour
                            // by ControlMap.h::BetterClaim, so it is no longer a
                            // violation and no longer warned about. Only a floor
                            // STRICTLY above a driving claim actually self-denies.
                            if (floorBasis <= driveBasis) continue;
                            spdlog::warn("[ch.8b] 0x{} DENY-ONLY FLOOR OUTRANKS A LIVE CAST: the deny-only "
                                         "hand claim (basis {:.1f}) is STRICTLY ABOVE a live DRIVING cast "
                                         "claim (basis {:.1f}) on this actor, so the floor wins the "
                                         "arbitration and the client is about to deny its OWN cast (the "
                                         "follower will hold the hand and cast nothing). That outcome is "
                                         "DEFINED, not undefined -- APMF is doing exactly what the bases "
                                         "asked for -- but it is almost never what a client wants. Request "
                                         "the deny-only floor at a basis AT OR BELOW your real cast claims: "
                                         "at an EQUAL basis the driving claim now wins automatically. See "
                                         "kCastFlag_DenyHandOnly in APMF_API.h. Nothing is re-ranked or "
                                         "refused here; the claim stands as asked.",
                                         apmf::log::Hex(op.actor), floorBasis, driveBasis);
                        }
                        break;
                    }
                }
            }

            // ---- Resolve the target ONCE, here, on the WRITER thread ------------
            // The engine seats (core/CastSeats.cpp) run on the COMBAT thread, where a
            // `TESForm::LookupByID` would take the engine's own forms-map lock. This is
            // the seat where form lookups are already legal, so the FormID is resolved
            // to a native ActorHandle now and the seats pay only a handle-table read.
            // An unresolvable/non-actor target leaves the handle invalid -- the seats
            // then behave exactly as they do for a dead target (0x0A hands back nothing
            // to redirect, 0x07 stops the channel), never a guess.
            //
            // ---- A SELF CLAIM NAMES THE CLAIMANT (APMF-B39, 2026-09-29) -----------
            // APMF_CastRequest::target documents 0 as SELF, and that is how a client
            // says "cast this on yourself". (What MFO sends that way today: its
            // non-restoration kSelf concentration self casts, e.g. Detect Life/Dead
            // or a cloak. MFO's self HEALS go the direct road since 2026-09-21 and
            // reach APMF only once MFO's animated-heal phase 2 lands.) It used to
            // stay 0 here, so no handle was resolved, and every seat needs one:
            // ClaimNamesThisCast (core/CastSeats.cpp) chained 0x06/0x0A/0x07/0x0D
            // to native, 0x0F never answered YES (the vanilla should-restore test
            // ran instead), and 0x0F's deny-complete stayed OFF for the claimed hand
            // (core/EquipGate.cpp needs hasHandSeat || handDenyOnly), so the AI could
            // arm another spell into it. A self claim now names the claimant's OWN
            // FormID, and the resolution just below gives it the claimant's handle.
            // Every seat then serves it as it serves an ally claim. No proxy is
            // minted for it: the mint below requires castTarget != op.actor.
            //
            // kSelf DELIVERY ONLY (review F1/F2). A kSelf spell claimed at the caster
            // lands on the caster: FindTargets' Self branch takes desiredTarget, which
            // 0x0A feeds with this very handle, else the caster (corrected 2026-10-06,
            // APMF-B62 -- it does read desiredTarget), and 0x0D never
            // builds for it (49081 builds the aim controller only for kAimed /
            // kTargetActor). For any OTHER delivery, a self handle would make the
            // Offensive seats aim the spell AT THE CASTER (0x0A self handle, 0x0D
            // self aim override): a ray that can never hit its own shooter, a hand
            // stuck on a spell that never fires, or a kTargetActor spell applied to
            // the claimant. So a non-kSelf spell claimed at target 0 keeps target 0
            // exactly as before APMF-B39 (no handle, the seats chain to native, the
            // AI aims it at its own target) and is logged, rate-limited.
            // Same LookupByID<SpellItem> + GetDelivery pair as the proxy mint below.
            //
            // RequestCast only (Kind::kCast): the degenerate RequestEx(kIntent_Cast)
            // form is documented as carrying NO target (APMF_API.h kIntent_Cast) and
            // keeps that meaning. A deny-only claim keeps target 0 (it drives nothing
            // and must never seat), and a claim that names no spell has nothing to
            // serve. Done AFTER the FromPackage extraction so a package's own target
            // still wins over "self". Runtime-independent (a FormID and a handle, on
            // the writer thread), so 1.6.1170 and 1.5.97 take the same line.
            if (op.kind == PendingOp::Kind::kCast && !denyHandOnly && spell != 0 && castTarget == 0) {
                auto* selfSp = RE::TESForm::LookupByID<RE::SpellItem>(spell);
                // feat/apmf-buff-summon-seats (86e3dvkwm): a SUMMON / REANIMATE spell names no recipient
                // either -- its caster type places it -- so target 0 resolves to the claimant too. The
                // seats keep the engine's own placement for it (core/CastSeats.cpp NativePlacement:
                // 0x0A / 0x0D chain native for a self target on a non-kSelf spell).
                const bool placement = selfSp && selfSp->GetDelivery() != RE::MagicSystem::Delivery::kSelf &&
                                       apmf::castclassify::IsPlacementSpell(selfSp);
                if (selfSp && (selfSp->GetDelivery() == RE::MagicSystem::Delivery::kSelf || placement)) {
                    castTarget = op.actor;
                    if (SelfClaimLogDue(op.actor, spell)) {
                        spdlog::info("[ch.8b] 0x{} SELF cast claim (h={}, spell 0x{}, {}, target 0 = self): "
                                     "resolved to the claimant's own handle, so the seats (0x0F YES + "
                                     "deny-complete, 0x06, 0x0A, 0x07) serve it exactly as they serve an ally claim{}.",
                                     apmf::log::Hex(op.actor), op.handle, apmf::log::Hex(spell),
                                     placement ? "summon/reanimate" : "kSelf",
                                     placement ? " (0x0A/0x0D keep the engine's own placement)" : "");
                    }
                } else if (SelfClaimLogDue(op.actor, spell)) {
                    spdlog::warn("[ch.8b] 0x{} cast claim (h={}, spell 0x{}) names target 0 = self, but the spell's "
                                 "delivery is {} (not kSelf; -1 = not a SpellItem): left UNRESOLVED as before APMF-B39, so the seats will "
                                 "not serve it (no 0x0F YES / deny-complete) and the AI aims it at its own target. "
                                 "(A self cast of an aimed / touch / target-actor BUFF names the claimant's own FormID "
                                 "instead: it then drives a self-flip proxy.)",
                                 apmf::log::Hex(op.actor), op.handle, apmf::log::Hex(spell),
                                 selfSp ? static_cast<int>(selfSp->GetDelivery()) : -1);
                }
            }
            // ABI v42: kCastFlag_CorpseTarget is read by the Reanimate caster's seats only. On a spell with
            // no Reanimate effect nothing reads it; say so once per claim (the claim is otherwise unchanged).
            if (op.kind == PendingOp::Kind::kCast && (castFlags & APMF_API::kCastFlag_CorpseTarget) != 0 && spell != 0) {
                auto* csp = RE::TESForm::LookupByID<RE::SpellItem>(spell);
                if (!csp || !apmf::castclassify::IsReanimateSpell(csp))
                    spdlog::warn("[ch.8b] 0x{} cast claim (h={}, spell 0x{}) sets kCastFlag_CorpseTarget but the spell "
                                 "has no Reanimate effect: the bit does nothing here (only the Reanimate caster reads it).",
                                 apmf::log::Hex(op.actor), op.handle, apmf::log::Hex(spell));
            }
            // ABI v47: a Reanimate spell is served by the corpse seat only, so without kCastFlag_CorpseTarget no seat
            // reads the bit on it.
            if (op.kind == PendingOp::Kind::kCast && (castFlags & APMF_API::kCastFlag_FireOnce) != 0 &&
                (castFlags & APMF_API::kCastFlag_CorpseTarget) == 0 && spell != 0) {
                auto* fsp = RE::TESForm::LookupByID<RE::SpellItem>(spell);
                if (fsp && apmf::castclassify::IsReanimateSpell(fsp))
                    spdlog::warn("[ch.8b] 0x{} cast claim (h={}, spell 0x{}) sets kCastFlag_FireOnce on a Reanimate spell "
                                 "without kCastFlag_CorpseTarget: if the engine builds its Reanimate caster the bit does "
                                 "nothing (the engine's own rules decide).",
                                 apmf::log::Hex(op.actor), op.handle, apmf::log::Hex(spell));
            }
            if (castTarget != 0) {
                if (auto* tgt = RE::TESForm::LookupByID<RE::Actor>(castTarget)) {
                    castTargetHandle = tgt->GetHandle();
                } else if ((castFlags & APMF_API::kCastFlag_CorpseTarget) != 0) {
                    // review F1 (b96edf0): never "the AI keeps its own target" for a corpse claim. The
                    // Reanimate seats (core/ReanimateSeat.cpp) answer NO for it while it stands.
                    spdlog::error("[ch.8b] cast claim on 0x{} (h={}): kCastFlag_CorpseTarget, but target 0x{} is not a "
                                  "loadable Actor. The claim is kept and can NEVER cast: the Reanimate seats answer NO "
                                  "and remove the engine's own corpse pick while it stands. Release it or let its TTL "
                                  "end it.",
                                  apmf::log::Hex(op.actor), op.handle, apmf::log::Hex(castTarget));
                } else {
                    spdlog::warn("[ch.8b] cast claim on 0x{}: target 0x{} is not a loadable Actor -- "
                                 "the seats will not redirect (the AI keeps its own target).",
                                 apmf::log::Hex(op.actor), apmf::log::Hex(castTarget));
                }
            }

            // ---- ABI v50 CARRIER ROW: decide whether the bit does anything for this spell (H-C1 plan 1.2 step 1).
            // Decided BEFORE the flip blocks: the kind is part of the pool key, so a flip copy minted below must be
            // minted as a carrier already (it cannot be marked after the fact). When the bit does nothing the claim
            // stands on its native row, one WARN per (actor, spell): no drop, so DrainPending is unchanged.
            bool wantCarrier = false;
            if (op.kind == PendingOp::Kind::kCast && (castFlags & APMF_API::kCastFlag_CarrierRow) != 0 && !denyHandOnly &&
                spell != 0 && castTargetHandle) {
                auto*       csp     = RE::TESForm::LookupByID<RE::SpellItem>(spell);
                const char* nothing = !csp                                             ? "the form is not a SpellItem"
                                      : castProxy != 0                                 ? "the client brought its own proxy (Harbinger did not mint it, it cannot be marked)"
                                      : apmf::castclassify::IsPlacementSpell(csp)      ? "it is a placement spell (Summon / Reanimate keep their native rows and placement)"
                                      : apmf::castclassify::SpellHealShaped(csp)       ? "an effect is heal shaped (the heal road owns it)"
                                                                                       : nullptr;
                if (!nothing) {
                    wantCarrier = true;
                } else if (CarrierLogDue(op.actor, spell, 1)) {
                    spdlog::warn("[ch.8b carrier] 0x{} cast claim (h={}, spell 0x{}) sets kCastFlag_CarrierRow, but {}: the "
                                 "bit does nothing, the claim stands on its native row.",
                                 apmf::log::Hex(op.actor), op.handle, apmf::log::Hex(spell), nothing);
                }
            }

            // ---- kSelf DELIVERY FLIP: mint + transient-teach the proxy ----------
            // A kSelf spell claimed at an ally is driven through a delivery-flipped
            // kTargetActor COPY the AI selects instead -- the field-proven ally road.
            // CORRECTED 2026-10-06 (review F6, APMF-B62): this used to say the Self
            // branch "never reads desiredTarget". It does: FindTargets' Self branch
            // (AE 0x5BC98A / SE 0x54D508 / 1.7.104 0x5CB4D1) takes desiredTarget (+0x20)
            // when it is an Actor, else the caster, and seat 0x0A feeds desiredTarget
            // (AE 0x89EE30 -> 0x5BB720 -> SetDesiredTarget 0x5BE720). Whether the
            // un-proxied kSelf form would land on the ally is unproven, so the proven
            // road is kept. Minted
            // HERE, before the claim is published, so a seat can never see a claim
            // naming a proxy the actor does not yet know (core/CastProxy.h). A client
            // that fabricated its OWN proxy (req.proxy != 0) is left alone.
            if (castProxy == 0 && castTargetHandle && castTarget != op.actor) {
                if (auto* sp = RE::TESForm::LookupByID<RE::SpellItem>(spell)) {
                    if (sp->GetDelivery() == RE::MagicSystem::Delivery::kSelf) {
                        // EVERY driving claim takes its own proxy ref (review F2,
                        // 2026-10-05). The old "prospective winner only" gate left a
                        // same-hand basis loser with NO proxy, so when the winner
                        // released and the loser became the hand's owner, the seats
                        // drove its ORIGINAL kSelf form and the caster healed itself.
                        // Under the ref-counted pool a loser holding a proxy is safe:
                        // the pool never re-targets a form a claim names, and while the
                        // loser's form is not its hand's owner it is denied like any
                        // other competing item (core/EquipGate.cpp's 0x0F completeness).
                        // The hand is part of the proxy's key (review F3) so each hand's
                        // claim drives its own form and the seats can tell them apart.
                        const auto hand =
                            IsDualCastFlags(castFlags)                         ? apmf::castproxy::Hand::kDual
                            : (castFlags & APMF_API::kCastFlag_LeftHand) != 0  ? apmf::castproxy::Hand::kLeft
                                                                               : apmf::castproxy::Hand::kRight;
                        castProxy    = apmf::castproxy::Acquire(op.actor, sp, hand, apmf::castproxy::Flip::kToTargetActor,
                                                                    wantCarrier);
                        castProxyRef = (castProxy != 0);   // a nonzero return IS one ref this claim owns
                        castCarrier  = castProxyRef && wantCarrier;
                        if (castProxy == 0) {
                            // No proxy: the only form this claim could drive is the
                            // ORIGINAL kSelf spell, an UNPROVEN road at an ally (APMF-B62:
                            // it may land on the ally or the caster; never observed). Never
                            // drive it on a guess. Leave the target handle INVALID so no seat serves
                            // it (CastSeats' ClaimNamesThisCast and EquipGate's hand seat
                            // both require one). The claim still occupies its hand, so the
                            // per-hand deny stands: a plain deny, exactly as logged.
                            castTargetHandle = RE::ActorHandle{};
                            spdlog::warn("[ch.8b] 0x{} claimed kSelf spell 0x{} at another actor (0x{}) but no "
                                         "delivery-flip proxy could be had -- the claim's target is left "
                                         "UNRESOLVED so no seat drives the original form (it would land on the "
                                         "caster). The claim still occupies its hand, but nothing is forced: the original kSelf spell is "
                                         "still admitted on that hand (AllowedCastForHand), so the AI may cast it by its own choice.",
                                         apmf::log::Hex(op.actor), apmf::log::Hex(spell), apmf::log::Hex(castTarget));
                        }
                    }
                }
            }

            // ---- SELF-FLIP: an aimed / touch / target-actor buff claimed AT THE CASTER ----
            // feat/apmf-self-delivery-proxy (marth 2026-10-05: a self buff delivered aimed or
            // touch, e.g. Fade Other, "must still be cast animated. Proxy it."). An explicit
            // self target (castTarget == the claimant's own FormID) on a non-kSelf spell used to
            // reach the seats as is: 0x0A handed the engine the caster's own handle and 0x0D
            // aimed the projectile at it -- a ray at its own shooter, a touch that cannot reach
            // the caster, a target-actor aim controller pointed at itself (APMF-B39 F1/F2: "a
            // hand stuck on a cast that never fires"). The mirror of the flip above: mint a
            // kSelf COPY (same shared effects) and drive THAT. A kSelf form takes the engine's
            // own self road -- the classifier keys its self row natively (CombatMagicItemData
            // ctor [+0x4c] = GetDelivery()==kSelf), no aim controller is built (49081: Aimed /
            // TargetActor only), FindTargets' Self branch applies it to the caster, no
            // projectile -- the same road a kSelf self claim (Oakflesh) already takes.
            // Gates, each logged rate-limited when it declines:
            //   * BENEFICIAL only (review F2): no effect whose base effect is HOSTILE or
            //     DETRIMENTAL (core/CastClassify.cpp's own beneficial test), and none of the
            //     Calm / Frenzy / Demoralize / Paralysis / Stagger archetypes (round 2: Kematu's
            //     and Ancano's paralysis, Tolfdir's fireball stagger carry neither flag). "Non-hostile" alone is not "a buff":
            //     Pacify (Calm, non-hostile) would calm the caster, and Vampire's Bane (sun
            //     damage, non-hostile but detrimental) would burn the caster and every actor in
            //     its radius. The ruling is about a buff on oneself; seat 0 also never self-forces
            //     a hostile effect, and a hostile self copy would key a self+hostile row vanilla
            //     never populates.
            //   * Not a SUMMON / REANIMATE spell: those keep NativePlacement (the APMF-B39 block).
            //   * Not kTargetLocation: vanilla's beneficial target-location spells are all
            //     placement spells; a non-placement one is projectile-and-explosion shaped (the
            //     rune family) and is left as it was (marth: batch D with the rune fixes).
            // Pool overflow -> the target handle is left INVALID (no seat aims the original
            // form at its own caster); the claim stands as a plain deny of its hand.
            // A client that brought its OWN proxy (req.proxy != 0) is left alone, as above.
            if (castProxy == 0 && castTargetHandle && castTarget == op.actor) {
                auto* sp = RE::TESForm::LookupByID<RE::SpellItem>(spell);
                if (sp && sp->GetDelivery() != RE::MagicSystem::Delivery::kSelf &&
                    !apmf::castclassify::IsPlacementSpell(sp)) {
                    const auto delivery = sp->GetDelivery();
                    bool       hostile  = false;   // "not a buff": hostile, detrimental, or a mind-affecting archetype
                    for (const auto* eff : sp->effects) {
                        if (!eff || !eff->baseEffect) continue;
                        const auto* mgef = eff->baseEffect;
                        const auto  arch = mgef->GetArchetype();
                        if (mgef->IsHostile() || mgef->IsDetrimental() ||
                            arch == RE::EffectArchetypes::ArchetypeID::kCalm ||
                            arch == RE::EffectArchetypes::ArchetypeID::kFrenzy ||
                            arch == RE::EffectArchetypes::ArchetypeID::kDemoralize ||
                            arch == RE::EffectArchetypes::ArchetypeID::kParalysis ||   // R2: MS08KematuParalysis,
                            arch == RE::EffectArchetypes::ArchetypeID::kStagger)       // MG08Ancano/Tolfdir: no flags
                            hostile = true;
                    }
                    if (hostile || delivery == RE::MagicSystem::Delivery::kTargetLocation) {
                        if (SelfClaimLogDue(op.actor, spell)) {
                            spdlog::warn("[ch.8b] 0x{} cast claim (h={}, spell 0x{}, delivery {}) names the claimant "
                                         "itself, but {} -- NO self-flip proxy; left as before (the seats aim the "
                                         "original form at the caster).",
                                         apmf::log::Hex(op.actor), op.handle, apmf::log::Hex(spell),
                                         static_cast<int>(delivery),
                                         hostile ? "the spell is not a buff (a hostile, detrimental, Calm, Frenzy, "
                                                   "Demoralize, Paralysis or Stagger effect; the self-flip serves buffs only)"
                                                 : "it is a non-placement target-location spell (rune-shaped; batch D)");
                        }
                    } else {
                        const auto hand =
                            IsDualCastFlags(castFlags)                         ? apmf::castproxy::Hand::kDual
                            : (castFlags & APMF_API::kCastFlag_LeftHand) != 0  ? apmf::castproxy::Hand::kLeft
                                                                               : apmf::castproxy::Hand::kRight;
                        castProxy    = apmf::castproxy::Acquire(op.actor, sp, hand, apmf::castproxy::Flip::kToSelf, wantCarrier);
                        castProxyRef = (castProxy != 0);   // a nonzero return IS one ref this claim owns
                        castCarrier  = castProxyRef && wantCarrier;
                        if (castProxy == 0) {
                            castTargetHandle = RE::ActorHandle{};
                            spdlog::warn("[ch.8b] 0x{} claimed spell 0x{} (delivery {}) at ITSELF but no self-flip "
                                         "proxy could be had -- the claim's target is left UNRESOLVED so no seat aims "
                                         "the original form at its own caster. The claim still occupies its hand "
                                         "but forces nothing: the AI may still cast the original spell on that hand by "
                                         "its own choice (AllowedCastForHand admits it).",
                                         apmf::log::Hex(op.actor), apmf::log::Hex(spell), static_cast<int>(delivery));
                        } else if (SelfClaimLogDue(op.actor, spell)) {
                            spdlog::info("[ch.8b] 0x{} SELF cast claim (h={}, spell 0x{}, delivery {}) drives self-flip "
                                         "proxy 0x{} (kSelf copy): the seats serve the kSelf form, which lands on the "
                                         "caster through the engine's own self road.",
                                         apmf::log::Hex(op.actor), op.handle, apmf::log::Hex(spell),
                                         static_cast<int>(delivery), apmf::log::Hex(castProxy));
                        }
                    }
                }
            }

            // ---- ABI v50 CARRIER ROW: no flip was called for -> a same-delivery carrier copy (plan 1.2 step 2) ----
            // A flip block above may already have minted a carrier-kind copy (castCarrier), or failed (the target
            // handle is then invalid and its own WARN said so). Pool full: the claim occupies its hand and drives
            // nothing. Never a fallback to the original on its native row (principle 7).
            if (wantCarrier && castProxy == 0 && castTargetHandle) {
                auto*      sp   = RE::TESForm::LookupByID<RE::SpellItem>(spell);
                const auto hand = IsDualCastFlags(castFlags)                        ? apmf::castproxy::Hand::kDual
                                  : (castFlags & APMF_API::kCastFlag_LeftHand) != 0 ? apmf::castproxy::Hand::kLeft
                                                                                    : apmf::castproxy::Hand::kRight;
                castProxy    = sp ? apmf::castproxy::Acquire(op.actor, sp, hand, apmf::castproxy::Flip::kNone, true) : 0;
                castProxyRef = (castProxy != 0);
                castCarrier  = castProxyRef;
                if (!castProxyRef) {
                    castTargetHandle = RE::ActorHandle{};
                    spdlog::warn("[ch.8b carrier] 0x{} cast claim (h={}, spell 0x{}): NO carrier copy could be had (pool "
                                 "full or the form factory refused, see the [castproxy] line). The claim's target is left "
                                 "UNRESOLVED: it occupies its hand and drives nothing (never the original on its native row).",
                                 apmf::log::Hex(op.actor), op.handle, apmf::log::Hex(spell));
                }
            }
            if (castCarrier && CarrierLogDue(op.actor, spell, 2)) {
                // The capacity sentence is computed for the COPY, the form the engine will ask about (plan 2.1 item 4).
                auto*      sp   = RE::TESForm::LookupByID<RE::SpellItem>(spell);
                auto*      copy = RE::TESForm::LookupByID<RE::SpellItem>(castProxy);
                const auto row  = apmf::carrier::CarrierRowFor(apmf::castclassify::SpellHasHostileEffect(sp));
                apmf::castclassify::CapacityWhy why{};
                const bool refuses = apmf::castclassify::CapacityRefuses(actor, copy, &why, /*scriptRow*/ true);
                const bool kept    = copy && sp && copy->GetDelivery() == sp->GetDelivery();
                const auto line    = fmt::format(
                    "[ch.8b carrier] 0x{} claim h={} spell 0x{} '{}' drives carrier copy 0x{} (delivery {}): seat 0 serves it "
                    "the Script row {}.{}",
                    apmf::log::Hex(op.actor), op.handle, apmf::log::Hex(spell), sp && sp->GetName() ? sp->GetName() : "",
                    apmf::log::Hex(castProxy),
                    kept ? std::string("kept") : fmt::format("flipped to {}", copy ? static_cast<int>(copy->GetDelivery()) : -1),
                    row, apmf::castclassify::CapacitySentence(why, /*carrier*/ true));
                if (refuses) spdlog::warn("{}", line);
                else spdlog::info("{}", line);
            }
        } else if (op.intent == APMF_API::kIntent_CastGuard) {
            // ch.25 (ABI v21): bounded like a cast claim (param.fval = seconds, 0 = the cast default,
            // clamped to the cast max); ApplyRepoint's generic ttlMs renewal keeps it alive.
            castTtlMs = apmf::castguard::TtlMs(op.param.fval);
            expiresMs = apmf::clock::MonotonicMs() + castTtlMs;
        }

        auto&      npc     = map[op.actor];
        const bool freshNpc = npc.channels.empty();
        if (freshNpc) {
            npc.handle       = actor->GetHandle();
            auto* pkg        = actor->GetCurrentPackage();
            npc.pkgAtCapture = pkg ? pkg->GetFormID() : 0;
        }

        // Find (or create) the per-channel control entry for this channel.
        ChannelCtl* cc = nullptr;
        for (auto& c : npc.channels) {
            if (c.channel == channel) { cc = &c; break; }
        }
        const bool freshChannel = (cc == nullptr);
        if (freshChannel) {
            npc.channels.push_back(ChannelCtl{ channel, {} });
            cc = &npc.channels.back();
        }

        // feat/per-hand-cast-claims Phase 2: evict every claim the early
        // dual-vs-single-hand collision check (above) found this WINNING claim
        // conflicts with. Done here, AFTER the new claim's own Acquire: an evicted
        // claim gives back its OWN proxy ref (posted past this Drain's Publish). The
        // proxy key includes the hand (dual is its own key), so a dual claim evicting
        // single-hand claims holds its own form; the evicted forms are un-taught once
        // their last ref goes (core/CastProxy.cpp, ref-counted per owner + spell + hand).
        for (const Handle evictHandle : toEvict) {
            for (auto it = cc->claims.begin(); it != cc->claims.end(); ++it) {
                if (it->handle != evictHandle) continue;
                const RE::FormID evictedProxy = it->castProxy;
                const bool       evictedRef   = it->castProxyRef;
                m_index.erase(it->handle);
                cc->claims.erase(it);
                spdlog::warn("[ch.8b] 0x{} cast claim (h={}) EVICTED -- refused by a higher-basis "
                             "{}-cast claim (h={}, basis {:.1f}); dual-cast and single-hand claims "
                             "cannot coexist on one actor.",
                             apmf::log::Hex(op.actor), evictHandle, IsDualCastFlags(castFlags) ? "dual" : "single-hand",
                             op.handle, op.basis);
                if (evictedRef) PostProxyUnref(op.actor, evictedProxy);
                break;
            }
        }

        // Build the claim BEFORE the incumbent scan (2026-09-06): the shared
        // BetterClaim comparator ranks two CLAIMS, not two bare basis floats, so the
        // new claim's own castFlags must exist by the time the comparison runs. Pure
        // reordering of already-computed values -- everything assigned here was
        // finalized in Phase 1 above (castProxy last, by the eviction block).
        Claim newClaim{ op.handle, op.basis, effParam };
        newClaim.castProxy        = castProxy;
        newClaim.castTarget       = castTarget;
        newClaim.castFlags        = castFlags;
        newClaim.expiresMs        = expiresMs;
        newClaim.ttlMs            = castTtlMs;
        newClaim.castTargetHandle = castTargetHandle;
        newClaim.castSrcForm      = castSrcForm;
        newClaim.castProxyRef     = castProxyRef;
        newClaim.castCarrier      = castCarrier;

        // Before adding this claim, find the incumbent OWNER (if any) -- seeded from
        // the first EXISTING claim, never a 0.0 floor, so a negative-basis incumbent
        // arbitrates correctly (a 0.0 floor would let a claim below the true max but
        // above 0 wrongly "win", and mislog owner basis=0.0). ONE comparator with
        // ApplyRelease's ownerOf, ApplyRepoint and the four cast reads
        // (ControlMap.h::BetterClaim): higher basis wins, and at an equal basis a
        // deny-only claim loses to a driving one. `newOwner` is resolved HERE, while
        // `oldBestClaim` still points into the un-reallocated vector -- push_back
        // below may move the storage, so nothing may dereference it afterwards.
        const Claim* oldBestClaim = nullptr;
        for (auto& c : cc->claims) {
            if (!oldBestClaim || BetterClaim(c, *oldBestClaim)) oldBestClaim = &c;
        }
        const float oldBest  = oldBestClaim ? oldBestClaim->basis : 0.0f;
        const bool  newOwner = !oldBestClaim || BetterClaim(newClaim, *oldBestClaim);

        cc->claims.push_back(newClaim);
        m_index[op.handle] = { op.actor, channel };
        if (castCarrier) PostCarrierTeach(op.actor, castProxy);   // trap T1: taught only after this Drain's Publish

        if (freshChannel) {
            channel->Engage(op.actor, actor, effParam);   // 0 -> 1: apply the source-block once
            spdlog::info("[ctl] 0x{} '{}' + ch.{} {} ENGAGED (h={}, basis={:.1f}, form=0x{}). NPCs controlled: {}.",
                         apmf::log::Hex(op.actor), actor->GetName() ? actor->GetName() : "?",
                         channel->ChannelNo(), channel->Name(), op.handle, op.basis,
                         apmf::log::Hex(effParam.form), map.size());
        } else {
            // Additional claim on an already-engaged channel: arbitrate with the ONE
            // comparator (higher basis wins; at an equal basis a deny-only claim
            // loses to a driving one, otherwise the incumbent keeps ownership). On a
            // real owner change, hand a parameterized channel the new winner's
            // payload (parameterless channels no-op OnOwnerChanged; the claim just
            // refcounts the engagement). `newOwner` was resolved above, before
            // push_back could invalidate the incumbent pointer.
            if (newOwner) channel->OnOwnerChanged(op.actor, actor, effParam);
            spdlog::info("[ctl] 0x{} + ch.{} {} additional claim (h={}, basis={:.1f}); {} claim(s), "
                         "owner basis={:.1f}{}.", apmf::log::Hex(op.actor), channel->ChannelNo(), channel->Name(),
                         op.handle, op.basis, cc->claims.size(), newOwner ? op.basis : oldBest,
                         newOwner ? " (NEW OWNER)" : "");
        }
        return true;   // the claim was always pushed onto `map` above, regardless of path
    }

    bool ControlMap::ApplyRelease(Handle handle, MapType& map) {
        auto idxIt = m_index.find(handle);
        if (idxIt == m_index.end()) return false;   // unknown/stale/already-released
        const RE::FormID formID  = idxIt->second.first;
        Channel*         channel = idxIt->second.second;
        m_index.erase(idxIt);

        auto npcIt = map.find(formID);
        if (npcIt == map.end()) return false;
        auto& npc = npcIt->second;
        bool changed = false;

        for (auto ccIt = npc.channels.begin(); ccIt != npc.channels.end(); ++ccIt) {
            if (ccIt->channel != channel) continue;
            changed = true;   // this claim is in `map` and is about to be removed from it
            auto& claims = ccIt->claims;

            // Identify the owner (highest basis; tie -> earliest) BEFORE removal, so
            // a parameterized channel can be re-pointed at the new winner if the
            // owner is the claim leaving.
            auto ownerOf = [](std::vector<Claim>& cs) -> Claim* {
                Claim* best = cs.empty() ? nullptr : &cs.front();
                // ONE comparator, shared with ApplyRequest/ApplyRepoint and the four
                // cast reads (ControlMap.h::BetterClaim): higher basis wins; at an
                // equal basis a deny-only claim loses to a driving one; otherwise the
                // earliest keeps it.
                for (auto& c : cs) if (best && BetterClaim(c, *best)) best = &c;
                return best;
            };
            const Handle oldOwner = [&] { Claim* o = ownerOf(claims); return o ? o->handle : APMF_API::kInvalidHandle; }();

            // Capture THIS claim's own pooled delivery-flip proxy ref (if any) before
            // it is erased below -- given back after the if/else, on EVERY release
            // path (last claim or not). Non-cast claims, deny-only claims and claims
            // with a client-supplied proxy never hold one.
            RE::FormID departingProxy = 0;
            bool       departingRef   = false;
            for (auto it = claims.begin(); it != claims.end(); ++it) {
                if (it->handle != handle) continue;
                departingProxy = it->castProxy;
                departingRef   = it->castProxyRef;
                claims.erase(it);
                break;
            }
            if (claims.empty()) {
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(formID);   // may be null
                channel->Release(formID, actor);   // 1 -> 0: restore the AI
                spdlog::info("[ctl] 0x{} - ch.{} {} RELEASED (h={}).",
                             apmf::log::Hex(formID), channel->ChannelNo(), channel->Name(), handle);
                npc.channels.erase(ccIt);
            } else {
                // Claims remain: if the OWNER just left, the new winner takes over --
                // re-point a parameterized channel at its payload (no restore capture).
                if (handle == oldOwner) {
                    Claim* now = ownerOf(claims);
                    if (now) {
                        auto* actor = RE::TESForm::LookupByID<RE::Actor>(formID);   // may be null
                        channel->OnOwnerChanged(formID, actor, now->param);
                    }
                }
                spdlog::info("[ctl] 0x{} - ch.{} {} claim dropped (h={}); {} claim(s) remain.",
                             apmf::log::Hex(formID), channel->ChannelNo(), channel->Name(), handle, claims.size());
            }

            // fix/apmf-proxy-per-claim-refcount: the departing claim gives back ITS
            // OWN ref, never the owner's whole proxy. The pool is ref-counted per
            // (owner, spell, hand), so a form another live claim still names (a re-aim
            // RequestCast on the same hand applied earlier in this same Drain, or a
            // same-hand rival) keeps its other ref and stays
            // taught; the form is un-taught only when its LAST claim goes. Posted
            // past this Drain's Publish (INVARIANTS #20). This replaces both the
            // owner-wide castproxy::Free the channel-level Release used to post on
            // the last claim and the FormForOwner-guarded Free that used to run here
            // for a non-last claim -- each pulled a shared form out from under a
            // live claim.
            if (departingRef) PostProxyUnref(formID, departingProxy);
            break;
        }
        if (npc.channels.empty()) map.erase(npcIt);
        return changed;
    }

    bool ControlMap::ApplyRepoint(Handle handle, const APMF_API::APMF_Param& param, MapType& map) {
        auto idxIt = m_index.find(handle);
        if (idxIt == m_index.end()) return false;   // unknown/stale
        const RE::FormID formID  = idxIt->second.first;
        Channel*         channel = idxIt->second.second;

        auto npcIt = map.find(formID);
        if (npcIt == map.end()) return false;
        auto& npc = npcIt->second;

        for (auto& cc : npc.channels) {
            if (cc.channel != channel) continue;
            auto& claims = cc.claims;
            if (claims.empty()) return false;

            // Find this claim, and the current owner. ONE comparator, shared with
            // ApplyRequest/ApplyRelease and the four cast reads
            // (ControlMap.h::BetterClaim): higher basis wins; at an equal basis a
            // deny-only claim loses to a driving one; otherwise the earliest keeps it.
            Claim* self = nullptr;
            Claim* best = &claims.front();
            for (auto& c : claims) {
                if (c.handle == handle)     self = &c;
                if (BetterClaim(c, *best))  best = &c;
            }
            if (!self) return false;   // handle not in this channel (should not happen)

            // ---- WHAT A REPOINT MAY AND MAY NOT CHANGE (2026-09-06) --------------
            // `self->param = param` used to run UNCONDITIONALLY, which made a plain
            // heartbeat -- the very thing the TTL-renewal below invites a client to
            // do -- able to rewrite the ONE field that decides what a cast claim
            // drives. Two distinct breakages, both closed here:
            //
            //  (1) A DENY-ONLY claim (kCastFlag_DenyHandOnly) has its spell, proxy
            //      and target FORCED TO NONE in ApplyRequest, and every seat skips it
            //      for free precisely because its driven form is 0. A Repoint carrying
            //      a form would put a driven form BACK onto a claim the client
            //      declared closed: core/EquipGate.cpp's 0x0F would then compute
            //      `driven = handSeat.spell` and ADMIT that spell on the floored hand,
            //      core/AiCastSeats.cpp's steer would bias it, and
            //      TryGetCastSeatClaimForForm would match it -- while
            //      core/CastGate.cpp's 0x0A still denies it (the deny-only branch in
            //      Allowance.cpp keys on the FLAG, not the form), so the AI equips,
            //      is refused with kMultipleCast, re-deliberates and equips again: a
            //      churn loop on a hand that was supposed to be silent. `form` is
            //      therefore pinned to 0 for a deny-only claim, at the same one place
            //      ApplyRequest pins it -- DECLARE -> ENFORCE (principle 4).
            //
            //  (2) A DRIVING cast claim's `param.form` is only HALF of a cast claim:
            //      castProxy (a delivery-flip form minted for THAT spell), castTarget,
            //      castTargetHandle and castFlags were all resolved together against
            //      it in ApplyRequest, and Repoint runs none of that. Letting a
            //      Repoint swap the form would leave the claim naming spell B while
            //      driving A's proxy at A's target -- a silently WRONG cast, and the
            //      hardest possible thing to read from a log. So a form change is
            //      REFUSED and said out loud (principle 7: never mask a failure); the
            //      client must Release + RequestCast to change what it casts. Every
            //      other param field still updates, and the TTL still renews, so a
            //      same-form heartbeat is completely unaffected.
            //
            //      ONE FORM THAT IS *NOT* A CHANGE (F5-2, fixed 2026-09-08). On a
            //      kCastFlag_FromPackage claim the stored form is the spell APMF
            //      EXTRACTED from the client's package -- a FormID the client is never
            //      handed -- so the only thing a correct client can heartbeat with is
            //      the PACKAGE it requested with, and the test above flagged that as a
            //      swap on every single call. The claim now remembers the form the
            //      client named (Claim::castSrcForm) and treats it as the same-form
            //      shape: no refusal, no warning, nothing changed. That is not a
            //      loosening of the rule -- the extracted spell, its proxy, its target
            //      and its flags all stay exactly as RequestCast resolved them, which
            //      is precisely what the rule protects.
            //
            // Only kIntent_Cast claims are affected: for every other channel `param`
            // is written exactly as before.
            const bool isCastClaim =
                (channel == Registry::Get().ChannelForIntent(APMF_API::kIntent_Cast));
            const bool denyOnly =
                isCastClaim && (self->castFlags & APMF_API::kCastFlag_DenyHandOnly) != 0;

            // ABI v11 (review F7a): kCastFlag_AtPosition is a ONE-SHOT request, never a
            // claim, so it cannot be carried onto a live cast claim by Repoint. Refused by
            // name, and the whole Repoint is dropped (no param change, no TTL renewal):
            // silently storing the bit would leave a claim the client believes is aimed
            // at a point but that the seats still drive at its actor target.
            if (isCastClaim && (static_cast<std::uint32_t>(param.ival) & APMF_API::kCastFlag_AtPosition) != 0) {
                spdlog::warn("[ch.8b] 0x{} Repoint on cast claim h={} carried kCastFlag_AtPosition -- REFUSED, "
                             "nothing changed. A position cast is a one-shot RequestEx, not a claim; send it on its "
                             "own and keep this claim's Repoint for its heartbeat.",
                             apmf::log::Hex(formID), handle);
                return false;   // nothing changed -> no publish
            }

            // ABI v18 (review SEV-4): the same refusal RequestEx makes. A Repoint that puts
            // kTargetPin_OwnLineOfSight onto a ch.20 claim while the line-of-sight service is
            // not armed would leave a pin that pauses forever. Refused by name, the whole
            // Repoint dropped (the claim keeps its previous param).
            if (channel == Registry::Get().ChannelForIntent(APMF_API::kIntent_TargetPin) &&
                (static_cast<std::uint32_t>(param.ival) & APMF_API::kTargetPin_OwnLineOfSight) != 0 &&
                !apmf::sightline::Armed()) {
                spdlog::warn("[ch.20] 0x{} Repoint on target-pin claim h={} carried kTargetPin_OwnLineOfSight but the "
                             "line-of-sight service is not armed ({}) -- REFUSED, nothing changed.",
                             apmf::log::Hex(formID), handle, apmf::sightline::NotArmedReason());
                return false;   // nothing changed -> no publish
            }
            // ch.25 (review SEV-4 of d2d591d): a Repoint is held to RequestEx's rules (e.g. a
            // kCastGuard_LineOfFire bit added while the measurement is unarmed would hold every
            // offensive start forever). Refused by name, the whole Repoint dropped.
            if (channel == Registry::Get().ChannelForIntent(APMF_API::kIntent_CastGuard)) {
                if (const char* why = apmf::castguard::RefuseReason(formID, &param)) {
                    spdlog::warn("[ch.25] 0x{} Repoint on cast-guard claim h={} REFUSED, nothing changed: {}.",
                                 apmf::log::Hex(formID), handle, why);
                    return false;   // nothing changed -> no publish
                }
            }

            APMF_API::APMF_Param effParam = param;
            if (denyOnly) {
                if (param.form != 0) {
                    spdlog::warn("[ch.8b] 0x{} Repoint on a DENY-ONLY hand claim (h={}) carried form 0x{} "
                                 "-- IGNORED. A kCastFlag_DenyHandOnly claim drives NOTHING by definition; "
                                 "its driven form stays 0 for its whole life. Release it and RequestCast "
                                 "if you want that hand to actually cast something.",
                                 apmf::log::Hex(formID), handle, apmf::log::Hex(param.form));
                }
                effParam.form = 0;
            } else if (isCastClaim && self->castSrcForm != 0 && param.form == self->castSrcForm) {
                // A kCastFlag_FromPackage claim's HEARTBEAT (F5-2, fixed 2026-09-08). The
                // client named a PACKAGE; ApplyRequest extracted the spell out of it
                // and stored THAT as param.form, a FormID the client is never told.
                // So the only form a correct client can heartbeat with is the package
                // it requested with -- and comparing that against the extracted spell
                // made every heartbeat look like a spell swap and print the REFUSED
                // warning below. Nothing is being changed here, so nothing is refused
                // and nothing is warned about: the claim keeps the spell it extracted
                // (the assignment is what makes that explicit rather than incidental)
                // and the TTL renews below, which is the whole point of the call.
                // A genuinely different form -- another package, or a bare spell --
                // still falls through to the refusal below, because it still means
                // proxy/target/flags resolved against something else.
                effParam.form = self->param.form;
            } else if (isCastClaim && param.form != self->param.form) {
                spdlog::warn("[ch.8b] 0x{} Repoint on a live cast claim (h={}) tried to change its spell "
                             "0x{} -> 0x{} -- REFUSED (the claim keeps 0x{}). A cast claim's proxy, target "
                             "and flags were all resolved against its ORIGINAL spell in RequestCast and a "
                             "Repoint re-runs none of that, so honouring this would drive the old spell's "
                             "proxy at the old target under a new name. Release this handle and RequestCast "
                             "the new spell. (Repoint is for HEARTBEATING the TTL and updating the non-form "
                             "param fields -- see Repoint in APMF_API.h.)",
                             apmf::log::Hex(formID), handle, apmf::log::Hex(self->param.form),
                             apmf::log::Hex(param.form), apmf::log::Hex(self->param.form));
                effParam.form = self->param.form;
            }

            // ch.25: a heartbeat that changes nothing writes no line (3700 of them in 4.5 minutes, 2026-11-25).
            const bool same = channel->ChannelNo() == 25 && apmf::logdedupe::SameParam(self->param, effParam);
            self->param = effParam;   // update the stored param regardless of ownership

            // ---- TTL RENEWAL (2026-09-06 diagnosis RC2, CLAUDE.md principle 9) ----
            // A kIntent_Cast claim (the ONLY claim kind that carries a TTL) used to
            // die exactly ttlMs after RequestCast with nothing able to renew it, so a
            // client holding one cast for longer than that went UNCLAIMED for the
            // whole gap between the expiry and its next re-request -- measured at
            // 0.26-0.61 s every 6 s in the field, with a foreign spell observed
            // equipping and charging 110 ms into one of those gaps. A Repoint is the
            // client saying "I still want this window", so it now MOVES the deadline
            // to now + this claim's OWN granted (already-clamped) length. Done
            // regardless of ownership, for exactly the same reason `param` above is:
            // the stored claim is the thing every reader consults, owner or not.
            // NOT a standing hold and NOT a mask (principle 7): the claim still dies
            // ttlMs after the client's LAST call, so a crashed or forgetful client
            // loses it on the same schedule as before -- design.md 5a intact. Only a
            // client that keeps ASKING keeps the window.
            //
            // An ALREADY-LAPSED claim is NOT resurrected. Drain applies queued ops
            // BEFORE its TTL auto-release pass, so without the liveness test below a
            // Repoint arriving after the deadline (a client that stalled, or frames
            // that never ran during a load) would move a dead claim's deadline
            // forward and it would survive that sweep -- after every reader had
            // already been answering "gone" (the *ForHand/*ForForm reads treat an
            // elapsed deadline as gone without waiting for the sweep). Expiry stays
            // final: renewal EXTENDS a live window, it never reopens a closed one.
            const auto          nowMs     = apmf::clock::MonotonicMs();
            // ABI v47: a SPENT fire-once claim (its one cast has fired) is not renewed: it ends at the deadline it
            // already has, or at the client's Release. Every other cast claim renews exactly as before.
            const bool spentOnce = isCastClaim && (self->castFlags & APMF_API::kCastFlag_FireOnce) != 0 &&
                                   apmf::castseats::FireOnceSpent(handle);
            const std::uint32_t renewedMs =
                (!spentOnce && self->expiresMs != 0 && self->ttlMs != 0 && nowMs < self->expiresMs) ? self->ttlMs : 0;
            if (renewedMs != 0) self->expiresMs = nowMs + renewedMs;

            if (best == self) {
                // This claim OWNS the channel -> re-point it in place (same handle,
                // no release/re-engage). A parameterized channel switches its held
                // target/spell; a parameterless channel no-ops OnOwnerChanged.
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(formID);   // may be null
                // `effParam`, not the raw `param`: the channel must be handed exactly
                // what the claim now STORES, or a refused/pinned form would still
                // reach the channel and the log would report a form the claim does
                // not hold.
                channel->OnOwnerChanged(formID, actor, effParam);
                if (!same) spdlog::info("[ctl] 0x{} ~ ch.{} {} REPOINT (h={}, form=0x{}, TTL renewed +{} ms "
                             "[0 = no TTL on this claim, its window had already lapsed, or a fire-once claim already fired]).",
                             apmf::log::Hex(formID), channel->ChannelNo(), channel->Name(),
                             handle, apmf::log::Hex(effParam.form), renewedMs);
            }
            return true;   // self->param was written above regardless of ownership
        }
        return false;   // handle's channel not found on this NPC (should not happen)
    }

    // ABI v4 (ch.8's SetSpellAllowList). Writer thread only -- looks the claim up
    // via m_index exactly as ApplyRepoint does, then writes altForms/altCount on
    // the matching Claim. Restricted to kIntent_SelectSpell: a handle whose claim
    // lives on any OTHER channel is a silent no-op (the allow-set concept only
    // means something for cast-select). Updates the STORED claim regardless of
    // whether it currently OWNS the channel -- same non-owning semantics as
    // Repoint (§4.3): no engine write to make either way (allow-set is read
    // straight off the stored claim by Allowance::Allowed, never pushed to the
    // engine), so unlike Repoint's OnOwnerChanged call there is nothing to fire
    // even when this claim IS the owner -- the widening is entirely inside the
    // read side.
    bool ControlMap::ApplySetSpellAllowList(Handle handle, const RE::FormID* forms, std::uint32_t count,
                                            MapType& map) {
        auto idxIt = m_index.find(handle);
        if (idxIt == m_index.end()) return false;   // unknown/stale

        auto* expected = Registry::Get().ChannelForIntent(APMF_API::kIntent_SelectSpell);
        if (!expected || idxIt->second.second != expected) return false;   // not a SelectSpell claim

        const RE::FormID formID  = idxIt->second.first;
        Channel*         channel = idxIt->second.second;

        auto npcIt = map.find(formID);
        if (npcIt == map.end()) return false;
        auto& npc = npcIt->second;

        for (auto& cc : npc.channels) {
            if (cc.channel != channel) continue;
            for (auto& c : cc.claims) {
                if (c.handle != handle) continue;
                // count is already clamped to kMaxSpellAllowList by
                // EnqueueSetSpellAllowList -- defensive re-clamp here anyway so this
                // function is safe to call with an unclamped count from any future
                // caller (never an unbounded write into the fixed altForms array).
                c.altCount = (count < APMF_API::kMaxSpellAllowList) ? count : APMF_API::kMaxSpellAllowList;
                for (std::uint32_t i = 0; i < c.altCount; ++i) c.altForms[i] = forms ? forms[i] : 0;
                spdlog::info("[ctl] 0x{} ~ ch.{} {} SET-ALLOW-LIST (h={}, {} form(s)).",
                             apmf::log::Hex(formID), channel->ChannelNo(), channel->Name(),
                             handle, c.altCount);
                return true;
            }
            return false;   // handle not among this channel's claims (should not happen)
        }
        return false;   // handle's channel not found on this NPC (should not happen)
    }

    // ch.17 EquipAuthority (APMF_API_v7's SetEquipSet). Writer thread only;
    // ApplySetSpellAllowList's shape. Stores the declaration on the matching
    // Claim whether or not it owns the channel (non-owning semantics, like
    // Repoint). THE ONE DIFFERENCE from the allow-list: a declaration has an
    // ENGAGE-SIDE engine write to make -- APMF equips the declared items
    // (Docs/INVARIANTS.md #17a condition 4) -- so when the declaring claim IS the
    // current owner, the channel is told (OnOwnerChanged, the existing
    // "effective param changed" notification) on EVERY applied declaration,
    // changed or not: a client re-issuing the same set after something
    // unequipped an item is asking for it back, and that is a client-initiated
    // declaration, not a re-assert loop. The channel does NOT equip here: it
    // posts one mainthread hop that lands after this Drain's Publish, so the
    // seat reads the NEW set by the time the equip calls run (INVARIANTS #20's
    // "publish first, mutate second", channels/EquipAuthority.cpp). Returns
    // whether the STORED set changed (Publish gate), never whether it enforced.
    bool ControlMap::ApplySetEquipSet(Handle handle, const RE::FormID* forms, const std::uint8_t* slots, const std::uint8_t* inst,
                                      std::uint32_t count, std::uint32_t requested, MapType& map) {
        auto idxIt = m_index.find(handle);
        if (idxIt == m_index.end()) return false;   // unknown/stale

        auto* expected = Registry::Get().ChannelForIntent(APMF_API::kIntent_EquipAuthority);
        if (!expected || idxIt->second.second != expected) return false;   // not an EquipAuthority claim

        const RE::FormID formID  = idxIt->second.first;
        Channel*         channel = idxIt->second.second;

        auto npcIt = map.find(formID);
        if (npcIt == map.end()) return false;
        auto& npc = npcIt->second;

        for (auto& cc : npc.channels) {
            if (cc.channel != channel) continue;
            Claim* mine = nullptr;
            const Claim* best = cc.claims.empty() ? nullptr : &cc.claims.front();
            for (auto& c : cc.claims) {
                if (c.handle == handle) mine = &c;
                if (best && c.basis > best->basis) best = &c;   // same rule as TryGetOwningClaim
            }
            if (!mine) return false;   // handle not among this channel's claims (should not happen)

            // Defensive re-clamp (already clamped at enqueue) -- never an unbounded
            // write into the fixed equipForms array from any future caller.
            const std::uint32_t n = (count < APMF_API::kMaxEquipSet) ? count : APMF_API::kMaxEquipSet;
            // ABI v8: the slot byte is the client's RAW value; anything outside
            // APMF_API::EquipSlot is stored as kEquipSlot_Default (the v7 meaning:
            // the engine picks) and counted for the once-per-handle log below.
            // Never an out-of-range value in the snapshot: the enforce pass
            // indexes the two hand slots by it.
            std::uint8_t  slotNow[APMF_API::kMaxEquipSet]{};
            std::uint32_t badSlots = 0;
            for (std::uint32_t i = 0; i < n; ++i) {
                const std::uint8_t raw = (forms && slots) ? slots[i] : APMF_API::kEquipSlot_Default;
                if (raw <= APMF_API::kEquipSlot_Left) slotNow[i] = raw;
                else { slotNow[i] = APMF_API::kEquipSlot_Default; ++badSlots; }
            }
            // ABI v25: the INSTANCE (reserved bytes). Only kEquipEntry_HasUid alone with a NONZERO
            // uid names one; all-zero is the plain v8 entry; anything else is malformed, stored as
            // "no uid" (base-form match) and counted for the once-per-handle log.
            std::uint16_t uidNow[APMF_API::kMaxEquipSet]{};
            std::uint32_t badInst = 0, withUid = 0;
            for (std::uint32_t i = 0; forms && inst && i < n; ++i) {
                const std::uint8_t  fl  = inst[3 * i];
                const std::uint16_t uid = static_cast<std::uint16_t>(inst[3 * i + 1] | (inst[3 * i + 2] << 8));
                if (fl == APMF_API::kEquipEntry_HasUid && uid != 0) { uidNow[i] = uid; ++withUid; }
                else if (fl != 0 || uid != 0) ++badInst;
            }
            bool changed = (mine->equipCount != n);
            for (std::uint32_t i = 0; i < n && !changed; ++i)
                changed = (mine->equipForms[i] != (forms ? forms[i] : 0)) || (mine->equipSlots[i] != slotNow[i]) ||
                          (mine->equipUids[i] != uidNow[i]);
            if (changed) {
                mine->equipCount = n;
                for (std::uint32_t i = 0; i < n; ++i) { mine->equipForms[i] = forms ? forms[i] : 0; mine->equipSlots[i] = slotNow[i]; }
                for (std::uint32_t i = n; i < APMF_API::kMaxEquipSet; ++i) { mine->equipForms[i] = 0; mine->equipSlots[i] = 0; }
                std::memcpy(mine->equipUids, uidNow, sizeof(uidNow));   // ABI v25 (zero past n: uidNow is value-initialized)
            }
            if (badInst != 0 && badInst != mine->equipBadInst)
                spdlog::warn("[apmf][equip-auth] actor=0x{} h={} {} entry instance field(s) malformed (reserved[0] must be 0, or "
                             "kEquipEntry_HasUid with a NONZERO uid) -- read as naming no instance (base-form match).",
                             apmf::log::Hex(formID), handle, badInst);
            mine->equipBadInst = badInst;
            const bool owner = (best == mine);
            if (badSlots != 0 && badSlots != mine->equipBadSlots) {
                spdlog::warn("[apmf][equip-auth] actor=0x{} h={} {} entry slot value(s) outside APMF_API::EquipSlot "
                             "(0..2) -- treated as kEquipSlot_Default (the engine picks the hand).",
                             apmf::log::Hex(formID), handle, badSlots);
            }
            mine->equipBadSlots = badSlots;
            // Once per handle per distinct overflow (SEV-4 #6): a clamped set
            // denies items 33+ and the log must say so, not just the first time
            // a client ever overflows but not on every identical re-send either.
            if (requested > APMF_API::kMaxEquipSet && requested != mine->equipRequested) {
                spdlog::warn("[apmf][equip-auth] actor=0x{} h={} set truncated to {} (got {}) -- items past the "
                             "bound are treated as OFF-SET: denied when the engine equips them, never equipped by APMF.",
                             apmf::log::Hex(formID), handle, APMF_API::kMaxEquipSet, requested);
            }
            mine->equipRequested = (requested > APMF_API::kMaxEquipSet) ? requested : 0;
            std::uint32_t handed = 0;
            for (std::uint32_t i = 0; i < n; ++i) if (slotNow[i] != APMF_API::kEquipSlot_Default) ++handed;
            spdlog::info("[ctl] 0x{} ~ ch.{} {} SET-EQUIP-SET (h={}, {} form(s), {} with a hand, {} naming an instance, {}{}).",
                         apmf::log::Hex(formID), channel->ChannelNo(), channel->Name(),
                         handle, n, handed, withUid, changed ? "changed" : "unchanged", owner ? ", owner" : ", not owner");
            if (owner) {
                // Writer thread: form lookups are legal here (ApplyRequest does the
                // same). The channel only POSTS from this; the equip calls themselves
                // run after Publish.
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(formID);
                channel->OnOwnerChanged(formID, actor, mine->param);
            }
            return changed;
        }
        return false;   // handle's channel not found on this NPC (should not happen)
    }

    // ABI v9 (ch.17): SCOPE an existing claim. Writer-thread-only, ApplySetEquipSet's
    // shape: look the claim up via m_index, mask both words to kEquipCat_All
    // (unknown bits logged once per handle per distinct set of bits), store on the
    // Claim whether or not it owns the channel. Unlike ApplySetEquipSet, which
    // fires OnOwnerChanged on EVERY applied declaration (a re-issued identical
    // set is the sanctioned "give it back"), a scope re-send that changes
    // nothing fires nothing: a scope is a POLICY, not a request for items, and
    // an unchanged policy has nothing new to enforce. A CHANGED scope on the
    // owner IS a declaration event (the enforce pass may now equip an item it
    // previously skipped as unowned) -> one main-thread hop after Publish.
    // Returns whether the STORED scope changed (Publish gate).
    bool ControlMap::ApplySetEquipScope(Handle handle, std::uint32_t owned, std::uint32_t denied, MapType& map) {
        auto idxIt = m_index.find(handle);
        if (idxIt == m_index.end()) return false;   // unknown/stale

        auto* expected = Registry::Get().ChannelForIntent(APMF_API::kIntent_EquipAuthority);
        if (!expected || idxIt->second.second != expected) return false;   // not an EquipAuthority claim

        const RE::FormID formID  = idxIt->second.first;
        Channel*         channel = idxIt->second.second;

        auto npcIt = map.find(formID);
        if (npcIt == map.end()) return false;
        auto& npc = npcIt->second;

        for (auto& cc : npc.channels) {
            if (cc.channel != channel) continue;
            Claim* mine = nullptr;
            const Claim* best = cc.claims.empty() ? nullptr : &cc.claims.front();
            for (auto& c : cc.claims) {
                if (c.handle == handle) mine = &c;
                if (best && c.basis > best->basis) best = &c;   // same rule as TryGetOwningClaim
            }
            if (!mine) return false;   // handle not among this channel's claims (should not happen)

            const std::uint32_t badBits = (owned | denied) & ~static_cast<std::uint32_t>(APMF_API::kEquipCat_All);
            const std::uint32_t ownedNow  = owned  & APMF_API::kEquipCat_All;
            const std::uint32_t deniedNow = denied & APMF_API::kEquipCat_All;
            if (badBits != 0 && badBits != mine->equipBadScopeBits) {
                spdlog::warn("[apmf][equip-auth] actor=0x{} h={} scope carries category bit(s) 0x{} outside this ABI's "
                             "kEquipCat_All (0x{}) -- masked off (a client built against a later APMF degrades to what "
                             "this one knows).",
                             apmf::log::Hex(formID), handle, apmf::log::Hex(badBits, 0),
                             apmf::log::Hex(static_cast<std::uint32_t>(APMF_API::kEquipCat_All), 0));
            }
            mine->equipBadScopeBits = badBits;
            const bool changed = (mine->equipOwned != ownedNow) || (mine->equipDenied != deniedNow);
            if (changed) { mine->equipOwned = ownedNow; mine->equipDenied = deniedNow; }
            const bool owner = (best == mine);
            spdlog::info("[ctl] 0x{} ~ ch.{} {} SET-EQUIP-SCOPE (h={}, owned=0x{}, denied=0x{}, {}, {}).",
                         apmf::log::Hex(formID), channel->ChannelNo(), channel->Name(),
                         handle, apmf::log::Hex(ownedNow, 2), apmf::log::Hex(deniedNow, 2),
                         changed ? "changed" : "unchanged", owner ? "owner" : "not owner");
            if (owner && changed) {
                // Writer thread: the channel only POSTS from this; the equip calls
                // themselves run after Publish (same hop as ApplySetEquipSet).
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(formID);
                channel->OnOwnerChanged(formID, actor, mine->param);
            }
            return changed;
        }
        return false;   // handle's channel not found on this NPC (should not happen)
    }

    // ABI v33 (ch.17): the PER-ITEM DENY list of an existing claim. Writer-thread-only, ApplySetEquipScope's
    // shape: look the claim up via m_index, store on the Claim whether or not it owns the channel. A CHANGED
    // list on the owner is a declaration event (the enforce pass may now unequip a worn item it names) -> one
    // main-thread hop after Publish. An unchanged re-send fires nothing (a deny list is a POLICY, like the
    // scope). Returns whether the STORED list changed (Publish gate).
    bool ControlMap::ApplySetEquipDeny(Handle handle, const RE::FormID* forms, std::uint32_t count, std::uint32_t requested,
                                       MapType& map) {
        auto idxIt = m_index.find(handle);
        if (idxIt == m_index.end()) return false;   // unknown/stale

        auto* expected = Registry::Get().ChannelForIntent(APMF_API::kIntent_EquipAuthority);
        if (!expected || idxIt->second.second != expected) return false;   // not an EquipAuthority claim

        const RE::FormID formID  = idxIt->second.first;
        Channel*         channel = idxIt->second.second;

        auto npcIt = map.find(formID);
        if (npcIt == map.end()) return false;
        auto& npc = npcIt->second;

        for (auto& cc : npc.channels) {
            if (cc.channel != channel) continue;
            Claim* mine = nullptr;
            const Claim* best = cc.claims.empty() ? nullptr : &cc.claims.front();
            for (auto& c : cc.claims) {
                if (c.handle == handle) mine = &c;
                if (best && c.basis > best->basis) best = &c;   // same rule as TryGetOwningClaim
            }
            if (!mine) return false;   // handle not among this channel's claims (should not happen)

            // Defensive re-clamp (already clamped at enqueue).
            const std::uint32_t n = (forms && count < APMF_API::kMaxEquipDeny) ? count : (forms ? APMF_API::kMaxEquipDeny : 0u);
            bool changed = (mine->equipDenyCount != n);
            for (std::uint32_t i = 0; i < n && !changed; ++i) changed = (mine->equipDenyForms[i] != forms[i]);
            if (changed) {
                mine->equipDenyCount = n;
                for (std::uint32_t i = 0; i < APMF_API::kMaxEquipDeny; ++i) mine->equipDenyForms[i] = (i < n) ? forms[i] : 0;
            }
            // Once per handle per distinct overflow (equipRequested's shape): the forms past the bound are
            // NOT denied, and the log must say so.
            if (requested > APMF_API::kMaxEquipDeny && requested != mine->equipDenyRequested) {
                spdlog::warn("[apmf][equip-auth] actor=0x{} h={} per-item deny list truncated to {} (got {}) -- the forms "
                             "past the bound are NOT denied.",
                             apmf::log::Hex(formID), handle, APMF_API::kMaxEquipDeny, requested);
            }
            mine->equipDenyRequested = (requested > APMF_API::kMaxEquipDeny) ? requested : 0;
            const bool owner = (best == mine);
            std::string list;
            for (std::uint32_t i = 0; i < n; ++i) list += (list.empty() ? "0x" : " 0x") + apmf::log::Hex(forms[i]);
            spdlog::info("[ctl] 0x{} ~ ch.{} {} SET-EQUIP-DENY (h={}, {} form(s) [{}], {}, {}).",
                         apmf::log::Hex(formID), channel->ChannelNo(), channel->Name(), handle, n, list,
                         changed ? "changed" : "unchanged", owner ? "owner" : "not owner");
            if (owner && changed) {
                // Writer thread: the channel only POSTS from this. The unequip itself runs after Publish
                // (same hop as ApplySetEquipScope).
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(formID);
                channel->OnOwnerChanged(formID, actor, mine->param);
            }
            return changed;
        }
        return false;   // handle's channel not found on this NPC (should not happen)
    }

    void ControlMap::OnActorUpdate(RE::Actor* actor) {
        // ANY thread (field-proven: the Character 0xAD seat is not single-threaded).
        // Relaxed pre-gate: near-zero cost while nothing is controlled -- no atomic
        // shared_ptr traffic at all until m_anyControlled goes non-zero.
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return;

        // Acquire-load a LOCAL shared_ptr copy of the published snapshot. This
        // freezes one generation for the rest of this call: even if Drain publishes
        // a newer one concurrently, `snap` keeps this generation alive (refcount) and
        // every read below sees a fully-built, self-consistent map -- no torn reads.
        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto it = snap->find(actor->GetFormID());   // the single hash lookup
        if (it == snap->end()) return;               // uncontrolled NPC -> done

        const NpcCtl& npc = it->second;   // read-only view; see ControlMap.h for the obsTick exception
        if (!npc.handle.get()) return;             // unloaded; the Drain sweep reclaims it

        for (auto& cs : npc.channels) {
            if (cs.channel) cs.channel->Tick(it->first, actor);   // most channels no-op (clean block)
        }

        // The ONE reader-side mutation: obsTick is `mutable std::atomic`, so this is
        // safe through the const NpcCtl& above even though everything else in the
        // snapshot is read-only (ControlMap.h). Relaxed: a pure logging-cadence
        // counter with no other memory dependent on its ordering.
        if ((npc.obsTick.fetch_add(1, std::memory_order_relaxed) + 1) % kObsEvery != 0) return;
        auto*      pkg  = actor->GetCurrentPackage();
        RE::FormID id   = pkg ? pkg->GetFormID() : 0;
        const bool same = (id == npc.pkgAtCapture);
        std::string engaged;
        for (auto& cs : npc.channels) {
            if (!cs.channel) continue;
            if (!engaged.empty()) engaged += ',';
            engaged += cs.channel->Name();
        }
        // `same` compares with the CAPTURE (the package the actor ran when we first claimed it), so it
        // says nothing about movement between samples. `changed` is vs the previous sample for this actor.
        const std::uint32_t prev = npc.obsLastPkg.exchange(id, std::memory_order_relaxed);
        const char*         chg  = prev == 0xFFFFFFFFu ? "first-sample" : (prev != id ? "CHANGED-since-last-sample" : "unchanged");
        std::string         vsCapture = same ? std::string("same-as-capture")
                                             : std::format("differs-from-capture(0x{})", apmf::log::Hex(npc.pkgAtCapture));
        spdlog::info("[obs] 0x{} pkg=0x{}({}) [{}] {} engaged=[{}]",
                     apmf::log::Hex(actor->GetFormID()), apmf::log::Hex(id), PkgTypeName(pkg),
                     vsCapture, chg, engaged.c_str());
    }

    bool ControlMap::TryGetOwningClaim(RE::FormID actor, Intent intent,
                                       APMF_API::APMF_Param& outParam) const {
        // ANY thread -- the allowance-template T2 thunks (core/Allowance.h,
        // CastGate.cpp/EquipGate.cpp) call this from combat-thread hooks. Same
        // RCU discipline as OnActorUpdate: relaxed pre-gate so an uncontrolled
        // world costs one relaxed load, then one acquire-load of a LOCAL snapshot
        // copy + one hash lookup on that frozen generation -- no torn reads, no
        // UAF even if Drain publishes a newer generation mid-call. Never touches
        // obsTick (a separate reader path from OnActorUpdate) or anything else.
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return false;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto it = snap->find(actor);
        if (it == snap->end()) return false;   // uncontrolled actor -> the common case

        const NpcCtl& npc = it->second;
        if (!npc.handle.get()) return false;   // unloaded; the Drain sweep reclaims it

        // Registry is immutable after load -- safe to consult from any thread.
        auto* channel = Registry::Get().ChannelForIntent(intent);
        if (!channel) return false;

        for (const auto& cs : npc.channels) {
            if (cs.channel != channel) continue;
            if (cs.claims.empty()) return false;
            // Winner = highest basis; tie -> earliest -- the SAME arbitration
            // rule as ApplyRequest's oldBest / ApplyRelease's ownerOf.
            // Deliberately NOT ControlMap.h::BetterClaim: this generic reader is
            // never called for kIntent_Cast (its callers pass MovementBlock,
            // CombatAction, SelectSpell, Equipment or OfferPackage), and every
            // non-cast claim has castFlags == 0, so the comparator's deny-only tie
            // rule could not change an answer here. Left as the plain strict compare
            // so the cast-specific rule lives only where cast claims do.
            const Claim* best = &cs.claims.front();
            for (const auto& c : cs.claims) {
                if (c.basis > best->basis) best = &c;
            }
            outParam = best->param;
            return true;
        }
        return false;   // this NPC is controlled, but not on this channel
    }

    bool ControlMap::TryGetOwningClaim(RE::FormID actor, Intent intent, APMF_API::APMF_Param& outParam,
                                       RE::FormID* outAllowSet, std::uint32_t& outAllowCount) const {
        // Same RCU discipline/pre-gate/lookup as the 3-arg overload above -- this
        // is a separate, independent snapshot load + lookup (not a wrapper around
        // the other overload) so both stay simple single-pass reads with no shared
        // mutable state between them.
        outAllowCount = 0;
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return false;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto it = snap->find(actor);
        if (it == snap->end()) return false;

        const NpcCtl& npc = it->second;
        if (!npc.handle.get()) return false;

        auto* channel = Registry::Get().ChannelForIntent(intent);
        if (!channel) return false;

        for (const auto& cs : npc.channels) {
            if (cs.channel != channel) continue;
            if (cs.claims.empty()) return false;
            const Claim* best = &cs.claims.front();
            for (const auto& c : cs.claims) {
                if (c.basis > best->basis) best = &c;
            }
            outParam = best->param;
            // Copy the allow-set OUT BY VALUE (bounded, <=kMaxSpellAllowList
            // uint32_t) rather than handing back a pointer/span into `best`
            // (snapshot-owned storage) -- see ControlMap.h's comment on this
            // overload: the copy has no RCU-lifetime coupling to `snap` once this
            // call returns, so it stays valid however long the caller keeps it,
            // even across a concurrent Drain/Publish.
            if (outAllowSet && best->altCount > 0) {
                outAllowCount = best->altCount;
                for (std::uint32_t i = 0; i < outAllowCount; ++i) outAllowSet[i] = best->altForms[i];
            }
            return true;
        }
        return false;   // this NPC is controlled, but not on this channel
    }

    bool ControlMap::TryGetOwningClaimBasis(RE::FormID actor, Intent intent,
                                            APMF_API::APMF_Param& outParam, float& outBasis,
                                            Handle* outHandle) const {
        // ch.19's composite expansion needs the winning claim's BASIS as well as its
        // param (see ControlMap.h). Deliberately an independent single-pass read, the
        // same shape as the two overloads above rather than a wrapper around them, so
        // each stays one snapshot load + one lookup with no shared mutable state.
        outBasis = 0.0f;
        if (outHandle) *outHandle = APMF_API::kInvalidHandle;
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return false;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto it = snap->find(actor);
        if (it == snap->end()) return false;

        const NpcCtl& npc = it->second;
        if (!npc.handle.get()) return false;

        auto* channel = Registry::Get().ChannelForIntent(intent);
        if (!channel) return false;

        for (const auto& cs : npc.channels) {
            if (cs.channel != channel) continue;
            if (cs.claims.empty()) return false;
            // Winner = highest basis; tie -> earliest. The SAME plain strict compare
            // the generic readers use, for the same reason: this is never called for
            // kIntent_Cast, and every non-cast claim has castFlags == 0, so
            // ControlMap.h::BetterClaim's deny-only tie rule could not change an
            // answer here.
            const Claim* best = &cs.claims.front();
            for (const auto& c : cs.claims) {
                if (c.basis > best->basis) best = &c;
            }
            outParam = best->param;
            outBasis = best->basis;
            if (outHandle) *outHandle = best->handle;
            return true;
        }
        return false;   // this NPC is controlled, but not on this channel
    }

    bool ControlMap::TryGetCastClaim(RE::FormID actor, RE::FormID& outSpell, RE::FormID& outProxy,
                                     std::uint32_t* outFlags) const {
        // Same RCU reader discipline as TryGetOwningClaim (any thread): relaxed
        // pre-gate, one acquire-load of a LOCAL frozen snapshot, one hash lookup.
        // Reads the winning kIntent_Cast claim's spell (param.form) + castProxy --
        // the two FormIDs Allowance::AllowedCast permits while the claim stands --
        // and (optionally) its CastFlags (e.g. kCastFlag_LeftHand) for hand-scoped
        // callers (CastGate/EquipGate's per-hand deny, INVARIANTS #18).
        outSpell = 0;
        outProxy = 0;
        if (outFlags) *outFlags = 0;
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return false;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto it = snap->find(actor);
        if (it == snap->end()) return false;

        const NpcCtl& npc = it->second;
        if (!npc.handle.get()) return false;

        auto* channel = Registry::Get().ChannelForIntent(APMF_API::kIntent_Cast);
        if (!channel) return false;

        for (const auto& cs : npc.channels) {
            if (cs.channel != channel) continue;
            if (cs.claims.empty()) return false;
            // Winner = the ONE comparator (ControlMap.h::BetterClaim), the same rule
            // every other winner-selection in this class uses: higher basis wins; at
            // an equal basis a deny-only claim loses to a driving one; otherwise the
            // earliest keeps it.
            //
            // ---- THE CANDIDATE SET IS THE *LIVE* CLAIMS (F5-3, fixed 2026-09-08) ----
            // A claim whose TTL has elapsed is treated as ALREADY GONE, without
            // waiting for the Drain auto-release pass to publish it away. That rule is
            // older than this comment; what changed is WHERE it is applied. It used to
            // run as a single test on the winner AFTER the comparator had already
            // picked it, which silently made a lapsed claim able to speak for the
            // whole channel: with a high-basis LAPSED claim and a lower-basis LIVE one
            // standing together -- ordinary while a client re-requests at one uniform
            // basis, or holds a floor under a gambit -- the winner-only test returned
            // false and the LIVE claim's answer vanished with it, for up to a frame,
            // until the sweep ran. On this reader (Allowance::AllowedCast) that means
            // the live claim's DENY is dropped and the AI is free on a hand a live
            // claim is holding; on the seat readers it means the live claim is not
            // driven at all. Both are the "unclaimed gap" class the TTL floor exists
            // to remove, manufactured by the very test that enforces the TTL.
            //
            // So skip lapsed claims as CANDIDATES and let the comparator rank what is
            // actually live. Nothing else moves: with no lapsed claim in the list this
            // is byte-identical to the old code, an all-lapsed list still returns
            // false, and the comparator itself is untouched -- it never sees a claim
            // it would have been asked to rank before. The four winner-selecting cast
            // reads all do this the same way, or they would disagree about who owns a
            // hand (ControlMap.h::BetterClaim's "they MUST all agree").
            const auto nowMs = apmf::clock::MonotonicMs();
            const Claim* best = nullptr;
            for (const auto& c : cs.claims) {
                if (c.expiresMs != 0 && nowMs >= c.expiresMs) continue;   // lapsed -- already gone
                if (!best || BetterClaim(c, *best)) best = &c;
            }
            if (!best) return false;   // every claim here has lapsed -- nothing live to answer for

            outSpell = best->param.form;
            outProxy = best->castProxy;
            if (outFlags) *outFlags = best->castFlags;
            return true;
        }
        return false;   // controlled, but not on the cast channel
    }

    bool ControlMap::CastFacetOutranks(RE::FormID actor, float basis, Handle& outHandle, float& outBasis,
                                       std::uint32_t& outFlags) const {
        outHandle = APMF_API::kInvalidHandle;
        outBasis  = 0.0f;
        outFlags  = 0;
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return false;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto it = snap->find(actor);
        if (it == snap->end()) return false;

        auto* channel = Registry::Get().ChannelForIntent(APMF_API::kIntent_Cast);
        if (!channel) return false;

        const auto nowMs = apmf::clock::MonotonicMs();
        for (const auto& cs : it->second.channels) {
            if (cs.channel != channel) continue;
            for (const auto& c : cs.claims) {
                if (c.expiresMs != 0 && nowMs >= c.expiresMs) continue;   // lapsed -- already gone (F5-3)
                const bool denyOnly = (c.castFlags & APMF_API::kCastFlag_DenyHandOnly) != 0;
                const bool outranks = c.basis > basis || (c.basis == basis && !denyOnly);
                if (outranks && (outHandle == APMF_API::kInvalidHandle || c.basis > outBasis)) {
                    outHandle = c.handle;
                    outBasis  = c.basis;
                    outFlags  = c.castFlags;
                }
            }
        }
        return outHandle != APMF_API::kInvalidHandle;
    }

    bool ControlMap::TryGetCastSeatClaim(RE::FormID actor, CastSeatClaim& out) const {
        // The FIVE-SEAT read (core/CastSeats.cpp, core/EquipGate.cpp). Same RCU reader
        // discipline as TryGetCastClaim above -- ANY thread; relaxed pre-gate, ONE
        // acquire-load of a LOCAL frozen snapshot generation, ONE hash lookup, then
        // everything the seats need copied OUT BY VALUE so nothing aliases
        // snapshot-owned storage past this call (INVARIANTS #12).
        //
        // RELEASE ORDERING (Docs/INVARIANTS.md #20). A release removes the claim from
        // the writer's private working copy and only then Publish()es it, so a reader
        // sees EITHER the old generation (claim live, seats answer) OR the new one
        // (claim gone -> `false` here -> every seat chains to the engine). There is no
        // torn intermediate and no stale-claim window: the cleared claim is published
        // BEFORE anything else the release does (the proxy teardown is deliberately
        // deferred one main-thread hop past the publish -- channels/CastCompose.cpp).
        out = CastSeatClaim{};
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return false;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto it = snap->find(actor);
        if (it == snap->end()) return false;

        const NpcCtl& npc = it->second;
        if (!npc.handle.get()) return false;

        auto* channel = Registry::Get().ChannelForIntent(APMF_API::kIntent_Cast);
        if (!channel) return false;

        for (const auto& cs : npc.channels) {
            if (cs.channel != channel) continue;
            if (cs.claims.empty()) return false;
            // Winner = the ONE comparator (ControlMap.h::BetterClaim), the same rule
            // every other winner-selection in this class uses -- ranking only the LIVE
            // claims (F5-3; the full rationale is on TryGetCastClaim above). A claim
            // whose TTL has elapsed is treated as ALREADY GONE without waiting for the
            // Drain auto-release pass: that pass runs once per frame, a combat-thread
            // seat can run several times inside that frame, and a seat answering from
            // an expired claim is exactly the "unprotected drive" hazard the TTL exists
            // to prevent. Skipping lapsed candidates rather than testing only the
            // winner keeps that guarantee AND stops a lapsed claim from hiding a live
            // lower-basis one for up to a frame.
            const auto nowMs = apmf::clock::MonotonicMs();
            const Claim* best = nullptr;
            for (const auto& c : cs.claims) {
                if (c.expiresMs != 0 && nowMs >= c.expiresMs) continue;   // lapsed -- already gone
                if (!best || BetterClaim(c, *best)) best = &c;
            }
            if (!best) return false;   // every claim here has lapsed -- nothing live to answer for

            out.spell        = best->param.form;
            out.proxy        = best->castProxy;
            out.target       = best->castTarget;
            out.targetHandle = best->castTargetHandle;
            out.flags        = best->castFlags;
            out.expiresMs    = best->expiresMs;
            out.carrier      = best->castCarrier;   // ABI v50: the seats read this, never the raw flag
            return true;
        }
        return false;   // controlled, but not on the cast channel
    }

    bool ControlMap::TryGetCastClaimForHand(RE::FormID actor, CastHand hand, RE::FormID& outSpell,
                                            RE::FormID& outProxy, std::uint32_t* outFlags) const {
        // feat/per-hand-cast-claims. `kUnknown` is byte-identical to the unscoped
        // overload (the pre-existing actor-wide floor for a caller that cannot
        // resolve a hand) -- see ControlMap.h.
        if (hand == CastHand::kUnknown) return TryGetCastClaim(actor, outSpell, outProxy, outFlags);

        outSpell = 0;
        outProxy = 0;
        if (outFlags) *outFlags = 0;
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return false;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto it = snap->find(actor);
        if (it == snap->end()) return false;

        const NpcCtl& npc = it->second;
        if (!npc.handle.get()) return false;

        auto* channel = Registry::Get().ChannelForIntent(APMF_API::kIntent_Cast);
        if (!channel) return false;

        for (const auto& cs : npc.channels) {
            if (cs.channel != channel) continue;
            if (cs.claims.empty()) return false;
            // Winner = highest basis AMONG CLAIMS THAT OCCUPY `hand` (a
            // kCastFlag_DualCast claim occupies both); a claim on the OTHER hand is
            // simply not a candidate here -- never mixed into this arbitration, and
            // never able to mask this hand's own claim regardless of its basis.
            // Lapsed claims are not candidates -- same treat-as-gone rule, applied to
            // the candidate SET rather than only to the winner (F5-3; rationale on
            // TryGetCastClaim above). It matters most here: this hand's live floor
            // being masked by a lapsed claim on the same hand is precisely how an
            // ALLOWANCE reader ends up dropping a deny the client still holds.
            const auto nowMs = apmf::clock::MonotonicMs();
            const Claim* best = nullptr;
            for (const auto& c : cs.claims) {
                if (!ClaimOccupiesHand(c.castFlags, hand)) continue;
                if (c.expiresMs != 0 && nowMs >= c.expiresMs) continue;   // lapsed -- already gone
                if (!best || BetterClaim(c, *best)) best = &c;   // ONE comparator (ControlMap.h)
            }
            if (!best) return false;   // no LIVE claim occupies this hand -- not this hand's business

            outSpell = best->param.form;
            outProxy = best->castProxy;
            if (outFlags) *outFlags = best->castFlags;
            return true;
        }
        return false;   // controlled, but not on the cast channel
    }

    bool ControlMap::TryGetCastSeatClaimForHand(RE::FormID actor, CastHand hand, CastSeatClaim& out) const {
        // feat/per-hand-cast-claims. `kUnknown` forwards to the unscoped overload,
        // byte-identical to its existing behavior (see ControlMap.h).
        if (hand == CastHand::kUnknown) return TryGetCastSeatClaim(actor, out);

        out = CastSeatClaim{};
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return false;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto it = snap->find(actor);
        if (it == snap->end()) return false;

        const NpcCtl& npc = it->second;
        if (!npc.handle.get()) return false;

        auto* channel = Registry::Get().ChannelForIntent(APMF_API::kIntent_Cast);
        if (!channel) return false;

        for (const auto& cs : npc.channels) {
            if (cs.channel != channel) continue;
            if (cs.claims.empty()) return false;
            // Winner = highest basis AMONG CLAIMS THAT OCCUPY `hand` -- same
            // per-hand arbitration as TryGetCastClaimForHand above.
            // Lapsed claims are not candidates -- same TTL-as-gone treatment as
            // TryGetCastSeatClaim above, applied to the candidate SET (F5-3).
            const auto nowMs = apmf::clock::MonotonicMs();
            const Claim* best = nullptr;
            for (const auto& c : cs.claims) {
                if (!ClaimOccupiesHand(c.castFlags, hand)) continue;
                if (c.expiresMs != 0 && nowMs >= c.expiresMs) continue;   // lapsed -- already gone
                if (!best || BetterClaim(c, *best)) best = &c;   // ONE comparator (ControlMap.h)
            }
            if (!best) return false;   // no LIVE claim occupies this hand

            out.spell        = best->param.form;
            out.proxy        = best->castProxy;
            out.target       = best->castTarget;
            out.targetHandle = best->castTargetHandle;
            out.flags        = best->castFlags;
            out.expiresMs    = best->expiresMs;
            out.carrier      = best->castCarrier;   // ABI v50: the seats read this, never the raw flag
            return true;
        }
        return false;   // controlled, but not on the cast channel
    }

    bool ControlMap::TryGetCastSeatClaimForForm(RE::FormID actor, RE::FormID form, CastSeatClaim& out) const {
        // feat/per-hand-cast-claims. core/CastSeats.cpp's four caster-vtable seats
        // and core/CastClassify.cpp's SEAT 0 never resolve a hand -- they already
        // know the candidate FORM they are deliberating about. Search every LIVE
        // (unexpired) claim on the cast channel for the one whose driven form
        // (proxy, else spell) equals `form`. Two claims on different forms never
        // compete for one magic-item instance; if several share the form, the
        // BetterClaim-best answers (APMF-B49).
        out = CastSeatClaim{};
        if (form == 0) return false;
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return false;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto it = snap->find(actor);
        if (it == snap->end()) return false;

        const NpcCtl& npc = it->second;
        if (!npc.handle.get()) return false;

        auto* channel = Registry::Get().ChannelForIntent(APMF_API::kIntent_Cast);
        if (!channel) return false;

        const auto nowMs = apmf::clock::MonotonicMs();
        for (const auto& cs : npc.channels) {
            if (cs.channel != channel) continue;
            // APMF-B49: when several live claims drive the same form (a same-hand,
            // same-spell pair), answer with the BetterClaim-best of them, not the first
            // in vector order -- the ONE comparator (ControlMap.h).
            const Claim* best = nullptr;
            for (const auto& c : cs.claims) {
                if (c.expiresMs != 0 && nowMs >= c.expiresMs) continue;   // gone -- do not let it match
                const RE::FormID driven = c.castProxy ? c.castProxy : c.param.form;
                if (driven == 0 || driven != form) continue;
                if (!best || BetterClaim(c, *best)) best = &c;
            }
            if (!best) return false;
            out.spell        = best->param.form;
            out.proxy        = best->castProxy;
            out.target       = best->castTarget;
            out.targetHandle = best->castTargetHandle;
            out.flags        = best->castFlags;
            out.expiresMs    = best->expiresMs;
            out.carrier      = best->castCarrier;   // ABI v50: the seats read this, never the raw flag
            out.handle       = best->handle;
            return true;
        }
        return false;   // controlled, but not on the cast channel
    }

    std::size_t ControlMap::LiveCastClaims(RE::FormID actor, CastSeatClaim* out, std::size_t max) const {
        // Bound-bow plan 1.3 / 2.3: every live DRIVING claim on the cast channel, copied out with its handle.
        if (!out || max == 0) return 0;
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return 0;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto it = snap->find(actor);
        if (it == snap->end()) return 0;

        const NpcCtl& npc = it->second;
        if (!npc.handle.get()) return 0;

        auto* channel = Registry::Get().ChannelForIntent(APMF_API::kIntent_Cast);
        if (!channel) return 0;

        const auto  nowMs = apmf::clock::MonotonicMs();
        std::size_t n     = 0;
        for (const auto& cs : npc.channels) {
            if (cs.channel != channel) continue;
            for (const auto& c : cs.claims) {
                if (n >= max) break;
                if (c.expiresMs != 0 && nowMs >= c.expiresMs) continue;                   // gone
                if ((c.castFlags & APMF_API::kCastFlag_DenyHandOnly) != 0) continue;     // a floor drives nothing
                if (c.param.form == 0) continue;
                auto& o        = out[n++];
                o              = CastSeatClaim{};
                o.spell        = c.param.form;
                o.proxy        = c.castProxy;
                o.target       = c.castTarget;
                o.targetHandle = c.castTargetHandle;
                o.flags        = c.castFlags;
                o.expiresMs    = c.expiresMs;
                o.carrier      = c.castCarrier;
                o.handle       = c.handle;
            }
            return n;
        }
        return n;   // controlled, but not on the cast channel
    }

    RE::FormID ControlMap::GetCastProxy(Handle handle) const {
        // ABI v6 observability (APMF_API_v6::GetCastProxy). Keyed by HANDLE ALONE
        // (the client may not have the actor FormID at every call site) -- scans
        // the small controlled set rather than a single hash lookup, same
        // trade-off ClaimedActors already makes. Never the hot per-tick path.
        if (handle == APMF_API::kInvalidHandle) return 0;
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return 0;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        const auto nowMs = apmf::clock::MonotonicMs();
        for (const auto& [fid, npc] : *snap) {
            for (const auto& cs : npc.channels) {
                for (const auto& c : cs.claims) {
                    if (c.handle != handle) continue;
                    // Same "expired but not yet swept" treat-as-gone rule as
                    // TryGetCastSeatClaimForForm -- never hand back a proxy for a
                    // claim the writer's TTL pass is about to release.
                    if (c.expiresMs != 0 && nowMs >= c.expiresMs) return 0;
                    return c.castProxy;   // 0 by construction on every non-cast claim
                }
            }
        }
        return 0;   // unknown/stale/released handle
    }

    bool ControlMap::IsClaimLive(Handle handle) const {
        // ABI v6 observability (APMF_API_v6::IsClaimLive). Same handle-keyed scan
        // and TTL-as-gone treatment as GetCastProxy above.
        if (handle == APMF_API::kInvalidHandle) return false;
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return false;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        const auto nowMs = apmf::clock::MonotonicMs();
        for (const auto& [fid, npc] : *snap) {
            for (const auto& cs : npc.channels) {
                for (const auto& c : cs.claims) {
                    if (c.handle != handle) continue;
                    if (c.expiresMs != 0 && nowMs >= c.expiresMs) return false;
                    return true;
                }
            }
        }
        return false;   // unknown/stale/released handle
    }

    std::vector<RE::Actor*> ControlMap::ClaimedActors(Intent intent) const {
        // Observability/probe use only (Docs/SPEC-PACKAGE-HOLD.md §4). Same RCU
        // discipline as TryGetOwningClaim: relaxed pre-gate, one acquire-load of a
        // LOCAL frozen snapshot copy. Read-only -- does not touch obsTick or
        // anything else; never called from the hot per-tick path.
        std::vector<RE::Actor*> out;
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return out;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto* channel = Registry::Get().ChannelForIntent(intent);
        if (!channel) return out;

        for (const auto& [fid, npc] : *snap) {
            auto actor = npc.handle.get();
            if (!actor) continue;   // unloaded; the Drain sweep reclaims it
            for (const auto& cs : npc.channels) {
                if (cs.channel == channel && !cs.claims.empty()) { out.push_back(actor.get()); break; }
            }
        }
        return out;
    }

    void ControlMap::OwnLosCastPairs(std::vector<std::pair<RE::FormID, RE::FormID>>& out) const {
        // Same RCU discipline as ClaimedActors: relaxed pre-gate, one acquire-load of a LOCAL
        // frozen snapshot copy, read-only. Expired-but-not-swept claims are treated as gone
        // (the TryGetCastSeatClaimForForm rule): never keep a pair warm for a claim the
        // writer's TTL pass is about to release.
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto* channel = Registry::Get().ChannelForIntent(APMF_API::kIntent_Cast);
        if (!channel) return;

        const auto nowMs = apmf::clock::MonotonicMs();
        for (const auto& [fid, npc] : *snap) {
            for (const auto& cs : npc.channels) {
                if (cs.channel != channel) continue;
                for (const auto& c : cs.claims) {
                    if (c.expiresMs != 0 && nowMs >= c.expiresMs) continue;
                    if ((c.castFlags & APMF_API::kCastFlag_OwnLineOfSight) == 0) continue;
                    if ((c.castFlags & APMF_API::kCastFlag_DenyHandOnly) != 0) continue;
                    if (c.castTarget == 0 || c.castTarget == fid) continue;
                    out.emplace_back(fid, c.castTarget);
                }
            }
        }
    }

    void ControlMap::OwnLosPinPairs(std::vector<std::pair<RE::FormID, RE::FormID>>& out) const {
        // Same discipline as OwnLosCastPairs. Pin claims carry no TTL (expiresMs 0); the check
        // stays for symmetry.
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto* channel = Registry::Get().ChannelForIntent(APMF_API::kIntent_TargetPin);
        if (!channel) return;

        const auto nowMs = apmf::clock::MonotonicMs();
        for (const auto& [fid, npc] : *snap) {
            for (const auto& cs : npc.channels) {
                if (cs.channel != channel) continue;
                for (const auto& c : cs.claims) {
                    if (c.expiresMs != 0 && nowMs >= c.expiresMs) continue;
                    if ((static_cast<std::uint32_t>(c.param.ival) & APMF_API::kTargetPin_OwnLineOfSight) == 0) continue;
                    if (c.param.form == 0 || c.param.form == fid) continue;
                    out.emplace_back(fid, c.param.form);
                }
            }
        }
    }

    bool ControlMap::TryGetEquipSet(RE::FormID actor, EquipSetView& out) const {
        // ANY thread -- core/EquipSink.cpp's thunk calls this from whatever engine
        // thread performs an equip. Same RCU discipline as TryGetOwningClaim:
        // relaxed pre-gate, one acquire-load of a LOCAL snapshot copy, one hash
        // lookup on that frozen generation, copy OUT BY VALUE, return. No form
        // lookup, no lock, nothing mutated (INVARIANTS #12/#13).
        if (m_anyControlled.load(std::memory_order_relaxed) == 0) return false;

        std::shared_ptr<const MapType> snap = m_published.load(std::memory_order_acquire);
        auto it = snap->find(actor);
        if (it == snap->end()) return false;   // unclaimed actor -> the common case

        const NpcCtl& npc = it->second;
        if (!npc.handle.get()) return false;   // unloaded; the Drain sweep reclaims it

        // Registry is immutable after load -- safe to consult from any thread.
        auto* channel = Registry::Get().ChannelForIntent(APMF_API::kIntent_EquipAuthority);
        if (!channel) return false;

        for (const auto& cs : npc.channels) {
            if (cs.channel != channel) continue;
            if (cs.claims.empty()) return false;
            // Winner = highest basis; tie -> earliest -- the same plain strict
            // compare TryGetOwningClaim uses (no cast claim ever sits on this
            // channel, so BetterClaim's deny-only tie rule cannot apply).
            const Claim* best = &cs.claims.front();
            for (const auto& c : cs.claims) {
                if (c.basis > best->basis) best = &c;
            }
            out.count = (best->equipCount < APMF_API::kMaxEquipSet) ? best->equipCount : APMF_API::kMaxEquipSet;
            for (std::uint32_t i = 0; i < out.count; ++i) { out.forms[i] = best->equipForms[i]; out.slots[i] = best->equipSlots[i]; }
            for (std::uint32_t i = out.count; i < APMF_API::kMaxEquipSet; ++i) { out.forms[i] = 0; out.slots[i] = 0; }
            std::memcpy(out.uids, best->equipUids, sizeof(out.uids));   // ABI v25: the instance, same generation
            out.flags = static_cast<std::uint32_t>(best->param.ival);   // APMF_Param::ival is int32
            // ABI v9: the scope rides the SAME read as the set -- one generation.
            out.owned  = best->equipOwned;
            out.denied = best->equipDenied;
            out.handle = best->handle;   // ABI v22 / D2: the claim the sink ranks its denies with
            // ABI v33: the per-item deny list rides the SAME read -- one generation with the set and scope.
            out.denyCount = (best->equipDenyCount < APMF_API::kMaxEquipDeny) ? best->equipDenyCount : APMF_API::kMaxEquipDeny;
            std::memcpy(out.denyForms, best->equipDenyForms, sizeof(out.denyForms));   // zero past the count (Apply keeps it so)
            return true;
        }
        return false;   // this NPC is controlled, but not on this channel
    }

    void ControlMap::ReleaseAll(const char* why) {
        // Drain any pending ops first so a just-enqueued claim is not orphaned, then
        // restore + drop every controlled NPC. Writer thread only (see ControlMap.h:
        // confirmed the same MAIN thread as Drain by the [threadcheck] evidence).
        MapType next = *m_current;
        {
            std::vector<PendingOp> ops;
            { std::scoped_lock lock(m_qmx); ops.swap(m_queue); }
            for (const auto& op : ops) {
                switch (op.kind) {
                case PendingOp::Kind::kRequest:      ApplyRequest(op, next);                  break;
                case PendingOp::Kind::kRelease:      ApplyRelease(op.handle, next);           break;
                case PendingOp::Kind::kRepoint:      ApplyRepoint(op.handle, op.param, next); break;
                case PendingOp::Kind::kSetAllowList: ApplySetSpellAllowList(op.handle, op.altForms, op.altCount, next); break;
                case PendingOp::Kind::kCast:         ApplyRequest(op, next);                  break;
                case PendingOp::Kind::kSetEquipSet:  ApplySetEquipSet(op.handle, op.equipForms, op.equipSlots, op.equipInst, op.equipCount, op.equipRequested, next); break;
                case PendingOp::Kind::kSetEquipScope: ApplySetEquipScope(op.handle, op.equipOwned, op.equipDenied, next); break;
                case PendingOp::Kind::kSetEquipDeny:  ApplySetEquipDeny(op.handle, op.equipDenyForms, op.equipDenyCount, op.equipDenyRequested, next); break;
                }
            }
        }
        const std::size_t n = next.size();
        if (n != 0) {
            for (auto& [formID, npc] : next) {
                // Fresh lookup by FormID -- never a cached raw pointer, so no UAF even
                // at kPreLoadGame with a torn-down actor (returns null for a deleted
                // form). channel->Release() is where AV-ledger restore fires
                // (core/AvLedger) -- every one of these completes HERE, strictly
                // before the Publish(MapType{}) below, so a reader can never observe
                // a torn/partially-cleared map: it either still sees the prior
                // (about-to-be-replaced) generation in full, or the fully-empty one.
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(formID);
                for (auto& cs : npc.channels) {
                    if (cs.channel) cs.channel->Release(formID, actor);
                    for (const auto& c : cs.claims)   // each claim gives back its own proxy ref
                        if (c.castProxyRef) PostProxyUnref(formID, c.castProxy);
                }
            }
        }
        m_index.clear();
        if (n != 0 || !m_current->empty()) {
            Publish(MapType{});   // atomically publish the wipe -- no reader ever sees a partial clear
            spdlog::info("[ctl] ReleaseAll ({}) -- {} controlled NPC(s) restored and cleared.", why, n);
        }
    }

    void ControlMap::Clear() {
        // Revert / new game: wipe WITHOUT restoring (see ControlMap.h -- the actors
        // are being replaced; the co-saved AV ledger handles the incoming save).
        // Writer thread only; no channel->Release() calls here by design (unchanged
        // from the pre-RCU behavior), so there is nothing to order against the
        // publish besides the queue clear.
        { std::scoped_lock lock(m_qmx); m_queue.clear(); }
        m_index.clear();
        if (!m_current->empty()) Publish(MapType{});
    }

}
