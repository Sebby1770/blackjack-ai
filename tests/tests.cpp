// Minimal dependency-free test harness. Returns non-zero on any failure so it
// plugs straight into CTest / CI.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "blackjack/Analyzer.hpp"
#include "blackjack/BasicStrategyAgent.hpp"
#include "blackjack/Card.hpp"
#include "blackjack/Chart.hpp"
#include "blackjack/CountingAgent.hpp"
#include "blackjack/Deck.hpp"
#include "blackjack/DoubleQLearningAgent.hpp"
#include "blackjack/Environment.hpp"
#include "blackjack/ExpectedSarsaAgent.hpp"
#include "blackjack/Game.hpp"
#include "blackjack/Hand.hpp"
#include "blackjack/Json.hpp"
#include "blackjack/MonteCarloAgent.hpp"
#include "blackjack/Persistence.hpp"
#include "blackjack/QLearningAgent.hpp"
#include "blackjack/RandomAgent.hpp"
#include "blackjack/Rules.hpp"
#include "blackjack/SarsaAgent.hpp"
#include "blackjack/Seeds.hpp"
#include "blackjack/Stats.hpp"

#ifdef USE_SQLITE
#include <sqlite3.h>
#endif

using namespace blackjack;

namespace {
int g_failures = 0;

// Expose the protected Q lookup so persistence tests can assert values.
class InspectableTabularAgent : public TabularAgent {
public:
    double value(const State& state, Action action) const {
        return qValue(state, action);
    }
    std::string name() const override { return "Inspectable-Tabular"; }
};

class InspectableDoubleQLearningAgent : public DoubleQLearningAgent {
public:
    using DoubleQLearningAgent::DoubleQLearningAgent;
    double value(const State& state, Action action) const {
        return qValue(state, action);
    }
};

bool writeTextFile(const std::string& path, const std::string& contents) {
    std::ofstream out(path);
    out << contents;
    out.close();
    return static_cast<bool>(out);
}

std::string readTextFile(const std::string& path) {
    std::ifstream in(path);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Runs `fn` and reports whether it threw an exception of type E.
template <typename E, typename F>
bool throwsAs(F&& fn) {
    try {
        fn();
    } catch (const E&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}
} // namespace

// Persisted Q rows are written in enum order, so the order is part of the
// file format: surrender stays column 3 and split is the final column.
static_assert(actionIndex(Action::Surrender) == 3, "surrender is persisted column 3");
static_assert(actionIndex(Action::Split) + 1 == kActionCount,
              "split must be the final persisted action slot");

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::cerr << "FAIL: " << #cond << "  (line " << __LINE__ << ")\n"; \
            ++g_failures;                                                    \
        }                                                                    \
    } while (0)

static bool hasAction(const std::vector<Action>& legal, Action action) {
    return std::find(legal.begin(), legal.end(), action) != legal.end();
}

static double finishByStanding(Environment& env, Environment::Step step) {
    double reward = step.reward;
    while (!step.done) {
        step = env.step(Action::Stand);
        reward += step.reward;
    }
    return reward;
}

static void testCards() {
    CHECK(Card(Rank::Ace, Suit::Spades).value() == 11);
    CHECK(Card(Rank::King, Suit::Hearts).value() == 10);
    CHECK(Card(Rank::Ten, Suit::Clubs).value() == 10);
    CHECK(Card(Rank::Seven, Suit::Diamonds).value() == 7);
    CHECK(Card(Rank::Ace, Suit::Spades).isAce());
}

static void testActionIndexing() {
    CHECK(actionIndex(Action::Stand) == 0);
    CHECK(actionIndex(Action::Hit) == 1);
    CHECK(actionIndex(Action::Double) == 2);
    CHECK(actionIndex(Action::Surrender) == 3);
    CHECK(actionIndex(Action::Split) == 4);
    CHECK(isValidAction(Action::Split));
    CHECK(!isValidAction(static_cast<Action>(kActionCount)));
}

static void testHandScoring() {
    Hand h;
    h.add(Card(Rank::Ace, Suit::Spades));
    h.add(Card(Rank::Six, Suit::Hearts));
    CHECK(h.value() == 17);          // soft 17
    CHECK(h.isSoft());
    h.add(Card(Rank::King, Suit::Clubs));
    CHECK(h.value() == 17);          // ace demoted to 1 -> hard 17
    CHECK(!h.isSoft());
    CHECK(!h.isBust());

    Hand bj;
    bj.add(Card(Rank::Ace, Suit::Spades));
    bj.add(Card(Rank::King, Suit::Spades));
    CHECK(bj.isBlackjack());
    CHECK(bj.value() == 21);

    Hand twoAces;
    twoAces.add(Card(Rank::Ace, Suit::Spades));
    twoAces.add(Card(Rank::Ace, Suit::Hearts));
    CHECK(twoAces.value() == 12);    // 11 + 1
    CHECK(twoAces.isSoft());

    Hand bust;
    bust.add(Card(Rank::King, Suit::Spades));
    bust.add(Card(Rank::Queen, Suit::Hearts));
    bust.add(Card(Rank::Five, Suit::Clubs));
    CHECK(bust.isBust());
    CHECK(bust.value() == 25);
}

static void testDeckAndCount() {
    Deck deck(1, 42);
    CHECK(deck.size() == 52);

    // Hi-Lo over a full, evenly-balanced single deck nets to zero.
    int dealt = 0;
    for (int i = 0; i < 52; ++i) { deck.deal(); ++dealt; }
    CHECK(dealt == 52);
    CHECK(deck.runningCount() == 0);     // 20x(+1) + 12x(0) + 20x(-1) = 0

    // Dealing past the end must auto-reshuffle (and reset the count), not crash.
    deck.deal();
    deck.deal();
}

static void testRuleValidationAndIllegalTransitions() {
    CHECK(throwsAs<std::invalid_argument>([] { Deck bad(0, 1); (void)bad; }));

    const auto rejects = [](Rules rules) {
        return throwsAs<std::invalid_argument>([&] { Environment bad(rules, 1); (void)bad; });
    };
    Rules bad;
    bad.blackjackPayout = 0.0;
    CHECK(rejects(bad));
    bad.blackjackPayout = std::numeric_limits<double>::quiet_NaN();
    CHECK(rejects(bad));
    bad = Rules{};
    bad.penetration = 1.0;
    CHECK(rejects(bad));
    bad.penetration = std::numeric_limits<double>::quiet_NaN();
    CHECK(rejects(bad));
    bad = Rules{};
    bad.numDecks = 0;
    CHECK(rejects(bad));
    bad = Rules{};
    bad.maxSplitHands = 0;
    CHECK(rejects(bad));
    CHECK(!throwsAs<std::invalid_argument>([] { validateRules(Rules{}); }));

    Rules noDouble;
    noDouble.allowDouble = false;
    noDouble.allowInsurance = false;
    Environment env(noDouble, 17);
    Environment::Step step = env.reset();
    while (step.done) step = env.reset();

    // An illegal or out-of-range action is refused and leaves the round live.
    CHECK(throwsAs<std::invalid_argument>([&] { (void)env.step(Action::Double); }));
    CHECK(!env.done());
    CHECK(throwsAs<std::invalid_argument>([&] { (void)env.step(static_cast<Action>(99)); }));
    CHECK(!env.done());

    step = env.step(Action::Stand);
    while (!step.done) step = env.step(Action::Stand);
    CHECK(throwsAs<std::logic_error>([&] { (void)env.step(Action::Stand); }));
    CHECK(throwsAs<std::logic_error>([&] { (void)env.resolveInsurance(false); }));

    // Answering an insurance question that was never asked is a caller bug.
    Environment noOffer(noDouble, 19);
    step = noOffer.reset();
    while (step.done) step = noOffer.reset();
    CHECK(!noOffer.insuranceOffered());
    CHECK(throwsAs<std::logic_error>([&] { (void)noOffer.resolveInsurance(false); }));
    CHECK(!noOffer.done());
}

static void testNextBetTrueCount() {
    // A cut card just behind the opening deal guarantees the next reset will
    // reshuffle, so the next wager faces a fresh-shoe count of zero even when
    // the cards on the table made the live count non-zero.
    Rules cut;
    cut.penetration = 0.999;
    cut.allowInsurance = false;
    bool sawNonZeroLiveCount = false;
    for (unsigned seed = 1; seed < 200 && !sawNonZeroLiveCount; ++seed) {
        Environment env(cut, seed);
        (void)env.reset();
        if (env.trueCount() == 0.0) continue;
        sawNonZeroLiveCount = true;
        CHECK(env.nextBetTrueCount() == 0.0);
    }
    CHECK(sawNonZeroLiveCount);

    Rules noCut;
    noCut.penetration = 0.0;
    noCut.allowInsurance = false;
    Environment env(noCut, 31);
    (void)env.reset();
    CHECK(env.nextBetTrueCount() == env.trueCount());
}

static void testDeckSeedReproducibility() {
    // Identical seeds must produce identical deal sequences.
    Deck a(2, 999);
    Deck b(2, 999);
    for (int i = 0; i < 80; ++i) {
        Card ca = a.deal();
        Card cb = b.deal();
        CHECK(ca.rank() == cb.rank());
        CHECK(ca.suit() == cb.suit());
    }

    // Different seeds must diverge (with overwhelming probability).
    Deck a2(2, 999);
    Deck c2(2, 1000);
    bool differ = false;
    for (int i = 0; i < 40; ++i) {
        const Card ca = a2.deal();
        const Card cc = c2.deal();
        if (ca.rank() != cc.rank() || ca.suit() != cc.suit()) {
            differ = true;
            break;
        }
    }
    CHECK(differ);

    // Environment with the same seed produces the same opening player totals.
    Environment e1(Rules{}, 4242);
    Environment e2(Rules{}, 4242);
    for (int i = 0; i < 50; ++i) {
        auto s1 = e1.reset();
        auto s2 = e2.reset();
        CHECK(s1.state.playerTotal == s2.state.playerTotal);
        CHECK(s1.state.dealerUpValue == s2.state.dealerUpValue);
        // Drain hands deterministically so the shoes stay in lockstep.
        while (!s1.done) s1 = e1.step(Action::Stand);
        while (!s2.done) s2 = e2.step(Action::Stand);
    }
}

static void testEnvironmentInvariants() {
    Environment env(Rules{}, 123);
    for (int i = 0; i < 2000; ++i) {
        Environment::Step s = env.reset();
        while (!s.done) {
            CHECK(!s.legal.empty());
            s = env.step(s.legal.front());          // always Stand
        }
        CHECK(s.reward >= -2.0 && s.reward <= 2.5);  // payoff is bounded (BJ 3:2 + insurance)
    }
}

static void testRulesAffectGame() {
    // No-double rules must never offer Double as a legal action.
    Rules nd; nd.allowDouble = false;
    Environment env(nd, 7);
    for (int i = 0; i < 500; ++i) {
        Environment::Step s = env.reset();
        while (!s.done) {
            for (Action a : s.legal) CHECK(a != Action::Double);
            const Action action = std::find(s.legal.begin(), s.legal.end(), Action::Hit) !=
                                      s.legal.end()
                ? Action::Hit : s.legal.front();
            s = env.step(action);
        }
    }
}

static void testH17VsS17() {
    // Under H17 the dealer hits soft 17; under S17 the dealer stands.
    // Construct a situation where the dealer holds soft 17 and the player has
    // already stood with a hard 18: H17 can bust (or improve) while S17 is done.
    //
    // We verify the rule flag changes Environment's configured behaviour by
    // checking that playOutDealer logic is exercised differently: over many
    // hands, H17 and S17 with the same seed yield different dealer outcomes
    // often enough that aggregate bankrolls diverge.

    Rules s17; s17.dealerHitsSoft17 = false;
    Rules h17; h17.dealerHitsSoft17 = true;

    BasicStrategyAgent basic;
    const Stats ss = evaluate(basic, 30000, s17, 31415);
    const Stats sh = evaluate(basic, 30000, h17, 31415);

    // Same seed + same policy but different dealer draw rule => stats differ.
    CHECK(ss.bankroll != sh.bankroll || ss.wins != sh.wins);

    // H17 is slightly worse for the player than S17 on average; we only require
    // that both edges stay in a plausible band (not a crash / NaN).
    CHECK(std::isfinite(ss.edgePerHand()));
    CHECK(std::isfinite(sh.edgePerHand()));
    CHECK(ss.edgePerHand() > -0.10 && ss.edgePerHand() < 0.05);
    CHECK(sh.edgePerHand() > -0.10 && sh.edgePerHand() < 0.05);
}

static void testBasicStrategy() {
    BasicStrategyAgent bs;
    const std::vector<Action> all{Action::Stand, Action::Hit, Action::Double};
    const std::vector<Action> noDbl{Action::Stand, Action::Hit};
    const std::vector<Action> withSplit{Action::Stand, Action::Hit, Action::Double,
                                       Action::Surrender, Action::Split};

    CHECK(bs.act(State{20, 10, false, false}, noDbl) == Action::Stand);
    CHECK(bs.act(State{16, 10, false, false}, noDbl) == Action::Hit);
    CHECK(bs.act(State{13,  6, false, false}, noDbl) == Action::Stand);
    CHECK(bs.act(State{12,  2, false, false}, noDbl) == Action::Hit);
    CHECK(bs.act(State{12,  5, false, false}, noDbl) == Action::Stand);
    CHECK(bs.act(State{11,  6, false, true},  all)   == Action::Double);
    CHECK(bs.act(State{11,  6, false, false}, noDbl) == Action::Hit);   // can't double -> hit
    CHECK(bs.act(State{18,  6, true,  false}, noDbl) == Action::Stand); // soft 18 vs 6

    // Pair rows are distinct from their hard-total fallback when Split is legal.
    CHECK(bs.act(State{16, 10, false, true, 8}, withSplit) == Action::Split);
    CHECK(bs.act(State{20,  6, false, true, 10}, withSplit) == Action::Stand);

    // Multi-deck S17/H17 table differences.
    Rules h17Rules;
    h17Rules.dealerHitsSoft17 = true;
    BasicStrategyAgent h17(h17Rules);
    const std::vector<Action> allWithSurrender{
        Action::Stand, Action::Hit, Action::Double, Action::Surrender
    };
    CHECK(bs.act(State{11, 11, false, true}, all) == Action::Hit);
    CHECK(h17.act(State{11, 11, false, true}, all) == Action::Double);
    CHECK(bs.act(State{19, 6, true, true}, all) == Action::Stand);
    CHECK(h17.act(State{19, 6, true, true}, all) == Action::Double);
    CHECK(bs.act(State{18, 2, true, true}, all) == Action::Stand);
    CHECK(h17.act(State{18, 2, true, true}, all) == Action::Double);
    CHECK(bs.act(State{17, 11, false, true}, allWithSurrender) == Action::Stand);
    CHECK(h17.act(State{17, 11, false, true}, allWithSurrender) == Action::Surrender);
    CHECK(bs.act(State{15, 11, false, true}, allWithSurrender) == Action::Hit);
    CHECK(h17.act(State{15, 11, false, true}, allWithSurrender) == Action::Surrender);
    // Split is decided before surrender: 8,8 vs A splits under H17 too.
    CHECK(h17.act(State{16, 11, false, true, 8}, withSplit) == Action::Split);
}

static void testSplitHands() {
    Rules r;
    r.allowInsurance = false;
    r.allowSurrender = false;
    r.maxSplitHands = 4;

    // Search deterministic shoes for a non-ace pair, then exercise the full
    // split lifecycle. This avoids coupling the test to one shuffled shoe.
    bool foundPair = false;
    for (unsigned seed = 1; seed < 2000 && !foundPair; ++seed) {
        Environment env(r, seed);
        Environment::Step s = env.reset();
        if (s.done || s.state.pairValue == 0 || s.state.pairValue == 11 ||
            std::find(s.legal.begin(), s.legal.end(), Action::Split) == s.legal.end()) {
            continue;
        }

        const Environment::Step afterSplit = env.step(Action::Split);
        CHECK(afterSplit.reward == 0.0);
        CHECK(env.playerHandCount() == 2);
        CHECK(env.totalWager() == 2.0);
        CHECK(env.playerHand(0).size() >= 2);
        CHECK(env.playerHand(1).size() == 1 || afterSplit.done);
        foundPair = true;

        Environment::Step next = afterSplit;
        while (!next.done) next = env.step(Action::Stand);
        CHECK(std::isfinite(next.reward));
        CHECK(env.done());
    }
    CHECK(foundPair);

    // Splitting is a real rule switch, not merely a policy preference.
    Rules disabled = r;
    disabled.allowSplit = false;
    bool checkedDisabled = false;
    for (unsigned seed = 1; seed < 2000 && !checkedDisabled; ++seed) {
        Environment env(disabled, seed);
        const Environment::Step s = env.reset();
        if (s.state.pairValue == 0 || s.done) continue;
        CHECK(std::find(s.legal.begin(), s.legal.end(), Action::Split) == s.legal.end());
        checkedDisabled = true;
    }
    CHECK(checkedDisabled);
}

static void testCountingAgent() {
    CountingAgent c;
    // Bet ramps up (never down) with the true count.
    CHECK(c.betUnits(-2.0) <= c.betUnits(0.0));
    CHECK(c.betUnits(0.0)  <= c.betUnits(3.0));
    CHECK(c.betUnits(5.0)  >  c.betUnits(0.0));
    CHECK(c.sitOut(-1.0));
    CHECK(c.sitOut(-2.0));
    CHECK(!c.sitOut(0.0));

    const std::vector<Action> all{Action::Stand, Action::Hit, Action::Double};
    const std::vector<Action> hs{Action::Stand, Action::Hit};
    const std::vector<Action> withDbl{Action::Stand, Action::Hit, Action::Double};
    const std::vector<Action> withSurr{Action::Stand, Action::Hit, Action::Surrender};

    // 16 vs 10: hit at -1, stand at 0.
    CHECK(c.decide(State{16, 10, false, false}, hs, -1.0) == Action::Hit);
    CHECK(c.decide(State{16, 10, false, false}, hs,  0.0) == Action::Stand);
    CHECK(c.decide(State{16, 10, false, false}, hs,  3.0) == Action::Stand);

    // 16 vs 9: stand at 5 (not at 4). I18 threshold is 5.
    CHECK(c.decide(State{16, 9, false, false}, hs, 4.0) == Action::Hit);
    CHECK(c.decide(State{16, 9, false, false}, hs, 5.0) == Action::Stand);

    // 13 vs 2: stand at -1, hit at -2 (I18 hits only when tc < -1).
    CHECK(c.decide(State{13, 2, false, false}, hs, -1.0) == Action::Stand);
    CHECK(c.decide(State{13, 2, false, false}, hs, -2.0) == Action::Hit);

    // 12 vs 5: stand at -2, hit at -3 (I18 hits when tc < -2).
    CHECK(c.decide(State{12, 5, false, false}, hs, -2.0) == Action::Stand);
    CHECK(c.decide(State{12, 5, false, false}, hs, -3.0) == Action::Hit);

    // 10 vs 10: double at 4 when canDouble.
    CHECK(c.decide(State{10, 10, false, true}, withDbl, 4.0) == Action::Double);
    CHECK(c.decide(State{10, 10, false, false}, hs, 4.0) == Action::Hit);

    const std::vector<Action> withSplit{Action::Stand, Action::Hit, Action::Double,
                                        Action::Split};
    CHECK(c.decide(State{20, 5, false, true, 10}, withSplit, 5.0) == Action::Split);
    CHECK(c.decide(State{20, 5, false, true, 10}, withSplit, 4.0) == Action::Stand);

    // 14 vs 10: surrender at 3 when surrender legal.
    CHECK(c.decide(State{14, 10, false, true}, withSurr, 3.0) == Action::Surrender);
    CHECK(c.decide(State{14, 10, false, false}, hs, 3.0) == Action::Hit);

    // Fab Four cells that are basic-strategy surrenders fall back to Hit below
    // their thresholds instead of surrendering at every count.
    CHECK(c.decide(State{16, 9, false, true}, withSurr, -2.0) == Action::Hit);
    CHECK(c.decide(State{16, 9, false, true}, withSurr, -1.0) == Action::Surrender);
    CHECK(c.decide(State{15, 10, false, true}, withSurr, -1.0) == Action::Hit);
    CHECK(c.decide(State{15, 10, false, true}, withSurr, 0.0) == Action::Surrender);
    // A basic-strategy surrender with no Fab Four row is unaffected.
    CHECK(c.decide(State{16, 10, false, true}, withSurr, -2.0) == Action::Surrender);

    // A pair that basic strategy splits is played as a pair: the hand-total
    // rows must not stand, surrender, or stand-on-12 it out of the split.
    const std::vector<Action> everything{Action::Stand, Action::Hit, Action::Double,
                                         Action::Surrender, Action::Split};
    CHECK(c.decide(State{16, 10, false, true, 8}, everything, 3.0) == Action::Split);
    CHECK(c.decide(State{16, 9, false, true, 8}, everything, 0.0) == Action::Split);
    CHECK(c.decide(State{12, 2, false, true, 6}, everything, 4.0) == Action::Split);
    // ...but a pair basic strategy does not split keeps the total's deviation.
    CHECK(c.decide(State{14, 10, false, true, 7}, everything, 3.0) == Action::Surrender);
    // ...and an unsplittable 8,8 (e.g. at the split cap) plays as hard 16.
    CHECK(c.decide(State{16, 10, false, false, 8}, hs, 0.0) == Action::Stand);

    Rules h17Rules;
    h17Rules.dealerHitsSoft17 = true;
    CountingAgent h17(h17Rules);
    CHECK(c.decide(State{11, 11, false, true}, withDbl, 0.0) == Action::Hit);
    CHECK(h17.decide(State{11, 11, false, true}, withDbl, 0.0) == Action::Double);

    const std::string js = CountingAgent::exportIndexPlays(true);
    CHECK(js.find("16 vs 10") != std::string::npos);

    // Returned action is always legal.
    Action a = c.decide(State{11, 6, false, true}, all, 5.0);
    CHECK(a == Action::Stand || a == Action::Hit || a == Action::Double);
}

static void testMonteCarloReturns() {
    const std::vector<double> returns =
        MonteCarloAgent::returnsToGo({1.0, 2.0, 3.0}, 0.5);
    CHECK(returns.size() == 3);
    CHECK(std::abs(returns[0] - 2.75) < 1e-12);
    CHECK(std::abs(returns[1] - 3.5) < 1e-12);
    CHECK(std::abs(returns[2] - 3.0) < 1e-12);

    bool rejected = false;
    try {
        (void)MonteCarloAgent::returnsToGo({1.0}, 1.1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    CHECK(rejected);
}

static void testStrategyChart() {
    BasicStrategyAgent bs;
    const std::string chart = strategyChart(bs);
    CHECK(chart.find("Hard totals") != std::string::npos);
    CHECK(chart.find("Soft totals") != std::string::npos);
    CHECK(chart.size() > 200);

    const std::string md = exportStrategyChart(bs, ChartFormat::Markdown);
    CHECK(md.find("| hand |") != std::string::npos);
    CHECK(md.find("Hard totals") != std::string::npos ||
          md.find("hard") != std::string::npos);

    const std::string csv = exportStrategyChart(bs, ChartFormat::Csv);
    CHECK(csv.find("section,player") != std::string::npos);
    CHECK(csv.find("hard,") != std::string::npos);
    CHECK(csv.find("soft,") != std::string::npos);

    const std::string js = exportStrategyChart(bs, ChartFormat::Json);
    CHECK(js.find("\"hard\"") != std::string::npos);
    CHECK(js.find("\"soft\"") != std::string::npos);

    const std::string html = exportStrategyChart(bs, ChartFormat::Html);
    CHECK(!html.empty());
    CHECK(html.find("<!DOCTYPE html>") != std::string::npos);
    CHECK(html.find("<table>") != std::string::npos);
    CHECK(html.find("Hard totals") != std::string::npos);
    CHECK(html.find("Soft totals") != std::string::npos);
    CHECK(html.find("class=\"S\"") != std::string::npos ||
          html.find("class=\"H\"") != std::string::npos);
    CHECK(html.find("</html>") != std::string::npos);
    CHECK(html.size() > 500);
}

static void testPolicyAgreement() {
    BasicStrategyAgent basic;
    // A policy agrees with itself at 100%.
    CHECK(policyAgreement(basic, basic) == 1.0);

    // Random agent should disagree on a meaningful fraction of states.
    RandomAgent random;
    const double r = policyAgreement(random, basic);
    CHECK(r >= 0.0 && r <= 1.0);
    CHECK(r < 0.95);   // random rarely matches basic everywhere
}

static void testDoubleQLearning() {
    DoubleQLearningAgent::Config cfg;
    cfg.seed = 42;
    InspectableDoubleQLearningAgent dq(cfg);
    dq.train(50000);
    CHECK(dq.statesLearned() > 0);

    // The averaged table must carry every action column, surrender included,
    // and every probed value must be finite.
    const std::vector<Action> full{
        Action::Stand, Action::Hit, Action::Double, Action::Surrender
    };
    bool sawSyncedSurrenderValue = false;
    for (int t = 4; t <= 21; ++t) {
        for (int d = 2; d <= 11; ++d) {
            State s{t, d, false, true};
            const Action a = dq.act(s, full);
            CHECK(hasAction(full, a));
            for (Action act : full) CHECK(std::isfinite(dq.value(s, act)));
            if (dq.value(s, Action::Surrender) != 0.0) sawSyncedSurrenderValue = true;
        }
    }
    CHECK(sawSyncedSurrenderValue);

    const Stats s = evaluate(dq, 10000, Rules{}, 555);
    CHECK(std::isfinite(s.edgePerHand()));
    CHECK(s.hands == 10000);

    // Dual save/load round-trip.
    CHECK(dq.saveDual("dq_roundtrip.policy"));
    DoubleQLearningAgent loaded;
    CHECK(loaded.loadDual("dq_roundtrip.policy"));
    CHECK(loaded.statesLearned() == dq.statesLearned());

    // Averaged tabular save also works.
    CHECK(dq.save("dq_avg.policy"));
    DoubleQLearningAgent avgLoaded;
    CHECK(avgLoaded.load("dq_avg.policy"));
    CHECK(avgLoaded.statesLearned() == dq.statesLearned());

    std::remove("dq_roundtrip.policy");
    std::remove("dq_avg.policy");
}

static void testDoubleQPersistenceCompatibility() {
    const State state{16, 10, false, true};
    const std::vector<Action> actions{
        Action::Stand, Action::Hit, Action::Double, Action::Surrender
    };
    const std::string legacyPath = "dq_legacy.policy";
    const std::string modernPath = "dq_modern.policy";
    const std::string savedPath = "dq_modern_saved.policy";
    const std::string badPath = "dq_bad.policy";

    // 1.7 dual tables have Stand/Hit/Double only; surrender must not load as
    // a free 0.0 that outranks every losing action.
    CHECK(writeTextFile(legacyPath,
        "# legacy dual q\n"
        "16 10 0 1 -0.4 -0.2 -0.3 -0.4 -0.2 -0.3\n"));
    InspectableDoubleQLearningAgent legacy;
    CHECK(legacy.loadDual(legacyPath));
    CHECK(legacy.value(state, Action::Surrender) == -0.5);
    CHECK(legacy.act(state, actions) == Action::Hit);

    // Current v3 rows: 8 state columns, then 5 actions for each table.
    CHECK(writeTextFile(modernPath,
        "# blackjack dual-q policy v3\n"
        "16 10 0 1 0 0 0 0 -1 -1 -1 0.25 -2 -1 -1 -1 0.75 -2\n"));
    InspectableDoubleQLearningAgent modern;
    CHECK(modern.loadDual(modernPath));
    CHECK(modern.value(state, Action::Surrender) == 0.5);
    CHECK(modern.act(state, actions) == Action::Surrender);
    CHECK(modern.saveDual(savedPath));

    InspectableDoubleQLearningAgent roundTrip;
    CHECK(roundTrip.loadDual(savedPath));
    CHECK(roundTrip.value(state, Action::Surrender) == 0.5);
    CHECK(roundTrip.act(state, actions) == Action::Surrender);

    // A malformed later row, an empty file, or a fractional state column must
    // not replace (or partially replace) a live policy.
    CHECK(writeTextFile(badPath,
        "16 10 0 1 0 0 0 0 -1 -1 -1 1 -2 -1 -1 -1 1 -2\n"
        "malformed row\n"));
    CHECK(!modern.loadDual(badPath));
    CHECK(writeTextFile(badPath, "# no rows\n"));
    CHECK(!modern.loadDual(badPath));
    CHECK(writeTextFile(badPath, "16.5 10 0 1 0 0 0 0 -1 -1 -1 1 -2 -1 -1 -1 1 -2\n"));
    CHECK(!modern.loadDual(badPath));
    CHECK(modern.statesLearned() == 1);
    CHECK(modern.value(state, Action::Surrender) == 0.5);

    std::remove(legacyPath.c_str());
    std::remove(modernPath.c_str());
    std::remove(savedPath.c_str());
    std::remove(badPath.c_str());
}

static void testSarsaAndExpectedSarsa() {
    SarsaAgent::Config sc; sc.seed = 77;
    SarsaAgent sarsa(sc);
    sarsa.train(80000);
    CHECK(sarsa.statesLearned() > 0);

    ExpectedSarsaAgent::Config esc; esc.seed = 77;
    ExpectedSarsaAgent es(esc);
    es.train(80000);
    CHECK(es.statesLearned() > 0);

    // Save/load round-trip via the shared tabular format.
    CHECK(sarsa.save("sarsa_roundtrip.policy"));
    SarsaAgent loaded;
    CHECK(loaded.load("sarsa_roundtrip.policy"));
    CHECK(loaded.statesLearned() == sarsa.statesLearned());

    CHECK(es.save("esarsa_roundtrip.policy"));
    ExpectedSarsaAgent esLoaded;
    CHECK(esLoaded.load("esarsa_roundtrip.policy"));
    std::remove("sarsa_roundtrip.policy");
    std::remove("esarsa_roundtrip.policy");
    CHECK(esLoaded.statesLearned() == es.statesLearned());

    // Actions are always legal.
    const std::vector<Action> full{Action::Stand, Action::Hit, Action::Double};
    for (int t = 4; t <= 21; ++t) {
        State s{t, 10, false, true};
        Action a = sarsa.act(s, full);
        CHECK(a == Action::Stand || a == Action::Hit || a == Action::Double);
        a = es.act(s, full);
        CHECK(a == Action::Stand || a == Action::Hit || a == Action::Double);
    }
}

static void testLearningBeatsRandom() {
    RandomAgent random;
    const Stats sr = evaluate(random, 20000, Rules{}, 555);

    QLearningAgent q;
    q.train(200000);
    const Stats sq = evaluate(q, 20000, Rules{}, 555);
    CHECK(q.statesLearned() > 0);
    CHECK(sq.edgePerHand() > sr.edgePerHand());     // learned policy beats random

    MonteCarloAgent mc;
    mc.train(200000);
    const Stats sm = evaluate(mc, 20000, Rules{}, 555);
    CHECK(sm.edgePerHand() > sr.edgePerHand());

    DoubleQLearningAgent dq;
    dq.train(200000);
    const Stats sd = evaluate(dq, 20000, Rules{}, 555);
    CHECK(dq.statesLearned() > 0);
    CHECK(sd.edgePerHand() > sr.edgePerHand());

    SarsaAgent sarsa;
    sarsa.train(200000);
    const Stats ss = evaluate(sarsa, 20000, Rules{}, 555);
    CHECK(sarsa.statesLearned() > 0);
    CHECK(ss.edgePerHand() > sr.edgePerHand());

    ExpectedSarsaAgent es;
    es.train(200000);
    const Stats se = evaluate(es, 20000, Rules{}, 555);
    CHECK(es.statesLearned() > 0);
    CHECK(se.edgePerHand() > sr.edgePerHand());
}

static void testExpectedSarsaFinite() {
    // Expected SARSA uses expectedEpsilonGreedyQ; ensure short training produces
    // a finite, evaluable policy (no NaNs from the expectation blend).
    ExpectedSarsaAgent es;
    es.train(10000);
    const Stats st = evaluate(es, 5000, Rules{}, 1);
    CHECK(std::isfinite(st.edgePerHand()));
    CHECK(st.hands == 5000);
    CHECK(es.statesLearned() > 0);
}

// The complete published multi-deck, dealer-stands-soft-17, double-after-split
// basic strategy chart: hard and soft totals with doubling allowed on any
// first two cards, then the pair-splitting table.
//
// Every cell is written from the published chart, not from what this agent
// returns -- the same discipline that matters anywhere a reference table is
// reimplemented. Spot-checking a handful of cells is what let hard 11 vs an
// ace sit wrong: it doubled against every upcard, where S17 strategy hits
// against the ace (measured at -0.011 EV per occurrence over 500k hands).
//
// Columns are dealer upcards 2,3,4,5,6,7,8,9,10,A.
// 'S'=stand 'H'=hit 'D'=double 'P'=split.
static void testBasicStrategyFullChart() {
    struct Row { int total; const char* cells; };

    static const Row kHard[] = {
        {21, "SSSSSSSSSS"}, {20, "SSSSSSSSSS"}, {19, "SSSSSSSSSS"},
        {18, "SSSSSSSSSS"}, {17, "SSSSSSSSSS"},
        {16, "SSSSSHHHHH"}, {15, "SSSSSHHHHH"},
        {14, "SSSSSHHHHH"}, {13, "SSSSSHHHHH"},
        {12, "HHSSSHHHHH"},
        {11, "DDDDDDDDDH"},   // hit vs the ace under S17
        {10, "DDDDDDDDHH"},
        { 9, "HDDDDHHHHH"},
        { 8, "HHHHHHHHHH"}, { 7, "HHHHHHHHHH"},
        { 6, "HHHHHHHHHH"}, { 5, "HHHHHHHHHH"},
    };

    // Soft rows are indexed by total with one ace counted as 11: A,2 = 13.
    static const Row kSoft[] = {
        {20, "SSSSSSSSSS"},   // A,9
        {19, "SSSSSSSSSS"},   // A,8  (S17: stand vs 6, unlike H17)
        {18, "SDDDDSSHHH"},   // A,7
        {17, "HDDDDHHHHH"},   // A,6
        {16, "HHDDDHHHHH"},   // A,5
        {15, "HHDDDHHHHH"},   // A,4
        {14, "HHHDDHHHHH"},   // A,3
        {13, "HHHDDHHHHH"},   // A,2
    };

    // Pair rows are indexed by card value (11 = A,A). A non-'P' cell is the
    // play the hand gets as an unsplit total, so 5,5 doubles like hard 10.
    static const Row kPairs[] = {
        {11, "PPPPPPPPPP"},   // A,A
        {10, "SSSSSSSSSS"},   // 10,10
        { 9, "PPPPPSPPSS"},   // 9,9: stand vs 7, 10, A
        { 8, "PPPPPPPPPP"},   // 8,8: split, even where hard 16 surrenders
        { 7, "PPPPPPHHHH"},
        { 6, "PPPPPHHHHH"},
        { 5, "DDDDDDDDHH"},   // never split 5s: play hard 10
        { 4, "HHHPPHHHHH"},   // DAS only
        { 3, "PPPPPPHHHH"},
        { 2, "PPPPPPHHHH"},
    };

    // The rows that change when doubling after a split is not allowed.
    static const Row kPairsNoDas[] = {
        {6, "HPPPPHHHHH"},
        {4, "HHHHHHHHHH"},
        {3, "HHPPPPHHHH"},
        {2, "HHPPPPHHHH"},
    };

    auto expected = [](char c) {
        switch (c) {
            case 'S': return Action::Stand;
            case 'D': return Action::Double;
            case 'P': return Action::Split;
            default:  return Action::Hit;
        }
    };

    BasicStrategyAgent bs;
    const std::vector<Action> all{Action::Stand, Action::Hit, Action::Double};

    for (const auto& row : kHard) {
        for (int i = 0; i < 10; ++i) {
            const int up = (i == 9) ? 11 : i + 2;   // column 9 is the ace
            const Action got = bs.act(State{row.total, up, false, true}, all);
            if (got != expected(row.cells[i])) {
                std::cerr << "FAIL hard " << row.total << " vs "
                          << (up == 11 ? "A" : std::to_string(up))
                          << ": expected " << row.cells[i] << "\n";
                ++g_failures;
            }
        }
    }

    for (const auto& row : kSoft) {
        for (int i = 0; i < 10; ++i) {
            const int up = (i == 9) ? 11 : i + 2;
            const Action got = bs.act(State{row.total, up, true, true}, all);
            if (got != expected(row.cells[i])) {
                std::cerr << "FAIL soft " << row.total << " vs "
                          << (up == 11 ? "A" : std::to_string(up))
                          << ": expected " << row.cells[i] << "\n";
                ++g_failures;
            }
        }
    }

    // Pairs are asked with every opening action legal, as at the table, so
    // the split must also win over surrendering 8,8 against 9, 10 and A.
    const std::vector<Action> opening{Action::Stand, Action::Hit, Action::Double,
                                      Action::Surrender, Action::Split};
    Rules noDasRules;
    noDasRules.doubleAfterSplit = false;
    const BasicStrategyAgent noDas(noDasRules);

    auto checkPairs = [&](const BasicStrategyAgent& agent, const Row* rows,
                          std::size_t count, const char* label) {
        for (std::size_t r = 0; r < count; ++r) {
            const int pair = rows[r].total;
            const State base = (pair == 11) ? State{12, 0, true, true, 11}
                                            : State{2 * pair, 0, false, true, pair};
            for (int i = 0; i < 10; ++i) {
                State st = base;
                st.dealerUpValue = (i == 9) ? 11 : i + 2;
                if (agent.act(st, opening) != expected(rows[r].cells[i])) {
                    std::cerr << "FAIL " << label << " pair "
                              << (pair == 11 ? "A" : std::to_string(pair))
                              << " vs "
                              << (st.dealerUpValue == 11
                                      ? "A" : std::to_string(st.dealerUpValue))
                              << ": expected " << rows[r].cells[i] << "\n";
                    ++g_failures;
                }
            }
        }
    };
    checkPairs(bs, kPairs, sizeof(kPairs) / sizeof(kPairs[0]), "DAS");
    checkPairs(noDas, kPairsNoDas, sizeof(kPairsNoDas) / sizeof(kPairsNoDas[0]),
               "no-DAS");

    // With three or more cards doubling is illegal, so every D cell must fall
    // back to the right non-double action -- hit for hard totals, but stand
    // for soft 18, where the alternative to doubling is standing pat.
    const std::vector<Action> noDbl{Action::Stand, Action::Hit};
    CHECK(bs.act(State{11, 6, false, false}, noDbl) == Action::Hit);
    CHECK(bs.act(State{10, 5, false, false}, noDbl) == Action::Hit);
    CHECK(bs.act(State{9, 4, false, false}, noDbl) == Action::Hit);
    CHECK(bs.act(State{18, 4, true, false}, noDbl) == Action::Stand);
    CHECK(bs.act(State{17, 4, true, false}, noDbl) == Action::Hit);
}

// Hard 11 is where the peek rule, the liability rule and the soft-17 rule all
// meet. Against an ace, US peek hits under S17 and doubles under H17; ENHC
// with all bets lost hits under both; OBO refunds the extra unit, so it plays
// exactly as US peek for the same soft-17 rule. Against a ten only all-bets
// ENHC hits. Every other upcard doubles in all six games.
static void testHard11AcrossRules() {
    struct Case {
        HoleCardRule hole;
        DealerBlackjackRule liability;
        bool h17;
        Action vsTen;
        Action vsAce;
        const char* label;
    };
    static const Case kCases[] = {
        {HoleCardRule::UsPeek, DealerBlackjackRule::LoseAllBets, false,
         Action::Double, Action::Hit, "US peek S17"},
        {HoleCardRule::UsPeek, DealerBlackjackRule::LoseAllBets, true,
         Action::Double, Action::Double, "US peek H17"},
        {HoleCardRule::EuropeanNoHoleCard, DealerBlackjackRule::LoseAllBets,
         false, Action::Hit, Action::Hit, "ENHC all-bets S17"},
        {HoleCardRule::EuropeanNoHoleCard, DealerBlackjackRule::LoseAllBets,
         true, Action::Hit, Action::Hit, "ENHC all-bets H17"},
        {HoleCardRule::EuropeanNoHoleCard, DealerBlackjackRule::OriginalBetsOnly,
         false, Action::Double, Action::Hit, "ENHC OBO S17"},
        {HoleCardRule::EuropeanNoHoleCard, DealerBlackjackRule::OriginalBetsOnly,
         true, Action::Double, Action::Double, "ENHC OBO H17"},
    };

    const std::vector<Action> opening{Action::Stand, Action::Hit, Action::Double,
                                      Action::Surrender};
    const std::vector<Action> noDbl{Action::Stand, Action::Hit};
    for (const Case& c : kCases) {
        Rules r;
        r.holeCardRule = c.hole;
        r.dealerBlackjackRule = c.liability;
        r.dealerHitsSoft17 = c.h17;
        const BasicStrategyAgent agent(r);
        for (int up = 2; up <= 11; ++up) {
            const Action want = (up == 11) ? c.vsAce
                              : (up == 10) ? c.vsTen : Action::Double;
            if (agent.act(State{11, up, false, true}, opening) != want) {
                std::cerr << "FAIL hard 11 vs "
                          << (up == 11 ? "A" : std::to_string(up)) << " under "
                          << c.label << ": expected " << toString(want) << "\n";
                ++g_failures;
            }
            // Past the first two cards every one of those doubles is a hit.
            CHECK(agent.act(State{11, up, false, false}, noDbl) == Action::Hit);
        }
    }

    // The default-constructed agent is the US-peek S17 game.
    CHECK(BasicStrategyAgent{}.act(State{11, 11, false, true}, opening) ==
          Action::Hit);
}

static void testMonteCarloSurrenderAction() {
    // 1.7 sized Monte Carlo visit counts for three actions, so the first
    // surrender sample wrote past the array. Explore every action uniformly.
    MonteCarloAgent::Config cfg;
    cfg.epsilonStart = 1.0;
    cfg.epsilonEnd = 1.0;
    cfg.rules.allowSurrender = true;
    cfg.seed = 1234;
    MonteCarloAgent mc(cfg);
    mc.train(5000);
    CHECK(mc.statesLearned() > 0);

    const Stats stats = evaluate(mc, 1000, cfg.rules, 4321);
    CHECK(stats.hands == 1000);
    CHECK(std::isfinite(stats.edgePerHand()));
}

static void testBasicStrategyNearBreakEven() {
    BasicStrategyAgent basic;
    const Stats sb = evaluate(basic, 50000, Rules{}, 555);
    CHECK(sb.edgePerHand() > -0.05);   // simplified basic strategy keeps the edge small
}

static void testCountingRuns() {
    CountingAgent counter;
    const Stats s = evaluateCounting(counter, 50000, Rules{}, 999);
    CHECK(s.hands == 50000);
    CHECK(s.avgBet() >= 1.0);                       // varying stake, at least 1 unit
    CHECK(s.edgePerHand() > -1.0 && s.edgePerHand() < 1.0);
}

static void testInsuranceOfferAndPeek() {
    Rules r;
    r.allowInsurance = true;
    bool sawOffer = false;
    bool sawTakeOnBjNetZeroish = false;
    for (unsigned seed = 1; seed < 400 && !(sawOffer); ++seed) {
        Environment env(r, seed);
        Environment::Step s = env.reset(true);
        if (!env.insuranceOffered()) continue;
        sawOffer = true;
        CHECK(env.dealerUpCard().isAce());
        s = env.resolveInsurance(true);
        CHECK(s.reward == 1.0 || s.reward == -0.5 || s.reward == 0.0 ||
              s.reward == 1.5 || s.reward == -1.0 || s.reward == 0.5);
        if (s.done) sawTakeOnBjNetZeroish = true;
        (void)sawTakeOnBjNetZeroish;
    }
    CHECK(sawOffer);

    CountingAgent c;
    CHECK(c.takeInsurance(3.0));
    CHECK(!c.takeInsurance(2.9));
}

static void testInfiniteDeckEV() {
    Rules r;
    r.allowSurrender = true;
    r.allowDouble = true;
    const ActionEV hard16 = infiniteDeckEV(16, 10, false, r);
    CHECK(hard16.surrender == -0.5);
    CHECK(hard16.stand < 0.0);
    CHECK(hard16.hit > hard16.stand);          // hitting 16 vs 10 is better than standing
    const ActionEV hard20 = infiniteDeckEV(20, 6, false, r);
    CHECK(hard20.stand > hard20.hit);          // standing 20 vs 6 is correct
    CHECK(std::isfinite(hard16.doubleDown));
}

static void testBankrollSimRuns() {
    CountingAgent c;
    const BankrollPath p = simulateBankroll(c, 50.0, 500, Rules{}, 7);
    CHECK(p.hands > 0);
    CHECK(p.start == 50.0);
    CHECK(std::isfinite(p.end));
}

static void testUncountedDeal() {
    Deck d(1, 7);
    const Card hole = d.deal(false);
    CHECK(d.runningCount() == 0);
    d.count(hole);
    CHECK(d.runningCount() == Deck::hiLoValue(hole));
}

static void testHoleCardNotCountedUntilReveal() {
    for (int i = 0; i < 80; ++i) {
        Environment env(Rules{}, 2024u + static_cast<unsigned>(i));
        Environment::Step s = env.reset();
        const auto player = env.player().cards();
        const auto dealer = env.dealer().cards();
        CHECK(player.size() == 2);
        CHECK(dealer.size() == 2);
        const int seen =
            Deck::hiLoValue(player[0]) +
            Deck::hiLoValue(player[1]) +
            Deck::hiLoValue(dealer[0]);
        const int hole = Deck::hiLoValue(dealer[1]);
        if (!s.done) {
            CHECK(env.runningCount() == seen);
            s = env.step(Action::Stand);
            int extra = hole;
            const auto& d = env.dealer().cards();
            for (std::size_t k = 2; k < d.size(); ++k) extra += Deck::hiLoValue(d[k]);
            CHECK(env.runningCount() == seen + extra);
        } else {
            CHECK(env.runningCount() == seen + hole);
        }
    }
}

static void testHoleCardCountedOnceAfterPlayerTerminalAction() {
    // The 1.9 table model exposes the US hole card at round end even when the
    // player busts or surrenders, so the counter sees it exactly once.
    // (Codex's draft hid it instead; BENCHMARK_PROTOCOL.md asks for this
    // observer assumption to be stated, and README/DESIGN do.)
    const auto visibleCount = [](const Environment& env) {
        int count = 0;
        for (const Card& card : env.dealer().cards()) count += Deck::hiLoValue(card);
        for (std::size_t h = 0; h < env.playerHandCount(); ++h)
            for (const Card& card : env.playerHand(h).cards()) count += Deck::hiLoValue(card);
        return count;
    };

    Rules surrenderRules;
    surrenderRules.allowSurrender = true;
    surrenderRules.allowInsurance = false;
    bool checkedSurrender = false;
    for (unsigned seed = 1; seed < 200 && !checkedSurrender; ++seed) {
        Environment env(surrenderRules, seed);
        Environment::Step step = env.reset();
        if (step.done || !hasAction(step.legal, Action::Surrender)) continue;
        step = env.step(Action::Surrender);
        CHECK(step.done);
        CHECK(env.dealer().size() == 2);
        CHECK(env.runningCount() == visibleCount(env));
        checkedSurrender = true;
    }
    CHECK(checkedSurrender);

    Rules hitRules;
    hitRules.allowInsurance = false;
    hitRules.allowSplit = false;
    bool checkedBust = false;
    for (unsigned seed = 1; seed < 200 && !checkedBust; ++seed) {
        Environment env(hitRules, seed);
        Environment::Step step = env.reset();
        if (step.done) continue;
        while (!step.done) step = env.step(Action::Hit);
        if (!env.player().isBust()) continue;
        CHECK(env.dealer().size() == 2);       // no dealer draw after a bust
        CHECK(env.runningCount() == visibleCount(env));
        checkedBust = true;
    }
    CHECK(checkedBust);
}

static void testLateSurrender() {
    Rules r;
    r.allowSurrender = true;
    Environment env(r, 99);
    bool sawSurrender = false;
    for (int i = 0; i < 2000 && !sawSurrender; ++i) {
        Environment::Step s = env.reset();
        if (s.done) continue;
        const bool offered =
            std::find(s.legal.begin(), s.legal.end(), Action::Surrender) != s.legal.end();
        CHECK(offered);
        s = env.step(Action::Surrender);
        CHECK(s.done);
        CHECK(s.reward == -0.5);
        sawSurrender = true;
    }
    CHECK(sawSurrender);

    Rules off;
    off.allowSurrender = false;
    Environment envOff(off, 3);
    for (int i = 0; i < 200; ++i) {
        Environment::Step s = envOff.reset();
        while (!s.done) {
            for (Action a : s.legal) CHECK(a != Action::Surrender);
            s = envOff.step(Action::Stand);
        }
    }

    BasicStrategyAgent bs;
    const std::vector<Action> withR{Action::Stand, Action::Hit, Action::Double, Action::Surrender};
    CHECK(bs.act(State{16, 10, false, true}, withR) == Action::Surrender);
    CHECK(bs.act(State{15, 10, false, true}, withR) == Action::Surrender);
    CHECK(bs.act(State{16, 10, false, true}, {Action::Stand, Action::Hit}) == Action::Hit);
}

static void testEuropeanNoHoleCardTiming() {
    Rules enhc;
    enhc.holeCardRule = HoleCardRule::EuropeanNoHoleCard;
    enhc.allowInsurance = false;
    enhc.allowSurrender = false;
    enhc.allowSplit = false;

    bool foundDealerNatural = false;
    for (unsigned seed = 1; seed < 5000 && !foundDealerNatural; ++seed) {
        Environment european(enhc, seed);
        Environment::Step e = european.reset();
        if (e.done || european.dealerUpCard().value() < 10) continue;

        // ENHC deals exactly three opening cards. Standing consumes no player
        // card, so the eventual dealer second card is the US game's hole card.
        CHECK(european.dealer().size() == 1);
        int visibleCount = Deck::hiLoValue(european.dealerUpCard());
        for (const Card& card : european.player().cards())
            visibleCount += Deck::hiLoValue(card);
        CHECK(european.runningCount() == visibleCount);
        const double europeanReward = finishByStanding(european, e);
        if (!european.dealer().isBlackjack()) continue;

        foundDealerNatural = true;
        CHECK(europeanReward == -1.0);
        CHECK(european.dealer().size() == 2);
        CHECK(european.runningCount() ==
              visibleCount + Deck::hiLoValue(european.dealer().cards()[1]));

        Rules us = enhc;
        us.holeCardRule = HoleCardRule::UsPeek;
        Environment american(us, seed);
        const Environment::Step a = american.reset();
        CHECK(a.done);                     // caught before any player decision
        CHECK(a.reward == -1.0);
        CHECK(american.dealer().isBlackjack());
    }
    CHECK(foundDealerNatural);

    // The next shoe card belongs to a player hit, not to a pre-dealt dealer
    // hole. Compare identical shoes: standing gives that card to the dealer;
    // hitting consumes the exact same card for the player first.
    bool verifiedPlayerDrawOrder = false;
    for (unsigned seed = 1; seed < 5000 && !verifiedPlayerDrawOrder; ++seed) {
        Environment standEnv(enhc, seed);
        Environment hitEnv(enhc, seed);
        Environment::Step standStep = standEnv.reset();
        Environment::Step hitStep = hitEnv.reset();
        if (standStep.done || !hasAction(hitStep.legal, Action::Hit)) continue;

        finishByStanding(standEnv, standStep);
        if (standEnv.dealer().size() < 2) continue;
        const Card nextCard = standEnv.dealer().cards()[1];

        hitStep = hitEnv.step(Action::Hit);
        if (hitEnv.player().isBust()) continue;
        CHECK(hitEnv.player().size() == 3);
        CHECK(hitEnv.player().cards()[2].rank() == nextCard.rank());
        CHECK(hitEnv.player().cards()[2].suit() == nextCard.suit());
        finishByStanding(hitEnv, hitStep);
        CHECK(hitEnv.dealer().size() >= 2);
        verifiedPlayerDrawOrder = true;
    }
    CHECK(verifiedPlayerDrawOrder);
}

static void testEnhcDoubleAndSplitLiability() {
    Rules all;
    all.holeCardRule = HoleCardRule::EuropeanNoHoleCard;
    all.dealerBlackjackRule = DealerBlackjackRule::LoseAllBets;
    all.allowInsurance = false;
    all.allowSurrender = false;
    all.allowSplit = false;

    Rules obo = all;
    obo.dealerBlackjackRule = DealerBlackjackRule::OriginalBetsOnly;

    bool foundDoubleNatural = false;
    for (unsigned seed = 1; seed < 10000 && !foundDoubleNatural; ++seed) {
        Environment allDouble(all, seed);
        Environment oboDouble(obo, seed);
        Environment::Step a = allDouble.reset();
        Environment::Step b = oboDouble.reset();
        CHECK(a.done == b.done);
        if (a.done || !hasAction(a.legal, Action::Double) ||
            allDouble.dealerUpCard().value() < 10) {
            continue;
        }

        a = allDouble.step(Action::Double);
        b = oboDouble.step(Action::Double);
        if (!allDouble.dealer().isBlackjack() || allDouble.player().isBust())
            continue;

        foundDoubleNatural = true;
        CHECK(a.done && b.done);
        CHECK(a.reward == -2.0);            // original + double stake collected
        CHECK(b.reward == -1.0);            // added double stake protected
        CHECK(allDouble.totalWager() == 2.0);
        CHECK(oboDouble.totalWager() == 2.0);
    }
    CHECK(foundDoubleNatural);

    // OBO protects the added double stake even if the player busts before the
    // dealer's delayed natural is known. The engine therefore settles that
    // portion only after drawing the dealer's second card.
    Environment oboBust(obo, 31337);
    bool foundBustedDoubleNatural = false;
    for (int round = 0; round < 30000 && !foundBustedDoubleNatural; ++round) {
        Environment::Step s = oboBust.reset();
        if (s.done || oboBust.dealerUpCard().value() < 10 ||
            !hasAction(s.legal, Action::Double)) {
            finishByStanding(oboBust, s);
            continue;
        }
        s = oboBust.step(Action::Double);
        if (!oboBust.player().isBust() || !oboBust.dealer().isBlackjack())
            continue;
        foundBustedDoubleNatural = true;
        CHECK(s.done);
        CHECK(s.reward == -1.0);
        CHECK(oboBust.dealer().size() == 2);
    }
    CHECK(foundBustedDoubleNatural);

    all.allowDouble = false;
    all.allowSplit = true;
    all.maxSplitHands = 2;
    obo = all;
    obo.dealerBlackjackRule = DealerBlackjackRule::OriginalBetsOnly;
    bool foundSplitNatural = false;
    for (unsigned seed = 1; seed < 30000 && !foundSplitNatural; ++seed) {
        Environment allSplit(all, seed);
        Environment oboSplit(obo, seed);
        Environment::Step a = allSplit.reset();
        Environment::Step b = oboSplit.reset();
        if (a.done || !hasAction(a.legal, Action::Split) ||
            a.state.pairValue == 11 || allSplit.dealerUpCard().value() < 10) {
            continue;
        }

        a = allSplit.step(Action::Split);
        b = oboSplit.step(Action::Split);
        const double allReward = finishByStanding(allSplit, a);
        const double oboReward = finishByStanding(oboSplit, b);
        if (!allSplit.dealer().isBlackjack()) continue;

        foundSplitNatural = true;
        CHECK(allSplit.playerHandCount() == 2);
        CHECK(allReward == -2.0);            // both split boxes exposed
        CHECK(oboReward == -1.0);            // one original bet, one returned
    }
    CHECK(foundSplitNatural);
}

static void testEnhcInsuranceAndSurrender() {
    Rules rules;
    rules.holeCardRule = HoleCardRule::EuropeanNoHoleCard;
    rules.allowInsurance = true;
    rules.allowSplit = false;
    rules.allowDouble = false;

    Environment env(rules, 411);
    bool foundInsuredNatural = false;
    bool foundTenWithoutSurrender = false;
    bool foundAceWithoutSurrender = false;
    bool foundNineWithSurrender = false;
    for (int round = 0; round < 20000 &&
         !(foundInsuredNatural && foundTenWithoutSurrender &&
           foundAceWithoutSurrender &&
           foundNineWithSurrender); ++round) {
        Environment::Step s = env.reset(true);
        const int up = env.dealerUpCard().value();
        if (!s.done && up == 10)
            foundTenWithoutSurrender =
                !hasAction(s.legal, Action::Surrender) ||
                foundTenWithoutSurrender;
        if (!s.done && up == 9)
            foundNineWithSurrender =
                hasAction(s.legal, Action::Surrender) ||
                foundNineWithSurrender;

        if (env.insuranceOffered() && !env.player().isBlackjack()) {
            CHECK(env.dealer().size() == 1);
            s = env.resolveInsurance(true);
            CHECK(!s.done);
            CHECK(env.dealer().size() == 1); // still no peek after buying it
            CHECK(!hasAction(s.legal, Action::Surrender));
            foundAceWithoutSurrender = true;
            const double reward = finishByStanding(env, s);
            if (env.dealer().isBlackjack()) {
                foundInsuredNatural = true;
                CHECK(reward == 0.0);        // -1 main +1 insurance profit
            }
        } else {
            if (env.insuranceOffered()) {
                s = env.resolveInsurance(false);
                if (!s.done) {
                    CHECK(!hasAction(s.legal, Action::Surrender));
                    foundAceWithoutSurrender = true;
                }
            }
            finishByStanding(env, s);
        }
    }
    CHECK(foundInsuredNatural);
    CHECK(foundTenWithoutSurrender);
    CHECK(foundAceWithoutSurrender);
    CHECK(foundNineWithSurrender);

    // Buying insurance on a player natural is even money: the deferred ENHC
    // outcome is exactly +1 whether or not the dealer's eventual card is a ten.
    Environment evenMoney(rules, 917);
    bool foundEvenMoney = false;
    for (int round = 0; round < 30000 && !foundEvenMoney; ++round) {
        Environment::Step s = evenMoney.reset(true);
        if (evenMoney.insuranceOffered() && evenMoney.player().isBlackjack()) {
            CHECK(evenMoney.dealer().size() == 1);
            s = evenMoney.resolveInsurance(true);
            CHECK(s.done);
            CHECK(s.reward == 1.0);
            CHECK(evenMoney.dealer().size() == 2);
            foundEvenMoney = true;
        } else {
            if (evenMoney.insuranceOffered()) s = evenMoney.resolveInsurance(false);
            finishByStanding(evenMoney, s);
        }
    }
    CHECK(foundEvenMoney);
}

static void testEnhcBasicStrategy() {
    Rules enhc;
    enhc.holeCardRule = HoleCardRule::EuropeanNoHoleCard;
    enhc.dealerBlackjackRule = DealerBlackjackRule::LoseAllBets;
    enhc.dealerHitsSoft17 = true;
    BasicStrategyAgent european(enhc);

    Rules obo = enhc;
    obo.dealerBlackjackRule = DealerBlackjackRule::OriginalBetsOnly;
    BasicStrategyAgent protectedBets(obo);
    const std::vector<Action> legal{Action::Stand, Action::Hit, Action::Double,
                                    Action::Split};
    const std::vector<Action> syntheticChartLegal{
        Action::Stand, Action::Hit, Action::Double, Action::Surrender,
        Action::Split};

    CHECK(european.act(State{11, 10, false, true}, legal) == Action::Hit);
    CHECK(protectedBets.act(State{11, 10, false, true}, legal) == Action::Double);
    CHECK(european.act(State{11, 11, false, true}, legal) == Action::Hit);
    CHECK(protectedBets.act(State{11, 11, false, true}, legal) == Action::Double);
    CHECK(european.act(State{16, 10, false, true, 8}, legal) == Action::Hit);
    CHECK(european.act(State{16, 10, false, true, 8}, syntheticChartLegal) ==
          Action::Hit);
    CHECK(protectedBets.act(State{16, 10, false, true, 8}, legal) == Action::Split);
    CHECK(european.act(State{12, 11, true, true, 11}, legal) == Action::Hit);
    CHECK(protectedBets.act(State{12, 11, true, true, 11}, legal) == Action::Split);
    CHECK(european.act(State{12, 10, true, true, 11}, legal) == Action::Split);

    Rules us;
    const ActionEV usEv = infiniteDeckEV(11, 10, false, us);
    const ActionEV enhcEv = infiniteDeckEV(11, 10, false, enhc);
    const ActionEV oboEv = infiniteDeckEV(11, 10, false, obo);
    // ActionEV::hit is one card then stand, so it understates hitting 11 and
    // cannot settle double-versus-hit; that chart cell was measured by
    // playing both branches (see BasicStrategyAgent). These check only that
    // the double is priced with the right liability.
    CHECK(enhcEv.doubleDown < usEv.doubleDown);
    CHECK(oboEv.doubleDown > enhcEv.doubleDown);
    CHECK(enhcEv.surrender == enhcEv.stand); // unresolved natural: not legal
}

static void testPolicyRoundTrip() {
    QLearningAgent q;
    q.train(50000);
    CHECK(q.save("q_roundtrip.policy"));
    QLearningAgent loaded;
    CHECK(loaded.load("q_roundtrip.policy"));
    CHECK(loaded.statesLearned() == q.statesLearned());
    std::remove("q_roundtrip.policy");
}

static void testPolicyPersistenceCompatibilityAndStrictness() {
    const State state{16, 10, false, true};
    const std::vector<Action> actions{
        Action::Stand, Action::Hit, Action::Double, Action::Surrender
    };
    const std::string legacyPath = "q_legacy.policy";
    const std::string precisePath = "q_precise.policy";
    const std::string savedAPath = "q_saved_a.policy";
    const std::string savedBPath = "q_saved_b.policy";
    const std::string badPath = "q_bad.policy";

    // v1 rows predate surrender: it loads at its known -0.5, not a free 0.0.
    CHECK(writeTextFile(legacyPath,
        "# blackjack policy v1\n"
        "16 10 0 1 -0.4 -0.2 -0.3\n"));
    InspectableTabularAgent legacy;
    CHECK(legacy.load(legacyPath));
    CHECK(legacy.value(state, Action::Surrender) == -0.5);
    CHECK(legacy.act(state, actions) == Action::Hit);

    // 1.7's v2 rows carry surrender; full double precision survives a save.
    const double precise = 0.12345678901234566;
    CHECK(writeTextFile(precisePath,
        "# blackjack policy v2\n"
        "16 10 0 1 -1 -1 -1 0.12345678901234566\n"));
    InspectableTabularAgent modern;
    CHECK(modern.load(precisePath));
    CHECK(modern.value(state, Action::Surrender) == precise);
    CHECK(modern.save(savedAPath));
    CHECK(modern.save(savedBPath));
    CHECK(readTextFile(savedAPath) == readTextFile(savedBPath));

    InspectableTabularAgent roundTrip;
    CHECK(roundTrip.load(savedAPath));
    CHECK(roundTrip.value(state, Action::Surrender) == precise);

    // Loading is all-or-nothing and rejects short rows, duplicate states,
    // files with no rows, trailing tokens, out-of-range or fractional state
    // fields, and non-finite values.
    const char* const badFiles[] = {
        "16 10 0 1 -1 -1 -1 1\n17 10 0 1 -1 -1\n",
        "16 10 0 1 -1 -1 -1 1\n16 10 0 1 -1 -1 -1 1\n",
        "# no rows\n",
        "16 10 0 1 -1 -1 -1 1 trailing\n",
        "22 10 0 1 -1 -1 -1 1\n",
        "16.5 10 0 1 -1 -1 -1 1\n",
        "16 10 0 1 -1 -1 -1 nan\n",
        "16 10 0 1 0 0 0 0 -1 -1 -1 1 inf\n",
    };
    for (const char* contents : badFiles) {
        CHECK(writeTextFile(badPath, contents));
        CHECK(!modern.load(badPath));
        CHECK(modern.statesLearned() == 1);
        CHECK(modern.value(state, Action::Surrender) == precise);
    }

    std::remove(legacyPath.c_str());
    std::remove(precisePath.c_str());
    std::remove(savedAPath.c_str());
    std::remove(savedBPath.c_str());
    std::remove(badPath.c_str());
}

// Every physical card in a round is unique, even when the shoe runs dry mid-
// round. Before 2.0 Deck::deal() rebuilt the full shoe, so cards still on the
// table could be dealt a second time (5,292 rounds in 500k at penetration 0).
static bool roundHasDuplicateCard(const Environment& env) {
    std::vector<int> seen;
    auto add = [&](const Hand& hand) {
        for (const Card& c : hand.cards())
            seen.push_back(static_cast<int>(c.rank()) * 4 + static_cast<int>(c.suit()));
    };
    for (std::size_t h = 0; h < env.playerHandCount(); ++h) add(env.playerHand(h));
    add(env.dealer());
    std::sort(seen.begin(), seen.end());
    return std::adjacent_find(seen.begin(), seen.end()) != seen.end();
}

static void testMidRoundReshuffleNoDuplicates() {
    for (double penetration : {0.0, 0.20}) {
        Rules r;
        r.numDecks = 1;
        r.penetration = penetration;
        BasicStrategyAgent basic(r);
        Environment env(r, 99);
        long duplicates = 0;
        for (long round = 0; round < 200000; ++round) {
            Environment::Step step = env.reset();
            while (!step.done) step = env.step(basic.act(step.state, step.legal));
            if (roundHasDuplicateCard(env)) ++duplicates;
        }
        CHECK(duplicates == 0);
    }

    // The rebuilt shoe omits exactly the in-play cards and starts a neutral
    // count, so dealing it out leaves the negated Hi-Lo of the excluded cards.
    Deck deck(1, 5);
    const std::vector<Card> inPlay{Card(Rank::Ace, Suit::Spades),
                                   Card(Rank::Five, Suit::Hearts),
                                   Card(Rank::King, Suit::Clubs),
                                   Card(Rank::Two, Suit::Diamonds),
                                   Card(Rank::Three, Suit::Diamonds)};
    deck.deal();
    deck.shuffleExcluding(inPlay);
    CHECK(deck.size() == 47);
    CHECK(deck.remaining() == 47);
    CHECK(deck.runningCount() == 0);
    bool dealtExcluded = false;
    for (int i = 0; i < 47; ++i) {
        const Card c = deck.deal();
        for (const Card& x : inPlay)
            if (c.rank() == x.rank() && c.suit() == x.suit()) dealtExcluded = true;
    }
    CHECK(!dealtExcluded);
    CHECK(deck.runningCount() == -1);   // -(−1 +1 −1 +1 +1)
    deck.shuffle();                     // a normal shuffle restores every card
    CHECK(deck.size() == 52);
}

static void testSplitHandNotLabelledBlackjack() {
    Hand ak;
    ak.add(Card(Rank::Ace, Suit::Spades));
    ak.add(Card(Rank::King, Suit::Hearts));
    CHECK(ak.toString() == "A♠ K♥ (soft 21, blackjack)");
    // A split ace plus a ten is 21, not a natural.
    CHECK(ak.toString(false, false) == "A♠ K♥ (soft 21)");
    CHECK(ak.toString(true, false) == "?? K♥");
}

static bool near(double a, double b, double tol = 1e-12) {
    return std::fabs(a - b) <= tol;
}

static RoundRecord roundOf(double net, double opening, double total,
                           double insurance = 0.0, bool natural = false) {
    RoundRecord r;
    r.net = net;
    r.openingBet = opening;
    r.totalStake = total;
    r.insuranceStake = insurance;
    r.natural = natural;
    return r;
}

static void testStatsWagerAccounting() {
    Stats s;
    s.recordRound(roundOf(0.0, 0.0, 0.0));            // sat out
    s.recordRound(roundOf(1.5, 1.0, 1.0, 0.0, true)); // natural
    s.recordRound(roundOf(2.0, 1.0, 2.0));            // won a double
    s.recordRound(roundOf(-1.5, 1.0, 1.5, 0.5));      // insured, then lost
    s.recordRound(roundOf(0.0, 1.0, 1.0));            // push
    CHECK(s.hands == 5);
    CHECK(s.roundsWagered == 4);
    CHECK(s.roundsSatOut() == 1);
    CHECK(s.wins == 2 && s.losses == 1 && s.pushes == 1);
    CHECK(s.wins + s.losses + s.pushes == s.roundsWagered);
    CHECK(s.blackjacks == 1);
    CHECK(near(s.bankroll, 2.0));
    CHECK(near(s.openingWagered, 4.0));
    CHECK(near(s.totalWagered, 5.5));
    CHECK(near(s.insuranceWagered, 0.5));
    CHECK(near(s.winRate(), 0.5));
    CHECK(near(s.edgePerHand(), 2.0 / 5.0));
    CHECK(near(s.returnPerWageredRound(), 2.0 / 4.0));
    CHECK(near(s.returnOnWager(), s.bankroll / s.totalWagered));
    CHECK(near(s.avgBet(), 4.0 / 5.0));
    CHECK(near(s.avgTotalStake(), 5.5 / 4.0));

    // Flat shorthands stake one unit, or the given total.
    Stats flat;
    flat.record(-1.0);
    flat.record(2.0, false, 2.0);
    CHECK(near(flat.avgBet(), 1.0));
    CHECK(near(flat.totalWagered, 3.0));

    CHECK(throwsAs<std::invalid_argument>([] {
        Stats bad;
        bad.recordRound(roundOf(1.0, 0.0, 0.0));      // a sit-out cannot win
    }));
    CHECK(throwsAs<std::invalid_argument>([] {
        Stats bad;
        bad.recordRound(roundOf(std::numeric_limits<double>::quiet_NaN(), 1.0, 1.0));
    }));

    // merge() is a plain sum.
    Stats merged = s;
    merged.merge(flat);
    CHECK(merged.hands == 7);
    CHECK(near(merged.totalWagered, 8.5));
    CHECK(near(merged.bankroll, 3.0));
}

static void testClusterStandardError() {
    // Four batches of two rounds with batch means 1, 0, -1, 0: the SE is the
    // sample SD of the batch means, sqrt(2/3), over sqrt(4).
    Stats s;
    const double nets[4][2] = {{1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
    for (const auto& batch : nets) {
        for (double y : batch) s.record(y);
        s.endBatch();
    }
    CHECK(s.batches == 4);
    CHECK(s.uncertaintyMethod() == "independent-batch-cluster");
    CHECK(near(s.edgeStderr(), std::sqrt(2.0 / 3.0) / 2.0));
    CHECK(near(s.edgeCi95High() - s.edgeCi95Low(), 2.0 * 1.96 * s.edgeStderr()));

    // Ratio SE of return on wager: batches (Y, W) = (3, 3), (0, 2), (-3, 3),
    // so R = 0 and SE = sqrt(3/2 * (9 + 0 + 9)) / 8.
    Stats r;
    r.record(2.0, false, 2.0); r.record(1.0); r.endBatch();
    r.record(-1.0); r.record(1.0); r.endBatch();
    r.record(-2.0, false, 2.0); r.record(-1.0); r.endBatch();
    CHECK(near(r.returnOnWager(), 0.0));
    CHECK(near(r.returnOnWagerStderr(), std::sqrt(1.5 * 18.0) / 8.0));

    // One batch is not enough to estimate between-batch spread: fall back to
    // the per-round sample SE (y = 1, -1, 0: s = 1, SE = 1/sqrt(3)) and the
    // per-round ratio residuals (sqrt(2) / 3).
    Stats one;
    one.record(1.0); one.record(-1.0); one.record(0.0);
    one.endBatch();
    CHECK(one.uncertaintyMethod() == "per-round-iid");
    CHECK(near(one.edgeStderr(), 1.0 / std::sqrt(3.0)));
    CHECK(near(one.returnOnWagerStderr(), std::sqrt(2.0) / 3.0));

    // Rounds recorded after the last endBatch() leave the batches incomplete.
    Stats open = s;
    open.record(1.0);
    CHECK(open.uncertaintyMethod() == "per-round-iid");
}

static void testEvaluateBatchesDeterministic() {
    BasicStrategyAgent basic;
    const Stats a = evaluate(basic, 25000, Rules{}, 7);
    const Stats b = evaluate(basic, 25000, Rules{}, 7);
    CHECK(a.hands == 25000);
    CHECK(a.batches == 3);                  // 10,000 + 10,000 + 5,000
    CHECK(a.uncertaintyMethod() == "independent-batch-cluster");
    CHECK(a.bankroll == b.bankroll);
    CHECK(a.wins == b.wins && a.losses == b.losses && a.pushes == b.pushes);
    CHECK(a.totalWagered == b.totalWagered);
    CHECK(a.edgeStderr() == b.edgeStderr());
    CHECK(a.roundsWagered == a.hands);      // flat agents never sit out
    CHECK(a.totalWagered > static_cast<double>(a.hands)); // doubles and splits
    CHECK(a.insuranceWagered == 0.0);       // flat agents never insure
    CHECK(a.edgeStderr() > 0.0 && a.edgeStderr() < 0.02);
    const Stats other = evaluate(basic, 25000, Rules{}, 8);
    CHECK(other.bankroll != a.bankroll);
    CHECK(batchSeed(7, 0) != batchSeed(7, 1));
    CHECK(batchSeed(7, 0) != batchSeed(8, 0));
}

static void testEvaluateCountingAccounting() {
    CountingAgent counter;
    const Stats s = evaluateCounting(counter, 30000, Rules{}, 2024);
    CHECK(s.hands == 30000);
    CHECK(s.batches == 3);
    CHECK(s.wins + s.losses + s.pushes == s.roundsWagered);
    CHECK(s.roundsWagered < s.hands);       // the counter sits out bad counts
    CHECK(s.roundsSatOut() > 0);
    CHECK(s.totalWagered >= s.openingWagered);
    CHECK(s.openingWagered >= static_cast<double>(s.roundsWagered));
    CHECK(s.insuranceWagered >= 0.0);
    CHECK(std::isfinite(s.returnOnWager()) && std::isfinite(s.returnOnWagerStderr()));
}

static void testInsuranceStakeReported() {
    Rules r;
    bool sawTake = false, sawDecline = false, sawEvenMoney = false;
    for (unsigned seed = 1; seed < 20000 && !(sawTake && sawDecline && sawEvenMoney);
         ++seed) {
        for (bool take : {true, false}) {
            Environment env(r, seed);
            env.reset(true);
            if (!env.insuranceOffered()) break;
            const bool natural = env.player().isBlackjack();
            CHECK(env.insuranceStake() == 0.0);
            Environment::Step s = env.resolveInsurance(take);
            if (take && natural) {
                CHECK(env.insuranceStake() == 0.0);   // even money is not a bet
                sawEvenMoney = true;
            } else if (take) {
                CHECK(env.insuranceStake() == 0.5);
                sawTake = true;
            } else {
                CHECK(env.insuranceStake() == 0.0);
                sawDecline = true;
            }
            finishByStanding(env, s);
            env.reset(false);                        // a new round clears it
            CHECK(env.insuranceStake() == 0.0);
        }
    }
    CHECK(sawTake && sawDecline && sawEvenMoney);

    // ENHC defers settlement but places the same stake.
    Rules enhc;
    enhc.holeCardRule = HoleCardRule::EuropeanNoHoleCard;
    bool sawEnhc = false;
    for (unsigned seed = 1; seed < 2000 && !sawEnhc; ++seed) {
        Environment env(enhc, seed);
        env.reset(true);
        if (!env.insuranceOffered() || env.player().isBlackjack()) continue;
        env.resolveInsurance(true);
        CHECK(env.insuranceStake() == 0.5);
        sawEnhc = true;
    }
    CHECK(sawEnhc);
}

static void testRulesJson() {
    const std::string us = rulesToJson(Rules{});
    for (const char* key : {"decks", "dealerHitsSoft17", "blackjackPayout",
                            "penetration", "allowDouble", "allowSurrender",
                            "allowInsurance", "allowSplit", "doubleAfterSplit",
                            "maxSplitHands", "resplitAces", "hitSplitAces",
                            "holeCardRule", "dealerBlackjackRule"}) {
        CHECK(us.find(std::string("\"") + key + "\":") != std::string::npos);
    }
    CHECK(us.find("\"decks\":6,") != std::string::npos);
    CHECK(us.find("\"blackjackPayout\":1.5,") != std::string::npos);
    CHECK(us.find("\"penetration\":0.2,") != std::string::npos);
    CHECK(us.find("\"holeCardRule\":\"us-peek\"") != std::string::npos);
    CHECK(us.find("\"dealerBlackjackRule\":null") != std::string::npos);

    Rules enhc;
    enhc.holeCardRule = HoleCardRule::EuropeanNoHoleCard;
    CHECK(rulesToJson(enhc).find("\"holeCardRule\":\"european-no-hole-card\"") !=
          std::string::npos);
    CHECK(rulesToJson(enhc).find("\"dealerBlackjackRule\":\"all-bets-lose\"") !=
          std::string::npos);
    enhc.dealerBlackjackRule = DealerBlackjackRule::OriginalBetsOnly;
    CHECK(rulesToJson(enhc).find("\"dealerBlackjackRule\":\"original-bets-only\"") !=
          std::string::npos);

    CHECK(rulesSummary(Rules{}) == "6D S17 3:2 DAS LS split4 US-peek pen80");
    Rules odd;
    odd.numDecks = 1;
    odd.dealerHitsSoft17 = true;
    odd.blackjackPayout = 1.2;
    odd.doubleAfterSplit = false;
    odd.allowSurrender = false;
    odd.penetration = 0.125;
    CHECK(rulesSummary(odd) == "1D H17 6:5 noDAS noLS split4 US-peek pen87.5");
    CHECK(rulesSummary(enhc).find(" ENHC-OBO ") != std::string::npos);
    CHECK(payoutLabel(1.5) == "3:2");
    CHECK(payoutLabel(1.2) == "6:5");
    CHECK(payoutLabel(2.0) == "2:1");
    CHECK(payoutLabel(1.0) == "1:1");
    CHECK(payoutLabel(1.3) == "1.3:1");

    CHECK(jsonNumber(0.1) == "0.1");
    CHECK(jsonNumber(-3.0) == "-3");
    CHECK(jsonNumber(std::numeric_limits<double>::infinity()) == "null");
    CHECK(jsonEscape("a\"b\\c\n\x01") == "a\\\"b\\\\c\\n\\u0001");
    const std::string row = statsToJsonObject("X", Stats{}, 0);
    for (const char* key : {"rounds_wagered", "rounds_sat_out", "opening_wagered",
                            "total_wagered", "insurance_wagered",
                            "return_per_wagered_round", "return_on_wager",
                            "return_on_wager_stderr", "edge_ci95_low",
                            "edge_ci95_high", "avg_total_stake", "uncertainty",
                            "batches", "batch_rounds", "edge_stderr", "win_rate"}) {
        CHECK(row.find(std::string("\"") + key + "\":") != std::string::npos);
    }
}

// Schema v2: an old stats.csv is kept, never overwritten, and an old SQLite
// table gains the provenance columns without losing its rows.
static void testStatsStoreSchemaV2() {
    const std::string dir = "bjtests-store-v2";
    const std::string csv = dir + "/stats.csv";
    std::filesystem::remove_all(dir);
    CHECK(std::filesystem::create_directory(dir));

    const std::string oldHeader =
        "agent,episodes,hands,wins,losses,pushes,blackjacks,bankroll,win_rate,"
        "edge_per_hand\n";
    CHECK(writeTextFile(csv, oldHeader + "Basic-Strategy,0,10,4,5,1,0,-1,0.4,-0.1\n"));
    CHECK(writeTextFile(dir + "/stats.v1.csv", "taken\n"));

    Stats s;
    s.record(1.0);
    s.record(-1.0, false, 2.0);
    s.endBatch();
    const RunContext ctx{"9.9.9", rulesToJson(Rules{}), 77};
    StatsStore store(dir);
    CHECK(store.recordRun("Basic-Strategy", 0, s, ctx));
    CHECK(store.recordRun("Basic-Strategy", 0, s, ctx));

    CHECK(readTextFile(dir + "/stats.v1.csv") == "taken\n");   // never clobbered
    CHECK(readTextFile(dir + "/stats.v1.2.csv").find("Basic-Strategy,0,10,4") !=
          std::string::npos);
    const std::string fresh = readTextFile(csv);
    CHECK(fresh.rfind(std::string(StatsStore::csvHeader()) + "\n", 0) == 0);
    CHECK(fresh.find("9.9.9,Basic-Strategy,0,77,\"{\"\"decks\"\":6,") !=
          std::string::npos);
    CHECK(std::count(fresh.begin(), fresh.end(), '\n') == 3);  // header + 2 rows

#ifdef USE_SQLITE
    // A 1.x database: the old table and view, one row.
    const std::string dbPath = dir + "/blackjack.db";
    std::remove(dbPath.c_str());
    sqlite3* db = nullptr;
    CHECK(sqlite3_open(dbPath.c_str(), &db) == SQLITE_OK);
    CHECK(sqlite3_exec(db,
        "CREATE TABLE training_runs (id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " agent TEXT NOT NULL, episodes INTEGER NOT NULL, hands INTEGER NOT NULL,"
        " wins INTEGER NOT NULL, losses INTEGER NOT NULL, pushes INTEGER NOT NULL,"
        " blackjacks INTEGER NOT NULL, bankroll REAL NOT NULL,"
        " win_rate REAL NOT NULL, edge_per_hand REAL NOT NULL,"
        " created_at TEXT DEFAULT (datetime('now')));"
        "CREATE VIEW best_by_agent AS SELECT agent, MAX(edge_per_hand) AS"
        " best_edge_per_hand, COUNT(*) AS runs FROM training_runs GROUP BY agent;"
        "INSERT INTO training_runs (agent,episodes,hands,wins,losses,pushes,"
        " blackjacks,bankroll,win_rate,edge_per_hand)"
        " VALUES ('Old',0,10,4,5,1,0,-1,0.4,-0.1);",
        nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(db);

    Rules h17;
    h17.dealerHitsSoft17 = true;
    CHECK(store.recordRun("Basic-Strategy", 0, s, ctx));
    CHECK(store.recordRun("Basic-Strategy", 0, s,
                          RunContext{"9.9.9", rulesToJson(h17), 78}));

    CHECK(sqlite3_open(dbPath.c_str(), &db) == SQLITE_OK);
    auto scalar = [&](const char* sql) {
        sqlite3_stmt* stmt = nullptr;
        std::string out = "<error>";
        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK &&
            sqlite3_step(stmt) == SQLITE_ROW) {
            const unsigned char* text = sqlite3_column_text(stmt, 0);
            out = text ? reinterpret_cast<const char*>(text) : "<null>";
        }
        sqlite3_finalize(stmt);
        return out;
    };
    CHECK(scalar("SELECT COUNT(*) FROM training_runs") == "3");
    CHECK(scalar("SELECT agent FROM training_runs WHERE id = 1") == "Old");
    CHECK(scalar("SELECT version FROM training_runs WHERE id = 1") == "<null>");
    CHECK(scalar("SELECT version || ':' || seed || ':' || rounds_wagered"
                 " FROM training_runs WHERE id = 2") == "9.9.9:77:2");
    CHECK(scalar("SELECT total_wagered FROM training_runs WHERE id = 2") == "3.0");
    CHECK(scalar("SELECT COUNT(*) FROM best_by_agent WHERE agent = 'Basic-Strategy'")
          == "2");                                            // one per rule set
    sqlite3_close(db);
    std::remove(dbPath.c_str());
#endif

    std::filesystem::remove_all(dir);
}

int main() {
    testCards();
    testActionIndexing();
    testHandScoring();
    testDeckAndCount();
    testRuleValidationAndIllegalTransitions();
    testNextBetTrueCount();
    testDeckSeedReproducibility();
    testEnvironmentInvariants();
    testRulesAffectGame();
    testH17VsS17();
    testBasicStrategy();
    testBasicStrategyFullChart();
    testHard11AcrossRules();
    testSplitHands();
    testCountingAgent();
    testMonteCarloReturns();
    testStrategyChart();
    testPolicyAgreement();
    testDoubleQLearning();
    testDoubleQPersistenceCompatibility();
    testSarsaAndExpectedSarsa();
    testExpectedSarsaFinite();
    testMonteCarloSurrenderAction();
    testLearningBeatsRandom();
    testBasicStrategyNearBreakEven();
    testCountingRuns();
    testInsuranceOfferAndPeek();
    testInfiniteDeckEV();
    testBankrollSimRuns();
    testUncountedDeal();
    testHoleCardNotCountedUntilReveal();
    testHoleCardCountedOnceAfterPlayerTerminalAction();
    testLateSurrender();
    testEuropeanNoHoleCardTiming();
    testEnhcDoubleAndSplitLiability();
    testEnhcInsuranceAndSurrender();
    testEnhcBasicStrategy();
    testPolicyRoundTrip();
    testPolicyPersistenceCompatibilityAndStrictness();
    testMidRoundReshuffleNoDuplicates();
    testSplitHandNotLabelledBlackjack();
    testStatsWagerAccounting();
    testClusterStandardError();
    testEvaluateBatchesDeterministic();
    testEvaluateCountingAccounting();
    testInsuranceStakeReported();
    testRulesJson();
    testStatsStoreSchemaV2();

    if (g_failures == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }
    std::cerr << g_failures << " test(s) failed\n";
    return 1;
}
