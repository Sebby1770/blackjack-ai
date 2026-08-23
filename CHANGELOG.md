# Changelog

## 1.2.1

### Fixed
- **Basic strategy doubled hard 11 against a dealer ace.** The table is
  documented as multi-deck S17, where the published play against an ace is to
  hit: taking one card for double stakes loses to hitting there. Measured on
  this engine over 508,415 qualifying hands per branch, doubling returns
  +0.1334 and hitting +0.1444 — a 0.0109 ± 0.0055 EV gap, about 4 sigma.
  Every other cell of the chart already matched the published table.

  Aggregate effect is small and honestly reported: hard 11 versus an ace is
  roughly 0.25% of hands, so overall edge moves by ~0.003 percentage points,
  which is well inside run-to-run noise at 500k hands. This is a correctness
  fix to a reference chart people read, not an edge improvement.
- Added `testBasicStrategyFullChart`, asserting all 250 cells (17 hard totals
  and 8 soft totals x 10 upcards) against the published chart, plus the
  no-double fallbacks. The previous test spot-checked 8 cells, which is how
  the hard-11 error survived. Verified non-vacuous by mutation: flipping hard
  12 vs 3 in the implementation makes it fail.

- **The Hi-Lo count included the dealer's hole card before it was ever shown.**
  `Deck::deal()` added every card to the running count the moment it left the
  shoe, including the face-down hole card. When the player busts the dealer
  scoops the bet without exposing that card, so the simulated counter was
  using information a real counter never sees. Measured over 40 player-bust
  hands, 29 had a polluted count (the rest drew hole cards tagged 0, where
  counting is a no-op).

  Face-down cards are now dealt with `Deck::dealHidden()` and only enter the
  count via `Deck::reveal()`, called when the dealer actually turns the card
  over — on a natural, or before playing the hand out. Play and betting
  decisions are unaffected in shape; the counting agent's simulated edge drops
  (roughly halved across four 200k-hand seeds), which is the point: the old
  number was optimistic because it leaked information.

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
