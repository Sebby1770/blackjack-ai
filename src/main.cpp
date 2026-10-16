#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "blackjack/Analyzer.hpp"
#include "blackjack/BasicStrategyAgent.hpp"
#include "blackjack/Chart.hpp"
#include "blackjack/CountingAgent.hpp"
#include "blackjack/DoubleQLearningAgent.hpp"
#include "blackjack/ExpectedSarsaAgent.hpp"
#include "blackjack/Game.hpp"
#include "blackjack/Json.hpp"
#include "blackjack/MonteCarloAgent.hpp"
#include "blackjack/Persistence.hpp"
#include "blackjack/QLearningAgent.hpp"
#include "blackjack/RandomAgent.hpp"
#include "blackjack/Rules.hpp"
#include "blackjack/SarsaAgent.hpp"

using namespace blackjack;

namespace {

constexpr const char* kVersion = "1.9.0";

// ----- tiny argument helpers ------------------------------------------------
// Bad input is a std::invalid_argument; main() reports it and exits non-zero
// instead of silently running with a default, a truncated number ("12abc"),
// or an untrained policy.

// The value after `flag`, or nullptr when the flag is absent. A flag given as
// the last argument with no value is an error, not "absent".
const std::string* flagValue(const std::vector<std::string>& a, const std::string& flag) {
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i] != flag) continue;
        if (i + 1 >= a.size())
            throw std::invalid_argument(flag + " needs a value");
        return &a[i + 1];
    }
    return nullptr;
}

long argLong(const std::vector<std::string>& a, const std::string& flag, long def) {
    const std::string* text = flagValue(a, flag);
    if (!text) return def;
    std::size_t used = 0;
    long value = 0;
    try {
        value = std::stol(*text, &used);
    } catch (const std::exception&) {
        used = 0;
    }
    if (used == 0 || used != text->size())
        throw std::invalid_argument(flag + " expects a whole number, got '" + *text + "'");
    return value;
}

long argLongInRange(const std::vector<std::string>& a, const std::string& flag,
                    long def, long lo, long hi) {
    const long value = argLong(a, flag, def);
    if (value < lo || value > hi) {
        const std::string range = hi == LONG_MAX
            ? "at least " + std::to_string(lo)
            : "between " + std::to_string(lo) + " and " + std::to_string(hi);
        throw std::invalid_argument(flag + " must be " + range + ", got " +
                                    std::to_string(value));
    }
    return value;
}

// Hand and episode counts: at least one, so "--hands -1" cannot mean "none".
long argCount(const std::vector<std::string>& a, const std::string& flag, long def) {
    return argLongInRange(a, flag, def, 1, LONG_MAX);
}

std::string argStr(const std::vector<std::string>& a, const std::string& flag,
                   const std::string& def) {
    const std::string* text = flagValue(a, flag);
    return text ? *text : def;
}

bool hasFlag(const std::vector<std::string>& a, const std::string& v) {
    return std::find(a.begin(), a.end(), v) != a.end();
}

double argDouble(const std::vector<std::string>& a, const std::string& flag, double def) {
    const std::string* text = flagValue(a, flag);
    if (!text) return def;
    std::size_t used = 0;
    double value = 0.0;
    try {
        value = std::stod(*text, &used);
    } catch (const std::exception&) {
        used = 0;
    }
    if (used == 0 || used != text->size() || !std::isfinite(value))
        throw std::invalid_argument(flag + " expects a finite number, got '" + *text + "'");
    return value;
}

// Build a Rules from CLI flags. US peek remains the default; --enhc models a
// European no-hole-card game and --enhc-obo protects added split/double bets.
Rules parseRules(const std::vector<std::string>& a) {
    Rules r;
    r.numDecks         = static_cast<int>(argLongInRange(a, "--decks", r.numDecks, 1, 1000));
    r.dealerHitsSoft17 = hasFlag(a, "--h17");
    r.blackjackPayout  = argDouble(a, "--payout", r.blackjackPayout);
    if (hasFlag(a, "--no-double")) r.allowDouble = false;
    if (hasFlag(a, "--no-surrender")) r.allowSurrender = false;
    if (hasFlag(a, "--no-insurance")) r.allowInsurance = false;
    if (hasFlag(a, "--no-split")) r.allowSplit = false;
    if (hasFlag(a, "--no-das")) r.doubleAfterSplit = false;
    r.maxSplitHands = static_cast<int>(argLongInRange(a, "--max-split-hands",
                                                      r.maxSplitHands, 1, 32));
    if (hasFlag(a, "--resplit-aces")) r.resplitAces = true;
    if (hasFlag(a, "--hit-split-aces")) r.hitSplitAces = true;
    if (hasFlag(a, "--enhc") || hasFlag(a, "--enhc-obo") ||
        hasFlag(a, "--obo")) {
        r.holeCardRule = HoleCardRule::EuropeanNoHoleCard;
    }
    if (hasFlag(a, "--enhc-obo") || hasFlag(a, "--obo")) {
        r.dealerBlackjackRule = DealerBlackjackRule::OriginalBetsOnly;
    }
    r.penetration = argDouble(a, "--penetration", r.penetration);
    validateRules(r);
    return r;
}

unsigned parseSeed(const std::vector<std::string>& a, unsigned def = 2024) {
    return static_cast<unsigned>(argLongInRange(a, "--seed", static_cast<long>(def),
                                                0, static_cast<long>(UINT_MAX)));
}

// Progress interval: --progress-every N wins; else --progress => every 10%.
long parseProgressEvery(const std::vector<std::string>& a, long episodes) {
    // 0 means "no progress output".
    if (flagValue(a, "--progress-every"))
        return argCount(a, "--progress-every", 1);
    if (hasFlag(a, "--progress")) {
        if (episodes <= 0) return 0;
        const long step = episodes / 10;
        return step > 0 ? step : 1;
    }
    return 0;
}

// ----- presentation ---------------------------------------------------------

void banner() {
    std::cout <<
        "=================================================\n"
        "   Blackjack with AI  --  C++ / Reinforcement L.\n"
        "   Q | Double-Q | SARSA | Expected-SARSA | MC | Count\n"
        "=================================================\n";
}

void rulesLine(const Rules& r) {
    std::cout << "Rules: " << r.numDecks << " decks, dealer "
              << (r.dealerHitsSoft17 ? "H17" : "S17") << ", blackjack pays "
              << payoutLabel(r.blackjackPayout) << ", double "
              << (r.allowDouble ? "allowed" : "off")
              << ", surrender " << (r.allowSurrender ? "late" : "off")
              << ", insurance " << (r.allowInsurance ? "on" : "off")
              << ", split " << (r.allowSplit ? "up to " +
                    std::to_string(r.maxSplitHands) + " hands" : "off")
              << ", DAS " << (r.doubleAfterSplit ? "on" : "off")
              << ", "
              << (r.holeCardRule == HoleCardRule::UsPeek
                      ? "US peek"
                      : (r.dealerBlackjackRule ==
                                 DealerBlackjackRule::OriginalBetsOnly
                             ? "ENHC OBO"
                             : "ENHC all-bets"))
              << ", pen " << r.penetration << ".\n";
}

void printHeader() {
    std::cout << "Agent              win%        W /      L /      P"
                 "        bankroll   edge/hand    ±95%   ret/wager  avgbet  agree%\n";
    std::cout << "-------------------------------------------------"
                 "--------------------------------------------------------------\n";
}

// win% is over rounds wagered; edge/hand is per observed round with its 95%
// half-width; ret/wager is net over total stake (doubles, splits, insurance).
void printRow(const std::string& agent, const Stats& s, double agree = -1.0) {
    std::cout << std::left << std::setw(16) << agent << std::right << std::fixed
              << std::setw(7) << std::setprecision(2) << (s.winRate() * 100.0) << "%"
              << "   " << std::setw(7) << s.wins << "/" << std::setw(7) << s.losses
              << "/" << std::setw(7) << s.pushes
              << "   bank " << std::setw(9) << std::setprecision(1) << s.bankroll
              << "   " << std::setw(8) << std::setprecision(4) << s.edgePerHand()
              << "  " << std::setw(6) << (1.96 * s.edgeStderr())
              << "   " << std::setw(8) << s.returnOnWager()
              << "   " << std::setw(4) << std::setprecision(2) << s.avgBet() << "x";
    if (agree >= 0.0) {
        std::cout << "  " << std::setw(6) << std::setprecision(1) << (agree * 100.0) << "%";
    } else {
        std::cout << "      n/a";
    }
    std::cout << "\n";
}

// Opening of every JSON object document: version, command and the rule set
// the numbers were produced under. Callers append fields and the closing '}'.
std::string jsonHead(const std::string& command, const Rules& rules) {
    return "{\"version\":\"" + std::string(kVersion) + "\",\"command\":\"" +
           command + "\",\"rules\":" + rulesToJson(rules);
}

// Provenance attached to every persisted row and printed under text results.
RunContext runContext(const Rules& rules, unsigned seed) {
    return RunContext{kVersion, rulesToJson(rules), seed};
}

void printProvenance(const Rules& rules, unsigned seed) {
    std::cout << "  [" << rulesSummary(rules) << " | seed " << seed << " | blackjack "
              << kVersion << "]\n";
}

// ----- agent construction ---------------------------------------------------

// Prepare a freshly-built tabular agent: load a saved policy if `in` is given,
// otherwise train it for `episodes` hands. A policy that cannot be loaded is
// an error: scoring an untrained table under the policy's name would report
// numbers for a model nobody trained.
void prepareTabular(TabularAgent& agent, const std::string& in, long episodes,
                    const std::function<void()>& train, bool quiet = false) {
    if (!in.empty()) {
        if (!agent.load(in))
            throw std::runtime_error("could not load a policy from '" + in + "'");
        if (!quiet)
            std::cout << "Loaded " << agent.statesLearned()
                      << " states from " << in << "\n";
    } else {
        if (!quiet) std::cout << "Training for " << episodes << " episodes...\n";
        train();
        if (!quiet)
            std::cout << "  learned " << agent.statesLearned() << " states.\n";
    }
}

// Make an agent by name. Tabular agents are loaded from `in` if given, else
// trained for `episodes` hands under `rules` with the given seed.
std::unique_ptr<Agent> makeAgent(const std::string& which, const std::string& in,
                                 long episodes, const Rules& rules, unsigned seed,
                                 long progressEvery = 0, bool quiet = false) {
    if (which == "basic")  return std::make_unique<BasicStrategyAgent>(rules);
    if (which == "random") return std::make_unique<RandomAgent>(seed);
    if (which == "count" || which == "counter")
        return std::make_unique<CountingAgent>(rules);

    if (which == "mc" || which == "montecarlo") {
        MonteCarloAgent::Config c; c.rules = rules; c.seed = seed;
        c.progressEvery = progressEvery;
        auto a = std::make_unique<MonteCarloAgent>(c);
        prepareTabular(*a, in, episodes, [&] { a->train(episodes); }, quiet);
        return a;
    }
    if (which == "dq" || which == "doubleq" || which == "double-q") {
        DoubleQLearningAgent::Config c; c.rules = rules; c.seed = seed;
        c.progressEvery = progressEvery;
        auto a = std::make_unique<DoubleQLearningAgent>(c);
        if (!in.empty()) {
            if (a->loadDual(in) && a->statesLearned() > 0) {
                if (!quiet)
                    std::cout << "Loaded dual-Q " << a->statesLearned()
                              << " states from " << in << "\n";
            } else {
                prepareTabular(*a, in, episodes, [&] { a->train(episodes); }, quiet);
            }
        } else {
            prepareTabular(*a, "", episodes, [&] { a->train(episodes); }, quiet);
        }
        return a;
    }
    if (which == "sarsa") {
        SarsaAgent::Config c; c.rules = rules; c.seed = seed;
        c.progressEvery = progressEvery;
        auto a = std::make_unique<SarsaAgent>(c);
        prepareTabular(*a, in, episodes, [&] { a->train(episodes); }, quiet);
        return a;
    }
    if (which == "esarsa" || which == "expected-sarsa" || which == "expected_sarsa" ||
        which == "expected") {
        ExpectedSarsaAgent::Config c; c.rules = rules; c.seed = seed;
        c.progressEvery = progressEvery;
        auto a = std::make_unique<ExpectedSarsaAgent>(c);
        prepareTabular(*a, in, episodes, [&] { a->train(episodes); }, quiet);
        return a;
    }
    if (which == "q" || which == "ql" || which == "qlearning" || which == "q-learning") {
        QLearningAgent::Config c; c.rules = rules; c.seed = seed;
        c.progressEvery = progressEvery;
        auto a = std::make_unique<QLearningAgent>(c);
        prepareTabular(*a, in, episodes, [&] { a->train(episodes); }, quiet);
        return a;
    }
    throw std::invalid_argument("unknown agent '" + which +
                                "' (use q, dq, sarsa, esarsa, mc, basic, random, or count)");
}

bool isLearnedAgent(const std::string& which) {
    return which == "q" || which == "ql" || which == "qlearning" || which == "q-learning" ||
           which == "mc" || which == "montecarlo" ||
           which == "dq" || which == "doubleq" || which == "double-q" ||
           which == "sarsa" ||
           which == "esarsa" || which == "expected-sarsa" ||
           which == "expected_sarsa" || which == "expected";
}

// ----- sub-commands ---------------------------------------------------------

int cmdCompare(long episodes, long hands, const Rules& rules, unsigned seed,
               bool jsonMode, long progressEvery, bool persist = true) {
    if (!jsonMode) {
        banner();
        rulesLine(rules);
        std::cout << "Seed: " << seed << "  (" << rulesSummary(rules) << ")\n";
        std::cout << "Training learners (" << episodes << " episodes each), then "
                  << "evaluating over " << hands << " hands.\n\n";
    }

    QLearningAgent::Config qc; qc.rules = rules; qc.seed = seed;
    qc.progressEvery = progressEvery;
    DoubleQLearningAgent::Config dqc; dqc.rules = rules; dqc.seed = seed;
    dqc.progressEvery = progressEvery;
    MonteCarloAgent::Config mcc; mcc.rules = rules; mcc.seed = seed;
    mcc.progressEvery = progressEvery;
    SarsaAgent::Config sc; sc.rules = rules; sc.seed = seed;
    sc.progressEvery = progressEvery;
    ExpectedSarsaAgent::Config esc; esc.rules = rules; esc.seed = seed;
    esc.progressEvery = progressEvery;

    if (!jsonMode) std::cout << "Training Q-Learning...\n";
    QLearningAgent q(qc);          q.train(episodes);
    if (!jsonMode) std::cout << "Training Double-Q...\n";
    DoubleQLearningAgent dq(dqc);  dq.train(episodes);
    if (!jsonMode) std::cout << "Training SARSA...\n";
    SarsaAgent sarsa(sc);          sarsa.train(episodes);
    if (!jsonMode) std::cout << "Training Expected-SARSA...\n";
    ExpectedSarsaAgent esarsa(esc); esarsa.train(episodes);
    if (!jsonMode) std::cout << "Training Monte-Carlo...\n";
    MonteCarloAgent mc(mcc);       mc.train(episodes);
    BasicStrategyAgent basic(rules);
    RandomAgent random(seed + 17);
    CountingAgent counter(rules);

    // Shared eval seed so every flat-bet agent sees the same shoe sequence.
    const unsigned evalSeed = seed + 1000;

    // Parallel evaluation: each evaluate() owns its own Environment; agents are
    // const during scoring, so independent threads are race-free.
    Stats sr, sb, sq, sd, ss, se, sm, scount;
    std::thread tRand([&] { sr = evaluate(random, hands, rules, evalSeed); });
    std::thread tBasic([&] { sb = evaluate(basic, hands, rules, evalSeed); });
    std::thread tQ([&] { sq = evaluate(q, hands, rules, evalSeed); });
    std::thread tDq([&] { sd = evaluate(dq, hands, rules, evalSeed); });
    std::thread tSarsa([&] { ss = evaluate(sarsa, hands, rules, evalSeed); });
    std::thread tEs([&] { se = evaluate(esarsa, hands, rules, evalSeed); });
    std::thread tMc([&] { sm = evaluate(mc, hands, rules, evalSeed); });
    std::thread tCount([&] {
        scount = evaluateCounting(counter, hands, rules, evalSeed + 1);
    });
    tRand.join();
    tBasic.join();
    tQ.join();
    tDq.join();
    tSarsa.join();
    tEs.join();
    tMc.join();
    tCount.join();

    const double aq = policyAgreement(q, basic);
    const double ad = policyAgreement(dq, basic);
    const double asr = policyAgreement(sarsa, basic);
    const double ae = policyAgreement(esarsa, basic);
    const double am = policyAgreement(mc, basic);
    const double ab = policyAgreement(basic, basic);

    if (jsonMode) {
        std::cout << jsonHead("compare", rules) << ","
                  << "\"episodes\":" << episodes << ","
                  << "\"hands\":" << hands << ","
                  << "\"seed\":" << seed << ","
                  << "\"agents\":["
                  << statsToJsonObject("Random", sr, 0)
                  << "," << statsToJsonObject("Q-Learning", sq, episodes, aq)
                  << "," << statsToJsonObject("Double-Q-Learning", sd, episodes, ad)
                  << "," << statsToJsonObject("SARSA", ss, episodes, asr)
                  << "," << statsToJsonObject("Expected-SARSA", se, episodes, ae)
                  << "," << statsToJsonObject("Monte-Carlo", sm, episodes, am)
                  << "," << statsToJsonObject("Basic-Strategy", sb, 0, ab)
                  << "," << statsToJsonObject("Card-Counter", scount, 0)
                  << "]}\n";
    } else {
        printHeader();
        printRow("Random", sr);
        printRow("Q-Learning", sq, aq);
        printRow("Double-Q", sd, ad);
        printRow("SARSA", ss, asr);
        printRow("Expected-SARSA", se, ae);
        printRow("Monte-Carlo", sm, am);
        printRow("Basic-Strategy", sb, ab);
        printRow("Card-Counter", scount);

        std::cout << std::fixed << std::setprecision(2)
                  << "\nagreement_vs_basic:  Q=" << (aq * 100.0) << "%  "
                  << "DQ=" << (ad * 100.0) << "%  "
                  << "SARSA=" << (asr * 100.0) << "%  "
                  << "ESARSA=" << (ae * 100.0) << "%  "
                  << "MC=" << (am * 100.0) << "%  "
                  << "Basic=" << (ab * 100.0) << "%\n";
    }

    if (persist) {
        StatsStore store(".");
        const RunContext ctx = runContext(rules, seed);
        store.recordRun("Random", 0, sr, ctx);
        store.recordRun("Q-Learning", episodes, sq, ctx);
        store.recordRun("Double-Q-Learning", episodes, sd, ctx);
        store.recordRun("SARSA", episodes, ss, ctx);
        store.recordRun("Expected-SARSA", episodes, se, ctx);
        store.recordRun("Monte-Carlo", episodes, sm, ctx);
        store.recordRun("Basic-Strategy", 0, sb, ctx);
        store.recordRun("Card-Counter", 0, scount, ctx);
    }

    if (!jsonMode) {
        std::cout << "\nedge/hand = avg units won per round observed, ±95% its "
                     "half-width (closer to 0 is better;\npositive means the player "
                     "is ahead). win% counts only rounds with money down.\n"
                     "ret/wager = net over everything staked, doubles, splits and "
                     "insurance included.\n"
                     "agreement_vs_basic = % of decision states whose greedy action "
                     "matches textbook basic strategy.\n"
                     "The Card-Counter varies its bet 1x-12x with the true count, so "
                     "its bankroll reflects the\ncard-counting edge -- not a flat 1-unit game.\n";
        if (persist) {
            std::cout << "Results appended to stats.csv"
                      << (StatsStore::sqlEnabled() ? " and blackjack.db (SQLite)." : ".")
                      << "\n";
        }
    }
    return 0;
}

// Save a trained policy (and Double-Q's dual tables) or fail loudly: a
// training run that cannot keep its result is an error, not a footnote.
void savePolicy(Agent& agent, const std::string& out, bool quiet) {
    auto* tab = dynamic_cast<TabularAgent*>(&agent);
    if (!tab)
        throw std::invalid_argument("--out needs a learning agent; " + agent.name() +
                                    " has no policy table to save");
    if (!tab->save(out))
        throw std::runtime_error("could not save policy to '" + out + "'");
    if (!quiet) std::cout << "Saved policy to " << out << "\n";
    if (auto* dq = dynamic_cast<DoubleQLearningAgent*>(&agent)) {
        std::string dual = out;
        if (dual.size() < 3 || dual.substr(dual.size() - 3) != ".dq") dual += ".dq";
        if (!dq->saveDual(dual))
            throw std::runtime_error("could not save policy to '" + dual + "'");
        if (!quiet) std::cout << "Saved dual-Q tables to " << dual << "\n";
    }
}

int cmdTrain(const std::vector<std::string>& args, const std::string& which,
             const Rules& rules, unsigned seed) {
    const long episodes = argCount(args, "--episodes", 500000);
    const std::string out = argStr(args, "--out", "");
    const long hands = argCount(args, "--hands", 100000);
    const bool jsonMode = hasFlag(args, "--json");
    const long progressEvery = parseProgressEvery(args, episodes);
    if (!out.empty() && !isLearnedAgent(which))
        throw std::invalid_argument("--out needs a learning agent (q, dq, sarsa, "
                                    "esarsa, or mc), not '" + which + "'");

    auto agent = makeAgent(which, "", episodes, rules, seed, progressEvery, jsonMode);
    const Stats s = evaluate(*agent, hands, rules, seed + 1000);
    if (!out.empty()) savePolicy(*agent, out, jsonMode);

    double agree = -1.0;
    if (isLearnedAgent(which) || which == "basic") {
        BasicStrategyAgent basic(rules);
        agree = policyAgreement(*agent, basic);
    }

    if (jsonMode) {
        std::cout << jsonHead("train", rules) << ","
                  << "\"seed\":" << seed << ","
                  << "\"result\":"
                  << statsToJsonObject(agent->name(), s, episodes, agree)
                  << "}\n";
    } else {
        std::cout << agent->name() << ":  " << s.summary() << "\n";
        printProvenance(rules, seed);
        if (agree >= 0.0) {
            std::cout << std::fixed << std::setprecision(2)
                      << "agreement_vs_basic: " << (agree * 100.0) << "%\n";
        }
    }

    if (hasFlag(args, "--chart") && !jsonMode) std::cout << "\n" << strategyChart(*agent);

    if (!hasFlag(args, "--no-persist"))
        StatsStore(".").recordRun(agent->name(), episodes, s, runContext(rules, seed));
    return 0;
}

int cmdEval(const std::vector<std::string>& args, const std::string& which,
            const Rules& rules, unsigned seed) {
    const long hands = argCount(args, "--hands", 200000);
    const std::string in = argStr(args, "--in", "");
    const bool jsonMode = hasFlag(args, "--json");

    if (which == "count" || which == "counter") {
        CountingAgent counter(rules);
        const Stats s = evaluateCounting(counter, hands, rules, seed);
        if (jsonMode) {
            std::cout << jsonHead("eval", rules) << ","
                      << "\"seed\":" << seed << ","
                      << "\"result\":"
                      << statsToJsonObject(counter.name(), s, 0)
                      << "}\n";
        } else {
            std::cout << counter.name() << ":  " << s.summary() << std::fixed
                      << std::setprecision(2) << "  avgBet=" << s.avgBet()
                      << "x  avgStake=" << s.avgTotalStake() << "x\n";
            printProvenance(rules, seed);
        }
        if (!hasFlag(args, "--no-persist"))
            StatsStore(".").recordRun(counter.name(), 0, s, runContext(rules, seed));
        return 0;
    }

    auto agent = makeAgent(which, in, 200000, rules, seed, 0, jsonMode);
    const Stats s = evaluate(*agent, hands, rules, seed + 1000);

    double agree = -1.0;
    if (isLearnedAgent(which) || which == "basic") {
        BasicStrategyAgent basic(rules);
        agree = policyAgreement(*agent, basic);
    }

    if (jsonMode) {
        std::cout << jsonHead("eval", rules) << ","
                  << "\"seed\":" << seed << ","
                  << "\"result\":"
                  << statsToJsonObject(agent->name(), s, 0, agree)
                  << "}\n";
    } else {
        std::cout << agent->name() << ":  " << s.summary() << "\n";
        printProvenance(rules, seed);
        if (agree >= 0.0) {
            std::cout << std::fixed << std::setprecision(2)
                      << "agreement_vs_basic: " << (agree * 100.0) << "%\n";
        }
    }

    if (!hasFlag(args, "--no-persist"))
        StatsStore(".").recordRun(agent->name(), 0, s, runContext(rules, seed));
    return 0;
}

int cmdChart(const std::vector<std::string>& args, const std::string& which,
             const Rules& rules, unsigned seed) {
    const long episodes = argCount(args, "--episodes", 1000000);
    const std::string in = argStr(args, "--in", "");
    const long progressEvery = parseProgressEvery(args, episodes);
    auto agent = makeAgent(which, in, episodes, rules, seed, progressEvery);
    std::cout << "\n" << strategyChart(*agent);
    if (isLearnedAgent(which)) {
        BasicStrategyAgent basic(rules);
        const double agree = policyAgreement(*agent, basic);
        std::cout << std::fixed << std::setprecision(2)
                  << "\nagreement_vs_basic: " << (agree * 100.0) << "%\n";
        std::cout << "Compare against textbook play with:  blackjack chart basic\n";
    }
    return 0;
}

int cmdExportChart(const std::vector<std::string>& args, const std::string& which,
                   const Rules& rules, unsigned seed) {
    const long episodes = argCount(args, "--episodes", 500000);
    const std::string in = argStr(args, "--in", "");
    const std::string fmtStr = argStr(args, "--format", "txt");
    const std::string out = argStr(args, "--out", "");
    const long progressEvery = parseProgressEvery(args, episodes);

    ChartFormat fmt = ChartFormat::Text;
    if (fmtStr == "md" || fmtStr == "markdown") fmt = ChartFormat::Markdown;
    else if (fmtStr == "csv") fmt = ChartFormat::Csv;
    else if (fmtStr == "html" || fmtStr == "htm") fmt = ChartFormat::Html;
    else if (fmtStr == "json") fmt = ChartFormat::Json;
    else if (fmtStr == "txt" || fmtStr == "text") fmt = ChartFormat::Text;
    else {
        throw std::invalid_argument("unknown --format '" + fmtStr +
                                    "' (use md, csv, html, json, or txt)");
    }

    auto agent = makeAgent(which, in, episodes, rules, seed, progressEvery);
    const std::string body = exportStrategyChart(*agent, fmt);

    if (out.empty()) {
        std::cout << body;
    } else {
        std::ofstream f(out);
        f << body;
        f.close();
        if (!f) throw std::runtime_error("could not write chart to '" + out + "'");
        std::cout << "Wrote " << which << " strategy chart (" << fmtStr
                  << ") to " << out << "\n";
    }
    return 0;
}

int cmdWatch(const std::vector<std::string>& args, const Rules& rules, unsigned seed) {
    const long n = argLongInRange(args, "--hands", 5, 1, 100000);
    std::cout << "Training a quick Q-Learning agent to watch...\n";
    QLearningAgent::Config qc; qc.rules = rules; qc.seed = seed;
    QLearningAgent q(qc);
    q.train(300000);
    watch(q, static_cast<int>(n), rules, seed + 1000);
    return 0;
}

int cmdDemo(const Rules& rules, unsigned seed, bool jsonMode) {
    // Fast, CI-friendly smoke run that exercises every learner.
    if (!jsonMode) {
        banner();
        rulesLine(rules);
        std::cout << "Demo seed: " << seed << "  (" << rulesSummary(rules) << ")\n";
    }
    const long episodes = 80000;
    const long hands    = 30000;

    QLearningAgent::Config qc; qc.rules = rules; qc.seed = seed;
    DoubleQLearningAgent::Config dqc; dqc.rules = rules; dqc.seed = seed;
    MonteCarloAgent::Config mcc; mcc.rules = rules; mcc.seed = seed;
    SarsaAgent::Config sc; sc.rules = rules; sc.seed = seed;
    ExpectedSarsaAgent::Config esc; esc.rules = rules; esc.seed = seed;

    if (!jsonMode)
        std::cout << "Training Q / Double-Q / SARSA / Expected-SARSA / MC ("
                  << episodes << " episodes)...\n";
    QLearningAgent q(qc);         q.train(episodes);
    DoubleQLearningAgent dq(dqc); dq.train(episodes);
    SarsaAgent sarsa(sc);         sarsa.train(episodes);
    ExpectedSarsaAgent es(esc);   es.train(episodes);
    MonteCarloAgent mc(mcc);      mc.train(episodes);
    BasicStrategyAgent basic(rules);

    const unsigned evalSeed = seed + 1000;
    Stats sq, sd, ss, se, sm, sb;
    std::thread t1([&] { sq = evaluate(q, hands, rules, evalSeed); });
    std::thread t2([&] { sd = evaluate(dq, hands, rules, evalSeed); });
    std::thread t3([&] { ss = evaluate(sarsa, hands, rules, evalSeed); });
    std::thread t4([&] { se = evaluate(es, hands, rules, evalSeed); });
    std::thread t5([&] { sm = evaluate(mc, hands, rules, evalSeed); });
    std::thread t6([&] { sb = evaluate(basic, hands, rules, evalSeed); });
    t1.join(); t2.join(); t3.join(); t4.join(); t5.join(); t6.join();

    const double aq = policyAgreement(q, basic);
    const double ad = policyAgreement(dq, basic);
    const double asr = policyAgreement(sarsa, basic);
    const double ae = policyAgreement(es, basic);
    const double am = policyAgreement(mc, basic);

    if (jsonMode) {
        std::cout << jsonHead("demo", rules) << ","
                  << "\"episodes\":" << episodes << ","
                  << "\"hands\":" << hands << ","
                  << "\"seed\":" << seed << ","
                  << "\"agents\":["
                  << statsToJsonObject("Q-Learning", sq, episodes, aq)
                  << "," << statsToJsonObject("Double-Q-Learning", sd, episodes, ad)
                  << "," << statsToJsonObject("SARSA", ss, episodes, asr)
                  << "," << statsToJsonObject("Expected-SARSA", se, episodes, ae)
                  << "," << statsToJsonObject("Monte-Carlo", sm, episodes, am)
                  << "," << statsToJsonObject("Basic-Strategy", sb, 0, 1.0)
                  << "]}\n";
    } else {
        printHeader();
        printRow("Q-Learning", sq, aq);
        printRow("Double-Q", sd, ad);
        printRow("SARSA", ss, asr);
        printRow("Expected-SARSA", se, ae);
        printRow("Monte-Carlo", sm, am);
        printRow("Basic-Strategy", sb, policyAgreement(basic, basic));
        std::cout << std::fixed << std::setprecision(2)
                  << "\nagreement_vs_basic:  Q=" << (aq * 100.0) << "%  "
                  << "DQ=" << (ad * 100.0) << "%  "
                  << "SARSA=" << (asr * 100.0) << "%  "
                  << "ESARSA=" << (ae * 100.0) << "%  "
                  << "MC=" << (am * 100.0) << "%\n";
    }
    return 0;
}

int interactiveMenu() {
    const Rules rules;
    std::unique_ptr<TabularAgent> trained;
    BasicStrategyAgent basic(rules);

    while (true) {
        std::cout << "\n";
        banner();
        std::cout <<
            "  1) Play Blackjack (you vs dealer, with AI hints)\n"
            "  2) Train Q-Learning agent\n"
            "  3) Train Monte Carlo agent\n"
            "  4) Train Double Q-Learning agent\n"
            "  5) Train SARSA agent\n"
            "  6) Train Expected SARSA agent\n"
            "  7) Compare all agents (incl. card counter)\n"
            "  8) Watch the AI play\n"
            "  9) Show a learned strategy chart\n"
            "  s) Save / load a learned policy\n"
            "  0) Quit\n"
            "Choose: ";
        std::string line;
        if (!std::getline(std::cin, line)) return 0;
        if (line.empty()) continue;

        switch (line[0]) {
            case '1':
                playInteractive(&basic, rules);
                break;
            case '2': {
                std::cout << "Episodes [500000]: ";
                std::string e; std::getline(std::cin, e);
                long ep = e.empty() ? 500000 : std::stol(e);
                auto q = std::make_unique<QLearningAgent>();
                q->train(ep);
                std::cout << evaluate(*q, 100000, rules).summary() << "\n";
                std::cout << std::fixed << std::setprecision(2)
                          << "agreement_vs_basic: "
                          << (policyAgreement(*q, basic) * 100.0) << "%\n";
                trained = std::move(q);
                break;
            }
            case '3': {
                std::cout << "Episodes [500000]: ";
                std::string e; std::getline(std::cin, e);
                long ep = e.empty() ? 500000 : std::stol(e);
                auto mc = std::make_unique<MonteCarloAgent>();
                mc->train(ep);
                std::cout << evaluate(*mc, 100000, rules).summary() << "\n";
                std::cout << std::fixed << std::setprecision(2)
                          << "agreement_vs_basic: "
                          << (policyAgreement(*mc, basic) * 100.0) << "%\n";
                trained = std::move(mc);
                break;
            }
            case '4': {
                std::cout << "Episodes [500000]: ";
                std::string e; std::getline(std::cin, e);
                long ep = e.empty() ? 500000 : std::stol(e);
                auto dq = std::make_unique<DoubleQLearningAgent>();
                dq->train(ep);
                std::cout << evaluate(*dq, 100000, rules).summary() << "\n";
                std::cout << std::fixed << std::setprecision(2)
                          << "agreement_vs_basic: "
                          << (policyAgreement(*dq, basic) * 100.0) << "%\n";
                trained = std::move(dq);
                break;
            }
            case '5': {
                std::cout << "Episodes [500000]: ";
                std::string e; std::getline(std::cin, e);
                long ep = e.empty() ? 500000 : std::stol(e);
                auto sa = std::make_unique<SarsaAgent>();
                sa->train(ep);
                std::cout << evaluate(*sa, 100000, rules).summary() << "\n";
                std::cout << std::fixed << std::setprecision(2)
                          << "agreement_vs_basic: "
                          << (policyAgreement(*sa, basic) * 100.0) << "%\n";
                trained = std::move(sa);
                break;
            }
            case '6': {
                std::cout << "Episodes [500000]: ";
                std::string e; std::getline(std::cin, e);
                long ep = e.empty() ? 500000 : std::stol(e);
                auto es = std::make_unique<ExpectedSarsaAgent>();
                es->train(ep);
                std::cout << evaluate(*es, 100000, rules).summary() << "\n";
                std::cout << std::fixed << std::setprecision(2)
                          << "agreement_vs_basic: "
                          << (policyAgreement(*es, basic) * 100.0) << "%\n";
                trained = std::move(es);
                break;
            }
            case '7':
                cmdCompare(500000, 200000, rules, 2024, false, 0);
                break;
            case '8':
                if (trained) watch(*trained, 5, rules);
                else cmdWatch({}, rules, 2024);
                break;
            case '9':
                if (trained) std::cout << "\n" << strategyChart(*trained);
                else std::cout << "Train an agent first (option 2-6).\n";
                break;
            case 's':
            case 'S': {
                if (!trained) {
                    std::cout << "Train an agent first (option 2-6).\n";
                    break;
                }
                std::cout << "Filename [policy.txt]: ";
                std::string f; std::getline(std::cin, f);
                if (f.empty()) f = "policy.txt";
                std::cout << (trained->save(f) ? "Saved.\n" : "Save failed.\n");
                break;
            }
            case '0':
                return 0;
            default:
                std::cout << "Unknown option.\n";
        }
    }
}

void usage() {
    std::cout <<
        "Usage:\n"
        "  blackjack                      Launch the interactive menu\n"
        "  blackjack version              Print version (" << kVersion << ")\n"
        "  blackjack play                 Play a hand against the dealer\n"
        "  blackjack compare [--episodes N] [--hands M] [--seed S] [--json]\n"
        "                    [--progress] [--progress-every N]\n"
        "                                 Train + benchmark every agent\n"
        "  blackjack train q|mc|dq|sarsa|esarsa [--episodes N] [--hands M]\n"
        "                          [--out FILE] [--chart] [--seed S] [--json]\n"
        "                          [--progress] [--progress-every N]\n"
        "  blackjack eval  q|mc|dq|sarsa|esarsa|basic|random|count\n"
        "                          [--in FILE] [--hands M] [--seed S] [--json]\n"
        "  blackjack chart q|mc|dq|sarsa|esarsa|basic|count [--in FILE]\n"
        "                                      [--episodes N] [--seed S]\n"
        "  blackjack export-chart basic|q|mc|dq|sarsa|esarsa|count [--in FILE]\n"
        "                         [--format md|csv|html|json|txt] [--out FILE]\n"
        "                         [--episodes N] [--seed S]\n"
        "  blackjack watch [--hands N] [--seed S]   Watch a trained agent play\n"
        "  blackjack demo  [--seed S] [--json]      Quick end-to-end smoke run\n"
        "  blackjack ev --player T --dealer U [--soft]   Infinite-deck action EVs\n"
        "  blackjack ev-grid [--json]                    Stand EV grid (hard 5-20)\n"
        "  blackjack ruin [--bankroll X] [--hands N]     Counting bankroll path\n"
        "  blackjack indices [--json]                    Illustrious 18 + Fab Four\n"
        "  blackjack index [--json]                      Alias for indices\n"
        "\n"
        "Rule flags (any command): --decks N  --h17  --payout X  --no-double\n"
        "                          --no-surrender  --no-insurance  --penetration F\n"
        "                          --no-split  --no-das  --max-split-hands N\n"
        "                          --resplit-aces  --hit-split-aces\n"
        "                          --enhc [--obo] | --enhc-obo\n"
        "Reproducibility:          --seed N   (default 2024 for train/eval)\n"
        "Machine-readable:         --json     (version / train / eval / compare / demo /\n"
        "                                      ev / ev-grid / ruin / indices)\n"
        "No stats.csv/blackjack.db: --no-persist (train / eval / compare)\n"
        "Training feedback:        --progress (every 10%) or --progress-every N\n"
        "Unknown options, extra arguments and --json where there is no JSON output\n"
        "are errors (exit 2), never ignored.\n";
}

} // namespace

// ----- argument validation -------------------------------------------------
// Every command lists the flags it understands. Anything else -- a typo such
// as --hand for --hands, a stray word, or --json on a command without JSON
// output -- is a usage error (exit 2) instead of a run with silent defaults.
// New flags must be registered here.

struct CommandSpec {
    std::vector<std::string> names;       // first is canonical
    std::vector<std::string> valueFlags;  // flags that take a value
    std::vector<std::string> boolFlags;   // switches
    std::size_t maxPositionals = 0;       // e.g. the agent name
    bool json = false;                    // accepts --json
};

const std::vector<std::string> kRuleValueFlags = {
    "--decks", "--payout", "--max-split-hands", "--penetration", "--seed"};
const std::vector<std::string> kRuleBoolFlags = {
    "--h17", "--no-double", "--no-surrender", "--no-insurance", "--no-split",
    "--no-das", "--resplit-aces", "--hit-split-aces", "--enhc", "--enhc-obo", "--obo"};

const std::vector<CommandSpec>& commandSpecs() {
    static const std::vector<CommandSpec> specs = {
        {{"version", "--version", "-V"}, {}, {}, 0, true},
        {{"help", "--help", "-h"}, {}, {}, 0, false},
        {{"play"}, {}, {}, 0, false},
        {{"compare"}, {"--episodes", "--hands", "--progress-every"},
         {"--progress", "--no-persist"}, 0, true},
        {{"train"}, {"--episodes", "--hands", "--out", "--progress-every"},
         {"--chart", "--progress", "--no-persist"}, 1, true},
        {{"eval"}, {"--hands", "--in"}, {"--no-persist"}, 1, true},
        {{"chart"}, {"--episodes", "--in", "--progress-every"}, {"--progress"}, 1, false},
        {{"export-chart", "export_chart"},
         {"--episodes", "--in", "--format", "--out", "--progress-every"},
         {"--progress"}, 1, false},
        {{"watch"}, {"--hands"}, {}, 0, false},
        {{"demo"}, {}, {}, 0, true},
        {{"ev"}, {"--player", "--dealer"}, {"--soft"}, 0, true},
        {{"ev-grid", "ev_grid"}, {}, {}, 0, true},
        {{"indices", "index"}, {}, {}, 0, true},
        {{"ruin"}, {"--bankroll", "--hands"}, {}, 0, true},
    };
    return specs;
}

const CommandSpec* findCommand(const std::string& name) {
    for (const CommandSpec& spec : commandSpecs())
        if (std::find(spec.names.begin(), spec.names.end(), name) != spec.names.end())
            return &spec;
    return nullptr;
}

std::size_t editDistance(const std::string& a, const std::string& b) {
    std::vector<std::size_t> row(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (std::size_t i = 1; i <= a.size(); ++i) {
        std::size_t diagonal = row[0];
        row[0] = i;
        for (std::size_t j = 1; j <= b.size(); ++j) {
            const std::size_t above = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1,
                               diagonal + (a[i - 1] == b[j - 1] ? 0 : 1)});
            diagonal = above;
        }
    }
    return row[b.size()];
}

// " (did you mean 'x'?)" for the closest candidate within two edits, else "".
std::string suggestion(const std::string& word, const std::vector<std::string>& options) {
    std::string best;
    std::size_t bestDistance = 3;
    for (const std::string& option : options) {
        const std::size_t d = editDistance(word, option);
        if (d < bestDistance) {
            bestDistance = d;
            best = option;
        }
    }
    return best.empty() ? "" : " (did you mean '" + best + "'?)";
}

// Checks args[1..] against the command's spec and returns its positionals.
std::vector<std::string> validateArgs(const CommandSpec& spec,
                                      const std::vector<std::string>& args) {
    std::vector<std::string> valueFlags = spec.valueFlags;
    valueFlags.insert(valueFlags.end(), kRuleValueFlags.begin(), kRuleValueFlags.end());
    std::vector<std::string> boolFlags = spec.boolFlags;
    boolFlags.insert(boolFlags.end(), kRuleBoolFlags.begin(), kRuleBoolFlags.end());
    boolFlags.push_back("--json");
    const auto has = [](const std::vector<std::string>& v, const std::string& x) {
        return std::find(v.begin(), v.end(), x) != v.end();
    };
    const std::string& cmd = spec.names.front();

    std::vector<std::string> positionals;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string& arg = args[i];
        const bool looksLikeFlag = arg.size() > 1 && arg[0] == '-' &&
            !std::isdigit(static_cast<unsigned char>(arg[1])) && arg[1] != '.';
        if (!looksLikeFlag) {
            if (positionals.size() >= spec.maxPositionals)
                throw std::invalid_argument("unexpected argument '" + arg + "' for '" +
                                            cmd + "'");
            positionals.push_back(arg);
            continue;
        }
        if (has(valueFlags, arg)) {
            if (i + 1 >= args.size()) throw std::invalid_argument(arg + " needs a value");
            ++i;                      // the value may itself start with '-'
            continue;
        }
        if (arg == "--json" && !spec.json)
            throw std::invalid_argument("'" + cmd + "' has no JSON output; drop --json");
        if (has(boolFlags, arg)) continue;
        std::vector<std::string> known = valueFlags;
        known.insert(known.end(), boolFlags.begin(), boolFlags.end());
        throw std::invalid_argument("unknown option '" + arg + "' for '" + cmd + "'" +
                                    suggestion(arg, known));
    }
    return positionals;
}

static int runCli(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);

    if (args.empty()) return interactiveMenu();

    const std::string& cmd = args[0];
    const CommandSpec* spec = findCommand(cmd);
    if (!spec) {
        std::vector<std::string> names;
        for (const CommandSpec& c : commandSpecs()) names.push_back(c.names.front());
        throw std::invalid_argument("unknown command '" + cmd + "'" +
                                    suggestion(cmd, names));
    }
    const std::vector<std::string> positionals = validateArgs(*spec, args);
    const std::string& name = spec->names.front();
    const auto agentArg = [&](const std::string& def) {
        return positionals.empty() ? def : positionals.front();
    };

    const Rules rules = parseRules(args);
    const unsigned seed = parseSeed(args, 2024);
    const bool jsonMode = hasFlag(args, "--json");

    if (name == "version") {
        if (jsonMode) {
            std::cout << jsonHead("version", rules) << "}\n";
        } else {
            std::cout << "blackjack " << kVersion << "\n";
        }
        return 0;
    }
    if (name == "help")    { usage(); return 0; }
    if (name == "play")    { BasicStrategyAgent advisor(rules); playInteractive(&advisor, rules, seed); return 0; }
    if (name == "compare") {
        const long episodes = argCount(args, "--episodes", 500000);
        return cmdCompare(episodes,
                          argCount(args, "--hands", 200000), rules, seed, jsonMode,
                          parseProgressEvery(args, episodes),
                          !hasFlag(args, "--no-persist"));
    }
    if (name == "train")   return cmdTrain(args, agentArg("q"), rules, seed);
    if (name == "eval")    return cmdEval(args, agentArg("basic"), rules, seed);
    if (name == "chart")   return cmdChart(args, agentArg("basic"), rules, seed);
    if (name == "export-chart")
        return cmdExportChart(args, agentArg("basic"), rules, seed);
    if (name == "watch")   return cmdWatch(args, rules, seed);
    if (name == "demo")    return cmdDemo(rules, seed, jsonMode);
    if (name == "ev") {
        const int player = static_cast<int>(argLongInRange(args, "--player", 16, 4, 21));
        const int dealer = static_cast<int>(argLongInRange(args, "--dealer", 10, 2, 11));
        const bool soft = hasFlag(args, "--soft");
        const ActionEV ev = infiniteDeckEV(player, dealer, soft, rules);
        if (jsonMode) {
            std::cout << std::fixed << std::setprecision(6)
                      << jsonHead("ev", rules)
                      << ",\"player\":" << player << ",\"dealer\":" << dealer
                      << ",\"soft\":" << (soft ? "true" : "false")
                      << ",\"stand\":" << ev.stand
                      << ",\"hit\":" << ev.hit
                      << ",\"double\":" << ev.doubleDown
                      << ",\"surrender\":" << ev.surrender << "}\n";
        } else {
            std::cout << std::fixed << std::setprecision(4)
                      << "Infinite-deck EV  player " << player
                      << (soft ? " (soft)" : "") << " vs " << dealer << "\n"
                      << "  stand      " << ev.stand << "\n"
                      << "  hit once   " << ev.hit << "\n"
                      << "  double     " << ev.doubleDown << "\n"
                      << "  surrender  " << ev.surrender << "\n";
        }
        return 0;
    }
    if (name == "ev-grid") {
        if (jsonMode) std::cout << jsonHead("ev-grid", rules) << ",\"hard\":{";
        else std::cout << "Stand EV (infinite deck)  hard totals vs dealer\n     2      3      4      5      6      7      8      9     10      A\n";
        for (int t = 20; t >= 5; --t) {
            if (jsonMode) {
                if (t != 20) std::cout << ",";
                std::cout << "\"" << t << "\":{";
            } else {
                std::cout << std::setw(3) << t;
            }
            for (int d = 2; d <= 11; ++d) {
                const ActionEV ev = infiniteDeckEV(t, d, false, rules);
                if (jsonMode) {
                    if (d != 2) std::cout << ",";
                    std::cout << "\"" << d << "\":" << std::setprecision(4) << ev.stand;
                } else {
                    std::cout << std::fixed << std::setw(7) << std::setprecision(3) << ev.stand;
                }
            }
            if (jsonMode) std::cout << "}";
            else std::cout << "\n";
        }
        if (jsonMode) std::cout << "}}\n";
        return 0;
    }
    if (name == "indices") {
        // A bare array: the browser parity test reads it as-is.
        std::cout << CountingAgent::exportIndexPlays(jsonMode);
        return 0;
    }
    if (name == "ruin") {
        CountingAgent counter(rules);
        const double bank = argDouble(args, "--bankroll", 200.0);
        if (bank < 1.0) throw std::invalid_argument("--bankroll must be at least 1 unit");
        const long hands = argCount(args, "--hands", 20000);
        const BankrollPath path = simulateBankroll(counter, bank, hands, rules, seed);
        if (jsonMode) {
            std::cout << std::fixed << std::setprecision(4)
                      << jsonHead("ruin", rules)
                      << ",\"seed\":" << seed
                      << ",\"start\":" << path.start
                      << ",\"end\":" << path.end
                      << ",\"min\":" << path.minBank
                      << ",\"max\":" << path.maxBank
                      << ",\"hands\":" << path.hands
                      << ",\"ruined_at\":" << path.ruinedAt << "}\n";
        } else {
            std::cout << std::fixed << std::setprecision(2)
                      << "Bankroll sim: start " << path.start
                      << "  end " << path.end
                      << "  min " << path.minBank
                      << "  max " << path.maxBank
                      << "  hands " << path.hands;
            if (path.ruinedAt) std::cout << "  RUIN at hand " << path.ruinedAt;
            std::cout << "\n";
        }
        return 0;
    }
    throw std::logic_error("command '" + name + "' is registered but not dispatched");
}

int main(int argc, char** argv) {
    try {
        return runCli(argc, argv);
    } catch (const std::invalid_argument& e) {
        std::cerr << "error: " << e.what() << "\n(run 'blackjack help' for usage)\n";
        return 2;
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
}
