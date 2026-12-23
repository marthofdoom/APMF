#include "PCH.h"
#include "core/Log.h"
#include "core/MoveOrder.h"
#include "core/MoveProbeEvents.h"
#include "core/MoveProbeLogic.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// ============================================================================
// See core/MoveProbeEvents.h. RECORDS: one per actor with a strict order, created and dropped on the GAME thread;
// a combat thread fills only its own actor's travel part. g_mx is a LEAF: no engine call and no log under it.
//
// P5's READS, each from the disassembly (rva 1.6.1170 / 1.5.97 / 1.7.104; the bodies on 1.6.1179 are those of 1.6.1170
// with displacements masked). These are the questions CombatPath::Update (0x8C37A0 / 0x82C540 / 0x8D8DA0) itself asks
// on this thread one call later, through the same const getters. ONE DIFFERENCE: the engine first unwraps a request that
// is a CombatPathingRequestAdapter to [+0x118] (AE 0x8D8390, 1.7.104 0x8EDE90, called at 0x8C37FC / 0x8D8DFC), the probe asks
// with the path's request as it is. That is the same request HERE: the Return To Combat Area leaf's path is a
// CombatPathT of a CombatPathRequestGeneric (RTTI, all three), never an adapter. On a leaf whose request is one, every
// answer would read "it holds ANOTHER request".
//   Actor +0x150 / +0x148 / +0x150 movementController; its vfunc 0x03 = the interface of a name (0x11F6C00 / 0x10FEFF0 /
//       0x1213580; takes the controller's own read lock, compares interned strings). Its +0x1C5 = what vfunc 0x0F returns
//       (0x783C10 / 0x6EE500 / 0x796AC0, `movzx eax,[rcx+1C5h]`), written by vfuncs 0x0C / 0x0D, WHICH ALSO CLEAR THE
//       PATH GOAL; +0x1C0 = its mode (dword, written beside it).
//   "IMovementQueryPathingState" = MovementPathManagerArbiter +0x20: vfunc 0x07 = [+0x28] the path state; 0x08 = the same
//       when [+0x30] is the asked request, else -1 (0x11B78A0, B0 / 0x10C18A0, B0 / 0x11D4290, A0). No lock, no write.
//   "IMovementQueryPathFollowing" = MovementAgentPathFollowerStandard +0x28: vfunc 0x06 = the length still to walk, false
//       when it follows nothing (0x11B2550 / 0x10BC910 / 0x11CEE90; under its own read lock at +0xE8). Under that same
//       lock its fields: +0xD8 how far along the nodes (float), +0x100 the solution: nodes +0x90 (0x48 bytes each,
//       position first), their count +0xA0. Another follower class (the flight one) is not read.
// Every object's class is checked by its RTTI (complete object locator: name and sub-object offset) before a read.
// ============================================================================

namespace apmf::moveprobe::events {

    namespace {

        using namespace apmf::moveprobelogic;
        using apmf::log::Hex;

        V3 ToV(const RE::NiPoint3& a_p) { return { a_p.x, a_p.y, a_p.z }; }

        template <class T>
        T At(const void* a_p, std::size_t a_off) {
            T v;
            std::memcpy(&v, static_cast<const std::byte*>(a_p) + a_off, sizeof(T));
            return v;
        }

        constexpr const char* PhaseText(std::uint32_t a_p) {
            constexpr const char* n[] = { "none", "PENDING", "TRAVELLING", "STANDING", "RETURNING", "BLOCKED", "YIELDED",
                                          "NOT CARRIED", "UNREACHABLE" };
            return a_p < std::size(n) ? n[a_p] : "?";
        }
        constexpr const char* ModeText(std::uint32_t a_m) {
            constexpr const char* n[] = { "Free", "Stand", "GoTo", "Kite", "Disengage", "Path" };
            return a_m < std::size(n) ? n[a_m] : "?";
        }
        constexpr std::uint32_t kPhases = 9;

        // What the follower said about the path being walked.
        struct Path {
            bool         read = false;
            float        length = 0.0f;       // still to walk, his feet to the goal
            std::int32_t nodes = -1, next = -1;   // -1 = the solution was not readable
            V3           nextAt{}, end{};
            V3           at{};                    // where he was at the read
        };

        enum Unread : std::uint32_t { kNoController = 1, kNoPathing = 2, kNoFollowing = 4, kNoRequest = 8 };

        struct Travel {   // one act of the return leaf
            bool          open = false, following = false, lineDone = false;
            std::uint64_t t0 = 0, followMs = 0, readMs = 0;   // readMs: the last ReadPath
            std::uint32_t updates = 0;
            AnswerCounts  by;                // updates by the answer before them
            std::uint32_t atk0 = 0, phase0 = 0;
            std::int32_t  status = -1;       // the path status its last update left
            float         straight = -1.0f;
            V3            goal{};
            Path          path;              // as following began
            Path          newest;            // read again about once a second; its line comes when the claim ends
            float         newestStraight = -1.0f;
            V3            newestGoal{};
            std::uint64_t newestMs = 0;
        };

        struct Rec {
            APMF_API::Handle claim = 0;
            bool             unclaimed = false;   // the newest order came from a filing: the next sweep names its claim
            std::uint64_t    t0 = 0, last = 0;
            bool             havePoint = false, havePos = false;   // havePoint: some point is known (the last order's until the sweep)
            bool             orderPoint = false;                    // ...and it is the current order's
            V3               point{}, pos{};
            std::uint32_t    atk = 0;
            // P4
            struct {
                bool          open = false, broken = false;
                std::uint32_t state0 = 0, phase0 = 0, inRow = 0;
                std::uint64_t t0 = 0;
                V3            from{};
                float         foe = -1.0f, far = 0.0f;
            } hit;
            Budget        hitLines;
            std::uint32_t hits = 0, hitsFar = 0;
            struct { std::uint32_t n = 0; float total = 0.0f, toward = 0.0f, away = 0.0f; } hitBy[kPhases];
            float         hitMax = 0.0f;
            // P6
            FirstStep     step;
            std::uint32_t gen = 0, mode = 0, stepAtk = 0;
            std::uint64_t acceptedMs = 0, liveMs = 0, askedMs = 0, followedMs = 0, inAttackMs = 0, inHitMs = 0;
            std::uint32_t blocks0 = 0;
            bool          late = false, earlySeen = false;
            std::uint32_t unanswered = 0;        // orders in a row replaced before a step
            std::uint64_t unansweredMs = 0;      // when the first of them was accepted
            Budget        stepLines;
            Times         stepped;
            std::uint32_t orders = 0, replaced = 0, stood = 0, noStep = 0;
            std::uint32_t early = 0;             // orders with a closing step before the engine was sent
            // P5
            Travel        tr;
            Budget        trLines;
            std::uint32_t travels = 0, followed = 0, undecided = 0, unread = 0;
            std::uint32_t refused = 0, lostN = 0, shortN = 0;
            std::uint32_t failNoReq = 0, failOther = 0, failSearch = 0, failWhile = 0, failUnread = 0;   // by the last answer
            std::uint32_t failAtk = 0;           // ...of them with an attack state
            Times         toFollow;
            float         ratioSum = 0.0f, ratioMax = 0.0f;
            std::uint32_t ratioN = 0;
            std::uint32_t blocks = 0;            // counted + excused, last seen
        };

        std::mutex                                            g_mx;
        std::unordered_map<RE::FormID, std::unique_ptr<Rec>> g_recs;
        std::atomic<std::uint32_t>                            g_n{ 0 };
        std::atomic<std::uint64_t>                            g_now{ 0 };
        std::optional<RE::BSFixedString>                      g_pathingName, g_followingName;   // written once, Install
        std::atomic<std::uint32_t>                            g_unreadSaid{ 0 };

        std::uint64_t Since(std::uint64_t a_now, std::uint64_t a_then) { return a_now > a_then ? a_now - a_then : 0; }

        // ---- engine reads (no lock held) ----

        // The object's vtable is a game vtable of class `a_name` for the sub-object at `a_off`.
        bool IsClass(const void* a_obj, std::string_view a_name, std::uint32_t a_off) {
            if (!a_obj) return false;
            const auto vt = At<std::uintptr_t>(a_obj, 0);
            const auto rd = REL::Module::get().segment(REL::Segment::rdata);
            if (vt < rd.address() + sizeof(void*) || vt >= rd.address() + rd.size()) return false;
            const auto* col = *reinterpret_cast<RE::RTTI::CompleteObjectLocator* const*>(vt - sizeof(void*));
            const auto  c   = reinterpret_cast<std::uintptr_t>(col);
            if (c < rd.address() || c >= rd.address() + rd.size() || col->offset != a_off) return false;
            const auto* td = col->typeDescriptor.get();
            return td && a_name == td->mangled_name();
        }

        template <class F>
        F Vfunc(const void* a_obj, std::size_t a_slot) {
            return reinterpret_cast<F>(At<const std::uintptr_t*>(a_obj, 0)[a_slot]);
        }
        const void* QueryInterface(const void* a_ctl, const RE::BSFixedString& a_name) {
            return Vfunc<const void* (*)(const void*, const RE::BSFixedString&)>(a_ctl, 3)(a_ctl, a_name);
        }

        const void* ControllerOf(RE::Actor* a_actor) {
            const void* ctl = a_actor->GetActorRuntimeData().movementController.get();
            return IsClass(ctl, ".?AVMovementControllerNPC@@", 0) ? ctl : nullptr;
        }

        // The path's request, or null. The getter's bytes are compared, never called (as P2).
        const void* RequestOf(const void* a_path) {
            constexpr std::uint8_t kGetter[] = { 0x48, 0x8B, 0x41, 0x38, 0xC3 };
            const auto* getter = Vfunc<const void*>(a_path, 5);
            return getter && std::memcmp(getter, kGetter, sizeof(kGetter)) == 0 ? At<const void*>(a_path, 0x38) : nullptr;
        }

        Answer Ask(RE::Actor* a_actor, const void* a_request, std::uint32_t& a_unread) {
            Answer      out;
            const auto* ctl = ControllerOf(a_actor);
            if (!ctl) { a_unread |= kNoController; return out; }
            out.mode    = At<std::int32_t>(ctl, 0x1C0);
            out.planned = At<std::uint8_t>(ctl, 0x1C5);
            const auto* q = QueryInterface(ctl, *g_pathingName);
            if (!IsClass(q, ".?AVMovementPathManagerArbiter@@", 0x20)) { a_unread |= kNoPathing; return out; }
            out.raw  = Vfunc<std::int32_t (*)(const void*)>(q, 7)(q);
            out.held = At<const void*>(q, 0x30) != nullptr;
            if (!a_request) { a_unread |= kNoRequest; return out; }
            out.state = Vfunc<std::int32_t (*)(const void*, const void* const&)>(q, 8)(q, a_request);
            return out;
        }

        Path ReadPath(RE::Actor* a_actor, std::uint32_t& a_unread) {
            Path        out;
            out.at = ToV(a_actor->GetPosition());
            const auto* ctl = ControllerOf(a_actor);
            if (!ctl) { a_unread |= kNoController; return out; }
            const auto* q = QueryInterface(ctl, *g_followingName);
            if (!IsClass(q, ".?AVMovementAgentPathFollowerStandard@@", 0x28)) { a_unread |= kNoFollowing; return out; }
            float length = 0.0f;
            if (!Vfunc<bool (*)(const void*, float*)>(q, 6)(q, &length) || !std::isfinite(length)) return out;   // not followed yet
            out.read   = true;
            out.length = length;
            // The engine's own reader lock over the four reads its getters make under it: memory only, nothing is called.
            auto* lock = reinterpret_cast<RE::BSReadWriteLock*>(const_cast<std::byte*>(static_cast<const std::byte*>(q)) + 0xE8);
            lock->LockForRead();
            if (const auto* sol = At<const void*>(q, 0x100)) {
                const auto* nodes = At<const std::byte*>(sol, 0x90);
                const auto  n     = At<std::uint32_t>(sol, 0xA0);
                const float t     = At<float>(q, 0xD8);
                if (nodes && n != 0 && n < 100000 && std::isfinite(t)) {
                    const auto next = NextNode(t, n);
                    out.nodes  = static_cast<std::int32_t>(n);
                    out.next   = static_cast<std::int32_t>(next);
                    out.nextAt = At<V3>(nodes + 0x48ull * next, 0);
                    out.end    = At<V3>(nodes + 0x48ull * (n - 1), 0);
                }
            }
            lock->UnlockForRead();
            return out;
        }

        void SayUnread(std::uint32_t a_bits, RE::FormID a_fid) {   // each reason once a session
            const auto fresh = a_bits & ~g_unreadSaid.fetch_or(a_bits, std::memory_order_relaxed);
            if (fresh == 0) return;
            spdlog::warn("[moveprobe P5] 0x{} a part of the path reads is OFF for this actor (first of the session):{}{}{}{}.", Hex(a_fid),
                         fresh & kNoController ? " his movement controller is not a MovementControllerNPC;" : "",
                         fresh & kNoPathing ? " the pathing-state interface is not the MovementPathManagerArbiter's;" : "",
                         fresh & kNoFollowing ? " the path follower is not the MovementAgentPathFollowerStandard (length, next waypoint);" : "",
                         fresh & kNoRequest ? " the combat path holds no request;" : "");
        }

        std::string AnswerLine(const Answer& a) {
            return fmt::format("{} (answer {}, its path state {}, controller mode {}, +1C5={})", AnswerText(a.state, a.held), a.state, a.raw,
                               a.mode, a.planned);
        }

        std::string PathLine(const Path& a_p, float a_straight, const V3& a_goal, const V3& a_pos) {
            if (!a_p.read) return "path length NOT READ";
            std::string s = fmt::format("path length {:.0f} against {:.0f} straight (x{:.2f})", a_p.length, a_straight,
                                        a_straight >= 1.0f ? a_p.length / a_straight : 0.0f);
            if (a_p.nodes < 0) return s + ", nodes not readable";
            return s + fmt::format(", next waypoint {} of {} at {:.0f},{:.0f},{:.0f} ({:.0f} away), the last one {:.0f} from the goal", a_p.next + 1,
                                   a_p.nodes, a_p.nextAt.x, a_p.nextAt.y, a_p.nextAt.z, Dist(a_p.nextAt, a_pos), Dist(a_p.end, a_goal));
        }

        APMF_API::APMF_MoveOrderInfo InfoOf(RE::FormID a_fid) {
            APMF_API::APMF_MoveOrderInfo i{};
            i.size = sizeof(i);
            apmf::moveorder::GetState(a_fid, &i);
            return i;
        }

        std::uint32_t AttackOf(RE::Actor* a_actor) { return static_cast<std::uint32_t>(a_actor->AsActorState()->GetAttackState()); }

        // ---- lines (built from the record under the lock, logged after it) ----

        const char* NameOf(RE::Actor* a_actor) { return a_actor && a_actor->GetName() ? a_actor->GetName() : "?"; }

        // The order's story so far. `a_what` = the outcome.
        std::string StepLine(RE::FormID a_fid, const Rec& r, const char* a_what, std::uint64_t a_now) {
            const auto wait  = Since(r.step.t0, r.acceptedMs);
            const bool free  = r.mode == APMF_API::kMove_Free;
            const bool count = free || r.step.sent;
            const auto early = r.step.Early(free);
            const auto after = [&](std::uint64_t t) { return t != 0 ? fmt::format("{} ms", Since(t, r.acceptedMs)) : std::string{ "never" }; };
            const auto moved = [&](std::uint64_t t) { return t != 0 ? fmt::format("{} ms", wait + t - 1) : std::string{ "never" }; };
            return fmt::format("[moveprobe P6] 0x{} {}: order gen {} ({}) h={}; ms after its acceptance: live {}, engine sent on the way {}, "
                               "path followed {}; then moved {:.0f} units {}, {:.0f} units CLOSER {}{} (now {} ms); {:.0f} from the point at the start, "
                               "carried {:.0f} farther first; {} ms of it in an attack, {} ms in a hit reaction, attack state {} at acceptance; "
                               "{} block(s) meanwhile; {} order(s) before it in a row had no step{}.",
                               Hex(a_fid), a_what, r.gen, ModeText(r.mode), r.claim, after(r.liveMs), after(r.askedMs), after(r.followedMs),
                               ProbeTuning::kRealStep, moved(count ? r.step.anyMs : 0), ProbeTuning::kRealStep, moved(count ? r.step.closeMs : 0),
                               early != 0 ? fmt::format(" (CLOSER already at {} ms, BEFORE he was sent: not counted)", wait + early - 1) : std::string{},
                               Since(a_now, r.acceptedMs), r.step.d0, (std::max)(0.0f, r.step.far - r.step.d0), r.inAttackMs, r.inHitMs,
                               r.stepAtk, r.blocks - (std::min)(r.blocks, r.blocks0), r.unanswered,
                               r.unanswered != 0 ? fmt::format(" (the first {} ms ago)", Since(a_now, r.unansweredMs)) : std::string{});
        }

        // The open attack ends here. Empty = no line. Under g_mx.
        std::string EndAttack(RE::FormID a_fid, Rec& r, std::uint64_t a_now, std::uint32_t a_phase) {
            auto& h = r.hit;
            if (!h.open) return {};
            h.open = false;
            if (h.broken || !r.havePoint) return {};
            const Move m = MoveOf(h.from, r.pos, r.point);
            ++r.hits;
            auto& by = r.hitBy[(std::min)(h.phase0, kPhases - 1)];
            ++by.n;
            by.total += m.total;
            (m.toward >= 0.0f ? by.toward : by.away) += std::fabs(m.toward);
            r.hitMax = (std::max)(r.hitMax, m.total);
            const bool far = m.total >= ProbeTuning::kFarMove;
            if (far) ++r.hitsFar;
            if (!r.hitLines.Take(ProbeTuning::kAttackLines, ProbeTuning::kFarLines, far)) return {};
            return fmt::format("[moveprobe P4] 0x{} ATTACK {} in a row, {} ms from attack state {}: started {} at {:.0f} from the point, foe {:.0f} "
                               "away; moved him {:.0f} (at most {:.0f}), {:.0f} {} the point, {} deg off the way to it; ended {} at {:.0f}.",
                               Hex(a_fid), h.inRow, Since(a_now, h.t0), h.state0, PhaseText(h.phase0), Dist(h.from, r.point), h.foe, m.total,
                               h.far, std::fabs(m.toward), m.toward >= 0.0f ? "toward" : "AWAY from", static_cast<int>(m.angle),
                               PhaseText(a_phase), Dist(r.pos, r.point));
        }

        // The open order gets no more time. Under g_mx.
        std::string CloseStep(RE::FormID a_fid, Rec& r, const char* a_what, std::uint64_t a_now) {
            if (!r.step.open) return {};
            std::string line;
            const bool slow = r.late || (r.step.Counted(false) != 0 && Since(a_now, r.acceptedMs) >= ProbeTuning::kSlowStepMs);
            if (r.stepLines.Take(ProbeTuning::kStepLines, ProbeTuning::kSlowLines, slow)) line = StepLine(a_fid, r, a_what, a_now);
            r.step.open = false;
            return line;
        }

        std::string Summary(RE::FormID a_fid, const Rec& r, const char* a_why) {
            const auto rest = r.travels - (std::min)(r.travels, r.followed + r.refused + r.undecided);
            std::string s = fmt::format(
                "[moveprobe P4-P6] 0x{} claim h={} SUMMARY ({}), {:.1f} s. [P5] travels {}: path followed {} (after {} ms on average, {} at most), "
                "REFUSED {}, left before an answer {}, open {}; lost after following {}; path length / straight x{:.2f} on average, x{:.2f} at "
                "most ({} read); status 5 by the controller's last answer: no request held {}, another request held {}, path search failed {}, "
                "said it was searching or following {}, not read {}; {} of them in an attack; short path blocks {}. ",
                Hex(a_fid), r.claim, a_why, Since(r.last, r.t0) / 1000.0f, r.travels, r.followed, r.toFollow.Mean(), r.toFollow.max, r.refused,
                r.undecided, rest, r.lostN, r.ratioN != 0 ? r.ratioSum / static_cast<float>(r.ratioN) : 0.0f, r.ratioMax, r.ratioN, r.failNoReq,
                r.failOther, r.failSearch, r.failWhile, r.failUnread, r.failAtk, r.shortN);
            s += fmt::format("[P6] orders {}: first step after he was sent {} (after {} ms on average, {} at most), a step before he was "
                             "sent {} (counted apart), stood with no step needed {}, replaced before a step {}, no step in {} s {}. [P4] attacks {}, {} of them moved him {:.0f} or more, {:.0f} at most; by the phase each started in "
                             "(moved in all, toward / away from the point):",
                             r.orders, r.stepped.n, r.stepped.Mean(), r.stepped.max, r.early, r.stood, r.replaced, ProbeTuning::kStepTimeoutMs / 1000,
                             r.noStep, r.hits, r.hitsFar, ProbeTuning::kFarMove, r.hitMax);
            for (std::uint32_t p = 0; p < kPhases; ++p)
                if (const auto& b = r.hitBy[p]; b.n != 0) s += fmt::format(" {} {}x {:.0f}, +{:.0f} / -{:.0f};", PhaseText(p), b.n, b.total, b.toward, b.away);
            s += fmt::format(" lines not written past the caps: P4 {}, P5 {}, P6 {}.", r.hitLines.dropped, r.trLines.dropped, r.stepLines.dropped);
            return s;
        }

        void Say(const std::string& a_line) {
            if (!a_line.empty()) spdlog::info("{}", a_line);
        }

        // A travel still OPEN when its claim ends. Under g_mx. Its counts stay "open" in the SUMMARY.
        std::string OpenTravelLine(RE::FormID a_fid, Rec& r) {
            const Travel& t = r.tr;
            if (!t.open || !r.trLines.Take(ProbeTuning::kTravelLines, ProbeTuning::kFailLines, true)) return {};
            std::string s = fmt::format(
                "[moveprobe P5] 0x{} TRAVEL STILL OPEN (h={}) at the end: {} ms after the leaf's act, {} update(s) by the controller's answer before "
                "each: {} following, {} searching, {} with our request gone, {} with no path, {} other or not read; last path status {}; started {} "
                "in attack state {}; ",
                Hex(a_fid), r.claim, Since(r.last, t.t0), t.updates, t.by.following, t.by.searching, t.by.gone, t.by.noPath, t.by.other, t.status,
                PhaseText(t.phase0), t.atk0);
            if (!t.following) s += fmt::format("NEVER FOLLOWED, {:.0f} straight to the goal at its start", t.straight);
            else {
                s += fmt::format("followed for {} ms", Since(r.last, t.followMs));
                if (t.lineDone) s += fmt::format(", at its start {}", PathLine(t.path, t.straight, t.goal, t.path.at));
                if (t.newest.read)
                    s += fmt::format("; newest read, {} ms before the end: {}", Since(r.last, t.newestMs),
                                     PathLine(t.newest, t.newestStraight, t.newestGoal, t.newest.at));
                else s += "; not read again";
            }
            return s + (r.havePoint && r.havePos ? fmt::format("; now {:.0f} from the ordered point.", Dist(r.pos, r.point)) : std::string{ "." });
        }

        // The record is over: its open events and the SUMMARY, from its own memory only. Under g_mx.
        void Close(RE::FormID a_fid, Rec& r, const char* a_why, std::vector<std::string>& a_out) {
            a_out.push_back(EndAttack(a_fid, r, r.last, APMF_API::kMovePhase_None));
            if (r.step.open && !r.late && r.liveMs != 0) a_out.push_back(CloseStep(a_fid, r, "ENDED before a step", r.last));
            a_out.push_back(OpenTravelLine(a_fid, r));
            a_out.push_back(Summary(a_fid, r, a_why));
        }

        void Say(const std::vector<std::string>& a_lines) {
            for (const auto& l : a_lines) Say(l);
        }

        // An owner change without a Release: the old claim's record is closed and `a_slot` holds a new one, or nothing when
        // the new claim filed no strict order. An order filed since the last sweep is the new claim's and moves over, not
        // yet live (the sweep that names the claim is the one that publishes it). Under g_mx.
        void TakeOver(RE::FormID a_fid, std::unique_ptr<Rec>& a_slot, bool a_withOrder, std::vector<std::string>& a_out) {
            Rec&                 old = *a_slot;
            std::unique_ptr<Rec> next;
            if (a_withOrder) {
                next = std::make_unique<Rec>();
                next->t0 = old.acceptedMs; next->last = old.last;
            }
            if (next && old.step.open) {
                Rec& r = *next;
                r.orders = 1;
                r.step = old.step; r.gen = old.gen; r.mode = old.mode; r.stepAtk = old.stepAtk;
                r.acceptedMs = old.acceptedMs; r.liveMs = old.liveMs; r.askedMs = old.askedMs; r.followedMs = old.followedMs;
                r.inAttackMs = old.inAttackMs; r.inHitMs = old.inHitMs; r.blocks = old.blocks; r.blocks0 = old.blocks0;
                r.late = old.late; r.earlySeen = old.earlySeen;
                old.step.open = false;
                --old.orders;
            }
            Close(a_fid, old, "another claim took over", a_out);
            a_slot = std::move(next);
        }

        // One actor, one frame. GAME THREAD.
        void TickOne(RE::FormID a_fid, std::uint64_t a_now, std::uint64_t a_dt) {
            auto* actor = RE::TESForm::LookupByID<RE::Actor>(a_fid);
            if (!actor || !actor->Is3DLoaded()) return;
            const V3    pos  = ToV(actor->GetPosition());
            const auto  atk  = AttackOf(actor);
            const auto* st   = actor->AsActorState();
            const bool  hurt = st->GetKnockState() != RE::KNOCK_STATE_ENUM::kNormal || st->actorState2.staggered;
            const auto  info = InfoOf(a_fid);
            const bool  live = info.phase != APMF_API::kMovePhase_None;
            float       foe  = -1.0f;
            if (atk != 0)
                if (const auto t = actor->GetActorRuntimeData().currentCombatTarget.get()) foe = Dist(pos, ToV(t->GetPosition()));

            std::string attack, step, shortPath;
            {
                std::scoped_lock lk(g_mx);
                const auto it = g_recs.find(a_fid);
                if (it == g_recs.end()) return;
                Rec&       r    = *it->second;
                const bool cont = r.havePos && Continuous(Since(a_now, r.last), Dist(pos, r.pos));
                // ---- P4: the attack that ends here ended at the last frame's place ----
                if (r.hit.open && !cont) r.hit.broken = true;
                const bool fresh = live && NewAttack(cont ? r.atk : 0, atk);
                if (r.hit.open && (atk == 0 || fresh || !live)) {
                    if (atk == 0 && cont) r.pos = pos;   // the frame the state cleared in is still the attack's
                    attack = EndAttack(a_fid, r, a_now, info.phase);
                }
                if (fresh) {
                    const std::uint32_t row = r.atk != 0 && cont ? r.hit.inRow + 1 : 1;
                    r.hit = {};
                    r.hit.open = true; r.hit.inRow = row; r.hit.state0 = atk; r.hit.phase0 = info.phase;
                    r.hit.t0 = a_now; r.hit.from = cont ? r.pos : pos; r.hit.foe = foe;
                }
                r.pos = pos; r.havePos = true; r.atk = atk; r.last = a_now;
                if (r.hit.open) r.hit.far = (std::max)(r.hit.far, Dist(pos, r.hit.from));

                // ---- P5: a path that ENDED outside the leash (the pick counts it, no status 5) ----
                const std::uint32_t blocks = info.blockedCount + info.displacedBlocks;
                if (live && info.gen == r.gen) {
                    if (blocks > r.blocks && info.lastBlockWhy == APMF_API::kMoveBlock_ShortPath) {
                        ++r.shortN;
                        if (r.trLines.Take(ProbeTuning::kTravelLines, ProbeTuning::kFailLines, true))
                            shortPath = fmt::format("[moveprobe P5] 0x{} BLOCKED by a SHORT PATH (h={}): it ended with him {:.0f} from the point; at its "
                                                    "start: {}; attack state {} now; blocks counted {}, excused {}.",
                                                    Hex(a_fid), r.claim, r.havePoint ? Dist(pos, r.point) : -1.0f,
                                                    PathLine(r.tr.path, r.tr.straight, r.tr.goal, pos), atk, info.blockedCount, info.displacedBlocks);
                    }
                    r.blocks = blocks;
                }

                // ---- P6 ----
                if (r.step.open) {
                    if (r.liveMs == 0 && live && info.gen == r.gen) {
                        r.liveMs = a_now;
                        // Filed before his fight: what he did until then is not an answer to the order.
                        if (Since(a_now, r.acceptedMs) > ProbeTuning::kGapMs) { r.step.Begin(pos, a_now); r.stepAtk = atk; }
                    }
                    if (r.liveMs != 0) {
                        if (atk != 0) r.inAttackMs += a_dt;
                        if (hurt) r.inHitMs += a_dt;
                        if (r.askedMs == 0 && (info.phase == APMF_API::kMovePhase_Travelling || info.phase == APMF_API::kMovePhase_Returning))
                            r.askedMs = a_now;
                    }
                    const bool free = r.mode == APMF_API::kMove_Free;
                    if (r.askedMs != 0 && !free) r.step.Sent(pos);   // once: only a step after it answers the order
                    r.step.Feed(pos, r.orderPoint ? &r.point : nullptr, a_now);
                    if (r.liveMs != 0 && !r.earlySeen && r.step.Early(free) != 0) {
                        r.earlySeen = true;
                        ++r.early;
                    }
                    if (const auto counted = r.step.Counted(free); r.liveMs != 0 && counted != 0) {
                        r.stepped.Add(Since(r.step.t0, r.acceptedMs) + counted - 1);
                        step = CloseStep(a_fid, r, r.late ? "FIRST STEP, LATE" : "FIRST STEP", a_now);
                        r.unanswered = 0;
                    } else if (r.liveMs != 0 && !free && info.phase == APMF_API::kMovePhase_Standing && Since(a_now, r.liveMs) > ProbeTuning::kGapMs) {
                        ++r.stood;
                        step = CloseStep(a_fid, r, "STOOD, no step needed", a_now);
                        r.unanswered = 0;
                    } else if (r.liveMs != 0 && !r.late && Since(a_now, r.liveMs) >= ProbeTuning::kStepTimeoutMs) {
                        r.late = true;
                        ++r.noStep;
                        if (r.stepLines.Take(ProbeTuning::kStepLines, ProbeTuning::kSlowLines, true)) step = StepLine(a_fid, r, "NO STEP YET", a_now);
                    }
                }
            }
            Say(attack);
            Say(shortPath);
            Say(step);
        }
    }

    void InstallReads() {
        if (!g_pathingName) g_pathingName.emplace("IMovementQueryPathingState");
    }

    // The request: +0x10 the start and +0x58 the goal, two BSPathingLocations (position +0x00, triangle index u16 +0x28; the
    // copy AE 90351). The start is written there by CombatPath's re-request (1.6.1170 0x8C4F55, 1.6.1179 0x8C7185, 1.7.104
    // 0x8DA555, 1.5.97 0x82DB4E: `lea rcx,[rdi+10h]` of the actor's own location). Memory the path owns a reference to.
    FailedPath ReadFailed(RE::Actor* a_actor, const void* a_path) {
        FailedPath out;
        if (!a_actor || !a_path || !g_pathingName) {
            out.answer = "not read";
            return out;
        }
        const auto*   rq     = RequestOf(a_path);
        std::uint32_t unread = 0;
        const Answer  ans    = Ask(a_actor, rq, unread);
        out.answer           = AnswerLine(ans);
        if (rq) {
            out.request  = true;
            out.start    = At<FailedPath::Point>(rq, 0x10);
            out.goal     = At<FailedPath::Point>(rq, 0x58);
            out.startTri = At<std::uint16_t>(rq, 0x10 + 0x28);
            out.goalTri  = At<std::uint16_t>(rq, 0x58 + 0x28);
        }
        return out;
    }

    void Install() {
        InstallReads();
        g_followingName.emplace("IMovementQueryPathFollowing");
        spdlog::info("[moveprobe] P4 attack displacement, P5 travel and path, P6 order to first step ON for strict orders: no seat of "
                     "their own; lines per claim at most P4 {} + {} far ones, P5 {} + {} failures, P6 {} + {} slow ones, and one summary.",
                     ProbeTuning::kAttackLines, ProbeTuning::kFarLines, ProbeTuning::kTravelLines, ProbeTuning::kFailLines, ProbeTuning::kStepLines, ProbeTuning::kSlowLines);
    }

    void Tick(std::uint64_t a_worldMs) {
        const auto dt = Since(a_worldMs, g_now.exchange(a_worldMs, std::memory_order_relaxed));
        if (g_n.load(std::memory_order_relaxed) == 0) return;
        static std::vector<RE::FormID> s_ids;   // GAME THREAD; keeps its storage
        s_ids.clear();
        {
            std::scoped_lock lk(g_mx);
            for (const auto& [id, r] : g_recs) s_ids.push_back(id);
        }
        for (const auto id : s_ids) TickOne(id, a_worldMs, dt);
    }

    void NoteOrder(RE::FormID a_actor, APMF_API::Handle a_claim, std::uint32_t a_gen, std::uint32_t a_mode) {
        auto* actor = RE::TESForm::LookupByID<RE::Actor>(a_actor);
        if (!actor) return;
        const V3    pos = ToV(actor->GetPosition());
        const auto  atk = AttackOf(actor);
        const auto  now = g_now.load(std::memory_order_relaxed);
        std::string line;
        std::vector<std::string> closed;
        {
            std::scoped_lock lk(g_mx);
            auto& slot = g_recs[a_actor];
            if (slot)
                if (const auto o = OwnerOf(slot->claim, a_claim, slot->unclaimed); o != Owner::kSame)
                    TakeOver(a_actor, slot, o == Owner::kTakenWithOrder, closed);
            if (!slot) {
                slot = std::make_unique<Rec>();
                slot->t0 = slot->last = now;
                g_n.store(static_cast<std::uint32_t>(g_recs.size()), std::memory_order_relaxed);
            }
            Rec& r = *slot;
            if (r.step.open) {
                ++r.replaced;
                const auto first = r.acceptedMs;
                line = CloseStep(a_actor, r, "REPLACED before a step", now);
                if (r.unanswered++ == 0) r.unansweredMs = first;
            }
            if (a_claim != 0) r.claim = a_claim;
            r.unclaimed = a_claim == 0;
            ++r.orders;
            r.gen = a_gen; r.mode = a_mode; r.stepAtk = atk;
            r.acceptedMs = now;
            r.liveMs = r.askedMs = r.followedMs = r.inAttackMs = r.inHitMs = 0;
            r.blocks = r.blocks0 = 0;   // the order's own counters start over with it
            r.late = r.earlySeen = false;
            r.orderPoint = false;   // the next sweep names it
            r.step.Begin(pos, now);
        }
        Say(closed);
        Say(line);
    }

    void NotePoint(RE::FormID a_actor, APMF_API::Handle a_claim, const RE::NiPoint3& a_point) {
        if (g_n.load(std::memory_order_relaxed) == 0) return;
        std::vector<std::string> closed;
        {
            std::scoped_lock lk(g_mx);
            const auto it = g_recs.find(a_actor);
            if (it == g_recs.end()) return;
            auto& slot = it->second;
            if (const auto o = OwnerOf(slot->claim, a_claim, slot->unclaimed); o != Owner::kSame)
                TakeOver(a_actor, slot, o == Owner::kTakenWithOrder, closed);
            if (slot) {
                slot->claim     = a_claim;
                slot->unclaimed = false;
                slot->point     = ToV(a_point);
                slot->havePoint = slot->orderPoint = true;
            } else {
                g_recs.erase(it);
                g_n.store(static_cast<std::uint32_t>(g_recs.size()), std::memory_order_relaxed);
            }
        }
        Say(closed);
    }

    void Finish(RE::FormID a_actor, const char* a_why) {
        std::vector<std::string> lines;
        {
            std::scoped_lock lk(g_mx);
            const auto it = g_recs.find(a_actor);
            if (it == g_recs.end()) return;
            Close(a_actor, *it->second, a_why, lines);
            g_recs.erase(it);
            g_n.store(static_cast<std::uint32_t>(g_recs.size()), std::memory_order_relaxed);
        }
        Say(lines);
    }

    void Reset(const char* a_why) {   // the actors may be gone already: the records' own memory only
        std::vector<std::string> lines;
        {
            std::scoped_lock lk(g_mx);
            for (auto& [id, r] : g_recs) Close(id, *r, a_why, lines);
            g_recs.clear();
            g_n.store(0, std::memory_order_relaxed);
        }
        Say(lines);
    }

    void TravelPop(RE::FormID a_actor) {
        if (g_n.load(std::memory_order_relaxed) == 0) return;
        const auto  now = g_now.load(std::memory_order_relaxed);
        std::string line;
        {
            std::scoped_lock lk(g_mx);
            const auto it = g_recs.find(a_actor);
            if (it == g_recs.end() || !it->second->tr.open) return;
            Rec& r    = *it->second;
            r.tr.open = false;
            if (r.tr.following) return;
            ++r.undecided;
            if (r.trLines.Take(ProbeTuning::kTravelLines))
                line = fmt::format("[moveprobe P5] 0x{} TRAVEL LEFT BEFORE AN ANSWER (h={}): the leaf was left after {} ms and {} update(s) with path status {} ({} searching, {} "
                                   "with our request gone), {:.0f} straight to the goal; started {} in attack state {}.",
                                   Hex(a_actor), r.claim, Since(now, r.tr.t0), r.tr.updates, r.tr.status, r.tr.by.searching, r.tr.by.gone, r.tr.straight,
                                   PhaseText(r.tr.phase0), r.tr.atk0);
        }
        Say(line);
    }

    void TravelAct(RE::FormID a_actor) {
        if (g_n.load(std::memory_order_relaxed) == 0) return;
        TravelPop(a_actor);   // an act with no pop seen between
        const auto phase = apmf::moveorder::PhaseOf(a_actor);
        if (phase == APMF_API::kMovePhase_None) return;
        std::scoped_lock lk(g_mx);
        const auto it = g_recs.find(a_actor);
        if (it == g_recs.end()) return;
        Rec& r = *it->second;
        r.tr = Travel{};
        r.tr.open = true;
        r.tr.t0 = g_now.load(std::memory_order_relaxed);
        r.tr.phase0 = phase;
        ++r.travels;
    }

    Before TravelBefore(RE::Actor* a_actor, const void* a_path) {
        Before out;
        if (g_n.load(std::memory_order_relaxed) == 0 || !a_actor || !a_path) return out;
        const RE::FormID fid = a_actor->GetFormID();
        bool             first = false;
        {
            std::scoped_lock lk(g_mx);
            const auto it = g_recs.find(fid);
            if (it == g_recs.end() || !it->second->tr.open) return out;
            first = it->second->tr.updates == 0;
        }
        out.on = true;
        std::uint32_t unread = 0;
        const auto*   rq = RequestOf(a_path);
        out.ans = Ask(a_actor, rq, unread);
        SayUnread(unread, fid);
        V3            goal{};
        float         straight = -1.0f;
        std::uint32_t atk = 0;
        if (first) {
            atk = AttackOf(a_actor);
            if (rq) {
                goal     = At<V3>(rq, 0x58);
                straight = Dist(goal, ToV(a_actor->GetPosition()));
            }
        }
        std::scoped_lock lk(g_mx);
        const auto it = g_recs.find(fid);
        if (it == g_recs.end()) return out;
        Travel& t = it->second->tr;
        if (first) { t.atk0 = atk; t.goal = goal; t.straight = straight; }
        ++t.updates;
        t.by.Add(out.ans.state);
        return out;
    }

    void TravelAfter(RE::Actor* a_actor, const void* a_path, std::int32_t a_status, const Before& a_before) {
        if (!a_before.on) return;
        const RE::FormID fid = a_actor->GetFormID();
        const auto       now = g_now.load(std::memory_order_relaxed);
        bool             wantPath = false, again = false;
        {
            std::scoped_lock lk(g_mx);
            const auto it = g_recs.find(fid);
            if (it == g_recs.end()) return;
            Rec&    r = *it->second;
            Travel& t = r.tr;
            if (!t.open) return;
            t.status = a_status;
            if (a_status == 2 && !t.following) {
                t.following = true;
                t.followMs  = now;
                ++r.followed;
                r.toFollow.Add(Since(now, t.t0));
                if (r.step.open && r.followedMs == 0) r.followedMs = now;
            }
            wantPath = a_status == 2 && !t.lineDone;
            again    = a_status == 2 && t.lineDone && RereadDue(now, t.readMs);   // kept, not printed: OpenTravelLine
        }
        if (!wantPath && !again && a_status != 5) return;

        // Engine reads, no lock held.
        std::uint32_t unread = 0;
        const auto*   rq   = RequestOf(a_path);
        const V3      pos  = ToV(a_actor->GetPosition());
        const Path    path = wantPath || again ? ReadPath(a_actor, unread) : Path{};
        const Answer  ans  = a_status == 5 ? Ask(a_actor, rq, unread) : Answer{};
        const auto    atk  = AttackOf(a_actor);
        const auto    info = InfoOf(fid);
        const char*   name = NameOf(a_actor);
        SayUnread(unread, fid);

        std::string line;
        {
            std::scoped_lock lk(g_mx);
            const auto it = g_recs.find(fid);
            if (it == g_recs.end()) return;
            Rec&       r = *it->second;
            Travel&    t = r.tr;
            if (!t.open) return;   // another claim took over between the two locks
            const V3   goal = rq ? At<V3>(rq, 0x58) : t.goal;
            if (again) {
                t.readMs = now;
                if (path.read) {
                    t.newest         = path;
                    t.newestMs       = now;
                    t.newestGoal     = goal;
                    t.newestStraight = Dist(goal, pos);
                }
                return;
            }
            const auto off  = r.havePoint ? Dist(goal, r.point) : -1.0f;
            if (wantPath) {
                if (!path.read && Since(now, t.followMs) < ProbeTuning::kLengthWaitMs) return;   // the agent takes it over a frame later
                t.lineDone = true;
                t.readMs   = now;
                t.path     = path;
                t.goal     = goal;
                t.straight = Dist(goal, pos);
                if (path.read && t.straight >= ProbeTuning::kRealStep) {
                    const float x = path.length / t.straight;
                    ++r.ratioN;
                    r.ratioSum += x;
                    r.ratioMax = (std::max)(r.ratioMax, x);
                }
                if (r.trLines.Take(ProbeTuning::kTravelLines))
                    line = fmt::format("[moveprobe P5] 0x{} '{}' TRAVEL: PATH FOLLOWED (h={}) {} ms after the leaf's act, {} update(s): {}; the goal is {:.0f} "
                                       "from the ordered point; started {} in attack state {}, now {} in attack state {}; path status {}, "
                                       "controller mode {}, +1C5={}.",
                                       Hex(fid), name, r.claim, Since(t.followMs, t.t0), t.updates, PathLine(path, t.straight, goal, pos), off,
                                       PhaseText(t.phase0), t.atk0, PhaseText(info.phase), atk, a_status, a_before.ans.mode, a_before.ans.planned);
            } else {
                const auto& b = a_before.ans;
                (b.state == kAnswerUnread ? r.failUnread : b.state == kAnswerNotOurs ? (b.held ? r.failOther : r.failNoReq)
                 : b.state == 0 ? r.failSearch : r.failWhile)++;
                if (atk != 0) ++r.failAtk;
                ++(t.following ? r.lostN : r.refused);
                t.open = false;
                if (r.trLines.Take(ProbeTuning::kTravelLines, ProbeTuning::kFailLines, true))
                    line = fmt::format("[moveprobe P5] 0x{} '{}' TRAVEL {} (h={}) {} ms after the leaf's act, update {}: path status 5. His movement controller "
                                       "BEFORE this update: {}; AFTER it: {}; earlier updates: {} searching, {} with our request gone, {} with no path. "
                                       "{:.0f} straight to the goal at {:.0f},{:.0f},{:.0f}, which is {:.0f} from the ordered point{}; started {} in attack "
                                       "state {}, now {} in attack state {}; blocks counted {}, excused {}.",
                                       Hex(fid), name, t.following ? "LOST AFTER FOLLOWING" : "REFUSED", r.claim, Since(now, t.t0), t.updates,
                                       AnswerLine(b), AnswerLine(ans), t.by.searching - (b.state == 1 ? 1 : 0), t.by.gone - (b.state == kAnswerNotOurs ? 1 : 0),
                                       t.by.noPath - (b.state == 0 ? 1 : 0), Dist(goal, pos), goal.x, goal.y, goal.z, off,
                                       t.following ? fmt::format("; followed for {} ms, at its start {}", Since(now, t.followMs),
                                                                 PathLine(t.path, t.straight, t.goal, pos))
                                                   : std::string{},
                                       PhaseText(t.phase0), t.atk0, PhaseText(info.phase), atk, info.blockedCount, info.displacedBlocks);
            }
        }
        Say(line);
    }
}
