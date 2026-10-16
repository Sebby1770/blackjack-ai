#!/usr/bin/env python3
"""Run multi-seed Blackjack AI benchmarks and publish auditable artifacts.

The script deliberately treats variation between independently trained policies
as the primary unit of uncertainty. It does not turn a large number of hands
from one training seed into an overconfident product claim.

Schema version 2 (engine 2.0.0) adds money-at-risk summaries (return on total
wager, share of rounds wagered, average total stake) and the engine's own
within-seed standard error, and refuses any run whose reported rules differ
from the rules requested.
"""

from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import math
import os
import platform
import statistics
import subprocess
import sys
from pathlib import Path
from typing import Any


T975 = {
    1: 12.706,
    2: 4.303,
    3: 3.182,
    4: 2.776,
    5: 2.571,
    6: 2.447,
    7: 2.365,
    8: 2.306,
    9: 2.262,
    10: 2.228,
    11: 2.201,
    12: 2.179,
    13: 2.160,
    14: 2.145,
    15: 2.131,
    16: 2.120,
    17: 2.110,
    18: 2.101,
    19: 2.093,
    20: 2.086,
    21: 2.080,
    22: 2.074,
    23: 2.069,
    24: 2.064,
    25: 2.060,
    26: 2.056,
    27: 2.052,
    28: 2.048,
    29: 2.045,
    30: 2.042,
}


def positive_int(value: str) -> int:
    parsed = int(value)
    if parsed <= 0:
        raise argparse.ArgumentTypeError("must be greater than zero")
    return parsed


def finite_float(value: str) -> float:
    parsed = float(value)
    if not math.isfinite(parsed):
        raise argparse.ArgumentTypeError("must be finite")
    return parsed


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Run compare across independent training seeds and emit JSON artifacts."
    )
    parser.add_argument("--binary", type=Path, default=Path("build/blackjack"))
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--episodes", type=positive_int, default=500_000)
    parser.add_argument("--hands", type=positive_int, default=1_000_000)
    parser.add_argument("--runs", type=positive_int, default=10)
    parser.add_argument("--seed", type=int, default=2024, help="first training seed")
    parser.add_argument("--decks", type=positive_int, default=6)
    parser.add_argument("--h17", action="store_true")
    parser.add_argument("--payout", type=finite_float, default=1.5)
    parser.add_argument("--penetration", type=finite_float, default=0.20)
    parser.add_argument("--no-double", action="store_true")
    parser.add_argument("--no-surrender", action="store_true")
    parser.add_argument("--no-insurance", action="store_true")
    parser.add_argument("--no-split", action="store_true")
    parser.add_argument("--no-das", action="store_true")
    parser.add_argument("--max-split-hands", type=positive_int, default=4)
    parser.add_argument("--resplit-aces", action="store_true")
    parser.add_argument("--hit-split-aces", action="store_true")
    parser.add_argument(
        "--enhc", action="store_true", help="European no-hole-card dealing (all bets lose)"
    )
    parser.add_argument(
        "--obo", action="store_true", help="ENHC, original bets only (implies --enhc)"
    )
    return parser.parse_args()


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def atomic_json(path: Path, value: Any) -> None:
    temporary = path.with_suffix(path.suffix + ".tmp")
    with temporary.open("w", encoding="utf-8", newline="\n") as handle:
        json.dump(value, handle, indent=2, sort_keys=True, allow_nan=False)
        handle.write("\n")
    os.replace(temporary, path)


def git_commit(repo: Path) -> str | None:
    result = subprocess.run(
        ["git", "-C", str(repo), "rev-parse", "HEAD"],
        text=True,
        capture_output=True,
        check=False,
    )
    return result.stdout.strip() if result.returncode == 0 else None


def t_critical(sample_count: int) -> float:
    degrees = sample_count - 1
    if degrees <= 0:
        raise ValueError("a confidence interval needs at least two runs")
    return T975.get(degrees, 1.96)


def summarise(values: list[float]) -> dict[str, float | int | None]:
    if not values or any(not math.isfinite(value) for value in values):
        raise ValueError("summary values must be finite and non-empty")
    mean = statistics.fmean(values)
    if len(values) == 1:
        return {
            "runs": 1,
            "mean": mean,
            "betweenSeedStddev": None,
            "standardError": None,
            "ci95Low": None,
            "ci95High": None,
        }
    stddev = statistics.stdev(values)
    stderr = stddev / math.sqrt(len(values))
    margin = t_critical(len(values)) * stderr
    return {
        "runs": len(values),
        "mean": mean,
        "betweenSeedStddev": stddev,
        "standardError": stderr,
        "ci95Low": mean - margin,
        "ci95High": mean + margin,
    }


def rule_flags(args: argparse.Namespace) -> list[str]:
    flags = [
        "--decks",
        str(args.decks),
        "--payout",
        str(args.payout),
        "--penetration",
        str(args.penetration),
        "--max-split-hands",
        str(args.max_split_hands),
    ]
    for enabled, flag in (
        (args.h17, "--h17"),
        (args.no_double, "--no-double"),
        (args.no_surrender, "--no-surrender"),
        (args.no_insurance, "--no-insurance"),
        (args.no_split, "--no-split"),
        (args.no_das, "--no-das"),
        (args.resplit_aces, "--resplit-aces"),
        (args.hit_split_aces, "--hit-split-aces"),
        (args.enhc and not args.obo, "--enhc"),
        (args.obo, "--enhc-obo"),
    ):
        if enabled:
            flags.append(flag)
    return flags


SCHEMA_VERSION = 2

# Per-agent fields every compare result must carry as finite numbers.
REQUIRED_NUMBERS = (
    "edge_per_hand",
    "edge_stderr",
    "win_rate",
    "avg_bet",
    "return_per_wagered_round",
    "return_on_wager",
    "avg_total_stake",
)


def requested_rules(args: argparse.Namespace) -> dict[str, Any]:
    """The rules object the engine must echo back (rulesToJson's keys)."""
    enhc = args.enhc or args.obo
    return {
        "decks": args.decks,
        "dealerHitsSoft17": args.h17,
        "blackjackPayout": args.payout,
        "penetration": args.penetration,
        "allowDouble": not args.no_double,
        "allowSurrender": not args.no_surrender,
        "allowInsurance": not args.no_insurance,
        "allowSplit": not args.no_split,
        "doubleAfterSplit": not args.no_das,
        "maxSplitHands": args.max_split_hands,
        "resplitAces": args.resplit_aces,
        "hitSplitAces": args.hit_split_aces,
        "holeCardRule": "european-no-hole-card" if enhc else "us-peek",
        "dealerBlackjackRule": (
            ("original-bets-only" if args.obo else "all-bets-lose") if enhc else None
        ),
    }


def display_path(path: Path, repo: Path) -> str:
    """Repo-relative path when inside the checkout, else just the file name.

    Manifests are published, so they never record a home directory.
    """
    try:
        return path.relative_to(repo).as_posix()
    except ValueError:
        return path.name


def validate_payload(
    payload: Any,
    expected_seed: int,
    expected_hands: int,
    expected_rules: dict[str, Any],
) -> dict[str, Any]:
    if not isinstance(payload, dict) or payload.get("command") != "compare":
        raise ValueError("binary did not return a compare JSON object")
    if payload.get("rules") != expected_rules:
        raise ValueError(
            "binary reported different rules than requested "
            f"(requested {expected_rules}, engine reported {payload.get('rules')})"
        )
    if payload.get("seed") != expected_seed:
        raise ValueError("binary returned a different seed than requested")
    if payload.get("hands") != expected_hands:
        raise ValueError("binary evaluated a different number of hands than requested")
    agents = payload.get("agents")
    if not isinstance(agents, list) or not agents:
        raise ValueError("compare JSON has no agent results")
    for row in agents:
        if not isinstance(row, dict) or not isinstance(row.get("agent"), str):
            raise ValueError("invalid agent result")
        for field in REQUIRED_NUMBERS:
            value = row.get(field)
            if (
                isinstance(value, bool)
                or not isinstance(value, (int, float))
                or not math.isfinite(value)
            ):
                raise ValueError(f"{row.get('agent', '?')} has invalid {field}")
        for field in ("hands", "rounds_wagered"):
            if not isinstance(row.get(field), int) or row[field] < 0:
                raise ValueError(f"{row.get('agent', '?')} has invalid {field}")
        if row["hands"] != expected_hands or row["rounds_wagered"] > row["hands"]:
            raise ValueError(f"{row['agent']} reports inconsistent round counts")
    return payload


def summarise_agent(name: str, rows: list[dict[str, Any]]) -> dict[str, Any]:
    """Between-seed summaries for one agent, plus the mean within-seed SE."""

    def column(field: str) -> list[float]:
        return [float(row[field]) for row in rows]

    return {
        "agent": name,
        "edgePerObservedRound": summarise(column("edge_per_hand")),
        "meanWithinSeedEdgeStderr": statistics.fmean(column("edge_stderr")),
        "returnPerWageredRound": summarise(column("return_per_wagered_round")),
        "returnOnWager": summarise(column("return_on_wager")),
        "roundsWageredShare": summarise(
            [row["rounds_wagered"] / row["hands"] for row in rows]
        ),
        "averageTotalStake": summarise(column("avg_total_stake")),
        "winRate": summarise(column("win_rate")),
        "averageOpeningBet": summarise(column("avg_bet")),
    }


def main() -> int:
    args = parse_args()
    binary = args.binary.resolve()
    if not binary.is_file() or not os.access(binary, os.X_OK):
        raise SystemExit(f"benchmark binary is not executable: {binary}")
    if args.payout <= 0:
        raise SystemExit("--payout must be greater than zero")
    if not 0 <= args.penetration < 1:
        raise SystemExit("--penetration must be in [0, 1)")

    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    repo = Path(__file__).resolve().parents[1]
    rules = requested_rules(args)
    binary_label = display_path(binary, repo)
    runs: list[dict[str, Any]] = []
    commands: list[list[str]] = []

    for offset in range(args.runs):
        seed = args.seed + offset
        command = [
            str(binary),
            "compare",
            "--episodes",
            str(args.episodes),
            "--hands",
            str(args.hands),
            "--seed",
            str(seed),
            "--json",
            "--no-persist",
            *rule_flags(args),
        ]
        commands.append([binary_label, *command[1:]])
        print(f"[{offset + 1}/{args.runs}] seed {seed}", file=sys.stderr)
        completed = subprocess.run(command, text=True, capture_output=True, check=False)
        if completed.returncode != 0:
            raise SystemExit(
                f"benchmark failed for seed {seed} (exit {completed.returncode}):\n"
                f"{completed.stderr.strip()}"
            )
        try:
            payload = json.loads(completed.stdout)
        except json.JSONDecodeError as error:
            raise SystemExit(f"invalid JSON for seed {seed}: {error}") from error
        try:
            runs.append(validate_payload(payload, seed, args.hands, rules))
        except ValueError as error:
            raise SystemExit(f"seed {seed}: {error}") from error

    names = [row["agent"] for row in runs[0]["agents"]]
    for payload in runs[1:]:
        if [row["agent"] for row in payload["agents"]] != names:
            raise SystemExit("agent list changed between runs")

    summaries = []
    for name in names:
        rows = [next(row for row in payload["agents"] if row["agent"] == name) for payload in runs]
        summaries.append(summarise_agent(name, rows))
    generated = dt.datetime.now(dt.timezone.utc).replace(microsecond=0).isoformat()
    raw_path = out / "raw-runs.json"
    summary_path = out / "summary.json"
    manifest_path = out / "manifest.json"

    atomic_json(raw_path, {"schemaVersion": SCHEMA_VERSION, "runs": runs})
    atomic_json(
        summary_path,
        {
            "schemaVersion": SCHEMA_VERSION,
            "generatedAt": generated,
            "engineVersion": runs[0].get("version"),
            "trainingSeeds": [args.seed + offset for offset in range(args.runs)],
            "episodesPerAgent": args.episodes,
            "evaluationRoundsPerAgent": args.hands,
            "rules": rules,
            "uncertainty": (
                "Student-t interval across independent training seeds; "
                "meanWithinSeedEdgeStderr is the engine's cluster-robust SE "
                "from independent evaluation batches, averaged over seeds"
            ),
            "agents": summaries,
            "limitations": [
                "Between-seed intervals cover training variation; the within-seed "
                "SE covers only the evaluation shoes.",
                "returnOnWager divides by everything staked (doubles, splits, "
                "insurance); edgePerObservedRound divides by rounds observed, "
                "including rounds the counter sat out.",
                "A positive simulated mean is not a guarantee of real-world profit.",
                "Counting results depend on the observer and sit-out model.",
            ],
        },
    )
    atomic_json(
        manifest_path,
        {
            "schemaVersion": SCHEMA_VERSION,
            "generatedAt": generated,
            "gitCommit": git_commit(repo),
            "engineVersion": runs[0].get("version"),
            "binary": {"path": binary_label, "sha256": sha256(binary)},
            "platform": {
                "system": platform.system(),
                "release": platform.release(),
                "machine": platform.machine(),
                "python": platform.python_version(),
            },
            "configuration": {
                "runs": args.runs,
                "episodes": args.episodes,
                "hands": args.hands,
                "rules": rules,
            },
            "commands": commands,
        },
    )

    checksum_path = out / "SHA256SUMS"
    with checksum_path.open("w", encoding="utf-8", newline="\n") as handle:
        for path in (manifest_path, raw_path, summary_path):
            handle.write(f"{sha256(path)}  {path.name}\n")

    print(f"wrote benchmark artifacts to {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

