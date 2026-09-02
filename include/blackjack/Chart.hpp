#pragma once

#include <string>

#include "blackjack/Agent.hpp"
#include "blackjack/BasicStrategyAgent.hpp"

namespace blackjack {

// Render an agent's greedy policy as the canonical Blackjack strategy grid
// (rows = hard/soft total or pair, columns = dealer up-card; S = stand,
// H = hit, D = double, R = surrender, P = split). For a trained agent this lets you literally see how close it
// got to textbook basic strategy.
std::string strategyChart(const Agent& agent);

// Export format for strategy grids written by exportStrategyChart().
enum class ChartFormat { Text, Markdown, Csv, Html, Json };

// Write a strategy grid in the requested format. Reuses the same state walk as
// strategyChart (hard, soft, and pair grids × dealer 2-A).
std::string exportStrategyChart(const Agent& agent, ChartFormat fmt);

// Fraction of states (hard/soft totals plus every pair × dealer 2-A)
// where `learned`'s greedy action matches `basic`, considering only legal
// actions. Returns a value in [0, 1].
double policyAgreement(const Agent& learned, const BasicStrategyAgent& basic);

} // namespace blackjack
