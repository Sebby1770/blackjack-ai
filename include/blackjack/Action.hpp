#pragma once

#include <cstddef>

namespace blackjack {

// Player actions in the stable order used by persisted Q-table rows.
enum class Action {
    Stand = 0,
    Hit = 1,
    Double = 2,
    Surrender = 3,
    Split = 4,
};

constexpr std::size_t kActionCount = 5;

// Every action-indexed table (Q rows, visit counts, persisted columns) is
// sized by kActionCount and indexed through actionIndex, so adding an action
// grows them together instead of leaving a short array behind.
constexpr std::size_t actionIndex(Action a) noexcept {
    return static_cast<std::size_t>(a);
}

constexpr bool isValidAction(Action a) noexcept {
    return actionIndex(a) < kActionCount;
}

inline const char* toString(Action a) {
    switch (a) {
        case Action::Stand:     return "Stand";
        case Action::Hit:       return "Hit";
        case Action::Double:    return "Double";
        case Action::Surrender: return "Surrender";
        case Action::Split:     return "Split";
    }
    return "?";
}

// Compact, fully-observable state used by the tabular agents. This is the
// classic Sutton & Barto blackjack representation -- (player total, dealer
// up-card, usable ace) -- extended with opening-action and pair information.
// pairValue is zero for non-pairs, 2..10 for equal-valued pairs, and 11 for
// aces. This keeps 8,8 distinct from every other hard 16.
struct State {
    int  playerTotal   = 0;   // 4..21
    int  dealerUpValue = 0;   // 2..11 (11 means the dealer shows an ace)
    bool usableAce     = false;
    bool canDouble     = false; // true only on the opening two-card decision
    int  pairValue     = 0;
    bool fromSplit     = false;
    int  pendingHands  = 0; // unfinished player hands after the active one
    int  splitOriginValue = 0;

    bool operator==(const State& o) const {
        return playerTotal == o.playerTotal &&
               dealerUpValue == o.dealerUpValue &&
               usableAce == o.usableAce &&
               canDouble == o.canDouble &&
               pairValue == o.pairValue &&
               fromSplit == o.fromSplit &&
               pendingHands == o.pendingHands &&
               splitOriginValue == o.splitOriginValue;
    }
};

// Hash so State can key an unordered_map. The fields are tiny, so packing them
// into one integer gives a perfect, collision-free hash.
struct StateHash {
    std::size_t operator()(const State& s) const {
        std::size_t h = static_cast<std::size_t>(s.playerTotal);
        h = h * 13u + static_cast<std::size_t>(s.dealerUpValue);
        h = h * 2u  + (s.usableAce ? 1u : 0u);
        h = h * 2u  + (s.canDouble ? 1u : 0u);
        h = h * 12u + static_cast<std::size_t>(s.pairValue);
        h = h * 2u + (s.fromSplit ? 1u : 0u);
        h = h * 33u + static_cast<std::size_t>(s.pendingHands);
        h = h * 12u + static_cast<std::size_t>(s.splitOriginValue);
        return h;
    }
};

} // namespace blackjack
