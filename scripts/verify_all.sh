#!/usr/bin/env bash
# Runs every correctness check and event count; prints one JSON document (results/verification.json).
set -euo pipefail
DATA=${1:-$HOME/.cache/spo26/datasets/n1}
MM=./cpp/build/mm
L=$DATA/lobster
echo "{"
echo "\"lobster\": {"
echo "\"AMZN\": $($MM verify-lobster --msg $L/AMZN_2012-06-21_34200000_57600000_message_10.csv --book $L/AMZN_2012-06-21_34200000_57600000_orderbook_10.csv || true),"
echo "\"MSFT\": $($MM verify-lobster --msg $L/MSFT_2012-06-21_34200000_57600000_message_10.csv --book $L/MSFT_2012-06-21_34200000_57600000_orderbook_10.csv || true)"
echo "},"
echo "\"counts\": {"
echo "\"lobster_AMZN\": $($MM count --lobster $L/AMZN_2012-06-21_34200000_57600000_message_10.csv),"
echo "\"lobster_MSFT\": $($MM count --lobster $L/MSFT_2012-06-21_34200000_57600000_message_10.csv),"
echo "\"binance_live_l2\": $($MM count --events $DATA/binance/live/events.csv --l2),"
echo "\"bitstamp_live_l3\": $($MM count --events $DATA/bitstamp/events.csv),"
agg=$(ls $DATA/binance/agg/*.csv | head -1)
echo "\"binance_aggtrades_day\": {\"file\": \"$(basename $agg)\", \"agg_trades\": $(wc -l < $agg | tr -d ' ')}"
echo "},"
echo "\"binance_l2_snapshot_checks\": ["
B=$DATA/binance/live; snaps=$(ls $B/depth_snapshot_*.csv | sort -t_ -k3 -n); prev=""; first=1
for s in $snaps; do if [ -n "$prev" ]; then [ $first = 1 ] || echo ","; first=0; $MM verify-snapshot --events $B/events.csv --snap0 $prev --snap1 $s --l2 --top 200 || true; fi; prev=$s; done
echo "],"
echo "\"bitstamp_l3_snapshot_checks\": ["
B=$DATA/bitstamp; snaps=$(ls $B/snapshot_*.csv | sort -t_ -k2 -n); prev=""; first=1
for s in $snaps; do if [ -n "$prev" ]; then [ $first = 1 ] || echo ","; first=0; $MM verify-snapshot --events $B/events.csv --snap0 $prev --snap1 $s || true; fi; prev=$s; done
echo "]"
echo "}"
