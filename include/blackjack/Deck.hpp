#pragma once

#include <random>
#include <vector>

#include "blackjack/Card.hpp"

namespace blackjack {

// A shoe built from one or more standard 52-card decks. Dealing advances a
// cursor; shuffling rebuilds the full shoe so cards are never lost. The shoe
// also maintains the Hi-Lo running count of everything dealt since the last
// shuffle, which the card-counting agent consumes.
class Deck {
public:
    explicit Deck(int numDecks = 6, unsigned seed = std::random_device{}());

    void shuffle();                   // rebuild the full shoe and randomise it
    // Rebuild the shoe minus one physical copy of each card in `inPlay`, then
    // randomise it with a neutral count. Used when the shoe runs dry in the
    // middle of a round: the cards on the table stay on the table.
    void shuffleExcluding(const std::vector<Card>& inPlay);
    // Draw the next card (auto-reshuffles the full shoe if empty; Environment
    // reshuffles around the cards in play before that can happen). Pass
    // counted=false for a face-down hole card; call count() when it turns up.
    Card deal(bool counted = true);
    void count(const Card& c);        // apply Hi-Lo to a previously uncounted card

    std::size_t remaining() const { return cards_.size() - position_; }
    // Cards in the current shoe: numDecks * 52, less any cards held back by
    // shuffleExcluding() until the next full shuffle.
    std::size_t size() const { return cards_.size(); }
    std::size_t fullSize() const { return static_cast<std::size_t>(numDecks_) * 52; }

    // Hi-Lo running count of the *seen* cards since the last shuffle.
    int runningCount() const { return runningCount_; }

    // Hi-Lo tag: 2–6 → +1, 7–9 → 0, 10/J/Q/K/A → −1.
    static int hiLoValue(const Card& c);

    // Decks still in the shoe (fractional) -- used to derive the true count.
    double decksRemaining() const { return static_cast<double>(remaining()) / 52.0; }

private:
    void build();                     // populate cards_ with a fresh shoe

    int numDecks_;
    std::vector<Card> cards_;
    std::size_t position_ = 0;
    int runningCount_ = 0;
    std::mt19937 rng_;
};

} // namespace blackjack
