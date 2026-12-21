"""Record Binance spot public L2 diff stream (<sym>@depth@100ms) + trades (<sym>@trade).

Writes:
  <out>/depth_snapshot_<lastUpdateId>.json   REST depth snapshot (limit 1000) at start and every 5 min
  <out>/stream.jsonl.gz                       every combined-stream message
"""
import asyncio, gzip, json, os, sys, time
import requests, websockets

SYM = (sys.argv[1] if len(sys.argv) > 1 else "btcusdt").lower()
OUT = sys.argv[2] if len(sys.argv) > 2 else os.path.expanduser("~/.cache/spo26/datasets/n1/binance/live")
DURATION = float(sys.argv[3]) if len(sys.argv) > 3 else 25 * 60
SNAP_EVERY = 300
WS = f"wss://stream.binance.com:9443/stream?streams={SYM}@depth@100ms/{SYM}@trade"
REST = f"https://api.binance.com/api/v3/depth?symbol={SYM.upper()}&limit=1000"
os.makedirs(OUT, exist_ok=True)


def snapshot():
    r = requests.get(REST, timeout=30)
    r.raise_for_status()
    j = r.json()
    j["localTimeMs"] = int(time.time() * 1000)
    with open(os.path.join(OUT, f"depth_snapshot_{j['lastUpdateId']}.json"), "w") as f:
        json.dump(j, f)
    print(f"snapshot lastUpdateId={j['lastUpdateId']}", flush=True)


async def main():
    t0 = time.time()
    n = 0
    with gzip.open(os.path.join(OUT, "stream.jsonl.gz"), "wt") as out:
        async with websockets.connect(WS, max_size=2**24, ping_interval=20) as ws:
            await asyncio.sleep(1)
            next_snap = time.time()
            while time.time() - t0 < DURATION:
                if time.time() >= next_snap:
                    await asyncio.get_event_loop().run_in_executor(None, snapshot)
                    next_snap += SNAP_EVERY
                try:
                    msg = await asyncio.wait_for(ws.recv(), timeout=5)
                except asyncio.TimeoutError:
                    continue
                out.write(msg)
                out.write("\n")
                n += 1
                if n % 20000 == 0:
                    print(f"{n} msgs, {time.time()-t0:.0f}s", flush=True)
    print(f"done: {n} messages in {time.time()-t0:.0f}s", flush=True)


asyncio.run(main())
