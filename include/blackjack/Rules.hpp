#pragma once

#include <cmath>
#include <stdexcept>
#include <string>

namespace blackjack {

// When the dealer receives and checks the second card. US peek is the existing
// behaviour and remains the default. EuropeanNoHoleCard deals the dealer's
// second card only after every player hand has finished acting.
enum class HoleCardRule {
    UsPeek,
    EuropeanNoHoleCard,
};

// Liability when a late dealer blackjack is discovered in an ENHC game.
// LoseAllBets is the traditional European rule. OriginalBetsOnly (OBO) returns
// any extra split/double stake, making the strategy equivalent to a peek game.
enum class DealerBlackjackRule {
    LoseAllBets,
    OriginalBetsOnly,
};

// Configurable table rules. Defaults model a common 6-deck game: dealer stands
// on all 17, blackjack pays 3:2, doubling allowed on any two cards. Tweaking
// these lets you measure how the house edge (and the agents) respond.
struct Rules {
    int    numDecks         = 6;
    bool   dealerHitsSoft17 = false;   // false = S17, true = H17
    double blackjackPayout  = 1.5;     // 3:2 natural
    bool   allowDouble      = true;
    bool   allowSurrender   = true;    // late surrender: −0.5 units on the first decision
    bool   allowInsurance   = true;    // offered when the dealer shows an ace
    bool   allowSplit       = true;
    bool   doubleAfterSplit = true;    // DAS; never applies to locked split aces
    int    maxSplitHands    = 4;       // original hand + up to three child hands
    bool   resplitAces      = false;
    bool   hitSplitAces     = false;   // false: one card to each split ace
    // Reshuffle once fewer than this fraction of the shoe remains (the cut
    // card). 0.20 == 80% penetration, typical of a deep-dealt shoe and the
    // kind of game a card counter looks for. Smaller = better for counting.
    double penetration      = 0.20;
    // Appended after the v1.8 fields so positional aggregate initialisers from
    // older clients retain their original meaning.
    HoleCardRule holeCardRule = HoleCardRule::UsPeek;
    DealerBlackjackRule dealerBlackjackRule =
        DealerBlackjackRule::LoseAllBets; // used only by EuropeanNoHoleCard
};

// Throws std::invalid_argument for a rule set no table can deal. Environment
// calls this on construction; the CLI calls it up front so every command,
// including ones that never deal a hand, rejects the same bad flags.
inline void validateRules(const Rules& rules) {
    if (rules.numDecks < 1)
        throw std::invalid_argument("numDecks must be at least 1");
    if (!std::isfinite(rules.blackjackPayout) || rules.blackjackPayout <= 0.0)
        throw std::invalid_argument("blackjack payout must be positive");
    if (!std::isfinite(rules.penetration) ||
        rules.penetration < 0.0 || rules.penetration >= 1.0)
        throw std::invalid_argument("penetration must be in [0, 1)");
    if (rules.maxSplitHands < 1 || rules.maxSplitHands > 32)
        throw std::invalid_argument("maxSplitHands must be in [1, 32]");
}

// The rule set as a JSON object, with exactly the keys scripts/benchmark.py
// writes: decks, dealerHitsSoft17, blackjackPayout, penetration, allowDouble,
// allowSurrender, allowInsurance, allowSplit, doubleAfterSplit, maxSplitHands,
// resplitAces, hitSplitAces, holeCardRule ("us-peek" |
// "european-no-hole-card") and dealerBlackjackRule ("all-bets-lose" |
// "original-bets-only", null under US peek). Every JSON result carries it.
std::string rulesToJson(const Rules& rules);

// One-line key for a rule set, e.g. "6D S17 3:2 DAS LS split4 US-peek pen80".
// Departures from the defaults add tokens such as "noDbl", "noIns", "RSA".
std::string rulesSummary(const Rules& rules);

// Blackjack payout as a ratio: "3:2", "6:5", "2:1", "1:1", else "1.3:1".
std::string payoutLabel(double payout);

} // namespace blackjack
