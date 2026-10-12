#include "blackjack/Analyzer.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "blackjack/CountingAgent.hpp"
#include "blackjack/Environment.hpp"

namespace blackjack {
namespace {

constexpr double P_TEN = 4.0 / 13.0;
constexpr double P_RANK = 1.0 / 13.0;

int addCard(int total, bool& soft, int v) {
    // `soft` means an existing ace is still valued at 11. A new ace beside a
    // usable ace contributes 1 without consuming that softness (A,A,6 is soft
    // 18); beside a hard hand it becomes 11 only when that does not bust.
    if (v == 11) {
        if (soft) {
            total += 1;
        } else if (total + 11 <= 21) {
            total += 11;
            soft = true;
        } else {
            total += 1;
        }
        return total;
    }

    total += v;
    if (total > 21 && soft) {
        total -= 10;
        soft = false;
    }
    return total;
}

// pOut[0..4] = P(dealer 17..21), pOut[5] = P(bust). Memoized on (total, soft).
using Dist = std::array<double, 6>;

Dist dealerFrom(int total, bool soft, bool h17, Dist memo[22][2], char seen[22][2]) {
    if (total > 21) {
        Dist p{};
        p[5] = 1.0;
        return p;
    }
    if (total > 17 || (total == 17 && !(h17 && soft))) {
        Dist p{};
        p[static_cast<std::size_t>(total - 17)] = 1.0;
        return p;
    }
    const int idx = std::max(0, std::min(21, total));
    const int sidx = soft ? 1 : 0;
    if (seen[idx][sidx]) return memo[idx][sidx];

    Dist p{};
    auto mix = [&](int v, double w) {
        bool s = soft;
        int t = addCard(total, s, v);
        Dist q = dealerFrom(t, s, h17, memo, seen);
        for (int i = 0; i < 6; ++i) p[static_cast<std::size_t>(i)] += w * q[static_cast<std::size_t>(i)];
    };
    for (int v = 2; v <= 9; ++v) mix(v, P_RANK);
    mix(10, P_TEN);
    mix(11, P_RANK);
    seen[idx][sidx] = 1;
    memo[idx][sidx] = p;
    return p;
}

struct DealerModel {
    Dist nonBlackjack{}; // unnormalised; sums to 1 - blackjack
    double blackjack = 0.0;
};

DealerModel dealerModel(int up, bool h17) {
    Dist memo[22][2]{};
    char seen[22][2]{};
    DealerModel model;
    auto hole = [&](int value, double probability) {
        const bool natural = (up == 11 && value == 10) ||
                             (up == 10 && value == 11);
        if (natural) {
            model.blackjack += probability;
            return;
        }
        bool soft = (up == 11);
        const int total = addCard(up, soft, value);
        const Dist outcome = dealerFrom(total, soft, h17, memo, seen);
        for (std::size_t i = 0; i < outcome.size(); ++i)
            model.nonBlackjack[i] += probability * outcome[i];
    };
    for (int value = 2; value <= 9; ++value) hole(value, P_RANK);
    hole(10, P_TEN);
    hole(11, P_RANK);
    return model;
}

double vsDealer(int player, const std::array<double, 6>& d) {
    if (player > 21) return -1.0;
    double ev = 0.0;
    ev += d[5];                         // dealer bust => +1
    for (int t = 17; t <= 21; ++t) {
        const double pt = d[static_cast<std::size_t>(t - 17)];
        if (player > t) ev += pt;
        else if (player < t) ev -= pt;
    }
    return ev;
}

double decisionOutcome(int player, const DealerModel& dealer, bool afterPeek) {
    if (!afterPeek) return vsDealer(player, dealer.nonBlackjack) - dealer.blackjack;
    const double nonBlackjack = 1.0 - dealer.blackjack;
    return nonBlackjack > 0.0
        ? vsDealer(player, dealer.nonBlackjack) / nonBlackjack
        : -1.0;
}

} // namespace

ActionEV infiniteDeckEV(int playerTotal, int dealerUp, bool soft,
                        const Rules& rules) {
    ActionEV ev;
    if (playerTotal < 4) playerTotal = 4;
    if (playerTotal > 21) {
        ev.stand = ev.hit = ev.doubleDown = -1.0;
        return ev;
    }
    if (dealerUp < 2) dealerUp = 2;
    if (dealerUp > 11) dealerUp = 11;

    const DealerModel dealer = dealerModel(dealerUp, rules.dealerHitsSoft17);
    const bool afterPeek = rules.holeCardRule == HoleCardRule::UsPeek;
    ev.stand = decisionOutcome(playerTotal, dealer, afterPeek);
    const bool surrenderLegal = rules.allowSurrender &&
        (afterPeek || dealerUp < 10);
    ev.surrender = surrenderLegal ? -0.5 : ev.stand;

    // One-card hit, then stand.
    double hit = 0.0;
    auto take = [&](int v, double p) {
        bool s = soft;
        int t = addCard(playerTotal, s, v);
        if (t > 21) hit += p * -1.0;
        else hit += p * decisionOutcome(t, dealer, afterPeek);
    };
    for (int v = 2; v <= 9; ++v) take(v, P_RANK);
    take(10, P_TEN);
    take(11, P_RANK);
    ev.hit = hit;

    if (!rules.allowDouble) {
        ev.doubleDown = ev.stand;
    } else {
        double doubled = 0.0;
        auto doubleCard = [&](int value, double probability) {
            bool nextSoft = soft;
            const int total = addCard(playerTotal, nextSoft, value);
            if (total > 21) {
                doubled += probability * -2.0;
                return;
            }
            if (afterPeek) {
                doubled += probability * 2.0 *
                    decisionOutcome(total, dealer, true);
                return;
            }

            const double blackjackLoss =
                rules.dealerBlackjackRule ==
                        DealerBlackjackRule::OriginalBetsOnly
                    ? -1.0 : -2.0;
            doubled += probability *
                (2.0 * vsDealer(total, dealer.nonBlackjack) +
                 dealer.blackjack * blackjackLoss);
        };
        for (int value = 2; value <= 9; ++value) doubleCard(value, P_RANK);
        doubleCard(10, P_TEN);
        doubleCard(11, P_RANK);
        ev.doubleDown = doubled;
    }
    return ev;
}

BankrollPath simulateBankroll(const CountingAgent& agent, double bankroll,
                              long hands, const Rules& rules, unsigned seed) {
    BankrollPath path;
    path.start = bankroll;
    path.minBank = bankroll;
    path.maxBank = bankroll;
    Environment env(rules, seed);
    for (long i = 0; i < hands; ++i) {
        if (bankroll < 1.0) {
            path.ruinedAt = i;
            break;
        }
        const double tc = env.nextBetTrueCount();
        double unit = agent.sitOut(tc) ? 0.0 : agent.betUnits(tc);
        if (unit > bankroll) unit = std::floor(bankroll);
        if (unit > 0.0 && unit < 1.0) unit = 1.0;
        if (unit > bankroll) {
            path.ruinedAt = i;
            break;
        }

        Environment::Step step = env.reset(true);
        if (env.insuranceOffered()) {
            step = env.resolveInsurance(agent.takeInsurance(env.trueCount()));
        }
        double roundReward = step.reward;
        while (!step.done) {
            const Action a = agent.decide(step.state, step.legal, env.trueCount());
            step = env.step(a);
            roundReward += step.reward;
        }
        bankroll += roundReward * unit;
        path.hands = i + 1;
        path.minBank = std::min(path.minBank, bankroll);
        path.maxBank = std::max(path.maxBank, bankroll);
    }
    path.end = bankroll;
    return path;
}

} // namespace blackjack
