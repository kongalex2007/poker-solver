# Poker Solver — User Interface

Web UI and CLI backend for entering a hand and receiving:

- **Recommended action with EV** for each option (fold / call / raise to X)
- **Equity** against estimated opponent range
- **Opponent range estimate** (currently full range minus dead cards; can be narrowed by actions in future)
- **Strategy** — probability distribution over actions (from blueprint or uniform)

## No image resources required

Cards are shown as text (e.g. `As`, `Kh`, `7c`). No card images or sprites are needed. If you want card images later, you can add a sprite sheet or SVG set and map `rank + suit` to assets.

## Build and run

### 1. Build the C++ backend

From the repository root:

```bash
make -f ui/Makefile
```

This produces `poker-ui-backend` in the repo root.

### 2. Start the web server

```bash
cd ui && node server.js [port]
```

Default port is 3000. Open http://localhost:3000.

### 3. Use the UI

- **Game setup**: number of players, stacks, blinds, dealer, hero seat.
- **Hero & board**: hole cards (e.g. `As Kh`), board if any (e.g. `7c 8d 9h`).
- **Action history**: add each action in order — player index, type (Fold / Check / Call / Bet / Raise / AllIn), and for Bet/Raise the amount (e.g. raise to 400).
- Click **Solve** to get recommendation, EVs, equity, and strategy.

## Backend protocol (for integration)

The backend reads from stdin and writes to stdout.

**Input (line-based):**

- `num_players N`
- `stack <index> <chips>` (per player)
- `blinds <sb> <bb> [ante]`
- `dealer <seat>`
- `hero_seat <seat>`
- `hole <card> <card>` (e.g. `hole As Kh`)
- `board <card> ...` (optional)
- `action <player> <Type> [amount]` (repeat for each action)
- `go` — run solver

**Output:**

- `action <Type> [amount] ev <value>` (per legal action)
- `strategy <Type> [amount] <prob> ...`
- `equity <0-1>`
- `range_estimate full` (or future narrowed description)
- `error <message>` on failure

## Optional: pre-solved blueprint

To use a pre-trained strategy (e.g. from running the solver offline), extend the backend to load a strategy file and pass that store into `get_root_recommendation`. Currently the backend uses an empty store (uniform strategy at unknown info sets).
