"""Convert a recorded Bitstamp L3 stream (live_orders_<pair> + live_trades_<pair>) into the
normalised event CSV, and the REST group=2 snapshots (individual orders with ids) into snapshot CSVs.

Events (ts = exchange microtimestamp in ns, seq = arrival index):
  order_created -> A(id, side, price, amount)
  trade         -> E(maker order id, side = maker side, price, amount); the maker order's remaining
                   amount is tracked so the echo order_changed / order_deleted that follows is skipped
  order_changed -> C(id, new remaining amount) (a price change becomes D + A)
  order_deleted -> D(id)
Prices in 1e-2 USD units (tick 0.01), amounts in 1e-8 BTC.
"""
import glob, gzip, json, os, sys
from decimal import Decimal

IN = sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser("~/.cache/spo26/datasets/n1/bitstamp")
PRICE_SCALE, QTY_SCALE = 100, 100_000_000


def px(v): return int(Decimal(str(v)) * PRICE_SCALE)
def qt(v): return int(Decimal(str(v)) * QTY_SCALE)


remaining = {}   # order id -> (side, price, remaining qty) as we believe the exchange has it
counts = {"A": 0, "C": 0, "D": 0, "E": 0, "skipped_echo": 0, "price_change": 0, "unknown_trade_maker": 0}
seq = 0
first_ts = last_ts = None
with gzip.open(os.path.join(IN, "stream.jsonl.gz"), "rt") as f, open(os.path.join(IN, "events.csv"), "w") as out:
    out.write("ts_ns,seq,type,side,price,qty,order_id\n")
    while True:
        try:
            line = f.readline()
        except EOFError:
            break
        if not line:
            break
        try:
            j = json.loads(json.loads(line)["m"])
        except (json.JSONDecodeError, KeyError, TypeError):
            continue
        ev, d = j.get("event"), j.get("data") or {}
        if ev not in ("order_created", "order_changed", "order_deleted", "trade"):
            continue
        ts = int(d["microtimestamp"]) * 1000
        first_ts = first_ts or ts
        last_ts = ts
        seq += 1
        if ev == "trade":
            # type 0 = buy (taker bought) -> maker is the sell order
            maker_id = int(d["sell_order_id"]) if int(d["type"]) == 0 else int(d["buy_order_id"])
            side = "a" if int(d["type"]) == 0 else "b"
            q = qt(d["amount_str"]); p = px(d["price_str"])
            out.write(f"{ts},{seq},E,{side},{p},{q},{maker_id}\n")
            counts["E"] += 1
            if maker_id in remaining:
                s, pp, r = remaining[maker_id]
                r -= q
                if r <= 0: del remaining[maker_id]
                else: remaining[maker_id] = (s, pp, r)
            else:
                counts["unknown_trade_maker"] += 1
            continue
        oid = int(d["id"]); side = "b" if int(d["order_type"]) == 0 else "a"
        p = px(d["price_str"]); q = qt(d["amount_str"])
        if ev == "order_created":
            remaining[oid] = (side, p, q)
            out.write(f"{ts},{seq},A,{side},{p},{q},{oid}\n"); counts["A"] += 1
        elif ev == "order_changed":
            prev = remaining.get(oid)
            if prev and prev[2] == q and prev[1] == p:
                counts["skipped_echo"] += 1; seq -= 1; continue  # echo of a trade we already applied
            if prev and prev[1] != p:  # price change: re-queue
                out.write(f"{ts},{seq},D,{side},{prev[1]},{prev[2]},{oid}\n"); seq += 1
                out.write(f"{ts},{seq},A,{side},{p},{q},{oid}\n"); counts["price_change"] += 1
            else:
                out.write(f"{ts},{seq},C,{side},{p},{q},{oid}\n"); counts["C"] += 1
            remaining[oid] = (side, p, q)
        elif ev == "order_deleted":
            prev = remaining.pop(oid, None)
            if prev is None and q == 0:
                counts["skipped_echo"] += 1; seq -= 1; continue  # fully filled by trades already applied
            out.write(f"{ts},{seq},D,{side},{p},{q},{oid}\n"); counts["D"] += 1
for snap in sorted(glob.glob(os.path.join(IN, "snapshot_*.json"))):
    j = json.load(open(snap))
    with open(snap.replace(".json", ".csv"), "w") as out:
        out.write(f"seq,{j['microtimestamp']}\nside,price,qty,order_id\n")
        for p, q, oid in j["bids"]:
            out.write(f"b,{px(p)},{qt(q)},{oid}\n")
        for p, q, oid in j["asks"]:
            out.write(f"a,{px(p)},{qt(q)},{oid}\n")
span = (last_ts - first_ts) / 1e9
counts.update({"events": seq, "span_sec": span, "events_per_day_extrapolated": seq / span * 86400})
print(json.dumps(counts))
