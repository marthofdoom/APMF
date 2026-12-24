#include "PCH.h"
#include "core/OutfitSeat.h"
#include "core/Allowance.h"    // SeatVerified(), RuntimeSupported(), IsRuntime1_7_104()
#include "core/Clock.h"
#include "core/ControlMap.h"   // LiveCastClaims (one RCU read)
#include "core/EquipGate.h"    // HoldsProduct / ProductGrantOf / HasWeaponProduct: the product hold's own readers
#include "core/EquipSink.h"    // Installed(): the sink records the grants
#include "core/HandBlock.h"    // Enabled(): [HandBlock] bHandClaimBlocksEquip switches the whole product hold
#include "core/Hook.h"         // OnMainThread(): the thread in the HELD line
#include "core/Log.h"
#include "core/OutfitHold.h"
#include "core/Sources.h"      // RegisterCallSeat: the seat census

#include <atomic>
#include <cstring>
#include <iterator>
#include <mutex>

#include <intrin.h>

// See core/OutfitSeat.h for the contract, core/OutfitHold.h for the rules.

namespace apmf::outfitseat {

    namespace {
        using namespace apmf::outfithold;

        constexpr const char* kFnRowAE = "EquipSink.Path.OutfitApply.418622";
        constexpr const char* kFnRowSE = "EquipSink.Path.OutfitApply.24234";
        constexpr std::uint64_t kFnAE = 418622, kFnSE = 24234;

        // The 12 callers, per runtime, read off our own disassembly (rule 11); the same order as kCallers. 1.6.1179 takes
        // the AE ids and offsets. On 1.7.104 none of the 12 ids is in the MIT id table: the site itself is a raw row.
        struct Site {
            std::uint64_t  idAE;
            std::uint32_t  offAE;
            std::uint64_t  idSE;
            std::uint32_t  offSE;
            std::uintptr_t rva17;
        };
        constexpr Site kSites[] = {
            { 24725, 0x156, 24221, 0x151, 0x3C2C36 }, { 37322, 0xDF, 36332, 0xDE, 0x678A2F },
            { 37651, 0x1AC, 36643, 0x1AA, 0x69A3EC }, { 40080, 0x26B, 39013, 0x296, 0x72F17B },
            { 39800, 0x9F, 38775, 0xA0, 0x72038F },   { 39653, 0x893, 38622, 0x7ED, 0x712A63 },
            { 39654, 0x609, 38623, 0x60B, 0x7133E9 }, { 39671, 0x1BF, 38640, 0x1C1, 0x71790F },
            { 40083, 0xFA, 39016, 0xF9, 0x72FB8A },   { 40088, 0x6A0, 39021, 0x62F, 0x731840 },
            { 22405, 0x1E7, 21923, 0x1E7, 0x35EA17 }, { 35498, 0x77, 34576, 0x77, 0x612F97 },
        };
        static_assert(std::size(kSites) == kCallerCount);

        // The second argument is a TESObjectREFR* (InitWornForm passes any reference; the routine tests the form type).
        using Outfit_t = void (*)(RE::TESNPC*, RE::TESObjectREFR*, bool, bool, bool, bool);
        std::atomic<Outfit_t>       g_orig{ nullptr };               // the VERIFIED routine: every patched site called it
        std::atomic<std::uintptr_t> g_ret[kCallerCount]{};           // site + 5 of a patched site, else 0
        std::atomic<std::uint32_t>  g_sites{ 0 };

        std::mutex               g_mx;     // LEAF: no lookup, no engine call, no log under it
        Table                    g_owed;   // g_mx
        std::atomic<std::size_t> g_owedCount{ 0 };   // g_owed.Size(), stored under g_mx; the gate of every reader

        // Since the game started. held = replayed + merged + superseded + dropped + reset + pending.
        std::atomic<std::uint64_t> g_held{ 0 }, g_replayed{ 0 }, g_merged{ 0 }, g_superseded{ 0 }, g_dropped{ 0 }, g_reset{ 0 };
        std::atomic<std::uint64_t> g_passedCaller{ 0 }, g_refusedFull{ 0 }, g_threw{ 0 };

        constexpr std::uint32_t kLinesPerOwed = 20;      // HELD lines of one owed call; the rest is counted on its REPLAYED line
        constexpr std::uint64_t kHeartbeatMs  = 60000;
        std::uint64_t           g_lastBeatMs  = 0;       // main only

        std::size_t CallerOf(std::uintptr_t a_ret) {
            for (std::size_t i = 0; i < kCallerCount; ++i)
                if (g_ret[i].load(std::memory_order_relaxed) == a_ret) return i;
            return kUnknownCaller;
        }
        std::string CallerText(std::size_t a_i) {
            if (a_i >= kCallerCount) return "not one of the 12 sites";
            const auto& s = kSites[a_i];
            if (apmf::allowance::IsRuntime1_7_104()) return fmt::format("{} (0x{:X})", kCallers[a_i].name, s.rva17);
            const bool se = REL::Module::IsExactly(SKSE::RUNTIME_SSE_1_5_97);
            return fmt::format("{} ({}+0x{:X})", kCallers[a_i].name, se ? s.idSE : s.idAE, se ? s.offSE : s.offAE);
        }

        // Both hands: the object and the spell being cast. The caster slots, never GetMagicCaster (it ALLOCATES on a null slot;
        // core/CastSeats.cpp CastingHandWhere, which also asserts the two offsets).
        Hands HandsOf(RE::Actor* a_actor) {
            Hands       h{};
            const auto& mc = a_actor->GetActorRuntimeData().magicCasters;
            for (int i = 0; i < 2; ++i) {
                if (const auto* f = a_actor->GetEquippedObject(/*left*/ i == 0)) h.object[i] = f->GetFormID();
                const auto src = i == 0 ? RE::MagicSystem::CastingSource::kLeftHand : RE::MagicSystem::CastingSource::kRightHand;
                if (const auto* c = mc[static_cast<std::size_t>(src)]; c && c->currentSpell) h.casting[i] = c->currentSpell->GetFormID();
            }
            return h;
        }

        // THE reader of "a conjured weapon is on its way" (the rule: OutfitHold.h OnItsWay): a live DRIVING cast claim whose spell
        // has a bound weapon and is in a hand or being cast. Copy-out first, then the hands and the cache.
        bool ConjureInFlight(RE::Actor* a_actor, apmf::CastSeatClaim* a_out = nullptr) {
            apmf::CastSeatClaim claims[8];
            const std::size_t   n = apmf::ControlMap::Get().LiveCastClaims(a_actor->GetFormID(), claims, std::size(claims));
            if (n == 0) return false;
            const Hands h = HandsOf(a_actor);
            for (std::size_t i = 0; i < n; ++i) {
                const auto& c = claims[i];
                if (!OnItsWay(apmf::equipgate::HasWeaponProduct(c.spell), c.proxy ? c.proxy : c.spell, h)) continue;
                if (a_out) *a_out = c;
                return true;
            }
            return false;
        }

        std::string ProductText(RE::Actor* a_actor, Verdict a_v) {
            const RE::FormID id = a_actor->GetFormID();
            if (a_v == Verdict::kHoldHeld) {
                for (const bool left : { false, true }) {
                    const auto*               f = a_actor->GetEquippedObject(left);
                    apmf::productgrant::Grant g{};
                    if (f && apmf::equipgate::ProductGrantOf(id, f->GetFormID(), g))
                        return fmt::format("product '{}' h={}", f->GetName() ? f->GetName() : "?", g.castHandle);
                }
                return "product (left the hand meanwhile)";
            }
            apmf::CastSeatClaim c{};
            return ConjureInFlight(a_actor, &c) ? fmt::format("being conjured by spell 0x{} h={}", apmf::log::Hex(c.spell), c.handle)
                                           : std::string("being conjured (the claim ended meanwhile)");
        }

        // THE THUNK, at each of the 12 calls. `_ReturnAddress()` first: it names the caller (only the trampoline jumps
        // here, so this is a frame of its own).
        void Thunk(RE::TESNPC* a_npc, RE::TESObjectREFR* a_ref, bool a_3, bool a_4, bool a_5, bool a_6) {
            const auto ret  = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
            const auto orig = g_orig.load(std::memory_order_acquire);
            bool       hold = false;
            // Nothing may unwind into the engine, and a throw never holds (the degrade direction).
            try {
                auto* actor = a_ref && a_npc && !a_ref->IsPlayerRef() ? a_ref->As<RE::Actor>() : nullptr;
                if (actor) {
                    const RE::FormID  id     = actor->GetFormID();
                    const std::size_t caller = CallerOf(ret);
                    Verdict           v      = Verdict::kPass;
                    if (apmf::handblock::Enabled()) {
                        const bool pass = Decide(caller, false, false) == Verdict::kPassCaller;
                        const bool held = !pass && apmf::equipgate::HoldsProduct(actor);
                        v               = Decide(caller, held, !pass && !held && ConjureInFlight(actor));
                        if (pass) g_passedCaller.fetch_add(1, std::memory_order_relaxed);
                    }
                    // A call that runs now also answers for an older one still owed (Table::Enter), so it is asked while any is owed.
                    if (Holds(v) || g_owedCount.load(std::memory_order_acquire) != 0) {
                        Owed  o{}, old{};
                        Entry e = Entry::kRuns;
                        o.actor = id;
                        if (Holds(v)) o.handle = actor->CreateRefHandle().native_handle();
                        o.args[0] = a_3;
                        o.args[1] = a_4;
                        o.args[2] = a_5;
                        o.args[3] = a_6;
                        o.caller  = static_cast<std::uint8_t>(caller);
                        o.sawHeld = v == Verdict::kHoldHeld;
                        o.sinceMs = apmf::clock::MonotonicMs();
                        {
                            std::scoped_lock lk(g_mx);
                            e    = g_owed.Enter(v, o, old);
                            hold = e == Entry::kWaits;
                            g_owedCount.store(g_owed.Size(), std::memory_order_release);
                        }
                        if (hold) {
                            g_held.fetch_add(1, std::memory_order_relaxed);
                            if (o.merged) g_merged.fetch_add(1, std::memory_order_relaxed);
                            if (o.merged < kLinesPerOwed)
                                spdlog::info("[outfit seat] HELD 0x{} caller={} {} args={:d},{:d},{:d},{:d} '{}' thread={}{}. The engine's "
                                             "outfit change waits until the conjured weapon is gone, then runs once.",
                                             apmf::log::Hex(id), CallerText(caller), ProductText(actor, v), a_3, a_4, a_5, a_6,
                                             actor->GetName() ? actor->GetName() : "?", apmf::hook::OnMainThread() ? "main" : "worker",
                                             o.merged ? fmt::format(" (replaces the owed one, {} so far)", o.merged) : std::string());
                        } else if (e == Entry::kRunsNewest) {
                            g_superseded.fetch_add(1, std::memory_order_relaxed);
                            spdlog::info("[outfit seat] SUPERSEDED 0x{}: the outfit change owed for {} ms (caller={}) is not made any more, the "
                                         "engine's newer one (caller={}, args={:d},{:d},{:d},{:d}) runs now and answers for both.",
                                         apmf::log::Hex(id), o.sinceMs - old.sinceMs, CallerText(old.caller), CallerText(caller), a_3, a_4, a_5,
                                         a_6);
                        } else if (e == Entry::kRunsFull && g_refusedFull.fetch_add(1, std::memory_order_relaxed) == 0) {
                            spdlog::error("[outfit seat] the table of owed outfit changes is full ({} actors): this one runs now and may "
                                          "end the conjured weapon of 0x{}. Logged once.",
                                          Table::kMax, apmf::log::Hex(id));
                        }
                    }
                }
            } catch (...) {   // `hold` is what it was: a recorded call stays owed, an unrecorded one runs
            }
            if (!hold) orig(a_npc, a_ref, a_3, a_4, a_5, a_6);
        }

        bool TakeOwed(const Owed& a_seen, Owed& a_out) {
            std::scoped_lock lk(g_mx);
            const bool       took = g_owed.Take(a_seen, a_out);
            g_owedCount.store(g_owed.Size(), std::memory_order_release);
            return took;
        }

        void DropLine(const Owed& a_o, const char* a_why) {
            g_dropped.fetch_add(1, std::memory_order_relaxed);
            spdlog::warn("[outfit seat] DROPPED 0x{} caller={} after {} ms: {}. The outfit change it was owed is not made.",
                         apmf::log::Hex(a_o.actor), CallerText(a_o.caller), apmf::clock::MonotonicMs() - a_o.sinceMs, a_why);
        }

        // One owed call: look, then leave it, drop it or make it. `a_self`: the actor whose own update this is (kOwnUpdate), else null.
        void Serve(const Owed& a_seen, Seat a_seat, const RE::Actor* a_self = nullptr) {
            const auto ptr   = RE::Actor::LookupByHandle(a_seen.handle);
            auto*      actor = ptr.get();
            Look       l{};
            l.resolves = actor && actor->GetFormID() == a_seen.actor && !actor->IsDeleted() && (!a_self || a_self == actor);
            if (l.resolves) l.dead = actor->IsDead();
            if (l.resolves && !l.dead && a_seat != Seat::kPump) {
                l.loaded  = actor->Is3DLoaded() && actor->GetActorRuntimeData().currentProcess != nullptr;
                l.held    = apmf::equipgate::HoldsProduct(actor);   // before g_mx (it takes the grant lock)
                l.casting = !l.held && ConjureInFlight(actor);
            }
            const Fate fate = Due(l, a_seat);
            if (fate == Fate::kWait) {
                if (l.held && !a_seen.sawHeld) {
                    std::scoped_lock lk(g_mx);
                    g_owed.NoteHeld(a_seen.actor);
                }
                return;
            }
            Owed o{};
            if (!TakeOwed(a_seen, o)) return;   // replaced or superseded since the look: the newer call gets its own look
            if (fate == Fate::kDropGone) { DropLine(o, "the actor is gone (deleted or its handle no longer resolves)"); return; }
            if (fate == Fate::kDropDead) { DropLine(o, "the actor is dead"); return; }
            auto* npc = actor->GetActorBase();   // what every caller passes: the base he has NOW
            if (!npc) { DropLine(o, "the actor has no NPC record"); return; }
            g_replayed.fetch_add(1, std::memory_order_relaxed);
            spdlog::info("[outfit seat] REPLAYED 0x{} after {} ms ({}) caller={} args={:d},{:d},{:d},{:d} '{}' at {}{}.",
                         apmf::log::Hex(o.actor), apmf::clock::MonotonicMs() - o.sinceMs,
                         o.sawHeld ? "product left the hand" : "the cast ended without a product", CallerText(o.caller), o.args[0],
                         o.args[1], o.args[2], o.args[3], actor->GetName() ? actor->GetName() : "?",
                         a_seat == Seat::kSave ? "a save" : "his own update",
                         o.merged ? fmt::format(", standing for {} owed calls", o.merged + 1) : std::string());
            // The verified routine itself, not the thunk: Due has just asked the thunk's own question.
            g_orig.load(std::memory_order_acquire)(npc, actor, o.args[0], o.args[1], o.args[2], o.args[3]);
        }

        void Threw(RE::FormID a_actor) noexcept {
            try {
                if (g_threw.fetch_add(1, std::memory_order_relaxed) == 0)
                    spdlog::error("[outfit seat] a look at the owed outfit change of 0x{} THREW. It stays owed unless its REPLAYED line is "
                                  "above. Logged once. Report this log.",
                                  apmf::log::Hex(a_actor));
            } catch (...) {
            }
        }

        // MAIN. Never throws. Returns how many owed calls stay.
        std::size_t ServeAll(Seat a_seat) noexcept {
            if (g_owedCount.load(std::memory_order_acquire) == 0) return 0;
            std::vector<Owed> all;
            try {
                std::scoped_lock lk(g_mx);
                all = g_owed.All();
            } catch (...) {
                Threw(0);
            }
            for (const auto& o : all) {   // one actor's failure costs no other actor his change
                try {
                    Serve(o, a_seat);
                } catch (...) {
                    Threw(o.actor);
                }
            }
            return g_owedCount.load(std::memory_order_acquire);
        }
    }  // namespace

    void OnActorUpdate(RE::Actor* a_actor) noexcept {
        if (g_owedCount.load(std::memory_order_acquire) == 0 || !a_actor) return;
        const RE::FormID id = a_actor->GetFormID();
        try {
            Owed seen{};
            {
                std::scoped_lock lk(g_mx);
                if (!g_owed.Find(id, seen)) return;
            }
            Serve(seen, Seat::kOwnUpdate, a_actor);
        } catch (...) {
            Threw(id);
        }
    }

    void Poll() {
        if (g_sites.load(std::memory_order_relaxed) == 0) return;
        const std::size_t pending = ServeAll(Seat::kPump);
        const auto        now     = apmf::clock::MonotonicMs();
        if (now - g_lastBeatMs < kHeartbeatMs) return;
        g_lastBeatMs = now;
        spdlog::info("[outfit seat] sites {}/{}, held {}, replayed {}, dropped {}, pending {} (merged into a newer one {}, answered by "
                     "a newer one that ran {}, forgotten at a load {}, passed because of the caller {}). Since the game started.",
                     g_sites.load(std::memory_order_relaxed), kCallerCount, g_held.load(std::memory_order_relaxed),
                     g_replayed.load(std::memory_order_relaxed), g_dropped.load(std::memory_order_relaxed), pending,
                     g_merged.load(std::memory_order_relaxed), g_superseded.load(std::memory_order_relaxed), g_reset.load(std::memory_order_relaxed),
                     g_passedCaller.load(std::memory_order_relaxed));
    }

    void BeforeSave() {
        if (const std::size_t left = ServeAll(Seat::kSave); left != 0)
            spdlog::info("[outfit seat] kSaveGame: {} owed outfit change(s) still wait for a conjured weapon (or for their actor to load). "
                         "They are made later in this game and are not part of the save: after a load of it the actor wears what he wears now "
                         "until the engine dresses him again.",
                         left);
    }

    void ResetAll(const char* a_why) {
        std::size_t n = 0;
        {
            std::scoped_lock lk(g_mx);
            n = g_owed.Clear();
            g_owedCount.store(0, std::memory_order_release);
        }
        if (n == 0) return;
        g_reset.fetch_add(n, std::memory_order_relaxed);
        spdlog::info("[outfit seat] {} owed outfit change(s) forgotten ({}): they belong to the world that is replaced.", n, a_why);
    }

    void Install() {
        static std::atomic<bool> s_once{ false };
        if (s_once.exchange(true)) return;
        const char* why = nullptr;
        if (REL::Module::IsVR()) {
            why = "VR runtime";
        } else if (!apmf::allowance::RuntimeSupported()) {
            why = "the runtime is not exactly 1.6.1170, 1.6.1179, 1.5.97 or 1.7.104";
        } else if (!apmf::handblock::Enabled()) {
            why = "[HandBlock] bHandClaimBlocksEquip=0 (the product hold is off)";
        }
        const bool           se   = REL::Module::IsExactly(SKSE::RUNTIME_SSE_1_5_97);
        const bool           r17  = apmf::allowance::IsRuntime1_7_104();
        const std::uintptr_t base = REL::Module::get().base();
        std::uintptr_t       fn   = 0;
        if (!why) {
            fn = REL::ID(se ? kFnSE : kFnAE).address();
            if (!apmf::allowance::SeatVerified(fn, se ? kFnRowSE : kFnRowAE)) why = "the address self-check refused the outfit routine";
        }
        if (why) {
            spdlog::warn("[outfit seat] NOT installed -- {}. An outfit change of the engine runs at once and takes a conjured weapon "
                         "out of the hand, as in the unmodded game.",
                         why);
            return;
        }
        // Our own trampoline (never freed), from SKSE's branch pool when it has room, else a page near the module. One
        // stub serves all 12 sites (write_call reuses the stub of a target).
        static auto* s_tr = new SKSE::Trampoline("APMF.OutfitSeat");
        void*        mem  = nullptr;
        if (const auto* intfc = SKSE::GetTrampolineInterface()) mem = intfc->AllocateFromBranchPool(32);
        if (mem) s_tr->set_trampoline(mem, 32);
        else s_tr->create(32);
        g_orig.store(reinterpret_cast<Outfit_t>(fn), std::memory_order_release);   // before any site is patched
        std::uint32_t n = 0;
        for (std::size_t i = 0; i < kCallerCount; ++i) {
            const auto&          s    = kSites[i];
            const auto           row  = fmt::format("OutfitSeat.Site.{}{}", i + 1, r17 ? ".1_7_104" : "");
            const std::uintptr_t site = r17 ? base + s.rva17 : REL::ID(se ? s.idSE : s.idAE).address() + (se ? s.offSE : s.offAE);
            if (!apmf::allowance::SeatVerified(site, row)) {
                spdlog::error("[outfit seat] site {} REFUSED: {}: the address self-check has no passing row for RVA 0x{:X}. An outfit change "
                              "from this caller is not held back.",
                              i + 1, CallerText(i), site - base);
                continue;
            }
            // The bytes NOW: E8 -> the verified routine. Anything else is another DLL's patch, never written over.
            const auto*  b   = reinterpret_cast<const std::uint8_t*>(site);
            std::int32_t rel = 0;
            std::memcpy(&rel, b + 1, sizeof(rel));
            const std::uintptr_t to = site + 5 + static_cast<std::intptr_t>(rel);
            if (b[0] != 0xE8 || to != fn) {
                spdlog::error("[outfit seat] site {} REFUSED: {}: RVA 0x{:X} holds {:02X} {:02X} {:02X} {:02X} {:02X}, expected E8 to the outfit "
                              "routine (another DLL patched it first). An outfit change from this caller is not held back.",
                              i + 1, CallerText(i), site - base, b[0], b[1], b[2], b[3], b[4]);
                continue;
            }
            g_ret[i].store(site + 5, std::memory_order_release);   // before the patch: the thunk can run at once
            const std::uintptr_t prev = s_tr->write_call<5>(site, &Thunk);
            if (prev != fn)
                spdlog::error("[outfit seat] site {}: its target changed between the check and the patch (0x{:X}, expected 0x{:X}); the "
                              "verified routine is called.",
                              i + 1, prev, fn);
            apmf::sources::RegisterCallSeat(apmf::sources::Facet::kEquipWeapon, row, site, prev);
            ++n;
        }
        g_sites.store(n, std::memory_order_release);
        if (n == 0) {
            spdlog::error("[outfit seat] NOT installed: every site was refused (above). Nothing is held back.");
            return;
        }
        spdlog::info("[outfit seat] installed: sites {}/{} of the engine's outfit routine (RVA 0x{:X}). While a cast claim's conjured weapon is in "
                     "an actor's hand, or is being conjured, the outfit change waits and runs once afterwards; any other actor is untouched.{}",
                     n, kCallerCount, fn - base,
                     apmf::equipsink::Installed() ? "" : " The equip sink is NOT installed, so no conjured weapon is on record: only the cast itself is covered.");
    }

}  // namespace apmf::outfitseat
