#pragma once

#include <array>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>

#include "../core/card.hpp"
#include "../equity/equity_calculator.hpp"
#include "../game/game_engine.hpp"
#include "../game/game_state.hpp"
#include "cfr.hpp"
#include "info_set.hpp"
#include "strategy_store.hpp"

namespace solver {

// Run one CFR iteration rooted at the given state.
inline void solve_subgame_iteration(
    game::GameState state,
    std::array<std::optional<core::Hand>, game::max_players>& hole_cards,
    const BucketProvider& get_bucket,
    const SolverConfig& config,
    StrategyStore& store,
    std::mt19937_64& rng) {

    std::array<double, game::max_players> reach_probs;
    for (std::uint8_t i = 0; i < game::max_players; ++i) reach_probs[i] = 1.0;

    const abstraction::PruningConfig* pruning = config.prune_tree
        ? &config.pruning_config : nullptr;

    for (std::uint8_t p = 0; p < state.num_players; ++p) {
        ActionSequenceHash action_seq_hash;
        std::vector<game::ActionRecord> street_history;
        street_history.reserve(48);
        std::size_t street_hist_mark = 0;
        unsigned street_skip_pops = 0;
        cfr_traversal(state, hole_cards, action_seq_hash, street_history,
                      street_hist_mark, street_skip_pops,
                      reach_probs, p, get_bucket, config.action_config,
                      pruning, store, rng);
    }
}

inline void sample_missing_hole_cards(
    std::array<std::optional<core::Hand>, game::max_players>& hole_cards,
    std::uint8_t num_players,
    const game::GameState& state,
    std::mt19937_64& rng,
    const equity::Range* villain_range = nullptr) {

    equity::CardMask used = 0;
    for (std::uint8_t i = 0; i < num_players; ++i) {
        if (hole_cards[i]) {
            used |= equity::card_bit(hole_cards[i]->c1);
            used |= equity::card_bit(hole_cards[i]->c2);
        }
    }
    used |= equity::board_mask(state.board);

    for (std::uint8_t i = 0; i < num_players; ++i) {
        if (hole_cards[i]) continue;

        if (villain_range && villain_range->count() > 0) {
            core::Card c1, c2;
            if (equity::detail::sample_from_range(*villain_range, used, c1, c2, rng)) {
                hole_cards[i] = core::Hand{c1, c2};
                used |= equity::card_bit(c1);
                used |= equity::card_bit(c2);
                continue;
            }
        }

        core::Card avail[52];
        int na = 0;
        for (int c = 0; c < 52; ++c) {
            core::Card card = static_cast<core::Card>(c);
            if (!equity::is_dead(used, card))
                avail[na++] = card;
        }
        if (na < 2) return;
        std::uniform_int_distribution<int> pick_first(0, na - 1);
        int i1 = pick_first(rng);
        std::uniform_int_distribution<int> pick_second(0, na - 2);
        int i2 = pick_second(rng);
        if (i2 >= i1) ++i2;
        core::Card c1 = avail[i1];
        core::Card c2 = avail[i2];
        hole_cards[i] = core::Hand{c1, c2};
        used |= equity::card_bit(c1);
        used |= equity::card_bit(c2);
    }
}

} // namespace solver
