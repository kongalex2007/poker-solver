#pragma once

#include <cstdint>
#include <vector>

#include "../core/card.hpp"
#include "../game/action.hpp"
#include "../game/game_state.hpp"

namespace solver {

// ============================================================
//  Information set key
// ============================================================
//
//  An information set is what a player knows: their hole cards
//  (abstracted to a bucket), the public state (board + action
//  history). We use a 64-bit hash as the key for strategy storage.
//  For very large games, consider 128-bit or composite keys.

using InfoSetKey = std::uint64_t;

// Combine hash with a 64-bit value (Murmur-style mix).
inline std::uint64_t hash_combine(std::uint64_t seed, std::uint64_t v) noexcept {
    const std::uint64_t k = 0x9e3779b97f4a7c15ull;
    v *= k;
    v ^= v >> 33;
    v *= k;
    seed ^= v;
    seed *= k;
    return seed;
}

// Hash a sequence of action indices (for abstract game).
inline std::uint64_t hash_action_sequence(
    const std::vector<std::uint32_t>& action_indices) noexcept {
    std::uint64_t h = 0xcbf29ce484222325ull; // FNV offset basis
    for (auto a : action_indices) {
        h ^= static_cast<std::uint64_t>(a);
        h *= 0x100000001b3ull;
    }
    return h;
}

// Incremental FNV-1a over abstract action indices (must match
// hash_action_sequence for identical sequences).
struct ActionSequenceHash {
    std::uint64_t hash{0xcbf29ce484222325ull};
    std::vector<std::uint64_t> rollback;

    void clear() noexcept {
        hash = 0xcbf29ce484222325ull;
        rollback.clear();
    }

    void push(std::uint32_t a) {
        rollback.push_back(hash);
        hash ^= static_cast<std::uint64_t>(a);
        hash *= 0x100000001b3ull;
    }

    void pop() {
        hash = rollback.back();
        rollback.pop_back();
    }
};

// Hash the board for the current street (preflop = 0, postflop = hash of cards).
inline std::uint64_t hash_board(const core::Board& board) noexcept {
    std::uint64_t h = 0xcbf29ce484222325ull;
    for (std::uint8_t i = 0; i < board.count; ++i) {
        h ^= static_cast<std::uint64_t>(board.cards[i]);
        h *= 0x100000001b3ull;
    }
    h = hash_combine(h, static_cast<std::uint64_t>(board.count));
    return h;
}

// Build the information set key for the current decision node.
// - player: acting player seat
// - hole_bucket: abstract hand bucket (preflop: 0..168, postflop: from CardAbstraction)
// - state: current game state (for street, board)
// - abstract_action_indices: sequence of abstract action indices taken so far
inline InfoSetKey make_info_set_key(
    std::uint8_t player,
    std::uint32_t hole_bucket,
    const game::GameState& state,
    std::uint64_t action_sequence_hash) {

    std::uint64_t k = 0x84222325cbf29ce4ull;
    k = hash_combine(k, static_cast<std::uint64_t>(player));
    k = hash_combine(k, static_cast<std::uint64_t>(hole_bucket));
    k = hash_combine(k, static_cast<std::uint64_t>(static_cast<std::uint8_t>(state.street)));
    k = hash_combine(k, hash_board(state.board));
    k = hash_combine(k, action_sequence_hash);
    return static_cast<InfoSetKey>(k);
}

inline InfoSetKey make_info_set_key(
    std::uint8_t player,
    std::uint32_t hole_bucket,
    const game::GameState& state,
    const std::vector<std::uint32_t>& abstract_action_indices) {
    return make_info_set_key(player, hole_bucket, state,
                             hash_action_sequence(abstract_action_indices));
}

} // namespace solver
