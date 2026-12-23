#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>

// ============================================================================
// ch.8b THE CLAIM'S PRODUCT AS THE CLIENT'S OWN DECLARED ITEM (bound-bow plan 1.3, 2026-12-15).
//
// PURE LOGIC, std only, no lock and no engine type, so tools/product_grant/product_grant_test.cpp
// runs exactly this code. core/EquipGate.cpp owns the one instance, its leaf mutex, and the engine
// reads (the live claims, the product match, the hands).
//
// The bound weapon a live driving ch.8b claim's spell conjures is that client's own outcome. Its
// OTHER equipment claims (ch.15, ch.17) of the SAME client read it as declared: a refusal by them
// is overridden. A different client's claim is never overridden: the equip is attributed to the
// cast claim's client and the existing ranking decides. A DENIED category or a per-item deny of the
// refusing claim (ch.17 `blacked`) is never overridden either: an explicit deny is a stronger
// statement than set membership.
//
// THE GRANT. When the equip sink lets the engine's BoundItem equip of a live claim's product
// through, (actor, item) is recorded with the cast claim's client, spell and handle. It answers for
// the product after the claim has ended, ONLY while the item is in one of the actor's hands at the
// read. The key is the bound WEAP's BASE form, so the grant itself cannot tell one conjured instance
// from the next: the weapon leaves the hand outside every seat that asks. What bounds it to ONE
// instance is the equip sink, which every non-player equip enters, claimed or not:
//   NoteEquip : at the thunk's entry, BEFORE its early return for an actor no ch.17 claim, force or
//               held hand governs (SinkEntry). The item is in neither hand, so this equip is a new
//               instance: the grant is erased. The item is still held: a repeat equip, the grant stays
//               (review R1 of 188ad9ae: a ch.15-only or unclaimed actor never got as far as Forget).
//   Forget    : on the BoundItem path of a governed actor, a conjure that is NOT a live claim's product
//               (review F1 of 91c0e792).
// A live let-through records its grant after both. So a later uncontrolled conjure of the same base
// WEAP (the AI's own cast) into empty hands is never read as the old claim's product.
//
// A READ NEVER ERASES (review R2 of 188ad9ae). The 0x0F seats read on the combat thread while the sink's
// worker equips on another: a "not held" read there is older than, or in the middle of, the equip, and
// erasing on it lost the fresh grant for good. It only answers no. The sink records the grant before the
// worker (so a read in the window between the equip and the record after it is honoured even when the
// claim has just ended) and again after it. Bounded (cleared at kMax) and emptied at a load / revert.
// ============================================================================
namespace apmf::productgrant {

    using Form     = std::uint32_t;
    using Handle   = std::uint32_t;   // APMF_API::Handle
    using SourceId = int;             // apmf::sources::SourceId
    inline constexpr SourceId kNoSource = -1;   // apmf::sources::kNoSource (static_assert'd in EquipGate.cpp)

    struct Grant {
        SourceId      client     = kNoSource;
        Form          spell      = 0;
        Handle        castHandle = 0;
        std::uint64_t atMs       = 0;   // when it was recorded (log lines only)
    };

    // ---- THE PRODUCT HOLD (2026-12-23) ----
    // Deck 2026-12-22: the engine's outfit apply put a sword over the bow a follower had conjured 88 ms before. The cast claim held
    // the left hand only, the sword was in the declared set, so every step said allow. While a grant's item is in a hand, an equip of
    // ANOTHER item competing for a hand the product fills is refused, ranked like the hand-claim block with the grant's client in the
    // claim's place. The engine takes a bound weapon away when its effect ends, so "in a hand" is the spell's life.
    // It only ever refuses others: a denied category or item of ch.17 is as strong as before.
    inline constexpr std::uint32_t kHandR = 1u << 2, kHandL = 1u << 3;   // APMF_API::kEquipCat_* (static_assert'd in EquipGate.cpp)

    struct Held {
        std::uint32_t hands = 0;   // kHandR | kHandL: the hands the product fills
        Form          item  = 0;
        Grant         grant{};
    };
    // The hands `a_item` fills: the one it is in, both when it is a two-handed weapon or a bow (whichever hand shows it).
    constexpr std::uint32_t HandsFilled(Form a_item, Form a_inR, Form a_inL, bool a_twoHanded) {
        const std::uint32_t h = (a_item && a_inR == a_item ? kHandR : 0u) | (a_item && a_inL == a_item ? kHandL : 0u);
        return h && a_twoHanded ? kHandR | kHandL : h;
    }
    enum class HoldAsk : std::uint8_t {
        kNone,         // nothing at stake: no product, the product itself, or another hand
        kPlayerMenu,   // the player's own menu: never refused
        kOwnClient,    // the grant's own client: it may replace its own product
        kRank,         // refused when the grant's client outranks the source
    };
    constexpr HoldAsk AskHold(const Held& a_held, Form a_item, std::uint32_t a_competes, SourceId a_src, bool a_playerMenu) {
        if (a_held.item == 0 || a_item == a_held.item || (a_competes & a_held.hands) == 0) return HoldAsk::kNone;
        if (a_playerMenu) return HoldAsk::kPlayerMenu;
        if (a_src != kNoSource && a_src == a_held.grant.client) return HoldAsk::kOwnClient;
        return HoldAsk::kRank;
    }

    class Table {
    public:
        static constexpr std::size_t kMax = 1024;

        void Record(Form a_actor, Form a_item, const Grant& a_g) {
            if (m_map.size() >= kMax && !m_map.contains(Key(a_actor, a_item))) m_map.clear();   // bounded
            m_map[Key(a_actor, a_item)] = a_g;
        }
        // The grant for (actor, item), honoured only while the item is held now. Never erases (R2, the banner).
        bool Honour(Form a_actor, Form a_item, bool a_heldNow, Grant& a_out) const {
            if (!a_heldNow) return false;
            const auto it = m_map.find(Key(a_actor, a_item));
            if (it == m_map.end()) return false;
            a_out = it->second;
            return true;
        }
        // The products in his hands now (0 to 2; one record for one item, in one hand or in both).
        std::size_t HeldNow(Form a_actor, Form a_inR, bool a_rTwoHanded, Form a_inL, bool a_lTwoHanded, Held (&a_out)[2]) const {
            std::size_t n = 0;
            for (int i = 0; i < 2; ++i) {
                const Form item = i == 0 ? a_inR : a_inL;
                if (item == 0 || (i == 1 && item == a_inR)) continue;
                Grant g{};
                if (Honour(a_actor, item, true, g)) a_out[n++] = Held{ HandsFilled(item, a_inR, a_inL, i == 0 ? a_rTwoHanded : a_lTwoHanded), item, g };
            }
            return n;
        }
        // An equip of (actor, item) enters the sink, on any path, claimed or not. `a_heldNow`: the item is in one of
        // the actor's hands at that moment. In neither hand = a new instance: the grant of an earlier one is erased
        // (true = one was). Still held = a repeat equip: the grant stays. Review R1 of 188ad9ae.
        bool NoteEquip(Form a_actor, Form a_item, bool a_heldNow) {
            return !a_heldNow && m_map.erase(Key(a_actor, a_item)) != 0;
        }
        // A conjure of (actor, item) on the BoundItem path that is not a live claim's product: the grant (from an
        // earlier instance of the same base form) is gone. Review F1 of 91c0e792.
        void        Forget(Form a_actor, Form a_item) { m_map.erase(Key(a_actor, a_item)); }
        void        Clear() { m_map.clear(); }
        std::size_t Size() const { return m_map.size(); }

    private:
        static constexpr std::uint64_t Key(Form a_actor, Form a_item) {
            return (static_cast<std::uint64_t>(a_actor) << 32) | a_item;
        }
        std::unordered_map<std::uint64_t, Grant> m_map;
    };

    // The equip sink's entry decision for a non-player equip, in its one order (review R1 of 188ad9ae): the grant step
    // runs for EVERY actor, then the actor is governed (true) or leaves untouched (false). A ch.15 claim does not
    // govern, so nothing after a false may be relied on to end a grant. `a_anyHandHeld` is asked only when needed.
    template <class NoteEquipFn, class AnyHandHeldFn>
    bool SinkEntry(bool a_equipClaimed, bool a_forced, NoteEquipFn&& a_noteEquip, AnyHandHeldFn&& a_anyHandHeld) {
        a_noteEquip();
        return a_equipClaimed || a_forced || a_anyHandHeld();
    }

    enum class Verdict : std::uint8_t {
        kNotProduct,    // no live claim's product and no held grant: the refusal stands as before
        kAdmit,         // the refusing claim's own client conjured it: admitted
        kOtherClient,   // another client (or an unmapped one) conjured it: ranked as before, attributed to that client
        kBlacked,       // the same client, but its refusing claim denies the item's category or the item itself:
                        // never admitted (logged once: the client denies a category its own cast's product needs)
    };

    // `a_productClient`: the cast claim's client. `a_refusingClient`: the refusing claim's client (kNoSource when
    // there is no refusing claim). `a_blacked`: the refusal is a denied category or a per-item deny.
    constexpr Verdict Decide(bool a_isProduct, SourceId a_productClient, SourceId a_refusingClient, bool a_blacked) {
        if (!a_isProduct) return Verdict::kNotProduct;
        if (a_productClient == kNoSource || a_productClient != a_refusingClient) return Verdict::kOtherClient;
        if (a_blacked) return Verdict::kBlacked;
        return Verdict::kAdmit;
    }

}  // namespace apmf::productgrant
