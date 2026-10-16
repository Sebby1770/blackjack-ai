#!/usr/bin/env bash
# CLI and JSON smoke tests: every JSON command parses, carries the rules it
# was given, and bad input fails with the right exit code. CI runs this file;
# run it locally the same way before sending a change:
#
#     scripts/smoke.sh ./blackjack /tmp/bj-smoke
#
# Usage errors (unknown commands or options, bad numbers, rule values no table
# can deal) exit 2; runtime failures (unreadable policy, unwritable output)
# exit 1. Output files land in <outdir>, which is also the working directory,
# so stats.csv / blackjack.db never touch the checkout.
set -euo pipefail

if [ "$#" -ne 2 ]; then
  echo "usage: $0 <blackjack-binary> <outdir>" >&2
  exit 64
fi
bin=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
out=$2
mkdir -p "$out"
cd "$out"
[ -x "$bin" ] || { echo "not executable: $bin" >&2; exit 1; }

fail() { echo "smoke: $*" >&2; exit 1; }

# run_json NAME ARGS... -> NAME.json, which must be valid JSON.
run_json() {
  local name=$1; shift
  "$bin" "$@" > "$name.json" || fail "'$*' exited $?"
  python3 -m json.tool "$name.json" > /dev/null || fail "'$*' printed invalid JSON"
}

# expect_exit CODE ARGS...: the command must exit with exactly CODE.
expect_exit() {
  local want=$1; shift
  local got=0
  "$bin" "$@" > /dev/null 2> last-stderr.txt || got=$?
  [ "$got" -eq "$want" ] || fail "expected exit $want from '$*', got $got: $(cat last-stderr.txt)"
  if [ "$want" -ne 0 ]; then
    grep -q '^error: ' last-stderr.txt || fail "'$*' did not print 'error: ...'"
  fi
}

# check_json FILE PYTHON-EXPRESSION: `doc` is the parsed file.
check_json() {
  python3 - "$1" "$2" <<'PY' || fail "$1: check failed: $2"
import json, sys
doc = json.load(open(sys.argv[1], encoding="utf-8"))
if not eval(sys.argv[2], {"doc": doc}):
    sys.exit(1)
PY
}

# ----- JSON outputs ---------------------------------------------------------
run_json version         version --json
run_json indices         indices --json
run_json chart           export-chart basic --format json
run_json eval            eval basic --hands 250 --seed 7 --json --no-persist
run_json eval-h17-nodas  eval basic --hands 250 --seed 7 --h17 --no-das --json --no-persist
run_json eval-enhc       eval basic --hands 250 --seed 7 --enhc --json --no-persist
run_json eval-enhc-obo   eval count --hands 250 --seed 7 --enhc-obo --json --no-persist
run_json eval-count      eval count --hands 25000 --seed 7 --json --no-persist
run_json train           train q --episodes 2000 --hands 500 --seed 7 --json --no-persist
run_json compare         compare --episodes 2000 --hands 1000 --seed 7 --decks 2 \
                           --payout 1.2 --penetration 0.25 --no-surrender --json --no-persist
run_json demo            demo --seed 7 --json
run_json ev              ev --player 16 --dealer 10 --json
run_json ev-grid         ev-grid --json
run_json ruin            ruin --bankroll 100 --hands 500 --seed 7 --json

# Object documents carry version and rules; indices stays a bare array.
for name in version eval train compare demo ev ev-grid ruin; do
  check_json "$name.json" 'isinstance(doc.get("version"), str) and isinstance(doc.get("rules"), dict)'
done
check_json indices.json 'isinstance(doc, list) and len(doc) > 0'

# The engine reports the rules it was given.
check_json eval.json 'doc["rules"] == {"decks": 6, "dealerHitsSoft17": False, "blackjackPayout": 1.5, "penetration": 0.2, "allowDouble": True, "allowSurrender": True, "allowInsurance": True, "allowSplit": True, "doubleAfterSplit": True, "maxSplitHands": 4, "resplitAces": False, "hitSplitAces": False, "holeCardRule": "us-peek", "dealerBlackjackRule": None}'
check_json eval-h17-nodas.json 'doc["rules"]["dealerHitsSoft17"] is True and doc["rules"]["doubleAfterSplit"] is False'
check_json eval-enhc.json 'doc["rules"]["holeCardRule"] == "european-no-hole-card" and doc["rules"]["dealerBlackjackRule"] == "all-bets-lose"'
check_json eval-enhc-obo.json 'doc["rules"]["dealerBlackjackRule"] == "original-bets-only"'
check_json compare.json 'doc["rules"]["decks"] == 2 and doc["rules"]["blackjackPayout"] == 1.2 and doc["rules"]["penetration"] == 0.25 and doc["rules"]["allowSurrender"] is False'

# Money accounting: W/L/P cover wagered rounds, the counter sits some out,
# stakes include doubles/splits, and the error bars come from 3 batches.
check_json eval-count.json 'all(doc["result"][k] is not None for k in ("return_on_wager", "return_on_wager_stderr"))'
check_json eval-count.json 'doc["result"]["wins"] + doc["result"]["losses"] + doc["result"]["pushes"] == doc["result"]["rounds_wagered"]'
check_json eval-count.json 'doc["result"]["rounds_sat_out"] > 0 and doc["result"]["rounds_wagered"] + doc["result"]["rounds_sat_out"] == doc["result"]["hands"]'
check_json eval-count.json 'doc["result"]["total_wagered"] >= doc["result"]["opening_wagered"]'
check_json eval-count.json 'doc["result"]["batches"] == 3 and doc["result"]["uncertainty"] == "independent-batch-cluster"'
check_json eval.json 'doc["result"]["rounds_wagered"] == doc["result"]["hands"] == 250 and doc["result"]["batches"] == 1 and doc["result"]["uncertainty"] == "per-round-iid"'
check_json compare.json 'all(a["edge_ci95_low"] <= a["edge_per_hand"] <= a["edge_ci95_high"] for a in doc["agents"])'

# ----- usage errors (exit 2) ------------------------------------------------
expect_exit 2 not-a-command
expect_exit 2 eval not-an-agent --hands 1
expect_exit 2 eval basic --hands -1
expect_exit 2 eval basic --hands 12abc
expect_exit 2 eval basic --hands
expect_exit 2 eval basic --decks 0
expect_exit 2 eval basic --penetration 1
expect_exit 2 eval basic --max-split-hands 0
expect_exit 2 export-chart basic --format invalid
expect_exit 2 eval basic --hand 10
grep -q "unknown option '--hand'" last-stderr.txt || fail "no unknown-option message"
grep -q -- "--hands" last-stderr.txt || fail "no --hands suggestion"
expect_exit 2 eval basic --hands 100 --sed 5
grep -q -- "--seed" last-stderr.txt || fail "no --seed suggestion"
expect_exit 2 eval basic extra-word --hands 1
expect_exit 2 chart basic --json
expect_exit 2 watch --json
expect_exit 2 export-chart basic --json
expect_exit 2 train basic --episodes 100 --hands 10 --out q.policy

# ----- runtime failures (exit 1) --------------------------------------------
expect_exit 1 eval q --in missing.policy --hands 1
printf '# no rows\n' > empty.policy
expect_exit 1 eval q --in empty.policy --hands 1
expect_exit 1 train q --episodes 100 --hands 10 --no-persist --out no/such/dir/q.policy
grep -q "could not save policy to 'no/such/dir/q.policy'" last-stderr.txt || fail "no save error"
expect_exit 1 export-chart basic --out no/such/dir/chart.txt

# Successful saves still work.
expect_exit 0 train q --episodes 100 --hands 10 --no-persist --out q.policy
[ -s q.policy ] || fail "train --out wrote nothing"

rm -f last-stderr.txt
echo "smoke: all checks passed ($out)"
