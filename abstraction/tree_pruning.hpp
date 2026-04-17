#pragma once

#include <cmath>
#include <cstdint>
#include <vector>

#include "../game/game_state.hpp"
#include "../game/game_engine.hpp"

namespace abstraction {

// ============================================================
//  Pruning configuration
// ============================================================

struct PruningConfig {
    // Cap on bet/raise actions per street (0 = no cap).
    // After this many aggressive actions, only fold, call,
    // and all-in are permitted.
    std::uint8_t max_raises_per_street{4};

    // Active players needed before multiway pruning kicks in.
    std::uint8_t multiway_threshold{3};

    // In multiway pots, remove bets/raises smaller than this
    // fraction of the pot.
    float min_multiway_bet_fraction{0.5f};

    // Maximum cold-raise level.  A player who has NOT yet acted
    // on this street can only re-raise over at most this many
    // prior aggressive actions.  E.g. 2 → cold call / cold
    // 3-bet allowed, cold 4-bet+ pruned.
    std::uint8_t max_cold_raise_level{2};

    // Minimum effective stack (in big blinds) to allow 4-bet+.
    // With shallower stacks the decision is essentially push/fold.
    float min_stack_bb_for_4bet{40.0f};
};

// ============================================================
//  Pruning context
// ============================================================
//
//  Tree traversal code should maintain this struct and pass it
//  into the pruning functions.  Approximate helpers are provided
//  below for ad-hoc use, but precise external tracking is
//  preferred.

struct PruningContext {
    std::uint8_t street_raise_count{0};
    bool player_acted_this_street{false};
    float effective_stack_bb{100.0f};
};

// ============================================================
//  Core pruning predicate
// ============================================================

inline bool should_prune(
        const game::Action& action,
        const game::GameState& state,
        const PruningContext& ctx,
        const PruningConfig& config) noexcept {
    // Never prune fold, check, or call.
    if (action.type == game::ActionType::Fold  ||
        action.type == game::ActionType::Check ||
        action.type == game::ActionType::Call)
        return false;

    // ---- Raise cap ----
    if (config.max_raises_per_street > 0 &&
        ctx.street_raise_count >= config.max_raises_per_street) {
        // Only all-in survives past the cap.
        return action.type != game::ActionType::AllIn;
    }

    // ---- Cold-action pruning ----
    if (!ctx.player_acted_this_street &&
        ctx.street_raise_count >= config.max_cold_raise_level) {
        if (action.type == game::ActionType::Bet ||
            action.type == game::ActionType::Raise)
            return true;
    }

    // ---- Stack-depth gating for 4-bet+ ----
    if (ctx.street_raise_count >= 3 &&
        ctx.effective_stack_bb < config.min_stack_bb_for_4bet) {
        if (action.type == game::ActionType::Bet ||
            action.type == game::ActionType::Raise)
            return true;
    }

    // ---- Multiway small-bet filter ----
    auto active = state.num_active();
    if (active >= config.multiway_threshold &&
        (action.type == game::ActionType::Bet ||
         action.type == game::ActionType::Raise)) {
        std::uint32_t pot = state.total_pot();
        std::uint32_t bet_size = action.amount;
        if (action.type == game::ActionType::Raise)
            bet_size = action.amount - state.highest_bet();

        float frac = (pot > 0)
            ? static_cast<float>(bet_size) / static_cast<float>(pot)
            : 0.0f;
        if (frac < config.min_multiway_bet_fraction)
            return true;
    }

    return false;
}

// ============================================================
//  Batch-filter a set of actions
// ============================================================

inline std::vector<game::Action> prune_actions(
        const std::vector<game::Action>& actions,
        const game::GameState& state,
        const PruningContext& ctx,
        const PruningConfig& config) {
    std::vector<game::Action> result;
    result.reserve(actions.size());

    for (const auto& a : actions) {
        if (!should_prune(a, state, ctx, config))
            result.push_back(a);
    }

    // Guarantee at least one action survives.
    if (result.empty() && !actions.empty())
        result.push_back(actions.front());

    return result;
}

// ============================================================
//  Approximate helpers — build PruningContext from GameState
// ============================================================
//
//  These scan the action history backwards.  They are
//  approximate because the history has no explicit street-
//  boundary markers.  For precise tracking during tree
//  traversal, maintain PruningContext externally.

inline std::uint8_t estimate_street_aggression(
        const std::vector<game::ActionRecord>& history) noexcept {
    std::uint8_t count = 0;
    for (auto it = history.rbegin(); it != history.rend(); ++it) {
        auto t = it->action.type;
        if (t == game::ActionType::Bet) return count + 1;
        if (t == game::ActionType::Raise ||
            t == game::ActionType::AllIn)
            ++count;
    }
    return count;
}

inline std::uint8_t estimate_street_aggression(
        const game::GameState& state) noexcept {
    return estimate_street_aggression(state.action_history);
}

inline float effective_stack_bb(
        const game::GameState& state) noexcept {
    if (state.blinds.big_blind == 0) return 1000.0f;
    return static_cast<float>(state.stacks[state.acting_player])
           / static_cast<float>(state.blinds.big_blind);
}

inline bool estimate_player_acted(
        const std::vector<game::ActionRecord>& history,
        std::uint8_t acting_player) noexcept {
    for (auto it = history.rbegin(); it != history.rend(); ++it) {
        if (it->player == acting_player) return true;
        if (it->action.type == game::ActionType::Bet) break;
    }
    return false;
}

inline bool estimate_player_acted(
        const game::GameState& state) noexcept {
    return estimate_player_acted(state.action_history,
                                 state.acting_player);
}

// Use `street_history` for aggression / acted-this-street estimates
// (solver maintains current-street-only history when state.action_history
// is not populated).
inline PruningContext make_pruning_context(
        const game::GameState& state,
        const std::vector<game::ActionRecord>& street_history) noexcept {
    return {
        estimate_street_aggression(street_history),
        estimate_player_acted(street_history, state.acting_player),
        effective_stack_bb(state)
    };
}

inline PruningContext make_pruning_context(
        const game::GameState& state) noexcept {
    return make_pruning_context(state, state.action_history);
}

} // namespace abstraction
