#include "mm/strategy.hpp"
#include <algorithm>
#include <string>

namespace mm {

std::optional<Fees> fee_tier(const std::string& name) {
    // Binance spot schedule (maker, taker) in bps, regular (non-BNB) rates.
    static const std::pair<const char*, std::pair<double, double>> binance[] = {
        {"VIP0", {10.0, 10.0}}, {"VIP1", {9.0, 10.0}}, {"VIP2", {8.0, 10.0}}, {"VIP3", {4.2, 6.0}},
        {"VIP4", {4.2, 5.4}},   {"VIP5", {3.6, 4.8}},  {"VIP6", {3.0, 4.2}},  {"VIP7", {2.4, 3.6}},
        {"VIP8", {1.8, 3.0}},   {"VIP9", {1.2, 2.4}},
    };
    for (auto& [n, f] : binance) if (name == n) return Fees{f.first, f.second, 0, 0};
    if (name == "NASDAQ") return Fees{0, 0, -0.0020, 0.0030};
    if (name == "COINBASE") return Fees{40.0, 60.0, 0, 0};  // Coinbase Exchange level 1 (<$10k 30d volume)
    if (name == "ZERO") return Fees{};
    return std::nullopt;
}

void Estimators::on_mid(Ts ts, double mid_units) {
    if (!have_sample_) { have_sample_ = true; last_sample_ts_ = ts; last_sample_mid_ = mid_units; return; }
    if (ts - last_sample_ts_ < cfg_.vol_sample_ns) return;
    double dt_sec = (double)(ts - last_sample_ts_) / 1e9;
    double r_ticks = (mid_units - last_sample_mid_) / (double)meta_.tick_units;
    double v = r_ticks * r_ticks / dt_sec;
    const double alpha = 0.05;
    var_ticks_per_sec_ = n_samples_ == 0 ? v : alpha * v + (1 - alpha) * var_ticks_per_sec_;
    n_samples_++;
    last_sample_ts_ = ts;
    last_sample_mid_ = mid_units;
}

double Estimators::sigma_ticks() const {
    return std::max(std::sqrt(std::max(var_ticks_per_sec_, 0.0)), cfg_.sigma_floor_ticks);
}

double Estimators::sigma2_frac_per_sec(double mid_units) const {
    double s = sigma_ticks() * (double)meta_.tick_units / mid_units;
    return s * s;
}

void Estimators::on_exec(Ts, Price px, Qty qty, Side maker_side, double mid_units_before) {
    // kappa: distance of the executed (resting) price from the pre-trade mid, half-tick buckets
    double d_ticks = std::fabs((double)px - mid_units_before) / (double)meta_.tick_units;
    int b = (int)std::floor(d_ticks * 2.0);
    if (b >= 0 && b < (int)dist_counts_.size()) dist_counts_[b] += 1.0;
    if (++execs_since_fit_ >= 500) { execs_since_fit_ = 0; refit_kappa(); }
    // vpin: the aggressor is the opposite of the maker side
    if (bucket_qty_ <= 0) return;
    Qty rem = qty;
    while (rem > 0) {
        Qty room = bucket_qty_ - (cur_buy_ + cur_sell_);
        Qty take = std::min(rem, room);
        if (maker_side == Side::Ask) cur_buy_ += take; else cur_sell_ += take;
        rem -= take;
        if (cur_buy_ + cur_sell_ >= bucket_qty_) {
            buckets_.emplace_back(cur_buy_, cur_sell_);
            cur_buy_ = cur_sell_ = 0;
            while ((int)buckets_.size() > cfg_.vpin_window) buckets_.pop_front();
            double s = 0;
            for (auto& [b2, s2] : buckets_) s += std::fabs((double)b2 - (double)s2);
            vpin_ = s / ((double)buckets_.size() * (double)bucket_qty_);
        }
    }
}

void Estimators::refit_kappa() {
    // least squares of ln(count) on distance (ticks); kappa = -slope
    double sx = 0, sy = 0, sxx = 0, sxy = 0; int n = 0;
    for (size_t i = 0; i < dist_counts_.size(); i++) {
        if (dist_counts_[i] < 1) continue;
        double x = (double)i / 2.0 + 0.25, y = std::log(dist_counts_[i]);
        sx += x; sy += y; sxx += x * x; sxy += x * y; n++;
    }
    if (n < 3) return;
    double denom = n * sxx - sx * sx;
    if (std::fabs(denom) < 1e-12) return;
    double slope = (n * sxy - sx * sy) / denom;
    kappa_ticks_ = std::clamp(-slope, cfg_.kappa_floor_ticks, cfg_.kappa_cap_ticks);
    for (auto& c : dist_counts_) c *= 0.5;  // forget slowly
}

double Estimators::kappa_frac(double mid_units) const {
    return kappa_ticks_ * mid_units / (double)meta_.tick_units;
}

Decision decide(const StrategyConfig& cfg, const FeedMeta& meta, const Estimators& est,
                Price best_bid, Price best_ask, Qty inventory, Qty bid_qty, Qty ask_qty) {
    Decision d;
    double mid = 0.5 * ((double)best_bid + (double)best_ask);
    // microprice: queue-imbalance-weighted mid, a short-horizon predictor of the next mid move
    double centre = mid;
    if (bid_qty > 0 && ask_qty > 0) {
        double micro = ((double)best_bid * (double)ask_qty + (double)best_ask * (double)bid_qty) / (double)(bid_qty + ask_qty);
        centre = mid + cfg.microprice_weight * (micro - mid);
    }
    double tick = (double)meta.tick_units;
    double q = (double)inventory / (double)cfg.quote_qty;
    double sigma2 = est.sigma2_frac_per_sec(mid);
    double kappa = est.kappa_frac(mid);
    double g = cfg.gamma;
    double risk = g * sigma2 * cfg.tau_sec;                       // fraction
    double reservation_frac = -q * risk;                          // relative to mid
    double spread_frac = risk + (2.0 / g) * std::log(1.0 + g / kappa);
    double half_ticks = 0.5 * spread_frac * mid / tick * cfg.spread_mult;
    double skew_ticks = -q * cfg.inventory_skew_ticks;
    double vpin = est.vpin();
    if (cfg.vpin_enabled && vpin > cfg.vpin_pull) { d.pull_all = true; return d; }
    if (cfg.vpin_enabled && vpin > cfg.vpin_widen)
        half_ticks *= 1.0 + cfg.vpin_widen_mult * (vpin - cfg.vpin_widen) / std::max(1e-9, 1.0 - cfg.vpin_widen);
    half_ticks = std::clamp(half_ticks, 0.5, (double)cfg.max_half_spread_ticks);
    double r_ticks = (centre + reservation_frac * mid) / tick + skew_ticks;
    d.half_spread_ticks = half_ticks;
    d.reservation_units = r_ticks * tick;
    Price bid = (Price)std::floor(r_ticks - half_ticks) * meta.tick_units;
    Price ask = (Price)std::ceil(r_ticks + half_ticks) * meta.tick_units;
    // never cross the book as seen now (the latency replay decides whether it crosses later)
    bid = std::min(bid, best_ask - meta.tick_units);
    ask = std::max(ask, best_bid + meta.tick_units);
    if (ask <= bid) ask = bid + meta.tick_units;
    d.bid = {inventory < cfg.max_inventory, bid};
    d.ask = {inventory > -cfg.max_inventory, ask};
    return d;
}

}  // namespace mm
