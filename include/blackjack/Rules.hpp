#pragma once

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

} // namespace blackjack
