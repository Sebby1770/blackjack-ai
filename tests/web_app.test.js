"use strict";

// Drives docs/app.js through a minimal fake DOM: every element the controller
// looks up must exist in docs/index.html, and full rounds (insurance, splits,
// doubles, surrender, counting bets) must settle without throwing.

const test = require("node:test");
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const E = require("../docs/engine.js");
require("../docs/app.js");

const html = fs.readFileSync(path.join(__dirname, "..", "docs", "index.html"), "utf8");
const appSource = fs.readFileSync(path.join(__dirname, "..", "docs", "app.js"), "utf8");

function fakeElement(id) {
  const element = {
    id,
    children: [],
    attributes: {},
    listeners: {},
    dataset: {},
    textContent: "",
    innerHTML: "",
    className: "",
    value: "",
    checked: false,
    disabled: false,
    hidden: false,
    tabIndex: 0,
    setAttribute(name, value) { this.attributes[name] = String(value); },
    getAttribute(name) { return this.attributes[name]; },
    addEventListener(type, handler) { (this.listeners[type] = this.listeners[type] || []).push(handler); },
    replaceChildren(...nodes) { this.children = nodes; },
    appendChild(node) { this.children.push(node); return node; },
    append(...nodes) { this.children.push(...nodes); },
    insertBefore(node, reference) {
      const index = this.children.indexOf(reference);
      if (index < 0) this.children.push(node);
      else this.children.splice(index, 0, node);
      return node;
    },
    removeChild(node) { this.children = this.children.filter((child) => child !== node); return node; },
    get firstChild() { return this.children[0] || null; },
    get lastChild() { return this.children[this.children.length - 1] || null; },
    focus() {},
    matches() { return false; },
  };
  return element;
}

function makeLab() {
  const elements = new Map();
  const doc = {
    getElementById(id) {
      if (!elements.has(id)) elements.set(id, fakeElement(id));
      return elements.get(id);
    },
    createElement(tag) { return fakeElement(tag); },
    querySelectorAll(selector) {
      assert.equal(selector, "[role='tab'][data-tab]");
      return [...html.matchAll(/data-tab="([^"]+)"/g)].map((match) => {
        const tab = fakeElement("tab-" + match[1]);
        tab.dataset.tab = match[1];
        return tab;
      });
    },
    addEventListener() {},
  };
  doc.getElementById("practiceMode").value = "flat";
  doc.getElementById("evPlayer").value = "16";
  doc.getElementById("evDealer").value = "10";
  const win = { location: { hash: "" }, history: { replaceState() {} }, addEventListener() {} };
  const lab = globalThis.BlackjackLabController.createController(E, doc, win);
  return { lab, $: (id) => doc.getElementById(id) };
}

const hintToAction = { Hit: "hit", Stand: "stand", Double: "double", Split: "split", Surrender: "surrender" };
const actionToMethod = { hit: "hit", stand: "stand", double: "doubleDown", split: "split", surrender: "surrender" };

function withFixedClock(fn) {
  const realNow = Date.now;
  Date.now = () => 1234567;
  try {
    return fn();
  } finally {
    Date.now = realNow;
  }
}

test("every element app.js looks up exists in index.html", () => {
  const ids = new Set([...appSource.matchAll(/\$\("([A-Za-z0-9_-]+)"\)/g)].map((match) => match[1]));
  assert.ok(ids.size > 30);
  for (const id of ids) assert.match(html, new RegExp(`id="${id}"`), `index.html is missing #${id}`);
});

test("following the hint settles 600 flat rounds, including splits, doubles and surrenders", () => {
  withFixedClock(() => {
    const { lab, $ } = makeLab();
    const seen = { split: 0, double: 0, surrender: 0, insurance: 0 };
    let balance = 0;
    for (let round = 0; round < 600; round += 1) {
      lab.actions.startDeal();
      if (lab.getSnapshot().phase === "insurance") {
        seen.insurance += 1;
        lab.actions.resolveInsurance(false);
      }
      let guard = 0;
      while (lab.getSnapshot().phase === "play") {
        const action = hintToAction[$("hint").textContent.split(" · ")[0]];
        assert.ok(action, "unrecognised hint " + $("hint").textContent);
        if (action in seen) seen[action] += 1;
        if (action === "split") {
          const before = lab.getSnapshot();
          lab.actions.split();
          const after = lab.getSnapshot();
          assert.equal(after.hands.length, 2);
          assert.ok(after.splitPerformed);
          for (const hand of after.hands) {
            assert.equal(hand.cards.length, 2);
            assert.equal(hand.bet, before.hands[0].bet);
          }
          if (after.phase === "play") {
            assert.equal($("splitBtn").disabled, true, "one split per round");
            assert.equal($("surrBtn").disabled, true, "no surrender after a split");
            assert.equal($("doubleBtn").disabled, false, "double after split");
          }
        } else {
          lab.actions[actionToMethod[action]]();
        }
        guard += 1;
        assert.ok(guard < 30, "round did not finish");
      }
      const snapshot = lab.getSnapshot();
      assert.equal(snapshot.phase, "done");
      const net = snapshot.balance - balance;
      assert.ok(Number.isFinite(net) && Math.abs(net) <= 4, "net " + net);
      balance = snapshot.balance;
    }
    assert.match($("session").textContent, /^600 rounds/);
    assert.doesNotMatch($("session").textContent, /off-strategy/);
    for (const [kind, count] of Object.entries(seen)) assert.ok(count > 0, "no " + kind + " in 600 rounds");
  });
});

test("split aces take one card each and settle at once", () => {
  withFixedClock(() => {
    const { lab, $ } = makeLab();
    for (let round = 0; round < 5000; round += 1) {
      lab.actions.startDeal();
      if (lab.getSnapshot().phase === "insurance") lab.actions.resolveInsurance(false);
      const snapshot = lab.getSnapshot();
      if (snapshot.phase === "play" && snapshot.hands[0].cards.every((card) => card.rank === 1)) {
        assert.equal($("hint").textContent.split(" · ")[0], "Split");
        lab.actions.split();
        const after = lab.getSnapshot();
        assert.equal(after.phase, "done");
        assert.equal(after.hands.length, 2);
        for (const hand of after.hands) assert.equal(hand.cards.length, 2);
        return;
      }
      if (snapshot.phase === "play") lab.actions.stand();
    }
    assert.fail("no A,A dealt in 5000 rounds");
  });
});

test("counting practice sizes the opening bet from the pre-deal true count", () => {
  withFixedClock(() => {
    const { lab, $ } = makeLab();
    $("practiceMode").value = "counting";
    const bets = new Set();
    for (let round = 0; round < 300; round += 1) {
      lab.actions.startDeal();
      if (lab.getSnapshot().phase === "insurance") lab.actions.resolveInsurance(true);
      const snapshot = lab.getSnapshot();
      bets.add(snapshot.hands[0].bet);
      assert.match($("wager").textContent, /RC -?\d+ · TC -?\d+\.\d/);
      if (snapshot.phase === "play") lab.actions.surrender();
    }
    for (const bet of bets) assert.ok([1, 2, 5, 9, 12].includes(bet), "bet " + bet);
    assert.ok(bets.size > 1, "bet never moved with the count");
  });
});
