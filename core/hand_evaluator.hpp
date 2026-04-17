#pragma once

#include <array>
#include <cstdint>

#include "card.hpp"

namespace core {

using HandRank = std::uint32_t;

enum class HandCategory : std::uint8_t {
    HighCard = 0,
    OnePair = 1,
    TwoPair = 2,
    ThreeOfAKind = 3,
    Straight = 4,
    Flush = 5,
    FullHouse = 6,
    FourOfAKind = 7,
    StraightFlush = 8
};

// Encode: [4 bits category][5 x 4-bit ranks] = 24 bits total.
// Ranks are 0–12 (2..A), from strongest (r1) to weakest (r5).
inline HandRank make_hand_rank(HandCategory cat,
                               std::array<Rank, 5> ranks) noexcept {
    HandRank v = static_cast<HandRank>(cat);
    v <<= 4;
    for (std::size_t i = 0; i < 5; ++i) {
        v |= static_cast<HandRank>(ranks[i] & 0xF);
        if (i + 1 < 5) {
            v <<= 4;
        }
    }
    return v;
}

// Return highest straight high-rank (0–12 for 2..A), or -1 if none.
inline int highest_straight_rank(std::uint16_t rank_mask) noexcept {
    // Wheel (A-2-3-4-5): A (12) and 2..5 (0..3)
    constexpr std::uint16_t wheel_mask =
        (1u << 12) | (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3);
    if ((rank_mask & wheel_mask) == wheel_mask) {
        return 3; // 5-high straight, treat high rank index as 3 (i.e. 5)
    }

    // General case: look for any 5 consecutive bits set.
    for (int high = 12; high >= 4; --high) {
        std::uint16_t window = static_cast<std::uint16_t>(
            (rank_mask >> (high - 4)) & 0x1Fu);
        if (window == 0x1Fu) {
            return high;
        }
    }
    return -1;
}

// Evaluate best 5-card hand from 2–7 cards.
inline HandRank evaluate(const Card* cards, int count) noexcept {
    if (count < 2 || count > 7) {
        return 0;
    }

    std::uint8_t rank_count[13] = {0};
    std::uint8_t suit_count[4] = {0};
    std::uint16_t rank_mask = 0;          // any suit
    std::uint16_t suit_rank_mask[4] = {0, 0, 0, 0};

    for (int i = 0; i < count; ++i) {
        Card c = cards[i];
        Rank r = card_rank(c);
        Suit s = card_suit(c);

        ++rank_count[r];
        ++suit_count[s];
        rank_mask |= static_cast<std::uint16_t>(1u << r);
        suit_rank_mask[s] |= static_cast<std::uint16_t>(1u << r);
    }

    // Detect flush (any suit with 5+ cards)
    int flush_suit = -1;
    for (int s = 0; s < 4; ++s) {
        if (suit_count[s] >= 5) {
            flush_suit = s;
            break;
        }
    }

    // Straight flush (including royal and wheel)
    if (flush_suit != -1) {
        std::uint16_t mask = suit_rank_mask[flush_suit];
        int high = highest_straight_rank(mask);
        if (high != -1) {
            std::array<Rank, 5> r = {static_cast<Rank>(high), 0, 0, 0, 0};
            return make_hand_rank(HandCategory::StraightFlush, r);
        }
    }

    // Count groups by rank
    int num_quads = 0, num_trips = 0, num_pairs = 0;
    int quad_rank = -1;
    int trip_ranks[3] = {-1, -1, -1};
    int pair_ranks[5] = {-1, -1, -1, -1, -1};

    for (int r = 12; r >= 0; --r) {
        switch (rank_count[r]) {
            case 4:
                ++num_quads;
                if (quad_rank == -1) quad_rank = r;
                break;
            case 3:
                if (num_trips < 3) {
                    trip_ranks[num_trips] = r;
                }
                ++num_trips;
                break;
            case 2:
                if (num_pairs < 5) {
                    pair_ranks[num_pairs] = r;
                }
                ++num_pairs;
                break;
            default:
                break;
        }
    }

    // Four of a kind
    if (num_quads > 0) {
        int kicker = -1;
        for (int r = 12; r >= 0; --r) {
            if (r != quad_rank && rank_count[r] > 0) {
                kicker = r;
                break;
            }
        }
        std::array<Rank, 5> r = {
            static_cast<Rank>(quad_rank),
            static_cast<Rank>(kicker >= 0 ? kicker : 0),
            0, 0, 0
        };
        return make_hand_rank(HandCategory::FourOfAKind, r);
    }

    // Full house
    if (num_trips > 0 && (num_pairs > 0 || num_trips > 1)) {
        int best_trip = trip_ranks[0];
        int best_pair = -1;

        if (num_trips > 1) {
            best_pair = trip_ranks[1];
        }
        if (num_pairs > 0) {
            if (best_pair == -1 || pair_ranks[0] > best_pair) {
                best_pair = pair_ranks[0];
            }
        }

        std::array<Rank, 5> r = {
            static_cast<Rank>(best_trip),
            static_cast<Rank>(best_pair),
            0, 0, 0
        };
        return make_hand_rank(HandCategory::FullHouse, r);
    }

    // Flush (no straight flush)
    if (flush_suit != -1) {
        std::array<Rank, 5> r = {0, 0, 0, 0, 0};
        std::uint16_t mask = suit_rank_mask[flush_suit];
        int idx = 0;
        for (int rank = 12; rank >= 0 && idx < 5; --rank) {
            if (mask & (1u << rank)) {
                r[idx++] = static_cast<Rank>(rank);
            }
        }
        return make_hand_rank(HandCategory::Flush, r);
    }

    // Straight (no flush)
    {
        int high = highest_straight_rank(rank_mask);
        if (high != -1) {
            std::array<Rank, 5> r = {static_cast<Rank>(high), 0, 0, 0, 0};
            return make_hand_rank(HandCategory::Straight, r);
        }
    }

    // Three of a kind
    if (num_trips > 0) {
        int trip = trip_ranks[0];
        int k1 = -1, k2 = -1;
        for (int r = 12; r >= 0; --r) {
            if (r == trip) continue;
            if (rank_count[r] > 0) {
                if (k1 == -1) k1 = r;
                else if (k2 == -1) {
                    k2 = r;
                    break;
                }
            }
        }
        std::array<Rank, 5> r = {
            static_cast<Rank>(trip),
            static_cast<Rank>(k1 >= 0 ? k1 : 0),
            static_cast<Rank>(k2 >= 0 ? k2 : 0),
            0, 0
        };
        return make_hand_rank(HandCategory::ThreeOfAKind, r);
    }

    // Two pair
    if (num_pairs >= 2) {
        int p1 = pair_ranks[0];
        int p2 = pair_ranks[1];
        int kicker = -1;
        for (int r = 12; r >= 0; --r) {
            if (r != p1 && r != p2 && rank_count[r] > 0) {
                kicker = r;
                break;
            }
        }
        std::array<Rank, 5> r = {
            static_cast<Rank>(p1),
            static_cast<Rank>(p2),
            static_cast<Rank>(kicker >= 0 ? kicker : 0),
            0, 0
        };
        return make_hand_rank(HandCategory::TwoPair, r);
    }

    // One pair
    if (num_pairs == 1) {
        int p = pair_ranks[0];
        int k1 = -1, k2 = -1, k3 = -1;
        for (int r = 12; r >= 0; --r) {
            if (r == p) continue;
            if (rank_count[r] > 0) {
                if (k1 == -1) k1 = r;
                else if (k2 == -1) k2 = r;
                else if (k3 == -1) {
                    k3 = r;
                    break;
                }
            }
        }
        std::array<Rank, 5> r = {
            static_cast<Rank>(p),
            static_cast<Rank>(k1 >= 0 ? k1 : 0),
            static_cast<Rank>(k2 >= 0 ? k2 : 0),
            static_cast<Rank>(k3 >= 0 ? k3 : 0),
            0
        };
        return make_hand_rank(HandCategory::OnePair, r);
    }

    // High card
    {
        std::array<Rank, 5> r = {0, 0, 0, 0, 0};
        int idx = 0;
        for (int rank = 12; rank >= 0 && idx < 5; --rank) {
            if (rank_count[rank] > 0) {
                r[idx++] = static_cast<Rank>(rank);
            }
        }
        return make_hand_rank(HandCategory::HighCard, r);
    }
}

// Convenience overloads for small fixed arrays
template <std::size_t N>
inline HandRank evaluate(const std::array<Card, N>& cards, int count) noexcept {
    return evaluate(cards.data(), count);
}

template <std::size_t N>
inline HandRank evaluate(const std::array<Card, N>& cards) noexcept {
    return evaluate(cards.data(), static_cast<int>(N));
}

} // namespace core

