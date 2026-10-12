/* Blackjack AI Lab browser engine.
   Pure helpers are shared by the browser controller and Node tests.
   The strategy tables and INDEX_PLAYS mirror the C++ engine's US-peek
   BasicStrategyAgent and CountingAgent; tests/web_engine.test.js compares
   them cell by cell with `blackjack export-chart` / `blackjack indices` when
   BLACKJACK_BIN points at a built binary. ENHC is CLI-only. */
(function (root) {
  "use strict";

  const RANKS = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13];
  const SUITS = ["♠", "♥", "♦", "♣"];
  const P_TEN = 4 / 13;
  const P_RANK = 1 / 13;

  function cardValue(rank) {
    if (rank === 1) return 11;
    if (rank >= 10) return 10;
    return rank;
  }

  function hiLo(rank) {
    const value = cardValue(rank);
    if (value >= 2 && value <= 6) return 1;
    if (value >= 7 && value <= 9) return 0;
    return -1;
  }

  function cardLabel(card) {
    const names = { 1: "A", 11: "J", 12: "Q", 13: "K" };
    return (names[card.rank] || String(card.rank)) + card.suit;
  }

  function makeShoe(decks, rng) {
    const cards = [];
    for (let deck = 0; deck < decks; deck += 1) {
      for (const suit of SUITS) {
        for (const rank of RANKS) cards.push({ rank, suit });
      }
    }
    for (let index = cards.length - 1; index > 0; index -= 1) {
      const other = Math.floor(rng() * (index + 1));
      [cards[index], cards[other]] = [cards[other], cards[index]];
    }
    return { cards, i: 0, running: 0, decks };
  }

  function deal(shoe, counted) {
    if (shoe.i >= shoe.cards.length) {
      const fresh = makeShoe(shoe.decks, Math.random);
      shoe.cards = fresh.cards;
      shoe.i = 0;
      shoe.running = 0;
    }
    const card = shoe.cards[shoe.i++];
    if (counted) shoe.running += hiLo(card.rank);
    return card;
  }

  function countCard(shoe, card) {
    shoe.running += hiLo(card.rank);
  }

  function handValue(cards) {
    let total = 0;
    let aces = 0;
    for (const card of cards) {
      total += cardValue(card.rank);
      if (card.rank === 1) aces += 1;
    }
    while (total > 21 && aces > 0) {
      total -= 10;
      aces -= 1;
    }
    return { total, soft: aces > 0 && total <= 21 };
  }

  function isBlackjack(cards) {
    return cards.length === 2 && handValue(cards).total === 21;
  }

  function pairValue(cards) {
    if (!cards || cards.length !== 2) return null;
    const first = cardValue(cards[0].rank);
    return first === cardValue(cards[1].rank) ? first : null;
  }

  function canSplit(cards) {
    return pairValue(cards) !== null;
  }

  function normalizeRules(rules) {
    const value = rules || {};
    return {
      h17: !!(value.h17 || value.dealerHitsSoft17),
      das: value.das !== false,
      allowDouble: value.allowDouble !== false,
      allowSurrender: value.allowSurrender !== false,
    };
  }

  // Multi-deck late-surrender strategy after the US peek. H17 adjustments are
  // explicit; hard 11 vs A hits under S17 and doubles under H17 (1.7.1).
  function basicAction(total, dealerUp, soft, canDouble, canSurrender, rules) {
    const config = normalizeRules(rules);
    const dealer = dealerUp;
    const surrender = !!canSurrender && config.allowSurrender;
    const doubleAllowed = !!canDouble && config.allowDouble;
    const dbl = (fallback) => (doubleAllowed ? "double" : fallback);

    if (surrender && !soft) {
      if (total === 16 && (dealer === 9 || dealer === 10 || dealer === 11)) return "surrender";
      if (total === 15 && (dealer === 10 || (config.h17 && dealer === 11))) return "surrender";
      if (config.h17 && total === 17 && dealer === 11) return "surrender";
    }

    if (soft) {
      if (total >= 20) return "stand";
      if (total === 19) return config.h17 && dealer === 6 ? dbl("stand") : "stand";
      if (total === 18) {
        const low = config.h17 ? 2 : 3;
        if (dealer >= low && dealer <= 6) return dbl("stand");
        if (dealer === 2 || dealer === 7 || dealer === 8) return "stand";
        return "hit";
      }
      if (total === 17) return dealer >= 3 && dealer <= 6 ? dbl("hit") : "hit";
      if (total === 16 || total === 15) return dealer >= 4 && dealer <= 6 ? dbl("hit") : "hit";
      if (total === 14 || total === 13) return dealer >= 5 && dealer <= 6 ? dbl("hit") : "hit";
      return "hit";
    }

    if (total >= 17) return "stand";
    if (total >= 13 && total <= 16) return dealer >= 2 && dealer <= 6 ? "stand" : "hit";
    if (total === 12) return dealer >= 4 && dealer <= 6 ? "stand" : "hit";
    if (total === 11) return dealer === 11 && !config.h17 ? "hit" : dbl("hit");
    if (total === 10) return dealer >= 2 && dealer <= 9 ? dbl("hit") : "hit";
    if (total === 9) return dealer >= 3 && dealer <= 6 ? dbl("hit") : "hit";
    return "hit";
  }

  function basicPairAction(value, dealerUp, options) {
    const settings = options || {};
    const config = normalizeRules(settings.rules);
    const fallback = () => basicAction(
      value === 11 ? 12 : value * 2,
      dealerUp,
      value === 11,
      settings.canDouble !== false,
      !!settings.canSurrender,
      config,
    );
    if (settings.canSplit === false) return fallback();
    if (value === 11) return "split";
    if (value === 10) return "stand";
    if (value === 9) return [2, 3, 4, 5, 6, 8, 9].includes(dealerUp) ? "split" : "stand";
    // Split before surrender, as BasicStrategyAgent does: 8,8 splits against
    // an ace under H17 too.
    if (value === 8) return "split";
    if (value === 7) return dealerUp >= 2 && dealerUp <= 7 ? "split" : "hit";
    if (value === 6) {
      const low = config.das ? 2 : 3;
      return dealerUp >= low && dealerUp <= 6 ? "split" : "hit";
    }
    if (value === 5) return fallback();
    if (value === 4) return config.das && (dealerUp === 5 || dealerUp === 6) ? "split" : "hit";
    if (value === 3 || value === 2) {
      const low = config.das ? 2 : 4;
      return dealerUp >= low && dealerUp <= 7 ? "split" : "hit";
    }
    return fallback();
  }

  const INDEX_PLAYS = [
    { playerTotal: 16, dealerUp: 10, soft: false, action: "stand", threshold: 0, atLeast: true, name: "16 vs 10" },
    { playerTotal: 15, dealerUp: 10, soft: false, action: "stand", threshold: 4, atLeast: true, name: "15 vs 10" },
    { playerTotal: 10, dealerUp: 10, soft: false, action: "double", threshold: 4, atLeast: true, name: "10 vs 10" },
    { playerTotal: 12, dealerUp: 3, soft: false, action: "stand", threshold: 2, atLeast: true, name: "12 vs 3" },
    { playerTotal: 12, dealerUp: 2, soft: false, action: "stand", threshold: 3, atLeast: true, name: "12 vs 2" },
    { playerTotal: 11, dealerUp: 11, soft: false, action: "double", threshold: 1, atLeast: true, name: "11 vs A" },
    { playerTotal: 9, dealerUp: 2, soft: false, action: "double", threshold: 1, atLeast: true, name: "9 vs 2" },
    { playerTotal: 10, dealerUp: 11, soft: false, action: "double", threshold: 4, atLeast: true, name: "10 vs A" },
    { playerTotal: 9, dealerUp: 7, soft: false, action: "double", threshold: 3, atLeast: true, name: "9 vs 7" },
    { playerTotal: 16, dealerUp: 9, soft: false, action: "stand", threshold: 5, atLeast: true, name: "16 vs 9" },
    { playerTotal: 13, dealerUp: 2, soft: false, action: "hit", threshold: -1, atLeast: false, name: "13 vs 2" },
    { playerTotal: 12, dealerUp: 4, soft: false, action: "hit", threshold: 0, atLeast: false, name: "12 vs 4" },
    { playerTotal: 12, dealerUp: 5, soft: false, action: "hit", threshold: -2, atLeast: false, name: "12 vs 5" },
    { playerTotal: 12, dealerUp: 6, soft: false, action: "hit", threshold: -1, atLeast: false, name: "12 vs 6" },
    { playerTotal: 13, dealerUp: 3, soft: false, action: "hit", threshold: -2, atLeast: false, name: "13 vs 3" },
    { playerTotal: 14, dealerUp: 10, soft: false, action: "surrender", threshold: 3, atLeast: true, name: "14 vs 10" },
    { playerTotal: 15, dealerUp: 9, soft: false, action: "surrender", threshold: 2, atLeast: true, name: "15 vs 9" },
    { playerTotal: 15, dealerUp: 10, soft: false, action: "surrender", threshold: 0, atLeast: true, name: "15 vs 10" },
    { playerTotal: 16, dealerUp: 9, soft: false, action: "surrender", threshold: -1, atLeast: true, name: "16 vs 9" },
    { playerTotal: 20, dealerUp: 5, soft: false, pairValue: 10, action: "split", threshold: 5, atLeast: true, name: "10,10 vs 5" },
    { playerTotal: 20, dealerUp: 6, soft: false, pairValue: 10, action: "split", threshold: 4, atLeast: true, name: "10,10 vs 6" },
  ];

  function indexAction(total, dealerUp, soft, trueCount, canDouble, canSurrender, options) {
    const settings = options || {};
    const order = ["surrender", "split", "double", "stand", "hit"];
    for (const wanted of order) {
      for (const play of INDEX_PLAYS) {
        if (play.action !== wanted) continue;
        if (play.playerTotal !== total || play.dealerUp !== dealerUp || !!play.soft !== !!soft) continue;
        if (play.pairValue != null && play.pairValue !== settings.pairValue) continue;
        if (play.pairValue == null && settings.onlyPair) continue;
        if (play.action === "double" && !canDouble) continue;
        if (play.action === "surrender" && !canSurrender) continue;
        if (play.action === "split" && !settings.canSplit) continue;
        const applies = play.atLeast ? trueCount >= play.threshold : trueCount < play.threshold;
        if (applies) return play.action;
      }
    }
    return null;
  }

  // Mirrors CountingAgent::decide. A pair that basic strategy splits is played
  // as a pair (only pair rows apply), and a Fab Four row decides both sides of
  // its index: below the threshold the play is "do not surrender".
  function countAction(total, dealerUp, soft, trueCount, canDouble, canSurrender, options) {
    const settings = options || {};
    const pair = settings.pairValue != null && !!settings.canSplit;
    const basic = (surrenderAllowed) => (pair
      ? basicPairAction(settings.pairValue, dealerUp, {
        canSplit: true,
        canDouble,
        canSurrender: surrenderAllowed,
        rules: settings.rules,
      })
      : basicAction(total, dealerUp, soft, canDouble, surrenderAllowed, settings.rules));
    const playAsPair = pair && basic(canSurrender) === "split";
    const deviation = indexAction(total, dealerUp, soft, trueCount, canDouble, canSurrender, {
      ...settings,
      onlyPair: playAsPair,
    });
    if (deviation) return deviation;
    const fabFourCell = INDEX_PLAYS.some((play) => play.action === "surrender" &&
      play.playerTotal === total && play.dealerUp === dealerUp && !!play.soft === !!soft);
    if (canSurrender && !playAsPair && fabFourCell) return basic(false);
    return basic(canSurrender);
  }

  function strategyAction(state, rules, trueCount) {
    const settings = state || {};
    const options = { pairValue: settings.pairValue, canSplit: !!settings.canSplit, rules };
    if (Number.isFinite(trueCount)) {
      return countAction(
        settings.total,
        settings.dealerUp,
        settings.soft,
        trueCount,
        settings.canDouble,
        settings.canSurrender,
        options,
      );
    }
    if (settings.pairValue != null && settings.canSplit) {
      return basicPairAction(settings.pairValue, settings.dealerUp, {
        canSplit: true,
        canDouble: settings.canDouble,
        canSurrender: settings.canSurrender,
        rules,
      });
    }
    return basicAction(
      settings.total,
      settings.dealerUp,
      settings.soft,
      settings.canDouble,
      settings.canSurrender,
      rules,
    );
  }

  function h17DealerDone(total, soft, h17) {
    return total > 17 || (total === 17 && !(h17 && soft));
  }

  function addCardTotal(total, soft, value) {
    let nextTotal = total + value;
    let nextSoft = soft;
    if (value === 11) nextSoft = true;
    if (nextTotal > 21 && nextSoft) {
      nextTotal -= 10;
      nextSoft = false;
    }
    return { total: nextTotal, soft: nextSoft };
  }

  function dealerFrom(total, soft, h17, memo) {
    if (total > 21) return [0, 0, 0, 0, 0, 1];
    if (h17DealerDone(total, soft, h17)) {
      const probabilities = [0, 0, 0, 0, 0, 0];
      probabilities[total - 17] = 1;
      return probabilities;
    }
    const key = total + (soft ? "s" : "h") + (h17 ? "H" : "S");
    if (memo[key]) return memo[key];
    const probabilities = [0, 0, 0, 0, 0, 0];
    const mix = (value, weight) => {
      const next = addCardTotal(total, soft, value);
      const branch = dealerFrom(next.total, next.soft, h17, memo);
      for (let index = 0; index < 6; index += 1) probabilities[index] += weight * branch[index];
    };
    for (let value = 2; value <= 9; value += 1) mix(value, P_RANK);
    mix(10, P_TEN);
    mix(11, P_RANK);
    memo[key] = probabilities;
    return probabilities;
  }

  function vsDealer(playerTotal, distribution) {
    if (playerTotal > 21) return -1;
    let expected = distribution[5];
    for (let dealerTotal = 17; dealerTotal <= 21; dealerTotal += 1) {
      const probability = distribution[dealerTotal - 17];
      if (playerTotal > dealerTotal) expected += probability;
      else if (playerTotal < dealerTotal) expected -= probability;
    }
    return expected;
  }

  function cardMixture(callback) {
    let total = 0;
    for (let value = 2; value <= 9; value += 1) total += P_RANK * callback(value);
    total += P_TEN * callback(10);
    total += P_RANK * callback(11);
    return total;
  }

  // Hit once, then continue optimally between hit and stand. Double is one card + forced stand.
  function infiniteDeckEV(playerTotal, dealerUp, soft, rules) {
    const config = normalizeRules(rules);
    const player = Math.max(4, Math.min(21, playerTotal));
    const dealer = Math.max(2, Math.min(11, dealerUp));
    const distribution = dealerFrom(dealer, dealer === 11, config.h17, {});
    const stand = vsDealer(player, distribution);
    const memo = {};
    const optimalAfterHit = (total, isSoft) => {
      if (total > 21) return -1;
      const key = total + (isSoft ? "s" : "h");
      if (memo[key] != null) return memo[key];
      const standValue = vsDealer(total, distribution);
      if (total === 21) return (memo[key] = standValue);
      const hitValue = cardMixture((value) => {
        const next = addCardTotal(total, isSoft, value);
        return next.total > 21 ? -1 : optimalAfterHit(next.total, next.soft);
      });
      memo[key] = Math.max(standValue, hitValue);
      return memo[key];
    };
    const hit = cardMixture((value) => {
      const next = addCardTotal(player, !!soft, value);
      return next.total > 21 ? -1 : optimalAfterHit(next.total, next.soft);
    });
    const oneCardStand = cardMixture((value) => {
      const next = addCardTotal(player, !!soft, value);
      return next.total > 21 ? -1 : vsDealer(next.total, distribution);
    });
    const double = config.allowDouble ? 2 * oneCardStand : stand;
    return {
      stand,
      hit,
      double,
      surrender: config.allowSurrender ? -0.5 : stand,
      best: Math.max(stand, hit, double),
    };
  }

  function mulberry32(seed) {
    let state = seed;
    return function () {
      state |= 0;
      state = (state + 0x6d2b79f5) | 0;
      let value = Math.imul(state ^ (state >>> 15), 1 | state);
      value = (value + Math.imul(value ^ (value >>> 7), 61 | value)) ^ value;
      return ((value ^ (value >>> 14)) >>> 0) / 4294967296;
    };
  }

  function trueCount(shoe) {
    const cardsLeft = shoe.cards.length - shoe.i;
    return shoe.running / Math.max(1, cardsLeft / 52);
  }

  function betUnits(trueCountValue) {
    if (trueCountValue < 1) return 1;
    if (trueCountValue < 2) return 2;
    if (trueCountValue < 3) return 5;
    if (trueCountValue < 4) return 9;
    return 12;
  }

  function penetration(shoe) {
    return shoe.cards.length ? shoe.i / shoe.cards.length : 0;
  }

  function vsOutcome(playerTotal, dealerTotal, bet) {
    if (playerTotal > 21) return -bet;
    if (dealerTotal > 21) return bet;
    if (playerTotal > dealerTotal) return bet;
    if (playerTotal < dealerTotal) return -bet;
    return 0;
  }

  function settlePlayerHands(hands, dealerTotal) {
    const results = hands.map((hand) => {
      if (hand.outcome === "surrender") return -0.5 * hand.bet;
      const total = handValue(hand.cards).total;
      if (hand.outcome === "bust" || total > 21) return -hand.bet;
      return vsOutcome(total, dealerTotal, hand.bet);
    });
    return { results, total: results.reduce((sum, value) => sum + value, 0) };
  }

  const api = {
    cardValue, hiLo, cardLabel, makeShoe, deal, countCard, handValue, isBlackjack,
    pairValue, canSplit, basicAction, basicPairAction, indexAction, countAction,
    strategyAction, h17DealerDone, INDEX_PLAYS, infiniteDeckEV, mulberry32,
    trueCount, betUnits, penetration, vsOutcome, settlePlayerHands,
  };

  if (typeof module !== "undefined" && module.exports) module.exports = api;
  else root.BlackjackWeb = api;
})(typeof globalThis !== "undefined" ? globalThis : this);
