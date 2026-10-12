#include "blackjack/BasicStrategyAgent.hpp"

#include <algorithm>

namespace blackjack {

// Multi-deck basic strategy. The default constructor is the US-peek, dealer-
// stands-soft-17, double-after-split table; the Rules constructor switches in
// the H17, no-DAS and ENHC cells. `dealerUpValue` is 2..11 with 11 meaning the
// dealer shows an ace.
Action BasicStrategyAgent::act(const State& state,
                               const std::vector<Action>& legal) const {
    const auto has = [&](Action action) {
        return std::find(legal.begin(), legal.end(), action) != legal.end();
    };
    const bool canDouble = has(Action::Double);
    // Synthetic chart states contain every opening action. Apply the same ENHC
    // late-surrender restriction here that Environment applies at the table.
    const bool canSurrender = has(Action::Surrender) &&
        !(enhc_ && state.dealerUpValue >= 10);
    const bool canSplit = has(Action::Split);
    const int total = state.playerTotal;
    const int dealer = state.dealerUpValue;

    // Multi-deck pair strategy. Split is evaluated before surrender so 8,8 is
    // split rather than surrendered. When splitting is unavailable, execution
    // falls through to the equivalent hard/soft total strategy.
    if (canSplit && state.pairValue != 0) {
        const int pair = state.pairValue;
        bool split = false;
        if (pair == 11 || pair == 8) split = true;
        else if (pair == 10 || pair == 5) split = false;
        else if (pair == 9) split = (dealer >= 2 && dealer <= 6) ||
                                    dealer == 8 || dealer == 9;
        else if (pair == 7) split = dealer >= 2 && dealer <= 7;
        else if (pair == 6) {
            split = doubleAfterSplit_ ? (dealer >= 2 && dealer <= 6)
                                      : (dealer >= 3 && dealer <= 6);
        } else if (pair == 4) {
            split = doubleAfterSplit_ && (dealer == 5 || dealer == 6);
        } else if (pair == 3 || pair == 2) {
            split = doubleAfterSplit_ ? (dealer >= 2 && dealer <= 7)
                                      : (dealer >= 4 && dealer <= 7);
        }
        // Under traditional ENHC a dealer natural collects every split bet,
        // so the strategy is deliberately more conservative against a ten or
        // ace. A,A vs 10 remains the one profitable split exception. OBO has
        // the same action strategy as a US-peek game and does not enter here.
        if (enhcLoseAll_ && (dealer == 10 || dealer == 11)) {
            if ((pair == 8) || (pair == 11 && dealer == 11)) split = false;
        }
        if (split) return Action::Split;
    }

    // Multi-deck late surrender after the dealer has peeked. H17 adds hard 15
    // and 17 versus an ace to the S17 table.
    if (canSurrender && !state.usableAce) {
        if (total == 16 && dealer >= 9) return Action::Surrender;
        if (total == 15 && (dealer == 10 ||
                            (dealerHitsSoft17_ && dealer == 11))) {
            return Action::Surrender;
        }
        if (dealerHitsSoft17_ && total == 17 && dealer == 11)
            return Action::Surrender;
    }

    const auto dbl = [&](Action fallback) {
        return canDouble ? Action::Double : fallback;
    };

    if (state.usableAce) {
        if (total >= 20) return Action::Stand;
        if (total == 19) {
            if (dealerHitsSoft17_ && dealer == 6) return dbl(Action::Stand);
            return Action::Stand;
        }
        if (total == 18) {
            if ((dealerHitsSoft17_ && dealer == 2) ||
                (dealer >= 3 && dealer <= 6)) return dbl(Action::Stand);
            if (dealer == 2 || dealer == 7 || dealer == 8) return Action::Stand;
            return Action::Hit;
        }
        if (total == 17)
            return (dealer >= 3 && dealer <= 6) ? dbl(Action::Hit) : Action::Hit;
        if (total == 16 || total == 15)
            return (dealer >= 4 && dealer <= 6) ? dbl(Action::Hit) : Action::Hit;
        if (total == 14 || total == 13)
            return (dealer >= 5 && dealer <= 6) ? dbl(Action::Hit) : Action::Hit;
        return Action::Hit;
    }

    // Hard totals.
    if (total >= 17) return Action::Stand;
    if (total >= 13 && total <= 16)
        return (dealer >= 2 && dealer <= 6) ? Action::Stand : Action::Hit;
    if (total == 12)
        return (dealer >= 4 && dealer <= 6) ? Action::Stand : Action::Hit;
    if (total == 11) {
        // Double against 2-9 in every game. Against a ten or an ace it depends
        // on the rules. Measured on this engine with default 6-deck rules:
        // each two-card hard 11 was played both ways from a copy of the same
        // environment, so both branches saw the same shoe. 2,000,000 hands per
        // cell from one Environment seeded 2026; SE 0.0008-0.0011. Doubling
        // minus hitting (then basic strategy), per hand -- over peeked hands
        // in US peek, unseen naturals included in ENHC:
        //
        //                     vs 10            vs A, S17        vs A, H17
        //   US peek       +0.0596 double   -0.0219 hit      +0.0114 double
        //   ENHC all bets -0.0233 hit      -0.3267 hit      -0.3031 hit
        //   ENHC OBO      +0.0545 double   -0.0157 hit      +0.0080 double
        //
        // A dealer showing a ten can never make soft 17, so S17 and H17 agree
        // in that column. Under all-bets ENHC an unseen dealer natural takes
        // the doubled unit too, which turns the ten as well as the ace into a
        // hit. OBO refunds that unit, so it plays as US peek for the same
        // soft-17 rule.
        const bool hitVsTen = enhcLoseAll_;
        const bool hitVsAce = enhcLoseAll_ || !dealerHitsSoft17_;
        if ((dealer == 10 && hitVsTen) || (dealer == 11 && hitVsAce))
            return Action::Hit;
        return dbl(Action::Hit);
    }
    if (total == 10)
        return (dealer >= 2 && dealer <= 9) ? dbl(Action::Hit) : Action::Hit;
    if (total == 9)
        return (dealer >= 3 && dealer <= 6) ? dbl(Action::Hit) : Action::Hit;
    return Action::Hit;                                    // hard 8 or less
}

} // namespace blackjack
