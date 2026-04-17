(function () {
  const numPlayersEl = document.getElementById('num_players');
  const dealerEl = document.getElementById('dealer');
  const heroSeatEl = document.getElementById('hero_seat');
  const samplesEl = document.getElementById('samples');
  const useBucketingEl = document.getElementById('use_bucketing');
  const pruneTreeEl = document.getElementById('prune_tree');
  const sbEl = document.getElementById('sb');
  const bbEl = document.getElementById('bb');
  const anteEl = document.getElementById('ante');
  const stacksEl = document.getElementById('stacks');
  const holeCardsEl = document.getElementById('hole_cards');
  const boardEl = document.getElementById('board');
  const actionListEl = document.getElementById('action_list');
  const newPlayerEl = document.getElementById('new_player');
  const newTypeEl = document.getElementById('new_type');
  const newAmountEl = document.getElementById('new_amount');
  const addActionBtn = document.getElementById('add_action_btn');
  const solveBtn = document.getElementById('solve_btn');
  const clearBtn = document.getElementById('clear_btn');
  const outputSection = document.getElementById('output_section');
  const errorMsg = document.getElementById('error_msg');
  const actionsEvEl = document.getElementById('actions_ev');
  const strategyListEl = document.getElementById('strategy_list');
  const equityValEl = document.getElementById('equity_val');
  const rangeEstimateEl = document.getElementById('range_estimate');
  const modeAnalyzeBtn = document.getElementById('mode_analyze_btn');
  const modePlayBtn = document.getElementById('mode_play_btn');
  const analyzePanel = document.getElementById('analyze_panel');
  const playPanel = document.getElementById('play_panel');
  const playStatusEl = document.getElementById('play_status');
  const playHeroCardsEl = document.getElementById('play_hero_cards');
  const playBoardEl = document.getElementById('play_board');
  const playActionsEl = document.getElementById('play_actions');
  const newHandBtn = document.getElementById('new_hand_btn');

  let actions = [];
  let rangeGridApi = null;
  let playState = null;

  function renderStacks() {
    const n = Math.max(2, parseInt(numPlayersEl.value, 10) || 2);
    numPlayersEl.value = n;
    dealerEl.max = n - 1;
    heroSeatEl.max = n - 1;
    stacksEl.innerHTML = '';
    for (let i = 0; i < n; i++) {
      const label = document.createElement('label');
      label.innerHTML = `Seat ${i} <input type="number" data-stack-idx="${i}" min="0" value="20000">`;
      stacksEl.appendChild(label);
    }
    newPlayerEl.innerHTML = '';
    for (let i = 0; i < n; i++) {
      const opt = document.createElement('option');
      opt.value = i;
      opt.textContent = 'Player ' + i;
      newPlayerEl.appendChild(opt);
    }
  }

  numPlayersEl.addEventListener('change', renderStacks);
  renderStacks();

  function actionLabel(a) {
    let s = a.type;
    if (a.amount != null && a.amount > 0) s += ' ' + a.amount;
    return s;
  }

  addActionBtn.addEventListener('click', () => {
    const player = parseInt(newPlayerEl.value, 10);
    const type = newTypeEl.value;
    const amount = newAmountEl.value.trim() ? parseInt(newAmountEl.value, 10) : undefined;
    actions.push({ player, type, amount });
    renderActionList();
    newAmountEl.value = '';
  });

  function renderActionList() {
    actionListEl.innerHTML = '';
    actions.forEach((a, i) => {
      const div = document.createElement('div');
      div.className = 'action-item';
      div.innerHTML = `<span>P${a.player}</span> <span>${actionLabel(a)}</span> <span class="remove" data-i="${i}">×</span>`;
      actionListEl.appendChild(div);
    });
    actionListEl.querySelectorAll('.remove').forEach(el => {
      el.addEventListener('click', () => {
        const i = parseInt(el.dataset.i, 10);
        actions.splice(i, 1);
        renderActionList();
      });
    });
  }

  clearBtn.addEventListener('click', () => {
    actions = [];
    renderActionList();
    outputSection.classList.add('hidden');
  });

  function getVillainRange() {
    const input = document.getElementById('villain_range_input');
    return (input && input.value.trim()) || (rangeGridApi && rangeGridApi.getRange()) || '';
  }

  function buildPayload() {
    const n = Math.max(2, parseInt(numPlayersEl.value, 10) || 2);
    const stacks = [];
    stacksEl.querySelectorAll('input[data-stack-idx]').forEach((inp, i) => {
      stacks[i] = parseInt(inp.value, 10) || 0;
    });
    while (stacks.length < n) stacks.push(20000);

    return {
      num_players: n,
      stacks,
      blinds: { sb: parseInt(sbEl.value, 10) || 0, bb: parseInt(bbEl.value, 10) || 0, ante: parseInt(anteEl.value, 10) || 0 },
      dealer: parseInt(dealerEl.value, 10) || 0,
      hero_seat: parseInt(heroSeatEl.value, 10) || 0,
      samples: Math.max(1, Math.min(2000, parseInt(samplesEl.value, 10) || 64)),
      use_bucketing: useBucketingEl ? useBucketingEl.checked : true,
      prune_tree: pruneTreeEl ? pruneTreeEl.checked : true,
      hole_cards: holeCardsEl.value.trim(),
      board: boardEl.value.trim(),
      actions,
      villain_range: getVillainRange(),
    };
  }

  solveBtn.addEventListener('click', async () => {
    const payload = buildPayload();
    payload.villain_act = false;

    errorMsg.classList.add('hidden');
    outputSection.classList.remove('hidden');
    actionsEvEl.innerHTML = '<li>Computing…</li>';
    strategyListEl.innerHTML = '';
    equityValEl.textContent = '—';
    rangeEstimateEl.textContent = '—';
    solveBtn.disabled = true;

    try {
      const res = await fetch('/api/solve', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(payload),
      });
      const data = await res.json();

      if (data.error) {
        errorMsg.textContent = data.error;
        errorMsg.classList.remove('hidden');
        actionsEvEl.innerHTML = '';
        solveBtn.disabled = false;
        return;
      }

      if (data.villain_action) {
        errorMsg.textContent = 'Unexpected villain_action in analyze mode';
        errorMsg.classList.remove('hidden');
        solveBtn.disabled = false;
        return;
      }

      actionsEvEl.innerHTML = '';
      if (data.actions && data.actions.length) {
        data.actions.forEach(a => {
          const li = document.createElement('li');
          const ev = a.ev != null ? a.ev.toFixed(1) : '—';
          const evClass = a.ev != null && a.ev < 0 ? 'negative' : '';
          li.innerHTML = `<span>${actionLabel(a)}</span> <span class="ev ${evClass}">${ev}</span>`;
          actionsEvEl.appendChild(li);
        });
      } else {
        actionsEvEl.innerHTML = '<li>No actions</li>';
      }

      strategyListEl.innerHTML = '';
      if (data.strategy && data.strategy.length) {
        data.strategy.forEach(s => {
          const li = document.createElement('li');
          li.innerHTML = `<span>${actionLabel(s)}</span> <span>${((s.prob || 0) * 100).toFixed(1)}%</span>`;
          strategyListEl.appendChild(li);
        });
      }

      if (data.equity != null) {
        equityValEl.textContent = (data.equity * 100).toFixed(1) + '%';
      } else {
        equityValEl.textContent = '—';
      }

      if (data.range_estimate != null) {
        rangeEstimateEl.textContent = data.range_estimate;
      } else {
        rangeEstimateEl.textContent = '—';
      }
    } catch (e) {
      errorMsg.textContent = 'Request failed: ' + e.message;
      errorMsg.classList.remove('hidden');
      actionsEvEl.innerHTML = '';
    }
    solveBtn.disabled = false;
  });

  modeAnalyzeBtn.addEventListener('click', () => {
    modeAnalyzeBtn.classList.add('active');
    modePlayBtn.classList.remove('active');
    analyzePanel.classList.remove('hidden');
    playPanel.classList.add('hidden');
  });

  modePlayBtn.addEventListener('click', () => {
    modePlayBtn.classList.add('active');
    modeAnalyzeBtn.classList.remove('active');
    analyzePanel.classList.add('hidden');
    playPanel.classList.remove('hidden');
    if (!playState) {
      playStatusEl.textContent = 'Click "New hand" to start playing.';
    }
  });

  function formatCards(str) {
    if (!str || !str.trim()) return '—';
    return str.trim().split(/\s+/).join(' ');
  }

  async function playVillainActs() {
    const payload = buildPayload();
    payload.villain_act = true;

    const res = await fetch('/api/solve', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(payload),
    });
    const data = await res.json();
    if (data.error) return null;
    return data.villain_action;
  }

  function applyAction(action) {
    const heroSeat = parseInt(heroSeatEl.value, 10);
    const n = parseInt(numPlayersEl.value, 10);
    const villainSeat = (heroSeat + 1) % n;
    actions.push({
      player: villainSeat,
      type: action.type,
      amount: action.amount,
    });
    renderActionList();
  }

  async function runPlayStep() {
    const payload = buildPayload();
    payload.villain_act = false;

    let res = await fetch('/api/solve', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(payload),
    });
    let data = await res.json();

    if (data.error) {
      if (data.error.includes('hand already over')) {
        playStatusEl.textContent = 'Hand over.';
        return;
      }
      if (data.error.includes('failed to build') || data.error.includes('build')) {
        const dealRes = await fetch('/api/deal', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify(payload),
        });
        const dealData = await dealRes.json();
        if (dealData.dealt_cards) {
          const current = boardEl.value.trim();
          boardEl.value = (current ? current + ' ' : '') + dealData.dealt_cards;
          playBoardEl.textContent = formatCards(boardEl.value);
          playStatusEl.textContent = 'Board: ' + formatCards(boardEl.value);
          setTimeout(runPlayStep, 200);
          return;
        }
      }
      playStatusEl.textContent = 'Error: ' + data.error;
      return;
    }

    if (data.hand_over) {
      playStatusEl.textContent = 'Hand over.';
      return;
    }

    const heroSeat = parseInt(heroSeatEl.value, 10);
    const actingPlayer = data.acting_player;
    if (actingPlayer !== undefined && actingPlayer !== heroSeat) {
      const villainAction = await playVillainActs();
      if (villainAction) {
        applyAction(villainAction);
        playStatusEl.textContent = `Villain: ${actionLabel(villainAction)}`;
        setTimeout(runPlayStep, 300);
      }
      return;
    }

    playStatusEl.textContent = 'Your turn. Choose an action:';
    playActionsEl.innerHTML = '';
    if (data.actions && data.actions.length) {
      let bestEv = -Infinity;
      data.actions.forEach((a, i) => {
        if (a.ev != null && a.ev > bestEv) bestEv = a.ev;
      });
      data.actions.forEach((a, i) => {
        const btn = document.createElement('button');
        btn.className = 'action-btn' + (a.ev === bestEv && bestEv > -Infinity ? ' recommended' : '');
        btn.textContent = actionLabel(a) + (a.ev != null ? ` (EV: ${a.ev.toFixed(0)})` : '');
        btn.addEventListener('click', () => {
          const heroSeat = parseInt(heroSeatEl.value, 10);
          actions.push({ player: heroSeat, type: a.type, amount: a.amount });
          renderActionList();
          playActionsEl.innerHTML = '';
          playStatusEl.textContent = `You: ${actionLabel(a)}`;
          setTimeout(runPlayStep, 300);
        });
        playActionsEl.appendChild(btn);
      });
    }
  }

  newHandBtn.addEventListener('click', async () => {
    const RANKS = '23456789TJQKA';
    const SUITS = 'cdhs';
    const deck = [];
    for (let r = 0; r < 13; r++) {
      for (let s = 0; s < 4; s++) {
        deck.push(RANKS[r] + SUITS[s]);
      }
    }
    for (let i = deck.length - 1; i > 0; i--) {
      const j = Math.floor(Math.random() * (i + 1));
      [deck[i], deck[j]] = [deck[j], deck[i]];
    }
    const heroCards = deck.pop() + ' ' + deck.pop();
    holeCardsEl.value = heroCards;
    actions = [];
    renderActionList();
    boardEl.value = '';
    playHeroCardsEl.textContent = formatCards(heroCards);
    playBoardEl.textContent = '—';
    playStatusEl.textContent = 'Starting hand…';
    playActionsEl.innerHTML = '';

    const n = parseInt(numPlayersEl.value, 10);
    if (n !== 2) {
      playStatusEl.textContent = 'Play mode works best with 2 players (heads-up).';
      return;
    }

    const heroSeat = parseInt(heroSeatEl.value, 10);
    const dealer = parseInt(dealerEl.value, 10);
    const sbFirst = (dealer + 1) % n === heroSeat;

    if (sbFirst) {
      playStatusEl.textContent = 'Your turn (SB acts first).';
      setTimeout(runPlayStep, 100);
    } else {
      playStatusEl.textContent = "Villain's turn…";
      const villainAction = await playVillainActs();
      if (villainAction) {
        applyAction(villainAction);
        playStatusEl.textContent = `Villain: ${actionLabel(villainAction)}`;
        setTimeout(runPlayStep, 300);
      } else {
        playStatusEl.textContent = 'Error getting villain action.';
      }
    }
  });

  const rangeGridContainer = document.getElementById('range_grid_container');
  const villainRangeInput = document.getElementById('villain_range_input');
  const rangeFullBtn = document.getElementById('range_full_btn');
  const rangeClearBtn = document.getElementById('range_clear_btn');

  if (rangeGridContainer && typeof createRangeGrid !== 'undefined') {
    rangeGridApi = createRangeGrid(rangeGridContainer, {
      onChange: (rangeStr) => {
        if (villainRangeInput) villainRangeInput.value = rangeStr;
      },
    });

    if (villainRangeInput) {
      villainRangeInput.addEventListener('change', () => {
        if (rangeGridApi) rangeGridApi.setRange(villainRangeInput.value);
      });
    }

    if (rangeFullBtn) {
      rangeFullBtn.addEventListener('click', () => {
        if (rangeGridApi) {
          rangeGridApi.setRange('AA,KK,QQ,JJ,TT,99,88,77,66,55,44,33,22,AKs,AQs,AJs,ATs,A9s,A8s,A7s,A6s,A5s,A4s,A3s,A2s,KQs,KJs,KTs,K9s,K8s,K7s,K6s,K5s,K4s,K3s,K2s,QJs,QTs,Q9s,Q8s,Q7s,Q6s,Q5s,Q4s,Q3s,Q2s,JTs,J9s,J8s,J7s,J6s,J5s,J4s,J3s,J2s,T9s,T8s,T7s,T6s,T5s,T4s,T3s,T2s,98s,97s,96s,95s,94s,93s,92s,87s,86s,85s,84s,83s,82s,76s,75s,74s,73s,72s,65s,64s,63s,62s,54s,53s,52s,43s,42s,32s,AKo,AQo,AJo,ATo,A9o,A8o,A7o,A6o,A5o,A4o,A3o,A2o,KQo,KJo,KTo,K9o,K8o,K7o,K6o,K5o,K4o,K3o,K2o,QJo,QTo,Q9o,Q8o,Q7o,Q6o,Q5o,Q4o,Q3o,Q2o,JTo,J9o,J8o,J7o,J6o,J5o,J4o,J3o,J2o,T9o,T8o,T7o,T6o,T5o,T4o,T3o,T2o,98o,97o,96o,95o,94o,93o,92o,87o,86o,85o,84o,83o,82o,76o,75o,74o,73o,72o,65o,64o,63o,62o,54o,53o,52o,43o,42o,32o');
          if (villainRangeInput) villainRangeInput.value = rangeGridApi.getRange();
        }
      });
    }

    if (rangeClearBtn) {
      rangeClearBtn.addEventListener('click', () => {
        if (rangeGridApi) {
          rangeGridApi.setRange('');
          if (villainRangeInput) villainRangeInput.value = '';
        }
      });
    }
  }
})();
