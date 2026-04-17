#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "../core/card.hpp"
#include "../game/action.hpp"
#include "../game/game_engine.hpp"
#include "../game/game_state.hpp"
#include "../equity/range.hpp"

namespace ui {

// ============================================================
//  Input structure for building a game state from user input
// ============================================================

struct UIInput {
    std::uint8_t num_players{2};
    std::array<std::uint32_t, game::max_players> starting_stacks{};
    game::Blinds blinds{100, 200, 0};
    std::uint8_t dealer_position{0};
    std::uint8_t hero_seat{0};

    // Hero's hole cards (must be set).
    core::Hand hero_hand{};

    // Board cards in order: flop (3), then turn (1), then river (1).
    // When replaying actions, we consume from here when state needs_deal().
    std::vector<core::Card> board_cards;

    // Action history in order: each entry is (player_seat, action).
    // When we need to deal board cards (after a street closes), we take
    // the next N cards from board_cards (3 for flop, 1 turn, 1 river).
    std::vector<std::pair<std::uint8_t, game::Action>> actions;

    // Number of Monte Carlo traversals for EV estimation (default 64).
    std::size_t samples{64};

    // If true, use hand bucketing (e.g. 169 preflop); if false, no bucketing (each hand distinct).
    bool use_bucketing{true};

    // If true, prune unlikely branches in CFR (faster); if false, explore full legal tree.
    bool prune_tree{true};

    // Villain range string (e.g. "AA,KK,AKs"). Empty = full range.
    std::string villain_range_str;

    // If true, return villain's sampled action instead of hero's recommendation.
    bool villain_act{false};
};

// ============================================================
//  Build GameState by replaying from deal_new_hand
// ============================================================
//
// Returns the state after applying all actions. When the state
// needs_deal() (street just closed), we take the next cards from
// board_cards and call deal_board_cards. If board_cards are
// insufficient, returns nullopt.
//
// Hero's hole cards are set in the returned state; other players
// have nullopt (unknown).

inline std::optional<game::GameState> build_state_from_input(const UIInput& input) {
    if (input.num_players < 2 || input.num_players > game::max_players)
        return std::nullopt;
    if (input.hero_seat >= input.num_players)
        return std::nullopt;

    std::array<std::uint32_t, game::max_players> stacks;
    for (std::uint8_t i = 0; i < input.num_players; ++i)
        stacks[i] = input.starting_stacks[i];

    game::GameState state = game::deal_new_hand(
        input.num_players, stacks, input.blinds, input.dealer_position);

    // Set hero's hole cards; others remain unknown.
    state.hole_cards[input.hero_seat] = input.hero_hand;

    std::size_t board_idx = 0;

    for (const auto& [player, action] : input.actions) {
        if (state.hand_over)
            return std::nullopt;
        if (player >= state.num_players)
            return std::nullopt;
        if (state.acting_player != player)
            return std::nullopt;

        // If we need to deal board cards first, do that.
        while (state.needs_deal()) {
            int n = game::cards_to_deal(state);
            if (n <= 0)
                break;
            if (board_idx + static_cast<std::size_t>(n) > input.board_cards.size())
                return std::nullopt;

            state = game::deal_board_cards(
                state, input.board_cards.data() + board_idx, n);
            board_idx += static_cast<std::size_t>(n);
        }

        if (state.hand_over)
            break;
        if (!state.is_betting())
            continue;

        // Validate action is legal (basic check).
        auto legal = game::legal_actions(state);
        bool ok = false;
        if (action.type == game::ActionType::Fold && legal.can_fold)
            ok = true;
        if (action.type == game::ActionType::Check && legal.can_check)
            ok = true;
        if (action.type == game::ActionType::Call && legal.can_call)
            ok = true;
        if (action.type == game::ActionType::Bet && legal.can_bet &&
            action.amount >= legal.min_bet && action.amount <= legal.max_bet)
            ok = true;
        if (action.type == game::ActionType::Raise && legal.can_raise &&
            action.amount >= legal.min_raise && action.amount <= legal.max_raise)
            ok = true;
        if (action.type == game::ActionType::AllIn && legal.can_all_in)
            ok = true;
        if (!ok)
            return std::nullopt;

        state = game::apply_action(state, action);
    }

    // Deal any remaining board cards if we're waiting to deal.
    while (!state.hand_over && state.needs_deal()) {
        int n = game::cards_to_deal(state);
        if (n <= 0)
            break;
        if (board_idx + static_cast<std::size_t>(n) > input.board_cards.size())
            break;
        state = game::deal_board_cards(state, input.board_cards.data() + board_idx, n);
        board_idx += static_cast<std::size_t>(n);
    }

    return state;
}

// When build_state_from_input returns nullopt due to needing board cards,
// returns the number of cards to deal. Otherwise returns nullopt.
inline std::optional<int> get_cards_to_deal(const UIInput& input) {
    if (input.num_players < 2 || input.num_players > game::max_players)
        return std::nullopt;
    if (input.hero_seat >= input.num_players)
        return std::nullopt;

    std::array<std::uint32_t, game::max_players> stacks;
    for (std::uint8_t i = 0; i < input.num_players; ++i)
        stacks[i] = input.starting_stacks[i];

    game::GameState state = game::deal_new_hand(
        input.num_players, stacks, input.blinds, input.dealer_position);
    state.hole_cards[input.hero_seat] = input.hero_hand;

    std::size_t board_idx = 0;

    for (const auto& [player, action] : input.actions) {
        if (state.hand_over)
            return std::nullopt;
        if (player >= state.num_players)
            return std::nullopt;
        if (state.acting_player != player)
            return std::nullopt;

        while (state.needs_deal()) {
            int n = game::cards_to_deal(state);
            if (n <= 0)
                break;
            if (board_idx + static_cast<std::size_t>(n) > input.board_cards.size())
                return n;

            state = game::deal_board_cards(state, input.board_cards.data() + board_idx, n);
            board_idx += static_cast<std::size_t>(n);
        }

        if (state.hand_over)
            break;
        if (!state.is_betting())
            continue;

        auto legal = game::legal_actions(state);
        bool ok = false;
        if (action.type == game::ActionType::Fold && legal.can_fold)
            ok = true;
        if (action.type == game::ActionType::Check && legal.can_check)
            ok = true;
        if (action.type == game::ActionType::Call && legal.can_call)
            ok = true;
        if (action.type == game::ActionType::Bet && legal.can_bet &&
            action.amount >= legal.min_bet && action.amount <= legal.max_bet)
            ok = true;
        if (action.type == game::ActionType::Raise && legal.can_raise &&
            action.amount >= legal.min_raise && action.amount <= legal.max_raise)
            ok = true;
        if (action.type == game::ActionType::AllIn && legal.can_all_in)
            ok = true;
        if (!ok)
            return std::nullopt;

        state = game::apply_action(state, action);
    }

    while (!state.hand_over && state.needs_deal()) {
        int n = game::cards_to_deal(state);
        if (n <= 0)
            break;
        if (board_idx + static_cast<std::size_t>(n) > input.board_cards.size())
            return n;
        state = game::deal_board_cards(state, input.board_cards.data() + board_idx, n);
        board_idx += static_cast<std::size_t>(n);
    }

    return std::nullopt;
}

} // namespace ui

