#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>

#include "../core/card.hpp"
#include "../core/hand_evaluator.hpp"
#include "range.hpp"

namespace equity {

// ============================================================
//  Result type
// ============================================================

struct EquityResult {
    double      equity{0.0};       // P(win) + 0.5 * P(tie)
    double      std_error{0.0};    // standard error of the estimate
    double      ci_lower{0.0};     // 95 % confidence interval lower bound
    double      ci_upper{0.0};     // 95 % CI upper bound
    std::size_t num_trials{0};     // 0 for exact enumeration
};

// ============================================================
//  64-bit card mask helpers
// ============================================================

using CardMask = std::uint64_t;

inline constexpr CardMask card_bit(core::Card c) noexcept {
    return CardMask{1} << c;
}

inline constexpr bool is_dead(CardMask mask, core::Card c) noexcept {
    return (mask >> c) & 1;
}

inline CardMask board_mask(const core::Board& board) noexcept {
    CardMask m = 0;
    for (std::uint8_t i = 0; i < board.count; ++i)
        m |= card_bit(board.cards[i]);
    return m;
}

// ============================================================
//  Internal helpers
// ============================================================

namespace detail {

inline std::mt19937_64& thread_rng() noexcept {
    thread_local std::mt19937_64 rng{std::random_device{}()};
    return rng;
}

// Evaluate 2 hole cards + full 5-card board.
inline core::HandRank eval7(core::Card h1, core::Card h2,
                            const core::Card* board5) noexcept {
    core::Card all[7] = {h1, h2,
                         board5[0], board5[1], board5[2],
                         board5[3], board5[4]};
    return core::evaluate(all, 7);
}

// Weighted sample of a combo from `range`, skipping dead cards.
// Returns false if no valid combo exists.
inline bool sample_from_range(const Range& range, CardMask dead,
                              core::Card& c1, core::Card& c2,
                              std::mt19937_64& rng) {
    // Pass 1: sum valid weights.
    double total = 0.0;
    for (std::size_t i = 0; i < NUM_COMBOS; ++i) {
        float w = range[i];
        if (w <= 0.0f) continue;
        auto [a, b] = combo_cards(i);
        if (is_dead(dead, a) || is_dead(dead, b)) continue;
        total += w;
    }
    if (total <= 0.0) return false;

    // Pass 2: pick a random point and scan.
    std::uniform_real_distribution<double> dist(0.0, total);
    double target = dist(rng);
    double cumulative = 0.0;

    for (std::size_t i = 0; i < NUM_COMBOS; ++i) {
        float w = range[i];
        if (w <= 0.0f) continue;
        auto [a, b] = combo_cards(i);
        if (is_dead(dead, a) || is_dead(dead, b)) continue;
        cumulative += w;
        if (cumulative > target) {
            c1 = a; c2 = b;
            return true;
        }
    }

    // Floating-point edge case — return last valid combo.
    for (std::size_t i = NUM_COMBOS; i > 0; --i) {
        float w = range[i - 1];
        if (w <= 0.0f) continue;
        auto [a, b] = combo_cards(i - 1);
        if (is_dead(dead, a) || is_dead(dead, b)) continue;
        c1 = a; c2 = b;
        return true;
    }
    return false;
}

// Deal `n` cards that are not in `dead` (Fisher–Yates partial shuffle).
// Updates `dead` to include the dealt cards.
inline void deal_remaining(core::Card* out, int n, CardMask& dead,
                           std::mt19937_64& rng) {
    core::Card avail[52];
    int num_avail = 0;
    for (int c = 0; c < 52; ++c)
        if (!is_dead(dead, static_cast<core::Card>(c)))
            avail[num_avail++] = static_cast<core::Card>(c);

    for (int i = 0; i < n && i < num_avail; ++i) {
        std::uniform_int_distribution<int> d(i, num_avail - 1);
        int j = d(rng);
        std::swap(avail[i], avail[j]);
        out[i] = avail[i];
        dead |= card_bit(avail[i]);
    }
}

// Build an EquityResult from running sums.
inline EquityResult make_result(double sum, double sum_sq,
                                std::size_t n) noexcept {
    EquityResult r;
    if (n == 0) return r;
    r.equity     = sum / static_cast<double>(n);
    r.num_trials = n;
    if (n > 1) {
        double dn   = static_cast<double>(n);
        double var  = (sum_sq - sum * sum / dn) / (dn - 1.0);
        if (var < 0.0) var = 0.0;
        r.std_error = std::sqrt(var / dn);
        r.ci_lower  = r.equity - 1.96 * r.std_error;
        r.ci_upper  = r.equity + 1.96 * r.std_error;
    } else {
        r.ci_lower = r.ci_upper = r.equity;
    }
    return r;
}

// Collect cards that are NOT in `dead` into `out`. Returns count.
inline int available_cards(core::Card* out, CardMask dead) noexcept {
    int n = 0;
    for (int c = 0; c < 52; ++c)
        if (!is_dead(dead, static_cast<core::Card>(c)))
            out[n++] = static_cast<core::Card>(c);
    return n;
}

} // namespace detail

// ============================================================
//  Exact hand-vs-range  (exhaustive over remaining board cards)
//  Efficient for river (0 to deal), turn (1), and flop (2).
// ============================================================

inline EquityResult hand_vs_range_exact(
        core::Hand hero,
        const Range& villain_range,
        const core::Board& board) {

    CardMask base_dead = card_bit(hero.c1) | card_bit(hero.c2)
                       | board_mask(board);
    int remaining = 5 - board.count;

    core::Card avail[52];
    int num_avail = detail::available_cards(avail, base_dead);

    // We enumerate boards and villain combos.
    // Total work ≈ C(avail, remaining) × |villain_combos|.
    double total_weight = 0.0;
    double equity_weight = 0.0;

    // Lambda: given a complete 5-card board, compare hero vs every villain combo.
    auto score_board = [&](const core::Card* full_board, CardMask board_dead) {
        core::HandRank hero_rank =
            detail::eval7(hero.c1, hero.c2, full_board);

        for (std::size_t ci = 0; ci < NUM_COMBOS; ++ci) {
            float w = villain_range[ci];
            if (w <= 0.0f) continue;
            auto [vc1, vc2] = combo_cards(ci);
            if (is_dead(board_dead, vc1) || is_dead(board_dead, vc2))
                continue;

            core::HandRank vr = detail::eval7(vc1, vc2, full_board);
            total_weight += w;
            if (hero_rank > vr)      equity_weight += w;
            else if (hero_rank == vr) equity_weight += 0.5 * w;
        }
    };

    core::Card full_board[5];
    for (int i = 0; i < board.count; ++i)
        full_board[i] = board.cards[i];

    if (remaining == 0) {
        score_board(full_board, base_dead);
    } else if (remaining == 1) {
        for (int a = 0; a < num_avail; ++a) {
            full_board[board.count] = avail[a];
            CardMask bd = base_dead | card_bit(avail[a]);
            score_board(full_board, bd);
        }
    } else if (remaining == 2) {
        for (int a = 0; a < num_avail; ++a) {
            full_board[board.count]     = avail[a];
            CardMask bd1 = base_dead | card_bit(avail[a]);
            for (int b = a + 1; b < num_avail; ++b) {
                full_board[board.count + 1] = avail[b];
                CardMask bd2 = bd1 | card_bit(avail[b]);
                score_board(full_board, bd2);
            }
        }
    } else {
        // 3+ cards to deal — fall through to Monte Carlo externally.
        return EquityResult{};
    }

    EquityResult r;
    if (total_weight > 0.0) {
        r.equity   = equity_weight / total_weight;
        r.ci_lower = r.equity;
        r.ci_upper = r.equity;
    }
    return r;
}

// ============================================================
//  Monte Carlo hand-vs-ranges  (hero hand vs N opponent ranges)
// ============================================================

inline EquityResult hand_vs_ranges_mc(
        core::Hand hero,
        const std::vector<Range>& opponent_ranges,
        const core::Board& board,
        std::size_t num_trials = 10000) {

    auto& rng = detail::thread_rng();

    CardMask base_dead = card_bit(hero.c1) | card_bit(hero.c2)
                       | board_mask(board);
    int board_remaining = 5 - board.count;
    std::size_t num_opps = opponent_ranges.size();

    double sum = 0.0, sum_sq = 0.0;
    std::size_t valid = 0;

    // Per-trial scratch space (avoids allocation inside the loop).
    std::vector<std::pair<core::Card, core::Card>> opp_hands(num_opps);

    for (std::size_t t = 0; t < num_trials; ++t) {
        CardMask trial_dead = base_dead;
        bool ok = true;

        // Sample each opponent's hole cards.
        for (std::size_t i = 0; i < num_opps; ++i) {
            core::Card c1, c2;
            if (!detail::sample_from_range(opponent_ranges[i],
                                           trial_dead, c1, c2, rng)) {
                ok = false;
                break;
            }
            opp_hands[i] = {c1, c2};
            trial_dead |= card_bit(c1) | card_bit(c2);
        }
        if (!ok) continue;

        // Deal remaining board cards.
        core::Card full_board[5];
        for (std::uint8_t i = 0; i < board.count; ++i)
            full_board[i] = board.cards[i];
        detail::deal_remaining(full_board + board.count,
                               board_remaining, trial_dead, rng);

        // Evaluate hero.
        core::HandRank hero_rank =
            detail::eval7(hero.c1, hero.c2, full_board);

        // Compare against every opponent.
        int tied_with_hero = 1;
        bool hero_best = true;
        for (std::size_t i = 0; i < num_opps; ++i) {
            auto [oc1, oc2] = opp_hands[i];
            core::HandRank opp_rank = detail::eval7(oc1, oc2, full_board);
            if (opp_rank > hero_rank) { hero_best = false; break; }
            if (opp_rank == hero_rank) ++tied_with_hero;
        }

        double eq = hero_best ? (1.0 / tied_with_hero) : 0.0;
        sum    += eq;
        sum_sq += eq * eq;
        ++valid;
    }

    return detail::make_result(sum, sum_sq, valid);
}

// ============================================================
//  Auto-dispatch hand-vs-range (exact when ≤ 2 cards to deal)
// ============================================================

inline EquityResult hand_vs_range(
        core::Hand hero,
        const Range& villain_range,
        const core::Board& board,
        std::size_t mc_trials = 10000) {

    if (board.count >= 3) {
        return hand_vs_range_exact(hero, villain_range, board);
    }
    return hand_vs_ranges_mc(hero, {villain_range}, board, mc_trials);
}

// Multi-opponent convenience (always Monte Carlo).
inline EquityResult hand_vs_ranges(
        core::Hand hero,
        const std::vector<Range>& opponent_ranges,
        const core::Board& board,
        std::size_t mc_trials = 10000) {
    return hand_vs_ranges_mc(hero, opponent_ranges, board, mc_trials);
}

// ============================================================
//  Range-vs-range: per-combo equities for range_a against range_b
//
//  On a complete board this is exact and very fast (pairwise
//  integer comparison of pre-evaluated hand ranks).
// ============================================================

inline std::array<double, NUM_COMBOS> range_vs_range(
        const Range& range_a,
        const Range& range_b,
        const core::Board& board,
        std::size_t mc_trials_per_combo = 1000) {

    std::array<double, NUM_COMBOS> equities;
    equities.fill(0.0);

    CardMask bm = board_mask(board);

    if (board.count == 5) {
        // ----- Exact river evaluation -----
        // Pre-evaluate all range_b combos once.
        struct VillCombo {
            core::Card c1, c2;
            core::HandRank rank;
            float weight;
        };
        std::vector<VillCombo> vcombos;
        vcombos.reserve(range_b.count());

        for (std::size_t i = 0; i < NUM_COMBOS; ++i) {
            float w = range_b[i];
            if (w <= 0.0f) continue;
            auto [c1, c2] = combo_cards(i);
            if (is_dead(bm, c1) || is_dead(bm, c2)) continue;
            core::HandRank r = detail::eval7(c1, c2, board.cards.data());
            vcombos.push_back({c1, c2, r, w});
        }

        for (std::size_t i = 0; i < NUM_COMBOS; ++i) {
            float wa = range_a[i];
            if (wa <= 0.0f) continue;
            auto [ac1, ac2] = combo_cards(i);
            if (is_dead(bm, ac1) || is_dead(bm, ac2)) continue;

            core::HandRank ar = detail::eval7(ac1, ac2, board.cards.data());

            double tw = 0.0, ww = 0.0, ew = 0.0;
            for (auto& vc : vcombos) {
                if (vc.c1 == ac1 || vc.c1 == ac2 ||
                    vc.c2 == ac1 || vc.c2 == ac2) continue;
                tw += vc.weight;
                if (ar > vc.rank)      ww += vc.weight;
                else if (ar == vc.rank) ew += vc.weight;
            }
            if (tw > 0.0)
                equities[i] = (ww + 0.5 * ew) / tw;
        }
    } else {
        // ----- Monte Carlo fallback -----
        for (std::size_t i = 0; i < NUM_COMBOS; ++i) {
            if (range_a[i] <= 0.0f) continue;
            auto [c1, c2] = combo_cards(i);
            if (is_dead(bm, c1) || is_dead(bm, c2)) continue;

            core::Hand hero{c1, c2};
            auto res = hand_vs_ranges_mc(hero, {range_b}, board,
                                         mc_trials_per_combo);
            equities[i] = res.equity;
        }
    }

    return equities;
}

// ============================================================
//  Overall equity of range_a vs range_b (Monte Carlo)
// ============================================================

inline EquityResult range_equity(
        const Range& range_a,
        const Range& range_b,
        const core::Board& board,
        std::size_t num_trials = 10000) {

    auto& rng = detail::thread_rng();

    CardMask bm = board_mask(board);
    int board_remaining = 5 - board.count;

    double sum = 0.0, sum_sq = 0.0;
    std::size_t valid = 0;

    for (std::size_t t = 0; t < num_trials; ++t) {
        CardMask trial_dead = bm;

        core::Card a1, a2;
        if (!detail::sample_from_range(range_a, trial_dead,
                                       a1, a2, rng)) continue;
        trial_dead |= card_bit(a1) | card_bit(a2);

        core::Card b1, b2;
        if (!detail::sample_from_range(range_b, trial_dead,
                                       b1, b2, rng)) continue;
        trial_dead |= card_bit(b1) | card_bit(b2);

        core::Card full_board[5];
        for (std::uint8_t i = 0; i < board.count; ++i)
            full_board[i] = board.cards[i];
        detail::deal_remaining(full_board + board.count,
                               board_remaining, trial_dead, rng);

        core::HandRank ra = detail::eval7(a1, a2, full_board);
        core::HandRank rb = detail::eval7(b1, b2, full_board);

        double eq = 0.0;
        if (ra > rb)      eq = 1.0;
        else if (ra == rb) eq = 0.5;

        sum    += eq;
        sum_sq += eq * eq;
        ++valid;
    }

    return detail::make_result(sum, sum_sq, valid);
}

} // namespace equity
