#include "PCH.h"
#include "core/Allowance.h"
#include "core/Hook.h"
#include "core/Log.h"
#include "core/Clock.h"
#include "core/MainThread.h"
#include "core/Registry.h"
#include "channels/Stance.h"

#include <array>
#include <atomic>
#include <cstring>
#include <emmintrin.h>   // _mm_pause

// ============================================================================
// Channel 3 -- STANCE / SNEAK. SANCTIONED BOUNDED ONE-SHOT PROMOTE (INVARIANTS
// #0(c), Tier A, CHANNEL-MAP ch.3): drive the crouch via
// NotifyAnimationGraph("SneakStart"/"SneakStop") (IAnimationGraphManagerHolder
// vfunc 01, bound). A stance toggle has no meaningful deny form and no AI decision
// to arbitrate around, so a single deterministic call at Engage/Release is lawful
// under #0(c), not a stand-in awaiting conversion. We record whether SHE was already
// sneaking and only toggle the difference, restoring on release. Note (ch.3
// caveat): the anim-event drive is ADDITIVE over the package's own crouch decision,
// so on a package that actively forces stance this is not a hard block -- for the
// common case it stands as a clean one-shot. No per-tick re-assert. The ONE addition (2026-11-13): after Release the graph variable is
// confirmed and SneakStop re-sent (bounded, logged) until it takes, via mainthread::Post.
//
// THE SOURCE WRITE (2026-12-22, plan Docs/research/2026-12/deny-sneak-bow-plan.md S3), [Stance] bSneakSourceWrite=1, the
// default. The graph event above crouches the BODY only: the engine's sneak bit (actorState1 bit 9), which detection reads,
// is set by the engine's own ActionSneak alone, and Actor::Update holds the engine's reconciler, which runs that action
// itself whenever what it WANTS differs from what is: in combat wanted = combatController->byte[+0x34] != 0, out of combat
// wanted = forceSneak (actorState2 bit 2) or a package / teammate reason. While the claim stands, PreUpdate sets those two
// INPUTS right before the engine's Actor::Update reads them (core/Hook.cpp, the one step in front of the original). The
// engine then sneaks him by its own road, retries by its own rule, and stands him up the same way after the release. No
// engine call, no SneakStart / SneakStop event, no hook of our own. In this mode everything between Engage and Release in
// this file is the slot table below; the graph event and its confirm chain are the fallback (switch off, a refused row, a
// runtime without the seat, a full table): he crouches and is NOT hidden, as before.
// THREADS. Engage / Release / the save are the game thread; PreUpdate / PostUpdate run on whatever thread updates the NPC (a
// job). Each slot has its own short spin flag; every write to an actor's inputs is made under it, by his own update, or by
// the game thread at a save or load boundary or for an actor without 3D (nobody updates him then).
// ============================================================================

extern "C" __declspec(dllimport) unsigned long __stdcall GetPrivateProfileIntA(
    const char* lpAppName, const char* lpKeyName, int nDefault, const char* lpFileName);

namespace {

    // ---- the source write ----
    using apmf::log::Hex;
    constexpr const char*   kIni         = "Data/SKSE/Plugins/APMF.ini";
    constexpr std::uint32_t kForceSneak  = 1u << 2;   // actorState2: the reconciler's `shr ecx, 2; test cl, 1`
    constexpr std::uint32_t kReadBack    = 120;       // updates until "he does not take it" (2 s at 60 fps)
    constexpr std::size_t   kSneakSlots  = 64;

    struct SneakSlot {
        std::atomic<std::uint32_t> fid{ 0 };       // 0 = free. Set by the game thread, cleared under `busy`
        std::atomic_flag           busy;
        // under `busy`:
        bool          want       = false;          // the claim stands (false = released: put the inputs back)
        bool          held       = false;          // forceSneak was looked at and set by us
        bool          forceWas   = false;          // ... and it was set before us: the release leaves it
        bool          raised     = false;          // we raised the controller's byte (it was 0)
        bool          taken      = false;          // the engine's IsSneaking was seen true during this claim
        bool          said       = false;          // the read-back line of this state is out
        bool          last       = false;          // IsSneaking after the last update
        std::uint32_t updates    = 0;              // since Engage, or since Release
        std::uint32_t stoodUp    = 0;              // true -> false during the claim
    };
    std::array<SneakSlot, kSneakSlots> g_slot;
    std::atomic<std::uint32_t>         g_slotsUsed{ 0 };   // the per-NPC early-out
    std::atomic<bool>                  g_saveHold{ false };   // from kSaveGame until the save is written: no input is set
    // Written once by Install (kDataLoaded), before g_source.
    std::atomic<bool> g_source{ false };
    std::size_t       g_offCc = 0, g_offState2 = 0, g_offHide = 0;

    struct SlotLock {
        explicit SlotLock(SneakSlot& a_s) : s(a_s) { while (s.busy.test_and_set(std::memory_order_acquire)) _mm_pause(); }
        ~SlotLock() { s.busy.clear(std::memory_order_release); }
        SlotLock(const SlotLock&)            = delete;
        SlotLock& operator=(const SlotLock&) = delete;
        SneakSlot& s;
    };

    SneakSlot* FindSlot(RE::FormID a_id) {
        for (auto& s : g_slot)
            if (s.fid.load(std::memory_order_acquire) == a_id) return &s;
        return nullptr;
    }
    void FreeSlot(SneakSlot& a_s) {   // under `busy`
        a_s.want = a_s.held = a_s.forceWas = a_s.raised = a_s.taken = a_s.said = a_s.last = false;
        a_s.updates = a_s.stoodUp = 0;
        if (a_s.fid.exchange(0, std::memory_order_release) != 0) g_slotsUsed.fetch_sub(1, std::memory_order_relaxed);
    }

    std::byte* At(RE::Actor* a_a, std::size_t a_off) { return reinterpret_cast<std::byte*>(a_a) + a_off; }
    // Read fresh every time, never kept: the reconciler reads the same pointer in the same update.
    std::uint8_t* HideByte(RE::Actor* a_a) {
        auto* const cc = *reinterpret_cast<std::byte**>(At(a_a, g_offCc));
        return cc ? reinterpret_cast<std::uint8_t*>(cc + g_offHide) : nullptr;
    }
    std::atomic_ref<std::uint32_t> State2(RE::Actor* a_a) {   // a bit field the engine writes too: interlocked
        return std::atomic_ref<std::uint32_t>(*reinterpret_cast<std::uint32_t*>(At(a_a, g_offState2)));
    }

    void SetInputs(SneakSlot& a_s, RE::Actor* a_a) {   // under `busy`
        const bool was = (State2(a_a).fetch_or(kForceSneak) & kForceSneak) != 0;
        if (!a_s.held) {
            a_s.held     = true;
            a_s.forceWas = was;
        }
        if (auto* const b = HideByte(a_a)) {
            if (*b == 0) {   // 1 without us = the engine's own Hide: its byte, its exit
                *b         = 1;
                a_s.raised = true;
            }
        } else {
            a_s.raised = false;   // the controller we raised it on is gone, and its byte with it
        }
    }
    void ClearInputs(SneakSlot& a_s, RE::Actor* a_a) {   // under `busy`
        if (a_s.held && !a_s.forceWas) State2(a_a).fetch_and(~kForceSneak);
        if (a_s.raised)
            if (auto* const b = HideByte(a_a)) *b = 0;
        a_s.held = a_s.forceWas = a_s.raised = false;
    }

    std::string InputText(RE::Actor* a_a) {
        const auto* const b = HideByte(a_a);
        return fmt::format("combat={} byte34={} force={}", b ? 1 : 0, b ? *b : 0, (State2(a_a).load() & kForceSneak) ? 1 : 0);
    }

    // Game thread. False = no slot or no source write here: the caller uses the graph event.
    bool SourceEngage(RE::FormID a_id) {
        if (!g_source.load(std::memory_order_acquire)) return false;
        SneakSlot* s = FindSlot(a_id);
        if (s) {
            SlotLock l(*s);
            if (s->fid.load(std::memory_order_relaxed) == a_id) {   // a re-claim before the last release settled: what
                s->want    = true;                                  // was there before US stays remembered
                s->taken   = s->said = s->last = false;
                s->updates = s->stoodUp = 0;
                return true;
            }
        }
        for (auto& f : g_slot) {
            if (f.fid.load(std::memory_order_acquire) != 0) continue;
            SlotLock l(f);
            f.want = true;
            g_slotsUsed.fetch_add(1, std::memory_order_relaxed);
            f.fid.store(a_id, std::memory_order_release);
            return true;
        }
        spdlog::error("[ch.3] 0x{} sneak: {} source-write slots are in use -- the graph event is sent instead: he crouches and "
                      "the engine does not hide him.", Hex(a_id), kSneakSlots);
        return false;
    }

    // Game thread. True = this actor's sneak was a source write (nothing more to do).
    bool SourceRelease(RE::FormID a_id, RE::Actor* a_actor) {
        SneakSlot* const s = FindSlot(a_id);
        if (!s) return false;
        SlotLock l(*s);
        if (s->fid.load(std::memory_order_relaxed) != a_id) return false;
        spdlog::info("[ch.3] 0x{} sneak released (source write): the engine {} him, stood up {} times during the claim; the engine "
                     "stands him up on his next update.", Hex(a_id), s->taken ? "sneaked" : "NEVER sneaked", s->stoodUp);
        s->want    = false;
        s->said    = false;
        s->updates = 0;
        // Nobody updates him: put the inputs back here. Else his own next update does (PreUpdate), right before the
        // reconciler reads them.
        if (!a_actor || !a_actor->Is3DLoaded()) {
            if (a_actor) ClearInputs(*s, a_actor);
            FreeSlot(*s);
        }
        return true;
    }

    class StanceChannel;
    StanceChannel* g_self = nullptr;   // the one registered instance (set by its constructor); game thread

    class StanceChannel final : public apmf::Channel {
    public:
        StanceChannel() { g_self = this; }

        // The save probe (channels/Stance.h): passive, one line per actor Harbinger made sneak.
        void LogAtSave() const {
            for (const auto& [id, started] : m_startedSneak) {
                if (!started) continue;
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(id);
                if (!actor) continue;
                spdlog::info("[ch.3] save: 0x{} holds a Harbinger-started sneak as this save is written (graph {}={}, engine "
                             "IsSneaking={}). Its claim does not cross a load; see the [ch.3] after-load lines of the load "
                             "of this save.",
                             apmf::log::Hex(id), kSneakVar, GraphSneak(actor), actor->IsSneaking());
            }
        }
        static int  GraphSneakOf(RE::Actor* a_actor) { return GraphSneak(a_actor); }
        static const char* SneakVar() { return kSneakVar; }
        bool Claimed(RE::FormID a_id) const { return m_startedSneak.contains(a_id) || FindSlot(a_id) != nullptr; }

        const char*      Name() const override { return "stance-sneak"; }
        int              ChannelNo() const override { return 3; }
        APMF_API::Intent ServesIntent() const override { return APMF_API::kIntent_Stance; }

        std::span<const apmf::Hotkey> Hotkeys() const override {
            static constexpr apmf::Hotkey keys[] = {
                { 0x49, "Numpad9 : toggle sneak/crouch" },
            };
            return keys;
        }

        void Engage(RE::FormID id, RE::Actor* actor, const APMF_API::APMF_Param& /*param*/) override {
            if (!actor) return;
            m_pendingStop.erase(id);   // a fresh claim cancels any release confirm still running
            if (!actor->IsPlayerRef() && SourceEngage(id)) {   // the player has no NPC update to serve the slot (review F3)
                spdlog::info("[ch.3] 0x{} sneak engaged (source write; engine IsSneaking={}): the engine sneaks him by its own "
                             "action from his next update.", apmf::log::Hex(id), actor->IsSneaking());
                return;
            }
            const bool wasSneaking = actor->IsSneaking();
            m_startedSneak[id] = !wasSneaking;   // did WE start it?
            bool sent = false, ok = false;
            if (!wasSneaking) { sent = true; ok = actor->NotifyAnimationGraph("SneakStart"); }
            spdlog::info("[ch.3] 0x{} sneak engaged (wasSneaking={}). Tier A promote. SneakStart sent={} accepted={} graph {}={} engine IsSneaking={}.",
                         apmf::log::Hex(id), wasSneaking, sent, ok, kSneakVar, GraphSneak(actor), actor->IsSneaking());
        }

        void Release(RE::FormID id, RE::Actor* actor) override {
            if (SourceRelease(id, actor)) return;
            if (auto it = m_startedSneak.find(id); it != m_startedSneak.end()) {
                if (actor && it->second) {   // only undo what we started
                    const bool ok = actor->NotifyAnimationGraph("SneakStop");
                    spdlog::info("[ch.3] 0x{} sneak released. SneakStop accepted={} (graph {}={} is the value before the graph update) engine IsSneaking={}.",
                                 apmf::log::Hex(id), ok, kSneakVar, GraphSneak(actor), actor->IsSneaking());
                    // The bool is only "event queued"; the graph can ignore it (field 2026-11-13: released
                    // mid bow shot, actor stayed crouched while IsSneaking() was false). Confirm, and re-send
                    // until the graph variable drops. This COMPLETES the requested release; it does not mask.
                    // If the engine itself wants the sneak (player sneaks, vanilla mirroring, a package) the
                    // chain would fight it: do not start it.
                    if (actor->IsSneaking()) {
                        spdlog::info("[ch.3] 0x{} engine wants sneak, confirm abandoned.", apmf::log::Hex(id));
                    } else if (GraphSneak(actor) > 0) {
                        m_pendingStop[id] = PendingStop{0, apmf::clock::MonotonicMs()};
                        PostConfirm(id);
                    }
                } else {
                    spdlog::info("[ch.3] 0x{} sneak released.", apmf::log::Hex(id));
                }
                m_startedSneak.erase(it);   // drop per-NPC state keyed by id, even if actor is null
            }
        }

    private:
        static constexpr const char* kSneakVar = "IsSneaking";   // vanilla character 0_master.hkx variable (BSIsActiveModifier "IsSneaking_BSIsActiveModifier")
        static constexpr int         kMaxStopTries = 10;
        static constexpr std::uint64_t kStopGapMs  = 200;

        struct PendingStop { int tries = 0; std::uint64_t lastMs = 0; };

        // 1 = graph says sneaking, 0 = not, -1 = variable unreadable. IsSneaking() is NOT folded in: an
        // engine-wanted sneak must not read as "still crouched" (the confirm chain checks IsSneaking itself).
        static int GraphSneak(RE::Actor* actor) {
            bool v = false;
            if (actor->GetGraphVariableBool(kSneakVar, v)) return v ? 1 : 0;
            return -1;
        }

        // One confirm hop per frame on the game thread (mainthread::Pump), re-Posting until the
        // graph is un-crouched, a new Engage supersedes it, or kMaxStopTries sends were made.
        void PostConfirm(RE::FormID id) {
            apmf::mainthread::Post([this, id]() {
                auto it = m_pendingStop.find(id);
                if (it == m_pendingStop.end()) return;   // superseded by Engage
                auto* actor = RE::TESForm::LookupByID<RE::Actor>(id);
                if (!actor || actor->IsDead()) { m_pendingStop.erase(it); return; }
                if (actor->IsSneaking()) {
                    spdlog::info("[ch.3] 0x{} engine wants sneak, confirm abandoned.", apmf::log::Hex(id));
                    m_pendingStop.erase(it);
                    return;
                }
                const int g = GraphSneak(actor);
                if (g <= 0) {
                    if (g < 0)
                        spdlog::info("[ch.3] 0x{} release confirm ended: graph {} unreadable (not confirmed) after {} retry send(s).",
                                     apmf::log::Hex(id), kSneakVar, it->second.tries);
                    else
                        spdlog::info("[ch.3] 0x{} release CONFIRMED (graph {}=false) after {} retry send(s).",
                                     apmf::log::Hex(id), kSneakVar, it->second.tries);
                    m_pendingStop.erase(it);
                    return;
                }
                const auto now = apmf::clock::MonotonicMs();
                if (now - it->second.lastMs >= kStopGapMs) {
                    if (it->second.tries >= kMaxStopTries) {
                        spdlog::warn("[ch.3] 0x{} release NOT confirmed: graph {} still true after {} SneakStop retries; giving up.",
                                     apmf::log::Hex(id), kSneakVar, it->second.tries);
                        m_pendingStop.erase(it);
                        return;
                    }
                    ++it->second.tries;
                    it->second.lastMs = now;
                    const bool ok = actor->NotifyAnimationGraph("SneakStop");
                    spdlog::warn("[ch.3] 0x{} still crouched after release: SneakStop retry {}/{} accepted={} engine IsSneaking={}.",
                                 apmf::log::Hex(id), it->second.tries, kMaxStopTries, ok, actor->IsSneaking());
                }
                PostConfirm(id);
            });
        }

        std::unordered_map<RE::FormID, bool> m_startedSneak;   // game-thread only
        std::unordered_map<RE::FormID, PendingStop> m_pendingStop;   // game-thread only (Release + Pump)
    };

}

APMF_REGISTER_CHANNEL(StanceChannel);

namespace apmf::stance {

    void Install() {
        if (g_source.load(std::memory_order_relaxed)) return;
        const auto no = [](const char* a_why, bool a_error) {
            spdlog::log(a_error ? spdlog::level::err : spdlog::level::warn,
                        "[ch.3] sneak SOURCE WRITE not installed -- {}. A sneak claim sends the graph event: he crouches, and the "
                        "engine does NOT hide him (its sneak state stays off).", a_why);
        };
        if (GetPrivateProfileIntA("Stance", "bSneakSourceWrite", 1, kIni) == 0)
            return no("[Stance] bSneakSourceWrite=0 in Data/SKSE/Plugins/APMF.ini", false);
        if (REL::Module::IsVR() || !apmf::allowance::RuntimeSupported())
            return no("the runtime is not exactly 1.6.1170, 1.6.1179, 1.5.97 or 1.7.104", false);
        if (const char* const why = apmf::hook::RefusedReason()) return no(why, true);

        // Per runtime: Actor::Update and where its reconciler reads the two inputs. AE 37348 is 1.6.1170 0x667D40 / 1.6.1179
        // 0x669F70, SE 36357 is 0x5D6FB0; 1.7.104 has no id for it: the raw RVAs (their own verified rows).
        // The member offsets are READ FROM those instructions, never from a header.
        const bool se = REL::Module::IsExactly(SKSE::RUNTIME_SSE_1_5_97), v17 = apmf::allowance::IsRuntime1_7_104();
        const auto base = REL::Module::get().base();
        std::uintptr_t cc = 0, fs = 0;
        if (v17) {
            cc = base + 0x67AD3F;
            fs = base + 0x67ACEC;
        } else {
            const std::uintptr_t fn = REL::Relocation<std::uintptr_t>{ RELOCATION_ID(36357, 37348) }.address();
            cc = fn + (se ? 0x579 : 0x54C);
            fs = fn + (se ? 0x528 : 0x4F9);
        }
        bool ok = apmf::allowance::SeatVerified(cc, "Stance.Reconciler.CcHide");
        ok      = apmf::allowance::SeatVerified(fs, "Stance.Reconciler.ForceSneak") && ok;
        if (!ok) return no("the self-check refused a row of the engine's sneak reconciler (listed above)", true);
        // mov rax,[actor+CC]; movzx ebx,bl; cmp byte [rax+34],<0>        mov ecx,[actor+STATE2]; shr ecx,2; test cl,1
        constexpr std::array<std::uint8_t, 14> ccAE{ 0x49, 0x8B, 0x86, 0x60, 0x01, 0, 0, 0x0F, 0xB6, 0xDB, 0x40, 0x38, 0x78, 0x34 };
        constexpr std::array<std::uint8_t, 14> ccSE{ 0x48, 0x8B, 0x87, 0x58, 0x01, 0, 0, 0x0F, 0xB6, 0xDB, 0x44, 0x38, 0x78, 0x34 };
        constexpr std::array<std::uint8_t, 13> fsAE{ 0x41, 0x8B, 0x8E, 0xCC, 0, 0, 0, 0xC1, 0xE9, 0x02, 0xF6, 0xC1, 0x01 };
        constexpr std::array<std::uint8_t, 12> fsSE{ 0x8B, 0x8F, 0xC4, 0, 0, 0, 0xC1, 0xE9, 0x02, 0xF6, 0xC1, 0x01 };
        const auto same = [](std::uintptr_t a_at, const auto& a_b) {
            return std::memcmp(reinterpret_cast<const void*>(a_at), a_b.data(), a_b.size()) == 0;
        };
        if (!(se ? same(cc, ccSE) && same(fs, fsSE) : same(cc, ccAE) && same(fs, fsAE)))
            return no("the engine's sneak reconciler does not hold the instructions that were read (another module patched it?)", true);
        g_offCc     = *reinterpret_cast<const std::uint32_t*>(cc + 3);
        g_offHide   = *reinterpret_cast<const std::uint8_t*>(cc + 13);
        g_offState2 = *reinterpret_cast<const std::uint32_t*>(fs + (se ? 2 : 3));
        g_source.store(true, std::memory_order_release);
        spdlog::info("[ch.3] sneak SOURCE WRITE on: while a sneak claim stands, forceSneak (actor +0x{:X} bit 2) and the combat "
                     "controller's hide byte (actor +0x{:X} -> +0x{:X}) are set right before the engine's own Actor::Update reads "
                     "them (reconciler RVA 0x{:X} / 0x{:X}); the engine does the sneaking.", g_offState2, g_offCc, g_offHide,
                     fs - base, cc - base);
    }

    void PreUpdate(RE::Actor* a_actor) {
        if (g_slotsUsed.load(std::memory_order_relaxed) == 0 || !a_actor) return;
        const RE::FormID id = a_actor->GetFormID();
        SneakSlot* const s  = id ? FindSlot(id) : nullptr;
        if (!s) return;
        SlotLock l(*s);
        if (s->fid.load(std::memory_order_relaxed) != id) return;
        if (g_saveHold.load(std::memory_order_acquire)) return;   // under the lock: the sweep cannot be overtaken
        if (s->want) SetInputs(*s, a_actor);
        else ClearInputs(*s, a_actor);   // idempotent: after the first time nothing is held
    }

    void PostUpdate(RE::Actor* a_actor) {
        if (g_slotsUsed.load(std::memory_order_relaxed) == 0 || !a_actor) return;
        const RE::FormID id = a_actor->GetFormID();
        SneakSlot* const s  = id ? FindSlot(id) : nullptr;
        if (!s) return;
        SlotLock l(*s);
        if (s->fid.load(std::memory_order_relaxed) != id || g_saveHold.load(std::memory_order_acquire)) return;
        // Released between this update's PreUpdate (which SET the inputs) and here: put them back before any FreeSlot below
        // forgets them, or forceSneak stays for good and reaches the save (review F1). Nothing to do when they are clear.
        if (!s->want) ClearInputs(*s, a_actor);
        if (!a_actor->Is3DLoaded() || a_actor->IsDead()) {   // the reconciler does not run for him: nothing to read back
            if (!s->want) FreeSlot(*s);
            return;
        }
        const bool now = a_actor->IsSneaking();
        ++s->updates;
        try {
            if (s->want) {
                if (s->last && !now) ++s->stoodUp;
                if (now && !s->taken) {
                    s->taken = s->said = true;
                    spdlog::info("[ch.3] 0x{} sneaking by the engine after {} updates ({}).", Hex(id), s->updates, InputText(a_actor));
                } else if (!s->taken && !s->said && s->updates >= kReadBack) {
                    s->said = true;
                    const auto* st = a_actor->AsActorState();
                    spdlog::warn("[ch.3] 0x{} NOT sneaking after {} updates: the engine refuses ActionSneak (mounted={} atkState={} {}).",
                                 Hex(id), s->updates, a_actor->IsOnMount() ? 1 : 0,
                                 st ? static_cast<std::uint32_t>(st->GetAttackState()) : 0u, InputText(a_actor));
                }
            } else if (!now) {
                spdlog::info("[ch.3] 0x{} stood up by the engine after the release ({} updates).", Hex(id), s->updates);
                FreeSlot(*s);
                return;
            } else if (s->updates >= kReadBack) {
                spdlog::info("[ch.3] 0x{} still sneaking {} updates after the release: the engine wants it (his package, the "
                             "player sneaking, his own hide) or refuses to stand him up ({}).", Hex(id), s->updates, InputText(a_actor));
                FreeSlot(*s);
                return;
            }
        } catch (...) {   // a log line only; the state above is already right
        }
        s->last = now;
    }

    // Game thread, no NPC update in flight (kSaveGame, kPreLoadGame). Every input we set goes back; a claim that stands sets
    // them again on its actor's next update once the hold is lifted.
    namespace {
        std::uint32_t Sweep(bool a_drop) {
            std::uint32_t cleared = 0;
            for (auto& s : g_slot) {
                SlotLock l(s);
                const RE::FormID id = s.fid.load(std::memory_order_relaxed);
                if (id == 0) continue;
                auto* const a = RE::TESForm::LookupByID<RE::Actor>(id);
                if (a && (s.held || s.raised)) {
                    ClearInputs(s, a);
                    ++cleared;
                }
                if (a_drop || !a || !s.want) FreeSlot(s);   // released and never updated again: do not keep the slot (review F4)
            }
            return cleared;
        }
    }

    void SweepForSave() {
        if (!g_source.load(std::memory_order_acquire)) return;
        g_saveHold.store(true, std::memory_order_release);
        const auto n = Sweep(false);
        if (n != 0)
            spdlog::info("[ch.3] save: both sneak inputs cleared for {} claimed actor(s) before the engine writes; set again after it.", n);
    }

    void ResumeAfterSave(const char* a_when) {
        if (g_saveHold.exchange(false, std::memory_order_acq_rel) && g_slotsUsed.load(std::memory_order_relaxed) != 0)
            spdlog::info("[ch.3] save: the sneak inputs are set again from the next update ({}).", a_when);
    }

    void ResetAll(const char* a_why, bool a_restore) {
        std::uint32_t n = 0;
        if (a_restore) n = Sweep(true);
        else
            for (auto& s : g_slot) {
                SlotLock l(s);
                FreeSlot(s);
            }
        g_saveHold.store(false, std::memory_order_release);
        if (n != 0) spdlog::info("[ch.3] {}: sneak inputs of {} actor(s) put back, nothing is remembered.", a_why, n);
    }

    void LogAtSave() {
        if (g_self) g_self->LogAtSave();
    }

    namespace {
        void Sample(const char* a_when) {
            std::uint32_t seen = 0, checked = 0;
            if (auto* pl = RE::ProcessLists::GetSingleton()) {
                pl->ForEachHighActor([&](RE::Actor* a) {
                    if (!a || a->IsPlayerRef() || a->IsDead() || !a->Is3DLoaded()) return RE::BSContainer::ForEachResult::kContinue;
                    ++checked;
                    if (StanceChannel::GraphSneakOf(a) != 1 || a->IsSneaking()) return RE::BSContainer::ForEachResult::kContinue;
                    if (++seen <= 16)
                        spdlog::info("[ch.3] after load ({}): 0x{} graph {}=true while the engine's IsSneaking=false; stance "
                                     "claim now: {}. A crouch the engine does not own (PASSIVE: nothing sent).",
                                     a_when, apmf::log::Hex(a->GetFormID()), StanceChannel::SneakVar(),
                                     g_self && g_self->Claimed(a->GetFormID()) ? "yes" : "none");
                    return RE::BSContainer::ForEachResult::kContinue;
                });
            }
            spdlog::info("[ch.3] after load ({}): {} loaded NPC(s) checked, {} crouched on the graph without the engine's "
                         "sneak state.", a_when, checked, seen);
        }

        void Later(std::uint64_t a_at) {
            if (apmf::clock::MonotonicMs() < a_at) {
                apmf::mainthread::Post([a_at] { Later(a_at); });   // dropped by Discard() at the next load
                return;
            }
            Sample("5 s after the load");
        }
    }

    void LogAfterLoad(const char* a_when) {
        Sample(a_when);
        const auto at = apmf::clock::MonotonicMs() + 5000;
        apmf::mainthread::Post([at] { Later(at); });
    }

}
