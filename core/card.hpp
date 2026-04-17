#pragma once

#include <array>
#include <cstdint>
#include <random>
#include <algorithm>

namespace core {

using Card = std::uint8_t;          // 0–51
using Rank = std::uint8_t;          // 0–12  (2..A)
using Suit = std::uint8_t;          // 0–3

// Rank * 4 + suit encoding
constexpr Card make_card(Rank rank, Suit suit) noexcept {
    return static_cast<Card>(rank * 4 + suit);
}

constexpr Rank card_rank(Card c) noexcept {
    return static_cast<Rank>(c / 4);
}

constexpr Suit card_suit(Card c) noexcept {
    return static_cast<Suit>(c % 4);
}

// Lightweight 52-card deck with Fisher–Yates shuffle
class Deck {
public:
    static constexpr std::size_t size = 52;

    Deck() noexcept {
        reset();
    }

    void reset() noexcept {
        for (std::size_t i = 0; i < size; ++i) {
            cards_[i] = static_cast<Card>(i);
        }
        next_index_ = 0;
    }

    template <typename URBG>
    void shuffle(URBG& rng) {
        // Fisher–Yates / Knuth shuffle
        for (std::size_t i = size - 1; i > 0; --i) {
            std::uniform_int_distribution<std::size_t> dist(0, i);
            std::size_t j = dist(rng);
            std::swap(cards_[i], cards_[j]);
        }
        next_index_ = 0;
    }

    // Convenience shuffle using thread_local RNG
    void shuffle() {
        thread_local std::mt19937_64 rng{std::random_device{}()};
        shuffle(rng);
    }

    bool empty() const noexcept {
        return next_index_ >= size;
    }

    std::size_t remaining() const noexcept {
        return size - next_index_;
    }

    // Deal one card from the top. Caller must ensure !empty().
    Card deal() noexcept {
        return cards_[next_index_++];
    }

    const std::array<Card, size>& data() const noexcept {
        return cards_;
    }

private:
    std::array<Card, size> cards_{};
    std::size_t next_index_{0};
};

// 2-card Texas Hold'em hand
struct Hand {
    Card c1;
    Card c2;
};

// Up to 5 community cards (0–5 valid)
struct Board {
    std::array<Card, 5> cards{};
    std::uint8_t count{0};

    void add(Card c) noexcept {
        if (count < 5) {
            cards[count++] = c;
        }
    }
};

} // namespace core

