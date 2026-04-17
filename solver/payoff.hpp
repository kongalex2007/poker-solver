#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "../core/card.hpp"
#include "../core/hand_evaluator.hpp"
#include "../equity/equity_calculator.hpp"
#include "../game/game_state.hpp"
#include "../game/game_engine.hpp"

namespace solver {

// ============================================================
//  Terminal payoff computation
// ============================================================
//
//  For a terminal game state (hand_over), compute each player's
//  payoff (chip gain). Zero-sum: sum of payoffs = 0.
//
//  - If only one player is active (others folded): that player
//    wins the entire pot; others get -total_contributed[i].
//  - If showdown: use side pots and hand ranks to distribute.
//    hole_cards[i] must be set for every active player.
//  - If board is not yet 5 cards at showdown, caller must ensure
//    it is (e.g. run-out for all-in before river).

inline std::array<double, game::max_players> compute_terminal_payoffs(
    const game::GameState& state,
    const std::array<std::optional<core::Hand>, game::max_players>& hole_cards) {

    std::array<double, game::max_players> payoffs{};
    if (!state.is_terminal()) return payoffs;

    const std::uint8_t n = state.num_players;
    std::uint32_t total_pot = state.pot;
    for (std::uint8_t i = 0; i < n; ++i)
        total_pot += state.current_bet[i];

    auto num_active = state.num_active();
    if (num_active == 0) return payoffs;

    if (num_active == 1) {
        // All but one folded — winner takes all
        for (std::uint8_t i = 0; i < n; ++i) {
            if (state.active[i]) {
                payoffs[i] = static_cast<double>(total_pot)
                    - static_cast<double>(state.total_contributed[i]);
            } else {
                payoffs[i] = -static_cast<double>(state.total_contributed[i]);
            }
        }
        return payoffs;
    }

    // Showdown: distribute via side pots (need full 5-card board)
    if (state.board.count != 5) {
        // Cannot evaluate; return zero payoffs (caller should run out board)
        return payoffs;
    }

    auto side_pots = game::build_side_pots(state);
    std::array<std::uint32_t, game::max_players> winnings{};

    const core::Card* board5 = state.board.cards.data();

    for (const auto& sp : side_pots) {
        if (sp.amount == 0) continue;

        core::HandRank best_rank = 0;
        std::vector<std::uint8_t> winners;
        for (std::uint8_t i = 0; i < n; ++i) {
            if (!sp.eligible[i] || !hole_cards[i]) continue;
            core::HandRank r = equity::detail::eval7(
                hole_cards[i]->c1, hole_cards[i]->c2, board5);
            if (r > best_rank) {
                best_rank = r;
                winners.clear();
                winners.push_back(i);
            } else if (r == best_rank) {
                winners.push_back(i);
            }
        }

        if (winners.empty()) continue;
        std::uint32_t per_winner = sp.amount / static_cast<std::uint32_t>(winners.size());
        std::uint32_t remainder = sp.amount % static_cast<std::uint32_t>(winners.size());
        for (std::size_t k = 0; k < winners.size(); ++k) {
            std::uint32_t add = per_winner + (k < remainder ? 1u : 0u);
            winnings[winners[k]] += add;
        }
    }

    for (std::uint8_t i = 0; i < n; ++i)
        payoffs[i] = static_cast<double>(winnings[i])
            - static_cast<double>(state.total_contributed[i]);

    return payoffs;
}

} // namespace solver
