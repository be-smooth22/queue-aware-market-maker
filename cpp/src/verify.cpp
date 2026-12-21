#include "mm/verify.hpp"
#include <chrono>
#include <set>
#include "mm/book.hpp"

namespace mm {

namespace {
template <class Top>
void compare_side(Book& book, Side side, const std::vector<std::pair<Price, Qty>>& file, const Top& ours_before,
                  const std::set<Price>& prev_visible, Price msg_px, bool msg_is_add_here, uint64_t msg_id,
                  std::vector<bool>& level_ok, int64_t& resyncs, bool& strict_ok, int levels) {
    auto better_or_equal = [&](Price a, Price b) { return side == Side::Bid ? a >= b : a <= b; };
    // levels in the file row
    for (size_t l = 0; l < file.size(); l++) {
        auto [px, q] = file[l];
        Qty ours = book.level_qty(side, px);
        if (prev_visible.count(px)) { if (ours != q) { strict_ok = false; level_ok[l] = false; } continue; }
        // level (re-)entered the window: its composition is unknown (adds/cancels outside the
        // window are not in a level-k file), so it becomes phantom depth with the file quantity;
        // when this message is an Add here, that fresh order is the only thing we know exactly
        bool fresh_add = msg_is_add_here && px == msg_px;
        Qty known_qty = book.level_known_qty(side, px);
        bool clean = fresh_add ? (ours == q && known_qty == (book.find(msg_id) ? book.find(msg_id)->qty : 0)) : (ours == q && known_qty == 0);
        if (!clean) {
            strict_ok = false; resyncs++;
            if (fresh_add) book.force_level_keep(side, px, q, msg_id); else book.force_level(side, px, q);
            if (book.level_qty(side, px) != q) level_ok[l] = false;
        }
    }
    // our levels inside the window that the file does not show
    if (file.empty()) return;
    Price boundary = file.back().first;
    std::set<Price> file_px;
    for (auto& [px, q] : file) file_px.insert(px);
    for (auto& [px, q] : ours_before) {
        if (!better_or_equal(px, boundary) || file_px.count(px)) continue;
        strict_ok = false;
        bool known = prev_visible.count(px) || (msg_is_add_here && px == msg_px);
        if (known) { level_ok[std::min<int>(levels - 1, (int)file.size())] = false; continue; }
        book.force_level(side, px, 0);  // cancelled while outside the window: not in the file
        resyncs++;
    }
}
}  // namespace

bool WindowResync::step(Book& book, const LobsterRow& row, const Event& m, bool& strict_ok, std::vector<bool>* level_ok_out) {
    auto ta = book.top(Side::Ask, levels_), tb = book.top(Side::Bid, levels_);
    strict_ok = true;
    std::vector<bool> ok(levels_, true);
    // only an Add creates knowledge about a level that was outside the window; a cancel/execution
    // at such a level may refer to an order whose add was never in the level-k file
    bool is_add = m.type == EvType::Add;
    compare_side(book, Side::Ask, row.asks, ta, prev_asks_, m.px, is_add && m.side == Side::Ask, m.order_id, ok, resyncs_, strict_ok, levels_);
    compare_side(book, Side::Bid, row.bids, tb, prev_bids_, m.px, is_add && m.side == Side::Bid, m.order_id, ok, resyncs_, strict_ok, levels_);
    prev_asks_.clear(); prev_bids_.clear();
    for (auto& [px, q] : row.asks) prev_asks_.insert(px);
    for (auto& [px, q] : row.bids) prev_bids_.insert(px);
    bool all = true;
    for (bool b : ok) all = all && b;
    if (level_ok_out) *level_ok_out = ok;
    return all;
}

LobsterVerification verify_lobster(const std::string& message_csv, const std::string& orderbook_csv, int levels) {
    LobsterVerification v;
    v.levels = levels;
    auto msgs = load_lobster_messages(message_csv);
    auto rows = load_lobster_orderbook(orderbook_csv, levels);
    size_t n = std::min(msgs.size(), rows.size());
    v.rows = (int64_t)n;
    Book book(true);
    WindowResync win(levels);
    std::vector<int64_t> level_match(levels, 0);
    auto t0 = std::chrono::steady_clock::now();
    for (size_t i = 0; i < n; i++) {
        const Event& m = msgs[i];
        book.apply(m);
        if (i == 0) {
            for (auto& [px, q] : rows[0].asks) book.seed_level(Side::Ask, px, q);
            for (auto& [px, q] : rows[0].bids) book.seed_level(Side::Bid, px, q);
        }
        auto ta = book.top(Side::Ask, 1), tb = book.top(Side::Bid, 1);
        bool l1_strict = !rows[i].asks.empty() && !rows[i].bids.empty() && !ta.empty() && !tb.empty() && ta[0] == rows[i].asks[0] && tb[0] == rows[i].bids[0];
        if (l1_strict) v.strict_l1_match++;
        bool strict_ok = true;
        std::vector<bool> ok;
        bool all = win.step(book, rows[i], m, strict_ok, &ok);
        if (strict_ok) v.strict_all_match++;
        for (int l = 0; l < levels; l++) if (ok[l]) level_match[l]++;
        if (ok[0]) v.windowed_l1_match++;
        if (all) v.windowed_all_match++;
        else { v.windowed_mismatch_rows++; if (v.first_windowed_mismatch < 0) v.first_windowed_mismatch = (int64_t)i; }
    }
    v.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    v.resyncs = win.resyncs();
    v.unknown_id_events = (int64_t)book.unknown_id_events();
    for (int l = 0; l < levels; l++) v.per_level_windowed_rate.push_back((double)level_match[l] / (double)n);
    return v;
}

}  // namespace mm
