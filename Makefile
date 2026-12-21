# Queue-aware market maker on replayed L3 data. `make` builds + tests; `make results` reproduces everything.
DATA ?= $(HOME)/.cache/spo26/datasets/n1
PY = .venv/bin/python
LAT = 10,16,26,42,68,110,178,288,465,750,1200,1950,3100,5000
LOB = $(DATA)/lobster

.PHONY: all build test venv data verify sweep analyse results clean

all: build test

build:
	cmake -S cpp -B cpp/build -G Ninja -DCMAKE_BUILD_TYPE=Release
	ninja -C cpp/build

test: build venv
	./cpp/build/mm_tests
	PYTHONPATH=python $(PY) -m pytest -q python/tests

venv:
	test -x $(PY) || (uv venv --python 3.12 .venv && uv pip install -p $(PY) -r requirements.txt)

# LOBSTER sample day (GitHub LFS mirrors of the free lobsterdata.com samples), one Binance aggTrades day,
# then ~25 min live recordings (run the two recorders in parallel; they take real wall-clock time)
data: venv
	bash scripts/fetch_data.sh $(DATA)

record: venv
	$(PY) scripts/record_binance_l2.py btcusdt $(DATA)/binance/live 1500 &
	$(PY) scripts/record_bitstamp_l3.py btcusd $(DATA)/bitstamp 1200
	$(PY) -I scripts/convert_binance.py $(DATA)/binance/live
	$(PY) -I scripts/convert_bitstamp.py $(DATA)/bitstamp

verify: build
	bash scripts/verify_all.sh $(DATA) > results/verification.json
	cat results/verification.json

sweep: build
	mkdir -p results/sweeps
	./cpp/build/mm sweep --lobster $(LOB)/AMZN_2012-06-21_34200000_57600000_message_10.csv --book $(LOB)/AMZN_2012-06-21_34200000_57600000_orderbook_10.csv --name AMZN --latencies-us $(LAT) --split-sec 3600 --threads 4 --spread-mult 1.0 --out results/sweeps/lobster_AMZN
	./cpp/build/mm sweep --lobster $(LOB)/MSFT_2012-06-21_34200000_57600000_message_10.csv --book $(LOB)/MSFT_2012-06-21_34200000_57600000_orderbook_10.csv --name MSFT --latencies-us $(LAT) --split-sec 3600 --threads 4 --spread-mult 0.5 --out results/sweeps/lobster_MSFT
	./cpp/build/mm sweep --events $(DATA)/binance/live/events.csv --l2 --name BINANCE_BTCUSDT --fees VIP9 --price-scale 100 --qty-scale 100000000 --tick 1 --latencies-us $(LAT) --split-sec 700 --threads 4 --stale-sec 5 --out results/sweeps/binance_BTCUSDT
	./cpp/build/mm sweep --events $(DATA)/binance/live/events.csv --l2 --name BINANCE_BTCUSDT_VIP0 --fees VIP0 --price-scale 100 --qty-scale 100000000 --tick 1 --latencies-us 10,5000 --split-sec 700 --threads 4 --stale-sec 5 --out results/sweeps/binance_BTCUSDT_vip0
	./cpp/build/mm sweep --events $(DATA)/bitstamp/events.csv --name BITSTAMP_BTCUSD --fees VIP9 --price-scale 100 --qty-scale 100000000 --tick 1 --latencies-us $(LAT) --threads 4 --stale-sec 5 --out results/sweeps/bitstamp_BTCUSD

analyse: venv
	PYTHONPATH=python $(PY) -m mmlab.analysis results

results: verify sweep analyse

clean:
	rm -rf cpp/build
