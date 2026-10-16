"""Tests for scripts/benchmark.py (standard library only).

Run from the repository root:

    python3 -I -m unittest discover -s tests -p 'test_*.py' -v

A small Python script stands in for the blackjack binary. It prints
deterministic compare JSON whose numbers depend on the seed, echoes the rules
it was given (or deliberately different ones), and writes stats.csv if it is
ever run without --no-persist.
"""

from __future__ import annotations

import hashlib
import importlib.util
import io
import json
import math
import os
import subprocess
import sys
import tempfile
import textwrap
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[1]
SCRIPT = REPO / "scripts" / "benchmark.py"

_spec = importlib.util.spec_from_file_location("benchmark", SCRIPT)
benchmark = importlib.util.module_from_spec(_spec)
assert _spec.loader is not None
_spec.loader.exec_module(benchmark)

FAKE_BINARY = textwrap.dedent(
    """\
    #!PYTHON
    import json, os, sys
    args = sys.argv[1:]
    def value(flag, default):
        return args[args.index(flag) + 1] if flag in args else default
    if "--no-persist" not in args:
        open("stats.csv", "a").write("persisted\\n")
    seed = int(value("--seed", "2024"))
    hands = int(value("--hands", "1000"))
    enhc = "--enhc" in args or "--enhc-obo" in args
    rules = {
        "decks": int(value("--decks", "6")),
        "dealerHitsSoft17": "--h17" in args,
        "blackjackPayout": float(value("--payout", "1.5")),
        "penetration": float(value("--penetration", "0.2")),
        "allowDouble": "--no-double" not in args,
        "allowSurrender": "--no-surrender" not in args,
        "allowInsurance": "--no-insurance" not in args,
        "allowSplit": "--no-split" not in args,
        "doubleAfterSplit": "--no-das" not in args,
        "maxSplitHands": int(value("--max-split-hands", "4")),
        "resplitAces": "--resplit-aces" in args,
        "hitSplitAces": "--hit-split-aces" in args,
        "holeCardRule": "european-no-hole-card" if enhc else "us-peek",
        "dealerBlackjackRule": (
            ("original-bets-only" if "--enhc-obo" in args else "all-bets-lose")
            if enhc else None),
    }
    if os.environ.get("FAKE_RULES_DRIFT"):
        rules["dealerHitsSoft17"] = not rules["dealerHitsSoft17"]
    k = seed - 100          # 0, 1, 2 for seeds 100, 101, 102
    def agent(name, edge, wagered):
        return {
            "agent": name, "episodes": 10, "hands": hands,
            "rounds_wagered": wagered, "rounds_sat_out": hands - wagered,
            "edge_per_hand": edge, "edge_stderr": 0.01 * (k + 1),
            "win_rate": 0.4 + 0.01 * k, "avg_bet": 1.0 + k,
            "return_per_wagered_round": edge * hands / wagered,
            "return_on_wager": edge / 2.0, "avg_total_stake": 2.0 + k,
        }
    print(json.dumps({
        "version": "9.9.9", "command": "compare", "rules": rules,
        "episodes": 10, "hands": hands, "seed": seed,
        "agents": [agent("Basic-Strategy", -0.01 * (k + 1), hands),
                   agent("Card-Counter", 0.02 * k, hands // 2)],
    }))
    """
).replace("PYTHON", sys.executable)


class SummaryMaths(unittest.TestCase):
    def test_two_runs(self) -> None:
        result = benchmark.summarise([1.0, 3.0])
        self.assertEqual(result["runs"], 2)
        self.assertAlmostEqual(result["mean"], 2.0)
        self.assertAlmostEqual(result["betweenSeedStddev"], math.sqrt(2.0))
        self.assertAlmostEqual(result["standardError"], 1.0)
        self.assertAlmostEqual(result["ci95Low"], 2.0 - 12.706)
        self.assertAlmostEqual(result["ci95High"], 2.0 + 12.706)

    def test_three_runs(self) -> None:
        result = benchmark.summarise([1.0, 2.0, 6.0])
        stddev = math.sqrt(((1 - 3) ** 2 + (2 - 3) ** 2 + (6 - 3) ** 2) / 2)
        self.assertAlmostEqual(result["mean"], 3.0)
        self.assertAlmostEqual(result["betweenSeedStddev"], stddev)
        self.assertAlmostEqual(result["standardError"], stddev / math.sqrt(3))
        self.assertAlmostEqual(result["ci95High"] - result["mean"],
                               4.303 * stddev / math.sqrt(3))

    def test_one_run_has_no_interval(self) -> None:
        result = benchmark.summarise([0.5])
        self.assertIsNone(result["ci95Low"])
        self.assertIsNone(result["standardError"])


class EndToEnd(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.binary = self.root / "fake-blackjack"
        self.binary.write_text(FAKE_BINARY, encoding="utf-8")
        self.binary.chmod(0o755)
        self.cwd = self.root / "cwd"
        self.cwd.mkdir()
        self.out = self.root / "artifacts"

    def tearDown(self) -> None:
        self.tmp.cleanup()

    def run_script(self, runs: int, *extra: str, drift: bool = False):
        env = dict(os.environ)
        env.pop("FAKE_RULES_DRIFT", None)
        if drift:
            env["FAKE_RULES_DRIFT"] = "1"
        return subprocess.run(
            [sys.executable, "-I", str(SCRIPT), "--binary", str(self.binary),
             "--out", str(self.out), "--runs", str(runs), "--seed", "100",
             "--episodes", "10", "--hands", "1000", *extra],
            cwd=self.cwd, env=env, text=True, capture_output=True, check=False,
        )

    def load(self, name: str):
        return json.loads((self.out / name).read_text(encoding="utf-8"))

    def test_summary_v2_for_three_runs(self) -> None:
        completed = self.run_script(3, "--h17", "--obo")
        self.assertEqual(completed.returncode, 0, completed.stderr)
        summary = self.load("summary.json")
        self.assertEqual(summary["schemaVersion"], 2)
        self.assertEqual(summary["rules"]["dealerHitsSoft17"], True)
        self.assertEqual(summary["rules"]["dealerBlackjackRule"], "original-bets-only")
        counter = next(a for a in summary["agents"] if a["agent"] == "Card-Counter")
        # Seeds 100..102: edge 0, 0.02, 0.04; return on wager half that.
        self.assertAlmostEqual(counter["edgePerObservedRound"]["mean"], 0.02)
        self.assertAlmostEqual(counter["returnOnWager"]["mean"], 0.01)
        self.assertAlmostEqual(counter["returnOnWager"]["betweenSeedStddev"], 0.01)
        self.assertAlmostEqual(counter["returnPerWageredRound"]["mean"], 0.04)
        self.assertAlmostEqual(counter["roundsWageredShare"]["mean"], 0.5)
        self.assertAlmostEqual(counter["averageTotalStake"]["mean"], 3.0)
        self.assertAlmostEqual(counter["meanWithinSeedEdgeStderr"], 0.02)
        self.assertEqual(self.load("raw-runs.json")["schemaVersion"], 2)

    def test_two_runs_interval(self) -> None:
        completed = self.run_script(2)
        self.assertEqual(completed.returncode, 0, completed.stderr)
        basic = next(a for a in self.load("summary.json")["agents"]
                     if a["agent"] == "Basic-Strategy")
        # edges -0.01, -0.02: mean -0.015, SE 0.005, t(1) = 12.706.
        self.assertAlmostEqual(basic["edgePerObservedRound"]["mean"], -0.015)
        self.assertAlmostEqual(basic["edgePerObservedRound"]["ci95Low"],
                               -0.015 - 12.706 * 0.005)
        self.assertAlmostEqual(basic["roundsWageredShare"]["mean"], 1.0)

    def test_rules_mismatch_is_fatal(self) -> None:
        completed = self.run_script(2, drift=True)
        self.assertNotEqual(completed.returncode, 0)
        self.assertIn("different rules", completed.stderr)
        self.assertFalse((self.out / "summary.json").exists())

    def test_rules_mismatch_raises_system_exit(self) -> None:
        argv = ["benchmark.py", "--binary", str(self.binary), "--out", str(self.out),
                "--runs", "2", "--seed", "100", "--episodes", "10", "--hands", "1000"]
        with mock.patch.object(sys, "argv", argv), \
                mock.patch.dict(os.environ, {"FAKE_RULES_DRIFT": "1"}), \
                mock.patch.object(sys, "stderr", io.StringIO()):
            with self.assertRaises(SystemExit) as raised:
                benchmark.main()
        self.assertIn("different rules", str(raised.exception.code))

    def test_checksums_cover_every_artifact(self) -> None:
        self.assertEqual(self.run_script(2).returncode, 0)
        lines = (self.out / "SHA256SUMS").read_text(encoding="utf-8").splitlines()
        listed = {line.split("  ", 1)[1]: line.split("  ", 1)[0] for line in lines}
        artifacts = {p.name for p in self.out.iterdir() if p.name != "SHA256SUMS"}
        self.assertEqual(set(listed), artifacts)
        for name, digest in listed.items():
            self.assertEqual(
                hashlib.sha256((self.out / name).read_bytes()).hexdigest(), digest)

    def test_manifest_has_no_absolute_path(self) -> None:
        self.assertEqual(self.run_script(2).returncode, 0)
        text = (self.out / "manifest.json").read_text(encoding="utf-8")
        self.assertNotIn(str(self.root), text)
        self.assertNotIn(str(Path.home()), text)
        manifest = json.loads(text)
        self.assertEqual(manifest["binary"]["path"], "fake-blackjack")
        self.assertTrue(all(cmd[0] == "fake-blackjack" for cmd in manifest["commands"]))
        self.assertEqual(manifest["schemaVersion"], 2)

    def test_repo_binary_path_is_relative(self) -> None:
        self.assertEqual(
            benchmark.display_path(REPO / "build" / "blackjack", REPO), "build/blackjack")
        self.assertEqual(benchmark.display_path(Path("/opt/x/blackjack"), REPO), "blackjack")

    def test_no_stats_csv_written(self) -> None:
        self.assertEqual(self.run_script(2).returncode, 0)
        self.assertFalse((self.cwd / "stats.csv").exists())
        self.assertFalse((self.out / "stats.csv").exists())


if __name__ == "__main__":
    unittest.main()
