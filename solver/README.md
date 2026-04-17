# Solver Engine

External Sampling Monte Carlo CFR (ES-MCCFR) for abstracted poker games.

## Overview

- **Information sets**: Keyed by (player, hole-card bucket, board, action history). Each stores a regret vector and strategy sum; regret matching yields the current strategy, and the average strategy converges to a Nash equilibrium.
- **CFR iteration**: Traverse the tree by sampling opponent actions from current strategy and sampling chance (board) outcomes; at the current player’s nodes compute counterfactual values for each action and update regrets and strategy sum.
- **Strategy storage**: In-memory `StrategyStore` (hash map from info set key to `InfoSetData`). For very large games, consider disk-backed storage or compressed representations (see notes below).

## Files

| File | Purpose |
|------|--------|
| `payoff.hpp` | Terminal payoff: fold/side-pot payoff and showdown with hand evaluation. |
| `info_set.hpp` | Info set key hashing (player, bucket, street, board, action sequence). |
| `strategy_store.hpp` | Regret + strategy sum per info set; regret matching and average strategy. |
| `cfr.hpp` | ES-MCCFR: `cfr_traversal`, `cfr_iteration`; integrates action/card abstraction and pruning. |
| `solver.hpp` | Main `Solver` class: config, run iterations, bucket provider, warm start, subgame entry. |
| `subgame.hpp` | Subgame iteration from a given state; sample missing hole cards and run CFR from that root. |

## Usage

```cpp
#include "solver/solver.hpp"

solver::SolverConfig config;
config.max_iterations = 100000;
config.prune_tree = true;

solver::Solver solver(config);
solver.use_preflop_only();  // 169 preflop buckets

solver::SolverParams params;
params.num_players = 2;
params.starting_stacks = {20000, 20000};
params.blinds = game::Blinds{100, 200, 0};
params.dealer_position = 0;

solver.run_iterations(10000, params);

// Warm start: load a pre-solved blueprint (e.g. preflop)
// solver.load_blueprint(preflop_store);

// Subgame solving from a specific state
// solver.solve_subgame_from_state(state, 1000, rng);
```

## Warm starting

- Pre-solve a subtree (e.g. preflop) and store the resulting `StrategyStore`.
- Call `solver.load_blueprint(blueprint)` to copy regret/strategy for matching info set keys.
- Then run more iterations or use the solver for subgame solving; the blueprint acts as the default for those info sets.

## Subgame solving

- **Current behavior**: `solve_subgame_from_state(state, iterations, rng)` runs ES-MCCFR with the root set to `state`. Missing hole cards are sampled each iteration from the remaining deck. This refines the strategy for all info sets reachable from that state.
- **Full subgame solving** (Libratus/Pluribus style): Fix the blueprint for info sets outside the subgame; run CFR only on info sets inside the subgame and use the blueprint to compute reach probabilities at the boundary. This requires marking which info sets belong to the subgame and is a natural extension of the current entry point.

## Multiplayer (Pluribus-style)

Nash equilibria in multiplayer are not unique. A practical approach:

1. **Blueprint**: Run abstracted MCCFR with limited iterations (or treat opponents as a single “team” and use a modified MCCFR) to get a blueprint strategy.
2. **Real-time refinement**: When the user provides a concrete game state, run subgame solving from that state (as above) so the solution is tailored to the current situation.

For depth-limited solving with a learned value function at the leaves (as in Pluribus), you would add a value network and use it instead of full traversal to the terminal; that is outside the current implementation.

## Large games: storage and compression

- The in-memory `StrategyStore` can grow to tens of GB for large abstract games.
- **Disk-backed storage**: Implement a `StrategyStore` backend that loads/saves info set data by key (e.g. memory-mapped file, or key-value store) and only keeps a cache in RAM.
- **Compression**: Store regret/strategy vectors in a compressed form (e.g. sparse, quantized, or shared across similar info sets) and decompress when updating or querying.

## Build

From the project root, with include path `-I.`:

```bash
g++ -I. -std=c++17 solver/solver_test.cpp -o solver_test
./solver_test
```

No separate solver library is required; the solver is header-only and uses the existing `game/`, `abstraction/`, `core/`, and `equity/` code.
