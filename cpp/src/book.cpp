#include "mm/book.hpp"
#include <algorithm>

namespace mm {

Level* Book::level(Side s, Price px, bool create) {
    if (s == Side::Bid) {
        auto it = bids_.find(px);
        if (it == bids_.end()) {
            if (!create) return nullptr;
            it = bids_.emplace(px, Level{}).first;
        }
        return &it->second;
    }
    auto it = asks_.find(px);
    if (it == asks_.end()) {
        if (!create) return nullptr;
        it = asks_.emplace(px, Level{}).first;
    }
    return &it->second;
}

void Book::erase_if_empty(Side s, Price px) {
    if (s == Side::Bid) {
        auto it = bids_.find(px);
        if (it != bids_.end() && it->second.total <= 0 && it->second.ids.empty()) bids_.erase(it);
    } else {
        auto it = asks_.find(px);
        if (it != asks_.end() && it->second.total <= 0 && it->second.ids.empty()) asks_.erase(it);
    }
}

Qty Book::level_qty(Side s, Price px) const {
    if (s == Side::Bid) {
        auto it = bids_.find(px);
        return it == bids_.end() ? 0 : it->second.total;
    }
    auto it = asks_.find(px);
    return it == asks_.end() ? 0 : it->second.total;
}

Qty Book::level_known_qty(Side s, Price px) const {
    if (s == Side::Bid) { auto it = bids_.find(px); return it == bids_.end() ? 0 : it->second.total - it->second.phantom; }
    auto it = asks_.find(px);
    return it == asks_.end() ? 0 : it->second.total - it->second.phantom;
}

std::vector<std::pair<Price, Qty>> Book::top(Side s, int k) const {
    std::vector<std::pair<Price, Qty>> out;
    if (s == Side::Bid) {
        for (auto& [px, lv] : bids_) { if ((int)out.size() >= k) break; out.emplace_back(px, lv.total); }
    } else {
        for (auto& [px, lv] : asks_) { if ((int)out.size() >= k) break; out.emplace_back(px, lv.total); }
    }
    return out;
}

void Book::seed_level(Side s, Price px, Qty qty) {
    Level* lv = level(s, px, true);
    Qty known = lv->total - lv->phantom;
    lv->phantom = std::max<Qty>(0, qty - known);
    lv->total = known + lv->phantom;
    erase_if_empty(s, px);
}

void Book::seed_order(uint64_t id, Side s, Price px, Qty qty) {
    Event e{0, 0, EvType::Add, s, px, qty, id};
    apply(e);
}

void Book::force_level(Side s, Price px, Qty qty) {
    Level* lv = level(s, px, qty > 0);
    if (!lv) return;
    for (uint64_t id : lv->ids) orders_.erase(id);
    lv->ids.clear();
    lv->total = qty;
    lv->phantom = qty;
    erase_if_empty(s, px);
}

void Book::force_level_keep(Side s, Price px, Qty qty, uint64_t keep_id) {
    Level* lv = level(s, px, qty > 0);
    if (!lv) return;
    Qty kept = 0;
    std::vector<uint64_t> keep;
    for (uint64_t id : lv->ids) {
        if (id == keep_id) { keep.push_back(id); kept = orders_[id].qty; } else orders_.erase(id);
    }
    lv->ids = keep;
    lv->phantom = std::max<Qty>(0, qty - kept);
    lv->total = kept + lv->phantom;
    erase_if_empty(s, px);
}

static void drop_id(Level& lv, uint64_t id) {
    for (size_t i = 0; i < lv.ids.size(); i++) if (lv.ids[i] == id) { lv.ids.erase(lv.ids.begin() + (long)i); return; }
}

bool Book::apply(const Event& e) {
    switch (e.type) {
    case EvType::Add: {
        if (e.qty <= 0) return false;
        if (l3_ && e.order_id != 0) {
            auto [it, inserted] = orders_.try_emplace(e.order_id, Order{e.order_id, e.side, e.px, e.qty, arrival_++});
            if (!inserted) return false;  // duplicate id: ignore
            Level* lv = level(e.side, e.px, true);
            lv->total += e.qty;
            lv->ids.push_back(e.order_id);
        } else {
            Level* lv = level(e.side, e.px, true);
            lv->total += e.qty;
            lv->phantom += e.qty;
        }
        return true;
    }
    case EvType::Reduce:
    case EvType::Delete:
    case EvType::Exec: {
        auto it = orders_.find(e.order_id);
        if (it != orders_.end()) {
            Order& o = it->second;
            Level* lv = level(o.side, o.px, false);
            Qty rem = (e.type == EvType::Delete) ? o.qty : std::min(e.qty, o.qty);
            o.qty -= rem;
            if (lv) lv->total -= rem;
            if (o.qty <= 0 || e.type == EvType::Delete) {
                if (lv) drop_id(*lv, o.id);
                Side s = o.side; Price px = o.px;
                orders_.erase(it);
                erase_if_empty(s, px);
            }
            return true;
        }
        // unknown id: pre-session order, charge the phantom part of the level (if we have it)
        unknown_id_events_++;
        Level* lv = level(e.side, e.px, false);
        if (!lv) return false;
        Qty rem = std::min(e.qty, lv->phantom);
        lv->phantom -= rem;
        lv->total -= rem;
        erase_if_empty(e.side, e.px);
        return rem > 0;
    }
    case EvType::Change: {
        auto it = orders_.find(e.order_id);
        if (it == orders_.end()) return false;
        Order& o = it->second;
        Level* lv = level(o.side, o.px, true);
        lv->total += e.qty - o.qty;
        o.qty = e.qty;
        if (o.qty <= 0) {
            drop_id(*lv, o.id);
            Side s = o.side; Price px = o.px;
            orders_.erase(it);
            erase_if_empty(s, px);
        }
        return true;
    }
    case EvType::SetLevel: {
        if (e.qty <= 0) {
            if (e.side == Side::Bid) bids_.erase(e.px); else asks_.erase(e.px);
            return true;
        }
        Level* lv = level(e.side, e.px, true);
        lv->total = e.qty;
        lv->phantom = e.qty;
        return true;
    }
    case EvType::ExecHidden:
    case EvType::Trade:
    case EvType::Halt:
        return false;
    }
    return false;
}

}  // namespace mm
