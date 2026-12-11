#pragma once
// Generated from overlay.html, keep them in sync.
static constexpr char const* OVERLAY_HTML = R"OVL(<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<title>Drumstick's Live Overlay</title>
<style>
  :root {
    --scale: 1;
    --ink: #f4f6fb;
    --dim: rgba(244, 246, 251, .58);
    --gold: #ffd23f;
    --good: #6bff8f;
    --bad: #ff6b6b;
    --bg: .72;
    --alpha: 1;
  }
  * { box-sizing: border-box; margin: 0; padding: 0; }
  html, body { background: transparent; overflow: hidden; width: 100%; height: 100%; }
  body {
    font-family: "Segoe UI Variable Display", "Segoe UI", system-ui, sans-serif;
    color: var(--ink);
    padding: 16px;
  }

  .card {
    position: relative;
    width: 440px;
    padding: 18px 20px 16px;
    border-radius: 22px;
    background:
      linear-gradient(160deg, rgba(255,255,255,.16), rgba(255,255,255,.03) 42%, rgba(255,255,255,0) 60%),
      rgba(14, 16, 26, var(--bg));
    border: 1px solid rgba(255,255,255,.16);
    box-shadow: inset 0 1px 0 rgba(255,255,255,.22), 0 18px 40px rgba(0,0,0,.35);
    transform: scale(var(--scale));
    transform-origin: top left;
    opacity: var(--alpha);
    transition: opacity .5s ease;
  }
  .card.hidden { opacity: 0; transform: scale(var(--scale)) translateY(-10px); }

  .top { display: flex; align-items: baseline; justify-content: space-between; gap: 12px; }
  .level { font-size: 19px; font-weight: 700; letter-spacing: .2px; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
  .creator { font-size: 13px; color: var(--dim); white-space: nowrap; }
  .tag {
    display: none; font-size: 11px; font-weight: 700; letter-spacing: 1.2px;
    padding: 3px 8px; border-radius: 999px; color: #0e1020; background: #7fd6ff;
  }
  .tag.show { display: inline-block; }
  .tag.sp { background: var(--gold); }
  .tags { display: flex; gap: 6px; }

  .mid { display: flex; align-items: flex-end; justify-content: space-between; margin-top: 10px; }
  .pct { font-size: 64px; font-weight: 800; line-height: .9; font-variant-numeric: tabular-nums; letter-spacing: -1px; }
  .pct small { font-size: 30px; font-weight: 700; color: var(--dim); margin-left: 2px; }
  .stats { display: grid; grid-template-columns: auto auto; gap: 4px 14px; text-align: right; padding-bottom: 4px; }
  .stats .k { font-size: 12px; color: var(--dim); text-transform: uppercase; letter-spacing: 1px; align-self: center; }
  .stats .v { font-size: 16px; font-weight: 700; font-variant-numeric: tabular-nums; }
  .stats .v.best { color: var(--gold); }

  .track { position: relative; height: 10px; margin-top: 14px; border-radius: 999px; background: rgba(255,255,255,.1); overflow: hidden; }
  .fill { position: absolute; inset: 0 auto 0 0; width: 0%; border-radius: 999px; background: linear-gradient(90deg, #f6f8ff, #ffffff); transition: width .1s linear; }
  .startmark { position: absolute; top: -3px; bottom: -3px; width: 3px; border-radius: 2px; background: #7fd6ff; left: 0%; display: none; }
  .runs { display: none; flex-wrap: wrap; gap: 5px; margin-top: 8px; }
  .runs.show { display: flex; }
  .runs span {
    font-size: 12px; font-weight: 700; padding: 2px 8px; border-radius: 999px; font-variant-numeric: tabular-nums;
    background: rgba(255,255,255,.08); color: var(--ink);
  }
  .runs span.top { background: rgba(255,210,63,.18); color: var(--gold); }
  .bestmark { position: absolute; top: -3px; bottom: -3px; width: 3px; border-radius: 2px; background: var(--gold); left: 0%; box-shadow: 0 0 8px rgba(255,210,63,.8); }

  .deaths { display: flex; align-items: flex-end; gap: 1px; height: 22px; margin-top: 6px; }
  .deaths div { flex: 1; background: var(--bad); border-radius: 1px 1px 0 0; opacity: .85; min-height: 0; transition: height .3s ease; }
  .legend { display: flex; justify-content: space-between; font-size: 11px; color: var(--dim); margin-top: 4px; font-variant-numeric: tabular-nums; }

  .flash {
    position: absolute; inset: 0; border-radius: 22px; display: flex; align-items: center; justify-content: center;
    font-size: 40px; font-weight: 900; letter-spacing: 3px; color: #0e1020;
    background: var(--gold); opacity: 0; pointer-events: none;
  }
  .flash.go { animation: flash 2.2s ease forwards; }
  @keyframes flash {
    0% { opacity: 0; transform: scale(.96); }
    10% { opacity: 1; transform: scale(1.02); }
    20% { transform: scale(1); }
    75% { opacity: 1; }
    100% { opacity: 0; }
  }

  .mark {
    margin-top: 12px; padding-top: 9px; border-top: 1px solid rgba(255,255,255,.1);
    text-align: center; font-size: 11px; font-weight: 700; letter-spacing: 2.4px;
    text-transform: uppercase; color: rgba(255, 210, 63, .75);
  }

  body.compact .deaths, body.compact .legend, body.compact .creator { display: none; }
  body.compact .pct { font-size: 48px; }
</style>
</head>
<body>
<div class="card hidden" id="card">
  <div class="top">
    <div class="level" id="level">Level</div>
    <div class="tags">
      <span class="tag sp" id="startpos">STARTPOS</span>
      <span class="tag" id="practice">PRACTICE</span>
    </div>
  </div>
  <div class="creator" id="creator"></div>

  <div class="mid">
    <div class="pct"><span id="pct">0</span><small>%</small></div>
    <div class="stats">
      <span class="k" id="bestlabel">Best</span><span class="v best" id="best">0%</span>
      <span class="k">Attempt</span><span class="v" id="attempt">1</span>
      <span class="k">Session</span><span class="v" id="time">0:00</span>
    </div>
  </div>

  <div class="track"><div class="fill" id="fill"></div><div class="startmark" id="startmark"></div><div class="bestmark" id="bestmark"></div></div>
  <div class="runs" id="runs"></div>
  <div class="deaths" id="deaths"></div>
  <div class="legend"><span id="deathcount">0 deaths</span><span id="total"></span></div>

  <div class="mark">Drumstick's Live Overlay</div>

  <div class="flash" id="flash">NEW BEST</div>
</div>

<script>
  const params = new URLSearchParams(location.search);
  // Size: by default the card scales itself to fit the Browser Source / layer, whatever its size.
  // ?scale=1.5 still forces a fixed size.
  const fixedScale = params.get('scale');
  function fit() {
    const root = document.documentElement.style;
    if (fixedScale) { root.setProperty('--scale', fixedScale); return; }
    const c = document.getElementById('card');
    const w = c.offsetWidth, h = c.offsetHeight;
    if (!w || !h) return;
    const s = Math.min((window.innerWidth - 32) / w, (window.innerHeight - 32) / h);
    root.setProperty('--scale', Math.max(0.2, s).toFixed(4));
  }
  window.addEventListener('resize', fit);
  if (params.get('compact') === '1') document.body.classList.add('compact');
  const always = params.get('always') === '1';

  const $ = id => document.getElementById(id);
  const BUCKETS = 50;
  const bars = [];
  for (let i = 0; i < BUCKETS; i++) { const d = document.createElement('div'); $('deaths').appendChild(d); bars.push(d); }

  let lastFlash = 0;
  const fmtTime = s => {
    s = Math.floor(s);
    const h = Math.floor(s / 3600), m = Math.floor(s % 3600 / 60), sec = s % 60;
    return h ? `${h}:${String(m).padStart(2, '0')}:${String(sec).padStart(2, '0')}` : `${m}:${String(sec).padStart(2, '0')}`;
  };
  const num = n => Number(n).toLocaleString('en-US');

  function render(s) {
    const root = document.documentElement.style;
    if (s.alpha !== undefined) root.setProperty('--alpha', s.alpha / 100);
    if (s.bg !== undefined) root.setProperty('--bg', s.bg / 100);
    $('card').classList.toggle('hidden', !s.inLevel && !always);
    if (!s.inLevel) { fit(); return; }

    $('level').textContent = s.level;
    $('creator').textContent = s.creator ? `by ${s.creator}` : '';
    $('practice').classList.toggle('show', !!s.practice);
    $('pct').textContent = Math.floor(s.percent);
    const sp = !!s.startpos;
    $('startpos').classList.toggle('show', sp);
    $('bestlabel').textContent = sp ? 'Best run' : 'Best';
    $('best').textContent = sp ? `${s.startPct}\u2013${s.runBest}%` : `${s.best}%`;
    $('startmark').style.display = sp ? 'block' : 'none';
    $('startmark').style.left = `calc(${s.startPct || 0}% - 1px)`;
    const runs = $('runs');
    runs.classList.toggle('show', sp && s.runs && s.runs.length > 0);
    if (sp && s.runs) {
      runs.innerHTML = '';
      for (const [a, b] of s.runs) {
        const chip = document.createElement('span');
        chip.textContent = `${a}\u2013${b}`;
        if (b >= s.runBest) chip.classList.add('top');
        runs.appendChild(chip);
      }
    }
    $('attempt').textContent = num(s.attempts);
    $('time').textContent = fmtTime(s.session);
    const from = sp ? (s.startPct || 0) : 0;
    $('fill').style.left = `${from}%`;
    $('fill').style.width = `${Math.max(0, Math.min(100, s.percent) - from)}%`;
    $('bestmark').style.left = `calc(${Math.min(100, sp ? s.runBest : s.best)}% - 1px)`;
    $('total').textContent = `${num(s.totalAttempts)} total attempts`;

    const counts = new Array(BUCKETS).fill(0);
    for (const p of s.deaths) counts[Math.min(BUCKETS - 1, Math.floor(p / (100 / BUCKETS)))]++;
    const most = Math.max(1, ...counts);
    counts.forEach((c, i) => { bars[i].style.height = `${(c / most) * 100}%`; });
    $('deathcount').textContent = `${num(s.deaths.length)} death${s.deaths.length === 1 ? '' : 's'} this session`;

    if (s.newBestAt && s.newBestAt !== lastFlash) {
      if (lastFlash !== 0) {
        const f = $('flash');
        f.classList.remove('go'); void f.offsetWidth; f.classList.add('go');
      }
      lastFlash = s.newBestAt;
    }
    fit();
  }

  async function poll() {
    try {
      const res = await fetch('/state', { cache: 'no-store' });
      render(await res.json());
    } catch {
      $('card').classList.add('hidden');
    }
    setTimeout(poll, 100);
  }
  poll();
</script>
</body>
</html>
)OVL";
