#pragma once

#include <array>
#include <cstdint>
#include <cmath>
#include <string>
#include <string_view>
#include <optional>
#include <algorithm>
#include <utility>

#include "../core/card.hpp"

namespace equity {

// C(52,2) = 1326 unique unordered 2-card combinations.
constexpr std::size_t NUM_COMBOS = 1326;

// ============================================================
//  Combo indexing — triangular mapping (lo, hi) -> [0, 1325]
//  For cards a, b with lo = min(a,b), hi = max(a,b):
//    index = hi*(hi-1)/2 + lo
// ============================================================

inline constexpr std::size_t combo_index(core::Card a,
                                         core::Card b) noexcept {
    auto lo = (a < b) ? a : b;
    auto hi = (a < b) ? b : a;
    return static_cast<std::size_t>(hi) * (hi - 1) / 2 + lo;
}

namespace detail {

inline const std::array<std::pair<core::Card, core::Card>, NUM_COMBOS>&
combo_table() noexcept {
    static const auto table = [] {
        std::array<std::pair<core::Card, core::Card>, NUM_COMBOS> t{};
        std::size_t idx = 0;
        for (int hi = 1; hi < 52; ++hi) {
            for (int lo = 0; lo < hi; ++lo) {
                t[idx++] = {static_cast<core::Card>(lo),
                            static_cast<core::Card>(hi)};
            }
        }
        return t;
    }();
    return table;
}

} // namespace detail

inline std::pair<core::Card, core::Card>
combo_cards(std::size_t idx) noexcept {
    return detail::combo_table()[idx];
}

// ============================================================
//  Rank / suit character conversion
// ============================================================

inline int rank_from_char(char c) noexcept {
    switch (c) {
        case '2': return 0;  case '3': return 1;  case '4': return 2;
        case '5': return 3;  case '6': return 4;  case '7': return 5;
        case '8': return 6;  case '9': return 7;
        case 'T': case 't': return 8;
        case 'J': case 'j': return 9;
        case 'Q': case 'q': return 10;
        case 'K': case 'k': return 11;
        case 'A': case 'a': return 12;
        default:  return -1;
    }
}

inline int suit_from_char(char c) noexcept {
    switch (c) {
        case 'c': case 'C': return 0;
        case 'd': case 'D': return 1;
        case 'h': case 'H': return 2;
        case 's': case 'S': return 3;
        default:  return -1;
    }
}

inline char rank_to_char(core::Rank r) noexcept {
    constexpr char chars[] = "23456789TJQKA";
    return (r < 13) ? chars[r] : '?';
}

inline char suit_to_char(core::Suit s) noexcept {
    constexpr char chars[] = "cdhs";
    return (s < 4) ? chars[s] : '?';
}

inline std::optional<core::Card> card_from_string(std::string_view sv) {
    if (sv.size() < 2) return std::nullopt;
    int r = rank_from_char(sv[0]);
    int s = suit_from_char(sv[1]);
    if (r < 0 || s < 0) return std::nullopt;
    return core::make_card(static_cast<core::Rank>(r),
                           static_cast<core::Suit>(s));
}

inline std::string card_to_string(core::Card c) {
    std::string s(2, ' ');
    s[0] = rank_to_char(core::card_rank(c));
    s[1] = suit_to_char(core::card_suit(c));
    return s;
}

inline std::string combo_to_string(std::size_t idx) {
    auto [c1, c2] = combo_cards(idx);
    return card_to_string(c1) + card_to_string(c2);
}

// ============================================================
//  Range — 1326-element weight vector
// ============================================================

class Range {
public:
    Range() noexcept { weights_.fill(0.0f); }

    static Range full() noexcept {
        Range r;
        r.weights_.fill(1.0f);
        return r;
    }

    float& operator[](std::size_t idx) noexcept { return weights_[idx]; }
    float  operator[](std::size_t idx) const noexcept { return weights_[idx]; }

    void set(core::Card a, core::Card b, float w = 1.0f) noexcept {
        weights_[combo_index(a, b)] = w;
    }

    float get(core::Card a, core::Card b) const noexcept {
        return weights_[combo_index(a, b)];
    }

    // All 6 combos of a pocket pair (e.g. rank=12 for AA).
    void add_pair(core::Rank rank, float w = 1.0f) noexcept {
        for (core::Suit s1 = 0; s1 < 4; ++s1)
            for (core::Suit s2 = s1 + 1; s2 < 4; ++s2)
                set(core::make_card(rank, s1),
                    core::make_card(rank, s2), w);
    }

    // 4 suited combos (e.g. r1=12, r2=11 for AKs).
    void add_suited(core::Rank r1, core::Rank r2, float w = 1.0f) noexcept {
        for (core::Suit s = 0; s < 4; ++s)
            set(core::make_card(r1, s), core::make_card(r2, s), w);
    }

    // 12 offsuit combos (e.g. r1=12, r2=11 for AKo).
    void add_offsuit(core::Rank r1, core::Rank r2, float w = 1.0f) noexcept {
        for (core::Suit s1 = 0; s1 < 4; ++s1)
            for (core::Suit s2 = 0; s2 < 4; ++s2)
                if (s1 != s2)
                    set(core::make_card(r1, s1),
                        core::make_card(r2, s2), w);
    }

    // All 16 combos of two different ranks (suited + offsuit).
    void add_unpaired(core::Rank r1, core::Rank r2, float w = 1.0f) noexcept {
        add_suited(r1, r2, w);
        add_offsuit(r1, r2, w);
    }

    std::size_t count() const noexcept {
        std::size_t n = 0;
        for (auto w : weights_)
            if (w > 0.0f) ++n;
        return n;
    }

    float total_weight() const noexcept {
        float s = 0.0f;
        for (auto w : weights_) s += w;
        return s;
    }

    const std::array<float, NUM_COMBOS>& weights() const noexcept {
        return weights_;
    }

    std::array<float, NUM_COMBOS>& weights() noexcept {
        return weights_;
    }

    // Remove combos that conflict with any card in the dead-card set.
    void remove_blockers(const core::Card* dead, int n) noexcept {
        for (std::size_t i = 0; i < NUM_COMBOS; ++i) {
            if (weights_[i] <= 0.0f) continue;
            auto [c1, c2] = combo_cards(i);
            for (int d = 0; d < n; ++d) {
                if (c1 == dead[d] || c2 == dead[d]) {
                    weights_[i] = 0.0f;
                    break;
                }
            }
        }
    }

private:
    std::array<float, NUM_COMBOS> weights_{};
};

// ============================================================
//  Range string parser
//
//  Supported syntax (comma-separated tokens):
//    AhKd          specific combo
//    AA            pair (6 combos)
//    AKs           suited (4 combos)
//    AKo           offsuit (12 combos)
//    AK            suited + offsuit (16 combos)
//    TT+           pairs TT through AA
//    ATs+          suited hands ATs through AKs
//    ATo+          offsuit hands ATo through AKo
//    TT-77         pair range (either order)
//    AKs-ATs       suited range (either order)
//    AKo-ATo       offsuit range (either order)
//    AKs:0.5       any token with a weight suffix
// ============================================================

namespace detail {

inline std::string_view trim(std::string_view sv) {
    while (!sv.empty() && sv.front() == ' ') sv.remove_prefix(1);
    while (!sv.empty() && sv.back()  == ' ') sv.remove_suffix(1);
    return sv;
}

// Parse a single atomic hand token (no '+' or '-').
// Returns (rank_hi, rank_lo, type) where type is 'p'(pair), 's', 'o', 'b'(both), 'c'(specific combo).
struct HandToken {
    int r1{-1}, r2{-1};       // ranks (r1 >= r2 for non-specific)
    int s1{-1}, s2{-1};       // suits (only for specific combos)
    char type{'?'};            // 'p'air, 's'uited, 'o'ffsuit, 'b'oth, 'c'ombo
};

inline std::optional<HandToken> parse_hand_token(std::string_view tok) {
    HandToken h;
    if (tok.size() == 4) {
        // Specific combo: RsSs (e.g. AhKd)
        h.r1 = rank_from_char(tok[0]);
        h.s1 = suit_from_char(tok[1]);
        h.r2 = rank_from_char(tok[2]);
        h.s2 = suit_from_char(tok[3]);
        if (h.r1 < 0 || h.s1 < 0 || h.r2 < 0 || h.s2 < 0) return std::nullopt;
        h.type = 'c';
        return h;
    }
    if (tok.size() == 2) {
        h.r1 = rank_from_char(tok[0]);
        h.r2 = rank_from_char(tok[1]);
        if (h.r1 < 0 || h.r2 < 0) return std::nullopt;
        if (h.r1 == h.r2) {
            h.type = 'p';
        } else {
            if (h.r1 < h.r2) std::swap(h.r1, h.r2);
            h.type = 'b';
        }
        return h;
    }
    if (tok.size() == 3) {
        h.r1 = rank_from_char(tok[0]);
        h.r2 = rank_from_char(tok[1]);
        if (h.r1 < 0 || h.r2 < 0) return std::nullopt;
        if (h.r1 < h.r2) std::swap(h.r1, h.r2);
        char suffix = tok[2];
        if (suffix == 's' || suffix == 'S') h.type = 's';
        else if (suffix == 'o' || suffix == 'O') h.type = 'o';
        else return std::nullopt;
        if (h.r1 == h.r2) return std::nullopt; // pairs can't be suited/offsuit
        return h;
    }
    return std::nullopt;
}

inline void apply_token(Range& range, const HandToken& h, float w) {
    auto r1 = static_cast<core::Rank>(h.r1);
    auto r2 = static_cast<core::Rank>(h.r2);
    switch (h.type) {
        case 'c':
            range.set(
                core::make_card(static_cast<core::Rank>(h.r1),
                                static_cast<core::Suit>(h.s1)),
                core::make_card(static_cast<core::Rank>(h.r2),
                                static_cast<core::Suit>(h.s2)), w);
            break;
        case 'p': range.add_pair(r1, w); break;
        case 's': range.add_suited(r1, r2, w); break;
        case 'o': range.add_offsuit(r1, r2, w); break;
        case 'b': range.add_unpaired(r1, r2, w); break;
        default: break;
    }
}

} // namespace detail

inline std::optional<Range> parse_range(std::string_view input) {
    Range range;
    std::string_view remaining = input;

    while (!remaining.empty()) {
        // Split on comma
        auto comma = remaining.find(',');
        auto token = detail::trim(remaining.substr(
            0, comma == std::string_view::npos ? remaining.size() : comma));
        remaining = (comma == std::string_view::npos)
            ? std::string_view{}
            : remaining.substr(comma + 1);

        if (token.empty()) continue;

        // Extract optional weight suffix ":0.75"
        float weight = 1.0f;
        auto colon = token.find(':');
        if (colon != std::string_view::npos) {
            auto w_str = token.substr(colon + 1);
            token = token.substr(0, colon);
            try {
                weight = std::stof(std::string(w_str));
            } catch (...) {
                return std::nullopt;
            }
        }

        // Check for '+' (plus notation)
        bool is_plus = (!token.empty() && token.back() == '+');
        if (is_plus) token.remove_suffix(1);

        // Check for '-' (dash range)
        auto dash = token.find('-');
        bool is_dash = (dash != std::string_view::npos && dash > 0);

        if (is_dash) {
            auto lhs = detail::parse_hand_token(token.substr(0, dash));
            auto rhs = detail::parse_hand_token(token.substr(dash + 1));
            if (!lhs || !rhs) return std::nullopt;
            if (lhs->type != rhs->type) return std::nullopt;

            if (lhs->type == 'p') {
                int lo = std::min(lhs->r1, rhs->r1);
                int hi = std::max(lhs->r1, rhs->r1);
                for (int r = lo; r <= hi; ++r) {
                    range.add_pair(static_cast<core::Rank>(r), weight);
                }
            } else if (lhs->type == 's' || lhs->type == 'o'
                       || lhs->type == 'b') {
                if (lhs->r1 != rhs->r1) return std::nullopt;
                int lo = std::min(lhs->r2, rhs->r2);
                int hi = std::max(lhs->r2, rhs->r2);
                for (int r = lo; r <= hi; ++r) {
                    detail::HandToken h = *lhs;
                    h.r2 = r;
                    detail::apply_token(range, h, weight);
                }
            } else {
                return std::nullopt;
            }
        } else {
            auto h = detail::parse_hand_token(token);
            if (!h) return std::nullopt;

            if (is_plus) {
                if (h->type == 'p') {
                    for (int r = h->r1; r <= 12; ++r) {
                        range.add_pair(static_cast<core::Rank>(r), weight);
                    }
                } else if (h->type == 's' || h->type == 'o'
                           || h->type == 'b') {
                    for (int r = h->r2; r < h->r1; ++r) {
                        detail::HandToken hh = *h;
                        hh.r2 = r;
                        detail::apply_token(range, hh, weight);
                    }
                } else {
                    return std::nullopt;
                }
            } else {
                detail::apply_token(range, *h, weight);
            }
        }
    }

    return range;
}

} // namespace equity
