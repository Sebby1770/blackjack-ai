#include "blackjack/Json.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

#include "blackjack/Game.hpp"

namespace blackjack {

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x",
                                  static_cast<unsigned>(static_cast<unsigned char>(c)));
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    return out;
}

std::string jsonNumber(double value) {
    if (!std::isfinite(value)) return "null";
    char buf[32];
    for (int precision = 1; precision <= 17; ++precision) {
        std::snprintf(buf, sizeof buf, "%.*g", precision, value);
        if (std::strtod(buf, nullptr) == value) break;
    }
    return buf;
}

std::string statsToJsonObject(const std::string& agent, const Stats& s,
                              long episodes, double agree) {
    std::ostringstream os;
    os << "{"
       << "\"agent\":\"" << jsonEscape(agent) << "\","
       << "\"episodes\":" << episodes << ","
       << "\"hands\":" << s.hands << ","
       << "\"rounds_wagered\":" << s.roundsWagered << ","
       << "\"rounds_sat_out\":" << s.roundsSatOut() << ","
       << "\"wins\":" << s.wins << ","
       << "\"losses\":" << s.losses << ","
       << "\"pushes\":" << s.pushes << ","
       << "\"blackjacks\":" << s.blackjacks << ","
       << "\"bankroll\":" << jsonNumber(s.bankroll) << ","
       << "\"win_rate\":" << jsonNumber(s.winRate()) << ","
       << "\"edge_per_hand\":" << jsonNumber(s.edgePerHand()) << ","
       << "\"edge_stderr\":" << jsonNumber(s.edgeStderr()) << ","
       << "\"edge_ci95_low\":" << jsonNumber(s.edgeCi95Low()) << ","
       << "\"edge_ci95_high\":" << jsonNumber(s.edgeCi95High()) << ","
       << "\"return_per_wagered_round\":" << jsonNumber(s.returnPerWageredRound()) << ","
       << "\"opening_wagered\":" << jsonNumber(s.openingWagered) << ","
       << "\"total_wagered\":" << jsonNumber(s.totalWagered) << ","
       << "\"insurance_wagered\":" << jsonNumber(s.insuranceWagered) << ","
       << "\"return_on_wager\":" << jsonNumber(s.returnOnWager()) << ","
       << "\"return_on_wager_stderr\":" << jsonNumber(s.returnOnWagerStderr()) << ","
       << "\"avg_bet\":" << jsonNumber(s.avgBet()) << ","
       << "\"avg_total_stake\":" << jsonNumber(s.avgTotalStake()) << ","
       << "\"uncertainty\":\"" << s.uncertaintyMethod() << "\","
       << "\"batches\":" << s.batches << ","
       << "\"batch_rounds\":" << kEvaluationBatchRounds << ","
       << "\"agreement_vs_basic\":" << (agree >= 0.0 ? jsonNumber(agree) : "null")
       << "}";
    return os.str();
}

} // namespace blackjack
