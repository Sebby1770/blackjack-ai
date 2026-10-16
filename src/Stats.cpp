#include "blackjack/Stats.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace blackjack {

void Stats::recordRound(const RoundRecord& r) {
    if (!std::isfinite(r.net) || !std::isfinite(r.openingBet) ||
        !std::isfinite(r.totalStake) || !std::isfinite(r.insuranceStake) ||
        r.openingBet < 0.0 || r.totalStake < 0.0 || r.insuranceStake < 0.0) {
        throw std::invalid_argument("round records need finite, non-negative stakes");
    }
    ++hands;
    ++openBatchHands;
    if (r.openingBet == 0.0) {
        if (r.net != 0.0 || r.totalStake != 0.0)
            throw std::invalid_argument("a sat-out round cannot win, lose, or stake");
        return;
    }

    ++roundsWagered;
    bankroll += r.net;
    openingWagered += r.openingBet;
    totalWagered += r.totalStake;
    insuranceWagered += r.insuranceStake;
    sumNetSq += r.net * r.net;
    sumNetStake += r.net * r.totalStake;
    sumStakeSq += r.totalStake * r.totalStake;
    openBatchNet += r.net;
    openBatchStake += r.totalStake;
    if (r.net > 0.0) {
        ++wins;
        if (r.natural) ++blackjacks;
    } else if (r.net < 0.0) {
        ++losses;
    } else {
        ++pushes;
    }
}

void Stats::record(double reward, bool playerBlackjack) {
    record(reward, playerBlackjack, 1.0);
}

void Stats::record(double reward, bool playerBlackjack, double totalStake) {
    RoundRecord r;
    r.net = reward;
    r.totalStake = totalStake;
    r.natural = playerBlackjack;
    recordRound(r);
}

void Stats::endBatch() {
    if (openBatchHands == 0) return;
    const double n = static_cast<double>(openBatchHands);
    ++batches;
    batchedHands += openBatchHands;
    batchNetSq += openBatchNet * openBatchNet;
    batchNetHands += openBatchNet * n;
    batchHandsSq += n * n;
    batchNetStake += openBatchNet * openBatchStake;
    batchStakeSq += openBatchStake * openBatchStake;
    openBatchHands = 0;
    openBatchNet = 0.0;
    openBatchStake = 0.0;
}

void Stats::merge(const Stats& o) {
    hands += o.hands;
    roundsWagered += o.roundsWagered;
    wins += o.wins;
    losses += o.losses;
    pushes += o.pushes;
    blackjacks += o.blackjacks;
    bankroll += o.bankroll;
    openingWagered += o.openingWagered;
    totalWagered += o.totalWagered;
    insuranceWagered += o.insuranceWagered;
    sumNetSq += o.sumNetSq;
    sumNetStake += o.sumNetStake;
    sumStakeSq += o.sumStakeSq;
    batches += o.batches;
    batchedHands += o.batchedHands;
    batchNetSq += o.batchNetSq;
    batchNetHands += o.batchNetHands;
    batchHandsSq += o.batchHandsSq;
    batchNetStake += o.batchNetStake;
    batchStakeSq += o.batchStakeSq;
    openBatchHands += o.openBatchHands;
    openBatchNet += o.openBatchNet;
    openBatchStake += o.openBatchStake;
}

double Stats::edgeStderr() const {
    const double n = static_cast<double>(hands);
    const double m = edgePerHand();
    if (clustered()) {
        // Cluster-robust SE of a ratio mean with unequal cluster sizes:
        // sqrt(B/(B-1) Σ(Y_b - m n_b)²) / N. For equal batches this is the
        // standard deviation of the batch means over sqrt(B).
        const double b = static_cast<double>(batches);
        const double resid = std::max(
            0.0, batchNetSq - 2.0 * m * batchNetHands + m * m * batchHandsSq);
        return std::sqrt(b / (b - 1.0) * resid) / n;
    }
    if (hands < 2) return 0.0;
    // Sit-outs are rounds with y = 0, so Σy² already covers every round.
    const double var = std::max(0.0, (sumNetSq - n * m * m) / (n - 1.0));
    return std::sqrt(var / n);
}

double Stats::returnOnWagerStderr() const {
    if (totalWagered <= 0.0) return 0.0;
    const double r = returnOnWager();
    if (clustered()) {
        const double b = static_cast<double>(batches);
        const double resid = std::max(
            0.0, batchNetSq - 2.0 * r * batchNetStake + r * r * batchStakeSq);
        return std::sqrt(b / (b - 1.0) * resid) / totalWagered;
    }
    const double resid =
        std::max(0.0, sumNetSq - 2.0 * r * sumNetStake + r * r * sumStakeSq);
    return std::sqrt(resid) / totalWagered;
}

std::string Stats::uncertaintyMethod() const {
    return clustered() ? "independent-batch-cluster" : "per-round-iid";
}

std::string Stats::summary() const {
    std::ostringstream os;
    os << std::fixed << std::setprecision(2)
       << "hands=" << hands;
    if (roundsSatOut() > 0) os << "  wagered=" << roundsWagered;
    os << "  win%=" << (winRate() * 100.0)
       << "  W/L/P=" << wins << "/" << losses << "/" << pushes
       << "  bankroll=" << bankroll
       << std::setprecision(4)
       << "  edge/hand=" << edgePerHand()
       << " [95% CI " << edgeCi95Low() << ", " << edgeCi95High() << "]"
       << "  ret/wager=" << returnOnWager();
    return os.str();
}

} // namespace blackjack
