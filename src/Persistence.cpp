#include "blackjack/Persistence.hpp"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

#include "blackjack/Json.hpp"

#ifdef USE_SQLITE
#include <sqlite3.h>
#endif

namespace blackjack {

bool StatsStore::sqlEnabled() {
#ifdef USE_SQLITE
    return true;
#else
    return false;
#endif
}

const char* StatsStore::csvHeader() {
    return "version,agent,episodes,seed,rules,hands,rounds_wagered,wins,losses,"
           "pushes,blackjacks,bankroll,win_rate,edge_per_hand,edge_stderr,"
           "total_wagered,return_on_wager";
}

namespace {

bool fileExists(const std::string& path) { return std::ifstream(path).good(); }

// RFC 4180 field: quoted when it holds a comma, quote or newline.
std::string csvField(const std::string& s) {
    if (s.find_first_of(",\"\n\r") == std::string::npos) return s;
    std::string out = "\"";
    for (char c : s) {
        if (c == '"') out += '"';
        out += c;
    }
    return out + "\"";
}

// A stats.csv written by an older version keeps its rows: move it aside to
// the first free stats.v1.csv, stats.v1.2.csv, ... and start a new file.
// Returns false only if the old file exists and could not be moved.
bool rotateOldCsv(const std::string& dir, const std::string& csv) {
    std::ifstream in(csv);
    if (!in) return true;
    std::string header;
    std::getline(in, header);
    in.close();
    if (!header.empty() && header.back() == '\r') header.pop_back();
    if (header == StatsStore::csvHeader()) return true;

    std::string target = dir + "/stats.v1.csv";
    for (int n = 2; fileExists(target); ++n)
        target = dir + "/stats.v1." + std::to_string(n) + ".csv";
    if (std::rename(csv.c_str(), target.c_str()) != 0) {
        std::cerr << "warning: " << csv << " has an older header and could not be "
                     "moved aside; not writing to it\n";
        return false;
    }
    std::cerr << "note: " << csv << " used an older column layout; kept it as "
              << target << " and started a new stats.csv\n";
    return true;
}

#ifdef USE_SQLITE
const char* kSchema =
    "CREATE TABLE IF NOT EXISTS training_runs ("
    " id            INTEGER PRIMARY KEY AUTOINCREMENT,"
    " agent         TEXT    NOT NULL,"
    " episodes      INTEGER NOT NULL,"
    " hands         INTEGER NOT NULL,"
    " wins          INTEGER NOT NULL,"
    " losses        INTEGER NOT NULL,"
    " pushes        INTEGER NOT NULL,"
    " blackjacks    INTEGER NOT NULL,"
    " bankroll      REAL    NOT NULL,"
    " win_rate      REAL    NOT NULL,"
    " edge_per_hand REAL    NOT NULL,"
    " created_at    TEXT    DEFAULT (datetime('now')),"
    " version         TEXT,"
    " seed            INTEGER,"
    " rules           TEXT,"
    " rounds_wagered  INTEGER,"
    " edge_stderr     REAL,"
    " total_wagered   REAL,"
    " return_on_wager REAL);";

// Columns added in schema v2, in order. A database from an older version
// gains them with ALTER TABLE so its rows survive (as NULLs).
const char* const kV2Columns[][2] = {
    {"version", "TEXT"},        {"seed", "INTEGER"},
    {"rules", "TEXT"},          {"rounds_wagered", "INTEGER"},
    {"edge_stderr", "REAL"},    {"total_wagered", "REAL"},
    {"return_on_wager", "REAL"},
};

const char* kView =
    "DROP VIEW IF EXISTS best_by_agent;"
    "CREATE VIEW best_by_agent AS"
    " SELECT agent, rules, MAX(edge_per_hand) AS best_edge_per_hand,"
    " COUNT(*) AS runs FROM training_runs GROUP BY agent, rules;";

bool exec(sqlite3* db, const std::string& sql) {
    char* err = nullptr;
    if (sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &err) == SQLITE_OK) return true;
    std::cerr << "sqlite: " << (err ? err : "?") << "\n";
    sqlite3_free(err);
    return false;
}

bool migrate(sqlite3* db) {
    if (!exec(db, kSchema)) return false;
    sqlite3_stmt* info = nullptr;
    if (sqlite3_prepare_v2(db, "PRAGMA table_info(training_runs);", -1, &info,
                           nullptr) != SQLITE_OK) {
        std::cerr << "sqlite: " << sqlite3_errmsg(db) << "\n";
        return false;
    }
    std::string present = ",";
    while (sqlite3_step(info) == SQLITE_ROW) {
        const unsigned char* name = sqlite3_column_text(info, 1);
        if (name) present += reinterpret_cast<const char*>(name) + std::string(",");
    }
    sqlite3_finalize(info);
    for (const auto& column : kV2Columns) {
        if (present.find("," + std::string(column[0]) + ",") != std::string::npos)
            continue;
        if (!exec(db, std::string("ALTER TABLE training_runs ADD COLUMN ") +
                          column[0] + " " + column[1] + ";"))
            return false;
    }
    return exec(db, kView);
}
#endif

} // namespace

bool StatsStore::recordRun(const std::string& agent, long episodes, const Stats& s,
                           const RunContext& context) {
    // CSV output is always written so results are never lost, regardless of
    // whether SQLite is linked.
    {
        const std::string csv = dir_ + "/stats.csv";
        if (!rotateOldCsv(dir_, csv)) return false;
        const bool exists = fileExists(csv);
        std::ofstream f(csv, std::ios::app);
        if (!f) return false;
        if (!exists) f << csvHeader() << '\n';
        f << csvField(context.version) << ',' << csvField(agent) << ',' << episodes
          << ',' << context.seed << ',' << csvField(context.rules) << ',' << s.hands
          << ',' << s.roundsWagered << ',' << s.wins << ',' << s.losses << ','
          << s.pushes << ',' << s.blackjacks << ',' << jsonNumber(s.bankroll) << ','
          << jsonNumber(s.winRate()) << ',' << jsonNumber(s.edgePerHand()) << ','
          << jsonNumber(s.edgeStderr()) << ',' << jsonNumber(s.totalWagered) << ','
          << jsonNumber(s.returnOnWager()) << '\n';
        if (!f) return false;
    }

#ifdef USE_SQLITE
    sqlite3* db = nullptr;
    const std::string path = dir_ + "/blackjack.db";
    if (sqlite3_open(path.c_str(), &db) != SQLITE_OK) {
        std::cerr << "sqlite: open failed: " << sqlite3_errmsg(db) << "\n";
        sqlite3_close(db);
        return false;
    }
    if (!migrate(db)) {
        sqlite3_close(db);
        return false;
    }

    const char* insert =
        "INSERT INTO training_runs"
        " (agent,episodes,hands,wins,losses,pushes,blackjacks,bankroll,"
        "  win_rate,edge_per_hand,version,seed,rules,rounds_wagered,edge_stderr,"
        "  total_wagered,return_on_wager)"
        " VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, insert, -1, &stmt, nullptr) != SQLITE_OK) {
        std::cerr << "sqlite: prepare failed: " << sqlite3_errmsg(db) << "\n";
        sqlite3_close(db);
        return false;
    }

    sqlite3_bind_text  (stmt, 1, agent.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64 (stmt, 2, episodes);
    sqlite3_bind_int64 (stmt, 3, s.hands);
    sqlite3_bind_int64 (stmt, 4, s.wins);
    sqlite3_bind_int64 (stmt, 5, s.losses);
    sqlite3_bind_int64 (stmt, 6, s.pushes);
    sqlite3_bind_int64 (stmt, 7, s.blackjacks);
    sqlite3_bind_double(stmt, 8, s.bankroll);
    sqlite3_bind_double(stmt, 9, s.winRate());
    sqlite3_bind_double(stmt, 10, s.edgePerHand());
    sqlite3_bind_text  (stmt, 11, context.version.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64 (stmt, 12, context.seed);
    sqlite3_bind_text  (stmt, 13, context.rules.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64 (stmt, 14, s.roundsWagered);
    sqlite3_bind_double(stmt, 15, s.edgeStderr());
    sqlite3_bind_double(stmt, 16, s.totalWagered);
    sqlite3_bind_double(stmt, 17, s.returnOnWager());

    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    if (!ok) std::cerr << "sqlite: insert failed: " << sqlite3_errmsg(db) << "\n";
    sqlite3_finalize(stmt);
    sqlite3_close(db);
    return ok;
#else
    return true;
#endif
}

} // namespace blackjack
