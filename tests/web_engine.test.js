"use strict";

const test = require("node:test");
const assert = require("node:assert/strict");
const E = require("../docs/engine.js");

test("basic strategy: 16 vs 10 hits, 16 vs 6 stands, 16 vs 10 surrenders when allowed", () => {
  assert.equal(E.basicAction(16, 10, false, true, false), "hit");
  assert.equal(E.basicAction(16, 6, false, true, false), "stand");
  assert.equal(E.basicAction(16, 10, false, true, true), "surrender");
  assert.equal(E.basicAction(11, 6, false, true, false), "double");
  assert.equal(E.basicAction(20, 6, false, true, false), "stand");
});

test("hand values treat soft aces", () => {
  const ace = { rank: 1, suit: "♠" };
  const six = { rank: 6, suit: "♥" };
  const king = { rank: 13, suit: "♣" };
  assert.equal(E.handValue([ace, six]).total, 17);
  assert.equal(E.handValue([ace, six]).soft, true);
  assert.equal(E.handValue([ace, six, king]).total, 17);
  assert.equal(E.handValue([ace, six, king]).soft, false);
  assert.equal(E.isBlackjack([ace, king]), true);
});

test("uncounted hole card does not move Hi-Lo until countCard", () => {
  const shoe = E.makeShoe(1, E.mulberry32(7));
  const hole = E.deal(shoe, false);
  assert.equal(shoe.running, 0);
  E.countCard(shoe, hole);
  assert.equal(shoe.running, E.hiLo(hole.rank));
});

test("canSplit only on matched two-card ranks/values", () => {
  const ten = { rank: 10, suit: "♠" };
  const jack = { rank: 11, suit: "♥" };
  const nine = { rank: 9, suit: "♣" };
  assert.equal(E.canSplit([ten, jack]), true);
  assert.equal(E.canSplit([ten, nine]), false);
  assert.equal(E.canSplit([ten]), false);
});

test("betUnits ramps with true count", () => {
  assert.equal(E.betUnits(0), 1);
  assert.ok(E.betUnits(4) > E.betUnits(1));
});

test("indexAction: 16 vs 10 stands at 0, no deviation at -1", () => {
  assert.equal(E.indexAction(16, 10, false, 0, false, false), "stand");
  assert.equal(E.indexAction(16, 10, false, -1, false, false), null);
  assert.equal(E.countAction(16, 10, false, 0, false, false), "stand");
  assert.equal(E.countAction(16, 10, false, -1, false, false), "hit");
});

test("indexAction: 13 vs 2 hits below -1, stands at -1", () => {
  assert.equal(E.indexAction(13, 2, false, -1, false, false), null);
  assert.equal(E.indexAction(13, 2, false, -2, false, false), "hit");
  assert.equal(E.countAction(13, 2, false, -1, false, false), "stand");
  assert.equal(E.countAction(13, 2, false, -2, false, false), "hit");
});

test("countAction falls back to basic when no index applies", () => {
  assert.equal(E.indexAction(20, 6, false, 8, true, true), null);
  assert.equal(E.countAction(20, 6, false, 8, true, true), "stand");
  assert.equal(E.countAction(11, 6, false, 0, true, false), "double");
  assert.equal(E.countAction(16, 10, false, -2, true, true), "surrender");
});

test("INDEX_PLAYS includes 16 vs 10; h17DealerDone matches S17/H17", () => {
  assert.ok(E.INDEX_PLAYS.some((p) => p.name === "16 vs 10"));
  assert.equal(E.h17DealerDone(18, false, false), true);
  assert.equal(E.h17DealerDone(17, false, true), true);
  assert.equal(E.h17DealerDone(17, true, false), true);
  assert.equal(E.h17DealerDone(17, true, true), false);
  assert.equal(E.h17DealerDone(16, true, true), false);
});

test("infinite-deck EV: 20 vs 6 stand beats hit; 16 vs 10 surrender is -0.5", () => {
  const hard20 = E.infiniteDeckEV(20, 6, false, {});
  assert.ok(hard20.stand > hard20.hit);
  const hard16 = E.infiniteDeckEV(16, 10, false, {});
  assert.equal(hard16.surrender, -0.5);
  assert.ok(hard16.stand < 0);
});

test("H17 adjustments: 11 vs A, soft 19 vs 6, soft 18 vs 2, surrender 15/17 vs A", () => {
  const s17 = { h17: false };
  const h17 = { h17: true };
  assert.equal(E.basicAction(11, 11, false, true, false, s17), "hit");
  assert.equal(E.basicAction(11, 11, false, true, false, h17), "double");
  assert.equal(E.basicAction(19, 6, true, true, false, s17), "stand");
  assert.equal(E.basicAction(19, 6, true, true, false, h17), "double");
  assert.equal(E.basicAction(18, 2, true, true, false, s17), "stand");
  assert.equal(E.basicAction(18, 2, true, true, false, h17), "double");
  assert.equal(E.basicAction(15, 11, false, true, true, s17), "hit");
  assert.equal(E.basicAction(15, 11, false, true, true, h17), "surrender");
  assert.equal(E.basicAction(17, 11, false, true, true, s17), "stand");
  assert.equal(E.basicAction(17, 11, false, true, true, h17), "surrender");
  // No double available: fall back to the non-doubling play.
  assert.equal(E.basicAction(19, 6, true, false, false, h17), "stand");
  assert.equal(E.basicAction(11, 6, false, false, false, s17), "hit");
});

test("pair strategy follows DAS and splits 8,8 before surrendering", () => {
  const das = { das: true };
  const noDas = { das: false };
  const pair = (value, up, rules, extra) =>
    E.basicPairAction(value, up, { canSplit: true, canDouble: true, canSurrender: true, rules, ...extra });
  assert.equal(pair(11, 11, das), "split");
  assert.equal(pair(10, 6, das), "stand");
  assert.equal(pair(9, 7, das), "stand");
  assert.equal(pair(9, 8, das), "split");
  assert.equal(pair(8, 11, { h17: true }), "split");
  assert.equal(pair(8, 10, das), "split");
  assert.equal(pair(5, 6, das), "double");
  assert.equal(pair(4, 5, das), "split");
  assert.equal(pair(4, 5, noDas), "hit");
  assert.equal(pair(6, 2, das), "split");
  assert.equal(pair(6, 2, noDas), "hit");
  assert.equal(pair(2, 3, das), "split");
  assert.equal(pair(2, 3, noDas), "hit");
  // Splitting unavailable: 8,8 is played as hard 16.
  assert.equal(pair(8, 10, das, { canSplit: false }), "surrender");
  assert.equal(pair(8, 10, das, { canSplit: false, canSurrender: false }), "hit");
});

test("strategyAction applies the ten-pair split indices only to a splittable 10,10", () => {
  const tens = { total: 20, dealerUp: 6, soft: false, canDouble: true, canSurrender: true, canSplit: true, pairValue: 10 };
  assert.equal(E.strategyAction(tens, {}), "stand");
  assert.equal(E.strategyAction(tens, {}, 3.9), "stand");
  assert.equal(E.strategyAction(tens, {}, 4), "split");
  assert.equal(E.strategyAction({ ...tens, dealerUp: 5 }, {}, 4), "stand");
  assert.equal(E.strategyAction({ ...tens, dealerUp: 5 }, {}, 5), "split");
  assert.equal(E.strategyAction({ ...tens, canSplit: false }, {}, 6), "stand");
  // A non-pair 20 never picks up the split deviation.
  assert.equal(E.strategyAction({ ...tens, pairValue: null, canSplit: false }, {}, 6), "stand");
  // Hand-total deviations still apply to unsplittable hands.
  const sixteen = { total: 16, dealerUp: 10, soft: false, canDouble: true, canSurrender: false, canSplit: false, pairValue: null };
  assert.equal(E.strategyAction(sixteen, {}, 0), "stand");
  assert.equal(E.strategyAction(sixteen, {}, -1), "hit");
});

test("settlePlayerHands scores each split or doubled hand on its own bet", () => {
  const card = (rank) => ({ rank, suit: "♠" });
  const hands = [
    { cards: [card(10), card(9)], bet: 1, outcome: "stand" },
    { cards: [card(10), card(5), card(10)], bet: 1, outcome: "bust" },
    { cards: [card(6), card(5), card(9)], bet: 2, outcome: "stand" },
    { cards: [card(10), card(6)], bet: 1, outcome: "surrender" },
  ];
  const settled = E.settlePlayerHands(hands, 19);
  assert.deepEqual(settled.results, [0, -1, 2, -0.5]);
  assert.equal(settled.total, 0.5);
  // A split hand that reaches 21 in two cards is paid 1:1, not 3:2.
  const splitTwentyOne = E.settlePlayerHands([{ cards: [card(10), card(1)], bet: 1, outcome: "stand" }], 20);
  assert.equal(splitTwentyOne.total, 1);
});

test("infinite-deck EV: optimal continuation after a hit, one-card double, rule switches", () => {
  const eleven = E.infiniteDeckEV(11, 6, false, {});
  assert.ok(eleven.double > eleven.hit && eleven.hit > eleven.stand);
  assert.equal(eleven.best, eleven.double);
  // Hitting hard 5 continues optimally, so it is worth more than standing on 5.
  const five = E.infiniteDeckEV(5, 6, false, {});
  assert.ok(five.hit > five.stand);
  const noOptions = E.infiniteDeckEV(16, 10, false, { allowDouble: false, allowSurrender: false });
  assert.equal(noOptions.double, noOptions.stand);
  assert.equal(noOptions.surrender, noOptions.stand);
  // H17 makes the dealer's ace stronger, so standing on 18 vs A is worth less.
  assert.ok(E.infiniteDeckEV(18, 11, false, { h17: true }).stand < E.infiniteDeckEV(18, 11, false, {}).stand);
});

test("countAction mirrors CountingAgent: Fab Four both sides, pairs played as pairs", () => {
  // Same cells as testCountingAgent in tests/tests.cpp.
  assert.equal(E.countAction(16, 9, false, -2, true, true), "hit");
  assert.equal(E.countAction(16, 9, false, -1, true, true), "surrender");
  assert.equal(E.countAction(15, 10, false, -1, true, true), "hit");
  assert.equal(E.countAction(15, 10, false, 0, true, true), "surrender");
  assert.equal(E.countAction(16, 10, false, -2, true, true), "surrender");
  const pair = (value) => ({ pairValue: value, canSplit: true, rules: {} });
  assert.equal(E.countAction(16, 10, false, 3, true, true, pair(8)), "split");
  assert.equal(E.countAction(16, 9, false, 0, true, true, pair(8)), "split");
  assert.equal(E.countAction(12, 2, false, 4, true, true, pair(6)), "split");
  assert.equal(E.countAction(14, 10, false, 3, true, true, pair(7)), "surrender");
  assert.equal(E.countAction(16, 10, false, 0, false, false, { pairValue: 8, canSplit: false }), "stand");
  assert.equal(E.countAction(20, 6, false, 4, true, true, pair(10)), "split");
  assert.equal(E.countAction(20, 6, false, 3, true, true, pair(10)), "stand");
});

// Parity with the C++ engine. Set BLACKJACK_BIN to a built `blackjack` binary
// (CI does) to compare every chart cell and index row; skipped otherwise.
const BIN = process.env.BLACKJACK_BIN;
const runCli = (args) => JSON.parse(require("node:child_process").execFileSync(BIN, args, { encoding: "utf8" }));

test("basic-strategy tables match `blackjack export-chart basic` cell for cell", { skip: !BIN && "BLACKJACK_BIN not set" }, () => {
  const letter = { hit: "H", stand: "S", double: "D", surrender: "R", split: "P" };
  const ruleSets = [
    [[], {}],
    [["--h17"], { h17: true }],
    [["--no-das"], { das: false }],
    [["--h17", "--no-das"], { h17: true, das: false }],
  ];
  for (const [flags, rules] of ruleSets) {
    const chart = runCli(["export-chart", "basic", "--format", "json", ...flags]);
    let cells = 0;
    const check = (kind, row, dealer, expected, actual) => {
      cells += 1;
      assert.equal(letter[actual], expected, `${flags.join(" ") || "S17 DAS"}: ${kind} ${row} vs ${dealer}`);
    };
    for (const [total, row] of Object.entries(chart.hard)) {
      for (const [dealer, action] of Object.entries(row)) {
        check("hard", total, dealer, action, E.basicAction(Number(total), Number(dealer), false, true, true, rules));
      }
    }
    for (const [total, row] of Object.entries(chart.soft)) {
      for (const [dealer, action] of Object.entries(row)) {
        check("soft", total, dealer, action, E.basicAction(Number(total), Number(dealer), true, true, true, rules));
      }
    }
    for (const [label, row] of Object.entries(chart.pairs)) {
      const value = label === "AA" ? 11 : label === "1010" ? 10 : Number(label[0]);
      for (const [dealer, action] of Object.entries(row)) {
        check("pair", label, dealer, action, E.basicPairAction(value, Number(dealer), {
          canSplit: true, canDouble: true, canSurrender: true, rules,
        }));
      }
    }
    assert.equal(cells, (16 + 8 + 10) * 10);
  }
});

test("INDEX_PLAYS matches `blackjack indices --json`", { skip: !BIN && "BLACKJACK_BIN not set" }, () => {
  const normalise = (play) => ({
    name: play.name,
    playerTotal: play.playerTotal,
    dealerUp: play.dealerUp,
    soft: !!play.soft,
    pairValue: play.pairValue || 0,
    action: play.action.toLowerCase(),
    threshold: play.threshold,
    atLeast: play.atLeast,
  });
  const byName = (a, b) => (a.name + a.action).localeCompare(b.name + b.action);
  assert.deepEqual(E.INDEX_PLAYS.map(normalise).sort(byName), runCli(["indices", "--json"]).map(normalise).sort(byName));
});
