# Design notes

This document explains how the project is put together and why the key
decisions were made. It complements the inline comments in the headers.

## Goals

1. A correct, well-factored Blackjack engine in idiomatic C++17.
2. Five reinforcement-learning agents that learn good play from self-play alone
   (Q-Learning, Double Q-Learning, SARSA, Expected SARSA, Monte Carlo), with
   late surrender, insurance, multi-hand split play, and both US-peek and
   European no-hole-card dealing represented by one shared environment.
3. A hand-coded basic-strategy benchmark to measure them against.
4. Reproducible, scriptable evaluation with CSV/SQL persistence (`--seed`),
   machine-readable `--json` summaries, and HTML strategy-chart export.

## Architecture

The codebase is a small layered design — primitives at the bottom, the rules in
the middle, policies on top, and a thin CLI on the side.

```
            ┌────────────────────────── main.cpp (CLI) ──────────────────────────┐
            │  interactive menu · train · eval · compare · export-chart · demo    │
            └─────────────────────────────────┬───────────────────────────────────┘
                                              │
          ┌───────────────────────┼───────────────────┬──────────────┐
          │                        │                   │              │
   evaluate()/watch()       Agent (interface)     strategyChart   StatsStore
   evaluateCounting()   ┌───────┬──┴──────┬─────────┐ + agreement  (CSV + SQLite)
   playInteractive()    │       │         │         │ + export
          │      TabularAgent  Basic-  Counting  RandomAgent
          │   ┌─────┼─────┬──────┬────────┐   Strategy  Agent
          │  QLearn DoubleQ SARSA Expected  MonteCarlo
          │  Agent  Agent   Agent SARSA     Agent
          │
   ┌──────┴──────────── Environment ─────────────┐   ← all rules live here
   │  reset() / step(action) → {state, reward}   │   ← Rules configure it
   │  trueCount()  (Hi-Lo, for the counter)      │
   └──────────────┬──────────────┬───────────────┘
                  │              │
                Deck           Hand
            (+ Hi-Lo count)      │
                  └──── Card ────┘
```

**Why a single `Environment`?** Blackjack rules are easy to get subtly wrong
(soft aces, when doubling is legal, dealer draw rules, naturals). Putting them
in exactly one Gym-style class means the human game, the evaluator, and both
learners all exercise the same code — there is no second implementation to drift
out of sync.

**Why `TabularAgent` as a base?** Q-Learning, Double Q-Learning, SARSA, Expected
SARSA, and Monte Carlo differ only in *how* they update the table(s). Sharing the
table, the greedy / ε-greedy policies, `expectedEpsilonGreedyQ`, and save/load
keeps each agent down to just its learning rule. Double Q keeps two internal
tables and syncs their average into the base `q_` so `act()` / `save()` stay
compatible with the single-table format.

### Double Q-Learning

Standard Q-Learning's bootstrap target `max_a' Q(s', a')` is a source of
positive bias: the same noisy estimates both choose and evaluate the next action.
Double Q-Learning (Hasselt, 2010) stores two tables `QA` and `QB`. On each
transition, one table is picked at random to update; the *other* scores the
greedy action chosen from the updating table:

```
with probability 1/2:
    a* = argmax_a' QA(s', a')
    QA(s,a) ← QA(s,a) + α [ r + γ QB(s', a*) − QA(s,a) ]
else: roles of QA / QB swapped
```

ε-greedy selection and the final greedy policy use `(QA + QB) / 2`. That average
is what the standard tabular save format stores; `saveDual` / `loadDual` persist
both tables for continued dual training.

### SARSA and Expected SARSA

**SARSA** is on-policy TD control: the bootstrap uses the *next action actually
chosen* under the current ε-greedy policy,
`Q(s,a) ← Q(s,a) + α [ r + γ Q(s′,a′) − Q(s,a) ]`. As ε anneals to 0 the
behaviour policy becomes greedy, so the learned Q converges toward the optimal
action values without the off-policy max operator.

**Expected SARSA** replaces the sampled `Q(s′,a′)` with the expectation under the
same ε-greedy policy:
`E[Q] = (1−ε)·max_a′ Q(s′,a′) + ε·mean_a′ Q(s′,a′)` (implemented as
`TabularAgent::expectedEpsilonGreedyQ`). Lower variance than SARSA; still
on-policy. When ε = 0 this collapses to the Q-Learning target.

### Policy agreement

`policyAgreement(learned, basic)` enumerates the decision grid
(hard totals 4–21 × dealer 2–A × soft/hard × canDouble) and returns the fraction
of states where both agents pick the same legal greedy action. It is a cheap,
interpretable proxy for "how close did the learner get to textbook play" that
does not require millions of evaluation hands.

### JSON CLI and training progress

`version` / `train` / `eval` / `compare` / `demo` / `ev` / `ev-grid` / `ruin`
accept `--json` and emit a single JSON object (agents array for multi-agent
commands) suitable for scripting. Each object starts with `"version"`,
`"command"` and `"rules"` (`rulesToJson`), so a result can never be separated
from the table it was measured on; `indices --json` stays a bare array.
Numbers are written as the shortest decimal that reads back exactly
(`jsonNumber`), so `"penetration": 0.2` compares equal to the requested rule.

Every command declares the flags it accepts (`CommandSpec` in `main.cpp`).
Anything else is a usage error with exit 2 — an unknown option (with a
did-you-mean hint within two edits), a stray positional, or `--json` on a
command without JSON output — so a typo never silently runs the defaults.
Runtime failures (an unreadable policy, an unwritable `--out`) exit 1. Progress
during self-play is optional (`--progress` ≈ every 10 %, or `--progress-every N`)
and writes to **stderr** so stdout stays clean for `--json` pipelines.

### Parallel evaluation

`compare` and `demo` score agents with independent `std::thread`s. Each call to
`evaluate` owns its own `Environment`; agents are not mutated during scoring, so
there are no data races. Training remains sequential (shared RNG/config
simplicity).

## Accounting and uncertainty

`Stats` (see `Stats.hpp`) keeps two denominators apart:

- **hands** — rounds observed, including rounds the counter sat out with no
  bet. `edgePerHand() = net / hands` is what a seat at the table earns per
  round dealt.
- **roundsWagered** — rounds with money down. Wins, losses and pushes are
  counted over these only, so `winRate() = wins / roundsWagered`, and
  `returnPerWageredRound() = net / roundsWagered`.

Stakes are tracked separately as `openingWagered`, `insuranceWagered` and
`totalWagered` (opening + double/split extra + insurance; even money is a
payout election, not a stake). `returnOnWager() = net / totalWagered` is the
house-edge-style figure `BENCHMARK_PROTOCOL.md` asks for.

**Batches.** Rounds dealt from one shoe are not independent: they share its
composition, and the counter's bets depend on it. `evaluate()` and
`evaluateCounting()` therefore deal `ceil(hands / 10000)` batches, batch *b*
from a fresh `Environment(rules, batchSeed(seed, b))`, where `batchSeed` is
the low 32 bits of SplitMix64(`seed << 32 | b`). With per-batch net `Y_b`,
rounds `n_b`, stake `W_b`, `B` batches, `N = Σn_b`, mean `m = ΣY_b / N` and
`R = ΣY_b / ΣW_b`:

```
SE(edge)            = sqrt( B/(B-1) · Σ_b (Y_b − m·n_b)² ) / N
SE(return on wager) = sqrt( B/(B-1) · Σ_b (Y_b − R·W_b)² ) / ΣW_b
95% CI              = estimate ± 1.96 · SE
```

These are the cluster-robust (ratio-estimator) standard errors; for equal
batches the first is the standard deviation of batch means over `sqrt(B)`.
`Stats` stores only running sums (`ΣY_b²`, `ΣY_b·n_b`, `Σn_b²`, `ΣY_b·W_b`,
`ΣW_b²`), so `merge()` is a plain sum. With fewer than two batches it falls
back to the per-round sample SE, `sqrt(Σ(y − m)² / (N − 1)) / sqrt(N)` and
`sqrt(Σ(y − R·w)²) / Σw`, and `uncertaintyMethod()` says
`per-round-iid` instead of `independent-batch-cluster`. With only a handful of
batches the SE is itself rough (B − 1 degrees of freedom): treat a 3-batch
`demo` interval as indicative, a 200-batch `compare` interval as a
measurement.

Agents scored with the same seed see the same batch shoes, so `compare`'s
flat agents are still a paired comparison. `scripts/benchmark.py` adds the
between-training-seed Student-t interval on top; the within-seed SE above
covers only evaluation noise.

**Shoe exhaustion.** If a shoe runs dry mid-round (possible with one deck and
a low cut card), `Environment::draw()` rebuilds it without the cards still on
the table, so no physical card appears twice in a round; a hidden hole card
from the retired shoe is not counted against the new shoe.

## The MDP

| Element | Choice |
| ------- | ------ |
| State   | `(playerTotal, dealerUpValue, usableAce, canDouble, pairValue, fromSplit, pendingHands, splitOriginValue)` |
| Actions | `Stand`, `Hit`, `Double`, `Surrender`, `Split` |
| Reward  | Incremental betting-unit cash flow; sum every transition reward for the round |
| Discount| `γ = 1` (episodic, undiscounted — hands are short) |

`canDouble` is part of the state (not just an action mask) so the agents can
learn a *different* value for a hand on the opening decision versus the same
total reached after hitting — doubling is only legal on the first two cards.

The state space is still small and sparse enough for a hash-indexed table. Split
context is bounded by the configured hand limit, so no function approximation is
needed for the shipped rules.

### Reward & return

Rewards are cash flows rather than a single terminal label. A bust pays the
current wager immediately, doubling changes the wager and settles that box, and
the final dealer comparison settles every remaining live box. `Split` itself has
zero immediate reward but creates another wager. Monte Carlo stores each
transition reward and updates first visits with a return-to-go, preserving the
credit assignment across split hands and partial settlements.

### Dealer hole-card timing and wager liability

`Rules::holeCardRule` selects one of two real table procedures:

- `UsPeek` (the backward-compatible default) deals a face-down dealer card on
  the opening deal. A ten or ace is checked for blackjack before player action,
  and that card joins the Hi-Lo count only when revealed.
- `EuropeanNoHoleCard` deals only three opening cards. Player hits, doubles,
  and split-box draws therefore consume cards before the dealer receives a
  second card. Insurance remains unresolved until that card is dealt.

If the delayed card completes dealer blackjack,
`DealerBlackjackRule::LoseAllBets` collects every split/double wager.
`OriginalBetsOnly` (OBO) instead collects one original unit and returns added
money. Each internal `PlayerHand` tracks its share of the original wager, so
resplits and doubles settle correctly without changing the learner's compact
state or the stable five-action policy format. Optional money on a busted box is
held provisionally until any delayed natural is resolved, then either returned
under OBO or charged once.

The rules-aware basic agent suppresses the affected wager-increasing ENHC plays
against an unresolved ten/ace (with an A,A-vs-10 exception). OBO keeps
the US-peek action strategy because extra wagers are protected. The infinite-
deck EV helper also conditions US decisions on a successful peek and prices
traditional ENHC versus OBO double liability separately.

## Card counting

`CountingAgent` is the one agent that ends up ahead of the house in
simulation, under the modelled rules and observer assumptions below. The shoe
(`Deck`) keeps a Hi-Lo **running count** of every card dealt since the last
shuffle; `Environment` exposes it and the derived **true count** (running ÷ decks
remaining). The agent then does two things:

- **Bet spread.** It bets the table minimum until the true count clears the
  break-even point (~+1, since each +1 TC is worth roughly +0.5 %), then ramps
  1×→12×. This is where essentially all of a counter's edge comes from.
- **Index deviations.** The full "Illustrious 18" rows expressible by the
  engine, including 10,10 split deviations versus 5/6, plus the Fab Four
  surrender rows. Insurance is handled separately at TC ≥ +3. A Fab Four row
  decides both sides of its index: below the threshold the agent does not
  surrender, even where basic strategy would (16 vs 9 below −1, 15 vs 10
  below 0). A pair that basic strategy splits is played as a pair, so only the
  10,10 rows apply to it; the hand-total rows (16 vs 10, 16 vs 9, 12 vs 2...)
  are for totals that are not being split.

Because counting needs information beyond a single hand (the shoe's count), it is
driven by `evaluateCounting`, which reads the true count *before* each deal to
size the bet, rather than the count-blind `evaluate`. That pre-deal count comes
from `Environment::nextBetTrueCount()`, which is zero when the cut card has come
out: the next round is dealt from a fresh shoe, so a bet sized off the old
shoe's count would be wagering on cards that are about to be reshuffled.

In a US game the dealer's hole card is deliberately hidden from the running
count until reveal. In ENHC no second card exists yet; it is dealt and counted
only after player action.

Observer assumptions (state them beside any counting result, per
`BENCHMARK_PROTOCOL.md`): the counter sees only its own box and the dealer's
cards; the US hole card is turned over and counted at the end of every round,
including after the player busts or surrenders; under ENHC the dealer's second
card is drawn after a full bust only when insurance or OBO liability needs it;
the simulated counter keeps its seat while it sits out at TC ≤ −1 ("wonging"
with no table-hopping cost); and there are no table limits, shuffle-up
countermeasures, or player errors. The count is an evaluator-side feature rather than
part of the compact tabular state, so learned agents remain reproducible while
the counting agent can still size bets and apply indices.

## Strategy charts

`strategyChart(const Agent&)` renders any policy as the canonical grid by querying
`agent.act()` for every (player total, dealer up-card) cell with a fresh two-card
hand. Because it only depends on the `Agent` interface, the same function visualises
a hand-coded table or a learned Q-table — which is what lets you watch Monte Carlo
rediscover basic strategy.

## Deliberate simplifications

- **Compact split context.** The state records pair value, split origin, and the
  number of pending boxes, but not the complete shoe composition or every other
  hand's cards. This keeps the table tractable; the environment still performs
  exact per-hand settlement and exposes the full rules through `Rules`.
- **Late surrender is original-hand only.** Split boxes can hit, double (when
  DAS is enabled), or stand, but cannot surrender. ENHC does not offer late
  surrender against a ten/ace because dealer blackjack is still unresolved.
- **Configurable rules, sensible defaults.** Deck count, S17/H17, blackjack
  payout, actions, dealer-card timing/liability, and shoe penetration live in
  `Rules`; the defaults remain a common 6-deck, S17, 3:2 US-peek game with 80 %
  penetration.
- **Even-money payouts** except naturals (3:2). Keeps the RL reward signal
  clean while still rewarding blackjacks correctly.
- **Tabular, not neural.** The state space is small enough that a table is both
  optimal and interpretable. A DQN is on the roadmap as a generalisation study.

## Reproducibility

Every randomised component (shoe, exploration) is seeded. Training and
evaluation use fixed seeds by default, so `compare` produces the same numbers
run to run, and evaluation deals identical hands to each agent for a fair
head-to-head. The CLI exposes this as `--seed N` on train / eval / compare /
chart / export-chart / watch / demo / play; the value is forwarded into
`Environment(rules, seed)` (and thus `Deck`) and each agent's exploration RNG
(`seed +` a small per-agent offset).

## Extending it

- **New agent:** subclass `Agent` (or `TabularAgent`) and implement `act()` /
  `train()`. It immediately works with `evaluate`, `watch`, `strategyChart`,
  `policyAgreement`, `exportStrategyChart`, and the CLI.
- **Rule change:** add a field to `Rules`; honour it in `Environment` only.
- **New metric:** add a field to `Stats` (and to `merge()`), a key in
  `statsToJsonObject`, and a column in `Persistence` / `sql/schema.sql` (new
  SQLite columns go in `kV2Columns`-style migrations so old rows survive).
- **New CLI flag:** register it in the command's `CommandSpec`, or the
  validator rejects it.
