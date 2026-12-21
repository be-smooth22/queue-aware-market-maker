#pragma once
#include <map>
#include <unordered_map>
#include <functional>
#include <vector>
#include <optional>
#include "types.hpp"

namespace mm {

// Limit order book rebuilt from L3 messages (order ids) or L2 level updates.
// Level.total is the visible quantity at the level. For L3 feeds it is the sum of the known
// orders plus `phantom`: quantity that was resting before the first message of the file
// (LOBSTER gives no opening snapshot, only 10 levels after message 0). Cancels/executions of
// unknown order ids are charged to the phantom part.
struct Order {
    uint64_t id;
    Side side;
    Price px;
    Qty qty;
    uint64_t arrival;  // monotonically increasing arrival index: smaller = earlier in the queue
};

struct Level {
    Qty total = 0;
    Qty phantom = 0;
    std::vector<uint64_t> ids;  // known orders resting here (arrival order)
    int n_orders() const { return (int)ids.size(); }
};

class Book {
public:
    using Bids = std::map<Price, Level, std::greater<Price>>;
    using Asks = std::map<Price, Level, std::less<Price>>;

    explicit Book(bool l3 = true) : l3_(l3) {}

    // Apply a normalised event. Returns false for events that were no-ops (unknown id at an
    // unknown level, halts...).
    bool apply(const Event& e);

    std::optional<Price> best_bid() const { return bids_.empty() ? std::nullopt : std::optional<Price>(bids_.begin()->first); }
    std::optional<Price> best_ask() const { return asks_.empty() ? std::nullopt : std::optional<Price>(asks_.begin()->first); }
    // mid * 2 as an integer (avoids rounding): valid only when both sides exist
    std::optional<Price> mid2() const {
        auto b = best_bid(), a = best_ask();
        if (!b || !a) return std::nullopt;
        return *b + *a;
    }
    Qty level_qty(Side s, Price px) const;
    Qty level_known_qty(Side s, Price px) const;  // total minus phantom
    const Order* find(uint64_t id) const {
        auto it = orders_.find(id);
        return it == orders_.end() ? nullptr : &it->second;
    }
    // (price, qty) for the top k levels, best first
    std::vector<std::pair<Price, Qty>> top(Side s, int k) const;
    uint64_t next_arrival() const { return arrival_; }
    // Seed a level's phantom so that its total equals `qty` (used to initialise from a snapshot)
    void seed_level(Side s, Price px, Qty qty);
    // Seed a known order (Coinbase level-3 snapshot): order ids are exact
    void seed_order(uint64_t id, Side s, Price px, Qty qty);
    // Overwrite a level from an external depth oracle: drops every known order there, sets the
    // quantity as phantom (0 removes the level). Used when a level re-enters a LOBSTER window.
    void force_level(Side s, Price px, Qty qty);
    // Same, but keeps one known order (a fresh add) and makes the rest of the level phantom
    void force_level_keep(Side s, Price px, Qty qty, uint64_t keep_id);
    size_t n_orders() const { return orders_.size(); }
    size_t n_levels(Side s) const { return s == Side::Bid ? bids_.size() : asks_.size(); }
    const Bids& bids() const { return bids_; }
    const Asks& asks() const { return asks_; }
    uint64_t unknown_id_events() const { return unknown_id_events_; }
    bool is_l3() const { return l3_; }

private:
    Level* level(Side s, Price px, bool create);
    void erase_if_empty(Side s, Price px);
    bool l3_;
    Bids bids_;
    Asks asks_;
    std::unordered_map<uint64_t, Order> orders_;
    uint64_t arrival_ = 1;
    uint64_t unknown_id_events_ = 0;
};

}  // namespace mm
