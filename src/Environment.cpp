#include "blackjack/Environment.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace blackjack {

Environment::Environment(const Rules& rules, unsigned seed)
    : rules_(rules), deck_(rules.numDecks, seed) {
    if (!std::isfinite(rules_.blackjackPayout) || rules_.blackjackPayout <= 0.0)
        throw std::invalid_argument("blackjack payout must be positive");
    if (!std::isfinite(rules_.penetration) ||
        rules_.penetration < 0.0 || rules_.penetration >= 1.0)
        throw std::invalid_argument("penetration must be in [0, 1)");
    if (rules_.maxSplitHands < 1 || rules_.maxSplitHands > 32)
        throw std::invalid_argument("maxSplitHands must be in [1, 32]");
}

double Environment::trueCount() const {
    return runningCount() / std::max(1.0, decksRemaining());
}

double Environment::totalWager() const {
    return std::accumulate(hands_.begin(), hands_.end(), 0.0,
        [](double total, const PlayerHand& hand) { return total + hand.wager; });
}

bool Environment::canDoubleNow() const {
    const PlayerHand& hand = hands_.at(currentHand_);
    if (!rules_.allowDouble || hand.cards.size() != 2 || hand.doubled)
        return false;
    if (hand.fromSplit && !rules_.doubleAfterSplit) return false;
    return !(hand.splitAce && !rules_.hitSplitAces);
}

bool Environment::canSurrenderNow() const {
    const PlayerHand& hand = hands_.at(currentHand_);
    // Late surrender is available only on the untouched original hand after
    // the US hole-card peek, never after a split.
    return rules_.allowSurrender && hands_.size() == 1 && !hand.fromSplit &&
           hand.cards.size() == 2 && !hand.doubled;
}

bool Environment::canSplitNow() const {
    if (!rules_.allowSplit ||
        hands_.size() >= static_cast<std::size_t>(rules_.maxSplitHands)) {
        return false;
    }
    const PlayerHand& hand = hands_.at(currentHand_);
    if (hand.cards.size() != 2 || hand.doubled) return false;
    const auto& cards = hand.cards.cards();
    if (cards[0].value() != cards[1].value()) return false;
    if (cards[0].isAce() && hand.fromSplit && !rules_.resplitAces) return false;
    return true;
}

bool Environment::splitAceLocked() const {
    const PlayerHand& hand = hands_.at(currentHand_);
    return hand.splitAce && !rules_.hitSplitAces;
}

State Environment::observe() const {
    const Hand& hand = player();
    State state;
    state.playerTotal = hand.value();
    state.dealerUpValue = dealerUpCard().value();
    state.usableAce = hand.isSoft();
    state.canDouble = canDoubleNow();
    state.fromSplit = hands_.at(currentHand_).fromSplit;
    state.splitOriginValue = hands_.at(currentHand_).splitOriginValue;
    for (std::size_t i = currentHand_ + 1; i < hands_.size(); ++i) {
        if (!hands_[i].finished) ++state.pendingHands;
    }
    if (hand.size() == 2 && hand.cards()[0].value() == hand.cards()[1].value())
        state.pairValue = hand.cards()[0].value();
    return state;
}

std::vector<Action> Environment::legalActions() const {
    if (done_ || insuranceOffered_) return {};

    // A split ace normally receives exactly one card. It may still be resplit
    // when that card is another ace and the table rule permits it.
    if (splitAceLocked()) {
        std::vector<Action> legal{Action::Stand};
        if (canSplitNow()) legal.push_back(Action::Split);
        return legal;
    }

    std::vector<Action> legal{Action::Stand};
    if (player().value() < 21) legal.push_back(Action::Hit);
    if (canDoubleNow()) legal.push_back(Action::Double);
    if (canSurrenderNow()) legal.push_back(Action::Surrender);
    if (canSplitNow()) legal.push_back(Action::Split);
    return legal;
}

Environment::Step Environment::reset(bool offerInsurance) {
    if (deck_.remaining() < rules_.penetration * deck_.size()) deck_.shuffle();
    hands_.clear();
    hands_.push_back(PlayerHand{});
    currentHand_ = 0;
    dealer_.clear();
    done_ = false;
    holeHidden_ = false;
    insuranceOffered_ = false;
    insurancePnl_ = 0.0;

    // Standard order: player, dealer up, player, dealer hole. Only observable
    // cards affect Hi-Lo until revealHole().
    hands_[0].cards.add(deck_.deal(true));
    dealer_.add(deck_.deal(true));
    hands_[0].cards.add(deck_.deal(true));
    dealer_.add(deck_.deal(false));
    holeHidden_ = true;

    const bool playerBJ = player().isBlackjack();
    const bool dealerAce = dealerUpCard().isAce();
    if (dealerAce && rules_.allowInsurance) {
        insuranceOffered_ = true;
        if (offerInsurance) return {observe(), 0.0, false, {}};
        return resolveInsurance(false);
    }

    const bool dealerBJ = dealer_.isBlackjack();
    if (playerBJ || dealerBJ) {
        revealHole();
        hands_[0].finished = true;
        done_ = true;
        double reward = 0.0;
        if (playerBJ && dealerBJ) reward = 0.0;
        else if (playerBJ) reward = rules_.blackjackPayout;
        else reward = -1.0;
        return {observe(), reward, true, {}};
    }
    return {observe(), 0.0, false, legalActions()};
}

double Environment::settle(double main) const {
    return main + insurancePnl_;
}

Environment::Step Environment::peekAndSettleNaturals(double insurancePnl) {
    insurancePnl_ = insurancePnl;
    const bool playerBJ = player().isBlackjack();
    const bool dealerBJ = dealer_.isBlackjack();
    if (!dealerBJ && !playerBJ)
        return {observe(), 0.0, false, legalActions()};

    revealHole();
    hands_[0].finished = true;
    done_ = true;
    double main = 0.0;
    if (playerBJ && dealerBJ) main = 0.0;
    else if (playerBJ) main = rules_.blackjackPayout;
    else main = -1.0;
    return {observe(), settle(main), true, {}};
}

Environment::Step Environment::resolveInsurance(bool take) {
    if (!insuranceOffered_) {
        if (done_) return {observe(), 0.0, true, {}};
        return {observe(), 0.0, false, legalActions()};
    }
    insuranceOffered_ = false;

    const bool playerBJ = player().isBlackjack();
    const bool dealerBJ = dealer_.isBlackjack();
    if (take && playerBJ) {
        // Even money: lock in one unit regardless of the hole card.
        revealHole();
        hands_[0].finished = true;
        done_ = true;
        insurancePnl_ = 0.0;
        return {observe(), 1.0, true, {}};
    }

    const double insurance = take ? (dealerBJ ? 1.0 : -0.5) : 0.0;
    return peekAndSettleNaturals(insurance);
}

void Environment::revealHole() {
    if (!holeHidden_) return;
    if (dealer_.cards().size() >= 2) deck_.count(dealer_.cards()[1]);
    holeHidden_ = false;
}

Environment::Step Environment::advanceOrSettle(double immediateReward) {
    for (std::size_t next = currentHand_ + 1; next < hands_.size(); ++next) {
        if (hands_[next].finished) continue;
        currentHand_ = next;
        // The second card is dealt only when this hand reaches the active box;
        // cards from future split hands are not exposed early.
        if (hands_[next].cards.size() == 1)
            hands_[next].cards.add(deck_.deal(true));
        if (splitAceLocked() && !canSplitNow()) {
            hands_[next].finished = true;
            continue;
        }
        return {observe(), immediateReward, false, legalActions()};
    }

    done_ = true;
    bool anyLive = false;
    for (const PlayerHand& hand : hands_) {
        if (!hand.cards.isBust()) {
            anyLive = true;
            break;
        }
    }
    if (!anyLive) {
        revealHole();
        return {observe(), immediateReward + settle(0.0), true, {}};
    }
    return {observe(), immediateReward + playOutDealer(), true, {}};
}

Environment::Step Environment::step(Action action) {
    if (done_) throw std::logic_error("cannot act after the round is complete");
    if (insuranceOffered_) {
        Step afterPeek = resolveInsurance(false);
        if (afterPeek.done) return afterPeek;
    }

    const std::vector<Action> legal = legalActions();
    if (std::find(legal.begin(), legal.end(), action) == legal.end())
        throw std::invalid_argument("illegal blackjack action");

    PlayerHand& hand = hands_[currentHand_];
    if (action == Action::Surrender) {
        hand.finished = true;
        done_ = true;
        revealHole();
        return {observe(), settle(-0.5 * hand.wager), true, {}};
    }

    if (action == Action::Split) {
        const Card leftCard = hand.cards.cards()[0];
        const Card rightCard = hand.cards.cards()[1];
        const double wager = hand.wager;
        const bool aces = leftCard.isAce();

        PlayerHand left;
        left.cards.add(leftCard);
        left.wager = wager;
        left.fromSplit = true;
        left.splitAce = aces;
        left.splitOriginValue = hand.splitOriginValue != 0
            ? hand.splitOriginValue : leftCard.value();

        PlayerHand right;
        right.cards.add(rightCard);
        right.wager = wager;
        right.fromSplit = true;
        right.splitAce = aces;
        right.splitOriginValue = left.splitOriginValue;

        hands_[currentHand_] = left;
        hands_.insert(hands_.begin() + static_cast<std::ptrdiff_t>(currentHand_ + 1),
                      right);
        hands_[currentHand_].cards.add(deck_.deal(true));
        if (splitAceLocked() && !canSplitNow()) {
            hands_[currentHand_].finished = true;
            return advanceOrSettle();
        }
        return {observe(), 0.0, false, legalActions()};
    }

    if (action == Action::Hit) {
        hand.cards.add(deck_.deal(true));
        if (hand.cards.isBust()) {
            hand.finished = true;
            return advanceOrSettle(-hand.wager);
        }
        return {observe(), 0.0, false, legalActions()};
    }

    if (action == Action::Double) {
        hand.doubled = true;
        hand.wager *= 2.0;
        hand.cards.add(deck_.deal(true));
        hand.finished = true;
        return advanceOrSettle(hand.cards.isBust() ? -hand.wager : 0.0);
    }

    hand.finished = true; // Stand
    return advanceOrSettle();
}

double Environment::playOutDealer() {
    revealHole();
    while (dealer_.value() < 17 ||
           (rules_.dealerHitsSoft17 && dealer_.value() == 17 && dealer_.isSoft())) {
        dealer_.add(deck_.deal(true));
    }

    const int dealerTotal = dealer_.value();
    double main = 0.0;
    for (const PlayerHand& hand : hands_) {
        const int playerTotal = hand.cards.value();
        if (playerTotal > 21) continue; // bust was paid as an earlier transition
        if (dealerTotal > 21 || playerTotal > dealerTotal) main += hand.wager;
        else if (playerTotal < dealerTotal) main -= hand.wager;
    }
    return settle(main);
}

} // namespace blackjack
