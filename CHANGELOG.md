# Changelog

## 2.0.0 (unreleased)

Imports Codex's uncommitted "ethical product upgrade" (written against 1.7.0)
on top of the 1.8 split engine and 1.9 European no-hole-card rules.

### Added
- Honest money accounting in `Stats`: `roundsWagered` beside `hands` (rounds
  observed, sit-outs included), `openingWagered`, `totalWagered` (opening +
  double/split stake + insurance) and `insuranceWagered`, with
  `returnOnWager()`, `returnPerWageredRound()`, `avgTotalStake()` and
  `roundsSatOut()`. Callers record a `RoundRecord`; `record(reward, natural)`
  stays as the flat one-unit shorthand. Ports the idea of Codex's earliest
  draft (`recordWagered` / `recordIndependentBatch`).
- Cluster-robust uncertainty: `evaluate()` and `evaluateCounting()` deal
  `ceil(hands / 10000)` independent batches, batch *b* on a fresh shoe seeded
  `batchSeed(seed, b)` (SplitMix64, new `Seeds.hpp`). `edgeStderr()` and
  `returnOnWagerStderr()` use the between-batch spread when there are two or
  more batches, and `uncertaintyMethod()` says which estimate was used.
  `Stats::merge()` folds tallies together.
- Every result says where it came from. Each JSON object document (`version`,
  `train`, `eval`, `compare`, `demo`, `ev`, `ev-grid`, `ruin`) carries a
  top-level `"version"` and a `"rules"` object from the new `rulesToJson()`,
  with exactly the keys `scripts/benchmark.py` writes; `indices --json` stays
  a bare array for the browser parity test. Text results print a one-line
  `rulesSummary()` (e.g. `6D S17 3:2 DAS LS split4 US-peek pen80`), the seed
  and the version.
- Stats JSON gains `rounds_wagered`, `rounds_sat_out`, `opening_wagered`,
  `total_wagered`, `insurance_wagered`, `return_per_wagered_round`,
  `return_on_wager`, `return_on_wager_stderr`, `edge_ci95_low`,
  `edge_ci95_high`, `avg_total_stake`, `uncertainty`, `batches` and
  `batch_rounds`. Numbers are written as the shortest decimal that reads back
  exactly. The `compare`/`demo` tables add `ret/wager` and the ±95% half-width
  of edge/hand.
- Persistence schema v2: `stats.csv` rows and SQLite `training_runs` rows
  carry `version`, `seed`, `rules`, `rounds_wagered`, `edge_stderr`,
  `total_wagered` and `return_on_wager`; `best_by_agent` groups by agent *and*
  rule set instead of mixing tables. A `stats.csv` with an older header is
  kept as `stats.v1.csv` (`stats.v1.2.csv`, ... if taken), and an older
  database gains the columns in place, so no recorded run is lost.
- `scripts/benchmark.py` schema version 2. Each agent's summary adds
  `returnOnWager`, `returnPerWageredRound`, `roundsWageredShare`,
  `averageTotalStake` and `meanWithinSeedEdgeStderr` (the engine's
  cluster-robust SE, averaged over seeds) beside the between-seed Student-t
  interval, closing the Codex NOT DONE item: `BENCHMARK_PROTOCOL.md` asks for
  return on total wager. Every run must report exactly the rules requested, so
  drift between the script's flags and the engine stops the benchmark. The
  manifest records the binary repo-relative (or by file name), never an
  absolute home path.
- `tests/test_benchmark.py` (standard-library `unittest`, a fake binary in
  Python): summary maths for two and three runs, a rules mismatch exits,
  `SHA256SUMS` covers every artifact, no absolute path in the manifest, no
  `stats.csv` written.
- `scripts/smoke.sh <binary> <outdir>`: the CLI and JSON smoke tests and the
  invalid-input checks in one script, used by CI and runnable locally. It
  checks every JSON document parses and carries `version` and `rules` equal
  to the flags given, the counter's accounting identities, and the exit code
  of each bad invocation (2 for usage, 1 for runtime failures). CI also runs
  the Python tests and checks that the persistence upgrade keeps an old
  `stats.csv` as `stats.v1.csv`, adds the SQLite columns and groups
  `best_by_agent` by rules.
- `include/blackjack/Json.hpp` (`jsonEscape`, `jsonNumber`,
  `statsToJsonObject`, moved out of `main.cpp`) and `src/Rules.cpp`
  (`rulesToJson`, `rulesSummary`, `payoutLabel`).
- `Environment::insuranceStake()`: 0.5 units when insurance was taken, 0 when
  declined or when a natural took even money.
- `RESPONSIBLE_USE.md`, `SECURITY.md`, `BENCHMARK_PROTOCOL.md`,
  `PRODUCT_STRATEGY.md`, and `CITATION.cff`, plus GitHub issue and pull-request
  templates. Version references point at 1.9.x.
- README "Responsible use" section linking them.
- CMake options `BLACKJACK_SQLITE=AUTO|ON|OFF`, `BLACKJACK_WARNINGS_AS_ERRORS`
  and `BLACKJACK_ENABLE_SANITIZERS`; `cmake --install` (binary, `libbjcore.a`,
  headers, docs) and CPack binary/source packages. The configure step fails if
  `project()` VERSION and the CLI's `kVersion` disagree.
- Makefile `WERROR=1`, `SANITIZE=1`, `SQLITE=auto|on|off`, `make install`
  with `PREFIX`/`DESTDIR`, header dependency tracking, and a `libbjcore.a`.
- CI: least-privilege permissions, timeouts, warnings as errors, CLI/JSON smoke
  runs under S17, H17/no-DAS, ENHC and ENHC-OBO, CSV + SQLite persistence
  checks, install and package smoke tests, an ASan/UBSan job and a Makefile job.
- `CONTRIBUTING.md` with the pre-merge build, sanitizer and web checks.
- Redesigned GitHub Pages lab (Codex): flat one-unit practice by default with
  opt-in counting practice, explicit split hands with double after split,
  insurance as a separate decision, rules-aware hints and S17/H17 strategy,
  EV, Hi-Lo drill and index labs, keyboard-accessible tabs, responsible-use
  notice and FAQ.
- `docs/engine.js` pair strategy (`basicPairAction`), H17 adjustments,
  `strategyAction`, `settlePlayerHands`, and the 10,10 vs 5/6 split indices;
  the EV lab's hit now continues optimally and double draws exactly one card.
- Pages that Codex's layout linked but never created: `responsible-play.html`,
  `privacy.html`, `404.html`, `favicon.svg`, `manifest.webmanifest`. The play
  sandbox states its table rules, and the strategy explorer gains a no-DAS
  toggle.
- `tests/web_engine.test.js` covers H17 cells, pair strategy with and without
  DAS, split indices, settlement and EV; with `BLACKJACK_BIN` set (CI sets it)
  it compares all 340 chart cells under S17/H17 × DAS/no-DAS and the index
  table with the C++ binary. `tests/web_app.test.js` drives the page
  controller through a fake DOM for 600 hint-following rounds, split aces and
  counting bets.
- `scripts/benchmark.py` (Codex): runs `compare` across independent training
  seeds and writes `manifest.json`, `raw-runs.json`, a Student-t
  `summary.json`, and `SHA256SUMS`. It now records and passes through the
  1.8/1.9 split and ENHC rule switches. `benchmarks/README.md` explains it.
- `compare`, `train`, and `eval` accept `--no-persist`, which the benchmark
  script already passed but no command understood.
- `Environment::nextBetTrueCount()`: `evaluateCounting` and the bankroll
  simulation size the next wager at zero when the cut card has come out,
  instead of off the count of a shoe about to be reshuffled.
- `validateRules()`; `Deck` rejects fewer than one deck.
- Tests (Codex's, adapted to splits and ENHC): action-index layout,
  rule validation and illegal transitions, next-bet count, H17 basic-strategy
  cells, Fab Four fall-through, counting with splittable pairs, Double-Q
  surrender columns, legacy/strict policy loading for both table formats,
  Monte Carlo surrender sampling, and hole-card counting after a bust or
  surrender. Tests delete the policy files they write.

### Fixed
- A shoe that runs dry mid-round is rebuilt without the cards still on the
  table. `Deck::deal()` used to rebuild the whole shoe, so one-deck games could
  deal a physical card twice in one round (3 in 500,000 rounds at the default
  80% penetration, 5,292 at `--penetration 0`). A hidden hole card from the
  retired shoe no longer adds to the new shoe's running count when it turns
  over. A test checks 200,000 one-deck rounds at penetration 0 and 0.20.
- The CLI no longer guesses at what you meant. Every command has a list of
  the flags it accepts: `eval basic --hand 10` used to play the default
  200,000 hands and now fails with `unknown option '--hand' for 'eval' (did
  you mean '--hands'?)`. Extra positional arguments, `--json` on a command
  with no JSON output (`chart`, `watch`, `play`, `export-chart`) and unknown
  commands are usage errors too: all exit 2 with `error: ...`.
- `train --out` to a path that cannot be written exits 1 with `could not save
  policy to '...'` (it used to exit 0), and so does a failed Double-Q `.dq`
  save. `--out` with a non-learning agent is a usage error. `export-chart`
  reports an unknown `--format` (exit 2) or a failed write (exit 1) through the
  same `error:` path.
- Blackjack payouts read as ratios: `blackjack pays 3:2` in `rulesLine` and
  the `play` banner, not `1.5:1`.
- `watch` and `play` no longer print a split A+10 as "(soft 21, blackjack)":
  a two-card 21 after a split is a plain soft 21 and pays 1:1.
- The counter surrendered 16 vs 9 and 15 vs 10 at every count: below their
  Fab Four thresholds it fell through to basic strategy, which surrenders
  those cells. It now hits there.
- The counter stood or surrendered pairs that basic strategy splits when a
  hand-total index matched: 8,8 vs 10 stood at TC ≥ 0, 8,8 vs 9 surrendered at
  TC ≥ −1, 6,6 vs 2 stood at TC ≥ 3. Only pair rows apply to a pair it splits.
  The browser counting hints follow the same two rules.
- Loading a pre-surrender policy (v1 single table, 1.7 dual tables) gave
  surrender a Q of 0.0, so the agent surrendered whenever it could and every
  other action had a negative value; it now loads at its known −0.5. Policy files with no rows, or with fractional or
  out-of-range state columns, are rejected instead of loading as empty.
- `resolveInsurance` throws when no insurance is on offer or the round is
  over, instead of returning a silent no-op step.
- The CLI no longer runs on with a guess: unknown agent names (previously
  trained as Q-learning), policies that fail to load (previously an untrained
  table under the policy's name), and malformed, negative, or out-of-range
  numbers now print `error: ...` and exit non-zero. CI checks each case.

### Changed
- Evaluation numbers for a given seed differ from 1.9: every
  `kEvaluationBatchRounds` (10,000) rounds start a freshly seeded shoe. Flat
  agents in `compare` still share one evaluation seed, so they still see the
  same shoes.
- Measured with the new accounting (seed 2024). `eval count --hands 3000000
  --seed 2024 --json`: before, +0.0297 per round with a per-round SE of 0.0025,
  a 30.6% "win rate" and no record of what was staked, because the 1.9
  tally counted sit-outs as pushes. Now 2,142,961 of 3,000,000 rounds wagered
  (857,039 sat out), 42.9% wins over wagered rounds, +0.0332 ± 0.0023 per
  observed round (300 independent batches; 95% CI +0.0286 to +0.0378),
  +0.0464 per wagered round, and **+0.0141 ± 0.0010 return on total wager**
  over 7,033,948.5 units staked (3.28 units per wagered round, 110,453.5 of
  them insurance). `compare --episodes 1000000 --hands 2000000 --seed 2024
  --no-persist --json` (200 batches): Basic −0.0035 ± 0.0008 per round, return
  on wager −0.0031 ± 0.0007 (before: −0.0038 ± 0.0008); Q-Learning
  −0.0522 ± 0.0007 (before −0.0511); Monte Carlo −0.0131 ± 0.0008 (before
  −0.0154); Card-Counter 1,427,932 of 2,000,000 rounds wagered,
  +0.0318 ± 0.0030 per observed round (before +0.0340 ± 0.0030, 30.7% "win
  rate"), +0.0445 per wagered round, +0.0136 ± 0.0013 on total wager. The
  shifts come from dealing new batch shoes, not from a strategy change: each
  before/after difference is within about two standard errors of the
  difference (Monte Carlo's is the largest, 2.0).
- `win_rate` / `win%` is wins over rounds actually wagered. The counter's
  sit-outs used to count as pushes and dilute it.
- `Stats::wagered` is now `openingWagered`, and `avgBet()` is opening stake
  per observed round (still 1.0 for flat agents).
- `-Wpedantic` joins `-Wall -Wextra` in both build systems; the 1.9 sources are
  clean under it with Apple clang.
- CPack source packages keep `*.md` files: `CPACK_VERBATIM_VARIABLES` stops
  `"\\.d$"` reaching cpack as `".d$"`, and the ignore list now names the real
  generated files (`stats.csv`, `*.policy`, root binaries) instead of
  `run_stats.csv` and `policies/`.
- Counting results move with the two counter fixes and the fresh-shoe bet:
  `eval count --hands 3000000 --seed 2024` went from +0.0276 to +0.0297 units
  per hand (SE about 0.0025, so within noise) with the average bet down from
  2.08 to 2.02 units. Not re-measured per fix.
- The browser splits 8,8 against an ace under H17, as `BasicStrategyAgent`
  does; Codex's draft surrendered it, the one cell where the two engines
  disagreed.
- The README describes the counter's positive edge as a simulated result under
  the modelled rules, and drops the camera card-recognition roadmap item that
  would have advised play at a physical table.

## 1.9.0 — 2026-09-04

### Added
- **European no-hole-card (ENHC)** dealing. The dealer receives one opening
  card and takes the second only after every player box has acted, preserving
  the real card order for hits, doubles, splits, and Hi-Lo visibility.
- Both delayed-dealer-blackjack liability modes: traditional **all bets lose**
  and **original bets only (OBO)**, with original-wager ownership retained
  through doubles, splits, and resplits.
- CLI rule switches `--enhc`, `--obo`, and `--enhc-obo`.
- Deterministic coverage for deferred dealer naturals, insurance/even money,
  surrender legality, visible-card count order, and double/split OBO protection.
- `testBasicStrategyFullChart` (from 1.7.1) also asserts the published
  multi-deck S17 DAS pair-splitting table — 10 pairs against 10 upcards, asked
  with every opening action legal — plus the four pair rows that change
  without DAS. Verified non-vacuous by mutation: splitting 9,9 against a 7
  makes it fail.
- `testHard11AcrossRules` pins the whole hard-11 row in all six games (US
  peek, ENHC all bets, ENHC OBO, each under S17 and H17).

### Changed
- `BasicStrategyAgent` now applies ENHC all-bets adjustments for 11 vs 10/A,
  8,8 vs 10/A, and A,A vs A; OBO retains the US-peek decisions.
- Hard 11 against a ten or an ace is decided in one place: against an ace,
  hit under US-peek S17 (the 1.7.1 fix), double under US-peek H17, hit under
  ENHC all bets, and the US-peek play for the same soft-17 rule under OBO;
  against a ten, double everywhere except ENHC all bets, which hits. Every
  cell was measured on this engine by playing each hand both ways from the
  same shoe: 2,000,000 hands per cell, seed 2026, SE at most 0.0011. Doubling
  minus hitting is +0.0596 vs 10 under US peek but −0.0233 under all-bets
  ENHC, where an unseen natural also takes the doubled unit; the closest call,
  ENHC OBO H17 vs A at +0.0080 ± 0.0008, is still 9 standard errors from
  zero. The full table sits beside the rule in `BasicStrategyAgent.cpp`.
- Infinite-deck action EVs condition US decisions on a successful peek and
  account separately for ENHC all-bets and OBO double liability.
- Version string `kVersion` → `1.9.0`.

### Fixed
- Infinite-deck EV recursion now preserves a usable ace after drawing another
  ace (for example A,A,6 is correctly treated as soft 18).
- OBO now returns optional split/double stakes on busted boxes when another
  live box causes the dealer's delayed blackjack to be resolved.

### Compatibility
- `Rules` still defaults to US peek, and the five-action state/policy format is
  unchanged. Existing callers and v1.8 policy files continue to work.

## 1.8.0 — 2026-09-02

### Added
- **Full split-hand support** in the C++ engine: up to four player hands,
  table-order play, per-hand wagers, dealer settlement across live hands, and
  incremental rewards for busts and doubles.
- Configurable split rules: double-after-split, maximum hands, resplitting aces,
  and hitting split aces. CLI switches include `--no-split`, `--no-das`,
  `--max-split-hands`, `--resplit-aces`, and `--hit-split-aces`.
- `Action::Split` and split context in the tabular state, with deterministic
  five-action policy persistence and backward-compatible loaders.
- Pair-aware basic strategy and counting indices, including 10,10 vs 5/6.
- Monte Carlo return-to-go updates for correct credit assignment when one round
  produces multiple transitions and hands.

### Changed
- Version string `kVersion` → `1.8.0`.
- Strategy charts and CLI rule summaries now expose split-aware policies.

## 1.7.1

### Fixed
- **Basic strategy doubled hard 11 against a dealer ace.** The table is
  documented as multi-deck S17, where the published play against an ace is to
  hit: taking one card for double stakes loses to hitting there. Measured on
  this engine over 508,415 qualifying hands per branch, doubling returns
  +0.1334 and hitting +0.1444 — a gap of 0.0109 ± 0.0055, about 4 sigma. The
  published H17 chart does double against the ace, so the rule is conditioned
  on the upcard rather than removed.

  The aggregate effect is small and worth stating plainly: hard 11 versus an
  ace is roughly 0.25% of hands, so overall edge moves by about 0.003
  percentage points — inside run-to-run noise at 500k hands. This corrects a
  reference chart people read; it does not meaningfully change results.

### Added
- `testBasicStrategyFullChart` asserts all 250 chart cells (17 hard totals and
  8 soft totals against 10 upcards) against the published table, plus the
  fallbacks that apply once doubling is illegal. The existing test
  spot-checked 8 cells, which is how the hard-11 error survived. Verified
  non-vacuous by mutation: flipping hard 12 vs 3 makes it fail.

## 1.7.0 — 2026-08-20

### Added
- **Complete Illustrious 18** in `CountingAgent` (pair-split 10,10 vs 5/6 skipped — the C++ engine has no split). Insurance stays take at TC ≥ +3.
- **Fab Four** surrender deviations when `Surrender` is legal: 14 vs 10 (≥ +3), 15 vs 9 (≥ +2), 15 vs 10 (≥ 0), 16 vs 9 (≥ −1).
- Shared `IndexPlay` table: `CountingAgent::indexPlays()` / `exportIndexPlays()`. `decide()` loops that table so tests and the CLI cannot drift.
- CLI **`blackjack indices`** (alias `index`) — text table by default, `--json` dumps the array.
- Pages table: **index-aware hints** (`countAction`; shows `stand · index` when it differs from basic), off-book counter vs the counting play, **H17 checkbox** on Play and the EV lab (default S17), **Indices** tab (table + drill), last-12 W/L/P `#history`.
- Web engine: `indexAction`, `countAction`, `h17DealerDone`, `INDEX_PLAYS`.

### Fixed
- 16 vs 9 stand index is TC ≥ **5** (was 4).
- 13 vs 2 hits only when TC **< −1** (stand at −1, matching I18).

### Changed
- Version string `kVersion` → `1.7.0`

### Documented
- **DAS** (double after split except aces) was already enabled on the Pages table.

## 1.6.0 — 2026-08-20

### Added
- **Wonging** — the counting agent wagers 0 when the true count is ≤ −1 (hand still dealt so the count moves).
- **`ev-grid`** — stand EV table for hard 5–20 vs 2–A (`--json` supported).
- Pages table: **pair split** (one split; aces get one card), **true-count bet spread**, session W/L/P, off-book counter, shoe penetration bar.

### Changed
- Version string `kVersion` → `1.6.0`

## 1.5.0 — 2026-08-20

### Added
- **GitHub Pages table** in `docs/` — play a 6-deck S17 game in the browser (hit/stand/double/surrender/insurance), Hi-Lo with a hidden hole card, basic-strategy hints, infinite-deck EV lab, and a count drill.
- **JSON strategy export** — `blackjack export-chart basic --format json`.
- Node tests for the web engine (`tests/web_engine.test.js`).

### Changed
- Version string `kVersion` → `1.5.0`

## 1.4.0 — 2026-08-20

### Added
- **Insurance** when the dealer shows an Ace (`Rules::allowInsurance`). US peek: taking or declining insurance looks at the hole card for blackjack; even money on a player natural locks in +1. The counter takes insurance at true count ≥ +3.
- **Infinite-deck EV table** — `blackjack ev --player 16 --dealer 10 [--soft]` prints stand / hit / double / surrender values.
- **Bankroll path** — `blackjack ruin --bankroll 200 --hands 20000` runs the counting agent until the units run out (or the hand cap).
- CLI rule flags: `--no-surrender`, `--no-insurance`, `--penetration F`.

### Changed
- Version string `kVersion` → `1.4.0`
- `evaluate` / `evaluateCounting` resolve the insurance offer before play so Ace-up dealer blackjacks are not played as live hands.

## 1.3.0 — 2026-08-20

### Fixed
- **Hole card counting** — the dealer's face-down card is no longer added to the Hi-Lo running count until it is turned up (naturals, busts, and dealer play-out). Index plays now use the post-deal true count; the bet still uses the pre-deal count.

### Added
- **Late surrender** — `Action::Surrender` (−0.5 units) on the opening two-card decision when `Rules::allowSurrender` is set (default on). Basic strategy surrenders hard 16 vs 9/10/A and hard 15 vs 10.
- **Edge standard error** — `Stats::edgeStderr()` and `edge_stderr` in `--json` output.
- `Deck::deal(bool counted)` / `Deck::count` / `Deck::hiLoValue` for correct unseen-card handling.
- Interactive play accepts `r` to surrender.

### Changed
- Version string `kVersion` → `1.3.0`
- Tabular Q-rows are 4-wide (Stand/Hit/Double/Surrender). Loader still accepts 1.2 3-value policy files.
- Rules line prints surrender on/off.

## 1.2.0

### Added
- **SARSA agent** (`SarsaAgent`) — on-policy TD control, CLI name `sarsa`
- **Expected SARSA agent** (`ExpectedSarsaAgent`) — lower-variance on-policy TD
  via ε-greedy expectation bootstrap; CLI names `esarsa` / `expected-sarsa`
- **HTML strategy chart export** — `export-chart --format html` writes a
  self-contained, colour-coded HTML table (inline CSS)
- **JSON CLI mode** — global `--json` on `train`, `eval`, `compare`, `demo`,
  and `version` for machine-readable summaries
- **Training progress** — `--progress` (every 10%) or `--progress-every N`
  prints episode progress to stderr during self-play
- **Parallel evaluation** in `compare` / `demo` via `std::thread` (each thread
  owns its own `Environment`; agents are read-only during scoring)
- Unit tests for SARSA, Expected SARSA, HTML export, and learning-beats-random
  coverage for the new agents

### Changed
- Version string `kVersion` → `1.2.0`
- Interactive menu lists SARSA and Expected SARSA training options
- README / DESIGN docs updated for the new agents and CLI flags

### Not in this release
- Split hands and insurance remain out of scope (see DESIGN.md simplifications);
  prioritised solid TD agents + export/CLI over a half-broken ruleset expansion
