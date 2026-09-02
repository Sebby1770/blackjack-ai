#pragma once

#include <vector>

#include "blackjack/Action.hpp"
#include "blackjack/Deck.hpp"
#include "blackjack/Hand.hpp"
#include "blackjack/Rules.hpp"

namespace blackjack {

// A Gym-style blackjack environment. A round can fan out into several player
// hands after Split; step() advances through them in table order and the dealer
// plays once after the final live hand. Rewards are incremental betting-unit
// cash flows, so callers must sum Step::reward over the round. The compact
// State records pending-hand context for split credit assignment; like classic
// tabular blackjack it intentionally does not encode full shoe composition.
class Environment {
    struct PlayerHand {
        Hand cards;
        double wager = 1.0;
        bool fromSplit = false;
        bool splitAce = false;
        bool doubled = false;
        bool finished = false;
        int splitOriginValue = 0;
    };

public:
    struct Step {
        State  state;
        double reward = 0.0;
        bool   done = true;
        std::vector<Action> legal;
    };

    explicit Environment(const Rules& rules = Rules{}, unsigned seed = 2024);

    // Deal a new hand. By default Ace-up insurance is auto-declined (US peek)
    // so the compact MDP trainers never see an empty action set. Pass true to
    // leave the offer open for the counting agent / interactive play.
    Step reset(bool offerInsurance = false);
    Step step(Action a);              // apply an action, return the next step

    // US-style insurance: offered when the dealer shows an Ace. Must be
    // resolved (take or decline) before play. Declining still peeks for BJ.
    bool insuranceOffered() const { return insuranceOffered_; }
    Step resolveInsurance(bool take);

    // Accessors for rendering / interactive play.
    const Hand& player() const { return hands_.at(currentHand_).cards; }
    std::size_t playerHandCount() const { return hands_.size(); }
    const Hand& playerHand(std::size_t i) const { return hands_.at(i).cards; }
    double playerHandWager(std::size_t i) const { return hands_.at(i).wager; }
    bool playerHandFinished(std::size_t i) const { return hands_.at(i).finished; }
    std::size_t currentHandIndex() const { return currentHand_; }
    const Hand& dealer() const { return dealer_; }
    Card dealerUpCard() const { return dealer_.cards().front(); }
    bool done() const { return done_; }
    const Rules& rules() const { return rules_; }
    // Total main-game stake committed this round (split and double exposure).
    double totalWager() const;

    // Card-counting hooks (Hi-Lo). The count carries across hands within a shoe
    // and resets on each shuffle.
    int    runningCount() const { return deck_.runningCount(); }
    double decksRemaining() const { return deck_.decksRemaining(); }
    double trueCount() const;

private:
    State observe() const;
    std::vector<Action> legalActions() const;
    bool canDoubleNow() const;
    bool canSurrenderNow() const;
    bool canSplitNow() const;
    bool splitAceLocked() const;
    Step advanceOrSettle(double immediateReward = 0.0);
    double playOutDealer();           // dealer draws once and settles live hands
    void revealHole();                // count the face-down hole card once
    double settle(double main) const; // main + insurance P&L
    Step peekAndSettleNaturals(double insurancePnl);

    Rules  rules_;
    Deck   deck_;
    std::vector<PlayerHand> hands_;
    std::size_t currentHand_ = 0;
    Hand   dealer_;
    bool   done_ = true;
    bool   holeHidden_ = false;
    bool   insuranceOffered_ = false;
    double insurancePnl_ = 0.0;
};

} // namespace blackjack
