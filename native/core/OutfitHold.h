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
// While a cast claim's product is in the actor's hand, or is being conjured (the claimed spell itself is in a
// hand or a hand is casting it: a claim alone holds nothing), the call WAITS. It is replayed once, with the same
// arguments, when neither holds any more. A hold has no length of its own: no timer, no expiry. One owed call per
// actor; a newer call replaces the older one, held or not (the routine reads the actor's inventory and outfit
// when it runs, so the newest call answers for both).
// ============================================================================
namespace apmf::outfithold {

    using Form = std::uint32_t;

    // The routine's 12 callers, in the order of the address rows OutfitSeat.Site.1 .. 12.
    // TO RULE ON A CALLER: its row here. TO ADD ONE: a row here, a spec row, a row in OutfitSeat.cpp kSites.
    // alwaysPass: a hold could not protect the weapon there, or would harm the actor. A caller that has STRIPPED the actor
    // before it calls must pass: held, he would stand without worn marks and with empty hands until the replay, and stay so
    // in a save. Read on 1.6.1170 and 1.5.97 for all 12: rows 2 and 11 strip first, the other nine that wait do not.
    struct CallerRow {
        const char* name;
        bool        alwaysPass;
    };
    inline constexpr CallerRow kCallers[] = {
        { "InitWornForm", false },             // 1: forced: a script AddItem (the conjured bow's own), a 3D load
        { "ResetInventory", true },            // 2: Actor slot 0x8A: it has rebuilt the inventory and cleared both hands by then
        { "InitLoadGame", true },              // 3: Actor slot 0x10: the load builds the actor, maybe on the loader's thread
        { "sleep outfit change", false },      // 4
        { "AI update case 0x22", false },      // 5: rows 5 to 10 and 12 are judged by rule, not by meaning: a hold only changes
        { "AI update case 7", false },         // 6: WHEN the same call runs
        { "AI update case 7 (2)", false },     // 7
        { "AI update case 3", false },         // 8
        { "AIProcess 40083", false },          // 9
        { "AIProcess 40088", false },          // 10
        { "console SetLevel", true },          // 11: it has stripped the worn marks by then
        { "reference pass 35498", false },     // 12
    };
    inline constexpr std::size_t kCallerCount = sizeof(kCallers) / sizeof(kCallers[0]);
    // A return address that is none of the 12 sites (another DLL chained on top of one): judged like a held row.
    inline constexpr std::size_t kUnknownCaller = kCallerCount;

    enum class Verdict : std::uint8_t {
        kPass,        // nothing conjured is at stake: the engine's call runs now
        kPassCaller,  // this caller always passes
        kHoldHeld,    // a cast claim's product is in a hand
        kHoldCast,    // a live cast claim's conjuring spell is in a hand or being cast: the weapon is about to be there
    };
    constexpr Verdict Decide(std::size_t a_caller, bool a_held, bool a_casting) {
        if (a_caller < kCallerCount && kCallers[a_caller].alwaysPass) return Verdict::kPassCaller;
        return a_held ? Verdict::kHoldHeld : a_casting ? Verdict::kHoldCast : Verdict::kPass;
    }
    constexpr bool Holds(Verdict a_v) { return a_v == Verdict::kHoldHeld || a_v == Verdict::kHoldCast; }

    // "A conjured weapon is on its way", asked per live cast claim. `product`: the claimed spell conjures a weapon.
    // `driven`: the form the hand casts (the claim's proxy, else its spell). A claim by itself holds nothing: a client may
    // renew one for minutes, and until its spell is in a hand an outfit change costs the cast nothing. From the draw to the
    // conjure the spell is in the hand or on that hand's caster the whole time (field 2026-12-23: release request, 400 ms of
    // casting, the spell fires, the weapon is in the hand 4 ms later).
    struct Hands {
        Form object[2]{};    // what each hand holds (0 = left, 1 = right), 0 = nothing
        Form casting[2]{};   // the spell each hand's caster is busy with, 0 = idle
    };
    constexpr bool OnItsWay(bool a_product, Form a_driven, const Hands& a_h) {
        if (!a_product || a_driven == 0) return false;
        for (int i = 0; i < 2; ++i)
            if (a_h.object[i] == a_driven || a_h.casting[i] == a_driven) return true;
        return false;
    }

    // One owed call, exactly as the engine asked. The NPC record is not kept: every caller passes the actor's own current
    // base, and so does the replay.
    struct Owed {
        Form          actor  = 0;
        std::uint32_t handle = 0;       // the actor's native handle at the hold
        std::uint64_t serial = 0;       // which hold this is (Table::Record numbers them)
        bool          args[4]{};
        std::uint8_t  caller = 0;
        bool          sawHeld = false;  // the product was in the hand at a hold or a later look (the replay's reason)
        std::uint32_t merged = 0;       // older owed calls this one stands for
        std::uint64_t sinceMs = 0;      // when the FIRST of them was held back
    };

    // What is seen of an owed call's actor when it is looked at.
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
    // Who looks. The routine rewrites the inventory's worn marks and the hands, so it is made only where the engine itself
    // makes it for this actor, or where no engine job runs.
    enum class Seat : std::uint8_t {
        kOwnUpdate,  // the actor's own update job (rows 5 to 8 run there)
        kSave,       // main, inside the save call: the frame's jobs are idle
        kPump,       // main, once per frame, beside the engine's jobs: may drop, never makes the call
    };
    constexpr Fate Due(const Look& a_l, Seat a_seat) {
        if (!a_l.resolves) return Fate::kDropGone;
        if (a_l.dead) return Fate::kDropDead;
        if (a_seat == Seat::kPump) return Fate::kWait;
        if (!a_l.loaded || a_l.held || a_l.casting) return Fate::kWait;
        return Fate::kReplay;
    }

    // What becomes of a call at one of the 12 sites.
    enum class Entry : std::uint8_t {
        kRuns,         // the engine's call runs now
        kRunsNewest,   // the same, and it answers for the older call this actor was owed: that one is not made any more
        kRunsFull,     // it should wait, but the table is full of other actors
        kWaits,        // recorded, not made now
    };

    class Table {
    public:
        static constexpr std::size_t kMax = 256;   // actors; a full table refuses the hold (the engine's call then runs)

        // Every call at a site while something is owed, and every call that must wait. `a_old`: the call superseded.
        Entry Enter(Verdict a_v, Owed& a_o, Owed& a_old) {
            if (Holds(a_v)) return Record(a_o) ? Entry::kWaits : Entry::kRunsFull;
            const auto it = m_map.find(a_o.actor);
            if (it == m_map.end()) return Entry::kRuns;
            a_old = it->second;
            m_map.erase(it);
            return Entry::kRunsNewest;
        }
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
            a_o.serial = ++m_serial;
            m_map[a_o.actor] = a_o;
            return true;
        }
        void NoteHeld(Form a_actor) {
            if (const auto it = m_map.find(a_actor); it != m_map.end()) it->second.sawHeld = true;
        }
        bool Find(Form a_actor, Owed& a_out) const {
            const auto it = m_map.find(a_actor);
            if (it == m_map.end()) return false;
            a_out = it->second;
            return true;
        }
        // Takes the call that was LOOKED AT out (a second Take finds nothing, so it can be replayed once only). A newer one a
        // worker recorded meanwhile, for a new weapon perhaps, stays: it gets its own look.
        bool Take(const Owed& a_seen, Owed& a_out) {
            const auto it = m_map.find(a_seen.actor);
            if (it == m_map.end() || it->second.serial != a_seen.serial) return false;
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
        std::uint64_t                  m_serial = 0;   // never reset: a serial names one hold for the whole run
    };

}  // namespace apmf::outfithold
