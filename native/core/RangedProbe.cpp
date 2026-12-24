#include "PCH.h"
#include "core/RangedProbe.h"
#include "core/Allowance.h"
#include "core/BehaviorTreeCatalog.h"
#include "core/Clock.h"
#include "core/CombatStyle.h"      // EngineStyleOf
#include "core/Log.h"
#include "core/MoveProbeLogic.h"   // LeafKindOf: the one list of movers and weapon attacks
#include "core/RangedProbeLogic.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string_view>
#include <unordered_map>

// Win32 INI read -- the same hand-declared extern every INI-gated file in this project uses.
extern "C" __declspec(dllimport) unsigned long __stdcall GetPrivateProfileIntA(
    const char* a_appName, const char* a_keyName, long a_default, const char* a_fileName);

// ============================================================================
// See core/RangedProbe.h. EVERY OFFSET, read off the disassembly of 1.6.1170 / 1.5.97 / 1.7.104 (the same on all three):
//   the leaf's context: [thread +0x128] a data-stack header, +0x130 the offset in it; its first word is the aim controller
//       (enter 0x55624B / 0x4FAA98 / 0x55E0BB; its exit, slot 0x03, reads it the same way: 0x557745 / 0x4FC045 / 0x55F5B5)
//   the aim controller: +0x3C bit 0x40 = released (set 0x7F74F7 / 0x75D1B7 / 0x80C237, cleared by the cancel and the exit
//       0x555E37 / 0x4FA647 / 0x55DCA7); "aim on target" (row RangedProbe.AimOnTarget): the distance from the point aimed at
//       (+0x5C) to the computed impact (+0x74) is below the actor's extent (inventory +0x1A8) plus +0x9C
//   what else a release needs (rows RangedProbe.LeafUpdate, PathTest, Heading): the combat state's byte +0x07 (0x5564B9 / 0x4FACA5 /
//       0x55E329), then the aim's slot 0x07: the yaw (+0x58) within 15 degrees of the way from +0x18 to +0x5C, and the projectile's
//       path. That slot WRITES, so it is never called: its own memory is read, +0x3C bit 0x200 (no test) and bit 0x20 (blocked
//       for longer than 1.5 s), +0xB0 (blocked since, -FLT_MAX = clear or not tested yet). Combat state +0x0A: a start gate (StartGate)
//   the leaf's frame (row RangedProbe.LeafFrame, LeafExit): 12 bytes at the top of the data stack ([thread +0x00] + (+0x0C) - 12),
//       +0 last ask, +4 wait, +8 time drawn; read only when the thread's own frame offset (+0x120) names the same place
//   the combat inventory (controller +0x10): +0x1A0 / +0x1A4 the two optimal distances, +0x19C a maximum (row
//       RangedProbe.ContentBand, the band the engine is content in), +0x1A8 the extent
//   the ranged item: +0x38 min, +0x3C max, its vtable slots 0x05 to 0x07 (min, max, optimal), compared at install
//   the style's cap: row RangedProbe.MaxOptimalRange, float(Actor*), a pure read of the style and three settings
//   the arrow (0x855B98 / 0x7BEC54 / 0x86AD68): Actor slot 0x9E, form type 0x2A at +0x1A, projectile +0x110, speed +0x88,
//       weapon speed +0x170; projectile gravity +0x84 and range +0x8C are record data (static_asserts below)
// THREADS: act / pop run on the actor's combat thread, inside his own controller's update, where the engine makes the same
// reads. The records are under one leaf mutex; no engine call and no log under it.
// ============================================================================

namespace apmf::rangedprobe {

    namespace {
        using namespace apmf::rangedprobelogic;
        using apmf::log::Hex;
        constexpr const char* kIni = "Data/SKSE/Plugins/APMF.ini";

        constexpr std::size_t kLeafN = apmf::cbt::kLeaves.size() + apmf::cbt::kSearchLeaves.size() + apmf::cbt::kParamLeaves.size();
        constexpr std::uint32_t kNone = ~0u;

        static_assert(offsetof(RE::CombatController, state) == 0x08 && offsetof(RE::CombatController, inventory) == 0x10);
        static_assert(offsetof(RE::CombatInventory, unk19C) == 0x19C && offsetof(RE::CombatInventory, unk1A0) == 0x1A0 &&
                      offsetof(RE::CombatInventory, unk1A4) == 0x1A4 && offsetof(RE::CombatInventory, actorExtents) == 0x1A8);
        static_assert(offsetof(RE::BGSProjectile, data) + offsetof(RE::BGSProjectileData, gravity) == 0x84);
        static_assert(offsetof(RE::BGSProjectile, data) + offsetof(RE::BGSProjectileData, speed) == 0x88);
        static_assert(offsetof(RE::BGSProjectile, data) + offsetof(RE::BGSProjectileData, range) == 0x8C);
        static_assert(offsetof(RE::TESObjectWEAP, weaponData) + offsetof(RE::TESObjectWEAP::Data, speed) == 0x170);
        static_assert(offsetof(RE::TESCombatStyle, generalData) == 0x20 && offsetof(RE::CombatStyleGeneralData, defensiveMult) == 4);

        std::atomic<bool> g_on{ false };
        // Written once, Install, before g_on.
        std::unordered_map<std::uintptr_t, std::uint32_t> g_idx;   // leaf vtable -> index
        std::array<const char*, kLeafN> g_name{};
        std::array<bool, kLeafN>        g_moves{};
        std::uint32_t                   g_shotIdx = kNone;         // the RangedAttack leaf
        std::uintptr_t                  g_aimVt = 0, g_itemVt = 0;
        using MaxOptimal_t = float (*)(RE::Actor*);
        using ItemRange_t  = float (*)(const void*);
        MaxOptimal_t g_maxOptimal = nullptr;
        ItemRange_t  g_optimal    = nullptr;
        const char*  g_unverified = nullptr;                       // why the reads are off, null = they are on

        struct SettingRef { const char* key; const char* text; RE::Setting* s; };
        SettingRef g_settings[] = {
            { "fCombatInventoryOptimalRangePercent", "optimalPercent", nullptr },
            { "fCombatProjectileMaxRangeMult", "maxRangeMult", nullptr },
            { "fCombatMaximumProjectileRange", "maxProjectileRange", nullptr },
            { "fCombatRangedDistance", "rangedDistance", nullptr },
            { "fCombatRangedMinimumRange", "rangedMinimum", nullptr },
            { "fCombatMaximumOptimalRangeMin", "maxOptimalMin", nullptr },
            { "fCombatMaximumOptimalRangeMid", "maxOptimalMid", nullptr },
            { "fCombatMaximumOptimalRangeMax", "maxOptimalMax", nullptr },
            { "fCombatOptimalRangeMinBufferDistance", "bufferMin", nullptr },
            { "fCombatOptimalRangeMaxBufferDistance", "bufferMax", nullptr },
            { "fCombatRangedProjectileFiringArc", "firingArc", nullptr },
        };

        struct Rec {
            std::uint64_t seenMs   = 0;
            std::uint32_t lastMove = kNone;   // the running movement leaf (act seen, pop not yet)
            bool          denied = false, started = false;   // the RangedAttack run in progress
            std::uint64_t shotMs = 0;                       // its start
            ShotLines     lines{};
            // The [hold] window.
            bool                        hasPos = false;
            RE::NiPoint3                pos{}, foe{};
            std::uint64_t               posMs = 0;
            std::array<Moved, kLeafN>   byLeaf{};
            Moved                       noLeaf{}, byFoe{};
            std::array<std::uint32_t, kEnds> ends{};
        };
        std::mutex                          g_mx;   // LEAF
        std::unordered_map<RE::FormID, Rec> g_recs;

        // g_mx held. Null when the table is full of actors seen in the last minute.
        Rec* RecOf(RE::FormID a_id, std::uint64_t a_now, bool a_make) {
            auto it = g_recs.find(a_id);
            if (it == g_recs.end()) {
                if (!a_make) return nullptr;
                if (g_recs.size() >= Tuning::kActors) std::erase_if(g_recs, [&](const auto& kv) { return a_now > kv.second.seenMs + 60000; });
                if (g_recs.size() >= Tuning::kActors) return nullptr;
                it = g_recs.try_emplace(a_id).first;
            }
            it->second.seenMs = a_now;
            return &it->second;
        }

        template <class T>
        T At(const void* a_p, std::size_t a_off) {
            T v;
            std::memcpy(&v, static_cast<const std::byte*>(a_p) + a_off, sizeof(T));
            return v;
        }

        // The aim controller of the leaf's context, null when there is none or it is not the class the offsets are of.
        const void* AimOf(void* a_thread, const char*& a_why) {
            const auto* head = At<const void*>(a_thread, 0x128);
            const auto  off  = At<std::uint32_t>(a_thread, 0x130);
            const auto* base = head ? At<const std::byte*>(head, 0x00) : nullptr;
            if (!base || static_cast<std::uint64_t>(off) + sizeof(void*) > At<std::uint32_t>(head, 0x0C)) { a_why = "no context"; return nullptr; }
            const auto* aim = At<const void*>(base, off);
            if (!aim) { a_why = "NO aim controller"; return nullptr; }
            if (At<std::uintptr_t>(aim, 0x00) != g_aimVt) { a_why = "another aim controller class"; return nullptr; }
            return aim;
        }

        // The RangedAttack leaf's own frame, at its exit. A refused leaf pushed ForceFail's bytes instead: then +0x120 disagrees.
        Frame FrameOf(void* a_thread) {
            constexpr std::uint32_t kSize = 12;
            const auto*             base  = At<const std::byte*>(a_thread, 0x00);
            const auto              top   = At<std::uint32_t>(a_thread, 0x0C);
            if (!base || top < kSize || top > At<std::uint32_t>(a_thread, 0x08) || At<std::uint32_t>(a_thread, 0x120) != top - kSize) return {};
            const auto* f = base + (top - kSize);
            return { At<float>(f, 0), At<float>(f, 4), At<float>(f, 8), true };
        }

        bool Ranged(const RE::TESObjectWEAP* a_w) { return a_w && (a_w->IsBow() || a_w->IsCrossbow()); }
        const RE::TESObjectWEAP* WeaponInHand(RE::Actor* a_actor) {
            const auto* f = a_actor->GetEquippedObject(/*left*/ false);
            return f ? f->As<RE::TESObjectWEAP>() : nullptr;
        }

        void NoShotLine(RE::Actor* a_actor, const void* a_cc, void* a_thread, End a_end, const ShotLines& a_l, const Frame& a_f, std::uint64_t a_runMs) {
            const auto        foe  = a_actor->GetActorRuntimeData().currentCombatTarget.get();
            const auto*       weap = WeaponInHand(a_actor);
            const std::string head = fmt::format(
                "[ranged-probe] 0x{} '{}' NO SHOT: {}; foe {}; weapon in hand '{}'; since the last line: refused by a claim {}, not started {}, never "
                "released {}, out of time {}, released {}",
                Hex(a_actor->GetFormID()), a_actor->GetName() ? a_actor->GetName() : "?", EndText(a_end),
                foe ? fmt::format("0x{} '{}' at {:.0f}", Hex(foe->GetFormID()), foe->GetName() ? foe->GetName() : "?",
                                  a_actor->GetPosition().GetDistance(foe->GetPosition()))
                    : std::string("none"),
                weap && weap->GetName() ? weap->GetName() : "?", a_l.since[static_cast<std::size_t>(End::kDenied)],
                a_l.since[static_cast<std::size_t>(End::kNoStart)], a_l.since[static_cast<std::size_t>(End::kNoRelease)],
                a_l.since[static_cast<std::size_t>(End::kTimedOut)], a_l.since[static_cast<std::size_t>(End::kReleased)]);
            if (g_unverified) {
                spdlog::info("{}; ranges and aim: not verified on this build ({}).", head, g_unverified);
                return;
            }
            const auto* inv = At<const RE::CombatInventory*>(a_cc, 0x10);
            std::string item = "no ranged item in his combat inventory", ranges = "no combat inventory";
            float       extent = 0.0f;
            if (inv && inv->parentController == a_cc) {
                extent             = inv->actorExtents;
                const float maxR   = At<float>(inv, 0x19C), opt0 = At<float>(inv, 0x1A0), opt1 = At<float>(inv, 0x1A4);
                const auto  buffer = [](std::size_t a_i) { return g_settings[a_i].s ? g_settings[a_i].s->GetFloat() : 0.0f; };
                ranges = fmt::format("inventory +19C={:.0f} +1A0={:.0f} +1A4={:.0f} +1A8 (extent)={:.0f}, content band {:.0f} to {:.0f}", maxR, opt0,
                                     opt1, extent, (std::max)(opt0 - buffer(8), 0.0f), (std::min)(opt1 + buffer(9), maxR));
                for (const auto& list : inv->inventoryItems)
                    for (const auto& p : list) {
                        const auto* it = p.get();
                        if (!it || At<std::uintptr_t>(it, 0x00) != g_itemVt || (weap && it->item != weap)) continue;
                        item = fmt::format("item '{}' min {:.0f} max {:.0f} optimal {:.0f}", it->item && it->item->GetName() ? it->item->GetName() : "?",
                                           At<float>(it, 0x38), At<float>(it, 0x3C), g_optimal(it));
                    }
            }
            const char* why = "";
            std::string aim, path = "not read";
            bool        aimOk = false, yawOk = false, pathOk = false;
            if (const auto* a = AimOf(a_thread, why)) {
                const P3    at{ At<float>(a, 0x5C), At<float>(a, 0x60), At<float>(a, 0x64) }, hit{ At<float>(a, 0x74), At<float>(a, 0x78), At<float>(a, 0x7C) };
                const float miss = Dist(at, hit), tol = extent + At<float>(a, 0x9C);
                aimOk = miss < tol;
                aim = fmt::format("{} (the computed impact is {:.0f} from the point aimed at, allowed {:.0f})", aimOk ? "YES" : "NO", miss, tol);
                const auto  flags = At<std::uint32_t>(a, 0x3C);
                const float since = At<float>(a, 0xB0);
                const auto  p     = PathOf(flags, since);
                const float yaw   = HeadingOff({ At<float>(a, 0x18), At<float>(a, 0x1C), At<float>(a, 0x20) }, at, At<float>(a, 0x58));
                yawOk             = yaw <= kHeadingMax;
                pathOk            = p != Path::kBlocked;
                path = fmt::format("{}; yaw {:.0f} degrees off (allowed {:.0f}); aim flags 0x{:X}",
                                   p == Path::kSkipped ? std::string("not tested by this controller")
                                   : p == Path::kClear ? std::string("clear at its last test, or not tested yet")
                                   : a_f.ok            ? fmt::format("BLOCKED for {:.1f} s at the last ask", a_f.lastAsk - since)
                                                       : std::string("BLOCKED"),
                                   yaw, kHeadingMax, flags);
            } else {
                aim = why;
            }
            const auto* state = At<const void*>(a_cc, 0x08);
            const std::string gate = state ? fmt::format("combat state +07={} (0 = no release) +0A={}", At<std::uint8_t>(state, 0x07), At<std::uint8_t>(state, 0x0A))
                                           : std::string("no combat state");
            const std::string drawn = !a_f.ok                 ? "the leaf's frame not found"
                                     : a_f.drawnAt == kNever ? std::string("the bow never came to full draw")
                                                              : fmt::format("last ask {:.1f} s after the full draw", a_f.lastAsk - a_f.drawnAt);
            const std::string draw = fmt::format("{}, the run lasted {:.1f} s{}{}", drawn, static_cast<float>(a_runMs) / 1000.0f, LongText(a_end, a_runMs),
                                                 OpenText(a_end, a_f.ok && a_f.drawnAt != kNever, state && At<std::uint8_t>(state, 0x07) != 0, aimOk, yawOk, pathOk));
            const auto* style = apmf::combatstyle::EngineStyleOf(a_actor);   // the engine asks it on this thread too
            std::string arrow = "no arrow";
            if (const auto* ammo = a_actor->GetCurrentAmmo(); ammo && ammo->GetFormType() == RE::FormType::Ammo)
                if (const auto* pr = At<const RE::BGSProjectile*>(ammo, 0x110))
                    arrow = fmt::format("arrow '{}' speed {:.0f} gravity {:.3f} range {:.0f}", ammo->GetName() ? ammo->GetName() : "?", pr->data.speed,
                                        pr->data.gravity, pr->data.range);
            std::string set;
            for (const auto& s : g_settings) set += s.s ? fmt::format(" {} {:.2f}", s.text, s.s->GetFloat()) : fmt::format(" {} NOT FOUND", s.text);
            spdlog::info("{}; {}; {}; the style's cap {:.0f} ({}); aim on the foe: {}; path to the foe: {}; {}; {}; {}, weapon speed {:.2f}; attack state {}; settings:{}.", head, item,
                         ranges, g_maxOptimal(a_actor),
                         style ? fmt::format("offensive {:.2f}, defensive {:.2f}", style->generalData.offensiveMult, style->generalData.defensiveMult)
                               : std::string("style not read"),
                         aim, path, gate, draw, arrow, weap ? weap->weaponData.speed : 0.0f, static_cast<std::uint32_t>(a_actor->AsActorState()->GetAttackState()), set);
        }

        const char* Verify() {
            struct Fn { const char* row; std::uint64_t ae, se; std::uintptr_t rva17; };
            static constexpr Fn kFns[] = { { "RangedProbe.MaxOptimalRange", 50704, 49776, 0x8F3680 },
                                           { "RangedProbe.ContentBand", 50705, 49777, 0x8F36D0 },
                                           { "RangedProbe.AimOnTarget", 44385, 43163, 0x80BA70 },
                                           { "RangedProbe.Heading", 47341, 46077, 0x86B950 },
                                           { "RangedProbe.StartGate", 46950, 45653, 0x856750 },
                                           { "RangedProbe.LeafFrame", 33177, 32405, 0x55F460 },
                                           { "RangedProbe.LeafUpdate", 33145, 32394, 0x55E200 },
                                           { "RangedProbe.PathTest", 44386, 43164, 0x80BAD0 },
                                           { "RangedProbe.LeafExit", 33182, 32437, 0x55F590 } };
            const bool     se = REL::Module::IsExactly(SKSE::RUNTIME_SSE_1_5_97);
            std::uintptr_t pathTest = 0;
            for (const auto& f : kFns) {
                const auto at = apmf::allowance::IsRuntime1_7_104() ? REL::Module::get().base() + f.rva17 : REL::ID(se ? f.se : f.ae).address();
                if (!apmf::allowance::SeatVerified(at, f.row)) return f.row;
                if (&f == &kFns[0]) g_maxOptimal = reinterpret_cast<MaxOptimal_t>(at);
                if (std::string_view(f.row) == "RangedProbe.PathTest") pathTest = at;
            }
            REL::Relocation<std::uintptr_t> aim{ RE::VTABLE_CombatProjectileAimController[0] }, item{ RE::VTABLE_CombatInventoryItemRanged[0] };
            if (!apmf::allowance::SeatVerified(aim.address(), "ProjectileAim.CombatProjectileAimController")) return "CombatProjectileAimController";
            if (!apmf::allowance::SeatVerified(item.address(), "CombatInventoryItemRanged")) return "CombatInventoryItemRanged";
            // Slots 0x05 to 0x07: `movss xmm0,[rcx+38h]; ret`, `movss xmm0,[rcx+3Ch]; ret`, and min + percent * (max - min).
            constexpr std::uint8_t kMin[] = { 0xF3, 0x0F, 0x10, 0x41, 0x38, 0xC3 }, kMax[] = { 0xF3, 0x0F, 0x10, 0x41, 0x3C, 0xC3 };
            constexpr std::uint8_t kOpt[] = { 0xF3, 0x0F, 0x10, 0x41, 0x3C, 0xF3, 0x0F, 0x5C, 0x41, 0x38, 0xF3, 0x0F, 0x59, 0x05 };
            const auto text = REL::Module::get().segment(REL::Segment::textx);
            const auto slot = [&](std::size_t a_i, const std::uint8_t* a_b, std::size_t a_n) {
                const auto fn = reinterpret_cast<const std::uintptr_t*>(item.address())[a_i];
                return fn >= text.address() && fn + a_n <= text.address() + text.size() && std::memcmp(reinterpret_cast<const void*>(fn), a_b, a_n) == 0;
            };
            if (!slot(5, kMin, sizeof(kMin)) || !slot(6, kMax, sizeof(kMax)) || !slot(7, kOpt, sizeof(kOpt))) return "the ranged item's slots 0x05 to 0x07";
            // The path test is the aim's slot 0x07 (the class the offsets are of). The leaf's slot 0x03 is ours or another DLL's by now
            // (core/ActionGate.cpp hooks it), so the exit's row is proven by its address alone.
            if (reinterpret_cast<const std::uintptr_t*>(aim.address())[7] != pathTest) return "the aim controller's slot 0x07";
            g_aimVt   = aim.address();
            g_itemVt  = item.address();
            g_optimal = reinterpret_cast<ItemRange_t>(reinterpret_cast<const std::uintptr_t*>(item.address())[7]);
            return nullptr;
        }
    }  // namespace

    bool On() { return g_on.load(std::memory_order_relaxed); }

    void NoteAct(std::uintptr_t a_vt, RE::FormID a_actor, void* a_thread, bool a_denied) {
        const auto it = a_actor != 0 ? g_idx.find(a_vt) : g_idx.end();
        if (it == g_idx.end() || !a_thread) return;
        const bool shot = it->second == g_shotIdx;
        if (!shot && !g_moves[it->second]) return;
        // An enter that fails has already gone back to the node above it: phase 0 (cbt::kThreadPhase).
        const bool       back = At<std::uint32_t>(a_thread, apmf::cbt::kThreadPhase) == 0;
        std::scoped_lock lk(g_mx);
        Rec*             r = RecOf(a_actor, apmf::clock::MonotonicMs(), shot);
        if (!r) return;
        if (shot) {
            r->denied  = a_denied;
            r->started = !a_denied && !back;
            r->shotMs  = r->seenMs;
        } else if (!a_denied) {
            r->lastMove = it->second;
        }
    }

    void NotePop(std::uintptr_t a_vt, RE::FormID a_actor, void* a_thread) {
        const auto it = a_actor != 0 ? g_idx.find(a_vt) : g_idx.end();
        if (it == g_idx.end() || !a_thread) return;
        const auto now = apmf::clock::MonotonicMs();
        if (it->second != g_shotIdx) {
            if (!g_moves[it->second]) return;
            std::scoped_lock lk(g_mx);
            if (Rec* r = RecOf(a_actor, now, false); r && r->lastMove == it->second) r->lastMove = kNone;
            return;
        }
        // Released? Read before the exit clears the bit. Unverified: an attack state past the drawn bow has to do.
        RE::NiPointer<RE::Actor> actor;
        const auto*              cc = apmf::cbt::ResolveController(a_thread, actor);
        if (!cc || !actor) return;
        bool  released = false;
        Frame frame{};
        if (g_unverified) {
            const auto s = static_cast<std::uint32_t>(actor->AsActorState()->GetAttackState());
            released     = s >= 11 && s <= 14;   // BowReleasing .. BowFollowThrough
        } else {
            const char* why = "";
            if (const auto* a = AimOf(a_thread, why)) released = (At<std::uint32_t>(a, 0x3C) & 0x40) != 0;
            frame = FrameOf(a_thread);
        }
        ShotLines     due{};
        End           end   = End::kReleased;
        std::uint64_t runMs = 0;
        {
            std::scoped_lock lk(g_mx);
            Rec* r = RecOf(a_actor, now, false);
            if (!r) return;
            end = EndOf(r->denied, r->started, released, TimedOut(frame));
            ++r->ends[static_cast<std::size_t>(end)];
            if (!r->lines.Feed(end, now)) return;
            due   = r->lines;
            runMs = now - r->shotMs;
            r->lines.Printed();
        }
        NoShotLine(actor.get(), cc, a_thread, end, due, frame, runMs);
    }

    void Sample(RE::FormID a_id, RE::Actor* a_actor, const RE::NiPoint3& a_foe, bool a_sameSpace) {
        if (!On()) return;
        const bool       bow = a_sameSpace && Ranged(WeaponInHand(a_actor));
        const auto       pos = a_actor->GetPosition();
        const auto       now = apmf::clock::MonotonicMs();
        const auto       p3  = [](const RE::NiPoint3& a_p) { return P3{ a_p.x, a_p.y, a_p.z }; };
        std::scoped_lock lk(g_mx);
        Rec*             r = RecOf(a_id, now, bow);
        if (!r) return;
        if (bow && r->hasPos) {
            if (const auto s = SplitOf(p3(r->pos), p3(r->foe), p3(pos), p3(a_foe), now - r->posMs); s.ok) {
                (r->lastMove < kLeafN ? r->byLeaf[r->lastMove] : r->noLeaf).Add(s.self);
                r->byFoe.Add(s.foe);
            }
        }
        r->hasPos = bow;
        r->pos = pos; r->foe = a_foe; r->posMs = now;
    }

    std::string WindowText(RE::FormID a_id) {
        if (!On()) return {};
        std::array<Moved, kLeafN>    byLeaf{};
        Moved                        noLeaf{}, byFoe{};
        std::array<std::uint32_t, kEnds> ends{};
        {
            std::scoped_lock lk(g_mx);
            Rec* r = RecOf(a_id, apmf::clock::MonotonicMs(), false);
            if (!r) return {};
            const bool bow = r->hasPos;
            std::swap(byLeaf, r->byLeaf);
            std::swap(noLeaf, r->noLeaf);
            std::swap(byFoe, r->byFoe);
            std::swap(ends, r->ends);
            if (!bow) return {};
        }
        std::string out = " [ranged-probe] bow in hand; units toward / away from the foe by the movement leaf running:";
        const auto  add = [&](const char* a_n, const Moved& a_m) { if (a_m.Any()) out += fmt::format(" {} +{:.0f} / -{:.0f},", a_n, a_m.toward, a_m.away); };
        add("none", noLeaf);
        for (std::size_t i = 0; i < kLeafN; ++i) add(g_name[i], byLeaf[i]);
        out += fmt::format(" by the foe's own movement +{:.0f} / -{:.0f}; ranged attack leaf: released {}, not started {}, never released {}, out of time {}, refused by a claim {}.",
                           byFoe.toward, byFoe.away, ends[static_cast<std::size_t>(End::kReleased)], ends[static_cast<std::size_t>(End::kNoStart)],
                           ends[static_cast<std::size_t>(End::kNoRelease)], ends[static_cast<std::size_t>(End::kTimedOut)],
                           ends[static_cast<std::size_t>(End::kDenied)]);
        return out;
    }

    void Reset() {
        std::scoped_lock lk(g_mx);
        g_recs.clear();
    }

    void Install() {
        if (GetPrivateProfileIntA("Probe", "bRangedShot", 0, kIni) == 0) {
            spdlog::info("[ranged-probe] shot probe OFF ([Probe] bRangedShot=0).");
            return;
        }
        if (REL::Module::IsVR() || !allowance::RuntimeSupported()) {
            spdlog::error("[ranged-probe] shot probe REFUSED: runtime {} is not exactly 1.6.1170, 1.6.1179, 1.5.97 or 1.7.104.",
                          REL::Module::get().version().string("."));
            return;
        }
        std::uint32_t k = 0;
        const auto add = [&](const char* a_name, const REL::VariantID& a_vt) {
            g_name[k]  = a_name;
            g_moves[k] = (moveprobelogic::LeafKindOf(a_name) & moveprobelogic::kLeafMove) != 0;
            if (std::string_view(a_name) == "CombatBehaviorRangedAttack") g_shotIdx = k;
            g_idx[REL::Relocation<std::uintptr_t>{ a_vt }.address()] = k++;
        };
        for (const auto& l : apmf::cbt::kLeaves) add(l.name, l.vtbl);
        for (const auto& l : apmf::cbt::kSearchLeaves) add(l.name, l.vtbl);
        for (const auto& l : apmf::cbt::kParamLeaves) add(l.name, l.vtbl);
        g_unverified = Verify();
        if (auto* all = RE::GameSettingCollection::GetSingleton())
            for (auto& s : g_settings) s.s = all->GetSetting(s.key);
        g_on.store(true, std::memory_order_release);
        if (g_unverified)
            spdlog::error("[ranged-probe] shot probe ON, but the range and aim reads are NOT verified on this build ({}): its lines say so.", g_unverified);
        else
            spdlog::info("[ranged-probe] shot probe ON ([Probe] bRangedShot=1, passive): one NO SHOT line a second per actor when the RangedAttack leaf ends "
                         "without an arrow, and the bow text on the [hold] window line.");
    }

}  // namespace apmf::rangedprobe
