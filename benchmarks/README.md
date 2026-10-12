# Published benchmarks

This directory is intentionally empty until a corrected, tagged engine release
has been run through [`BENCHMARK_PROTOCOL.md`](../BENCHMARK_PROTOCOL.md).

Generate a candidate multi-seed dataset with:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
python3 scripts/benchmark.py \
  --binary build/blackjack \
  --out benchmarks/v2.0.0 \
  --runs 10 \
  --episodes 1000000 \
  --hands 1000000 \
  --seed 2024
```

Rule switches mirror the CLI (`--h17`, `--decks`, `--payout`, `--penetration`,
`--no-double`, `--no-surrender`, `--no-insurance`, `--no-split`, `--no-das`,
`--max-split-hands`, `--resplit-aces`, `--hit-split-aces`, `--enhc`, `--obo`)
and are recorded in `summary.json` and `manifest.json`. The script runs
`blackjack compare --no-persist`, so it never appends to `stats.csv` or
`blackjack.db`.

Do not commit only `summary.json`. A published dataset includes the manifest,
raw runs, and `SHA256SUMS`, and it must pass the release gate in the protocol.

