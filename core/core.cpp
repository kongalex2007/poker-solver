#include "core/card.hpp"
#include "core/hand_evaluator.hpp"

int main() {
    core::Deck deck;
    deck.shuffle();

    core::Card cards[7];
    for (int i = 0; i < 7; ++i) {
        cards[i] = deck.deal();
    }

    core::HandRank rank = core::evaluate(cards, 7);
    (void)rank; // placeholder use

    return 0;
}

