// UI backend: reads simple text protocol from stdin, writes recommendation to stdout.
// Build with: c++ -std=c++17 -O2 -I.. ui/backend.cpp -o poker-ui-backend
// (Link with the rest of the solver if you have a single translation unit or library.)

#include "ui/state_builder.hpp"
#include "solver/solver.hpp"
#include "solver/query.hpp"
#include "equity/equity_calculator.hpp"
#include "equity/range.hpp"
#include "game/action.hpp"

#include <algorithm>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

static bool g_deal_mode = false;

namespace {

using namespace game;

game::ActionType parse_action_type(const std::string& s) {
    if (s == "Fold") return ActionType::Fold;
    if (s == "Check") return ActionType::Check;
    if (s == "Call") return ActionType::Call;
    if (s == "Bet") return ActionType::Bet;
    if (s == "Raise") return ActionType::Raise;
    if (s == "AllIn") return ActionType::AllIn;
    return ActionType::Fold; // fallback
}

std::string action_type_str(ActionType t) {
    switch (t) {
        case ActionType::Fold: return "Fold";
        case ActionType::Check: return "Check";
        case ActionType::Call: return "Call";
        case ActionType::Bet: return "Bet";
        case ActionType::Raise: return "Raise";
        case ActionType::AllIn: return "AllIn";
    }
    return "Fold";
}

std::optional<core::Card> parse_card(const std::string& s) {
    if (s.size() < 2) return std::nullopt;
    return equity::card_from_string(std::string_view(s.data(), s.size()));
}

bool parse_input(std::istream& in, ui::UIInput& input, std::string& err) {
    std::string line;
    input = ui::UIInput{};
    input.starting_stacks = {20000, 20000}; // default
    input.blinds = game::Blinds{100, 200, 0};

    while (std::getline(in, line)) {
        std::istringstream ss(line);
        std::string cmd;
        if (!(ss >> cmd)) continue;
        if (cmd == "go" || cmd == "end") break;
        if (cmd == "villain_act") { input.villain_act = true; break; }
        if (cmd == "deal") { g_deal_mode = true; break; }

        if (cmd == "num_players") {
            int n; if (!(ss >> n) || n < 2 || n > 9) { err = "bad num_players"; return false; }
            input.num_players = static_cast<std::uint8_t>(n);
        } else if (cmd == "stack") {
            int i, amt; if (!(ss >> i >> amt) || i < 0 || i >= 9) { err = "bad stack"; return false; }
            input.starting_stacks[static_cast<std::size_t>(i)] = static_cast<std::uint32_t>(amt);
        } else if (cmd == "blinds") {
            int sb, bb, ante = 0;
            if (!(ss >> sb >> bb)) { err = "bad blinds"; return false; }
            ss >> ante;
            input.blinds = game::Blinds{static_cast<std::uint32_t>(sb),
                                        static_cast<std::uint32_t>(bb),
                                        static_cast<std::uint32_t>(ante)};
        } else if (cmd == "dealer") {
            int d; if (!(ss >> d) || d < 0) { err = "bad dealer"; return false; }
            input.dealer_position = static_cast<std::uint8_t>(d);
        } else if (cmd == "hero_seat") {
            int h; if (!(ss >> h) || h < 0) { err = "bad hero_seat"; return false; }
            input.hero_seat = static_cast<std::uint8_t>(h);
        } else if (cmd == "hole") {
            std::string c1, c2;
            if (!(ss >> c1 >> c2)) { err = "need two hole cards"; return false; }
            auto card1 = parse_card(c1);
            auto card2 = parse_card(c2);
            if (!card1 || !card2) { err = "invalid hole cards"; return false; }
            input.hero_hand = core::Hand{*card1, *card2};
        } else if (cmd == "board") {
            std::string c;
            while (ss >> c) {
                auto card = parse_card(c);
                if (!card) { err = "invalid board card " + c; return false; }
                input.board_cards.push_back(*card);
            }
        } else if (cmd == "action") {
            int p; std::string type_str; std::uint32_t amount = 0;
            if (!(ss >> p >> type_str)) { err = "bad action line"; return false; }
            if (type_str == "Bet" || type_str == "Raise" || type_str == "AllIn")
                ss >> amount;
            game::Action action;
            action.type = parse_action_type(type_str);
            action.amount = amount;
            input.actions.emplace_back(static_cast<std::uint8_t>(p), action);
        } else if (cmd == "samples") {
            int n; if (!(ss >> n) || n < 1) { err = "bad samples"; return false; }
            input.samples = static_cast<std::size_t>(std::min(n, 10000));
        } else if (cmd == "bucketing") {
            std::string onoff;
            if (!(ss >> onoff)) { err = "bucketing requires on|off"; return false; }
            if (onoff == "on") input.use_bucketing = true;
            else if (onoff == "off") input.use_bucketing = false;
            else { err = "bucketing must be on or off"; return false; }
        } else if (cmd == "pruning") {
            std::string onoff;
            if (!(ss >> onoff)) { err = "pruning requires on|off"; return false; }
            if (onoff == "on") input.prune_tree = true;
            else if (onoff == "off") input.prune_tree = false;
            else { err = "pruning must be on or off"; return false; }
        } else if (cmd == "villain_range") {
            std::string rest;
            std::getline(ss, rest);
            while (!rest.empty() && rest.front() == ' ') rest.erase(0, 1);
            input.villain_range_str = rest;
        }
    }

    return true;
}

void write_action(std::ostream& out, const game::Action& a, double ev) {
    out << "action " << action_type_str(a.type);
    if (a.amount > 0) out << " " << a.amount;
    out << " ev " << ev << "\n";
}

} // namespace

int main() {
    g_deal_mode = false;
    std::string err;
    ui::UIInput input;
    if (!parse_input(std::cin, input, err)) {
        std::cerr << "parse error: " << err << "\n";
        std::cout << "error " << err << "\n";
        return 1;
    }

    auto state_opt = ui::build_state_from_input(input);
    if (!state_opt) {
        auto n_opt = ui::get_cards_to_deal(input);
        if (n_opt && g_deal_mode) {
            equity::CardMask used = equity::card_bit(input.hero_hand.c1)
                                 | equity::card_bit(input.hero_hand.c2);
            for (const auto c : input.board_cards)
                used |= equity::card_bit(c);
            std::vector<core::Card> avail;
            for (int c = 0; c < 52; ++c) {
                core::Card card = static_cast<core::Card>(c);
                if (!equity::is_dead(used, card)) avail.push_back(card);
            }
            std::mt19937_64 rng(static_cast<std::uint64_t>(std::random_device{}()));
            int n = *n_opt;
            if (static_cast<std::size_t>(n) <= avail.size()) {
                std::shuffle(avail.begin(), avail.end(), rng);
                std::cout << "dealt_cards";
                for (int i = 0; i < n; ++i)
                    std::cout << " " << equity::card_to_string(avail[i]);
                std::cout << "\n";
            } else {
                std::cout << "error cannot deal\n";
            }
            return 0;
        }
        std::cout << "error failed to build state\n";
        return 1;
    }

    game::GameState state = *state_opt;

    if (state.hand_over) {
        std::cout << "error hand already over\n";
        return 1;
    }
    if (!state.is_betting()) {
        std::cout << "error not a decision state (no one to act)\n";
        return 1;
    }

    std::array<std::optional<core::Hand>, game::max_players> hole_cards;
    for (std::uint8_t i = 0; i < state.num_players; ++i)
        hole_cards[i] = state.hole_cards[i];

    equity::Range villain_range = equity::Range::full();
    if (!input.villain_range_str.empty()) {
        auto parsed = equity::parse_range(
            std::string_view(input.villain_range_str.data(),
                             input.villain_range_str.size()));
        if (parsed) villain_range = *parsed;
    }
    std::array<core::Card, 7> dead_cards;
    int nd = 0;
    dead_cards[nd++] = input.hero_hand.c1;
    dead_cards[nd++] = input.hero_hand.c2;
    for (std::uint8_t i = 0; i < state.board.count; ++i)
        dead_cards[nd++] = state.board.cards[i];
    villain_range.remove_blockers(dead_cards.data(), nd);

    solver::SolverConfig config;
    config.prune_tree = input.prune_tree;

    solver::Solver solver(config);
    solver::BucketProvider bucket_fn;
    if (input.use_bucketing) {
        solver.use_preflop_only();
        bucket_fn = solver::make_preflop_bucket_provider();
    } else {
        solver.use_no_bucketing();
        bucket_fn = solver::make_no_bucket_provider();
    }

    // Use randomness by default; optionally allow reproducibility via a provided seed.
    std::mt19937_64 rng;
    rng.seed(static_cast<std::uint64_t>(std::random_device{}()));

    // Train/refine CFR on the current (sub)game so `store` has meaningful
    // average strategy instead of being empty/uniform.
    //
    // We reuse `samples` as the CFR iteration budget for now, so increasing
    // the UI "Samples" value improves convergence across repeated solves.
    if (input.samples > 0) {
        // External sampling CFR converges slowly; train for more
        // iterations than we spend on EV evaluation traversals.
        const std::size_t train_iters =
            std::min<std::size_t>(input.samples * 10, 200000);
        solver.solve_subgame_from_state(state, train_iters, rng, &villain_range);
    }

    auto rec = solver::get_root_recommendation(
        state, hole_cards,
        bucket_fn,
        config,
        &solver.store(),
        rng,
        input.samples,
        &villain_range);

    if (!rec) {
        std::cout << "error no recommendation\n";
        return 1;
    }

    if (input.villain_act) {
        std::discrete_distribution<std::size_t> dist(rec->strategy.begin(),
                                                     rec->strategy.end());
        std::size_t a = dist(rng);
        std::cout << "villain_action " << action_type_str(rec->actions[a].type);
        if (rec->actions[a].amount > 0) std::cout << " " << rec->actions[a].amount;
        std::cout << "\n";
        return 0;
    }

    std::cout << "acting_player " << static_cast<int>(state.acting_player) << "\n";

    for (std::size_t a = 0; a < rec->actions.size(); ++a)
        write_action(std::cout, rec->actions[a], rec->action_evs[a]);

    std::cout << "strategy";
    for (std::size_t a = 0; a < rec->actions.size(); ++a) {
        std::cout << " " << action_type_str(rec->actions[a].type);
        if (rec->actions[a].amount > 0) std::cout << " " << rec->actions[a].amount;
        std::cout << " " << rec->strategy[a];
    }
    std::cout << "\n";

    auto eq_result = equity::hand_vs_range(
        input.hero_hand, villain_range, state.board, 2000);
    std::cout << "equity " << eq_result.equity << "\n";

    std::cout << "range_estimate full\n";

    return 0;
}
