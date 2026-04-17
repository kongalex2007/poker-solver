#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <random>
#include <utility>
#include <vector>

#include "../abstraction/action_abstraction.hpp"
#include "../abstraction/card_abstraction.hpp"
#include "../abstraction/tree_pruning.hpp"
#include "../core/card.hpp"
#include "../equity/equity_calculator.hpp"
#include "../equity/range.hpp"
#include "../game/action.hpp"
#include "../game/game_engine.hpp"
#include "../game/game_state.hpp"
#include "info_set.hpp"
#include "payoff.hpp"
#include "strategy_store.hpp"

namespace solver {

namespace detail {

// Sample index in [0, n) with probabilities probs[] (non-negative, sum ~ 1).
template <typename Rng>
inline std::size_t sample_discrete_probs(const double* probs, std::size_t n,
                                         Rng& rng) {
    std::uniform_real_distribution<double> uni(0.0, 1.0);
    double u = uni(rng);
    double acc = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        acc += probs[i];
        if (u < acc) return i;
    }
    return n > 0 ? n - 1 : 0;
}

} // namespace detail

// ============================================================
//  ES-MCCFR configuration
// ============================================================

struct SolverConfig {
    std::size_t max_iterations{1000000};
    bool prune_tree{true};
    abstraction::ActionAbstractionConfig action_config;
    abstraction::PruningConfig pruning_config;
};

// ============================================================
//  Bucket provider: (hole_cards, board) -> bucket
// ============================================================

using BucketProvider = std::function<std::uint32_t(
    core::Card c1, core::Card c2, const core::Board& board)>;

// Preflop-only: 169 buckets.
inline BucketProvider make_preflop_bucket_provider() {
    return [](core::Card c1, core::Card c2, const core::Board&) {
        return static_cast<std::uint32_t>(
            abstraction::preflop_hand_class(c1, c2));
    };
}

// Full card abstraction (preflop 169, postflop from CardAbstraction).
inline BucketProvider make_bucket_provider(
    const abstraction::CardAbstraction* card_abs) {
    return [card_abs](core::Card c1, core::Card c2, const core::Board& board) {
        if (board.count == 0)
            return static_cast<std::uint32_t>(
                abstraction::preflop_hand_class(c1, c2));
        if (card_abs && card_abs->is_built() && card_abs->board().count == board.count) {
            auto b = card_abs->bucket(c1, c2);
            if (b != abstraction::PostflopBuckets::INVALID)
                return static_cast<std::uint32_t>(b);
        }
        return static_cast<std::uint32_t>(
            abstraction::preflop_hand_class(c1, c2));
    };
}

// No bucketing: each hand (c1,c2) gets a unique bucket via combo index (0..1325).
inline BucketProvider make_no_bucket_provider() {
    return [](core::Card c1, core::Card c2, const core::Board&) {
        return static_cast<std::uint32_t>(equity::combo_index(c1, c2));
    };
}

// ============================================================
//  External Sampling MCCFR — single traversal
// ============================================================
//
//  One recursive traversal: sample chance and opponent actions,
//  at current player's nodes update regrets and strategy_sum.
//  Returns the value (expected payoff) for the current player
//  from this state under the sampled trajectory.

template <typename BucketFn>
double cfr_traversal(
    game::GameState state,
    std::array<std::optional<core::Hand>, game::max_players>& hole_cards,
    ActionSequenceHash& action_seq_hash,
    std::vector<game::ActionRecord>& street_history,
    std::size_t& street_hist_mark,
    unsigned& street_skip_pops,
    std::array<double, game::max_players> reach_probs,
    std::uint8_t current_player,
    const BucketFn& get_bucket,
    const abstraction::ActionAbstractionConfig& action_config,
    const abstraction::PruningConfig* pruning_config,
    StrategyStore& store,
    std::mt19937_64& rng) {

    using namespace game;

    // ---- Terminal: return payoff for current player ----
    if (state.is_terminal()) {
        auto payoffs = compute_terminal_payoffs(state, hole_cards);
        return payoffs[current_player];
    }

    // ---- Chance node: sample board cards ----
    if (state.needs_deal()) {
        int n = cards_to_deal(state);
        equity::CardMask dead = 0;
        for (std::uint8_t i = 0; i < state.num_players; ++i) {
            if (hole_cards[i]) {
                dead |= equity::card_bit(hole_cards[i]->c1);
                dead |= equity::card_bit(hole_cards[i]->c2);
            }
        }
        dead |= equity::board_mask(state.board);

        core::Card dealt[5];
        equity::detail::deal_remaining(dealt, n, dead, rng);

        state = deal_board_cards(state, dealt, n);
        const std::size_t old_sz = street_history.size();
        street_history.resize(street_hist_mark);
        street_skip_pops += static_cast<unsigned>(old_sz - street_hist_mark);
        street_hist_mark = street_history.size();
        return cfr_traversal(state, hole_cards, action_seq_hash, street_history,
                            street_hist_mark, street_skip_pops,
                            reach_probs, current_player, get_bucket,
                            action_config, pruning_config, store, rng);
    }

    // ---- Decision node ----
    std::uint8_t player = state.acting_player;
    auto legal = legal_actions(state);
    auto actions = abstract_actions(state, legal, action_config);

    if (actions.empty()) return 0.0;

    if (pruning_config) {
        auto ctx = abstraction::make_pruning_context(state, street_history);
        actions = abstraction::prune_actions(actions, state, ctx, *pruning_config);
        if (actions.empty()) return 0.0;
    }

    // Hole bucket for this player (for info set key)
    std::uint32_t hole_bucket = 0;
    if (hole_cards[player])
        hole_bucket = get_bucket(hole_cards[player]->c1,
                                hole_cards[player]->c2, state.board);

    InfoSetKey key = make_info_set_key(player, hole_bucket, state,
                                       action_seq_hash.hash);
    InfoSetData& data = store.get_or_create(key, actions.size());

    const std::size_t na = actions.size();
    constexpr std::size_t kInline = 64;
    double strat_inline[kInline];
    std::vector<double> strat_heap;
    double* strategy = strat_inline;
    if (na > kInline) {
        strat_heap.resize(na);
        strategy = strat_heap.data();
    }
    data.get_strategy_into(strategy, na);

    double value = 0.0;
    double av_inline[kInline];
    std::vector<double> av_heap;
    double* action_values = av_inline;
    if (na > kInline) {
        av_heap.resize(na);
        action_values = av_heap.data();
    }

    if (player == current_player) {
        // Counterfactual weight for the current information set:
        // probability that all *other* players reach this node.
        // This is also what the regret update uses.
        double opp_reach = 1.0;
        for (std::uint8_t i = 0; i < state.num_players; ++i)
            if (i != player) opp_reach *= reach_probs[i];

        // Traverse all actions; update regrets and strategy sum
        for (std::size_t a = 0; a < na; ++a) {
            GameState next = apply_action_no_history(state, actions[a]);
            action_seq_hash.push(static_cast<std::uint32_t>(a));
            street_history.push_back({player, actions[a]});

            double child_value = cfr_traversal(next, hole_cards,
                action_seq_hash, street_history, street_hist_mark, street_skip_pops,
                reach_probs, current_player,
                get_bucket, action_config, pruning_config, store, rng);

            action_values[a] = child_value;
            value += strategy[a] * child_value;
            // Weight average strategy by the probability of reaching
            // this info set under the sampled trajectory.
            data.strategy_sum[a] += opp_reach * strategy[a];

            if (street_skip_pops > 0)
                --street_skip_pops;
            else
                street_history.pop_back();
            action_seq_hash.pop();
        }

        // Regret update: counterfactual value for each action
        for (std::size_t a = 0; a < na; ++a) {
            double cf_regret = (opp_reach > 1e-12)
                ? (action_values[a] - value) * opp_reach
                : 0.0;
            data.regret[a] += cf_regret;
        }
    } else {
        // Sample one action from strategy
        std::size_t a = detail::sample_discrete_probs(strategy, na, rng);
        GameState next = apply_action_no_history(state, actions[a]);
        action_seq_hash.push(static_cast<std::uint32_t>(a));
        street_history.push_back({player, actions[a]});

        double new_reach = reach_probs[player] * strategy[a];
        if (new_reach < 1e-15) {
            street_history.pop_back();
            action_seq_hash.pop();
            return 0.0;
        }

        std::array<double, game::max_players> new_reach_probs = reach_probs;
        new_reach_probs[player] = new_reach;

        value = cfr_traversal(next, hole_cards, action_seq_hash, street_history,
                             street_hist_mark, street_skip_pops,
                             new_reach_probs, current_player, get_bucket,
                             action_config, pruning_config, store, rng);

        if (street_skip_pops > 0)
            --street_skip_pops;
        else
            street_history.pop_back();
        action_seq_hash.pop();
    }

    return value;
}

// ============================================================
//  Run one iteration: sample hole cards, then CFR for each player
// ============================================================

template <typename BucketFn>
void cfr_iteration(
    std::uint8_t num_players,
    const std::array<std::uint32_t, game::max_players>& starting_stacks,
    game::Blinds blinds,
    std::uint8_t dealer_position,
    const BucketFn& get_bucket,
    const SolverConfig& config,
    StrategyStore& store,
    std::mt19937_64& rng) {

    std::array<std::optional<core::Hand>, game::max_players> hole_cards;
    std::array<core::Card, 52> deck{};
    for (int c = 0; c < 52; ++c)
        deck[static_cast<std::size_t>(c)] = static_cast<core::Card>(c);

    const std::uint32_t need = 2u * static_cast<std::uint32_t>(num_players);
    if (need > 52) return;
    for (std::uint32_t i = 0; i < need; ++i) {
        std::uniform_int_distribution<std::uint32_t> pick(i, 51);
        std::uint32_t j = pick(rng);
        std::swap(deck[i], deck[j]);
    }
    for (std::uint8_t i = 0; i < num_players; ++i) {
        std::uint32_t base = 2u * static_cast<std::uint32_t>(i);
        hole_cards[i] = core::Hand{deck[base], deck[base + 1]};
    }

    game::GameState state = game::deal_new_hand(
        num_players, starting_stacks, blinds, dealer_position);

    std::array<double, game::max_players> reach_probs;
    for (std::uint8_t i = 0; i < num_players; ++i) reach_probs[i] = 1.0;

    const abstraction::PruningConfig* pruning = config.prune_tree
        ? &config.pruning_config : nullptr;

    for (std::uint8_t p = 0; p < num_players; ++p) {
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

} // namespace solver
