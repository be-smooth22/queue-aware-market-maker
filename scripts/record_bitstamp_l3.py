"""Record Bitstamp public L3 feed for one pair: live_orders_<pair> (order_created / order_changed /
order_deleted, each with the order id) + live_trades_<pair>.

Writes:
  <out>/snapshot_<microtimestamp>.json   REST order book with group=2 (individual orders + ids),
                                          at start and every `SNAP_EVERY` seconds
  <out>/stream.jsonl.gz                   every websocket message, with the local receive time
"""
import asyncio, gzip, json, os, sys, time
import requests, websockets

PAIR = sys.argv[1] if len(sys.argv) > 1 else "btcusd"
OUT = sys.argv[2] if len(sys.argv) > 2 else os.path.expanduser("~/.cache/spo26/datasets/n1/bitstamp")
DURATION = float(sys.argv[3]) if len(sys.argv) > 3 else 20 * 60
SNAP_EVERY = 300
WS = "wss://ws.bitstamp.net"
REST = f"https://www.bitstamp.net/api/v2/order_book/{PAIR}/?group=2"
os.makedirs(OUT, exist_ok=True)


def snapshot():
    r = requests.get(REST, timeout=30)
    r.raise_for_status()
    j = r.json()
    with open(os.path.join(OUT, f"snapshot_{j['microtimestamp']}.json"), "w") as f:
        json.dump(j, f)
    print(f"snapshot microtimestamp={j['microtimestamp']} bids={len(j['bids'])} asks={len(j['asks'])}", flush=True)


async def main():
    t0 = time.time()
    n = 0
    with gzip.open(os.path.join(OUT, "stream.jsonl.gz"), "wt") as out:
        async with websockets.connect(WS, max_size=2**24, ping_interval=20) as ws:
            for ch in (f"live_orders_{PAIR}", f"live_trades_{PAIR}"):
                await ws.send(json.dumps({"event": "bts:subscribe", "data": {"channel": ch}}))
            await asyncio.sleep(2)
            next_snap = time.time()
            while time.time() - t0 < DURATION:
                if time.time() >= next_snap:
                    await asyncio.get_event_loop().run_in_executor(None, snapshot)
                    next_snap += SNAP_EVERY
                try:
                    msg = await asyncio.wait_for(ws.recv(), timeout=5)
                except asyncio.TimeoutError:
                    continue
                out.write(json.dumps({"rx_us": int(time.time() * 1e6), "m": msg}))
                out.write("\n")
                n += 1
                if n % 50000 == 0:
                    print(f"{n} msgs, {time.time()-t0:.0f}s", flush=True)
                    out.flush()
    print(f"done: {n} messages in {time.time()-t0:.0f}s", flush=True)


asyncio.run(main())
