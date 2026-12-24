#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

// ============================================================================
// THE CONJURED WEAPON KEEPS THE HAND: which outfit changes wait, and for how long (2026-12-23).
//
// PURE LOGIC, std only, no lock and no engine type, so tools/outfit_hold/outfit_hold_test.cpp runs
// exactly this code. core/OutfitSeat.cpp owns the one instance, its leaf mutex and the engine reads.
//
// The engine's outfit routine strips the worn marks, clears both hands and dresses the actor again. The
// hand clear ends a bound weapon's effect, and the routine runs ~100 ms after every conjured bow because
// the bow's own effect script adds the arrows (a script AddItem asks for a gear re-evaluation).
// While a cast claim's product is in the actor's hand, or is being conjured, the call WAITS. It is
// replayed once, with the same arguments, when neither holds any more. A hold has no length of its own:
// no timer, no expiry. One owed call per actor; a newer call replaces the older one (the routine reads
// the actor's inventory and outfit when it runs, so the newest call answers for both).
// ============================================================================
namespace apmf::outfithold {

    using Form = std::uint32_t;

    // The routine's 12 callers, in the order of the address rows OutfitSeat.Site.1 .. 12.
    // TO RULE ON A CALLER: its row here. TO ADD ONE: a row here, a spec row, a row in OutfitSeat.cpp kSites.
    struct CallerRow {
        const char* name;
        bool        alwaysPass;
    };
    inline constexpr CallerRow kCallers[] = {
        { "InitWornForm", false },             // 1: forced: a script AddItem (the conjured bow's own), a 3D load that was asked to
        { "ResetInventory", false },           // 2: Actor slot 0x8A
        { "InitLoadGame", true },              // 3: Actor slot 0x10: the load builds the actor, maybe on the loader's thread
        { "sleep outfit change", false },      // 4
        { "AI update case 0x22", false },      // 5: rows 5 to 10 and 12 are judged by rule, not by meaning: a hold only changes
        { "AI update case 7", false },         // 6: WHEN the same call runs
        { "AI update case 7 (2)", false },     // 7
        { "AI update case 3", false },         // 8
        { "AIProcess 40083", false },          // 9
        { "AIProcess 40088", false },          // 10
        { "console SetLevel", false },         // 11
        { "reference pass 35498", false },     // 12
    };
    inline constexpr std::size_t kCallerCount = sizeof(kCallers) / sizeof(kCallers[0]);
    // A return address that is none of the 12 sites (another DLL chained on top of one): judged like a held row.
    inline constexpr std::size_t kUnknownCaller = kCallerCount;

    enum class Verdict : std::uint8_t {
        kPass,        // nothing conjured is at stake: the engine's call runs now
        kPassCaller,  // this caller always passes
        kHoldHeld,    // a cast claim's product is in a hand
        kHoldCast,    // a live cast claim whose spell conjures a weapon: it is about to be in a hand
    };
    constexpr Verdict Decide(std::size_t a_caller, bool a_held, bool a_casting) {
        if (a_caller < kCallerCount && kCallers[a_caller].alwaysPass) return Verdict::kPassCaller;
        return a_held ? Verdict::kHoldHeld : a_casting ? Verdict::kHoldCast : Verdict::kPass;
    }
    constexpr bool Holds(Verdict a_v) { return a_v == Verdict::kHoldHeld || a_v == Verdict::kHoldCast; }

    // One owed call, exactly as the engine asked.
    struct Owed {
        Form          actor  = 0;
        Form          npc    = 0;       // the routine's first argument
        std::uint32_t handle = 0;       // the actor's native handle at the hold
        bool          args[4]{};
        std::uint8_t  caller = 0;
        bool          sawHeld = false;  // the product was in the hand at a hold or a later look (the replay's reason)
        std::uint32_t merged = 0;       // older owed calls this one stands for
        std::uint64_t sinceMs = 0;      // when the FIRST of them was held back
    };

    // What the game thread sees of an owed call's actor, each frame.
    struct Look {
        bool resolves = false;   // the handle still names a reference that is not deleted
        bool dead     = false;
        bool loaded   = false;   // 3D and an AI process
        bool held     = false;   // Decide's two inputs, read again
        bool casting  = false;
    };
    enum class Fate : std::uint8_t {
        kWait,      // conjured weapon still at stake, or he is not loaded (kept, never run on an unloaded actor)
        kReplay,
        kDropGone,  // the reference is gone
        kDropDead,  // never dress a corpse
    };
    constexpr Fate Due(const Look& a_l) {
        if (!a_l.resolves) return Fate::kDropGone;
        if (a_l.dead) return Fate::kDropDead;
        if (!a_l.loaded || a_l.held || a_l.casting) return Fate::kWait;
        return Fate::kReplay;
    }

    class Table {
    public:
        static constexpr std::size_t kMax = 256;   // actors; a full table refuses the hold (the engine's call then runs)

        // False: the table is full of other actors, nothing was recorded. `a_o` becomes the record as stored.
        bool Record(Owed& a_o) {
            const auto it = m_map.find(a_o.actor);
            if (it == m_map.end()) {
                if (m_map.size() >= kMax) return false;
            } else {
                a_o.merged  = it->second.merged + 1;
                a_o.sinceMs = it->second.sinceMs;
                a_o.sawHeld = a_o.sawHeld || it->second.sawHeld;
            }
            m_map[a_o.actor] = a_o;
            return true;
        }
        void NoteHeld(Form a_actor) {
            if (const auto it = m_map.find(a_actor); it != m_map.end()) it->second.sawHeld = true;
        }
        // Takes the owed call OUT: a second Take finds nothing, so it can be replayed once only.
        bool Take(Form a_actor, Owed& a_out) {
            const auto it = m_map.find(a_actor);
            if (it == m_map.end()) return false;
            a_out = it->second;
            m_map.erase(it);
            return true;
        }
        std::vector<Owed> All() const {
            std::vector<Owed> v;
            v.reserve(m_map.size());
            for (const auto& [id, o] : m_map) v.push_back(o);
            return v;
        }
        std::size_t Clear() {
            const auto n = m_map.size();
            m_map.clear();
            return n;
        }
        std::size_t Size() const { return m_map.size(); }

    private:
        std::unordered_map<Form, Owed> m_map;
    };

}  // namespace apmf::outfithold
