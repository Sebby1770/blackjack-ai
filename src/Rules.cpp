#include "blackjack/Rules.hpp"

#include <cmath>
#include <iomanip>
#include <sstream>

#include "blackjack/Json.hpp"

namespace blackjack {

namespace {
const char* boolText(bool b) { return b ? "true" : "false"; }

// "80", "1.3", "87.5": a label number, never in exponent form.
std::string labelNumber(double value) {
    std::ostringstream os;
    os << std::setprecision(10) << value;
    return os.str();
}
} // namespace

std::string rulesToJson(const Rules& r) {
    const bool enhc = r.holeCardRule == HoleCardRule::EuropeanNoHoleCard;
    const bool obo = r.dealerBlackjackRule == DealerBlackjackRule::OriginalBetsOnly;
    std::ostringstream os;
    os << "{\"decks\":" << r.numDecks
       << ",\"dealerHitsSoft17\":" << boolText(r.dealerHitsSoft17)
       << ",\"blackjackPayout\":" << jsonNumber(r.blackjackPayout)
       << ",\"penetration\":" << jsonNumber(r.penetration)
       << ",\"allowDouble\":" << boolText(r.allowDouble)
       << ",\"allowSurrender\":" << boolText(r.allowSurrender)
       << ",\"allowInsurance\":" << boolText(r.allowInsurance)
       << ",\"allowSplit\":" << boolText(r.allowSplit)
       << ",\"doubleAfterSplit\":" << boolText(r.doubleAfterSplit)
       << ",\"maxSplitHands\":" << r.maxSplitHands
       << ",\"resplitAces\":" << boolText(r.resplitAces)
       << ",\"hitSplitAces\":" << boolText(r.hitSplitAces)
       << ",\"holeCardRule\":\"" << (enhc ? "european-no-hole-card" : "us-peek") << "\""
       << ",\"dealerBlackjackRule\":"
       << (enhc ? (obo ? "\"original-bets-only\"" : "\"all-bets-lose\"") : "null")
       << "}";
    return os.str();
}

std::string payoutLabel(double payout) {
    struct Ratio { double value; const char* label; };
    static const Ratio kKnown[] = {
        {1.5, "3:2"}, {1.2, "6:5"}, {2.0, "2:1"}, {1.0, "1:1"},
    };
    for (const Ratio& known : kKnown)
        if (std::fabs(payout - known.value) < 1e-9) return known.label;
    return labelNumber(payout) + ":1";
}

std::string rulesSummary(const Rules& r) {
    const Rules defaults;
    std::ostringstream os;
    os << r.numDecks << "D " << (r.dealerHitsSoft17 ? "H17" : "S17") << " "
       << payoutLabel(r.blackjackPayout);
    if (!r.allowDouble) os << " noDbl";
    else os << (r.doubleAfterSplit ? " DAS" : " noDAS");
    os << (r.allowSurrender ? " LS" : " noLS");
    if (!r.allowInsurance) os << " noIns";
    if (r.allowSplit) os << " split" << r.maxSplitHands;
    else os << " noSplit";
    if (r.resplitAces != defaults.resplitAces) os << (r.resplitAces ? " RSA" : " noRSA");
    if (r.hitSplitAces != defaults.hitSplitAces) os << (r.hitSplitAces ? " HSA" : " noHSA");
    if (r.holeCardRule == HoleCardRule::UsPeek) os << " US-peek";
    else if (r.dealerBlackjackRule == DealerBlackjackRule::OriginalBetsOnly)
        os << " ENHC-OBO";
    else os << " ENHC";
    // Penetration is the share of the shoe dealt before the cut card.
    os << " pen" << labelNumber(std::round((1.0 - r.penetration) * 1000.0) / 10.0);
    return os.str();
}

} // namespace blackjack
