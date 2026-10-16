#pragma once

#include <string>

#include "blackjack/Stats.hpp"

namespace blackjack {

// Where a result came from: engine version, the rule set (rulesToJson) and
// the seed the command ran with. Stored beside every row so results from
// different builds or tables are never mixed up.
struct RunContext {
    std::string version;
    std::string rules;
    unsigned seed = 0;
};

// Persists evaluation results. A CSV (stats.csv) is always appended to. When
// the project is built with USE_SQLITE defined, results are additionally
// written to a SQLite database (blackjack.db) using the schema in sql/.
//
// Schema v2 (2.0.0) adds version, seed, rules, rounds_wagered, edge_stderr,
// total_wagered and return_on_wager. An existing stats.csv with any other
// header is renamed to stats.v1.csv (stats.v1.2.csv, ... if taken) before a
// new file starts; existing SQLite rows are kept and gain the new columns.
class StatsStore {
public:
    explicit StatsStore(const std::string& dir = ".") : dir_(dir) {}

    bool recordRun(const std::string& agent, long episodes, const Stats& s,
                   const RunContext& context);

    // True if this build links SQLite (i.e. SQL persistence is active).
    static bool sqlEnabled();

    // The stats.csv header line this version writes.
    static const char* csvHeader();

private:
    std::string dir_;
};

} // namespace blackjack
