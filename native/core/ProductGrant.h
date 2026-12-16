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
// from the next: nothing reads it "not held" once the weapon is destroyed (it leaves the hand outside
// every seat that asks). What bounds it to ONE instance is the sink (review F1 of 91c0e792): every
// conjure of a bound weapon passes the BoundItem path, and a conjure there that is NOT a live claim's
// product erases the grant for (actor, item) (Forget) before anything reads it; a live let-through
// overwrites it. So a later uncontrolled conjure of the same base WEAP (the AI's own cast) is never
// read as the old claim's product. A read that finds the item not held also erases it. Bounded
// (cleared at kMax) and emptied at a load / revert.
// ============================================================================
namespace apmf::productgrant {

    using Form     = std::uint32_t;
    using Handle   = std::uint32_t;   // APMF_API::Handle
    using SourceId = int;             // apmf::sources::SourceId
    inline constexpr SourceId kNoSource = -1;   // apmf::sources::kNoSource (static_assert'd in EquipGate.cpp)

    struct Grant {
        SourceId client     = kNoSource;
        Form     spell      = 0;
        Handle   castHandle = 0;
    };

    class Table {
    public:
        static constexpr std::size_t kMax = 1024;

        void Record(Form a_actor, Form a_item, const Grant& a_g) {
            if (m_map.size() >= kMax && !m_map.contains(Key(a_actor, a_item))) m_map.clear();   // bounded
            m_map[Key(a_actor, a_item)] = a_g;
        }
        // The grant for (actor, item), honoured only while the item is held now; a grant found not held is erased.
        bool Honour(Form a_actor, Form a_item, bool a_heldNow, Grant& a_out) {
            const auto it = m_map.find(Key(a_actor, a_item));
            if (it == m_map.end()) return false;
            if (!a_heldNow) { m_map.erase(it); return false; }
            a_out = it->second;
            return true;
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
