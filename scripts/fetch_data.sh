#!/usr/bin/env bash
# Fetches the inputs into $1 (default ~/.cache/spo26/datasets/n1). Re-runnable; skips files present.
set -euo pipefail
DATA=${1:-$HOME/.cache/spo26/datasets/n1}
mkdir -p "$DATA/lobster" "$DATA/binance"
# LOBSTER free sample day 2012-06-21, level 10 (lobsterdata.com now gates the zips behind an academic
# e-mail form; these are byte-identical mirrors stored with Git LFS on GitHub)
mirror() { case "$1" in AMZN) echo "kpetridis24/lobsim/master/sample_data";; MSFT) echo "Clydexy/Distributed-DeepLOB/main/datasets";; esac; }
for sym in AMZN MSFT; do
  for kind in message orderbook; do
    f="${sym}_2012-06-21_34200000_57600000_${kind}_10.csv"
    [ -s "$DATA/lobster/$f" ] || curl -sSL -o "$DATA/lobster/$f" "https://media.githubusercontent.com/media/$(mirror $sym)/$f"
  done
done
# one full day of real Binance spot aggregated trades
f=BTCUSDT-aggTrades-2026-12-19.zip
[ -s "$DATA/binance/$f" ] || curl -sSL -o "$DATA/binance/$f" "https://data.binance.vision/data/spot/daily/aggTrades/BTCUSDT/$f"
wc -l "$DATA"/lobster/*.csv
