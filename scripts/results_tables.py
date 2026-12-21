"""Print the markdown tables used in RESULTS.md from results/summary.json + results/verification.json."""
import json, sys
S = json.load(open("results/summary.json")); V = json.load(open("results/verification.json"))
P = S["pooled"]
print("### Latency sweep, pooled over the ns-resolution LOBSTER sessions (n = %d)\n" % P["sessions"])
print("| latency (us) | PnL (USD) | latency cost = PnL(10us) - PnL(L) (USD) | cost as % of 10us spread capture |")
print("|---:|---:|---:|---:|")
for k in P["pnl_by_latency"]:
    print(f"| {float(k):g} | {P['pnl_by_latency'][k]:.0f} | {P['latency_cost_by_latency'][k]:.0f} | {P['latency_cost_pct_of_spread_capture'][k]:.0f}% |")
print()
print("### Per feed\n")
print("| feed | sessions | PnL 10us | PnL 5ms | latency cost at 5ms, % of spread capture | stale-quote crossings 10us -> 5ms | knee (50% of 5ms cost) | timestamp resolution |")
print("|---|---:|---:|---:|---:|---:|---:|---|")
for f, v in S["feeds"].items():
    ts = v["taker_fill_share_pct"]
    print(f"| {v['label']} | {v['sessions']} | {v['pnl_10us']:.0f} | {v['pnl_5ms']:.0f} | {v['latency_cost_pct_of_spread_capture']['5000.0']:.0f}% | {ts['10.0']:.1f}% -> {ts['5000.0']:.1f}% | {v['knee_us_50pct_of_5ms_cost']:.0f} us | {v['timestamp_resolution_sec']:g} s |")
print()
print("### PnL attribution per session at 10 us (USD)\n")
print("| session | PnL | spread capture | adverse selection (2 s) | inventory cost | fees | fills | kills (inv/dd/stale) | max abs inventory |")
print("|---|---:|---:|---:|---:|---:|---:|---|---:|")
for k, v in S["sessions"].items():
    print(f"| {k} | {v['pnl']:.0f} | {v['spread_capture']:.0f} | {v['adverse_selection']:.0f} | {v['inventory_cost']:.0f} | {v['fees']:.0f} | {v['fills']} | {v['kills']} ({v['kills_inventory']}/{v['kills_drawdown']}/{v['kills_stale']}) | {v['max_abs_inventory']} |")
print()
print("### Fill probability vs queue-ahead at placement (10 us)\n")
for fam, rows in S["fill_probability"].items():
    print(f"**{fam}**\n")
    print("| queue ahead / quote size | placements | filled | P(fill) |")
    print("|---|---:|---:|---:|")
    for r in rows: print(f"| {r['queue_ahead_over_quote_qty']} | {r['placements']} | {r['filled']} | {r['p_fill']:.3f} |")
    print()
print("### Book reconstruction checks\n")
print("| check | result |")
print("|---|---|")
for sym, v in V["lobster"].items():
    print(f"| LOBSTER {sym} level-10, rebuilt book vs orderbook file after every message | {v['rows']} rows, windowed all-10-levels match {100*v['windowed_all_levels_match_rate']:.3f}%, top-of-book {100*v['windowed_l1_match_rate']:.3f}% (strict, no resync: all levels {100*v['strict_all_levels_match_rate']:.2f}%, L1 {100*v['strict_l1_match_rate']:.3f}%); {v['resyncs']} window resyncs, {v['unknown_id_events']} pre-session-id events, {v['rows_per_sec']:.0f} rows/s |")
for i, c in enumerate(V["binance_l2_snapshot_checks"]):
    print(f"| Binance L2 diffs applied from REST snapshot {c['seq0']} to {c['seq1']} vs the later snapshot (top 200 levels/side) | {c['match']}/{c['snapshot_entries']} levels equal, wrong {c['wrong']}, missing {c['missing']}, extra {c['extra']}, best bid/ask {c['best_bid_ok']}/{c['best_ask_ok']} ({c['events_applied']} level updates) |")
for c in V["bitstamp_l3_snapshot_checks"]:
    print(f"| Bitstamp L3 (order ids) applied from snapshot @{c['seq0']} to @{c['seq1']} vs the later REST group=2 snapshot | {c['match']}/{c['snapshot_entries']} orders equal by id/price/size, wrong {c['wrong']}, missing {c['missing']}, extra {c['extra']}, best bid/ask {c['best_bid_ok']}/{c['best_ask_ok']} ({c['events_applied']} events) |")
print()
print("### Event counts\n")
C = V["counts"]
print("| source | events | window | events/day |")
print("|---|---:|---|---:|")
print(f"| LOBSTER AMZN 2012-06-21 L3 messages | {C['lobster_AMZN']['events']} | full trading day ({C['lobster_AMZN']['span_sec']/3600:.2f} h) | {C['lobster_AMZN']['events']} per trading day |")
print(f"| LOBSTER MSFT 2012-06-21 L3 messages | {C['lobster_MSFT']['events']} | full trading day ({C['lobster_MSFT']['span_sec']/3600:.2f} h) | {C['lobster_MSFT']['events']} per trading day |")
b = C['binance_live_l2']; print(f"| Binance BTCUSDT live L2 diff level-updates + trades (depth@100ms + trade) | {b['events']} ({b['set_level']} level updates, {b['trade']} trades) | {b['span_sec']/60:.1f} min recorded | {b['events_per_day_extrapolated']/1e6:.1f} M/day extrapolated |")
s = C['bitstamp_live_l3']; print(f"| Bitstamp BTC-USD live L3 (order add/change/delete/exec by id) | {s['events']} | {s['span_sec']/60:.1f} min recorded | {s['events_per_day_extrapolated']/1e6:.1f} M/day extrapolated |")
a = C['binance_aggtrades_day']; print(f"| Binance BTCUSDT aggTrades {a['file']} (real, full day) | {a['agg_trades']} aggregated trades | 24 h | {a['agg_trades']} per day |")
