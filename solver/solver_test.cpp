// Minimal test: compile and run a few solver iterations.
#include "solver/solver.hpp"
#include <cstdio>
#include <cstdint>

int main() {
    solver::SolverConfig config;
    config.max_iterations = 100;
    config.prune_tree = true;

    solver::Solver solver(config);
    solver.use_preflop_only();

    solver::SolverParams params;
    params.num_players = 2;
    params.starting_stacks = {20000, 20000};
    params.blinds = game::Blinds{100, 200, 0};
    params.dealer_position = 0;

    solver.run_iterations(50, params);

    std::printf("Info sets in store: %zu\n",
                static_cast<std::size_t>(solver.num_info_sets()));
    return 0;
}
