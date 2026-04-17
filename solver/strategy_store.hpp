#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "info_set.hpp"

namespace solver {

// ============================================================
//  Regret and strategy storage per information set
// ============================================================
//
//  Each info set has:
//  - regret[action]: cumulative counterfactual regret for each action
//  - strategy_sum[action]: cumulative strategy (for average strategy / Nash)
//
//  Regret matching: current strategy proportional to max(0, regret[a]).
//  Average strategy converges to a Nash equilibrium.

struct InfoSetData {
    std::vector<double> regret;
    std::vector<double> strategy_sum;

    std::size_t num_actions() const noexcept {
        return regret.size();
    }

    // Regret-matching strategy: sigma[a] \propto max(0, regret[a]).
    // Writes n probabilities into out (n must equal regret.size()).
    void get_strategy_into(double* out, std::size_t n) const {
        double normalizer = 0.0;
        for (std::size_t a = 0; a < n; ++a) {
            out[a] = std::max(0.0, regret[a]);
            normalizer += out[a];
        }
        if (normalizer > 1e-12) {
            for (std::size_t a = 0; a < n; ++a)
                out[a] /= normalizer;
        } else {
            double u = 1.0 / static_cast<double>(n);
            for (std::size_t a = 0; a < n; ++a)
                out[a] = u;
        }
    }

    // Average strategy (normalized strategy_sum) — converges to Nash.
    void get_average_strategy_into(double* out, std::size_t n) const {
        double total = 0.0;
        for (std::size_t a = 0; a < n; ++a)
            total += strategy_sum[a];
        if (total > 1e-12) {
            const double alpha_frac = 1e-2;
            const double alpha = alpha_frac * total / static_cast<double>(n);
            const double denom = total + alpha * static_cast<double>(n);
            for (std::size_t a = 0; a < n; ++a)
                out[a] = (strategy_sum[a] + alpha) / denom;
        } else {
            double u = 1.0 / static_cast<double>(n);
            for (std::size_t a = 0; a < n; ++a)
                out[a] = u;
        }
    }

    // Regret-matching strategy: sigma[a] \propto max(0, regret[a]).
    // Returns probabilities that sum to 1; uniform if all regrets <= 0.
    std::vector<double> get_strategy() const {
        std::vector<double> s(regret.size(), 0.0);
        get_strategy_into(s.data(), regret.size());
        return s;
    }

    // Average strategy (normalized strategy_sum) — converges to Nash.
    std::vector<double> get_average_strategy() const {
        std::vector<double> s(strategy_sum.size(), 0.0);
        get_average_strategy_into(s.data(), strategy_sum.size());
        return s;
    }
};

// ============================================================
//  Strategy store: map from info set key to data
// ============================================================

class StrategyStore {
public:
    using Map = std::unordered_map<InfoSetKey, InfoSetData>;

    InfoSetData& get_or_create(InfoSetKey key, std::size_t num_actions) {
        auto it = data_.find(key);
        if (it != data_.end() && it->second.num_actions() != num_actions) {
            // 64-bit key collision or prior bug: cannot reuse this slot.
            data_.erase(it);
            it = data_.end();
        }
        if (it == data_.end()) {
            InfoSetData d;
            d.regret.resize(num_actions, 0.0);
            d.strategy_sum.resize(num_actions, 0.0);
            it = data_.emplace(key, std::move(d)).first;
        }
        return it->second;
    }

    const InfoSetData* get(InfoSetKey key) const noexcept {
        auto it = data_.find(key);
        return it == data_.end() ? nullptr : &it->second;
    }

    InfoSetData* get(InfoSetKey key) noexcept {
        auto it = data_.find(key);
        return it == data_.end() ? nullptr : &it->second;
    }

    std::size_t size() const noexcept { return data_.size(); }

    const Map& data() const noexcept { return data_; }
    Map& data() noexcept { return data_; }

    void clear() { data_.clear(); }

private:
    Map data_;
};

} // namespace solver
