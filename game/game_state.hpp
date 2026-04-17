#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "../core/card.hpp"
#include "action.hpp"

namespace game {

inline constexpr std::uint8_t max_players = 9;

enum class Street : std::uint8_t {
    Preflop,
    Flop,
    Turn,
    River
};

struct Blinds {
    std::uint32_t small_blind{0};
    std::uint32_t big_blind{0};
    std::uint32_t ante{0};
};

struct SidePot {
    std::uint32_t amount{0};
    std::array<bool, max_players> eligible{};
};

struct GameState {
    std::uint8_t num_players{2};

    // nullopt = unknown (villain), has value = known (hero)
    std::array<std::optional<core::Hand>, max_players> hole_cards{};

    core::Board board{};
    Street street{Street::Preflop};

    // Accumulated chips from swept bets and antes.
    // Side pots are computed at showdown via build_side_pots().
    std::uint32_t pot{0};

    std::array<std::uint32_t, max_players> stacks{};
    Blinds blinds{};
    std::uint8_t dealer_position{0};

    std::array<bool, max_players> active{};
    std::array<bool, max_players> all_in{};
    std::array<std::uint32_t, max_players> current_bet{};
    std::array<std::uint32_t, max_players> total_contributed{};

    std::vector<ActionRecord> action_history;

    std::uint8_t acting_player{0};
    std::uint8_t num_to_act{0};
    std::uint32_t last_raise_size{0};
    bool hand_over{false};

    // ---- query helpers ----

    std::uint8_t num_active() const noexcept {
        std::uint8_t n = 0;
        for (std::uint8_t i = 0; i < num_players; ++i) {
            if (active[i]) ++n;
        }
        return n;
    }

    std::uint8_t num_active_with_chips() const noexcept {
        std::uint8_t n = 0;
        for (std::uint8_t i = 0; i < num_players; ++i) {
            if (active[i] && !all_in[i]) ++n;
        }
        return n;
    }

    std::uint32_t highest_bet() const noexcept {
        std::uint32_t hi = 0;
        for (std::uint8_t i = 0; i < num_players; ++i) {
            if (current_bet[i] > hi) hi = current_bet[i];
        }
        return hi;
    }

    // Pot including unsettled bets on the current street.
    std::uint32_t total_pot() const noexcept {
        std::uint32_t total = pot;
        for (std::uint8_t i = 0; i < num_players; ++i) {
            total += current_bet[i];
        }
        return total;
    }

    bool is_terminal() const noexcept { return hand_over; }

    // Street betting finished; caller must deal board cards and call start_street.
    bool needs_deal() const noexcept {
        return !hand_over && num_to_act == 0;
    }

    bool is_betting() const noexcept {
        return !hand_over && num_to_act > 0;
    }
};

} // namespace game
