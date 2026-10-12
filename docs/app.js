/* global BlackjackWeb */
(function (root) {
  "use strict";

  function createController(E, doc, win) {
    const $ = (id) => doc.getElementById(id);
    const actionLabel = {
      stand: "Stand",
      hit: "Hit",
      double: "Double",
      split: "Split",
      surrender: "Surrender",
    };
    const state = {
      rng: E.mulberry32(2024),
      shoe: null,
      dealer: [],
      holeHidden: false,
      hands: [],
      activeHand: 0,
      phase: "idle",
      mode: "flat",
      roundRules: null,
      openingBet: 1,
      insuranceNet: 0,
      balance: 0,
      splitPerformed: false,
      logLines: [],
      lastHint: "",
      session: { rounds: 0, wins: 0, losses: 0, pushes: 0, mismatches: 0 },
    };
    state.shoe = E.makeShoe(6, state.rng);

    function rulesFromControls() {
      return { h17: $("playH17").checked, das: true, allowDouble: true, allowSurrender: true };
    }

    function currentRules() {
      return state.roundRules || rulesFromControls();
    }

    function dealerUpValue() {
      return state.dealer.length ? E.cardValue(state.dealer[0].rank) : 0;
    }

    function activeHand() {
      return state.hands[state.activeHand] || null;
    }

    function formatUnits(value) {
      const prefix = value > 0 ? "+" : "";
      return prefix + value.toFixed(1) + " units";
    }

    function log(message) {
      state.logLines.unshift(message);
      $("log").textContent = state.logLines.slice(0, 5).join("\n");
    }

    function paintCard(card, faceDown) {
      const element = doc.createElement("div");
      element.setAttribute("role", "listitem");
      if (faceDown) {
        element.className = "playing-card back";
        element.textContent = "?";
        element.setAttribute("aria-label", "Face-down card");
        return element;
      }
      element.className = "playing-card" + (card.suit === "♥" || card.suit === "♦" ? " red" : "");
      element.textContent = E.cardLabel(card);
      element.setAttribute("aria-label", E.cardLabel(card));
      return element;
    }

    function renderHands() {
      const dealerBox = $("dealerCards");
      dealerBox.replaceChildren();
      state.dealer.forEach((card, index) => {
        dealerBox.appendChild(paintCard(card, state.holeHidden && index === 1));
      });

      const playerBox = $("playerHands");
      playerBox.replaceChildren();
      state.hands.forEach((hand, index) => {
        const wrapper = doc.createElement("section");
        wrapper.className = "player-hand" +
          (state.phase === "play" && index === state.activeHand ? " active" : "");
        const value = E.handValue(hand.cards);
        const title = doc.createElement("span");
        title.className = "player-hand-name";
        const status = hand.outcome ? " · " + hand.outcome : "";
        title.textContent = (state.hands.length > 1 ? "Hand " + (index + 1) : "Player") +
          " · " + value.total + " · " + hand.bet.toFixed(1) + " units" + status;
        const cards = doc.createElement("div");
        cards.className = "cards";
        cards.setAttribute("role", "list");
        cards.setAttribute("aria-label", "Player hand " + (index + 1));
        hand.cards.forEach((card) => cards.appendChild(paintCard(card, false)));
        wrapper.append(title, cards);
        playerBox.appendChild(wrapper);
      });
    }

    function hintForHand() {
      const hand = activeHand();
      if (state.phase !== "play" || !hand) {
        state.lastHint = "";
        return "Deal to begin";
      }
      const value = E.handValue(hand.cards);
      const canDouble = hand.cards.length === 2 && !hand.locked;
      const canSurrender = state.hands.length === 1 && hand.cards.length === 2;
      const pair = !state.splitPerformed ? E.pairValue(hand.cards) : null;
      const canSplit = pair != null && !state.splitPerformed;
      const decisionState = {
        total: value.total,
        dealerUp: dealerUpValue(),
        soft: value.soft,
        canDouble,
        canSurrender,
        canSplit,
        pairValue: pair,
      };
      const basic = E.strategyAction(decisionState, currentRules());
      const count = E.trueCount(state.shoe);
      const recommendation = state.mode === "counting"
        ? E.strategyAction(decisionState, currentRules(), count)
        : basic;
      state.lastHint = recommendation;
      const deviation = state.mode === "counting" && recommendation !== basic ? " · count deviation" : "";
      const handNumber = state.hands.length > 1 ? " · hand " + (state.activeHand + 1) + " of " + state.hands.length : "";
      return actionLabel[recommendation] + deviation + handNumber;
    }

    function renderStatus() {
      const count = E.trueCount(state.shoe);
      $("bank").textContent = formatUnits(state.balance);
      $("wager").textContent = state.mode === "counting"
        ? state.openingBet.toFixed(1) + " units · RC " + state.shoe.running + " · TC " + count.toFixed(1)
        : state.openingBet.toFixed(1) + " unit · flat";
      $("hint").textContent = hintForHand();
      const summary = state.session.rounds + " rounds · " + state.session.wins + "/" +
        state.session.losses + "/" + state.session.pushes;
      $("session").textContent = summary +
        (state.session.mismatches ? " · " + state.session.mismatches + " off-strategy" : "");
      const penetration = Math.min(100, E.penetration(state.shoe) * 100);
      $("shoeProgress").value = penetration;
      $("shoeProgress").textContent = penetration.toFixed(0) + "%";
      $("shoeText").textContent = penetration.toFixed(0) + "%";
    }

    function setControls() {
      const hand = activeHand();
      const playing = state.phase === "play" && !!hand;
      const insurance = state.phase === "insurance";
      const pair = playing && !state.splitPerformed ? E.pairValue(hand.cards) : null;
      $("hitBtn").disabled = !playing;
      $("standBtn").disabled = !playing;
      $("doubleBtn").disabled = !(playing && hand.cards.length === 2 && !hand.locked);
      $("splitBtn").disabled = !(playing && pair != null && !state.splitPerformed);
      $("surrBtn").disabled = !(playing && state.hands.length === 1 && hand.cards.length === 2);
      $("dealBtn").disabled = playing || insurance;
      $("insuranceControls").hidden = !insurance;
      $("takeInsuranceBtn").disabled = !insurance;
      $("declineInsuranceBtn").disabled = !insurance;
      $("practiceMode").disabled = playing || insurance;
      $("playH17").disabled = playing || insurance;
    }

    function render() {
      renderHands();
      renderStatus();
      setControls();
    }

    function revealHole() {
      if (!state.holeHidden) return;
      E.countCard(state.shoe, state.dealer[1]);
      state.holeHidden = false;
    }

    function dealerPlay() {
      revealHole();
      while (true) {
        const value = E.handValue(state.dealer);
        if (E.h17DealerDone(value.total, value.soft, currentRules().h17)) break;
        state.dealer.push(E.deal(state.shoe, true));
      }
    }

    function recordHistory(net) {
      state.session.rounds += 1;
      if (net > 0) state.session.wins += 1;
      else if (net < 0) state.session.losses += 1;
      else state.session.pushes += 1;
      const item = doc.createElement("li");
      item.className = net > 0 ? "win" : net < 0 ? "loss" : "push";
      item.textContent = "Round " + state.session.rounds + " · " + formatUnits(net);
      const history = $("history");
      history.insertBefore(item, history.firstChild);
      while (history.children.length > 12) history.removeChild(history.lastChild);
    }

    function finishRound(net, message) {
      state.balance += net;
      recordHistory(net);
      state.phase = "done";
      state.roundRules = null;
      state.lastHint = "";
      $("result").textContent = message + " Net: " + formatUnits(net) + ".";
      log("Simulated balance " + formatUnits(state.balance));
      render();
    }

    function settleNaturalRound(mainNet) {
      const total = mainNet + state.insuranceNet;
      finishRound(total, mainNet > 0 ? "Player natural." : mainNet < 0 ? "Dealer natural." : "Both have blackjack.");
    }

    function resolveRound() {
      const needsDealer = state.hands.some((hand) => !["bust", "surrender"].includes(hand.outcome));
      if (needsDealer) dealerPlay();
      else revealHole();
      const dealerTotal = E.handValue(state.dealer).total;
      const settled = E.settlePlayerHands(state.hands, dealerTotal);
      const net = settled.total + state.insuranceNet;
      const handSummary = settled.results.map((value, index) =>
        "H" + (index + 1) + " " + (value > 0 ? "+" : "") + value.toFixed(1),
      ).join(" · ");
      finishRound(net, "Round complete. " + handSummary + ". Dealer " + dealerTotal + ".");
    }

    function advanceHand() {
      if (state.activeHand < state.hands.length - 1) {
        state.activeHand += 1;
        $("result").textContent = "Continue with hand " + (state.activeHand + 1) + ".";
        render();
        return;
      }
      resolveRound();
    }

    function noteAction(action) {
      if (state.lastHint && action !== state.lastHint) {
        state.session.mismatches += 1;
        log("Different from hint: " + actionLabel[action] + " (hint " + actionLabel[state.lastHint] + ")");
      }
    }

    function startDeal() {
      if (state.phase === "play" || state.phase === "insurance") return;
      if (state.shoe.cards.length - state.shoe.i < 52) {
        state.rng = E.mulberry32(Date.now() % 1000000000);
        state.shoe = E.makeShoe(6, state.rng);
        log("New simulated shoe.");
      }
      state.mode = $("practiceMode").value;
      state.roundRules = rulesFromControls();
      const preDealCount = E.trueCount(state.shoe);
      state.openingBet = state.mode === "counting" ? E.betUnits(preDealCount) : 1;
      state.insuranceNet = 0;
      state.splitPerformed = false;
      state.activeHand = 0;
      state.hands = [{
        cards: [E.deal(state.shoe, true), E.deal(state.shoe, true)],
        bet: state.openingBet,
        outcome: null,
        locked: false,
      }];
      state.dealer = [E.deal(state.shoe, true), E.deal(state.shoe, false)];
      state.holeHidden = true;
      const playerBlackjack = E.isBlackjack(state.hands[0].cards);
      const dealerBlackjack = E.isBlackjack(state.dealer);

      if (state.dealer[0].rank === 1) {
        state.phase = "insurance";
        $("result").textContent = "Dealer shows an Ace. Take or decline the simulated insurance wager.";
        log("Insurance offered on a " + state.openingBet.toFixed(1) + "-unit opening wager.");
        render();
        return;
      }
      if (playerBlackjack || dealerBlackjack) {
        revealHole();
        settleNaturalRound(playerBlackjack && dealerBlackjack ? 0 : playerBlackjack ? 1.5 * state.openingBet : -state.openingBet);
        return;
      }
      state.phase = "play";
      $("result").textContent = "Choose an action for the simulated hand.";
      render();
    }

    function resolveInsurance(take) {
      if (state.phase !== "insurance") return;
      const playerBlackjack = E.isBlackjack(state.hands[0].cards);
      const dealerBlackjack = E.isBlackjack(state.dealer);
      state.insuranceNet = take ? (dealerBlackjack ? state.openingBet : -0.5 * state.openingBet) : 0;
      log(take ? "Insurance selected: " + formatUnits(state.insuranceNet) : "Insurance declined.");
      if (playerBlackjack || dealerBlackjack) {
        revealHole();
        settleNaturalRound(playerBlackjack && dealerBlackjack ? 0 : playerBlackjack ? 1.5 * state.openingBet : -state.openingBet);
        return;
      }
      state.phase = "play";
      $("result").textContent = take
        ? "Insurance resolved. Continue the main hand."
        : "Insurance declined. Continue the main hand.";
      render();
    }

    function hit() {
      const hand = activeHand();
      if (state.phase !== "play" || !hand) return;
      noteAction("hit");
      hand.cards.push(E.deal(state.shoe, true));
      if (E.handValue(hand.cards).total > 21) {
        hand.outcome = "bust";
        log("Hand " + (state.activeHand + 1) + " busts.");
        advanceHand();
      } else {
        $("result").textContent = "Card drawn. Choose the next action.";
        render();
      }
    }

    function stand() {
      const hand = activeHand();
      if (state.phase !== "play" || !hand) return;
      noteAction("stand");
      hand.outcome = "stand";
      advanceHand();
    }

    function doubleDown() {
      const hand = activeHand();
      if (state.phase !== "play" || !hand || hand.cards.length !== 2 || hand.locked) return;
      noteAction("double");
      hand.bet *= 2;
      hand.cards.push(E.deal(state.shoe, true));
      hand.outcome = E.handValue(hand.cards).total > 21 ? "bust" : "stand";
      log("Hand " + (state.activeHand + 1) + " doubles to " + hand.bet.toFixed(1) + " simulated units.");
      advanceHand();
    }

    function split() {
      const hand = activeHand();
      const value = hand ? E.pairValue(hand.cards) : null;
      if (state.phase !== "play" || !hand || value == null || state.splitPerformed) return;
      noteAction("split");
      const first = hand.cards[0];
      const second = hand.cards[1];
      const splitAces = value === 11;
      state.hands = [first, second].map((card) => ({
        cards: [card, E.deal(state.shoe, true)],
        bet: state.openingBet,
        outcome: splitAces ? "stand" : null,
        locked: splitAces,
      }));
      state.activeHand = 0;
      state.splitPerformed = true;
      log(splitAces ? "Split aces receive one card each and stand." : "Pair split into two explicit hands.");
      if (splitAces) resolveRound();
      else {
        $("result").textContent = "Playing split hand 1 of 2.";
        render();
      }
    }

    function surrender() {
      const hand = activeHand();
      if (state.phase !== "play" || !hand || state.hands.length !== 1 || hand.cards.length !== 2) return;
      noteAction("surrender");
      hand.outcome = "surrender";
      advanceHand();
    }

    function resetShoe() {
      state.rng = E.mulberry32(2024);
      state.shoe = E.makeShoe(6, state.rng);
      state.dealer = [];
      state.hands = [];
      state.holeHidden = false;
      state.activeHand = 0;
      state.phase = "idle";
      state.mode = $("practiceMode").value;
      state.roundRules = null;
      state.openingBet = 1;
      state.insuranceNet = 0;
      state.balance = 0;
      state.splitPerformed = false;
      state.logLines = [];
      state.lastHint = "";
      state.session = { rounds: 0, wins: 0, losses: 0, pushes: 0, mismatches: 0 };
      $("history").replaceChildren();
      $("log").textContent = "";
      $("result").textContent = "Shoe and simulated balance reset.";
      render();
    }

    function updateModeCopy() {
      const counting = $("practiceMode").value === "counting";
      $("modeExplainer").textContent = counting
        ? "Counting practice reveals RC/TC, uses variable simulated-unit wagers, and adds encoded index deviations. It is not for live-game use."
        : "Flat mode keeps every opening wager at one simulated unit and shows rules-aware basic-strategy hints.";
      if (state.phase === "idle" || state.phase === "done") {
        state.mode = $("practiceMode").value;
        state.openingBet = 1;
        renderStatus();
      }
    }

    function actionClass(action) {
      return "action-" + action;
    }

    function actionLetter(action) {
      return { stand: "S", hit: "H", double: "D", split: "P", surrender: "R" }[action] || "?";
    }

    function strategyTable(kind, rules) {
      const dealers = Array.from({ length: 10 }, (_, index) => index + 2);
      let rows;
      if (kind === "hard") rows = Array.from({ length: 16 }, (_, index) => 20 - index);
      else if (kind === "soft") rows = Array.from({ length: 8 }, (_, index) => 20 - index);
      else rows = [11, 10, 9, 8, 7, 6, 5, 4, 3, 2];
      const title = kind === "hard" ? "Hard totals" : kind === "soft" ? "Soft totals" : "Pairs";
      let html = "<table class='grid-table'><caption>" + title + " · " + (rules.h17 ? "H17" : "S17") +
        (rules.das === false ? " · no DAS" : "") + "</caption><thead><tr><th scope='col'>Player</th>";
      dealers.forEach((dealer) => { html += "<th scope='col'>" + (dealer === 11 ? "A" : dealer) + "</th>"; });
      html += "</tr></thead><tbody>";
      rows.forEach((row) => {
        const label = kind === "soft" ? "A," + (row - 11) : kind === "pairs" ? (row === 11 ? "A,A" : row + "," + row) : row;
        html += "<tr><th scope='row'>" + label + "</th>";
        dealers.forEach((dealer) => {
          let action;
          if (kind === "pairs") {
            action = E.basicPairAction(row, dealer, { canSplit: true, canDouble: true, canSurrender: true, rules });
          } else {
            action = E.basicAction(row, dealer, kind === "soft", true, kind === "hard", rules);
          }
          html += "<td class='" + actionClass(action) + "' title='" + actionLabel[action] +
            "' aria-label='" + label + " versus " + (dealer === 11 ? "Ace" : dealer) + ": " + actionLabel[action] +
            "'>" + actionLetter(action) + "</td>";
        });
        html += "</tr>";
      });
      return html + "</tbody></table>";
    }

    function renderStrategy() {
      const rules = { h17: $("strategyH17").checked, das: !$("strategyNoDas").checked, allowSurrender: true };
      $("hardChart").innerHTML = strategyTable("hard", rules);
      $("softChart").innerHTML = strategyTable("soft", rules);
      $("pairChart").innerHTML = strategyTable("pairs", rules);
    }

    function formatEV(value) {
      return (value > 0 ? "+" : "") + value.toFixed(4);
    }

    function renderEV(event) {
      if (event) event.preventDefault();
      const player = Number($("evPlayer").value);
      const dealer = Number($("evDealer").value);
      if (!Number.isFinite(player) || !Number.isFinite(dealer)) return;
      const values = E.infiniteDeckEV(player, dealer, $("evSoft").checked, { h17: $("evH17").checked });
      const entries = [
        ["Stand", values.stand], ["Hit · optimal continuation", values.hit],
        ["Double · one card", values.double], ["Surrender", values.surrender],
      ];
      const best = Math.max(...entries.map((entry) => entry[1]));
      $("evOut").innerHTML = entries.map(([label, value]) =>
        "<div class='ev-metric" + (Math.abs(value - best) < 1e-10 ? " best" : "") +
        "'><span>" + label + "</span><strong>" + formatEV(value) + "</strong></div>",
      ).join("");
    }

    let drillShoe = E.makeShoe(1, E.mulberry32(9));
    function nextDrillCard() {
      const card = E.deal(drillShoe, true);
      $("drillCard").replaceChildren(paintCard(card, false));
      $("drillLog").textContent = "Card shown. Keep the running count mentally.";
    }
    function resetDrill() {
      drillShoe = E.makeShoe(1, E.mulberry32(9));
      $("drillCard").replaceChildren();
      $("drillLog").textContent = "Drill reset. Press next card when ready.";
    }

    function formatTrueCount(play) {
      return (play.atLeast ? "≥ " : "< ") + (play.threshold > 0 ? "+" : "") + play.threshold;
    }

    function renderIndexTable() {
      let html = "<table class='grid-table'><caption>Encoded count deviations</caption><thead><tr>" +
        "<th scope='col'>Play</th><th scope='col'>Action</th><th scope='col'>True count</th></tr></thead><tbody>";
      E.INDEX_PLAYS.forEach((play) => {
        html += "<tr><th scope='row'>" + play.name + "</th><td class='" + actionClass(play.action) + "'>" +
          actionLabel[play.action] + "</td><td>TC " + formatTrueCount(play) + "</td></tr>";
      });
      $("indexTable").innerHTML = html + "</tbody></table>";
    }

    function nextIndexQuestion() {
      const play = E.INDEX_PLAYS[Math.floor(Math.random() * E.INDEX_PLAYS.length)];
      const trueCount = play.atLeast ? play.threshold + (play.threshold === 0 ? 2 : 0) : play.threshold - 1;
      const canDouble = play.action === "double";
      const canSurrender = play.action === "surrender";
      const canSplit = play.action === "split";
      const pair = play.pairValue == null ? null : play.pairValue;
      const decision = {
        total: play.playerTotal,
        dealerUp: play.dealerUp,
        soft: play.soft,
        canDouble,
        canSurrender,
        canSplit,
        pairValue: pair,
      };
      const basic = E.strategyAction(decision, { h17: false, das: true });
      const correct = E.strategyAction(decision, { h17: false, das: true }, trueCount);
      const choices = [correct];
      if (basic !== correct) choices.push(basic);
      else choices.push(correct === "stand" ? "hit" : "stand");
      if (Math.random() < .5) choices.reverse();
      $("indexPrompt").textContent = play.name + " · TC " + (trueCount > 0 ? "+" : "") + trueCount;
      $("indexDrillLog").textContent = "Choose the count-aware action.";
      const box = $("indexChoices");
      box.replaceChildren();
      choices.forEach((choice) => {
        const button = doc.createElement("button");
        button.type = "button";
        button.className = "button action";
        button.textContent = actionLabel[choice];
        button.addEventListener("click", () => {
          $("indexDrillLog").textContent = choice === correct
            ? "Correct: " + actionLabel[correct] + (correct !== basic ? " differs from basic " + actionLabel[basic] + "." : ".")
            : "Not this time. The encoded action is " + actionLabel[correct] + ".";
        });
        box.appendChild(button);
      });
    }

    function activateTab(id, moveFocus, updateHash) {
      const tabs = [...doc.querySelectorAll("[role='tab'][data-tab]")];
      const target = tabs.find((tab) => tab.dataset.tab === id) || tabs[0];
      tabs.forEach((tab) => {
        const selected = tab === target;
        tab.setAttribute("aria-selected", String(selected));
        tab.tabIndex = selected ? 0 : -1;
        const panel = $(tab.dataset.tab);
        panel.hidden = !selected;
      });
      if (moveFocus) target.focus();
      if (updateHash && win.history && win.history.replaceState) {
        win.history.replaceState(null, "", "#" + target.dataset.tab);
      }
    }

    function bindTabs() {
      const tabs = [...doc.querySelectorAll("[role='tab'][data-tab]")];
      tabs.forEach((tab, index) => {
        tab.addEventListener("click", () => activateTab(tab.dataset.tab, false, true));
        tab.addEventListener("keydown", (event) => {
          let next = null;
          if (event.key === "ArrowRight" || event.key === "ArrowDown") next = (index + 1) % tabs.length;
          if (event.key === "ArrowLeft" || event.key === "ArrowUp") next = (index - 1 + tabs.length) % tabs.length;
          if (event.key === "Home") next = 0;
          if (event.key === "End") next = tabs.length - 1;
          if (next != null) {
            event.preventDefault();
            activateTab(tabs[next].dataset.tab, true, true);
          }
        });
      });
      const hash = win.location.hash.slice(1);
      if (tabs.some((tab) => tab.dataset.tab === hash)) activateTab(hash, false, false);
      win.addEventListener("hashchange", () => {
        const current = win.location.hash.slice(1);
        if (tabs.some((tab) => tab.dataset.tab === current)) activateTab(current, false, false);
      });
    }

    function bindEvents() {
      $("dealBtn").addEventListener("click", startDeal);
      $("hitBtn").addEventListener("click", hit);
      $("standBtn").addEventListener("click", stand);
      $("doubleBtn").addEventListener("click", doubleDown);
      $("splitBtn").addEventListener("click", split);
      $("surrBtn").addEventListener("click", surrender);
      $("takeInsuranceBtn").addEventListener("click", () => resolveInsurance(true));
      $("declineInsuranceBtn").addEventListener("click", () => resolveInsurance(false));
      $("resetBtn").addEventListener("click", resetShoe);
      $("practiceMode").addEventListener("change", updateModeCopy);
      $("playH17").addEventListener("change", () => {
        $("strategyH17").checked = $("playH17").checked;
        renderStrategy();
        renderStatus();
      });
      $("strategyH17").addEventListener("change", () => {
        if (state.phase === "idle" || state.phase === "done") $("playH17").checked = $("strategyH17").checked;
        renderStrategy();
      });
      $("strategyNoDas").addEventListener("change", renderStrategy);
      $("evForm").addEventListener("submit", renderEV);
      $("drillNext").addEventListener("click", nextDrillCard);
      $("drillReveal").addEventListener("click", () => {
        $("drillLog").textContent = "Running count = " + drillShoe.running + ".";
      });
      $("drillReset").addEventListener("click", resetDrill);
      $("indexNext").addEventListener("click", nextIndexQuestion);

      doc.addEventListener("keydown", (event) => {
        const target = event.target;
        if (target.matches("input, select, textarea, button, a, summary") || target.isContentEditable) return;
        const key = event.key.toLowerCase();
        const handlers = {
          h: hit, s: stand, d: doubleDown, p: split, r: surrender,
          i: () => resolveInsurance(true), x: () => resolveInsurance(false),
          n: startDeal, " ": startDeal,
        };
        if (handlers[key]) {
          event.preventDefault();
          handlers[key]();
        }
      });
    }

    function init() {
      bindTabs();
      bindEvents();
      renderStrategy();
      renderIndexTable();
      nextIndexQuestion();
      renderEV();
      updateModeCopy();
      render();
    }

    init();
    return {
      getSnapshot: () => JSON.parse(JSON.stringify({
        phase: state.phase,
        hands: state.hands,
        activeHand: state.activeHand,
        balance: state.balance,
        insuranceNet: state.insuranceNet,
        splitPerformed: state.splitPerformed,
      })),
      actions: { startDeal, hit, stand, doubleDown, split, surrender, resolveInsurance, resetShoe },
    };
  }

  root.BlackjackLabController = { createController };
  if (typeof document !== "undefined" && root.BlackjackWeb) {
    root.blackjackLab = createController(root.BlackjackWeb, document, root);
  }
})(typeof window !== "undefined" ? window : globalThis);
