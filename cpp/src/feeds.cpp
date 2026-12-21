#include "mm/feeds.hpp"
#include <charconv>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string_view>

namespace mm {
namespace {

struct Fields {
    std::string_view f[16];
    int n = 0;
};

Fields split(std::string_view line, char sep = ',') {
    Fields out;
    size_t start = 0;
    while (out.n < 16) {
        size_t p = line.find(sep, start);
        if (p == std::string_view::npos) { out.f[out.n++] = line.substr(start); break; }
        out.f[out.n++] = line.substr(start, p - start);
        start = p + 1;
    }
    return out;
}

int64_t to_i64(std::string_view s) {
    int64_t v = 0;
    auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    if (r.ec != std::errc()) throw std::runtime_error("bad integer field: " + std::string(s));
    return v;
}

// "34200.017459617" -> nanoseconds since midnight, exact (no double rounding)
Ts lobster_time_ns(std::string_view s) {
    size_t dot = s.find('.');
    int64_t sec = to_i64(s.substr(0, dot));
    int64_t frac = 0;
    if (dot != std::string_view::npos) {
        std::string_view f = s.substr(dot + 1);
        int digits = 0;
        for (char c : f) { if (digits >= 9) break; frac = frac * 10 + (c - '0'); digits++; }
        while (digits++ < 9) frac *= 10;
    }
    return sec * 1'000'000'000LL + frac;
}

std::ifstream open_or_throw(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open " + path);
    return in;
}

}  // namespace

std::vector<Event> load_lobster_messages(const std::string& path) {
    auto in = open_or_throw(path);
    std::vector<Event> out;
    out.reserve(1 << 18);
    std::string line;
    uint64_t seq = 0;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        Fields f = split(line);
        if (f.n < 6) continue;
        Event e;
        e.ts = lobster_time_ns(f.f[0]);
        e.seq = ++seq;
        int type = (int)to_i64(f.f[1]);
        e.order_id = (uint64_t)to_i64(f.f[2]);
        e.qty = to_i64(f.f[3]);
        e.px = to_i64(f.f[4]);
        e.side = to_i64(f.f[5]) == 1 ? Side::Bid : Side::Ask;
        switch (type) {
        case 1: e.type = EvType::Add; break;
        case 2: e.type = EvType::Reduce; break;
        case 3: e.type = EvType::Delete; break;
        case 4: e.type = EvType::Exec; break;
        case 5: e.type = EvType::ExecHidden; break;
        default: e.type = EvType::Halt; break;  // 6 cross, 7 halt
        }
        out.push_back(e);
    }
    return out;
}

std::vector<LobsterRow> load_lobster_orderbook(const std::string& path, int levels) {
    auto in = open_or_throw(path);
    std::vector<LobsterRow> out;
    out.reserve(1 << 18);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        LobsterRow row;
        size_t start = 0;
        int col = 0;
        int64_t vals[4];
        while (start <= line.size() && col < levels * 4) {
            size_t p = line.find(',', start);
            std::string_view s(line.data() + start, (p == std::string::npos ? line.size() : p) - start);
            vals[col % 4] = to_i64(s);
            if (col % 4 == 3) {
                // ask px, ask sz, bid px, bid sz ; placeholders: ask px 9999999999 / bid px -9999999999, size 0
                if (vals[1] > 0 && vals[0] < 9999999999LL) row.asks.emplace_back(vals[0], vals[1]);
                if (vals[3] > 0 && vals[2] > -9999999999LL) row.bids.emplace_back(vals[2], vals[3]);
            }
            col++;
            if (p == std::string::npos) break;
            start = p + 1;
        }
        out.push_back(std::move(row));
    }
    return out;
}

std::vector<Event> load_normalised_events(const std::string& path) {
    auto in = open_or_throw(path);
    std::vector<Event> out;
    out.reserve(1 << 20);
    std::string line;
    bool header = true;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        if (header) { header = false; if (line.rfind("ts_ns", 0) == 0) continue; }
        Fields f = split(line);
        if (f.n < 7) continue;
        Event e;
        e.ts = to_i64(f.f[0]);
        e.seq = (uint64_t)to_i64(f.f[1]);
        char t = f.f[2].empty() ? 'K' : f.f[2][0];
        switch (t) {
        case 'A': e.type = EvType::Add; break;
        case 'X': e.type = EvType::Reduce; break;
        case 'D': e.type = EvType::Delete; break;
        case 'E': e.type = EvType::Exec; break;
        case 'H': e.type = EvType::ExecHidden; break;
        case 'C': e.type = EvType::Change; break;
        case 'S': e.type = EvType::SetLevel; break;
        case 'T': e.type = EvType::Trade; break;
        default: e.type = EvType::Halt; break;
        }
        e.side = (f.f[3].empty() || f.f[3][0] == 'b') ? Side::Bid : Side::Ask;
        e.px = to_i64(f.f[4]);
        e.qty = to_i64(f.f[5]);
        e.order_id = (uint64_t)to_i64(f.f[6]);
        out.push_back(e);
    }
    return out;
}

Snapshot load_snapshot(const std::string& path) {
    auto in = open_or_throw(path);
    Snapshot snap;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        if (line.rfind("seq,", 0) == 0) { snap.seq = (uint64_t)to_i64(std::string_view(line).substr(4)); continue; }
        if (line.rfind("side", 0) == 0) continue;
        Fields f = split(line);
        if (f.n < 4) continue;
        SnapshotEntry s;
        s.side = f.f[0][0] == 'b' ? Side::Bid : Side::Ask;
        s.px = to_i64(f.f[1]);
        s.qty = to_i64(f.f[2]);
        s.order_id = (uint64_t)to_i64(f.f[3]);
        snap.entries.push_back(s);
    }
    return snap;
}

}  // namespace mm
