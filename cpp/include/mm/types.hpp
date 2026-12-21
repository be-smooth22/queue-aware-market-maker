#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace mm {

using Ts = int64_t;      // nanoseconds (exchange clock, since midnight or epoch; only differences matter)
using Price = int64_t;   // integer price units (1 unit = 1/price_scale of currency); tick = tick_units
using Qty = int64_t;     // integer quantity units (1 unit = 1/qty_scale of the asset)

enum class Side : uint8_t { Bid = 0, Ask = 1 };
inline Side other(Side s) { return s == Side::Bid ? Side::Ask : Side::Bid; }
inline const char* side_name(Side s) { return s == Side::Bid ? "bid" : "ask"; }

// Normalised market event. L3 feeds (LOBSTER, Coinbase `full`) use Add/Reduce/Delete/Exec/Change by
// order id; L2 feeds (Binance depth diffs) use SetLevel + Trade.
enum class EvType : uint8_t {
    Add,        // new resting order (order_id, side, px, qty)
    Reduce,     // partial cancel: qty is the amount removed (order_id)
    Delete,     // full cancel (order_id); qty may be 0 or the remaining size
    Exec,       // execution against resting order (order_id, side = maker side, px, qty)
    ExecHidden, // execution against a hidden order: no book change (side = maker side)
    Change,     // order size set to qty (order_id)
    SetLevel,   // L2: absolute qty at (side, px); 0 removes the level
    Trade,      // L2: a trade of qty at px, side = maker side
    Halt,       // trading halt / cross / other: no book change
};

struct Event {
    Ts ts = 0;
    uint64_t seq = 0;
    EvType type = EvType::Halt;
    Side side = Side::Bid;
    Price px = 0;
    Qty qty = 0;
    uint64_t order_id = 0;
};

struct FeedMeta {
    std::string name;
    double price_scale = 1;   // price units per 1.0 currency
    double qty_scale = 1;     // qty units per 1.0 asset
    Price tick_units = 1;     // one tick in price units
    bool l3 = true;
};

struct Fill {
    Ts ts;
    Side side;      // side of OUR order
    Price px;
    Qty qty;
    Price mid_at;   // mid (x2, see Book::mid2) at fill
    bool maker;
    Price mid_after = 0;  // mid x2 after the adverse-selection horizon (filled in later)
    bool mid_after_set = false;
};

}  // namespace mm
