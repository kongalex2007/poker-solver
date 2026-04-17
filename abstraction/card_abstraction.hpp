#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#include "../core/card.hpp"
#include "../core/hand_evaluator.hpp"
#include "../equity/equity_calculator.hpp"
#include "../equity/range.hpp"

namespace abstraction {

// ============================================================
//  Preflop: 169 canonical hand classes
// ============================================================
//
//  Pairs:   [0,  12]  — 22 through AA  (index = rank)
//  Suited:  [13, 90]  — 32s through AKs
//  Offsuit: [91, 168] — 32o through AKo
//
//  For non-pair hands with high > low:
//    tri(high, low) = high*(high-1)/2 + low
//    suited  index  = 13 + tri
//    offsuit index  = 91 + tri

constexpr std::size_t NUM_PREFLOP_CLASSES = 169;

inline std::size_t preflop_hand_class(core::Card c1,
                                      core::Card c2) noexcept {
    core::Rank r1 = core::card_rank(c1);
    core::Rank r2 = core::card_rank(c2);
    core::Rank high = std::max(r1, r2);
    core::Rank low  = std::min(r1, r2);

    if (high == low) return static_cast<std::size_t>(high);

    std::size_t tri = static_cast<std::size_t>(high) * (high - 1) / 2 + low;
    bool suited = (core::card_suit(c1) == core::card_suit(c2));
    return suited ? (13 + tri) : (91 + tri);
}

namespace detail {

inline std::pair<core::Rank, core::Rank>
decode_triangular(std::size_t tri) noexcept {
    core::Rank high = 1;
    while (static_cast<std::size_t>(high + 1) * high / 2 <= tri)
        ++high;
    core::Rank low = static_cast<core::Rank>(
        tri - static_cast<std::size_t>(high) * (high - 1) / 2);
    return {high, low};
}

} // namespace detail

inline std::string preflop_class_name(std::size_t cls) {
    if (cls < 13) {
        char r = equity::rank_to_char(static_cast<core::Rank>(cls));
        return {r, r};
    }

    char suffix;
    std::size_t tri;
    if (cls < 91) {
        tri = cls - 13;
        suffix = 's';
    } else {
        tri = cls - 91;
        suffix = 'o';
    }

    auto [high, low] = detail::decode_triangular(tri);
    return {equity::rank_to_char(high), equity::rank_to_char(low), suffix};
}

// ============================================================
//  Equity histogram
// ============================================================

constexpr std::size_t HISTOGRAM_BINS = 50;

struct EquityHistogram {
    std::array<float, HISTOGRAM_BINS> bins{};

    void add_sample(float equity) noexcept {
        int b = static_cast<int>(equity * HISTOGRAM_BINS);
        if (b >= static_cast<int>(HISTOGRAM_BINS)) b = HISTOGRAM_BINS - 1;
        if (b < 0) b = 0;
        bins[b] += 1.0f;
    }

    void normalize() noexcept {
        float sum = 0.0f;
        for (float v : bins) sum += v;
        if (sum > 0.0f)
            for (float& v : bins) v /= sum;
    }
};

// ============================================================
//  Distance metrics
// ============================================================

enum class DistanceMetric : std::uint8_t { L2, EMD };

inline float histogram_l2(const EquityHistogram& a,
                           const EquityHistogram& b) noexcept {
    float sum = 0.0f;
    for (std::size_t i = 0; i < HISTOGRAM_BINS; ++i) {
        float d = a.bins[i] - b.bins[i];
        sum += d * d;
    }
    return std::sqrt(sum);
}

// Earth Mover's Distance for 1-D histograms: L1 between CDFs.
inline float histogram_emd(const EquityHistogram& a,
                            const EquityHistogram& b) noexcept {
    float running = 0.0f;
    float sum     = 0.0f;
    for (std::size_t i = 0; i < HISTOGRAM_BINS; ++i) {
        running += a.bins[i] - b.bins[i];
        sum += std::abs(running);
    }
    return sum;
}

inline float histogram_distance(const EquityHistogram& a,
                                 const EquityHistogram& b,
                                 DistanceMetric metric) noexcept {
    return (metric == DistanceMetric::EMD) ? histogram_emd(a, b)
                                           : histogram_l2(a, b);
}

// ============================================================
//  Hand strength against a uniform opponent range
//  (complete 5-card board required)
// ============================================================

namespace detail {

inline float hand_strength_vs_uniform(
        core::Card h1, core::Card h2,
        const core::Card* board5,
        equity::CardMask dead) noexcept {
    core::HandRank hero = equity::detail::eval7(h1, h2, board5);

    int wins = 0, ties = 0, total = 0;
    for (int i = 0; i < 52; ++i) {
        if (equity::is_dead(dead, static_cast<core::Card>(i))) continue;
        for (int j = i + 1; j < 52; ++j) {
            if (equity::is_dead(dead, static_cast<core::Card>(j))) continue;
            core::HandRank opp = equity::detail::eval7(
                static_cast<core::Card>(i),
                static_cast<core::Card>(j), board5);
            ++total;
            if (hero > opp)      ++wins;
            else if (hero == opp) ++ties;
        }
    }
    if (total == 0) return 0.5f;
    return (static_cast<float>(wins) + 0.5f * static_cast<float>(ties))
           / static_cast<float>(total);
}

} // namespace detail

// ============================================================
//  Compute equity histogram for a hand on a board
// ============================================================
//
//  River  (0 cards to deal): single equity sample (exact).
//  Turn   (1 card to deal):  enumerate all river cards.
//  Flop+  (2+ cards to deal): Monte Carlo board completions.

struct HistogramConfig {
    std::size_t num_rollouts{500};
};

inline EquityHistogram compute_equity_histogram(
        core::Card h1, core::Card h2,
        const core::Board& board,
        const HistogramConfig& config = {}) {
    EquityHistogram hist;
    equity::CardMask base_dead =
        equity::card_bit(h1) | equity::card_bit(h2)
        | equity::board_mask(board);
    int remaining = 5 - board.count;

    if (remaining == 0) {
        hist.add_sample(detail::hand_strength_vs_uniform(
            h1, h2, board.cards.data(), base_dead));
        hist.normalize();
        return hist;
    }

    if (remaining == 1) {
        for (int c = 0; c < 52; ++c) {
            auto card = static_cast<core::Card>(c);
            if (equity::is_dead(base_dead, card)) continue;

            core::Card full[5];
            for (int i = 0; i < 4; ++i) full[i] = board.cards[i];
            full[4] = card;

            equity::CardMask dead = base_dead | equity::card_bit(card);
            hist.add_sample(detail::hand_strength_vs_uniform(
                h1, h2, full, dead));
        }
    } else {
        auto& rng = equity::detail::thread_rng();

        for (std::size_t s = 0; s < config.num_rollouts; ++s) {
            equity::CardMask trial_dead = base_dead;
            core::Card extra[5];
            equity::detail::deal_remaining(extra, remaining,
                                           trial_dead, rng);

            core::Card full[5];
            for (int i = 0; i < board.count; ++i)
                full[i] = board.cards[i];
            for (int i = 0; i < remaining; ++i)
                full[board.count + i] = extra[i];

            hist.add_sample(detail::hand_strength_vs_uniform(
                h1, h2, full, trial_dead));
        }
    }

    hist.normalize();
    return hist;
}

// ============================================================
//  K-means clustering on equity histograms
// ============================================================

namespace detail {

// K-means++ initialization.
inline std::vector<EquityHistogram> kmeans_pp_init(
        const std::vector<EquityHistogram>& data,
        std::size_t k,
        DistanceMetric metric,
        std::mt19937_64& rng) {
    std::vector<EquityHistogram> centroids;
    centroids.reserve(k);

    std::uniform_int_distribution<std::size_t> first(0, data.size() - 1);
    centroids.push_back(data[first(rng)]);

    std::vector<float> min_dist_sq(data.size(),
                                   std::numeric_limits<float>::max());

    for (std::size_t c = 1; c < k; ++c) {
        float total = 0.0f;
        for (std::size_t i = 0; i < data.size(); ++i) {
            float d = histogram_distance(data[i], centroids.back(), metric);
            float d2 = d * d;
            if (d2 < min_dist_sq[i]) min_dist_sq[i] = d2;
            total += min_dist_sq[i];
        }

        std::uniform_real_distribution<float> pick(0.0f, total);
        float target = pick(rng);
        float cum = 0.0f;
        std::size_t chosen = data.size() - 1;
        for (std::size_t i = 0; i < data.size(); ++i) {
            cum += min_dist_sq[i];
            if (cum >= target) { chosen = i; break; }
        }
        centroids.push_back(data[chosen]);
    }
    return centroids;
}

inline void assign_clusters(
        const std::vector<EquityHistogram>& data,
        const std::vector<EquityHistogram>& centroids,
        DistanceMetric metric,
        std::vector<std::uint16_t>& out) {
    for (std::size_t i = 0; i < data.size(); ++i) {
        float best_d = std::numeric_limits<float>::max();
        std::uint16_t best = 0;
        for (std::uint16_t j = 0;
             j < static_cast<std::uint16_t>(centroids.size()); ++j) {
            float d = histogram_distance(data[i], centroids[j], metric);
            if (d < best_d) { best_d = d; best = j; }
        }
        out[i] = best;
    }
}

inline std::vector<EquityHistogram> compute_centroids(
        const std::vector<EquityHistogram>& data,
        const std::vector<std::uint16_t>& assignments,
        std::size_t k,
        std::mt19937_64& rng) {
    std::vector<EquityHistogram> centroids(k);
    std::vector<std::size_t> counts(k, 0);

    for (std::size_t i = 0; i < data.size(); ++i) {
        auto c = assignments[i];
        for (std::size_t b = 0; b < HISTOGRAM_BINS; ++b)
            centroids[c].bins[b] += data[i].bins[b];
        ++counts[c];
    }

    for (std::size_t c = 0; c < k; ++c) {
        if (counts[c] > 0) {
            float inv = 1.0f / static_cast<float>(counts[c]);
            for (std::size_t b = 0; b < HISTOGRAM_BINS; ++b)
                centroids[c].bins[b] *= inv;
        } else {
            // Re-seed empty cluster with a random data point.
            std::uniform_int_distribution<std::size_t> d(0, data.size() - 1);
            centroids[c] = data[d(rng)];
        }
    }
    return centroids;
}

} // namespace detail

inline std::vector<std::uint16_t> cluster_histograms(
        const std::vector<EquityHistogram>& data,
        std::size_t k,
        DistanceMetric metric = DistanceMetric::EMD,
        std::size_t max_iters = 100) {
    if (data.empty() || k == 0) return {};

    if (k >= data.size()) {
        std::vector<std::uint16_t> a(data.size());
        std::iota(a.begin(), a.end(), static_cast<std::uint16_t>(0));
        return a;
    }

    auto& rng = equity::detail::thread_rng();
    auto centroids = detail::kmeans_pp_init(data, k, metric, rng);

    std::vector<std::uint16_t> assignments(data.size());
    detail::assign_clusters(data, centroids, metric, assignments);

    for (std::size_t iter = 0; iter < max_iters; ++iter) {
        centroids = detail::compute_centroids(data, assignments, k, rng);

        std::vector<std::uint16_t> next(data.size());
        detail::assign_clusters(data, centroids, metric, next);

        if (next == assignments) break;
        assignments = std::move(next);
    }

    return assignments;
}

// ============================================================
//  Postflop bucket computation
// ============================================================

struct BucketConfig {
    std::size_t num_buckets{200};
    std::size_t num_rollouts{500};
    DistanceMetric metric{DistanceMetric::EMD};
    std::size_t kmeans_max_iters{100};
};

struct PostflopBuckets {
    static constexpr std::uint16_t INVALID =
        std::numeric_limits<std::uint16_t>::max();

    std::array<std::uint16_t, equity::NUM_COMBOS> mapping;
    std::size_t num_buckets{0};

    PostflopBuckets() { mapping.fill(INVALID); }
};

inline PostflopBuckets compute_postflop_buckets(
        const core::Board& board,
        const BucketConfig& config) {
    PostflopBuckets result;
    equity::CardMask dead = equity::board_mask(board);

    HistogramConfig hcfg;
    hcfg.num_rollouts = config.num_rollouts;

    std::vector<std::size_t> valid_idx;
    std::vector<EquityHistogram> histograms;
    valid_idx.reserve(equity::NUM_COMBOS);
    histograms.reserve(equity::NUM_COMBOS);

    for (std::size_t ci = 0; ci < equity::NUM_COMBOS; ++ci) {
        auto [c1, c2] = equity::combo_cards(ci);
        if (equity::is_dead(dead, c1) || equity::is_dead(dead, c2))
            continue;
        valid_idx.push_back(ci);
        histograms.push_back(
            compute_equity_histogram(c1, c2, board, hcfg));
    }

    if (valid_idx.empty()) return result;

    std::size_t k = std::min(config.num_buckets, valid_idx.size());
    auto assignments = cluster_histograms(
        histograms, k, config.metric, config.kmeans_max_iters);

    result.num_buckets = k;
    for (std::size_t i = 0; i < valid_idx.size(); ++i)
        result.mapping[valid_idx[i]] = assignments[i];

    return result;
}

// ============================================================
//  CardAbstraction — convenience wrapper
// ============================================================

class CardAbstraction {
public:
    struct Config {
        std::size_t flop_buckets{200};
        std::size_t turn_buckets{200};
        std::size_t river_buckets{200};
        std::size_t rollouts{500};
        DistanceMetric metric{DistanceMetric::EMD};
        std::size_t kmeans_max_iters{100};
    };

    CardAbstraction() = default;
    explicit CardAbstraction(const Config& cfg) : config_(cfg) {}

    static std::uint16_t preflop_bucket(core::Card c1,
                                        core::Card c2) noexcept {
        return static_cast<std::uint16_t>(preflop_hand_class(c1, c2));
    }

    void build(const core::Board& board) {
        BucketConfig bcfg;
        bcfg.num_rollouts     = config_.rollouts;
        bcfg.metric           = config_.metric;
        bcfg.kmeans_max_iters = config_.kmeans_max_iters;

        switch (board.count) {
            case 3: bcfg.num_buckets = config_.flop_buckets;  break;
            case 4: bcfg.num_buckets = config_.turn_buckets;  break;
            case 5: bcfg.num_buckets = config_.river_buckets; break;
            default: return;
        }

        buckets_ = compute_postflop_buckets(board, bcfg);
        board_   = board;
        built_   = true;
    }

    std::uint16_t bucket(core::Card c1, core::Card c2) const noexcept {
        return built_ ? buckets_.mapping[equity::combo_index(c1, c2)]
                      : PostflopBuckets::INVALID;
    }

    std::size_t num_buckets() const noexcept {
        return built_ ? buckets_.num_buckets : 0;
    }

    bool is_built() const noexcept { return built_; }
    const core::Board& board() const noexcept { return board_; }

private:
    Config config_;
    PostflopBuckets buckets_;
    core::Board board_;
    bool built_{false};
};

} // namespace abstraction
