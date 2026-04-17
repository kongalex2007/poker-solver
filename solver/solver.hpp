#pragma once

#include <cstdint>
#include <functional>
#include <random>
#include <vector>

#include "../game/game_state.hpp"
#include "cfr.hpp"
#include "subgame.hpp"
#include "strategy_store.hpp"

namespace solver {

// ============================================================
//  Solver — blueprint training and subgame entry points
// ============================================================
//
//  - Run many CFR iterations to build a blueprint strategy.
//  - Warm start: load pre-solved strategies (e.g. preflop) and
//    continue training or use as default policy.
//  - Subgame solving: given a specific game state (e.g. user input),
//    solve only the subtree from that point using the blueprint as
//    the fixed strategy for the rest of the tree (unsafe/reach
//    subgame solving), or use as prior for refinement.

struct SolverParams {
    std::uint8_t num_players{2};
    std::array<std::uint32_t, game::max_players> starting_stacks{};
    game::Blinds blinds{100, 200, 0};
    std::uint8_t dealer_position{0};
};

class Solver {
public:
    explicit Solver(SolverConfig config = {})
        : config_(std::move(config)) {}

    SolverConfig& config() noexcept { return config_; }
    const SolverConfig& config() const noexcept { return config_; }

    StrategyStore& store() noexcept { return store_; }
    const StrategyStore& store() const noexcept { return store_; }

    // Use preflop buckets only (169 classes). No postflop card abstraction.
    void use_preflop_only() {
        bucket_fn_ = make_preflop_bucket_provider();
    }

    // No bucketing: each hand is its own info set (1326 preflop, more postflop).
    void use_no_bucketing() {
        bucket_fn_ = make_no_bucket_provider();
    }

    // Use full card abstraction for postflop (caller keeps CardAbstraction alive).
    void use_card_abstraction(const abstraction::CardAbstraction* card_abs) {
        bucket_fn_ = make_bucket_provider(card_abs);
    }

    // Custom bucket provider (e.g. for subgame-specific abstraction).
    void set_bucket_provider(BucketProvider fn) {
        bucket_fn_ = std::move(fn);
    }

    // Run N iterations of ES-MCCFR. Uses internal RNG.
    void run_iterations(std::size_t n, const SolverParams& params) {
        if (!bucket_fn_) use_preflop_only();

        std::mt19937_64 rng{std::random_device{}()};
        for (std::size_t i = 0; i < n; ++i) {
            cfr_iteration(params.num_players, params.starting_stacks,
                          params.blinds, params.dealer_position,
                          bucket_fn_, config_, store_, rng);
        }
    }

    // Run one iteration with external RNG (for parallelism: each thread
    // has its own RNG and shared store with locking, or use copy-on-write
    // and merge regrets periodically).
    void run_one_iteration(const SolverParams& params, std::mt19937_64& rng) {
        if (!bucket_fn_) use_preflop_only();
        cfr_iteration(params.num_players, params.starting_stacks,
                      params.blinds, params.dealer_position,
                      bucket_fn_, config_, store_, rng);
    }

    // Warm start: load strategy from another store (e.g. preflop-only
    // pre-solved). Copies regret and strategy_sum for matching keys;
    // does not clear existing data, so you can merge or replace.
    void load_blueprint(const StrategyStore& blueprint) {
        for (const auto& [key, data] : blueprint.data()) {
            auto& mine = store_.get_or_create(key, data.num_actions());
            if (mine.num_actions() == data.num_actions()) {
                mine.regret = data.regret;
                mine.strategy_sum = data.strategy_sum;
            }
        }
    }

    // Subgame solving: run iterations rooted at the given state.
    // Missing hole cards are sampled each iteration. Refines strategy
    // for info sets reachable from this state.
    void solve_subgame_from_state(
        const game::GameState& state,
        std::size_t iterations,
        std::mt19937_64& rng,
        const equity::Range* villain_range = nullptr) {

        if (!bucket_fn_) use_preflop_only();

        std::array<std::optional<core::Hand>, game::max_players> base_hole_cards;
        for (std::uint8_t i = 0; i < state.num_players; ++i)
            base_hole_cards[i] = state.hole_cards[i];

        for (std::size_t i = 0; i < iterations; ++i) {
            game::GameState s = state;
            // Re-sample unknown hole cards each iteration.
            auto hole_cards = base_hole_cards;
            sample_missing_hole_cards(hole_cards, state.num_players, s, rng,
                                       villain_range);
            solve_subgame_iteration(s, hole_cards, bucket_fn_, config_,
                                    store_, rng);
        }
    }

    std::size_t num_info_sets() const noexcept { return store_.size(); }

private:
    SolverConfig config_;
    StrategyStore store_;
    BucketProvider bucket_fn_;
};

} // namespace solver
