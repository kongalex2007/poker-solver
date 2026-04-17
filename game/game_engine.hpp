#pragma once

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

#include "game_state.hpp"

namespace game {

// ============================================================
//  Internal helpers
// ============================================================

inline Street next_street(Street s) noexcept {
    switch (s) {
        case Street::Preflop: return Street::Flop;
        case Street::Flop:    return Street::Turn;
        case Street::Turn:    return Street::River;
        default:              return Street::River;
    }
}

inline std::uint8_t next_seat(std::uint8_t seat,
                              std::uint8_t num_players) noexcept {
    return static_cast<std::uint8_t>((seat + 1) % num_players);
}

inline std::uint8_t next_active_with_chips(
    const GameState& state, std::uint8_t from) noexcept {
    for (std::uint8_t i = 1; i <= state.num_players; ++i) {
        auto seat = static_cast<std::uint8_t>(
            (from + i) % state.num_players);
        if (state.active[seat] && !state.all_in[seat]) {
            return seat;
        }
    }
    return from;
}

// First active non-all-in player clockwise from dealer (post-flop order).
inline std::uint8_t first_to_act_postflop(
    const GameState& state) noexcept {
    for (std::uint8_t i = 1; i <= state.num_players; ++i) {
        auto seat = static_cast<std::uint8_t>(
            (state.dealer_position + i) % state.num_players);
        if (state.active[seat] && !state.all_in[seat]) {
            return seat;
        }
    }
    return state.dealer_position;
}

// Move current-street bets into the pot and total_contributed.
inline void sweep_bets(GameState& state) noexcept {
    for (std::uint8_t i = 0; i < state.num_players; ++i) {
        state.pot += state.current_bet[i];
        state.total_contributed[i] += state.current_bet[i];
        state.current_bet[i] = 0;
    }
}

// Prepare betting for the current street after board cards are dealt.
// If fewer than 2 players can act, the street is skipped:
//   - on the river the hand is marked complete,
//   - otherwise the street is advanced (caller must deal again).
inline void start_street(GameState& state) noexcept {
    state.last_raise_size = state.blinds.big_blind;

    auto awc = state.num_active_with_chips();
    if (awc >= 2) {
        state.num_to_act = awc;
        state.acting_player = first_to_act_postflop(state);
    } else {
        state.num_to_act = 0;
        if (state.street == Street::River) {
            state.hand_over = true;
        } else {
            state.street = next_street(state.street);
        }
    }
}

// ============================================================
//  LegalActions
// ============================================================

struct LegalActions {
    bool can_fold{false};
    bool can_check{false};
    bool can_call{false};
    bool can_bet{false};
    bool can_raise{false};
    bool can_all_in{false};

    std::uint32_t call_amount{0};     // chips to add when calling
    std::uint32_t min_bet{0};         // total bet (Bet action amount)
    std::uint32_t max_bet{0};
    std::uint32_t min_raise{0};       // raise-to level (Raise action amount)
    std::uint32_t max_raise{0};
    std::uint32_t all_in_amount{0};   // remaining stack
};

// ============================================================
//  deal_new_hand
// ============================================================

inline GameState deal_new_hand(
    std::uint8_t num_players,
    const std::array<std::uint32_t, max_players>& starting_stacks,
    Blinds blinds,
    std::uint8_t dealer_position) {

    GameState state;
    state.num_players = num_players;
    state.stacks = starting_stacks;
    state.blinds = blinds;
    state.dealer_position = dealer_position;
    state.street = Street::Preflop;

    for (std::uint8_t i = 0; i < num_players; ++i) {
        state.active[i] = true;
    }

    // ---- antes ----
    if (blinds.ante > 0) {
        for (std::uint8_t i = 0; i < num_players; ++i) {
            auto ante = std::min(blinds.ante, state.stacks[i]);
            state.stacks[i] -= ante;
            state.pot += ante;
            state.total_contributed[i] += ante;
            if (state.stacks[i] == 0) state.all_in[i] = true;
        }
    }

    // ---- blinds ----
    std::uint8_t sb_pos, bb_pos;
    if (num_players == 2) {
        sb_pos = dealer_position;
        bb_pos = next_seat(dealer_position, num_players);
    } else {
        sb_pos = next_seat(dealer_position, num_players);
        bb_pos = next_seat(sb_pos, num_players);
    }

    if (!state.all_in[sb_pos]) {
        auto sb = std::min(blinds.small_blind, state.stacks[sb_pos]);
        state.stacks[sb_pos] -= sb;
        state.current_bet[sb_pos] = sb;
        if (state.stacks[sb_pos] == 0) state.all_in[sb_pos] = true;
    }

    if (!state.all_in[bb_pos]) {
        auto bb = std::min(blinds.big_blind, state.stacks[bb_pos]);
        state.stacks[bb_pos] -= bb;
        state.current_bet[bb_pos] = bb;
        if (state.stacks[bb_pos] == 0) state.all_in[bb_pos] = true;
    }

    state.last_raise_size = blinds.big_blind;

    // ---- first to act ----
    auto awc = state.num_active_with_chips();
    if (awc == 0) {
        // Everyone all-in after blinds/antes — immediate run-out
        sweep_bets(state);
        if (state.num_active() <= 1) {
            state.hand_over = true;
        } else {
            state.street = Street::Flop;
            state.num_to_act = 0;
        }
    } else {
        state.num_to_act = awc;
        if (num_players == 2) {
            // Heads-up: dealer (SB) acts first preflop
            state.acting_player = state.all_in[sb_pos]
                ? bb_pos : sb_pos;
        } else {
            auto utg = next_seat(bb_pos, num_players);
            state.acting_player = utg;
            // Skip past any all-in players
            while (state.all_in[state.acting_player]) {
                state.acting_player = next_seat(
                    state.acting_player, num_players);
            }
        }
    }

    return state;
}

// ============================================================
//  legal_actions
// ============================================================

inline LegalActions legal_actions(const GameState& state) noexcept {
    LegalActions la;

    auto player  = state.acting_player;
    auto stack   = state.stacks[player];
    auto my_bet  = state.current_bet[player];
    auto highest = state.highest_bet();
    auto to_call = highest - my_bet;

    if (stack == 0) return la;

    bool others_can_respond = state.num_active_with_chips() >= 2;

    if (to_call > 0) {
        // Facing a bet
        la.can_fold = true;

        if (to_call >= stack) {
            // Can only go all-in to call (or fold)
            la.can_all_in = true;
            la.all_in_amount = stack;
        } else {
            la.can_call = true;
            la.call_amount = to_call;

            if (others_can_respond) {
                auto min_raise_to = highest
                    + std::max(state.last_raise_size,
                               state.blinds.big_blind);
                auto max_raise_to = my_bet + stack;

                if (min_raise_to <= max_raise_to) {
                    la.can_raise = true;
                    la.min_raise = min_raise_to;
                    la.max_raise = max_raise_to;
                }
            }

            la.can_all_in = true;
            la.all_in_amount = stack;
        }
    } else {
        // Not facing a bet
        la.can_check = true;

        if (others_can_respond) {
            if (highest == 0) {
                // No wager yet — open a bet
                auto min_bet_size = state.blinds.big_blind;
                if (min_bet_size <= stack) {
                    la.can_bet = true;
                    la.min_bet = min_bet_size;
                    la.max_bet = stack;
                }
            } else {
                // Matched existing wager (e.g. BB preflop with limpers)
                auto min_raise_to = highest
                    + std::max(state.last_raise_size,
                               state.blinds.big_blind);
                auto max_raise_to = my_bet + stack;

                if (min_raise_to <= max_raise_to) {
                    la.can_raise = true;
                    la.min_raise = min_raise_to;
                    la.max_raise = max_raise_to;
                }
            }

            la.can_all_in = (stack > 0);
            la.all_in_amount = stack;
        }
    }

    return la;
}

// ============================================================
//  apply_action
// ============================================================
//
//  record_history: when false, skips appending to action_history.
//  Solver traversals use false plus an external per-street history
//  for pruning so GameState copies stay small.

inline GameState apply_action(GameState state, Action action,
                              bool record_history) {
    auto player  = state.acting_player;
    auto& stack  = state.stacks[player];
    auto& my_bet = state.current_bet[player];
    auto highest = state.highest_bet();

    switch (action.type) {
    case ActionType::Fold:
        state.active[player] = false;
        --state.num_to_act;
        break;

    case ActionType::Check:
        --state.num_to_act;
        break;

    case ActionType::Call: {
        auto to_call = highest - my_bet;
        if (to_call >= stack) {
            my_bet += stack;
            stack = 0;
            state.all_in[player] = true;
        } else {
            stack -= to_call;
            my_bet += to_call;
        }
        --state.num_to_act;
        break;
    }

    case ActionType::Bet: {
        auto bet_size = action.amount;
        auto chips_needed = bet_size - my_bet;
        stack -= chips_needed;
        my_bet = bet_size;
        state.last_raise_size = bet_size;

        if (stack == 0) state.all_in[player] = true;

        auto awc = state.num_active_with_chips();
        state.num_to_act = (stack > 0) ? awc - 1 : awc;
        break;
    }

    case ActionType::Raise: {
        auto raise_to = action.amount;
        auto chips_needed = raise_to - my_bet;
        state.last_raise_size = raise_to - highest;
        stack -= chips_needed;
        my_bet = raise_to;

        if (stack == 0) state.all_in[player] = true;

        auto awc = state.num_active_with_chips();
        state.num_to_act = (stack > 0) ? awc - 1 : awc;
        break;
    }

    case ActionType::AllIn: {
        auto all_in_chips = stack;
        my_bet += all_in_chips;
        stack = 0;
        state.all_in[player] = true;

        if (my_bet > highest) {
            auto raise_size = my_bet - highest;
            if (raise_size >= state.last_raise_size) {
                // Full raise — reopens action
                state.last_raise_size = raise_size;
                state.num_to_act = state.num_active_with_chips();
            } else {
                // Partial raise — does not reopen action
                --state.num_to_act;
            }
        } else {
            --state.num_to_act;
        }
        break;
    }
    } // switch

    if (record_history)
        state.action_history.push_back({player, action});

    // ---- post-action transitions ----

    if (state.num_active() <= 1) {
        sweep_bets(state);
        state.hand_over = true;
    } else if (state.num_to_act == 0) {
        sweep_bets(state);
        if (state.street == Street::River) {
            state.hand_over = true;
        } else {
            state.street = next_street(state.street);
            // Caller must deal board cards and call start_street.
        }
    } else {
        state.acting_player =
            next_active_with_chips(state, player);
    }

    return state;
}

inline GameState apply_action(GameState state, Action action) {
    return apply_action(std::move(state), action, true);
}

inline GameState apply_action_no_history(GameState state, Action action) {
    return apply_action(std::move(state), action, false);
}

// ============================================================
//  Board-card dealing
// ============================================================

// How many cards the caller should deal for the current street.
inline int cards_to_deal(const GameState& state) noexcept {
    switch (state.street) {
        case Street::Flop:  return 3 - state.board.count;
        case Street::Turn:  return 4 - state.board.count;
        case Street::River: return 5 - state.board.count;
        default:            return 0;
    }
}

// Add board cards for the current street and prepare betting.
// Use after apply_action puts the state into needs_deal().
inline GameState deal_board_cards(GameState state,
                                  const core::Card* cards,
                                  int count) {
    for (int i = 0; i < count; ++i) {
        state.board.add(cards[i]);
    }
    start_street(state);
    return state;
}

// ============================================================
//  Side-pot computation (for showdown)
// ============================================================

// Computes a layered side-pot structure from each player's total
// contribution.  Folded players' chips are included in pot amounts
// but those players are not eligible to win.
inline std::vector<SidePot> build_side_pots(
    const GameState& state) {

    // Unique contribution levels of active (non-folded) players
    std::vector<std::uint32_t> levels;
    levels.reserve(state.num_players);
    for (std::uint8_t i = 0; i < state.num_players; ++i) {
        if (state.active[i] && state.total_contributed[i] > 0) {
            levels.push_back(state.total_contributed[i]);
        }
    }
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end()),
                 levels.end());

    std::vector<SidePot> pots;
    pots.reserve(levels.size());
    std::uint32_t prev = 0;

    for (auto level : levels) {
        SidePot sp;
        sp.eligible = {};

        for (std::uint8_t i = 0; i < state.num_players; ++i) {
            auto c = state.total_contributed[i];
            auto lo = std::min(c, prev);
            auto hi = std::min(c, level);
            if (hi > lo) sp.amount += (hi - lo);

            if (state.active[i] && c >= level) {
                sp.eligible[i] = true;
            }
        }

        if (sp.amount > 0) pots.push_back(sp);
        prev = level;
    }

    return pots;
}

} // namespace game
