# Contributing

Thanks for helping improve blackjack-ai. Contributions should keep the project
reproducible, honest about statistical uncertainty, and suitable for education
and research rather than promises of gambling income.

## Development setup

The supported CMake workflow requires a C++17 compiler and CMake 3.16 or newer:

```sh
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Release \
  -DBLACKJACK_WARNINGS_AS_ERRORS=ON \
  -DBLACKJACK_SQLITE=AUTO
cmake --build build --parallel
ctest --test-dir build --output-on-failure --timeout 120
```

`BLACKJACK_SQLITE` accepts `AUTO`, `ON`, or `OFF`. Use `ON` when testing SQLite
persistence so configuration fails instead of silently falling back to CSV.

Run the sanitizer build for changes to simulation, learning, parsing, or
persistence code:

```sh
cmake -S . -B build-sanitized \
  -DCMAKE_BUILD_TYPE=Debug \
  -DBLACKJACK_ENABLE_SANITIZERS=ON \
  -DBLACKJACK_WARNINGS_AS_ERRORS=ON \
  -DBLACKJACK_SQLITE=OFF
cmake --build build-sanitized --parallel
ctest --test-dir build-sanitized --output-on-failure --timeout 120
```

The convenience Makefile is also maintained:

```sh
make --jobs 2 WERROR=1 SQLITE=auto
make test WERROR=1 SQLITE=auto
```

For CLI, JSON or benchmark changes, also run the smoke script (it works in
`<outdir>`, so nothing lands in the checkout) and the Python tests:

```sh
bash scripts/smoke.sh build/blackjack /tmp/bj-smoke
python3 -I -m unittest discover -s tests -p 'test_*.py' -v
```

A new command-line flag must be registered in its command's `CommandSpec` in
`src/main.cpp`; unregistered flags are rejected. Add a smoke check for it.

For web-engine changes, run:

```sh
node --check docs/engine.js
node --check docs/app.js
node --test tests/web_engine.test.js tests/web_app.test.js
# compare the browser charts and index table with a built C++ binary:
BLACKJACK_BIN=build/blackjack node --test tests/web_engine.test.js
```

## Pull requests

Keep each pull request focused. Explain the user-visible effect, add or update
tests for changed behaviour, and include the commands used to verify it. Do not
commit generated build trees, local databases, statistics CSVs, policy files,
or credentials.

Changes that alter blackjack rules or strategy should identify the rule set,
including deck count, S17/H17, payout, doubling, surrender, insurance, and
penetration assumptions. Preserve deterministic seeds in regression tests.

## Benchmark and performance claims

Any claimed edge, win rate, agreement rate, or performance improvement must be
reproducible. Include:

- the exact commit and command;
- all rule and agent parameters;
- random seed, training episodes, and evaluation-hand count;
- raw machine-readable output; and
- uncertainty (for example, standard error or a confidence interval); the
  engine's `edge_stderr` / `return_on_wager_stderr` come from independent
  10,000-round batches, so quote them with `batches`; and
- for anything that bets variably or sits out, both the return per observed
  round and the return on total wager.

Do not describe a noisy backtest as guaranteed profit. Casino rules, conditions,
legal requirements, and countermeasures vary, and a simulation is not evidence
of future earnings.

## Licensing

By submitting a contribution, you represent that you have the right to license
it and agree that it will be distributed under the repository's MIT License.
