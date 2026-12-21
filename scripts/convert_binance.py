"""Convert a recorded Binance combined stream (<sym>@depth@100ms + <sym>@trade) into the
normalised event CSV and the REST depth snapshots into snapshot CSVs.

  events.csv: ts_ns,seq,type,side,price,qty,order_id
     S = absolute level quantity (one row per level in a depth diff), seq = the diff's final update id u
     T = trade, side = maker side ('b' when the buyer is the maker), seq = last depth u seen
  snapshot_<lastUpdateId>.csv: seq,<lastUpdateId> then side,price,qty,order_id(0)
Prices in 1e-2 USDT units (tick), quantities in 1e-8 BTC.
"""
import glob, gzip, json, os, sys
from decimal import Decimal

IN = sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser("~/.cache/spo26/datasets/n1/binance/live")
PRICE_SCALE, QTY_SCALE = 100, 100_000_000


def px(s): return int(Decimal(s) * PRICE_SCALE)
def qt(s): return int(Decimal(s) * QTY_SCALE)


n_depth = n_levels = n_trades = 0
last_u = 0
first_ts = last_ts = None
with gzip.open(os.path.join(IN, "stream.jsonl.gz"), "rt") as f, open(os.path.join(IN, "events.csv"), "w") as out:
    out.write("ts_ns,seq,type,side,price,qty,order_id\n")
    while True:
        try:
            line = f.readline()
        except EOFError:  # recording still open / truncated tail
            break
        if not line:
            break
        try:
            j = json.loads(line)
        except json.JSONDecodeError:
            continue
        d = j["data"]
        ts = int(d["E"]) * 1_000_000
        first_ts = first_ts or ts
        last_ts = ts
        if d["e"] == "depthUpdate":
            n_depth += 1
            last_u = int(d["u"])
            for side, key in (("b", "b"), ("a", "a")):
                for p, q in d[key]:
                    out.write(f"{ts},{last_u},S,{side},{px(p)},{qt(q)},0\n")
                    n_levels += 1
        elif d["e"] == "trade":
            n_trades += 1
            maker = "b" if d["m"] else "a"
            out.write(f"{ts},{last_u},T,{maker},{px(d['p'])},{qt(d['q'])},{d['t']}\n")
for snap in sorted(glob.glob(os.path.join(IN, "depth_snapshot_*.json"))):
    j = json.load(open(snap))
    with open(snap.replace(".json", ".csv"), "w") as out:
        out.write(f"seq,{j['lastUpdateId']}\nside,price,qty,order_id\n")
        for p, q in j["bids"]:
            out.write(f"b,{px(p)},{qt(q)},0\n")
        for p, q in j["asks"]:
            out.write(f"a,{px(p)},{qt(q)},0\n")
span = (last_ts - first_ts) / 1e9
print(json.dumps({"depth_updates": n_depth, "level_changes": n_levels, "trades": n_trades, "span_sec": span,
                  "ws_messages_per_sec": (n_depth + n_trades) / span, "level_changes_per_day_extrapolated": n_levels / span * 86400,
                  "trades_per_day_extrapolated": n_trades / span * 86400}))
