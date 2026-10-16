#pragma once

#include <string>

namespace blackjack {

// One finished round as the evaluator saw it. Stakes are in betting units.
struct RoundRecord {
    double net = 0.0;            // round P&L, insurance included
    double openingBet = 1.0;     // 0 = the agent sat the round out
    double totalStake = 1.0;     // opening + double/split stake + insurance
    double insuranceStake = 0.0; // insurance side bet (even money is not a stake)
    bool   natural = false;      // the player was dealt a blackjack
};

// Running tally of an agent's results, with what was actually staked and how
// sure we are of the mean.
//
// `hands` counts every observed round, sit-outs included, so edgePerHand()
// keeps its meaning: net units per round at the table. Win/loss/push counts
// cover only the rounds with money down. Uncertainty comes from independent
// batches (endBatch() after each freshly seeded shoe) when there are at least
// two; otherwise it falls back to treating rounds as independent, which they
// are not within one shoe. docs/DESIGN.md, "Accounting and uncertainty", has
// the formulas.
struct Stats {
    long   hands            = 0;   // rounds observed, sit-outs included
    long   roundsWagered    = 0;   // rounds with a non-zero opening bet
    long   wins             = 0;   // over wagered rounds only
    long   losses           = 0;
    long   pushes           = 0;
    long   blackjacks       = 0;
    double bankroll         = 0.0; // net units won/lost
    double openingWagered   = 0.0; // opening bets
    double totalWagered     = 0.0; // opening + double/split extra + insurance
    double insuranceWagered = 0.0;

    // Per-round sums for the iid fallback (y = net, w = total stake).
    double sumNetSq      = 0.0;    // Σy²
    double sumNetStake   = 0.0;    // Σy·w
    double sumStakeSq    = 0.0;    // Σw²

    // Closed independent batches (Y_b = net, n_b = rounds, W_b = stake).
    long   batches          = 0;
    long   batchedHands     = 0;   // rounds inside closed batches
    double batchNetSq       = 0.0; // ΣY_b²
    double batchNetHands    = 0.0; // ΣY_b·n_b
    double batchHandsSq     = 0.0; // Σn_b²
    double batchNetStake    = 0.0; // ΣY_b·W_b
    double batchStakeSq     = 0.0; // ΣW_b²

    // The batch currently being recorded.
    long   openBatchHands = 0;
    double openBatchNet   = 0.0;
    double openBatchStake = 0.0;

    void recordRound(const RoundRecord& round);
    // Flat one-unit shorthands: a round staking 1 unit (or `totalStake`
    // after doubles and splits).
    void record(double reward, bool playerBlackjack = false);
    void record(double reward, bool playerBlackjack, double totalStake);
    // Close the current batch. Call once per independently seeded shoe.
    void endBatch();
    // Fold another tally into this one (sums are order-independent).
    void merge(const Stats& other);

    double edgePerHand() const { return hands ? bankroll / hands : 0.0; }
    double returnPerWageredRound() const {
        return roundsWagered ? bankroll / roundsWagered : 0.0;
    }
    double returnOnWager() const {
        return totalWagered > 0.0 ? bankroll / totalWagered : 0.0;
    }
    double winRate() const {
        return roundsWagered ? static_cast<double>(wins) / roundsWagered : 0.0;
    }
    long   roundsSatOut() const { return hands - roundsWagered; }
    // Average opening bet per observed round: 1.0 for flat agents, the
    // counter's spread (sit-outs at zero) otherwise.
    double avgBet() const { return hands ? openingWagered / hands : 0.0; }
    // Average money at risk per wagered round, doubles/splits/insurance in.
    double avgTotalStake() const {
        return roundsWagered ? totalWagered / roundsWagered : 0.0;
    }

    // Standard errors of edgePerHand() and returnOnWager().
    double edgeStderr() const;
    double returnOnWagerStderr() const;
    double edgeCi95Low() const  { return edgePerHand() - 1.96 * edgeStderr(); }
    double edgeCi95High() const { return edgePerHand() + 1.96 * edgeStderr(); }
    // "independent-batch-cluster" or "per-round-iid".
    std::string uncertaintyMethod() const;

    std::string summary() const;

private:
    bool clustered() const { return batches >= 2 && batchedHands == hands; }
};

} // namespace blackjack
