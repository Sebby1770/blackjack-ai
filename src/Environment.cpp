#include "blackjack/Environment.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace blackjack {

namespace {
const Rules& validated(const Rules& rules) {
    validateRules(rules);
    return rules;
}
} // namespace

// Validate before the Deck member is built from rules.numDecks.
Environment::Environment(const Rules& rules, unsigned seed)
    : rules_(validated(rules)), deck_(rules.numDecks, seed) {}

double Environment::trueCount() const {
    return runningCount() / std::max(1.0, decksRemaining());
}

bool Environment::shuffleBeforeNextRound() const {
    // Measured against the full shoe, so a shoe rebuilt mid-round around the
    // cards in play keeps the same cut-card position.
    return deck_.remaining() < rules_.penetration * deck_.fullSize();
}

Card Environment::draw(bool counted) {
    if (deck_.remaining() == 0) {
        std::vector<Card> inPlay = dealer_.cards();
        for (const PlayerHand& hand : hands_)
            inPlay.insert(inPlay.end(), hand.cards.cards().begin(),
                          hand.cards.cards().end());
        deck_.shuffleExcluding(inPlay);
        if (holeHidden_) holeFromRetiredShoe_ = true;
    }
    return deck_.deal(counted);
}

double Environment::nextBetTrueCount() const {
    // reset() retires the shoe at the cut card before dealing, so a wager
    // placed now is made against a fresh shoe whose count is exactly zero.
    return shuffleBeforeNextRound() ? 0.0 : trueCount();
}

double Environment::totalWager() const {
    return std::accumulate(hands_.begin(), hands_.end(), 0.0,
        [](double total, const PlayerHand& hand) { return total + hand.wager; });
}

bool Environment::usesEuropeanNoHoleCard() const {
    return rules_.holeCardRule == HoleCardRule::EuropeanNoHoleCard;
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
    // Late surrender is available only on the untouched original hand, never
    // after a split. In ENHC a ten/ace up-card has not been cleared of
    // blackjack, so late surrender is not available against those up-cards.
    const bool unresolvedNatural = usesEuropeanNoHoleCard() &&
        dealerUpCard().value() >= 10;
    return rules_.allowSurrender && !unresolvedNatural && hands_.size() == 1 &&
           !hand.fromSplit && hand.cards.size() == 2 && !hand.doubled;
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
    if (shuffleBeforeNextRound()) deck_.shuffle();
    hands_.clear();
    hands_.push_back(PlayerHand{});
    currentHand_ = 0;
    dealer_.clear();
    done_ = false;
    holeHidden_ = false;
    holeFromRetiredShoe_ = false;
    insuranceOffered_ = false;
    insuranceTaken_ = false;
    insurancePnl_ = 0.0;
    insuranceStake_ = 0.0;
    pendingBustLiability_ = 0.0;

    // US order: player, dealer up, player, dealer hole. ENHC stops after the
    // third card; player hits/splits/doubles consume cards before the dealer's
    // second card is dealt at settlement.
    hands_[0].cards.add(draw(true));
    dealer_.add(draw(true));
    hands_[0].cards.add(draw(true));
    if (!usesEuropeanNoHoleCard()) {
        dealer_.add(draw(false));
        holeHidden_ = true;
    }

    const bool playerBJ = player().isBlackjack();
    const bool dealerAce = dealerUpCard().isAce();
    if (dealerAce && rules_.allowInsurance) {
        insuranceOffered_ = true;
        if (offerInsurance) return {observe(), 0.0, false, {}};
        return resolveInsurance(false);
    }

    // With ENHC only a player natural needs immediate resolution. A possible
    // dealer natural otherwise remains unknown until player action is over.
    if (usesEuropeanNoHoleCard()) {
        if (!playerBJ) return {observe(), 0.0, false, legalActions()};
        if (dealerUpCard().value() < 10) {
            hands_[0].finished = true;
            done_ = true;
            return {observe(), rules_.blackjackPayout, true, {}};
        }
        revealHole();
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
    // Answering an insurance question that was never asked is a caller bug;
    // a silent no-op step would hide it.
    if (done_)
        throw std::logic_error("cannot resolve insurance after the round is complete");
    if (!insuranceOffered_)
        throw std::logic_error("insurance is not currently offered");
    insuranceOffered_ = false;
    // Taking insurance with a natural is even money: no side bet is placed.
    insuranceStake_ = take && !player().isBlackjack() ? 0.5 : 0.0;

    if (usesEuropeanNoHoleCard()) {
        insuranceTaken_ = take;
        const bool playerBJ = player().isBlackjack();
        if (!playerBJ)
            return {observe(), 0.0, false, legalActions()};

        // Match the US path's explicit even-money contract: lock in one unit
        // regardless of both the eventual dealer card and configured natural
        // payout, while still consuming/counting that dealer card.
        revealHole();
        if (take) {
            hands_[0].finished = true;
            done_ = true;
            insuranceTaken_ = false;
            insurancePnl_ = 0.0;
            return {observe(), 1.0, true, {}};
        }

        settleDeferredInsurance();
        hands_[0].finished = true;
        done_ = true;
        const double main = dealer_.isBlackjack() ? 0.0 : rules_.blackjackPayout;
        return {observe(), settle(main), true, {}};
    }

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
    if (usesEuropeanNoHoleCard() && dealer_.cards().size() == 1) {
        dealer_.add(draw(true));
        return;
    }
    if (!holeHidden_) return;
    if (dealer_.cards().size() >= 2 && !holeFromRetiredShoe_)
        deck_.count(dealer_.cards()[1]);
    holeHidden_ = false;
}

void Environment::settleDeferredInsurance() {
    if (!usesEuropeanNoHoleCard() || !insuranceTaken_) return;
    insurancePnl_ = dealer_.isBlackjack() ? 1.0 : -0.5;
}

Environment::Step Environment::advanceOrSettle(double immediateReward) {
    for (std::size_t next = currentHand_ + 1; next < hands_.size(); ++next) {
        if (hands_[next].finished) continue;
        currentHand_ = next;
        // The second card is dealt only when this hand reaches the active box;
        // cards from future split hands are not exposed early.
        if (hands_[next].cards.size() == 1)
            hands_[next].cards.add(draw(true));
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
        // A US hole card is always exposed at round end. ENHC need not draw a
        // second card after every player busts unless insurance or provisional
        // OBO split/double money still needs a dealer-blackjack result.
        if (!usesEuropeanNoHoleCard() || insuranceTaken_ ||
            pendingBustLiability_ > 0.0) {
            revealHole();
        }
        settleDeferredInsurance();
        const double additionalBustLoss =
            usesEuropeanNoHoleCard() &&
                    rules_.dealerBlackjackRule ==
                        DealerBlackjackRule::OriginalBetsOnly &&
                    dealer_.isBlackjack()
                ? 0.0 : -pendingBustLiability_;
        pendingBustLiability_ = 0.0;
        return {observe(), immediateReward + settle(additionalBustLoss), true, {}};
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
        // ENHC late surrender is offered only when the up-card cannot make a
        // natural, so no dealer second card is needed to settle it.
        if (!usesEuropeanNoHoleCard()) revealHole();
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
        left.originalWager = hand.originalWager;
        left.fromSplit = true;
        left.splitAce = aces;
        left.splitOriginValue = hand.splitOriginValue != 0
            ? hand.splitOriginValue : leftCard.value();

        PlayerHand right;
        right.cards.add(rightCard);
        right.wager = wager;
        right.originalWager = 0.0;
        right.fromSplit = true;
        right.splitAce = aces;
        right.splitOriginValue = left.splitOriginValue;

        hands_[currentHand_] = left;
        hands_.insert(hands_.begin() + static_cast<std::ptrdiff_t>(currentHand_ + 1),
                      right);
        hands_[currentHand_].cards.add(draw(true));
        if (splitAceLocked() && !canSplitNow()) {
            hands_[currentHand_].finished = true;
            return advanceOrSettle();
        }
        return {observe(), 0.0, false, legalActions()};
    }

    if (action == Action::Hit) {
        hand.cards.add(draw(true));
        if (hand.cards.isBust()) {
            hand.finished = true;
            double bustLoss = -hand.wager;
            if (usesEuropeanNoHoleCard() &&
                rules_.dealerBlackjackRule ==
                    DealerBlackjackRule::OriginalBetsOnly &&
                dealerUpCard().value() >= 10) {
                pendingBustLiability_ += hand.wager - hand.originalWager;
                bustLoss = -hand.originalWager;
            }
            return advanceOrSettle(bustLoss);
        }
        return {observe(), 0.0, false, legalActions()};
    }

    if (action == Action::Double) {
        hand.doubled = true;
        hand.wager *= 2.0;
        hand.cards.add(draw(true));
        hand.finished = true;
        if (!hand.cards.isBust()) return advanceOrSettle();

        double bustLoss = -hand.wager;
        if (usesEuropeanNoHoleCard() &&
            rules_.dealerBlackjackRule ==
                DealerBlackjackRule::OriginalBetsOnly &&
            dealerUpCard().value() >= 10) {
            pendingBustLiability_ += hand.wager - hand.originalWager;
            bustLoss = -hand.originalWager;
        }
        return advanceOrSettle(bustLoss);
    }

    hand.finished = true; // Stand
    return advanceOrSettle();
}

double Environment::playOutDealer() {
    revealHole();
    settleDeferredInsurance();

    // In ENHC this is the first point at which the dealer can be known to have
    // blackjack. Traditional tables collect every live split/double wager;
    // OBO protects the added money and collects just the original stake. Bust
    // losses were already emitted as earlier transition rewards.
    if (usesEuropeanNoHoleCard() && dealer_.isBlackjack()) {
        double main = 0.0;
        for (const PlayerHand& hand : hands_) {
            if (hand.cards.isBust()) continue;
            main -= rules_.dealerBlackjackRule ==
                            DealerBlackjackRule::OriginalBetsOnly
                ? hand.originalWager : hand.wager;
        }
        pendingBustLiability_ = 0.0; // optional busted stakes are pushed too
        return settle(main);
    }

    while (dealer_.value() < 17 ||
           (rules_.dealerHitsSoft17 && dealer_.value() == 17 && dealer_.isSoft())) {
        dealer_.add(draw(true));
    }

    const int dealerTotal = dealer_.value();
    double main = -pendingBustLiability_;
    pendingBustLiability_ = 0.0;
    for (const PlayerHand& hand : hands_) {
        const int playerTotal = hand.cards.value();
        if (playerTotal > 21) continue; // bust was paid as an earlier transition
        if (dealerTotal > 21 || playerTotal > dealerTotal) main += hand.wager;
        else if (playerTotal < dealerTotal) main -= hand.wager;
    }
    return settle(main);
}

} // namespace blackjack
