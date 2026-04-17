#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

#include "../abstraction/action_abstraction.hpp"
#include "../abstraction/tree_pruning.hpp"
#include "../core/card.hpp"
#include "../equity/equity_calculator.hpp"
#include "../game/action.hpp"
#include "../game/game_engine.hpp"
#include "../game/game_state.hpp"
#include "cfr.hpp"
#include "info_set.hpp"
#include "payoff.hpp"
#include "strategy_store.hpp"
#include "subgame.hpp"

namespace solver {

// ============================================================
//  Root recommendation: actions, strategy, and EV per action
// ============================================================

struct RootRecommendation {
    std::vector<game::Action> actions;
    std::vector<double> strategy;    // probability per action (from blueprint/store)
    std::vector<double> action_evs;  // EV for hero for each action
};

// ============================================================
//  Read-only traversal that returns root action values
//  Uses strategy from store (or uniform if store is null); does not update store.
// ============================================================

template <typename BucketFn>
double query_traversal(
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
    const StrategyStore* store,
    std::mt19937_64& rng,
    bool at_root,
    RootRecommendation* out_root) {

    using namespace game;

    if (state.is_terminal()) {
        auto payoffs = compute_terminal_payoffs(state, hole_cards);
        return payoffs[current_player];
    }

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
        return query_traversal(state, hole_cards, action_seq_hash, street_history,
                              street_hist_mark, street_skip_pops,
                              reach_probs, current_player, get_bucket,
                              action_config, pruning_config, store, rng,
                              at_root, out_root);
    }

    std::uint8_t player = state.acting_player;
    auto legal = legal_actions(state);
    auto actions = abstract_actions(state, legal, action_config);

    if (actions.empty()) return 0.0;

    if (pruning_config) {
        auto ctx = abstraction::make_pruning_context(state, street_history);
        actions = abstraction::prune_actions(actions, state, ctx, *pruning_config);
        if (actions.empty()) return 0.0;
    }

    std::uint32_t hole_bucket = 0;
    if (hole_cards[player])
        hole_bucket = get_bucket(hole_cards[player]->c1,
                                hole_cards[player]->c2, state.board);

    InfoSetKey key = make_info_set_key(player, hole_bucket, state,
                                       action_seq_hash.hash);

    const std::size_t na = actions.size();
    constexpr std::size_t kInline = 64;
    double strat_inline[kInline];
    std::vector<double> strat_heap;
    double* strategy = strat_inline;
    if (na > kInline) {
        strat_heap.resize(na);
        strategy = strat_heap.data();
    }

    if (store) {
        const InfoSetData* data = store->get(key);
        if (data && data->num_actions() == na) {
            data->get_average_strategy_into(strategy, na);
            double sum = 0.0;
            for (std::size_t a = 0; a < na; ++a) sum += strategy[a];
            if (sum < 1e-12) {
                data->get_strategy_into(strategy, na);
                sum = 0.0;
                for (std::size_t a = 0; a < na; ++a) sum += strategy[a];
                if (sum < 1e-12) {
                    double u = 1.0 / static_cast<double>(na);
                    for (std::size_t a = 0; a < na; ++a) strategy[a] = u;
                }
            }
        } else {
            double u = 1.0 / static_cast<double>(na);
            for (std::size_t a = 0; a < na; ++a) strategy[a] = u;
        }
    } else {
        double u = 1.0 / static_cast<double>(na);
        for (std::size_t a = 0; a < na; ++a) strategy[a] = u;
    }

    double av_inline[kInline];
    std::vector<double> av_heap;
    double* action_values = av_inline;
    if (na > kInline) {
        av_heap.resize(na);
        action_values = av_heap.data();
    }
    double value = 0.0;

    if (player == current_player) {
        for (std::size_t a = 0; a < na; ++a) {
            GameState next = apply_action_no_history(state, actions[a]);
            action_seq_hash.push(static_cast<std::uint32_t>(a));
            street_history.push_back({player, actions[a]});

            double child_value = query_traversal(next, hole_cards,
                action_seq_hash, street_history, street_hist_mark, street_skip_pops,
                reach_probs, current_player,
                get_bucket, action_config, pruning_config, store, rng,
                false, nullptr);

            action_values[a] = child_value;
            value += strategy[a] * child_value;

            if (street_skip_pops > 0)
                --street_skip_pops;
            else
                street_history.pop_back();
            action_seq_hash.pop();
        }

        if (at_root && out_root) {
            out_root->actions = std::move(actions);
            out_root->strategy.assign(strategy, strategy + na);
            out_root->action_evs.assign(action_values, action_values + na);
        }
    } else {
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

        value = query_traversal(next, hole_cards, action_seq_hash, street_history,
                               street_hist_mark, street_skip_pops,
                               new_reach_probs, current_player, get_bucket,
                               action_config, pruning_config, store, rng,
                               false, nullptr);

        if (street_skip_pops > 0)
            --street_skip_pops;
        else
            street_history.pop_back();
        action_seq_hash.pop();
    }

    return value;
}

// ============================================================
//  Get recommendation at the current state (hero to act)
//  Optionally run multiple traversals and average EVs for stability.
// ============================================================

template <typename BucketFn>
std::optional<RootRecommendation> get_root_recommendation(
    game::GameState state,
    std::array<std::optional<core::Hand>, game::max_players>& hole_cards,
    const BucketFn& get_bucket,
    const SolverConfig& config,
    const StrategyStore* store,
    std::mt19937_64& rng,
    std::size_t num_traversals = 1,
    const equity::Range* villain_range = nullptr) {

    if (!state.is_betting() || state.hand_over)
        return std::nullopt;

    std::uint8_t hero = state.acting_player;
    if (!hole_cards[hero])
        return std::nullopt;

    const abstraction::PruningConfig* pruning = config.prune_tree
        ? &config.pruning_config : nullptr;

    RootRecommendation combined;
    std::vector<double> ev_sums;
    std::size_t n = 0;

    for (std::size_t t = 0; t < num_traversals; ++t) {
        // Reset hole_cards from state (hero known), then sample villain cards
        // so terminal showdown payoffs depend on actual hand strengths.
        for (std::uint8_t i = 0; i < state.num_players; ++i)
            hole_cards[i] = state.hole_cards[i];
        sample_missing_hole_cards(hole_cards, state.num_players, state, rng,
                                  villain_range);

        RootRecommendation single;
        ActionSequenceHash action_seq_hash;
        std::vector<game::ActionRecord> street_history;
        street_history.reserve(48);
        std::size_t street_hist_mark = 0;
        unsigned street_skip_pops = 0;
        std::array<double, game::max_players> reach_probs;
        for (std::uint8_t i = 0; i < game::max_players; ++i) reach_probs[i] = 1.0;

        query_traversal(state, hole_cards, action_seq_hash, street_history,
                        street_hist_mark, street_skip_pops,
                        reach_probs, hero, get_bucket, config.action_config,
                        pruning, store, rng, true, &single);

        if (single.actions.empty()) continue;

        if (combined.actions.empty()) {
            combined.actions = single.actions;
            combined.strategy = single.strategy;
            ev_sums.resize(single.action_evs.size(), 0.0);
        }
        for (std::size_t a = 0; a < single.action_evs.size(); ++a)
            ev_sums[a] += single.action_evs[a];
        ++n;
    }

    if (combined.actions.empty() || n == 0) return std::nullopt;

    combined.action_evs.resize(ev_sums.size());
    for (std::size_t a = 0; a < ev_sums.size(); ++a)
        combined.action_evs[a] = ev_sums[a] / static_cast<double>(n);

    // When store had no strategy (empty store / no blueprint), derive display strategy from EVs
    // so the reported strategy reflects EV differences instead of misleading 1/n.
    const std::size_t na = combined.strategy.size();
    const bool store_empty = (store == nullptr || store->size() == 0);
    if (na > 0 && store_empty && na == combined.action_evs.size()) {
        // Smooth conversion from EVs to probabilities to reduce sensitivity
        // to Monte Carlo noise (especially when the minimum-EV action changes).
        double ev_min = combined.action_evs[0];
        double ev_max = combined.action_evs[0];
        for (std::size_t a = 1; a < na; ++a) {
            ev_min = std::min(ev_min, combined.action_evs[a]);
            ev_max = std::max(ev_max, combined.action_evs[a]);
        }

        const double ev_range = ev_max - ev_min;
        const double u = 1.0 / static_cast<double>(na);

        if (ev_range < 1e-9) {
            for (std::size_t a = 0; a < na; ++a) combined.strategy[a] = u;
        } else {
            double weight_sum = 0.0;
            for (std::size_t a = 0; a < na; ++a) {
                // Map [ev_min, ev_max] -> [0, 1] then exponentiate.
                const double x = (combined.action_evs[a] - ev_min) / ev_range;
                const double w = std::exp(x);
                combined.strategy[a] = w;
                weight_sum += w;
            }
            for (std::size_t a = 0; a < na; ++a) combined.strategy[a] /= weight_sum;
        }
    }

    return combined;
}

} // namespace solver
