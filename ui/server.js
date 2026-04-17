/**
 * Poker Solver UI — HTTP server that runs the C++ backend and serves the frontend.
 *
 * Usage:
 *   node server.js [port] [path-to-backend]
 *   Default port: 3000
 *   Default backend: ../poker-ui-backend (built from ui/Makefile)
 *
 * POST /api/solve with JSON body:
 *   { num_players, stacks[], blinds: { sb, bb, ante }, dealer, hero_seat, samples?, use_bucketing?, prune_tree?, hole_cards: "As Kh", board: "7c 8d 9h", actions: [ { player, type, amount? } ] }
 * Response: { actions: [ { type, amount?, ev } ], strategy: [ { type, amount?, prob } ], equity, range_estimate?, error? }
 */

const http = require('http');
const fs = require('fs');
const path = require('path');
const { spawn } = require('child_process');

const PORT = parseInt(process.argv[2] || '3000', 10);
const BACKEND_PATH = process.argv[3] || path.join(__dirname, '..', 'poker-ui-backend');
const UI_DIR = __dirname;

function sendJson(res, status, obj) {
  res.writeHead(status, { 'Content-Type': 'application/json' });
  res.end(JSON.stringify(obj));
}

function actionTypeToStr(t) {
  const map = { fold: 'Fold', check: 'Check', call: 'Call', bet: 'Bet', raise: 'Raise', allin: 'AllIn' };
  return map[(t || '').toLowerCase()] || t;
}

function buildBackendInput(body) {
  const lines = [];
  lines.push(`num_players ${body.num_players ?? 2}`);
  const stacks = body.stacks || [20000, 20000];
  for (let i = 0; i < (body.num_players || 2); i++) {
    lines.push(`stack ${i} ${stacks[i] ?? 20000}`);
  }
  const b = body.blinds || {};
  lines.push(`blinds ${b.sb ?? 100} ${b.bb ?? 200} ${b.ante ?? 0}`);
  lines.push(`dealer ${body.dealer ?? 0}`);
  lines.push(`hero_seat ${body.hero_seat ?? 0}`);
  const samples = Math.max(1, Math.min(10000, parseInt(body.samples, 10) || 64));
  lines.push(`samples ${samples}`);
  lines.push(body.use_bucketing === false ? 'bucketing off' : 'bucketing on');
  lines.push(body.prune_tree === false ? 'pruning off' : 'pruning on');
  const villainRange = (body.villain_range || '').trim();
  if (villainRange) lines.push(`villain_range ${villainRange}`);
  const hole = (body.hole_cards || '').trim().split(/\s+/).filter(Boolean);
  if (hole.length >= 2) {
    lines.push(`hole ${hole[0]} ${hole[1]}`);
  }
  const board = (body.board || '').trim().split(/\s+/).filter(Boolean);
  if (board.length > 0) {
    lines.push('board ' + board.join(' '));
  }
  const actions = body.actions || [];
  for (const a of actions) {
    const type = actionTypeToStr(a.type);
    if (a.amount != null && (type === 'Bet' || type === 'Raise' || type === 'AllIn')) {
      lines.push(`action ${a.player} ${type} ${a.amount}`);
    } else {
      lines.push(`action ${a.player} ${type}`);
    }
  }
  const endCmd = body.villain_act ? 'villain_act' : (body.deal ? 'deal' : 'go');
  lines.push(endCmd);
  return lines.join('\n');
}

function parseBackendOutput(stdout) {
  const result = { actions: [], strategy: [], equity: null, range_estimate: null, error: null, villain_action: null, dealt_cards: null };
  const lines = stdout.split('\n');
  for (const line of lines) {
    const parts = line.trim().split(/\s+/);
    if (parts.length < 2) continue;
    if (parts[0] === 'error') {
      result.error = parts.slice(1).join(' ');
      return result;
    }
    if (parts[0] === 'villain_action') {
      const type = parts[1] || 'Fold';
      const amount = (parts[2] && /^\d+$/.test(parts[2])) ? parseInt(parts[2], 10) : undefined;
      result.villain_action = { type, amount };
      return result;
    }
    if (parts[0] === 'dealt_cards') {
      result.dealt_cards = parts.slice(1).join(' ');
      return result;
    }
    if (parts[0] === 'action') {
      let i = 1;
      const type = parts[i++];
      let amount = 0;
      if (i < parts.length && parts[i] !== 'ev' && /^\d+$/.test(parts[i])) {
        amount = parseInt(parts[i], 10);
        i++;
      }
      let ev = 0;
      if (parts[i] === 'ev' && parts[i + 1] != null) {
        ev = parseFloat(parts[i + 1]);
      }
      result.actions.push({ type, amount: amount || undefined, ev });
    } else if (parts[0] === 'strategy') {
      let i = 1;
      while (i < parts.length) {
        const type = parts[i++];
        if (!type) break;
        let amount = 0;
        let prob = 0;
        if (i < parts.length && /^\d+$/.test(parts[i]) && i + 1 < parts.length && /^[\d.]+$/.test(parts[i + 1])) {
          amount = parseInt(parts[i], 10);
          prob = parseFloat(parts[i + 1]);
          i += 2;
        } else if (i < parts.length && /^[\d.]+$/.test(parts[i])) {
          prob = parseFloat(parts[i]);
          i += 1;
        }
        result.strategy.push({ type, amount: amount || undefined, prob });
      }
    } else if (parts[0] === 'acting_player' && parts[1] != null) {
      result.acting_player = parseInt(parts[1], 10);
    } else if (parts[0] === 'equity' && parts[1] != null) {
      result.equity = parseFloat(parts[1]);
    } else if (parts[0] === 'range_estimate') {
      result.range_estimate = parts.slice(1).join(' ') || 'full';
    }
  }
  return result;
}

function runBackend(inputText) {
  return new Promise((resolve) => {
    if (!fs.existsSync(BACKEND_PATH)) {
      resolve({ error: 'Backend not built. Run: make -f ui/Makefile' });
      return;
    }
    const child = spawn(BACKEND_PATH, [], { stdio: ['pipe', 'pipe', 'pipe'] });
    let stdout = '';
    let stderr = '';
    child.stdout.on('data', (d) => { stdout += d.toString(); });
    child.stderr.on('data', (d) => { stderr += d.toString(); });
    child.on('error', (err) => {
      resolve({ error: 'Backend failed to start: ' + err.message });
    });
    child.on('close', (code) => {
      if (code !== 0 && !stdout.includes('error')) {
        resolve({ error: stderr || 'Backend exited with code ' + code });
        return;
      }
      resolve(parseBackendOutput(stdout));
    });
    child.stdin.write(inputText, () => { child.stdin.end(); });
  });
}

const MIME = { '.html': 'text/html', '.css': 'text/css', '.js': 'application/javascript' };

const server = http.createServer(async (req, res) => {
  if (req.method === 'POST' && req.url === '/api/deal') {
    let body = '';
    for await (const chunk of req) body += chunk;
    let json;
    try {
      json = JSON.parse(body);
    } catch (e) {
      sendJson(res, 400, { error: 'Invalid JSON' });
      return;
    }
    json.deal = true;
    const inputText = buildBackendInput(json);
    const result = await runBackend(inputText);
    if (result.dealt_cards) {
      sendJson(res, 200, { dealt_cards: result.dealt_cards });
    } else {
      sendJson(res, 200, { error: result.error || 'No cards dealt' });
    }
    return;
  }

  if (req.method === 'POST' && req.url === '/api/solve') {
    let body = '';
    for await (const chunk of req) body += chunk;
    let json;
    try {
      json = JSON.parse(body);
    } catch (e) {
      sendJson(res, 400, { error: 'Invalid JSON' });
      return;
    }
    const inputText = buildBackendInput(json);
    const result = await runBackend(inputText);
    sendJson(res, 200, result);
    return;
  }

  if (req.method !== 'GET') {
    res.writeHead(405);
    res.end();
    return;
  }

  let file = req.url === '/' ? '/index.html' : req.url;
  file = path.join(UI_DIR, path.normalize(file).replace(/^(\.\.(\/|\\))+/, ''));
  if (!fs.existsSync(file) || !fs.statSync(file).isFile()) {
    res.writeHead(404);
    res.end();
    return;
  }
  const ext = path.extname(file);
  res.writeHead(200, { 'Content-Type': MIME[ext] || 'application/octet-stream' });
  fs.createReadStream(file).pipe(res);
});

server.listen(PORT, () => {
  console.log('Poker Solver UI: http://localhost:' + PORT);
  if (!fs.existsSync(BACKEND_PATH)) {
    console.warn('Backend not found at', BACKEND_PATH, '- build with: make -f ui/Makefile');
  }
});
