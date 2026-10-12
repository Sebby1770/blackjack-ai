#include "blackjack/TabularAgent.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <tuple>

namespace blackjack {

namespace {
// State columns are small integers; reject anything else ("16.5", inf, 1e300)
// before it is converted to int.
bool integralColumns(const std::vector<double>& values, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) {
        if (!std::isfinite(values[i]) || std::floor(values[i]) != values[i] ||
            std::fabs(values[i]) > 1000.0)
            return false;
    }
    return true;
}
} // namespace

double TabularAgent::qValue(const State& s, Action a) const {
    auto it = q_.find(s);
    if (it == q_.end()) return 0.0;                // unseen states default to 0
    return it->second[actionIndex(a)];
}

double TabularAgent::maxQ(const State& s, const std::vector<Action>& legal) const {
    if (legal.empty()) return 0.0;
    double best = -std::numeric_limits<double>::infinity();
    for (Action a : legal) best = std::max(best, qValue(s, a));
    return best;
}

double TabularAgent::expectedEpsilonGreedyQ(const State& s,
                                            const std::vector<Action>& legal,
                                            double eps) const {
    if (legal.empty()) return 0.0;
    double sum = 0.0;
    double best = -std::numeric_limits<double>::infinity();
    for (Action a : legal) {
        const double v = qValue(s, a);
        sum += v;
        best = std::max(best, v);
    }
    const double mean = sum / static_cast<double>(legal.size());
    // Clamp eps into [0,1] so a misconfigured schedule cannot invert the blend.
    const double e = eps < 0.0 ? 0.0 : (eps > 1.0 ? 1.0 : eps);
    return (1.0 - e) * best + e * mean;
}

Action TabularAgent::greedy(const State& s, const std::vector<Action>& legal) const {
    Action best = legal.empty() ? Action::Stand : legal.front();
    double bestV = -std::numeric_limits<double>::infinity();
    for (Action a : legal) {
        double v = qValue(s, a);
        if (v > bestV) { bestV = v; best = a; }    // ties resolve to the earlier action
    }
    return best;
}

Action TabularAgent::epsilonGreedy(const State& s, const std::vector<Action>& legal,
                                   double eps, std::mt19937& rng) const {
    if (legal.empty()) return Action::Stand;
    std::uniform_real_distribution<double> coin(0.0, 1.0);
    if (coin(rng) < eps) {
        std::uniform_int_distribution<std::size_t> pick(0, legal.size() - 1);
        return legal[pick(rng)];
    }
    return greedy(s, legal);
}

bool TabularAgent::save(const std::string& path) const {
    if (path.empty()) return false;
    const std::filesystem::path destination(path);
    const std::filesystem::path temporary = destination.string() + ".tmp";
    std::ofstream f(temporary, std::ios::trunc);
    if (!f) return false;
    f << "# blackjack policy v4: playerTotal dealerUp usableAce canDouble "
         "pairValue fromSplit pendingHands splitOriginValue "
         "qStand qHit qDouble qSurrender qSplit\n";
    f << std::setprecision(std::numeric_limits<double>::max_digits10);

    std::vector<std::pair<State, QRow>> rows(q_.begin(), q_.end());
    std::sort(rows.begin(), rows.end(), [](const auto& lhs, const auto& rhs) {
        const State& a = lhs.first;
        const State& b = rhs.first;
        return std::tie(a.playerTotal, a.dealerUpValue, a.usableAce,
                        a.canDouble, a.pairValue, a.fromSplit,
                        a.pendingHands, a.splitOriginValue) <
               std::tie(b.playerTotal, b.dealerUpValue, b.usableAce,
                        b.canDouble, b.pairValue, b.fromSplit,
                        b.pendingHands, b.splitOriginValue);
    });
    for (const auto& entry : rows) {
        const State& s = entry.first;
        const QRow&  r = entry.second;
        f << s.playerTotal << ' ' << s.dealerUpValue << ' '
          << (s.usableAce ? 1 : 0) << ' ' << (s.canDouble ? 1 : 0) << ' '
          << s.pairValue << ' ' << (s.fromSplit ? 1 : 0) << ' '
          << s.pendingHands << ' ' << s.splitOriginValue;
        for (double value : r) f << ' ' << value;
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

bool TabularAgent::load(const std::string& path) {
    std::ifstream f(path);
    if (!f) return false;
    std::unordered_map<State, QRow, StateHash> loaded;
    bool sawRow = false;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream iss(line);
        std::vector<double> values;
        double value = 0.0;
        while (iss >> value) values.push_back(value);
        if (!iss.eof()) return false;
        // v1/v2 rows: four state columns + 3/4 actions. v3 added pairValue
        // and Split; v4 adds split-round context for correct credit assignment.
        if (values.size() != 7 && values.size() != 8 &&
            values.size() != 10 && values.size() != 13)
            return false;

        const bool v4 = values.size() == 13;
        const bool v3 = values.size() == 10;
        const std::size_t qOffset = v4 ? 8 : (v3 ? 5 : 4);
        if (!integralColumns(values, qOffset)) return false;

        State s;
        s.playerTotal = static_cast<int>(values[0]);
        s.dealerUpValue = static_cast<int>(values[1]);
        const int ua = static_cast<int>(values[2]);
        const int cd = static_cast<int>(values[3]);
        s.usableAce = ua != 0;
        s.canDouble = cd != 0;
        if (v3 || v4) s.pairValue = static_cast<int>(values[4]);
        int fromSplit = 0;
        if (v4) {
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
             (s.splitOriginValue < 2 || s.splitOriginValue > 11))) {
            return false;
        }
        QRow row{};
        for (std::size_t i = qOffset; i < values.size(); ++i) {
            if (!std::isfinite(values[i])) return false;
            row[i - qOffset] = values[i];
        }
        // A v1 row predates surrender; leave the action at its known terminal
        // value rather than 0, which would outrank every losing hit/stand.
        if (values.size() == 7) row[actionIndex(Action::Surrender)] = kLegacySurrenderValue;
        if (!loaded.emplace(s, row).second) return false;
        sawRow = true;
    }
    // A file with no rows is a truncated or wrong file, not an empty policy.
    if (f.bad() || !sawRow) return false;
    q_.swap(loaded); // all-or-nothing: a bad file never replaces a live policy
    return true;
}

} // namespace blackjack
