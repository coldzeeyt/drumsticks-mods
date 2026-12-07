// Drumstick's Arena: play tracking, crew pages, crowd death maps and run playback.
// Shares accounts with Versus. Data lives next to players.json on the Railway volume.

const fs = require('fs');
const path = require('path');

const LIVE_TIMEOUT_MS = 20 * 1000;
const FEED_LIMIT = 300;
const MATCH_HISTORY_LIMIT = 300;
const MAX_FRAMES = 20000;

module.exports = function createArena({ players, save: savePlayers, publicPlayer, dataDir }) {
  const ARENA_FILE = path.join(dataDir, 'arena.json');
  const RUNS_DIR = path.join(dataDir, 'runs');
  fs.mkdirSync(RUNS_DIR, { recursive: true });

  let arena = { stats: {}, levels: {}, feed: [], matches: [] };
  try { arena = { ...arena, ...JSON.parse(fs.readFileSync(ARENA_FILE, 'utf8')) }; } catch {}

  let saveTimer = null;
  function save() {
    if (saveTimer) return;
    saveTimer = setTimeout(() => {
      saveTimer = null;
      const tmp = ARENA_FILE + '.tmp';
      fs.writeFileSync(tmp, JSON.stringify(arena));
      fs.renameSync(tmp, ARENA_FILE);
    }, 1000);
  }

  const live = new Map(); // account id -> { levelID, percent, attempt, practice, at }

  function statsFor(id) {
    if (!arena.stats[id]) arena.stats[id] = { attempts: 0, seconds: 0, completions: 0, lastPlayed: 0, levels: {} };
    return arena.stats[id];
  }

  function levelMeta(body) {
    const id = String(parseInt(body.levelID, 10) || 0);
    if (id === '0') return null;
    const meta = arena.levels[id] || (arena.levels[id] = { name: '', creator: '', stars: 0, deaths: new Array(101).fill(0), attempts: 0 });
    if (body.levelName) meta.name = String(body.levelName).slice(0, 40);
    if (body.creator) meta.creator = String(body.creator).slice(0, 30);
    if (body.stars !== undefined) meta.stars = Math.max(0, Math.min(10, Number(body.stars) || 0));
    return { id, meta };
  }

  function pushFeed(event) {
    arena.feed.unshift({ ...event, at: Date.now() });
    if (arena.feed.length > FEED_LIMIT) arena.feed.length = FEED_LIMIT;
  }

  function isLive(id) {
    const l = live.get(id);
    return !!l && Date.now() - l.at < LIVE_TIMEOUT_MS;
  }

  function runFile(id, levelID) {
    return path.join(RUNS_DIR, `${id}-${levelID}.json`);
  }

  // ---------------------------------------------------------------- reports

  const postRoutes = {
    'POST /arena/live': (req, body, user) => {
      if (!body.levelID) { live.delete(user.id); return { ok: true }; }
      const lvl = levelMeta(body);
      if (!lvl) return { ok: true };
      live.set(user.id, {
        levelID: lvl.id,
        percent: Math.max(0, Math.min(100, Number(body.percent) || 0)),
        attempt: Math.max(0, parseInt(body.attempt, 10) || 0),
        practice: !!body.practice,
        startpos: !!body.startpos,
        at: Date.now(),
      });
      return { ok: true };
    },

    'POST /arena/attempt': (req, body, user) => {
      const lvl = levelMeta(body);
      if (!lvl) return { ok: true };
      const s = statsFor(user.id);
      const L = s.levels[lvl.id] || (s.levels[lvl.id] = { attempts: 0, seconds: 0, best: 0, completed: false, lastPlayed: 0, runPct: 0 });
      const start = Math.max(0, Math.min(100, Math.floor(Number(body.start) || 0)));
      const end = Math.max(0, Math.min(100, Math.floor(Number(body.end) || 0)));
      const seconds = Math.max(0, Math.min(3600, Number(body.seconds) || 0));
      const completed = !!body.completed;
      const fromStart = start === 0 && !body.practice;

      s.attempts++; s.seconds += seconds; s.lastPlayed = Date.now();
      L.attempts++; L.seconds += seconds; L.lastPlayed = Date.now();
      lvl.meta.attempts++;
      if (!completed) lvl.meta.deaths[end]++;

      const name = players[user.id].name;
      if (fromStart && completed && !L.completed) {
        L.completed = true;
        L.best = 100;
        s.completions++;
        pushFeed({ type: 'complete', player: name, levelID: lvl.id, level: lvl.meta.name, attempts: L.attempts });
      }
      else if (fromStart && end > L.best) {
        const before = L.best;
        L.best = end;
        if (end >= 10 && end - before >= 5) {
          // a run of new bests on the same level in one sitting becomes one line
          const recent = arena.feed.find(e => e.type === 'best' && e.player === name && e.levelID === lvl.id && Date.now() - e.at < 30 * 60 * 1000);
          if (recent) { recent.percent = end; recent.at = Date.now(); arena.feed.sort((x, y) => y.at - x.at); }
          else pushFeed({ type: 'best', player: name, levelID: lvl.id, level: lvl.meta.name, percent: end, from: before });
        }
      }
      save();
      return { ok: true, best: L.best };
    },

    // the frames of a new best run, for playback on the site
    'POST /arena/run': (req, body, user) => {
      const lvl = levelMeta(body);
      if (!lvl || !Array.isArray(body.frames)) return { ok: true };
      const s = statsFor(user.id);
      const L = s.levels[lvl.id];
      const pct = Math.max(0, Math.min(100, Math.floor(Number(body.percent) || 0)));
      if (!L || pct < L.runPct) return { ok: true };
      const frames = body.frames.slice(0, MAX_FRAMES).map(f => [
        Math.round(Number(f[0]) * 10) / 10, Math.round(Number(f[1]) * 10) / 10, Number(f[2]) | 0,
      ]);
      fs.writeFileSync(runFile(user.id, lvl.id), JSON.stringify({ percent: pct, completed: !!body.completed, at: Date.now(), frames }));
      L.runPct = pct;
      save();
      return { ok: true };
    },
  };

  // ---------------------------------------------------------------- public api

  function playerSummary(id) {
    const p = players[id];
    const s = arena.stats[id] || { attempts: 0, seconds: 0, completions: 0, lastPlayed: 0, levels: {} };
    return {
      ...publicPlayer(p),
      attempts: s.attempts, hours: Math.round(s.seconds / 360) / 10, completions: s.completions,
      levelsPlayed: Object.keys(s.levels).length, lastPlayed: s.lastPlayed, live: isLive(id),
    };
  }

  function liveList() {
    const out = [];
    for (const [id, l] of live) {
      if (!isLive(id) || !players[id]) continue;
      const meta = arena.levels[l.levelID] || {};
      out.push({ ...publicPlayer(players[id]), levelID: l.levelID, level: meta.name, creator: meta.creator,
        percent: l.percent, attempt: l.attempt, practice: l.practice, startpos: l.startpos });
    }
    return out;
  }

  function findPlayer(name) {
    const lower = String(name).toLowerCase();
    return Object.keys(players).find(id => players[id].name.toLowerCase() === lower);
  }

  function levelCards(limit) {
    return Object.entries(arena.levels)
      .filter(([, m]) => m.attempts > 0)
      .map(([id, m]) => {
        let best = null, crew = 0;
        for (const [pid, s] of Object.entries(arena.stats)) {
          const L = s.levels[id];
          if (!L) continue;
          crew++;
          if (!best || L.best > best.percent) best = { percent: L.best, player: players[pid]?.name };
        }
        return { id, name: m.name, creator: m.creator, stars: m.stars, attempts: m.attempts, players: crew, best };
      })
      .sort((a, b) => b.attempts - a.attempts)
      .slice(0, limit);
  }

  function getRoutes(url) {
    const [p] = url.split('?');
    const parts = p.split('/').filter(Boolean).map(decodeURIComponent);
    if (parts[0] !== 'api') return null;

    if (parts[1] === 'home') {
      const ids = Object.keys(players);
      return {
        live: liveList(),
        crew: ids.map(playerSummary).sort((a, b) => (b.live - a.live) || (b.lastPlayed - a.lastPlayed)),
        ladder: ids.map(id => publicPlayer(players[id])).filter(p => p.wins + p.losses + p.draws > 0)
          .sort((a, b) => b.rating - a.rating).slice(0, 25),
        feed: arena.feed.slice(0, 12),
        levels: levelCards(12),
        matches: arena.matches.slice(0, 10),
      };
    }

    if (parts[1] === 'player' && parts[2]) {
      const id = findPlayer(parts[2]);
      if (!id) return { error: 'Player not found', status: 404 };
      const s = arena.stats[id] || { levels: {} };
      const name = players[id].name;
      return {
        player: playerSummary(id),
        now: live.has(id) && isLive(id) ? liveList().find(l => l.name === name) : null,
        levels: Object.entries(s.levels).map(([lid, L]) => ({
          id: lid, name: arena.levels[lid]?.name, creator: arena.levels[lid]?.creator, stars: arena.levels[lid]?.stars || 0,
          attempts: L.attempts, best: L.best, completed: L.completed, lastPlayed: L.lastPlayed,
          hours: Math.round(L.seconds / 360) / 10, hasRun: L.runPct > 0, runPct: L.runPct,
        })).sort((a, b) => b.lastPlayed - a.lastPlayed),
        feed: arena.feed.filter(e => e.player === name || e.winner === name || e.loser === name).slice(0, 30),
        matches: arena.matches.filter(m => m.a === name || m.b === name).slice(0, 30),
      };
    }

    if (parts[1] === 'level' && parts[2]) {
      const id = String(parseInt(parts[2], 10) || 0);
      const meta = arena.levels[id];
      if (!meta) return { error: 'Level not found', status: 404 };
      const crew = [];
      for (const [pid, s] of Object.entries(arena.stats)) {
        const L = s.levels[id];
        if (!L || !players[pid]) continue;
        crew.push({ name: players[pid].name, tier: publicPlayer(players[pid]).tier, attempts: L.attempts, best: L.best,
          completed: L.completed, hours: Math.round(L.seconds / 360) / 10, hasRun: L.runPct > 0, runPct: L.runPct });
      }
      crew.sort((a, b) => b.best - a.best || a.attempts - b.attempts);
      return { id, name: meta.name, creator: meta.creator, stars: meta.stars, attempts: meta.attempts, deaths: meta.deaths, crew,
        playingNow: liveList().filter(l => l.levelID === id) };
    }

    if (parts[1] === 'run' && parts[2] && parts[3]) {
      const id = findPlayer(parts[2]);
      const lid = String(parseInt(parts[3], 10) || 0);
      if (!id) return { error: 'Player not found', status: 404 };
      try {
        const run = JSON.parse(fs.readFileSync(runFile(id, lid), 'utf8'));
        return { player: players[id].name, levelID: lid, level: arena.levels[lid]?.name, creator: arena.levels[lid]?.creator, ...run };
      } catch {
        return { error: 'No recorded run', status: 404 };
      }
    }

    return { error: 'Not found', status: 404 };
  }

  // called by Versus when a ranked or practice match ends
  function onMatchFinished(match, describe) {
    const entry = describe(match);
    if (!entry) return;
    arena.matches.unshift({ ...entry, at: Date.now() });
    if (arena.matches.length > MATCH_HISTORY_LIMIT) arena.matches.length = MATCH_HISTORY_LIMIT;
    if (entry.winner && !entry.practice) {
      pushFeed({ type: 'versus', winner: entry.winner, loser: entry.winner === entry.a ? entry.b : entry.a,
        level: entry.level, levelID: entry.levelID, change: entry.change });
    }
    save();
  }

  return { postRoutes, getRoutes, onMatchFinished };
};
