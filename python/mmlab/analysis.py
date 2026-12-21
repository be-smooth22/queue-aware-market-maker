"""Aggregate latency sweeps: PnL vs latency, latency cost, knee, fill probability vs queue-ahead,
PnL attribution, kill-switch counts. Writes results/*.png and results/summary.json.

usage: python -m mmlab.analysis [results_dir]
"""
import glob
import json
import os
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
import pandas as pd

FEEDS = {  # file prefix -> (label, timestamp resolution that the feed can resolve)
    "lobster_AMZN": ("LOBSTER AMZN 2012-06-21 (L3, ns)", 1e-9),
    "lobster_MSFT": ("LOBSTER MSFT 2012-06-21 (L3, ns)", 1e-9),
    "bitstamp_BTCUSD": ("Bitstamp BTC-USD live L3 (ms)", 1e-3),
    "binance_BTCUSDT": ("Binance BTCUSDT live L2 diff+trades (100 ms)", 1e-1),
}


def load(results_dir):
    frames, fps = [], []
    for prefix, (label, res) in FEEDS.items():
        p = os.path.join(results_dir, "sweeps", f"{prefix}_summary.csv")
        if not os.path.exists(p):
            continue
        d = pd.read_csv(p)
        d["feed"] = prefix
        d["label"] = label
        d["ts_resolution_sec"] = res
        frames.append(d)
        f = pd.read_csv(os.path.join(results_dir, "sweeps", f"{prefix}_fillprob.csv"))
        f["feed"] = prefix
        fps.append(f)
    return pd.concat(frames, ignore_index=True), pd.concat(fps, ignore_index=True)


def knee(lat, cost, frac=0.5):
    """Smallest latency where the latency cost first reaches `frac` of its value at the slowest
    point (linear interpolation in log-latency)."""
    lat, cost = np.asarray(lat, float), np.asarray(cost, float)
    target = frac * cost[-1]
    if cost[-1] <= 0:
        return None
    for i in range(1, len(lat)):
        if cost[i] >= target:
            if cost[i] == cost[i - 1]:
                return float(lat[i])
            t = (target - cost[i - 1]) / (cost[i] - cost[i - 1])
            return float(np.exp(np.log(lat[i - 1]) + t * (np.log(lat[i]) - np.log(lat[i - 1]))))
    return float(lat[-1])


def main(results_dir="results"):
    summary, fp = load(results_dir)
    lats = sorted(summary.latency_us.unique())
    base = summary[summary.latency_us == lats[0]].set_index(["feed", "session"])
    out = {"latencies_us": lats, "sessions": {}, "feeds": {}, "pooled": {}}

    # paired latency cost per session: pnl(10us) - pnl(L)
    summary = summary.join(base[["pnl", "spread_capture"]].rename(columns={"pnl": "pnl_base", "spread_capture": "spread_base"}), on=["feed", "session"])
    summary["latency_cost"] = summary.pnl_base - summary.pnl
    summary["taker_share"] = summary.taker_fills / summary.fills.clip(lower=1)

    # per-feed aggregates
    fig, axes = plt.subplots(1, 3, figsize=(16, 4.6))
    for feed, g in summary.groupby("feed"):
        agg = g.groupby("latency_us").agg(pnl=("pnl", "sum"), cost=("latency_cost", "sum"), spread=("spread_base", "sum"),
                                          taker=("taker_fills", "sum"), fills=("fills", "sum"), sessions=("session", "nunique")).reset_index()
        n_sessions = int(agg.sessions.iloc[0])
        cost_pct = 100 * agg.cost / agg.spread.replace(0, np.nan)
        label = FEEDS[feed][0]
        axes[0].plot(agg.latency_us, agg.pnl, marker="o", label=f"{label}, n={n_sessions}")
        axes[1].plot(agg.latency_us, cost_pct, marker="o", label=label)
        axes[2].plot(agg.latency_us, 100 * agg.taker / agg.fills.clip(lower=1), marker="o", label=label)
        out["feeds"][feed] = {
            "label": label, "sessions": n_sessions,
            "pnl_by_latency": dict(zip(agg.latency_us, agg.pnl.round(2))),
            "latency_cost_by_latency": dict(zip(agg.latency_us, agg.cost.round(2))),
            "latency_cost_pct_of_spread_capture": dict(zip(agg.latency_us, cost_pct.round(1))),
            "taker_fill_share_pct": dict(zip(agg.latency_us, (100 * agg.taker / agg.fills.clip(lower=1)).round(2))),
            "knee_us_50pct_of_5ms_cost": knee(agg.latency_us, agg.cost.values),
            "pnl_10us": float(agg.pnl.iloc[0]), "pnl_5ms": float(agg.pnl.iloc[-1]),
            "spread_capture_10us": float(agg.spread.iloc[0]),
            "fills_10us": int(agg.fills.iloc[0]),
            "timestamp_resolution_sec": FEEDS[feed][1],
        }
    axes[0].set_xscale("log"); axes[0].set_xlabel("one-way strategy latency (us)"); axes[0].set_ylabel("PnL over all sessions (USD)"); axes[0].set_title("PnL vs latency"); axes[0].axhline(0, color="k", lw=0.5); axes[0].legend(fontsize=7)
    axes[1].set_xscale("log"); axes[1].set_xlabel("latency (us)"); axes[1].set_ylabel("latency cost, % of 10us spread capture"); axes[1].set_title("Latency cost = PnL(10us) - PnL(L)"); axes[1].axhline(0, color="k", lw=0.5)
    axes[2].set_xscale("log"); axes[2].set_xlabel("latency (us)"); axes[2].set_ylabel("stale quotes crossed (taker fills, % of fills)"); axes[2].set_title("Stale-quote crossing rate")
    fig.tight_layout(); fig.savefig(os.path.join(results_dir, "pnl_vs_latency.png"), dpi=130); plt.close(fig)

    # pooled over the ns-resolution feeds (LOBSTER): these are the only ones that resolve < 1 ms
    ns = summary[summary.ts_resolution_sec <= 1e-8]
    agg = ns.groupby("latency_us").agg(pnl=("pnl", "sum"), cost=("latency_cost", "sum"), spread=("spread_base", "sum"), taker=("taker_fills", "sum"), fills=("fills", "sum")).reset_index()
    per_session = ns.pivot_table(index=["feed", "session"], columns="latency_us", values="latency_cost")
    boot = []
    rng = np.random.default_rng(7)
    for _ in range(2000):
        idx = rng.integers(0, len(per_session), len(per_session))
        c = per_session.iloc[idx].sum().values
        boot.append(knee(agg.latency_us, c) or np.nan)
    boot = np.array(boot, float)
    out["pooled"] = {
        "feeds": sorted(ns.feed.unique().tolist()), "sessions": int(len(per_session)),
        "pnl_by_latency": dict(zip(agg.latency_us, agg.pnl.round(2))),
        "latency_cost_by_latency": dict(zip(agg.latency_us, agg.cost.round(2))),
        "latency_cost_pct_of_spread_capture": dict(zip(agg.latency_us, (100 * agg.cost / agg.spread).round(1))),
        "pnl_10us": float(agg.pnl.iloc[0]), "pnl_5ms": float(agg.pnl.iloc[-1]), "spread_capture_10us": float(agg.spread.iloc[0]),
        "latency_cost_5ms": float(agg.cost.iloc[-1]),
        "latency_cost_5ms_pct_of_spread_capture": float(100 * agg.cost.iloc[-1] / agg.spread.iloc[0]),
        "knee_us_50pct_of_5ms_cost": knee(agg.latency_us, agg.cost.values),
        "knee_bootstrap_median_us": float(np.nanmedian(boot)), "knee_bootstrap_p10_us": float(np.nanpercentile(boot, 10)), "knee_bootstrap_p90_us": float(np.nanpercentile(boot, 90)),
        "sessions_with_lower_pnl_at_5ms": int((per_session[lats[-1]] > 0).sum()),
        "taker_share_pct_10us": float(100 * agg.taker.iloc[0] / agg.fills.iloc[0]), "taker_share_pct_5ms": float(100 * agg.taker.iloc[-1] / agg.fills.iloc[-1]),
    }

    # attribution at 10us per session
    b = summary[summary.latency_us == lats[0]].copy()
    cols = ["spread_capture", "adverse_selection", "inventory_cost", "fees"]
    fig, ax = plt.subplots(figsize=(14, 4.8))
    x = np.arange(len(b)); bottom_pos = np.zeros(len(b)); bottom_neg = np.zeros(len(b))
    for c, col in zip(cols, ["#2a9d8f", "#e76f51", "#8d99ae", "#f4a261"]):
        v = b[c].values
        pos = np.where(v > 0, v, 0); neg = np.where(v < 0, v, 0)
        ax.bar(x, pos, bottom=bottom_pos, color=col, label=c); ax.bar(x, neg, bottom=bottom_neg, color=col)
        bottom_pos += pos; bottom_neg += neg
    ax.plot(x, b.pnl.values, "k_", markersize=14, label="net PnL")
    ax.set_xticks(x); ax.set_xticklabels(b.session, rotation=60, ha="right", fontsize=7); ax.set_ylabel("USD"); ax.set_title("PnL attribution per session at 10 us latency"); ax.legend(fontsize=8); ax.axhline(0, color="k", lw=0.5)
    fig.tight_layout(); fig.savefig(os.path.join(results_dir, "pnl_attribution.png"), dpi=130); plt.close(fig)
    out["sessions"] = {f"{r.feed}/{r.session}": {c: round(float(r[c]), 2) for c in ["pnl"] + cols} | {"fills": int(r.fills), "kills": int(r.kills), "kills_inventory": int(r.kills_inventory), "kills_drawdown": int(r.kills_drawdown), "kills_stale": int(r.kills_stale), "max_abs_inventory": int(r.max_abs_inventory)} for _, r in b.iterrows()}
    out["kill_switch"] = {"sessions": int(len(b)), "activations_10us": int(b.kills.sum()), "by_reason_10us": {"inventory": int(b.kills_inventory.sum()), "drawdown": int(b.kills_drawdown.sum()), "stale_feed": int(b.kills_stale.sum())},
                          "activations_all_latencies": int(summary.kills.sum()), "replays": int(len(summary))}

    # fill probability vs queue-ahead at 10us (pooled per feed family)
    f0 = fp[fp.latency_us == lats[0]].copy()
    f0["family"] = np.where(f0.feed.str.startswith("lobster"), "LOBSTER (exact queue, L3)", np.where(f0.feed.str.startswith("bitstamp"), "Bitstamp (exact queue, L3)", "Binance (pro-rata queue, L2)"))
    fig, ax = plt.subplots(figsize=(8, 4.6))
    out["fill_probability"] = {}
    for fam, g in f0.groupby("family"):
        a = g.groupby(["bucket", "ratio_lo", "ratio_hi"]).agg(placements=("placements", "sum"), filled=("filled", "sum")).reset_index()
        a = a[a.placements > 0]
        p = a.filled / a.placements
        se = np.sqrt(p * (1 - p) / a.placements)
        lab = [("0" if lo == 0 and hi == 0 else f"({lo:g},{hi:g}]" if hi < 1e8 else f">{lo:g}") for lo, hi in zip(a.ratio_lo, a.ratio_hi)]
        ax.errorbar(range(len(a)), p, yerr=1.96 * se, marker="o", capsize=3, label=fam)
        out["fill_probability"][fam] = [{"queue_ahead_over_quote_qty": l, "placements": int(n), "filled": int(k), "p_fill": round(float(k / n), 4)} for l, n, k in zip(lab, a.placements, a.filled)]
        ax.set_xticks(range(len(a))); ax.set_xticklabels(lab, fontsize=8)
    ax.set_xlabel("queue ahead at placement / our quote size"); ax.set_ylabel("P(filled before cancel)"); ax.set_title("Empirical fill probability vs queue-ahead (10 us latency)"); ax.legend(fontsize=8)
    fig.tight_layout(); fig.savefig(os.path.join(results_dir, "fill_prob_vs_queue_ahead.png"), dpi=130); plt.close(fig)

    with open(os.path.join(results_dir, "summary.json"), "w") as f:
        json.dump(out, f, indent=1, default=lambda o: float(o) if isinstance(o, (np.floating,)) else int(o))
    print(json.dumps(out["pooled"], indent=1))
    for feed, v in out["feeds"].items():
        print(feed, "n=", v["sessions"], "pnl10us", round(v["pnl_10us"], 1), "pnl5ms", round(v["pnl_5ms"], 1), "cost5ms%", v["latency_cost_pct_of_spread_capture"].get(5000.0), "knee", v["knee_us_50pct_of_5ms_cost"])
    print("kills", out["kill_switch"])


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "results")
