#pragma once

#include "blackjack/Agent.hpp"
#include "blackjack/Rules.hpp"

namespace blackjack {

// Textbook basic strategy encoded as a decision table (hard totals, soft
// totals, doubling, and late surrender). It learns nothing -- it is the
// near-optimal benchmark the reinforcement-learning agents are measured against.
class BasicStrategyAgent : public Agent {
public:
    BasicStrategyAgent() = default;
    explicit BasicStrategyAgent(const Rules& rules)
        : dealerHitsSoft17_(rules.dealerHitsSoft17),
          doubleAfterSplit_(rules.doubleAfterSplit) {}

    Action act(const State& s, const std::vector<Action>& legal) const override;
    std::string name() const override { return "Basic-Strategy"; }

private:
    bool dealerHitsSoft17_ = false;
    bool doubleAfterSplit_ = true;
};

} // namespace blackjack
