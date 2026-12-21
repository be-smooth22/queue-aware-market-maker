#pragma once
#include <cmath>
#include <deque>
#include <optional>
#include <vector>
#include "types.hpp"

namespace mm {

// Fee schedule: fee = notional * bps/1e4 + qty * per_unit (currency). Negative = rebate.
struct Fees {
    double maker_bps = 0, taker_bps = 0;
    double maker_per_unit = 0, taker_per_unit = 0;
};
// Binance spot VIP tiers (maker/taker bps, Dec 2026 public schedule, BNB discount off) and NASDAQ
// add/remove per-share (maker rebate 0.20c, taker fee 0.30c), which is what LOBSTER data is from.
std::optional<Fees> fee_tier(const std::string& name);

struct StrategyConfig {
    double gamma = 300;              // risk aversion, in 1/(fractional return)^2 units
    double microprice_weight = 1.0;  // reservation price centred on mid + w * (microprice - mid)
    double tau_sec = 30;             // horizon used in the AS reservation price and spread
    double sigma_floor_ticks = 0.3;  // per sqrt(second)
    double kappa_floor_ticks = 0.05, kappa_cap_ticks = 20;
    Qty quote_qty = 100;
    Ts decision_interval_ns = 100'000'000;  // also re-decide on every top-of-book change
    int min_requote_ticks = 1;
    int max_half_spread_ticks = 400;
    double spread_mult = 0.5;              // scales the AS optimal spread (1 = textbook)
    double inventory_skew_ticks = 0.0;     // extra linear skew per unit of q (beyond the AS term)
    Ts fill_cooldown_ns = 500'000'000;     // after a maker fill, do not requote that side for this long
    Qty vpin_bucket_qty = 0;               // 0 => session exec volume / 50
    int vpin_window = 50;
    double vpin_widen = 0.6, vpin_pull = 0.85, vpin_widen_mult = 2.0;
    bool vpin_enabled = true;
    Qty max_inventory = 1000;
    double max_drawdown = 0;               // currency; <= 0 => 2% of max_inventory x session start mid
    Ts stale_feed_ns = 10'000'000'000;     // 10 s without exchange events = stale
    Ts cooldown_ns = 60'000'000'000;
    Ts adverse_horizon_ns = 2'000'000'000;
    Ts vol_sample_ns = 1'000'000'000;
    Fees fees;
};

// Online estimators driven by the replay loop.
class Estimators {
public:
    explicit Estimators(const StrategyConfig& c, const FeedMeta& m) : cfg_(c), meta_(m) {}
    void on_mid(Ts ts, double mid_units);                 // every event with a valid mid
    void on_exec(Ts ts, Price px, Qty qty, Side maker_side, double mid_units_before);
    void set_vpin_bucket(Qty q) { bucket_qty_ = q; }
    double sigma2_frac_per_sec(double mid_units) const;    // (fractional return)^2 per second
    double kappa_frac(double mid_units) const;             // 1/fraction
    double kappa_ticks() const { return kappa_ticks_; }
    double sigma_ticks() const;                            // per sqrt(sec)
    double vpin() const { return vpin_; }
    int vpin_buckets() const { return (int)buckets_.size(); }
private:
    void refit_kappa();
    const StrategyConfig& cfg_;
    const FeedMeta& meta_;
    // sigma: EWMA of squared sampled mid changes in ticks
    bool have_sample_ = false; Ts last_sample_ts_ = 0; double last_sample_mid_ = 0; double var_ticks_per_sec_ = 0; int n_samples_ = 0;
    // kappa: counts of executions by distance from mid, in half-tick buckets
    std::vector<double> dist_counts_ = std::vector<double>(80, 0.0); int execs_since_fit_ = 0; double kappa_ticks_ = 1.0;
    // vpin
    Qty bucket_qty_ = 0; Qty cur_buy_ = 0, cur_sell_ = 0; std::deque<std::pair<Qty, Qty>> buckets_; double vpin_ = 0;
};

struct Quote { bool want = false; Price px = 0; };
struct Decision { Quote bid, ask; bool pull_all = false; double half_spread_ticks = 0; double reservation_units = 0; };

// Avellaneda-Stoikov quoting with inventory skew and VPIN gating. Pure function of the inputs.
Decision decide(const StrategyConfig& cfg, const FeedMeta& meta, const Estimators& est,
                Price best_bid, Price best_ask, Qty inventory, Qty bid_qty = 0, Qty ask_qty = 0);

}  // namespace mm
