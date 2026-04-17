#pragma once

#include <cstdint>

namespace game {

enum class ActionType : std::uint8_t {
    Fold,
    Check,
    Call,
    Bet,        // first wager on a street; amount = total bet size
    Raise,      // increase existing bet; amount = raise-to level
    AllIn
};

struct Action {
    ActionType type;
    std::uint32_t amount{0};
};

struct ActionRecord {
    std::uint8_t player;
    Action action;
};

} // namespace game
