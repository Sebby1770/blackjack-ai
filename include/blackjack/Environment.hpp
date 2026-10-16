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
        // Portion of this box that belongs to the round's original one-unit
        // stake. It stays on the left branch when a hand is split; every new
        // split/double stake is zero-liability under ENHC OBO.
        double originalWager = 1.0;
    };

public:
    struct Step {
        State  state;
        double reward = 0.0;
        bool   done = true;
        std::vector<Action> legal;
    };

    explicit Environment(const Rules& rules = Rules{}, unsigned seed = 2024);

    // Deal a new hand. By default Ace-up insurance is auto-declined so the
    // compact MDP trainers never see an empty action set. In an ENHC game the
    // second dealer card is not dealt until all player decisions are complete.
    Step reset(bool offerInsurance = false);
    Step step(Action a);              // apply an action, return the next step

    // Insurance is offered when the dealer shows an Ace and must be resolved
    // before play. US games settle it at the peek; ENHC games defer it until
    // the dealer's second card is eventually dealt.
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
    // Insurance side bet placed this round, per opening unit: 0.5 when taken,
    // 0 when declined or when a natural took even money (a payout election,
    // not a stake).
    double insuranceStake() const { return insuranceStake_; }

    // Card-counting hooks (Hi-Lo). The count carries across hands within a shoe
    // and resets on each shuffle.
    int    runningCount() const { return deck_.runningCount(); }
    double decksRemaining() const { return deck_.decksRemaining(); }
    double trueCount() const;
    // Count to size the next opening wager on. When reset() will retire the
    // shoe at the cut card first, that wager faces a fresh shoe: zero.
    double nextBetTrueCount() const;

private:
    bool shuffleBeforeNextRound() const;
    // Every card leaves the shoe through here. When the shoe runs dry mid-round
    // it is rebuilt without the cards on the table, so no physical card can be
    // dealt twice in one round.
    Card draw(bool counted = true);
    State observe() const;
    std::vector<Action> legalActions() const;
    bool canDoubleNow() const;
    bool canSurrenderNow() const;
    bool canSplitNow() const;
    bool splitAceLocked() const;
    bool usesEuropeanNoHoleCard() const;
    Step advanceOrSettle(double immediateReward = 0.0);
    double playOutDealer();           // dealer draws once and settles live hands
    void revealHole();                // reveal US hole or deal ENHC second card
    void settleDeferredInsurance();
    double settle(double main) const; // main + insurance P&L
    Step peekAndSettleNaturals(double insurancePnl);

    Rules  rules_;
    Deck   deck_;
    std::vector<PlayerHand> hands_;
    std::size_t currentHand_ = 0;
    Hand   dealer_;
    bool   done_ = true;
    bool   holeHidden_ = false;
    // The hidden US hole card came from a shoe that has since been reshuffled:
    // revealing it must not touch the new shoe's running count.
    bool   holeFromRetiredShoe_ = false;
    bool   insuranceOffered_ = false;
    bool   insuranceTaken_ = false;
    double insurancePnl_ = 0.0;
    double insuranceStake_ = 0.0;
    // Extra split/double stakes on busted boxes remain provisional under ENHC
    // OBO until the delayed dealer card rules blackjack in or out.
    double pendingBustLiability_ = 0.0;
};

} // namespace blackjack
