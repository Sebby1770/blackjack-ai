#include "blackjack/Game.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <string>

#include "blackjack/CountingAgent.hpp"
#include "blackjack/Environment.hpp"
#include "blackjack/Seeds.hpp"

namespace blackjack {

namespace {

// Play `hands` rounds as ceil(hands / kEvaluationBatchRounds) independent
// batches, closing a Stats batch after each.
template <typename PlayBatch>
Stats playBatches(long hands, const Rules& rules, unsigned seed, PlayBatch play) {
    Stats stats;
    for (long start = 0, batch = 0; start < hands;
         start += kEvaluationBatchRounds, ++batch) {
        Environment env(rules, batchSeed(seed, static_cast<std::uint64_t>(batch)));
        play(env, std::min(kEvaluationBatchRounds, hands - start), stats);
        stats.endBatch();
    }
    return stats;
}

} // namespace

Stats evaluate(const Agent& agent, long hands, const Rules& rules, unsigned seed) {
    return playBatches(hands, rules, seed, [&](Environment& env, long rounds,
                                               Stats& stats) {
        for (long i = 0; i < rounds; ++i) {
            Environment::Step step = env.reset();
            const bool natural = env.player().isBlackjack();
            double roundReward = step.reward;
            while (!step.done) {
                const Action a = agent.act(step.state, step.legal);
                step = env.step(a);
                roundReward += step.reward;
            }
            RoundRecord round;
            round.net = roundReward;
            round.totalStake = env.totalWager() + env.insuranceStake();
            round.insuranceStake = env.insuranceStake();
            round.natural = natural;
            stats.recordRound(round);
        }
    });
}

Stats evaluateCounting(const CountingAgent& agent, long hands, const Rules& rules,
                       unsigned seed) {
    return playBatches(hands, rules, seed, [&](Environment& env, long rounds,
                                               Stats& stats) {
        for (long i = 0; i < rounds; ++i) {
            // The bet is placed before the deal, off the count carried over
            // from earlier hands in the shoe -- or zero when the cut card has
            // come out and this round will be dealt from a fresh shoe.
            const double betTc = env.nextBetTrueCount();
            const double bet = agent.sitOut(betTc) ? 0.0 : agent.betUnits(betTc);

            Environment::Step step = env.reset(true);
            if (env.insuranceOffered()) {
                step = env.resolveInsurance(agent.takeInsurance(env.trueCount()));
            }
            const bool natural = env.player().isBlackjack();
            double roundReward = step.reward;
            while (!step.done) {
                // Index plays use the post-deal true count: the US hole is
                // hidden, while under ENHC the dealer's second card is not
                // dealt yet.
                const Action a = agent.decide(step.state, step.legal, env.trueCount());
                step = env.step(a);
                roundReward += step.reward;
            }
            // A sat-out round is still dealt (the shoe moves on) but stakes
            // nothing: openingBet 0 records it in hands only.
            RoundRecord round;
            round.net = roundReward * bet;
            round.openingBet = bet;
            round.totalStake = (env.totalWager() + env.insuranceStake()) * bet;
            round.insuranceStake = env.insuranceStake() * bet;
            round.natural = natural;
            stats.recordRound(round);
        }
    });
}

void watch(const Agent& agent, int hands, const Rules& rules, unsigned seed) {
    Environment env(rules, seed);
    for (int i = 0; i < hands; ++i) {
        std::cout << "\n--- Hand " << (i + 1) << "  (" << agent.name() << ") ---\n";
        Environment::Step s = env.reset();
        double roundReward = s.reward;
        std::cout << "Dealer shows: " << env.dealerUpCard().toString() << "\n";
        std::cout << "Player:       " << env.player().toString() << "\n";
        if (env.insuranceOffered()) {
            std::cout << "   -> decline insurance\n";
            s = env.resolveInsurance(false);
            roundReward += s.reward;
        }
        while (!s.done) {
            const Action a = agent.act(s.state, s.legal);
            std::cout << "   -> " << toString(a) << "\n";
            s = env.step(a);
            roundReward += s.reward;
            if (!s.done)
                std::cout << "Player:       "
                          << env.player().toString(false, env.playerHandCount() == 1)
                          << "\n";
        }
        const bool natural = env.playerHandCount() == 1; // split 21 isn't one
        for (std::size_t h = 0; h < env.playerHandCount(); ++h)
            std::cout << "Player " << (h + 1) << ":      "
                      << env.playerHand(h).toString(false, natural) << "  ("
                      << env.playerHandWager(h) << "x)\n";
        std::cout << "Dealer:       " << env.dealer().toString() << "\n";
        const char* r = roundReward > 0.0 ? "WIN" : (roundReward < 0.0 ? "LOSE" : "PUSH");
        std::cout << "Result: " << r << "  (" << roundReward << ")\n";
    }
}

void playInteractive(const Agent* advisor, const Rules& rules, unsigned seed) {
    Environment env(rules, seed);
    double bankroll = 0.0;

    std::cout << "\nInteractive Blackjack -- commands: [h]it  [s]tand  [d]ouble  "
                 "s[p]lit  [r] surrender  [q]uit\n"
                 "Dealer " << (rules.dealerHitsSoft17 ? "hits" : "stands on")
              << " soft 17. Blackjack pays " << payoutLabel(rules.blackjackPayout)
              << ".\n";
    std::cout << (rules.holeCardRule == HoleCardRule::UsPeek
                      ? "Dealer uses US peek.\n"
                      : (rules.dealerBlackjackRule ==
                                 DealerBlackjackRule::OriginalBetsOnly
                             ? "Dealer uses ENHC; added bets are protected (OBO).\n"
                             : "Dealer uses ENHC; all bets lose to blackjack.\n"));

    while (true) {
        Environment::Step s = env.reset(true);
        double roundReward = s.reward;
        std::cout << "\n=========================================\n";
        std::cout << "Dealer shows: " << env.dealerUpCard().toString() << "\n";
        std::cout << "Your hand:    " << env.player().toString() << "\n";

        if (env.insuranceOffered()) {
            std::cout << "Insurance? [y/N]: ";
            std::string ans;
            if (!std::getline(std::cin, ans)) return;
            const bool take = !ans.empty() && (ans[0] == 'y' || ans[0] == 'Y');
            s = env.resolveInsurance(take);
            roundReward += s.reward;
            if (take) std::cout << "Insurance " << (take ? "taken" : "declined") << ".\n";
        }

        if (s.done) {                                  // opening natural
            bankroll += roundReward;
            const char* msg = roundReward > 0.0 ? "Blackjack! You win"
                            : roundReward < 0.0 ? "Dealer has blackjack -- you lose"
                                             : "Both blackjack -- push";
            std::cout << msg << ".  Bankroll: " << bankroll << "\n";
        } else {
            while (!s.done) {
                if (advisor) {
                    std::cout << "(hint: " << toString(advisor->act(s.state, s.legal))
                              << ")  ";
                }
                std::cout << "Action [h/s/d/p/r/q]: ";
                std::string line;
                if (!std::getline(std::cin, line)) return;
                const char c = line.empty() ? 's' : line[0];

                if (c == 'q' || c == 'Q') {
                    std::cout << "Final bankroll: " << bankroll << "\n";
                    return;
                }

                Action a = Action::Stand;
                if (c == 'h' || c == 'H')      a = Action::Hit;
                else if (c == 'd' || c == 'D') a = Action::Double;
                else if (c == 'r' || c == 'R') a = Action::Surrender;
                else if (c == 'p' || c == 'P') a = Action::Split;

                if (a == Action::Double &&
                    std::find(s.legal.begin(), s.legal.end(), Action::Double) ==
                        s.legal.end()) {
                    std::cout << "Can't double now -- hitting instead.\n";
                    a = Action::Hit;
                }
                if (a == Action::Surrender &&
                    std::find(s.legal.begin(), s.legal.end(), Action::Surrender) ==
                        s.legal.end()) {
                    std::cout << "Can't surrender now -- standing instead.\n";
                    a = Action::Stand;
                }
                if (a == Action::Split &&
                    std::find(s.legal.begin(), s.legal.end(), Action::Split) ==
                        s.legal.end()) {
                    std::cout << "Can't split now -- standing instead.\n";
                    a = Action::Stand;
                }

                s = env.step(a);
                roundReward += s.reward;
                if (!s.done) {
                    std::cout << "Your hand " << (env.currentHandIndex() + 1) << "/"
                              << env.playerHandCount() << ": "
                              << env.player().toString(false,
                                                       env.playerHandCount() == 1)
                              << "\n";
                }
            }
            const bool natural = env.playerHandCount() == 1; // split 21 isn't one
            for (std::size_t h = 0; h < env.playerHandCount(); ++h)
                std::cout << "Your hand " << (h + 1) << ":  "
                          << env.playerHand(h).toString(false, natural) << "  ("
                          << env.playerHandWager(h) << "x)\n";
            std::cout << "Dealer hand:  " << env.dealer().toString() << "\n";
            bankroll += roundReward;
            const char* r = roundReward > 0.0 ? "You WIN"
                          : roundReward < 0.0 ? "You LOSE" : "PUSH";
            std::cout << r << "  (" << (roundReward > 0.0 ? "+" : "") << roundReward
                      << ").  Bankroll: " << bankroll << "\n";
        }

        std::cout << "Play another hand? [Y/n]: ";
        std::string line;
        if (!std::getline(std::cin, line)) return;
        if (!line.empty() && (line[0] == 'n' || line[0] == 'N')) {
            std::cout << "Final bankroll: " << bankroll << "\n";
            return;
        }
    }
}

} // namespace blackjack
