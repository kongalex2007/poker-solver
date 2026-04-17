#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "../game/game_state.hpp"
#include "../game/game_engine.hpp"

namespace abstraction {

// ============================================================
//  Configuration
// ============================================================
//
//  Bet/raise sizes are expressed as fractions of the pot.
//  For raises the "pot" used is pot-after-call, matching the
//  standard poker definition of a "pot-sized raise".

struct ActionAbstractionConfig {
    std::vector<float> preflop_sizes{0.5f, 0.75f, 1.0f};
    std::vector<float> flop_sizes   {0.33f, 0.5f, 0.75f, 1.0f};
    std::vector<float> turn_sizes   {0.5f, 0.75f, 1.0f};
    std::vector<float> river_sizes  {0.5f, 0.75f, 1.0f, 1.5f};

    bool include_all_in{true};
    bool force_min_raise{false};

    /** When true, card abstraction is applied (e.g. when mapping hands to buckets).
        When false, use raw/unabstracted cards. */
    bool use_card_abstraction{false};
};

inline const std::vector<float>& sizes_for_street(
        game::Street street,
        const ActionAbstractionConfig& config) noexcept {
    switch (street) {
        case game::Street::Preflop: return config.preflop_sizes;
        case game::Street::Flop:    return config.flop_sizes;
        case game::Street::Turn:    return config.turn_sizes;
        default:                    return config.river_sizes;
    }
}

// ============================================================
//  Generate the abstract action set for a decision node
// ============================================================

inline std::vector<game::Action> abstract_actions(
        const game::GameState& state,
        const game::LegalActions& legal,
        const ActionAbstractionConfig& config) {
    std::vector<game::Action> actions;

    if (legal.can_fold)
        actions.push_back({game::ActionType::Fold, 0});
    if (legal.can_check)
        actions.push_back({game::ActionType::Check, 0});
    if (legal.can_call)
        actions.push_back({game::ActionType::Call, legal.call_amount});

    const auto& sizes = sizes_for_street(state.street, config);
    std::uint32_t pot     = state.total_pot();
    std::uint32_t stack   = state.stacks[state.acting_player];
    std::uint32_t my_bet  = state.current_bet[state.acting_player];
    std::uint32_t highest = state.highest_bet();

    // Helper: insert into `amounts` only if not already present.
    std::vector<std::uint32_t> amounts;
    auto add_unique = [&](std::uint32_t a) {
        for (auto x : amounts)
            if (x == a) return;
        amounts.push_back(a);
    };

    // ---- Opening bet (no prior wager this street) ----
    if (legal.can_bet) {
        if (config.force_min_raise)
            add_unique(legal.min_bet);

        for (float frac : sizes) {
            auto raw = static_cast<std::uint32_t>(
                std::round(static_cast<float>(pot) * frac));
            add_unique(std::clamp(raw, legal.min_bet, legal.max_bet));
        }

        std::sort(amounts.begin(), amounts.end());
        for (auto amount : amounts) {
            std::uint32_t chips = amount - my_bet;
            if (chips >= stack) continue;   // covered by all-in
            actions.push_back({game::ActionType::Bet, amount});
        }
        amounts.clear();
    }

    // ---- Raise (facing an existing wager) ----
    if (legal.can_raise) {
        std::uint32_t call_amount = highest - my_bet;
        std::uint32_t pot_after_call = pot + call_amount;

        if (config.force_min_raise)
            add_unique(legal.min_raise);

        for (float frac : sizes) {
            auto raise_size = static_cast<std::uint32_t>(
                std::round(static_cast<float>(pot_after_call) * frac));
            auto raise_to = highest + raise_size;
            add_unique(std::clamp(raise_to,
                                  legal.min_raise, legal.max_raise));
        }

        std::sort(amounts.begin(), amounts.end());
        for (auto raise_to : amounts) {
            std::uint32_t chips = raise_to - my_bet;
            if (chips >= stack) continue;   // covered by all-in
            actions.push_back({game::ActionType::Raise, raise_to});
        }
        amounts.clear();
    }

    // ---- All-in ----
    if (legal.can_all_in && config.include_all_in)
        actions.push_back({game::ActionType::AllIn, legal.all_in_amount});

    return actions;
}

// ============================================================
//  Map a concrete action to the nearest abstract action
// ============================================================
//
//  Useful when an opponent takes a bet size outside our
//  abstraction — we need to map it to the closest node in
//  the abstract game tree.

inline game::Action nearest_abstract_action(
        const game::Action& concrete,
        const std::vector<game::Action>& abstract_set) {
    if (abstract_set.empty()) return concrete;

    // Exact match.
    for (const auto& a : abstract_set)
        if (a.type == concrete.type && a.amount == concrete.amount)
            return a;

    // For sizing actions, find the closest amount among compatible types.
    if (concrete.type == game::ActionType::Bet ||
        concrete.type == game::ActionType::Raise ||
        concrete.type == game::ActionType::AllIn) {
        game::Action best   = abstract_set.front();
        std::uint32_t best_d = std::numeric_limits<std::uint32_t>::max();

        for (const auto& a : abstract_set) {
            bool compatible =
                a.type == concrete.type ||
                a.type == game::ActionType::AllIn ||
                a.type == game::ActionType::Raise ||
                a.type == game::ActionType::Bet;
            if (!compatible) continue;

            std::uint32_t d = (a.amount > concrete.amount)
                ? a.amount - concrete.amount
                : concrete.amount - a.amount;
            if (d < best_d) { best_d = d; best = a; }
        }
        return best;
    }

    // Non-sizing (fold / check / call): return matching type if present.
    for (const auto& a : abstract_set)
        if (a.type == concrete.type) return a;

    return abstract_set.front();
}

} // namespace abstraction
