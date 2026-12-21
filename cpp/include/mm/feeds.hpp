#pragma once
#include <string>
#include <vector>
#include "types.hpp"

namespace mm {

// LOBSTER message file: time(sec.ns),type,order_id,size,price(1e-4 $),direction(1 buy,-1 sell)
// types: 1 add, 2 partial cancel, 3 delete, 4 exec visible, 5 exec hidden, 6 cross, 7 halt
std::vector<Event> load_lobster_messages(const std::string& path);

// LOBSTER orderbook file row: ask1_px,ask1_sz,bid1_px,bid1_sz,... (levels=10 for the samples)
struct LobsterRow {
    std::vector<std::pair<Price, Qty>> asks, bids;  // best first; placeholders removed
};
std::vector<LobsterRow> load_lobster_orderbook(const std::string& path, int levels);

// Normalised event CSV (written by scripts/convert_*.py):
//   ts_ns,seq,type,side,price,qty,order_id   with type in A,X,D,E,H,C,S,T,K and side in b/a
std::vector<Event> load_normalised_events(const std::string& path);

// Snapshot CSV: side,price,qty,order_id (order_id 0 for L2)
struct SnapshotEntry { Side side; Price px; Qty qty; uint64_t order_id; };
struct Snapshot { uint64_t seq = 0; std::vector<SnapshotEntry> entries; };
Snapshot load_snapshot(const std::string& path);

}  // namespace mm
