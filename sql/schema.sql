-- SQLite schema for Blackjack-with-AI run statistics (schema v2, 2.0.0).
--
-- This file documents the database the program creates at runtime. The same
-- DDL is embedded in src/Persistence.cpp so the binary is self-contained, but
-- you can also create/inspect the database by hand:
--
--     sqlite3 blackjack.db < sql/schema.sql
--     sqlite3 blackjack.db "SELECT * FROM training_runs ORDER BY id DESC LIMIT 10;"
--
-- A database written by 1.x lacks the v2 columns; the program adds them with
-- ALTER TABLE ... ADD COLUMN on its next write, so old rows survive with NULLs.

CREATE TABLE IF NOT EXISTS training_runs (
    id            INTEGER PRIMARY KEY AUTOINCREMENT,
    agent         TEXT    NOT NULL,           -- 'Q-Learning', 'Monte-Carlo', ...
    episodes      INTEGER NOT NULL,           -- training episodes (0 for non-learning agents)
    hands         INTEGER NOT NULL,           -- evaluation rounds observed (sit-outs included)
    wins          INTEGER NOT NULL,           -- over wagered rounds
    losses        INTEGER NOT NULL,
    pushes        INTEGER NOT NULL,
    blackjacks    INTEGER NOT NULL,
    bankroll      REAL    NOT NULL,           -- net units won/lost
    win_rate      REAL    NOT NULL,           -- wins / rounds_wagered
    edge_per_hand REAL    NOT NULL,           -- bankroll / hands
    created_at    TEXT    DEFAULT (datetime('now')),
    -- v2 (2.0.0)
    version         TEXT,                     -- engine version, e.g. '2.0.0'
    seed            INTEGER,                  -- --seed the command ran with
    rules           TEXT,                     -- rule set as JSON (rulesToJson)
    rounds_wagered  INTEGER,                  -- rounds with money down
    edge_stderr     REAL,                     -- SE of edge_per_hand
    total_wagered   REAL,                     -- opening + double/split + insurance
    return_on_wager REAL                      -- bankroll / total_wagered
);

-- Handy view: the best result recorded for each agent under each rule set.
DROP VIEW IF EXISTS best_by_agent;
CREATE VIEW best_by_agent AS
SELECT agent,
       rules,
       MAX(edge_per_hand) AS best_edge_per_hand,
       COUNT(*)           AS runs
FROM training_runs
GROUP BY agent, rules;
