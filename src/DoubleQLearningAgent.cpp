#include "blackjack/DoubleQLearningAgent.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <tuple>
#include <vector>

#include "blackjack/Environment.hpp"

namespace blackjack {

double DoubleQLearningAgent::qAValue(const State& s, Action a) const {
    auto it = qA_.find(s);
    if (it == qA_.end()) return 0.0;
    return it->second[actionIndex(a)];
}

double DoubleQLearningAgent::qBValue(const State& s, Action a) const {
    auto it = qB_.find(s);
    if (it == qB_.end()) return 0.0;
    return it->second[actionIndex(a)];
}

double DoubleQLearningAgent::avgQ(const State& s, Action a) const {
    return 0.5 * (qAValue(s, a) + qBValue(s, a));
}

void DoubleQLearningAgent::syncAveraged(const State& s) {
    QRow& row = q_[s];
    for (std::size_t i = 0; i < kActionCount; ++i) {
        const double a = qA_.count(s) ? qA_[s][i] : 0.0;
        const double b = qB_.count(s) ? qB_[s][i] : 0.0;
        row[i] = 0.5 * (a + b);
    }
}

Action DoubleQLearningAgent::argmaxA(const State& s,
                                     const std::vector<Action>& legal) const {
    Action best = legal.empty() ? Action::Stand : legal.front();
    double bestV = -std::numeric_limits<double>::infinity();
    for (Action a : legal) {
        double v = qAValue(s, a);
        if (v > bestV) { bestV = v; best = a; }
    }
    return best;
}

Action DoubleQLearningAgent::argmaxB(const State& s,
                                     const std::vector<Action>& legal) const {
    Action best = legal.empty() ? Action::Stand : legal.front();
    double bestV = -std::numeric_limits<double>::infinity();
    for (Action a : legal) {
        double v = qBValue(s, a);
        if (v > bestV) { bestV = v; best = a; }
    }
    return best;
}

Action DoubleQLearningAgent::greedyAvg(const State& s,
                                       const std::vector<Action>& legal) const {
    Action best = legal.empty() ? Action::Stand : legal.front();
    double bestV = -std::numeric_limits<double>::infinity();
    for (Action a : legal) {
        double v = avgQ(s, a);
        if (v > bestV) { bestV = v; best = a; }
    }
    return best;
}

Action DoubleQLearningAgent::epsilonGreedyAvg(const State& s,
                                              const std::vector<Action>& legal,
                                              double eps,
                                              std::mt19937& rng) const {
    std::uniform_real_distribution<double> coin(0.0, 1.0);
    if (coin(rng) < eps) {
        std::uniform_int_distribution<std::size_t> pick(0, legal.size() - 1);
        return legal[pick(rng)];
    }
    return greedyAvg(s, legal);
}

void DoubleQLearningAgent::train(long episodes) {
    Environment env(cfg_.rules, cfg_.seed);
    std::mt19937 rng(cfg_.seed + 3);
    std::uniform_real_distribution<double> coin(0.0, 1.0);

    for (long e = 0; e < episodes; ++e) {
        const double frac  = episodes > 1 ? static_cast<double>(e) / (episodes - 1) : 1.0;
        const double eps   = cfg_.epsilonStart +
                             (cfg_.epsilonEnd - cfg_.epsilonStart) * frac;
        const double alpha = cfg_.alphaStart +
                             (cfg_.alphaEnd - cfg_.alphaStart) * frac;

        Environment::Step s = env.reset();
        while (!s.done) {
            const State  st = s.state;
            const Action a  = epsilonGreedyAvg(st, s.legal, eps, rng);
            Environment::Step ns = env.step(a);

            const bool updateA = coin(rng) < 0.5;
            double target = ns.reward;
            if (!ns.done) {
                if (updateA) {
                    // a* = argmax QA(s'); evaluate with QB
                    const Action aStar = argmaxA(ns.state, ns.legal);
                    target += cfg_.gamma * qBValue(ns.state, aStar);
                } else {
                    const Action aStar = argmaxB(ns.state, ns.legal);
                    target += cfg_.gamma * qAValue(ns.state, aStar);
                }
            }

            if (updateA) {
                double& cell = qA_[st][actionIndex(a)];
                cell += alpha * (target - cell);
            } else {
                double& cell = qB_[st][actionIndex(a)];
                cell += alpha * (target - cell);
            }
            syncAveraged(st);

            s = ns;
        }

        if (cfg_.progressEvery > 0 &&
            ((e + 1) % cfg_.progressEvery == 0 || e + 1 == episodes)) {
            const long pct = episodes > 0 ? (100 * (e + 1)) / episodes : 100;
            std::cerr << "  [" << name() << "] progress: " << (e + 1) << "/"
                      << episodes << " (" << pct << "%)\n";
        }
    }
}

bool DoubleQLearningAgent::saveDual(const std::string& path) const {
    if (path.empty()) return false;
    const std::filesystem::path destination(path);
    const std::filesystem::path temporary = destination.string() + ".tmp";
    std::ofstream f(temporary, std::ios::trunc);
    if (!f) return false;
    f << "# blackjack dual-q policy v3: playerTotal dealerUp usableAce canDouble "
         "pairValue fromSplit pendingHands splitOriginValue "
         "qAStand qAHit qADouble qASurrender qASplit "
         "qBStand qBHit qBDouble qBSurrender qBSplit\n";
    f << std::setprecision(std::numeric_limits<double>::max_digits10);
    // Union of states present in either table.
    std::unordered_map<State, bool, StateHash> seen;
    for (const auto& e : qA_) seen[e.first] = true;
    for (const auto& e : qB_) seen[e.first] = true;
    std::vector<State> states;
    states.reserve(seen.size());
    for (const auto& e : seen) states.push_back(e.first);
    std::sort(states.begin(), states.end(), [](const State& a, const State& b) {
        return std::tie(a.playerTotal, a.dealerUpValue, a.usableAce,
                        a.canDouble, a.pairValue, a.fromSplit,
                        a.pendingHands, a.splitOriginValue) <
               std::tie(b.playerTotal, b.dealerUpValue, b.usableAce,
                        b.canDouble, b.pairValue, b.fromSplit,
                        b.pendingHands, b.splitOriginValue);
    });
    for (const State& s : states) {
        f << s.playerTotal << ' ' << s.dealerUpValue << ' '
          << (s.usableAce ? 1 : 0) << ' ' << (s.canDouble ? 1 : 0) << ' '
          << s.pairValue << ' ' << (s.fromSplit ? 1 : 0) << ' '
          << s.pendingHands << ' ' << s.splitOriginValue;
        for (std::size_t i = 0; i < kActionCount; ++i)
            f << ' ' << qAValue(s, static_cast<Action>(i));
        for (std::size_t i = 0; i < kActionCount; ++i)
            f << ' ' << qBValue(s, static_cast<Action>(i));
        f << '\n';
    }
    f.close();
    if (!f) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return false;
    }
    std::error_code ec;
    std::filesystem::rename(temporary, destination, ec);
    if (ec) {
        std::filesystem::remove(temporary, ec);
        return false;
    }
    return true;
}

bool DoubleQLearningAgent::loadDual(const std::string& path) {
    std::ifstream f(path);
    if (!f) return false;
    std::unordered_map<State, QRow, StateHash> loadedA;
    std::unordered_map<State, QRow, StateHash> loadedB;
    bool sawRow = false;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream iss(line);
        std::vector<double> values;
        double value = 0.0;
        while (iss >> value) values.push_back(value);
        if (!iss.eof() || (values.size() != 10 && values.size() != 15 &&
                           values.size() != 18))
            return false;

        const bool v3 = values.size() == 18;
        const bool v2 = values.size() == 15;
        const std::size_t stateColumns = v3 ? 8 : (v2 ? 5 : 4);
        // State columns are small integers; reject anything else before the
        // int conversion ("16.5", inf, 1e300).
        for (std::size_t i = 0; i < stateColumns; ++i) {
            if (!std::isfinite(values[i]) || std::floor(values[i]) != values[i] ||
                std::fabs(values[i]) > 1000.0)
                return false;
        }

        State s;
        s.playerTotal = static_cast<int>(values[0]);
        s.dealerUpValue = static_cast<int>(values[1]);
        const int ua = static_cast<int>(values[2]);
        const int cd = static_cast<int>(values[3]);
        s.usableAce = ua != 0;
        s.canDouble = cd != 0;
        if (v2 || v3) s.pairValue = static_cast<int>(values[4]);
        int fromSplit = 0;
        if (v3) {
            fromSplit = static_cast<int>(values[5]);
            s.fromSplit = fromSplit != 0;
            s.pendingHands = static_cast<int>(values[6]);
            s.splitOriginValue = static_cast<int>(values[7]);
        }
        if (s.playerTotal < 4 || s.playerTotal > 21 ||
            s.dealerUpValue < 2 || s.dealerUpValue > 11 ||
            (ua != 0 && ua != 1) || (cd != 0 && cd != 1) ||
            (s.pairValue != 0 && (s.pairValue < 2 || s.pairValue > 11)) ||
            (fromSplit != 0 && fromSplit != 1) ||
            s.pendingHands < 0 || s.pendingHands > 31 ||
            (s.splitOriginValue != 0 &&
             (s.splitOriginValue < 2 || s.splitOriginValue > 11)))
            return false;

        QRow a{}, b{};
        const std::size_t offset = stateColumns;
        const std::size_t width = (v2 || v3) ? kActionCount : 3;
        for (std::size_t i = 0; i < width; ++i) {
            a[i] = values[offset + i];
            b[i] = values[offset + width + i];
            if (!std::isfinite(a[i]) || !std::isfinite(b[i])) return false;
        }
        if (width == 3) {
            // 1.7 dual tables stored Stand/Hit/Double only.
            a[actionIndex(Action::Surrender)] = kLegacySurrenderValue;
            b[actionIndex(Action::Surrender)] = kLegacySurrenderValue;
        }
        if (!loadedA.emplace(s, a).second || !loadedB.emplace(s, b).second)
            return false;
        sawRow = true;
    }
    if (f.bad() || !sawRow) return false;
    qA_.swap(loadedA);
    qB_.swap(loadedB);
    q_.clear();
    for (const auto& entry : qA_) syncAveraged(entry.first);
    return true;
}

} // namespace blackjack
