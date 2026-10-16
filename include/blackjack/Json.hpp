#pragma once

#include <string>

#include "blackjack/Stats.hpp"

namespace blackjack {

// Minimal JSON writing helpers shared by the CLI and the persistence layer.

// Escape a string for use inside a JSON string literal (quotes not added).
std::string jsonEscape(const std::string& s);

// Shortest decimal that reads back as exactly `value` ("0.2", not
// "0.200000"); "null" for NaN or infinity, which JSON cannot represent.
std::string jsonNumber(double value);

// One agent result as a JSON object. `agree` < 0 writes
// "agreement_vs_basic": null. Keys are listed in README "Reproducibility".
std::string statsToJsonObject(const std::string& agent, const Stats& s,
                              long episodes, double agree = -1.0);

} // namespace blackjack
