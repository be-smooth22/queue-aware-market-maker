#include <gtest/gtest.h>
#include "mm/strategy.hpp"
using namespace mm;

TEST(Strategy, FeeTiers) {
    EXPECT_DOUBLE_EQ(fee_tier("VIP0")->maker_bps, 10.0);
    EXPECT_DOUBLE_EQ(fee_tier("VIP9")->taker_bps, 2.4);
    EXPECT_LT(fee_tier("NASDAQ")->maker_per_unit, 0);  // rebate
    EXPECT_FALSE(fee_tier("nope").has_value());
}

TEST(Strategy, InventorySkewsQuotesDown) {
    StrategyConfig cfg; FeedMeta meta{"t", 10000, 1, 100, true};
    cfg.quote_qty = 100;
    Estimators est(cfg, meta);
    Decision flat = decide(cfg, meta, est, 2238000, 2238200, 0);
    Decision longq = decide(cfg, meta, est, 2238000, 2238200, 500);
    Decision shortq = decide(cfg, meta, est, 2238000, 2238200, -500);
    EXPECT_TRUE(flat.bid.want && flat.ask.want);
    EXPECT_LT(flat.bid.px, flat.ask.px);
    EXPECT_LE(longq.bid.px, flat.bid.px);
    EXPECT_LE(longq.ask.px, flat.ask.px);
    EXPECT_GE(shortq.bid.px, flat.bid.px);
    EXPECT_GE(shortq.ask.px, flat.ask.px);
    // quotes are on the tick grid and never cross the book
    EXPECT_EQ(flat.bid.px % 100, 0);
    EXPECT_LT(flat.bid.px, 2238200);
    EXPECT_GT(flat.ask.px, 2238000);
    // at the inventory limit we stop adding on that side
    Decision capped = decide(cfg, meta, est, 2238000, 2238200, cfg.max_inventory);
    EXPECT_FALSE(capped.bid.want);
    EXPECT_TRUE(capped.ask.want);
}

TEST(Strategy, VpinGatesQuotes) {
    StrategyConfig cfg; FeedMeta meta{"t", 10000, 1, 100, true};
    Estimators est(cfg, meta);
    est.set_vpin_bucket(100);
    // 50 buckets of pure buying -> VPIN = 1
    for (int i = 0; i < 60; i++) est.on_exec(0, 2238200, 100, Side::Ask, 2238100);
    EXPECT_NEAR(est.vpin(), 1.0, 1e-9);
    Decision d = decide(cfg, meta, est, 2238000, 2238200, 0);
    EXPECT_TRUE(d.pull_all);
    // balanced flow -> VPIN ~ 0 -> normal quoting
    Estimators est2(cfg, meta);
    est2.set_vpin_bucket(100);
    for (int i = 0; i < 60; i++) { est2.on_exec(0, 2238200, 50, Side::Ask, 2238100); est2.on_exec(0, 2238000, 50, Side::Bid, 2238100); }
    EXPECT_NEAR(est2.vpin(), 0.0, 1e-9);
    Decision d2 = decide(cfg, meta, est2, 2238000, 2238200, 0);
    EXPECT_FALSE(d2.pull_all);
    // widened spread between the two thresholds
    Estimators est3(cfg, meta);
    est3.set_vpin_bucket(100);
    for (int i = 0; i < 60; i++) { est3.on_exec(0, 2238200, 80, Side::Ask, 2238100); est3.on_exec(0, 2238000, 20, Side::Bid, 2238100); }
    EXPECT_NEAR(est3.vpin(), 0.6, 1e-9);
    Decision d3 = decide(cfg, meta, est3, 2238000, 2238200, 0);
    EXPECT_GT(d3.half_spread_ticks, d2.half_spread_ticks);
}

TEST(Strategy, SigmaAndKappaEstimators) {
    StrategyConfig cfg; FeedMeta meta{"t", 10000, 1, 100, true};
    Estimators est(cfg, meta);
    // mid random-walk of +-1 tick per second -> sigma ~ 1 tick/sqrt(s)
    double mid = 2238100;
    for (int i = 0; i < 2000; i++) { est.on_mid((Ts)i * 1'000'000'000LL, mid); mid += (i % 2 ? 100 : -100); }
    EXPECT_NEAR(est.sigma_ticks(), 1.0, 0.05);
    // executions whose distance from mid decays like exp(-1.0 * ticks) -> kappa ~ 1
    for (int d = 0; d < 10; d++) { int n = (int)(1000 * std::exp(-1.0 * (d + 0.5))); for (int k = 0; k < n; k++) est.on_exec(0, 2238100 + 100 * d + 50, 1, Side::Ask, 2238100); }
    EXPECT_NEAR(est.kappa_ticks(), 1.0, 0.15);
}
