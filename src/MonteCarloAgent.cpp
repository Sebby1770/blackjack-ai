#include "blackjack/MonteCarloAgent.hpp"

#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <unordered_map>
#include <vector>

#include "blackjack/Environment.hpp"

namespace blackjack {

std::vector<double> MonteCarloAgent::returnsToGo(const std::vector<double>& rewards,
                                                  double gamma) {
    if (!std::isfinite(gamma) || gamma < 0.0 || gamma > 1.0)
        throw std::invalid_argument("Monte Carlo gamma must be in [0, 1]");
    std::vector<double> returns(rewards.size());
    double value = 0.0;
    for (std::size_t i = rewards.size(); i-- > 0;) {
        value = rewards[i] + gamma * value;
        returns[i] = value;
    }
    return returns;
}

void MonteCarloAgent::train(long episodes) {
    if (!std::isfinite(cfg_.gamma) || cfg_.gamma < 0.0 || cfg_.gamma > 1.0)
        throw std::invalid_argument("Monte Carlo gamma must be in [0, 1]");
    Environment env(cfg_.rules, cfg_.seed);
    std::mt19937 rng(cfg_.seed + 7);

    // Visit counts drive the incremental sample-average update.
    std::unordered_map<State, std::array<long, kActionCount>, StateHash> counts;

    struct SA { State s; Action a; double reward; };
    std::vector<SA> trajectory;

    for (long e = 0; e < episodes; ++e) {
        const double frac = episodes > 1 ? static_cast<double>(e) / (episodes - 1) : 1.0;
        const double eps  = cfg_.epsilonStart +
                            (cfg_.epsilonEnd - cfg_.epsilonStart) * frac;

        trajectory.clear();
        Environment::Step s = env.reset();
        while (!s.done) {
            const Action a = epsilonGreedy(s.state, s.legal, eps, rng);
            const State state = s.state;
            s = env.step(a);
            trajectory.push_back({state, a, s.reward});
        }
        std::vector<double> rewards;
        rewards.reserve(trajectory.size());
        for (const SA& transition : trajectory) rewards.push_back(transition.reward);
        const std::vector<double> returns = returnsToGo(rewards, cfg_.gamma);

        // First-visit Monte Carlo update.
        for (std::size_t i = 0; i < trajectory.size(); ++i) {
            bool firstVisit = true;
            for (std::size_t j = 0; j < i; ++j) {
                if (trajectory[j].s == trajectory[i].s &&
                    trajectory[j].a == trajectory[i].a) {
                    firstVisit = false;
                    break;
                }
            }
            if (!firstVisit) continue;

            const std::size_t ai = actionIndex(trajectory[i].a);
            const long n = ++counts[trajectory[i].s][ai];
            double& cell = q_[trajectory[i].s][ai];
            cell += (returns[i] - cell) / static_cast<double>(n);
        }

        if (cfg_.progressEvery > 0 &&
            ((e + 1) % cfg_.progressEvery == 0 || e + 1 == episodes)) {
            const long pct = episodes > 0 ? (100 * (e + 1)) / episodes : 100;
            std::cerr << "  [" << name() << "] progress: " << (e + 1) << "/"
                      << episodes << " (" << pct << "%)\n";
        }
    }
}

} // namespace blackjack
