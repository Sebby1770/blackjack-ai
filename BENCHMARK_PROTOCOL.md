# Benchmark protocol

This protocol exists to prevent a lucky seed, a stale binary, or an accounting
shortcut from becoming a marketing claim.

No benchmark should be promoted as current until it satisfies this document.

## 1. Freeze the experiment

Record all of the following in a machine-readable manifest:

- Git commit, release tag, compiler, build type, and platform;
- agent name and hyperparameters;
- training seeds and evaluation seeds;
- training episodes and evaluation rounds;
- every table rule, including decks, S17/H17, payout, penetration, surrender,
  insurance, doubling, splitting (DAS, split cap, ace resplits and hits), US
  peek versus European no-hole-card (all bets or OBO), and any sit-out model;
- action/state schema versions;
- generated-at timestamp and uncertainty method;
- SHA-256 checksums for the executable, policies, raw results, and manifest.

If two agents consume a different number of cards, call their evaluations
**equally seeded shoes**, not “identical hands.”

## 2. Separate training from evaluation

- Train each learned policy with at least 10 independent seeds.
- Never evaluate on the RNG stream used for training.
- Evaluate frozen, greedy policies; do not update during scoring.
- Include Basic Strategy and Random as controls.
- Keep experimental and control agents on the same declared rules.

Report variation across training seeds. Millions of evaluation rounds do not
erase instability in the learned policy.

## 3. Respect dependence inside a shoe

Hands drawn from one shoe are not independent. Restart independent evaluation
batches with derived seeds, keep hands within each batch on a realistic shoe,
and compute uncertainty from batch or shoe aggregates.

Minimum reporting:

- number and size of independent batches;
- mean return per observed round;
- mean return per round actually wagered;
- return divided by total amount wagered;
- standard error and 95% confidence interval from independent clusters;
- sample variance or standard deviation of per-round return.

For learned agents, combine evaluation uncertainty with between-training-seed
variation instead of quoting only the smaller number.

## 4. Account for every unit at risk

Track these separately:

- opening stake;
- extra stake from doubles and splits;
- insurance and other side bets;
- zero-stake observed rounds;
- net return.

“Edge per hand” can look larger when stakes vary. It must never be presented
without return on total wager and average opening/total exposure.

## 5. Treat counting assumptions as model inputs

Document whether the simulated observer:

- remains at the table during zero-wager rounds;
- sees other players' cards;
- sees the dealer hole card after every bust or surrender;
- can change tables without time or cost;
- faces table limits, bet-spread limits, shuffle changes, or countermeasures.

The default marketing result must not use a favourable “ghost seat” or hidden
information assumption without putting that limitation beside the number.

## 6. Add risk, not only expected value

For any variable-bet policy, simulate many independent bankroll paths and report:

- starting capital and unit size;
- maximum permitted exposure;
- median and 5th/95th percentile ending balance;
- median maximum drawdown;
- probability of ruin under the declared horizon;
- fraction of paths that hit a table or bankroll constraint.

A single bankroll path is a demo, not a risk-of-ruin estimate.

## 7. Publish reproducible artifacts

Each promoted benchmark should ship under `benchmarks/<release>/` with:

```text
manifest.json
summary.json
raw-runs.json
policies/
SHA256SUMS
README.md
```

The benchmark README must include one copy-paste command that rebuilds and one
that verifies checksums. CI should validate the schema and refuse missing or
non-finite fields.

## 8. Language rules

Acceptable:

> The counter produced a +0.24% simulated return on total wager in this model;
> the 95% cluster interval was +0.05% to +0.43%.

Not acceptable:

> The AI beats the house and will make money.

Always state that simulation is educational, rules and execution matter, past
results do not guarantee future outcomes, and real-money gambling can cause
financial harm.

## Release gate

A result is publishable only when all boxes are checked:

- [ ] The engine passes unit tests and ASan/UBSan.
- [ ] The rules-aware reference policy has full-table tests.
- [ ] Policies load transactionally and reproduce their saved action values.
- [ ] Raw data, manifest, and checksums are committed.
- [ ] Independent training seeds and evaluation clusters are present.
- [ ] Total wager and risk metrics are reported.
- [ ] Claims match the exact checked-in artifacts.
- [ ] Known modelling limitations appear adjacent to the result.

