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

## Schema version 2 (engine 2.0.0)

All three JSON files carry `"schemaVersion": 2`. Each run in `raw-runs.json`
is the engine's `compare --json` output verbatim, including its `version` and
`rules`; the script stops if any run's `rules` differ from the rules it
requested. `summary.json` has, per agent, a between-seed summary (`runs`,
`mean`, `betweenSeedStddev`, `standardError`, `ci95Low`, `ci95High`, Student-t)
of:

| Key | From the engine | Meaning |
| --- | --- | --- |
| `edgePerObservedRound` | `edge_per_hand` | net per round dealt, sit-outs included |
| `returnPerWageredRound` | `return_per_wagered_round` | net per round with money down |
| `returnOnWager` | `return_on_wager` | net over total stake (doubles, splits, insurance) |
| `roundsWageredShare` | `rounds_wagered / hands` | 1.0 for flat agents |
| `averageTotalStake` | `avg_total_stake` | total stake per wagered round |
| `winRate` | `win_rate` | wins over rounds wagered |
| `averageOpeningBet` | `avg_bet` | opening bet per observed round |

plus `meanWithinSeedEdgeStderr`, the engine's cluster-robust SE of
`edge_per_hand` averaged over seeds. The between-seed interval covers training
variation; the within-seed SE covers evaluation shoes only. `manifest.json`
records the binary repo-relative (or by file name when it lives outside the
checkout), with its SHA-256, so no absolute home path is published.
`tests/test_benchmark.py` covers these rules.

Do not commit only `summary.json`. A published dataset includes the manifest,
raw runs, and `SHA256SUMS`, and it must pass the release gate in the protocol.

