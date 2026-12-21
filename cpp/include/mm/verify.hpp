#pragma once
#include <string>
#include <set>
#include <vector>
#include "book.hpp"
#include "feeds.hpp"

namespace mm {

// Replays a LOBSTER message file and compares the rebuilt book against the orderbook file after
// every message. LOBSTER level-k files only carry messages that touch the top k levels, so a level
// that leaves the window is unknown until it re-enters: "windowed" mode resyncs such levels from the
// orderbook row (counted in `resyncs`) and flags any divergence on a level that stayed visible.
// "strict" counts rows that match with no resync at all.
struct LobsterVerification {
    int64_t rows = 0, levels = 10;
    int64_t strict_all_match = 0, strict_l1_match = 0;
    int64_t windowed_all_match = 0, windowed_l1_match = 0, windowed_mismatch_rows = 0;
    int64_t resyncs = 0, unknown_id_events = 0, first_windowed_mismatch = -1;
    double seconds = 0;
    std::vector<double> per_level_windowed_rate;
};

// Depth-window oracle for LOBSTER level-k data: after each message, levels that were outside the
// visible window on the previous row are taken from the orderbook row; levels that stayed visible
// must agree with the rebuilt book (counted as mismatches otherwise).
class WindowResync {
public:
    explicit WindowResync(int levels) : levels_(levels) {}
    // Returns true when every visible level agreed (no resync needed on a known level).
    bool step(Book& book, const LobsterRow& row, const Event& msg, bool& strict_ok, std::vector<bool>* level_ok);
    int64_t resyncs() const { return resyncs_; }
private:
    int levels_;
    int64_t resyncs_ = 0;
    std::set<Price> prev_asks_, prev_bids_;
};

LobsterVerification verify_lobster(const std::string& message_csv, const std::string& orderbook_csv, int levels);

}  // namespace mm
