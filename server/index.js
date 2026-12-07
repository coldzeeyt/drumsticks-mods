// Drumstick's Versus server: accounts, Elo ranks, matchmaking and matches.
// Plain Node, no dependencies. Ratings live in a JSON file on a Railway volume.

const http = require('http');
const https = require('https');
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');

const PORT = process.env.PORT || 3000;
const DATA_DIR = process.env.DATA_DIR || path.join(__dirname, 'data');
const DB_FILE = path.join(DATA_DIR, 'players.json');

const MATCH_LENGTH_MS = 10 * 60 * 1000;
const START_DELAY_MS = Number(process.env.START_DELAY_MS ?? 8000);       // time to download the level before the clock starts
const WIDEN_AFTER_MS = 30 * 1000;      // after this, match with anyone searching
const NEAR_RANGE = 150;                // rating gap allowed before widening
const STALE_TICKET_MS = 15 * 1000;     // a ticket nobody polls for this long is dropped
const K = 32;
const CHATS = ['gg', 'ez', 'nooo', "let's go"];
const BOT_LINES = {
  milestone: ['catching up', 'too easy', 'you sure about that?', 'speedrunning this'],
  beaten: ['ok that was a fluke', 'how', 'nooo'],
  win: ['gg ez', 'gg'],
};

// ---------------------------------------------------------------------------
// Players

fs.mkdirSync(DATA_DIR, { recursive: true });
let players = {};
try { players = JSON.parse(fs.readFileSync(DB_FILE, 'utf8')); } catch {}

let saveTimer = null;
function save() {
  if (saveTimer) return;
  saveTimer = setTimeout(() => {
    saveTimer = null;
    const tmp = DB_FILE + '.tmp';
    fs.writeFileSync(tmp, JSON.stringify(players));
    fs.renameSync(tmp, DB_FILE);
  }, 500);
}

const TIERS = [
  { name: 'Bronze', min: 0 },
  { name: 'Silver', min: 1100 },
  { name: 'Gold', min: 1250 },
  { name: 'Platinum', min: 1400 },
  { name: 'Diamond', min: 1550 },
  { name: 'Champion', min: 1700 },
];
function tierOf(rating) {
  let t = TIERS[0];
  for (const tier of TIERS) if (rating >= tier.min) t = tier;
  return t.name;
}

const BOT_ID = 'bot';
const BOT = { name: 'DrumBot', rating: 1000, wins: 0, losses: 0, draws: 0 };

function publicPlayer(p) {
  return { name: p.name, rating: Math.round(p.rating), tier: tierOf(p.rating), wins: p.wins, losses: p.losses, draws: p.draws };
}

// Every request carries the GD account ID, username and a per-install token.
// The first token seen for an account is kept, so nobody else can play as you.
function auth(req, body) {
  const id = String(body.accountID || '');
  const token = String(req.headers['x-drumstick-token'] || '');
  const name = String(body.username || '').slice(0, 20);
  if (!/^\d+$/.test(id) || id === '0' || token.length < 16) return { error: 'Log in to your GD account to play Versus' };
  let p = players[id];
  if (!p) {
    p = players[id] = { name, token, rating: 1000, wins: 0, losses: 0, draws: 0 };
    save();
  } else if (p.token !== token) {
    return { error: 'This account is linked to another install' };
  } else if (name && p.name !== name) {
    p.name = name;
    save();
  }
  return { id, p };
}

// ---------------------------------------------------------------------------
// Arena (tracking + site)

const arena = require('./arena')({ players, save, publicPlayer: p => publicPlayer(p), dataDir: DATA_DIR });
const SITE_FILE = path.join(__dirname, 'site.html');

function describeMatch(match) {
  const [a, b] = match.players;
  const nameOf = id => (id === BOT_ID ? 'DrumBot' : players[id]?.name || '?');
  return {
    a: nameOf(a), b: nameOf(b),
    winner: match.winner === 'draw' ? null : nameOf(match.winner),
    level: match.levelName, levelID: String(match.levelID),
    best: { [nameOf(a)]: match.best[a], [nameOf(b)]: match.best[b] },
    practice: !!match.bot,
    change: Math.abs(match.changes[a] || 0),
  };
}

// ---------------------------------------------------------------------------
// Levels: random rated levels from the GD servers, harder for higher ranks

const LEVEL_FILTERS = {
  Bronze: [{ diff: '1,2' }],
  Silver: [{ diff: '3' }],
  Gold: [{ diff: '4' }],
  Platinum: [{ diff: '5' }],
  Diamond: [{ diff: '-2', demonFilter: '1' }, { diff: '-2', demonFilter: '2' }],
  Champion: [{ diff: '-2', demonFilter: '3' }],
};

function gdRequest(endpoint, form) {
  return new Promise((resolve, reject) => {
    const body = new URLSearchParams(form).toString();
    const req = https.request({
      hostname: 'www.boomlings.com',
      path: '/database/' + endpoint,
      method: 'POST',
      headers: { 'Content-Type': 'application/x-www-form-urlencoded', 'Content-Length': Buffer.byteLength(body), 'User-Agent': '' },
      timeout: 8000,
    }, res => {
      let data = '';
      res.on('data', c => (data += c));
      res.on('end', () => resolve(data));
    });
    req.on('error', reject);
    req.on('timeout', () => req.destroy(new Error('timeout')));
    req.end(body);
  });
}

async function pickLevel(tier) {
  if (process.env.MOCK_LEVEL) return { id: Number(process.env.MOCK_LEVEL), name: 'Test Level' };
  const options = LEVEL_FILTERS[tier] || LEVEL_FILTERS.Bronze;
  for (let attempt = 0; attempt < 4; attempt++) {
    const filter = options[Math.floor(Math.random() * options.length)];
    const form = {
      secret: 'Wmfd2893gb7', gameVersion: '22', binaryVersion: '45',
      type: '2', star: '1', len: '0,1,2,3', page: String(Math.floor(Math.random() * 30)),
      diff: filter.diff,
    };
    if (filter.demonFilter) form.demonFilter = filter.demonFilter;
    try {
      const text = await gdRequest('getGJLevels21.php', form);
      if (!text || text === '-1') continue;
      const levels = text.split('#')[0].split('|').map(entry => {
        const parts = entry.split(':');
        const obj = {};
        for (let i = 0; i + 1 < parts.length; i += 2) obj[parts[i]] = parts[i + 1];
        return { id: Number(obj['1']), name: obj['2'] };
      }).filter(l => l.id > 0);
      if (levels.length) return levels[Math.floor(Math.random() * levels.length)];
    } catch (e) {
      console.log('level fetch failed:', e.message);
    }
  }
  return null;
}

// ---------------------------------------------------------------------------
// Matchmaking

const tickets = new Map(); // ticket -> { id, rating, since, lastSeen, matchId, failed }
const matches = new Map(); // matchId -> match
const activeMatchOf = new Map(); // account id -> matchId

function tryMatch(ticketId) {
  const me = tickets.get(ticketId);
  if (!me || me.matchId || me.pairing) return;
  const now = Date.now();
  let best = null;
  for (const [otherId, other] of tickets) {
    if (otherId === ticketId || other.matchId || other.pairing || other.id === me.id) continue;
    const gap = Math.abs(other.rating - me.rating);
    const widened = now - me.since > WIDEN_AFTER_MS || now - other.since > WIDEN_AFTER_MS;
    if (gap > NEAR_RANGE && !widened) continue;
    if (!best || gap < best.gap) best = { otherId, other, gap };
  }
  if (!best) return;

  me.pairing = best.other.pairing = true;
  const avg = (me.rating + best.other.rating) / 2;
  pickLevel(tierOf(avg)).then(level => {
    me.pairing = best.other.pairing = false;
    if (!level) { me.failed = best.other.failed = 'Could not get a level from the GD servers, try again'; return; }
    const matchId = crypto.randomBytes(8).toString('hex');
    const startsAt = Date.now() + START_DELAY_MS;
    matches.set(matchId, {
      id: matchId, levelID: level.id, levelName: level.name,
      players: [me.id, best.other.id],
      best: { [me.id]: 0, [best.other.id]: 0 },
      pos: {}, chat: [],
      startsAt, endsAt: startsAt + MATCH_LENGTH_MS,
      finished: false, winner: null, changes: {},
    });
    me.matchId = best.other.matchId = matchId;
    activeMatchOf.set(me.id, matchId);
    activeMatchOf.set(best.other.id, matchId);
  });
}

function finish(match, winner) {
  if (match.finished) return;
  match.finished = true;
  match.winner = winner; // account id, or 'draw'
  const [a, b] = match.players;
  if (match.bot) {
    // practice matches never change your rank
    match.changes = { [a]: 0, [b]: 0 };
    activeMatchOf.delete(a);
    arena.onMatchFinished(match, describeMatch);
    return;
  }
  const pa = players[a], pb = players[b];
  const expectedA = 1 / (1 + Math.pow(10, (pb.rating - pa.rating) / 400));
  const scoreA = winner === 'draw' ? 0.5 : winner === a ? 1 : 0;
  const delta = K * (scoreA - expectedA);
  pa.rating += delta;
  pb.rating -= delta;
  match.changes = { [a]: Math.round(delta), [b]: -Math.round(delta) };
  if (winner === 'draw') { pa.draws++; pb.draws++; }
  else if (winner === a) { pa.wins++; pb.losses++; }
  else { pb.wins++; pa.losses++; }
  activeMatchOf.delete(a);
  activeMatchOf.delete(b);
  save();
  arena.onMatchFinished(match, describeMatch);
}

function addChat(match, from, text) {
  match.chat.push({ from, text, at: Date.now() });
  if (match.chat.length > 50) match.chat.shift();
}

function pick(list) { return list[Math.floor(Math.random() * list.length)]; }

// The bot's best percent climbs like a person grinding: fast early, slower later,
// and it beats the level at a random moment (or never, in some matches).
function updateBot(match) {
  if (!match.bot || match.finished) return;
  const elapsed = Date.now() - match.startsAt;
  if (elapsed <= 0) return;
  const t = elapsed / MATCH_LENGTH_MS;
  const curve = Math.floor(100 * Math.pow(Math.min(1, t / match.bot.paceT), 0.6) * match.bot.cap);
  const before = match.best[BOT_ID];
  match.best[BOT_ID] = Math.max(before, Math.min(99, curve));
  if (Math.floor(match.best[BOT_ID] / 25) > Math.floor(before / 25) && Math.random() < 0.6) {
    addChat(match, BOT_ID, pick(BOT_LINES.milestone));
  }
  if (match.bot.beatAt !== null && elapsed >= match.bot.beatAt) {
    match.best[BOT_ID] = 100;
    addChat(match, BOT_ID, pick(BOT_LINES.win));
    finish(match, BOT_ID);
  }
}

function checkTimeout(match) {
  updateBot(match);
  if (match.finished || Date.now() < match.endsAt) return;
  const [a, b] = match.players;
  const ba = match.best[a], bb = match.best[b];
  finish(match, ba === bb ? 'draw' : ba > bb ? a : b);
}

function matchView(match, id) {
  checkTimeout(match);
  const other = match.players.find(p => p !== id);
  const otherPlayer = other === BOT_ID ? { ...BOT, rating: match.bot.rating } : players[other];
  return {
    matchId: match.id,
    levelID: match.levelID,
    levelName: match.levelName,
    opponent: { ...publicPlayer(otherPlayer), best: match.best[other], pos: match.pos[other] || null },
    practice: !!match.bot,
    chat: match.chat.map(c => ({ mine: c.from === id, text: c.text, at: c.at })),
    now: Date.now(),
    myBest: match.best[id],
    startsIn: Math.max(0, match.startsAt - Date.now()),
    timeLeft: Math.max(0, Math.min(MATCH_LENGTH_MS, match.endsAt - Date.now())),
    finished: match.finished,
    result: match.finished ? (match.winner === 'draw' ? 'draw' : match.winner === id ? 'win' : 'loss') : null,
    ratingChange: match.finished ? match.changes[id] : null,
    me: publicPlayer(players[id]),
  };
}

setInterval(() => {
  const now = Date.now();
  for (const [t, ticket] of tickets) if (!ticket.matchId && now - ticket.lastSeen > STALE_TICKET_MS) tickets.delete(t);
  for (const [, match] of matches) checkTimeout(match);
  for (const [id, match] of matches) if (match.finished && now - match.endsAt > 30 * 60 * 1000) matches.delete(id);
}, 5000);

// ---------------------------------------------------------------------------
// HTTP

function send(res, status, obj) {
  res.writeHead(status, { 'Content-Type': 'application/json' });
  res.end(JSON.stringify(obj));
}

const routes = {
  // your rank, plus the match you're in if any
  'POST /me': (req, body, user) => {
    const matchId = activeMatchOf.get(user.id);
    const match = matchId && matches.get(matchId);
    return { me: publicPlayer(user.p), match: match ? matchView(match, user.id) : null };
  },
  'POST /queue': (req, body, user) => {
    const existing = activeMatchOf.get(user.id);
    if (existing && matches.get(existing)) return { matched: true, match: matchView(matches.get(existing), user.id) };
    for (const [t, ticket] of tickets) if (ticket.id === user.id && !ticket.matchId) tickets.delete(t);
    const ticket = crypto.randomBytes(8).toString('hex');
    tickets.set(ticket, { id: user.id, rating: user.p.rating, since: Date.now(), lastSeen: Date.now(), matchId: null });
    tryMatch(ticket);
    return { ticket };
  },
  'POST /queue/status': (req, body, user) => {
    const ticket = tickets.get(String(body.ticket));
    if (!ticket || ticket.id !== user.id) return { error: 'Search expired, try again' };
    ticket.lastSeen = Date.now();
    if (ticket.failed) { tickets.delete(String(body.ticket)); return { error: ticket.failed }; }
    if (!ticket.matchId) {
      tryMatch(String(body.ticket));
      return { matched: false, waited: Date.now() - ticket.since };
    }
    tickets.delete(String(body.ticket));
    return { matched: true, match: matchView(matches.get(ticket.matchId), user.id) };
  },
  // race DrumBot right away; doesn't affect your rank
  'POST /queue/bot': async (req, body, user) => {
    const existing = activeMatchOf.get(user.id);
    if (existing && matches.get(existing)) return { matched: true, match: matchView(matches.get(existing), user.id) };
    for (const [t, ticket] of tickets) if (ticket.id === user.id && !ticket.matchId) tickets.delete(t);
    const level = await pickLevel(tierOf(user.p.rating));
    if (!level) return { error: 'Could not get a level from the GD servers, try again' };
    const matchId = crypto.randomBytes(8).toString('hex');
    const startsAt = Date.now() + START_DELAY_MS;
    const beats = Math.random() < 0.55;
    matches.set(matchId, {
      id: matchId, levelID: level.id, levelName: level.name,
      players: [user.id, BOT_ID],
      best: { [user.id]: 0, [BOT_ID]: 0 },
      pos: {}, chat: [],
      startsAt, endsAt: startsAt + MATCH_LENGTH_MS,
      finished: false, winner: null, changes: {},
      bot: {
        rating: Math.round(user.p.rating),
        beatAt: beats ? (0.35 + Math.random() * 0.6) * MATCH_LENGTH_MS : null,
        paceT: 0.5 + Math.random() * 0.5,
        cap: beats ? 1 : 0.55 + Math.random() * 0.4,
      },
    });
    activeMatchOf.set(user.id, matchId);
    return { matched: true, match: matchView(matches.get(matchId), user.id) };
  },
  'POST /queue/cancel': (req, body, user) => {
    const ticket = tickets.get(String(body.ticket));
    if (ticket && ticket.id === user.id && !ticket.matchId) tickets.delete(String(body.ticket));
    return { ok: true };
  },
  // report your best percent; completed = you beat the level
  'POST /match/progress': (req, body, user) => {
    const match = matches.get(String(body.matchId));
    if (!match || !match.players.includes(user.id)) return { error: 'Match not found' };
    checkTimeout(match);
    if (!match.finished && body.pos && typeof body.pos === 'object') {
      const p = body.pos;
      match.pos[user.id] = {
        x: Number(p.x) || 0, y: Number(p.y) || 0, rot: Number(p.rot) || 0,
        mode: Number(p.mode) || 0, upside: !!p.upside, dead: !!p.dead, at: Date.now(),
      };
    }
    if (!match.finished && Number.isInteger(body.chat) && CHATS[body.chat]) {
      addChat(match, user.id, CHATS[body.chat]);
      if (match.bot && Math.random() < 0.5) setTimeout(() => addChat(match, BOT_ID, pick(BOT_LINES.beaten)), 1500);
    }
    if (!match.finished && Date.now() >= match.startsAt) {
      const pct = Math.max(0, Math.min(100, Number(body.percent) || 0));
      if (match.bot && pct > match.best[user.id] && pct >= match.best[BOT_ID] && match.best[user.id] < match.best[BOT_ID] && Math.random() < 0.5) {
        addChat(match, BOT_ID, pick(BOT_LINES.beaten));
      }
      if (pct > match.best[user.id]) match.best[user.id] = pct;
      if (body.completed) { match.best[user.id] = 100; finish(match, user.id); }
    }
    return { match: matchView(match, user.id) };
  },
  'POST /match/forfeit': (req, body, user) => {
    const match = matches.get(String(body.matchId));
    if (!match || !match.players.includes(user.id)) return { error: 'Match not found' };
    if (!match.finished) finish(match, match.players.find(p => p !== user.id));
    return { match: matchView(match, user.id) };
  },
};

Object.assign(routes, arena.postRoutes);

http.createServer((req, res) => {
  if (req.method === 'GET') {
    if (req.url === '/health') return send(res, 200, { ok: true });
    if (req.url.startsWith('/warmup-level')) {
      // Drumstick's Warm-up: a real rated level that fits your skill test score
      const skill = Number(new URL(req.url, 'http://x').searchParams.get('skill')) || 0;
      const tier = skill < 75 ? 'Bronze' : skill < 85 ? 'Silver' : skill < 90 ? 'Gold' : skill < 94 ? 'Platinum' : skill < 97 ? 'Diamond' : 'Champion';
      pickLevel(tier).then(level => send(res, level ? 200 : 502, level ? { ...level, tier } : { error: 'GD servers did not answer' }));
      return;
    }
    if (req.url.startsWith('/api/')) {
      const out = arena.getRoutes(req.url);
      if (!out) return send(res, 404, { error: 'Not found' });
      const status = out.status || 200;
      delete out.status;
      res.setHeader('Access-Control-Allow-Origin', '*');
      return send(res, status, out);
    }
    // everything else is the Arena site; it routes itself
    fs.readFile(SITE_FILE, (err, html) => {
      if (err) return send(res, 500, { error: 'Site missing' });
      res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8', 'Cache-Control': 'no-cache' });
      res.end(html);
    });
    return;
  }
  const handler = routes[`${req.method} ${req.url.split('?')[0]}`];
  if (!handler) return send(res, 404, { error: 'Not found' });
  let raw = '';
  req.on('data', c => { raw += c; if (raw.length > 3_000_000) req.destroy(); });
  req.on('end', () => {
    let body = {};
    try { body = raw ? JSON.parse(raw) : {}; } catch { return send(res, 400, { error: 'Bad JSON' }); }
    const user = auth(req, body);
    if (user.error) return send(res, 403, { error: user.error });
    Promise.resolve()
      .then(() => handler(req, body, user))
      .then(out => send(res, out && out.error ? 400 : 200, out))
      .catch(e => { console.error(e); send(res, 500, { error: 'Server error' }); });
  });
}).listen(PORT, () => console.log(`Drumstick's Versus listening on ${PORT}`));

// Startup check that the GD servers answer from here.
pickLevel('Gold').then(level => console.log('level self-test:', level ? `${level.id} ${level.name}` : 'FAILED'));
