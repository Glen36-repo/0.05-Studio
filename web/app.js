// The screen. Everything it shows comes from /api/state; everything it changes goes back through /api/set and /api/do.
'use strict';
const $ = (q, el = document) => el.querySelector(q), $$ = (q, el = document) => [...el.querySelectorAll(q)];
const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => `&#${c.charCodeAt(0)};`);
const OFF = -100;
const db = (v) => v <= -99.5 ? 'Off' : (v > 0.04 ? '+' : v < -0.04 ? '\u2212' : '') + Math.abs(v).toFixed(1);
const ms = (v) => v.toFixed(1) + ' ms';
const panText = (v, st) => Math.abs(v) < 0.01 ? (st ? 'St' : 'C') : (v < 0 ? 'L ' : 'R ') + Math.round(Math.abs(v) * 100);
const PARTS = { v: 'Vocal', g: 'Guitar', b: 'Bass', d: 'Drums', o: 'Other' };
const SCREENS = ['Mix', 'Rack', 'Monitors', 'Scenes', 'Setup'];

let S = null, M = null, plugins = null;
let view = 'Mix', layer = 'All', rack = null, mix = 0, sceneId = null, moves = null, locked = false, message = '', live = true;

//---------------------------------------------------------------- talking to the mixer
const HEAD = { 'Content-Type': 'application/json', 'X-Studio': '1' };
const post = async (url, body) => {
  try { return await (await fetch(url, { method: 'POST', headers: HEAD, body: JSON.stringify(body) })).json(); }
  catch { return { ok: false, error: 'The mixer isn\u2019t answering.' }; }
};
const act = async (what, args = {}) => {
  const r = await post('/api/do', { do: what, ...args });
  say(r.ok ? r.note || '' : r.error);
  await refresh();
  return r;
};
// Fader moves are gathered up and sent 30 times a second.
const waiting = new Map();
let sending = false;
const set = (at, to) => { waiting.set(at, to); if (!sending) send(); };
const send = async () => {
  sending = true;
  while (waiting.size) {
    const list = [...waiting].map(([at, to]) => ({ at, to }));
    waiting.clear();
    const r = await post('/api/set', list);
    if (!r.ok) say(r.error);
    await new Promise((f) => setTimeout(f, 33));
  }
  sending = false;
};
let fetching = null;
const refresh = () => fetching ??= (async () => {
  try { S = await (await fetch('/api/state')).json(); draw(); } catch { /* the meter loop says so */ } finally { fetching = null; }
})();
const say = (t) => { message = t || ''; foot(); };

//---------------------------------------------------------------- finding things
const sources = () => [...S.inputs, ...S.fx];
const all = () => [...S.inputs, ...S.fx, ...S.mixes, S.main];
const byId = (id) => all().find((s) => s.id === id);
const cls = (s) => s.id === 'main' ? 'm' : S.mixes.includes(s) ? 'o' : s.part;
const cardMs = () => S.card.name ? S.card.inMs + S.card.outMs : 0;
const slowest = () => Math.max(0, ...S.inputs.map((s) => s.ms));
const speed = (t) => t <= 10 ? 'ok' : 'amber';

//---------------------------------------------------------------- faders
// Where each level sits on the fader, bottom to top.
const SCALE = [[0, OFF], [0.03, -60], [0.1, -40], [0.28, -20], [0.55, -10], [0.82, 0], [1, 10]];
const toPos = (v) => { if (v <= -60) return v <= -99.5 ? 0 : 0.03 * (v + 100) / 40; for (let i = 2; i < SCALE.length; i++) if (v <= SCALE[i][1]) { const [a, x] = SCALE[i - 1], [b, y] = SCALE[i]; return a + (b - a) * (v - x) / (y - x); } return 1; };
const toDb = (p) => { if (p <= 0.012) return OFF; if (p < 0.03) return -60; for (let i = 2; i < SCALE.length; i++) if (p <= SCALE[i][0]) { const [a, x] = SCALE[i - 1], [b, y] = SCALE[i]; return Math.round((x + (y - x) * (p - a) / (b - a)) * 10) / 10; } return 10; };
const fader = (at, v, name, meters) => `<div class="fader" tabindex="0" role="slider" aria-orientation="vertical" aria-label="${esc(name)} level" aria-valuemin="-100" aria-valuemax="10" aria-valuenow="${v}" aria-valuetext="${db(v)} dB" data-fader="${at}" style="--pos:${toPos(v)}">
  <div class="tick zero" style="bottom:82%"><span>0</span></div><div class="tick" style="bottom:55%"><span>10</span></div><div class="tick" style="bottom:28%"><span>20</span></div>
  <div class="slot"></div>${meters}<div class="cap"></div></div>`;
const meter = (id, n) => `<div class="meter"><i data-meter="${id}:${n}"></i></div>`;
const reading = (at, v, name) => `<button class="db" data-type="${at}" data-db="${at}" aria-label="${esc(name)} level, type a number">${db(v)}</button>`;
const slide = (at, v, name, col = 'f') => `<div class="slide ${col}" tabindex="0" role="slider" aria-label="${esc(name)}" aria-valuemin="-100" aria-valuemax="10" aria-valuenow="${v}" aria-valuetext="${db(v)} dB" data-fader="${at}" data-flat style="--pos:${toPos(v)}"><span>${esc(name)}</span><i></i><b data-db="${at}">${db(v)}</b></div>`;
const range = (at, v, name, lo, hi, unit) => `<div class="slide o" tabindex="0" role="slider" aria-label="${esc(name)}" aria-valuemin="${lo}" aria-valuemax="${hi}" aria-valuenow="${v}" data-range="${at}" data-lo="${lo}" data-hi="${hi}" data-unit="${unit}" style="--pos:${(v - lo) / (hi - lo)}"><span>${esc(name)}</span><i></i><b>${(v > 0 ? '+' : v < 0 ? '\u2212' : '') + Math.abs(v).toFixed(1)}</b></div>`;
const pan = (s) => `<div class="pan" tabindex="0" role="slider" aria-label="${esc(s.name)} pan" aria-valuemin="-100" aria-valuemax="100" aria-valuenow="${Math.round(s.pan * 100)}" aria-valuetext="${panText(s.pan, s.stereo)}" data-pan="${s.id}"><span>Pan</span><i style="--at:${(s.pan + 1) * 50}%"></i><b>${panText(s.pan, s.stereo)}</b></div>`;

const keep = (at, v) => {              // our own copy, so it shows straight away
  const [id, what, n] = at.split('/');
  if (id === 'group') { S.groups[what].level = v; return; }
  const s = byId(id);
  if (!s) return;
  if (what === 'send') s.sends[n] = v; else if (what === 'fx') s.fx[n] = v; else s[what] = v;
};
const levelOf = (at) => { const [id, what, n] = at.split('/'); if (id === 'group') return S.groups[what].level; const s = byId(id); return what === 'send' ? s.sends[n] : what === 'fx' ? s.fx[n] : s[what]; };
const moveTo = (at, v) => {
  v = Math.max(OFF, Math.min(10, v));
  keep(at, v); set(at, v);
  $$(`[data-fader="${at}"]`).forEach((el) => { el.style.setProperty('--pos', toPos(v)); el.setAttribute('aria-valuenow', v); el.setAttribute('aria-valuetext', db(v) + ' dB'); });
  $$(`[data-db="${at}"]`).forEach((el) => { el.textContent = db(v); });
};
const panTo = (id, v) => {
  v = Math.max(-1, Math.min(1, Math.abs(v) < 0.04 ? 0 : v));
  keep(id + '/pan', v); set(id + '/pan', v);
  $$(`[data-pan="${id}"]`).forEach((el) => { $('i', el).style.setProperty('--at', (v + 1) * 50 + '%'); $('b', el).textContent = panText(v, byId(id).stereo); el.setAttribute('aria-valuenow', Math.round(v * 100)); el.setAttribute('aria-valuetext', panText(v, byId(id).stereo)); });
};
const rangeTo = (el, v) => {
  const lo = +el.dataset.lo, hi = +el.dataset.hi;
  v = Math.round(Math.max(lo, Math.min(hi, v)) * 2) / 2;
  keep(el.dataset.range, v); set(el.dataset.range, v);
  el.style.setProperty('--pos', (v - lo) / (hi - lo)); el.setAttribute('aria-valuenow', v); $('b', el).textContent = (v > 0 ? '+' : v < 0 ? '\u2212' : '') + Math.abs(v).toFixed(1);
};

// Touching a fader never makes it jump: it moves by how far the finger moves.
let drag = null;
document.addEventListener('pointerdown', (e) => {
  const el = e.target.closest('[data-fader],[data-pan],[data-range]');
  if (!el || e.button || e.target.closest('[data-type]')) return;
  el.setPointerCapture(e.pointerId);
  const box = (el.matches('.slide,.pan') ? $('i', el) : el).getBoundingClientRect(), d = el.dataset;
  drag = { el, id: e.pointerId, x: e.clientX, y: e.clientY, box, flat: el.matches('.slide,.pan'), from: d.fader ? toPos(levelOf(d.fader)) : d.pan ? (byId(d.pan).pan + 1) / 2 : (levelOf(d.range) - d.lo) / (d.hi - d.lo), moved: false };
});
document.addEventListener('pointermove', (e) => {
  if (!drag || e.pointerId !== drag.id) return;
  const by = drag.flat ? (e.clientX - drag.x) / drag.box.width : (drag.y - e.clientY) / drag.box.height;
  if (!drag.moved && Math.abs(by) * (drag.flat ? drag.box.width : drag.box.height) < 3) return;
  drag.moved = true;
  const p = Math.max(0, Math.min(1, drag.from + by * (e.shiftKey ? 0.2 : 1))), d = drag.el.dataset;
  if (d.fader) moveTo(d.fader, toDb(p)); else if (d.pan) panTo(d.pan, p * 2 - 1); else rangeTo(drag.el, +d.lo + p * (d.hi - d.lo));
});
const drop = (e) => { if (drag && e.pointerId === drag.id) { drag = null; setTimeout(refresh, 80); } };
document.addEventListener('pointerup', drop);
document.addEventListener('pointercancel', drop);
document.addEventListener('dblclick', (e) => { const p = e.target.closest('[data-pan]'); if (p) panTo(p.dataset.pan, 0); });
document.addEventListener('keydown', (e) => {
  const el = document.activeElement, d = el?.dataset ?? {};
  const by = { ArrowUp: 1, ArrowRight: 1, ArrowDown: -1, ArrowLeft: -1, PageUp: 6, PageDown: -6 }[e.key];
  if (!by || locked || !(d.fader || d.pan || d.range)) return;
  e.preventDefault();
  if (d.fader) { const v = levelOf(d.fader); moveTo(d.fader, v <= -60 ? (by > 0 ? -40 : OFF) : v + by * 0.5); }
  else if (d.pan) panTo(d.pan, byId(d.pan).pan + by * 0.05);
  else rangeTo(el, levelOf(d.range) + by * 0.5);
});

//---------------------------------------------------------------- Mix
const LAYERS = { All: () => true, Vocals: (s) => s.part === 'v', Band: (s) => 'gbdo'.includes(s.part), FX: (s) => s.part === 'f' };
const plugRow = (p) => `<span class="${p.fault ? 'fault' : p.on ? '' : 'off'}">${esc(p.name)}${p.fault ? ' !' : ''}</span>`;
const plugList = (s) => { const n = s.plugins.length; return s.plugins.slice(0, n > 4 ? 3 : 4).map(plugRow).join('') + (n > 4 ? `<span class="add">${n - 3} more</span>` : n < 4 ? '<span class="add">+</span>' : ''); };
const stripHtml = (s) => `<section class="strip ${cls(s)}" aria-label="${esc(s.name)}">
  <button class="name" data-rack="${s.id}">${esc(s.name)}</button>
  <button class="plugs" data-rack="${s.id}" aria-label="${esc(s.name)} plugins">${plugList(s)}</button>
  <div class="mini"><span>${s.dry ? 'Plugins off' : 'Plugins'}</span><b class="${s.ms > 0.05 ? 'amber' : ''}">${ms(s.ms)}</b></div>
  ${pan(s)}
  ${fader(s.id + '/fader', s.fader, s.name, meter(s.id, 2) + (s.stereo ? meter(s.id, 3) : ''))}
  ${reading(s.id + '/fader', s.fader, s.name)}
  <div class="chip" data-chip="${s.id}">&nbsp;</div>
  <div class="ms"><button class="mute" data-flip="${s.id}/mute" aria-pressed="${s.mute}" aria-label="Mute ${esc(s.name)}">M</button>${S.soloOut >= 0 ? `<button class="solo" data-flip="${s.id}/solo" aria-pressed="${s.solo}" aria-label="Solo ${esc(s.name)}">S</button>` : ''}</div>
</section>`;
const drawMix = () => {
  const fxOff = S.fx.every((s) => s.mute), dry = all().every((s) => s.dry || !s.plugins.length) && all().some((s) => s.dry);
  return `<div class="scenebar"><span class="soft">Scene</span>${S.scenes.map((s) => `<button class="${s.id === S.sceneNow ? 'on' : ''}" data-scene="${s.id}">${esc(s.name)}</button>`).join('') || '<span class="soft">None saved yet. Set a mix up, then save it in Scenes.</span>'}
    <div class="seg end">${Object.keys(LAYERS).map((l) => `<button data-layer="${l}" aria-pressed="${l === layer}">${l}</button>`).join('')}</div></div>
  <div class="row grow" style="align-items:stretch;gap:12px;min-height:0"><div class="strips">${sources().filter(LAYERS[layer]).map(stripHtml).join('')}</div>
  <aside class="panel outs col" aria-label="Outputs" style="padding:12px"><h2 style="font-size:15px">Outputs</h2>
    <div class="set">${S.mixes.map((m, i) => `<div class="o">${reading(m.id + '/fader', m.fader, m.name)}${fader(m.id + '/fader', m.fader, m.name + ' monitor', meter(m.id, 2))}<button class="who" data-mix="${i}">${esc(m.name)}</button></div>`).join('')}
    <div class="m">${reading('main/fader', S.main.fader, 'Main')}${fader('main/fader', S.main.fader, 'Main', meter('main', 2) + meter('main', 3))}<button class="who" data-rack="main">MAIN</button></div></div>
    <div><span class="soft">Groups</span>${S.groups.map((g, i) => slide('group/' + i, g.level, g.name, 'vgf'[i])).join('')}</div>
    <div class="keys"><button data-do="mutefx" aria-pressed="${fxOff}" class="${fxOff ? 'on' : ''}">Mute FX</button><button data-do="tap">Tap ${Math.round(S.bpm)}</button><button data-do="dry" aria-pressed="${dry}" class="${dry ? 'on' : ''}">Plugins off</button></div>
  </aside></div>`;
};

//---------------------------------------------------------------- Rack
const card = (p, i, n) => {
  const extra = p.measuredMs != null && p.measuredMs - p.ms > 0.4;
  return `<section class="card ${p.fault ? 'fault' : p.on ? '' : 'off'}" aria-label="${esc(p.name)}">
  <div class="row"><span class="soft">${i + 1}</span><span class="soft grow">${esc(p.maker)}</span><button class="switch" role="switch" aria-checked="${p.on}" aria-label="${esc(p.name)} on" data-slot="${p.id}" data-on="${p.on ? 0 : 1}"></button></div>
  <div class="title">${esc(p.name)}</div>
  ${p.fault ? `<div class="amber grow">${esc(p.fault)}. ${p.missing ? 'Its settings are kept.' : 'The channel is running without it.'}</div><button data-do="retryPlugin" data-id="${p.id}">Try again</button>`
    : `<div class="grow"><b class="${p.ms > 0.5 || extra ? 'amber' : 'soft'}">${p.ms < 0.05 && !extra ? 'No delay' : 'Adds ' + ms(p.ms)}</b>${extra ? `<div class="amber">Measured ${ms(p.measuredMs)}. It doesn\u2019t say so.</div>` : ''}</div><button data-do="openPlugin" data-id="${p.id}">${p.open ? 'Bring to front' : 'Open'}</button>`}
  <div class="row"><button class="small" data-do="movePlugin" data-id="${p.id}" data-to="${i - 1}" ${i ? '' : 'disabled'} aria-label="Move ${esc(p.name)} earlier">\u25C0</button><button class="small" data-do="movePlugin" data-id="${p.id}" data-to="${i + 1}" ${i < n - 1 ? '' : 'disabled'} aria-label="Move ${esc(p.name)} later">\u25B6</button><button class="small end" data-do="removePlugin" data-id="${p.id}">Remove</button></div>
</section>`;
};
const drawRack = () => {
  const s = byId(rack) ?? S.inputs[0] ?? S.main;
  rack = s.id;
  const isIn = S.inputs.includes(s), isFx = S.fx.includes(s), isMix = S.mixes.includes(s), item = (x) => `<button class="${cls(x)}" data-rack="${x.id}" ${x === s ? 'aria-current="true"' : ''}>${esc(x.name)}</button>`;
  const after = isIn ? S.main.ms : 0, total = cardMs() + s.ms + after;
  return `<div class="list"><h3>Channels</h3>${S.inputs.map(item).join('')}<h3>FX and main</h3>${S.fx.map(item).join('')}${item(S.main)}<h3>Monitors</h3>${S.mixes.map(item).join('')}</div>
  <div class="grow col scroll ${cls(s)}">
    <div class="row" style="flex-wrap:wrap"><h2 style="font-size:24px;color:var(--col)">${esc(s.name)}</h2><span class="soft">${isIn ? 'Input ' + inName(s) : isFx ? 'FX return' : isMix ? 'Monitor mix' : 'Main mix'}</span>
      <button class="end" data-do="loadChain" ${S.chains.length ? '' : 'disabled'}>Load chain</button><button data-do="saveChain" ${s.plugins.length ? '' : 'disabled'}>Save chain</button><button data-do="copyChain" ${s.plugins.length ? '' : 'disabled'}>Copy to</button><button data-flip="${s.id}/dry" aria-pressed="${s.dry}" class="${s.dry ? 'on' : ''}">All off</button></div>
    <div class="chain"><div class="panel io"><b>IN</b><div class="bars">${meter(s.id, 0)}${s.stereo ? meter(s.id, 1) : ''}</div><b data-num="${s.id}:0"></b></div>
      ${s.plugins.map((p, i) => card(p, i, s.plugins.length)).join('')}
      ${s.plugins.length < 8 ? '<button class="add" data-do="add">Add<br>plugin</button>' : ''}
      <div class="panel io end"><b>OUT</b><div class="bars">${meter(s.id, 2)}${s.stereo ? meter(s.id, 3) : ''}</div><b data-num="${s.id}:2"></b></div></div>
    <div class="two">
      <section class="panel col"><h3>${isIn ? 'Level' : isFx ? 'Return' : 'Output'}</h3>${isIn ? range(s.id + '/trim', s.trim, 'Trim', -20, 20, 'dB') : ''}${slide(s.id + '/fader', s.fader, isIn || isFx ? 'In main' : 'Level', cls(s))}${isMix || s === S.main ? range(s.id + '/ceiling', s.ceiling, 'Loudest', -30, -1, 'dB') + '<span class="soft">Nothing louder than this gets out. 0 is as loud as the output goes.</span>' : ''}${isIn || isFx ? pan(s) : ''}${isIn ? S.fx.map((f, i) => slide(`${s.id}/fx/${i}`, s.fx[i], f.name)).join('') : ''}</section>
      <section class="panel col"><div class="row"><h3>${isFx ? 'Delay here' : 'Delay to the ' + (isMix ? 'monitor' : 'PA speakers')}</h3><b class="end ${speed(total)}">${ms(total)}</b></div><div class="bar" aria-hidden="true"><i style="width:${cardMs() / 0.2}%"></i><i style="width:${(s.ms + after) / 0.2}%"></i></div>
        <div class="row soft"><span>Sound card ${ms(cardMs())}</span><span class="end">These plugins ${ms(s.ms)}${after ? ', main ' + ms(after) : ''}</span></div>
        <span class="soft">${isMix ? 'Add the singer\u2019s own channel delay to this. ' : ''}Under 10 ms feels instant. Over 15 ms singers notice.</span>
        ${s.plugins.length && !isFx ? '<button data-do="measure">Check the real delay</button>' : ''}</section>
      <section class="panel col"><h3>${isFx ? 'Setting up an FX return' : 'If a plugin goes wrong'}</h3><span class="soft">${isFx ? 'Set its plugins to fully wet, no dry. With no plugin on, this stays silent. Feed it with ' + esc(s.name) + ' on each channel\u2019s rack.' : 'It\u2019s switched off straight away and the channel carries on without it. A plugin that takes the whole program down can still stop the sound.'}</span></section>
    </div></div>`;
};
const inName = (s) => s.in < 0 ? 'not set' : s.stereo ? `${s.in + 1} and ${s.in + 2}` : s.in + 1;

//---------------------------------------------------------------- Monitors
const drawMonitors = () => {
  mix = Math.min(mix, S.mixes.length - 1);
  if (mix < 0) return '<div class="panel">No monitor mixes yet. Add one in Setup.</div>';
  const m = S.mixes[mix];
  return `<div class="tabs">${S.mixes.map((x, i) => `<button data-mix="${i}" aria-pressed="${i === mix}"><b>${esc(x.name)}</b><small>${x.out < 0 ? 'No output' : 'Output ' + (x.out + 1)}${x.mute ? ', muted' : ''}</small></button>`).join('')}</div>
  <div class="row grow" style="align-items:stretch;gap:12px;min-height:0"><section class="panel grow col"><div class="row"><h2>What ${esc(m.name)} hears</h2><span class="soft">These only change this mix. Mutes are shared with the PA.</span></div>
    <div class="strips">${sources().map((s) => `<div class="strip ${cls(s)}"><button class="name" data-rack="${s.id}">${esc(s.name)}</button>${fader(`${s.id}/send/${mix}`, s.sends[mix], `${s.name} in ${m.name}'s mix`, meter(s.id, 2))}${reading(`${s.id}/send/${mix}`, s.sends[mix], s.name)}<div class="chip" data-chip="${s.id}">&nbsp;</div></div>`).join('')}</div></section>
  <aside class="col" style="width:330px;flex:none"><section class="panel grow col o"><div class="row"><h2>Speaker</h2><span class="end soft" data-lim="${m.id}"></span></div>
      <div class="row grow" style="align-items:stretch;min-height:0"><div class="col grow" style="gap:0">${fader(m.id + '/fader', m.fader, m.name + ' speaker', meter(m.id, 2))}${reading(m.id + '/fader', m.fader, m.name + ' speaker')}</div></div>
      ${range(m.id + '/ceiling', m.ceiling, 'Loudest', -30, -1, 'dB')}
      <div class="row soft"><span>Delay</span><b class="end ${speed(cardMs() + m.ms)}">${ms(cardMs() + m.ms)} plus the channel</b></div></section>
    <button data-flip="${m.id}/mute" aria-pressed="${m.mute}" class="${m.mute ? 'on' : ''}">${m.mute ? 'Muted. Turn back on' : 'Mute this speaker'}</button>
    <div class="row"><button class="grow" data-rack="${m.id}">Plugins (${m.plugins.length})</button><button class="grow" data-do="copyMix">Copy to</button></div></aside></div>`;
};

//---------------------------------------------------------------- Scenes
const COLS = { fader: 'Fader and FX', mute: 'Mute', pan: 'Pan', plugins: 'Plugins', monitors: 'Monitors' };
const moveText = (m) => m.what === 'mute' ? (m.to ? 'mutes' : 'unmutes') : m.what === 'pan' ? `pan ${panText(m.from)} to ${panText(m.to)}` : m.from === 'settings' ? `${esc(m.what)} settings` : typeof m.from === 'string' ? `${esc(m.what)} ${m.to}` : `${m.what === 'fader' ? '' : esc(m.what) + ' '}${db(m.from)} to ${db(m.to)}`;
const drawScenes = () => {
  const sc = S.scenes.find((x) => x.id === sceneId) ?? S.scenes.find((x) => x.id === S.sceneNow) ?? S.scenes[0];
  if (sc && sc.id !== sceneId) { sceneId = sc.id; peek(); }
  const list = `<aside class="col" style="width:240px;flex:none;gap:8px;overflow-y:auto">${S.scenes.map((x) => `<button data-pick="${x.id}" class="${x === sc ? 'on' : ''}" style="min-height:68px;text-align:left"><b>${esc(x.name)}</b><br><span class="soft">${x.id === S.sceneNow ? 'In use' : 'Saved ' + x.when}</span></button>`).join('')}<button data-do="newScene" style="border-style:dashed;background:none;min-height:56px">Save as new</button></aside>`;
  if (!sc) return list + '<section class="panel grow"><h2>No scenes yet</h2><p class="soft" style="margin-top:8px">Get a mix sounding right, then tap Save as new. It keeps faders, mutes, pans, FX, monitor mixes and plugin settings.</p></section>';
  const rows = [...sources(), S.main].filter((s) => sc.ticks[s.id]);
  return `${list}<section class="panel grow col"><div class="row"><div class="grow"><h2>What ${esc(sc.name)} changes</h2><span class="soft">Ticked: the scene sets it. Empty: it stays as it is now.</span></div><button data-do="renameScene">Rename</button><button data-do="deleteScene">Delete</button><button data-do="saveScene">Save over it</button></div>
    <div class="scroll grow"><table class="ticks"><thead><tr><th scope="col">Part</th>${Object.values(COLS).map((c) => `<th scope="col">${c}</th>`).join('')}</tr></thead><tbody>${rows.map((s) => `<tr class="${cls(s)}"><th scope="row">${esc(s.name)}</th>${Object.keys(COLS).map((c) => s.id === 'main' && ['pan', 'monitors'].includes(c) ? '<td></td>' : `<td><button data-tick="${s.id}" data-col="${c}" aria-pressed="${!!sc.ticks[s.id][c]}" aria-label="${esc(s.name)} ${COLS[c]}"></button></td>`).join('')}</tr>`).join('')}</tbody></table></div>
    <div class="row"><span>Faders glide for</span>${[0.5, 2, 4, 8].map((g) => `<button data-glide="${g}" class="small ${Math.abs(sc.glide - g) < 0.01 ? 'on' : ''}">${g} s</button>`).join('')}</div></section>
  <aside class="panel col" style="width:320px;flex:none"><h2>If you switch now</h2><span class="soft">${moves == null ? 'Looking\u2026' : moves.length ? `${moves.length} thing${moves.length > 1 ? 's' : ''} will change.` : 'Nothing would change.'}</span><div class="moves grow">${(moves ?? []).map((m) => `<div class="${m.strip === 'main' ? 'm' : m.part}"><b>${esc(m.name)}</b><span>${moveText(m)}</span></div>`).join('')}</div>
    <button class="go" style="min-height:56px" data-do="goScene" ${moves?.length ? '' : 'disabled'}>Switch to ${esc(sc.name)}</button></aside>`;
};
const peek = async () => { const id = sceneId; moves = null; const r = await post('/api/do', { do: 'previewScene', id }); if (id === sceneId && r.ok) { moves = r.moves; if (view === 'Scenes') draw(); } };

//---------------------------------------------------------------- Setup
const option = (v, t, now) => `<option value="${esc(v)}" ${String(v) === String(now) ? 'selected' : ''}>${esc(t)}</option>`;
const ports = (names, now, pair, none = 'None') => option(-1, none, now) + names.map((n, i) => pair && i + 1 >= names.length ? '' : option(i, pair ? `${i + 1} and ${i + 2}` : n.startsWith(i + 1) ? n : `${i + 1}  ${n}`, now)).join('') + (now >= names.length ? option(now, `${now + 1} (not on this card)`, now) : '');
const drawSetup = () => {
  const c = S.card, p = S.plugins, on = !!c.name && !c.stopped;
  return `<div class="grow setup scroll" style="display:grid;grid-template-columns:minmax(0,1.5fr) minmax(0,1.05fr) minmax(0,.9fr);gap:12px;align-items:start">
  <section class="panel col"><div><h2>Inputs</h2><span class="soft">Play something and watch for it moving.</span></div><table><thead><tr><th style="width:25%">Name</th><th style="width:20%">What</th><th style="width:22%">Input</th><th style="width:62px">Stereo</th><th></th><th style="width:48px"></th></tr></thead><tbody>${S.inputs.map((s) => `<tr class="${cls(s)}"><td><input type="text" maxlength="18" value="${esc(s.name)}" data-edit="${s.id}:name" aria-label="Name"></td>
    <td><select data-edit="${s.id}:part" aria-label="${esc(s.name)} is">${Object.entries(PARTS).map(([k, t]) => option(k, t, s.part)).join('')}</select></td><td><select data-edit="${s.id}:in" aria-label="${esc(s.name)} input">${ports(c.ins, s.in, s.stereo)}</select></td>
    <td><button class="switch" role="switch" aria-checked="${s.stereo}" aria-label="${esc(s.name)} stereo" data-stereo="${s.id}"></button></td><td><span class="lev"><i data-lev="${s.in}"></i></span></td><td><button class="x" data-do="remove" data-id="${s.id}" aria-label="Remove ${esc(s.name)}">\u2715</button></td></tr>`).join('')}</tbody></table><button data-do="addChannel" style="border-style:dashed;background:none">Add an instrument</button></section>
  <section class="panel col"><div><h2>Outputs</h2><span class="soft">Tone plays quietly for 2 seconds, even with the sound off.</span></div><table><tbody>
    <tr class="m"><th scope="row">MAIN</th><td><select data-edit="main:out" aria-label="Main outputs">${ports(c.outs, S.main.out, true)}</select></td><td><button class="small" data-tone="${S.main.out}" ${on ? '' : 'disabled'}>Tone L</button><button class="small" data-tone="${S.main.out + 1}" ${on ? '' : 'disabled'}>R</button></td></tr>
    ${S.mixes.map((m) => `<tr><td><input type="text" maxlength="18" value="${esc(m.name)}" data-edit="${m.id}:name" aria-label="Mix name"></td><td><select data-edit="${m.id}:out" aria-label="${esc(m.name)} output">${ports(c.outs, m.out)}</select></td><td><button class="small" data-tone="${m.out}" ${on && m.out >= 0 ? '' : 'disabled'}>Tone</button><button class="x" data-do="remove" data-id="${m.id}" aria-label="Remove ${esc(m.name)}">\u2715</button></td></tr>`).join('')}
    <tr><th scope="row" style="color:inherit">Solo</th><td colspan="2"><select id="solo" aria-label="Solo output">${ports(c.outs, S.soloOut, true, 'No solo')}</select></td></tr></tbody></table><button data-do="addMix" style="border-style:dashed;background:none">Add a monitor mix</button></section>
  <div class="col"><section class="panel col"><div class="row"><h2>Sound card</h2>${on ? `<b class="end ${speed(cardMs())}" style="font-size:24px">${ms(cardMs())}</b>` : ''}</div>
    <select id="card" aria-label="Sound card">${option('', 'Pick one', c.name || c.want ? 'x' : '')}${c.cards.map((x, i) => option(i, `${x.name}${x.type === 'ASIO' || S.pretend ? '' : ' (' + x.type + ', slow)'}`, x.name === (c.name || c.want) ? i : -1)).join('')}</select>
    ${c.problem ? `<span class="amber">${esc(c.problem)}</span><button data-do="card">Try again</button>` : ''}
    ${on ? `<span class="soft">Buffer. Smaller is quicker but works the PC harder.</span><div class="row" style="flex-wrap:wrap">${c.sizes.filter((n) => [16, 32, 64, 128, 256, 512].includes(n) || n === c.buffer).map((n) => `<button class="small ${n === c.buffer ? 'on' : ''}" data-buffer="${n}">${n}</button>`).join('')}${c.panel ? '<button class="small" data-do="panel">Its own settings</button>' : ''}</div>
    <div class="row"><span>${c.rate / 1000} kHz. Delay is what the card says. Test it to be sure.</span></div><div class="row"><span>Dropouts</span><b id="late" class="end"></b><button class="small" data-do="clearLate">Clear</button></div>` : ''}
    <span class="soft">Turn the Studio 192\u2019s own mixer down in Universal Control, or everyone hears everything twice.</span></section>
  <section class="panel col"><div class="row"><h2>Plugins</h2><b class="end">${p.found} found</b></div>${p.on ? `<span>Looking in ${esc(p.now)}, ${p.done} of ${p.total}. WaveShell holds all your Waves plugins and can take a few minutes.</span><button data-do="stopScan">Stop looking</button>` : `<span class="soft">VST3 plugins, FabFilter and Waves included.</span><div class="row"><button class="grow ${p.found ? '' : 'go'}" data-do="scan">Find plugins</button>${p.bad ? `<button data-do="bad">${p.bad} didn\u2019t open</button>` : ''}</div>`}</section>
  <span class="soft">Version ${esc(S.version)}</span></div></div>`;
};

//---------------------------------------------------------------- drawing
const busy = () => drag || (document.activeElement?.closest?.('main') && document.activeElement.matches('input,select'));
const draw = () => {
  if (!S) return;
  $('#nav').innerHTML = SCREENS.map((n) => `<button data-view="${n}" ${n === view ? 'aria-current="page"' : ''}>${n}</button>`).join('');
  foot(); head();
  if (busy()) return;
  const main = $('#main'), spots = $$('.scroll,.strips,.list,.moves', main).map((e) => [e.scrollTop, e.scrollLeft]), was = main.dataset.view, f = document.activeElement?.dataset, key = f && Object.entries(f).map(([k, v]) => `[data-${k}="${CSS.escape(v)}"]`).join('');
  main.className = ['Mix', 'Monitors'].includes(view) ? 'stack' : '';
  main.innerHTML = { Mix: drawMix, Rack: drawRack, Monitors: drawMonitors, Scenes: drawScenes, Setup: drawSetup }[view]();
  main.dataset.view = view;
  if (was === view) { $$('.scroll,.strips,.list,.moves', main).forEach((e, i) => { if (spots[i]) [e.scrollTop, e.scrollLeft] = spots[i]; }); if (key) $(key, main)?.focus({ preventScroll: true }); }
  paint();
};
const head = () => {
  const c = S.card, on = c.name && !c.stopped, total = cardMs() + slowest() + S.main.ms;
  $('#status').innerHTML = `<span><span class="dot ${on ? '' : 'bad'}"></span>${esc(on ? c.name : c.problem || 'Sound card stopped')}</span>${on ? `<span title="Sound card, slowest channel and main plugins together">Delay <b class="${speed(total) === 'ok' ? '' : 'amber'}">${ms(total)}</b></span><span>Load <b id="load"></b></span>` : ''}<button data-do="lock" aria-pressed="${locked}" class="${locked ? 'on' : ''}">${locked ? 'Unlock' : 'Lock'}</button>`;
  const broken = all().flatMap((s) => s.plugins.filter((p) => p.fault).map((p) => `${p.name} on ${s.name} is off: ${p.fault.toLowerCase()}`));
  const t = !live ? 'The mixer has stopped answering. Is the program still open?' : S.note || (broken.length ? broken.join('. ') + '.' : '');
  $('#alert').hidden = !t;
  $('#alert').innerHTML = esc(t) + (S.note && live ? '<button class="small end" data-do="noted">OK</button>' : '');
};
const foot = () => {
  if (!S) return;
  $('#foot').innerHTML = `<button id="sound" data-do="sound" class="${S.sound ? '' : 'go'}" aria-pressed="${S.sound}">${S.sound ? 'SOUND IS ON' : 'TURN SOUND ON'}</button><button id="undo" data-do="undo" ${S.undo ? '' : 'disabled'}>Undo</button><span aria-live="polite">${esc(message || (S.sound ? '' : 'The band can\u2019t hear anything until you turn the sound on.'))}</span><button class="stop" data-do="stop">STOP</button>`;
  document.body.classList.toggle('locked', locked);
};
const paint = () => {
  if (!M) return;
  $$('[data-meter]').forEach((el) => { const [id, n] = el.dataset.meter.split(':'); el.style.transform = `scaleY(${1 - Math.max(0, Math.min(1, ((M.strips[id]?.[n] ?? -100) + 60) / 60))})`; });
  $$('[data-num]').forEach((el) => { const [id, n] = el.dataset.num.split(':'), v = M.strips[id]?.[n] ?? -100; el.textContent = v < -70 ? '\u2013' : db(v); });
  $$('[data-lev]').forEach((el) => { el.style.clipPath = `inset(0 ${100 - 100 * Math.max(0, Math.min(1, ((M.ins[el.dataset.lev] ?? -100) + 60) / 60))}% 0 0)`; });
  $$('[data-lim]').forEach((el) => { const v = M.strips[el.dataset.lim]?.[4] ?? 0; el.textContent = v < -0.3 ? `Held back ${Math.abs(v).toFixed(0)} dB` : ''; });
  $$('[data-chip]').forEach((el) => {
    const s = byId(el.dataset.chip), m = M.strips[s?.id];
    if (!s || !m) return;
    const v = Math.max(m[2], m[3]), bad = s.plugins.find((p) => p.fault), hot = Math.max(m[0], m[1]) > -0.5;
    const [t, c] = s.mute ? ['MUTED', 'bad'] : hot ? ['TOO HOT', 'bad'] : bad ? ['PLUGIN OFF', 'warn'] : s.part === 'f' && !s.plugins.some((p) => p.on) ? ['NO PLUGIN', ''] : v < -70 ? ['QUIET', ''] : [Math.round(v) + ' dB', ''];
    el.textContent = t.replace('-', '\u2212'); el.className = 'chip ' + c;
  });
  const load = $('#load'), late = $('#late');
  if (load) { load.textContent = Math.round(M.load) + '%'; load.className = M.load > 75 ? 'amber' : ''; }
  if (late) late.textContent = M.late;
};

//---------------------------------------------------------------- small windows
const dialog = $('#dialog');
const ask = (html) => new Promise((done) => {
  dialog.innerHTML = `<form method="dialog" class="col">${html}</form>`;
  dialog.returnValue = '';
  dialog.onclose = () => done(dialog.returnValue === 'ok' ? Object.fromEntries(new FormData($('form', dialog))) : null);
  dialog.showModal();
  $('input,select', dialog)?.select?.();
});
const buttons = (t) => `<div class="row"><button value="ok" class="go end">${t}</button><button value="">Cancel</button></div>`;
const askName = async (title, was = '', t = 'Save') => (await ask(`<h2>${esc(title)}</h2><input type="text" name="name" maxlength="18" value="${esc(was)}" required aria-label="Name">${buttons(t)}`))?.name.trim();
const choose = async (title, list, t) => list.length ? (await ask(`<h2>${esc(title)}</h2><select name="to" aria-label="${esc(title)}">${list.map(([v, n]) => option(v, n)).join('')}</select>${buttons(t)}`))?.to : null;
const sure = (title, text, t) => ask(`<h2>${esc(title)}</h2><p>${esc(text)}</p>${buttons(t)}`);

const addPlugin = async () => {
  plugins = await (await fetch('/api/plugins')).json();
  if (!plugins.list.length) { if (await sure('No plugins found yet', 'Look through this PC for VST3 plugins now?', 'Find plugins')) { act('scan'); show('Setup'); } return; }
  dialog.onclose = null;
  dialog.innerHTML = `<div class="row"><h2 class="grow">Add to ${esc(byId(rack).name)}</h2><button data-close>Cancel</button></div><input type="search" placeholder="Search" aria-label="Search plugins"><div class="found"></div>`;
  const wide = byId(rack).stereo, fill = (q) => {
    const words = q.toLowerCase().split(/\s+/).filter(Boolean);
    const hits = plugins.list.filter((p) => words.every((w) => `${p.name} ${p.maker} ${p.kind}`.toLowerCase().includes(w))).sort((a, b) => a.maker.localeCompare(b.maker) || a.name.localeCompare(b.name));
    let last = null;
    $('.found', dialog).innerHTML = hits.map((p) => `${p.maker !== last ? `<h3>${esc(last = p.maker)}</h3>` : ''}<button data-plugin="${esc(p.id)}">${esc(p.name)}<small>${/mono/i.test(p.name) || /stereo/i.test(p.name) ? '' : p.ins === 1 && p.outs === 1 ? 'mono' : p.ins === 1 ? 'mono to stereo' : ''}</small></button>`).join('') || '<p class="soft">Nothing by that name.</p>';
  };
  fill('');
  $('input', dialog).oninput = (e) => fill(e.target.value);
  dialog.showModal();
  $('.found', dialog).onclick = async (e) => {
    const b = e.target.closest('[data-plugin]');
    if (!b) return;
    $('.found', dialog).innerHTML = `<p>Opening ${esc(b.firstChild.textContent)}\u2026</p>`;
    const r = await act('addPlugin', { id: rack, plugin: b.dataset.plugin });
    dialog.close();
    if (!r.ok) return;
    if (r.askMs != null) {
      const s = byId(rack), total = cardMs() + s.ms + r.askMs + (s === S.main ? slowest() : S.main.ms);
      if (await sure(`${r.name} adds ${ms(r.askMs)}`, `That makes ${ms(total)} to the PA. Under 10 ms feels instant, over 15 ms singers notice. It\u2019s in the chain, switched off for now.`, 'Turn it on')) { await post('/api/set', [{ at: `slot/${r.slot}/on`, to: 1 }]); await refresh(); }
    }
    if (r.slot) act('openPlugin', { id: r.slot });
  };
};
dialog.addEventListener('click', (e) => { if (e.target.closest('[data-close]')) dialog.close(); });

//---------------------------------------------------------------- buttons
const show = (v) => { document.activeElement?.blur(); view = v; if (v === 'Scenes') peek(); draw(); };
const DO = {
  sound: () => act('sound', { on: !S.sound }), stop: () => act('stop'), undo: () => act('undo'), noted: () => act('noted'),
  lock: () => { locked = !locked; draw(); say(locked ? 'Locked. STOP still works.' : ''); },
  mutefx: () => { const on = !S.fx.every((s) => s.mute); post('/api/set', S.fx.map((s) => ({ at: s.id + '/mute', to: on ? 1 : 0 }))).then(refresh); },
  dry: () => { const on = !all().every((s) => s.dry || !s.plugins.length) || !all().some((s) => s.dry); post('/api/set', all().map((s) => ({ at: s.id + '/dry', to: on ? 1 : 0 }))).then(refresh); },
  tap: () => act('tap'), add: addPlugin, measure: () => { say('Checking\u2026'); return act('measure', { id: rack }); },
  saveChain: async () => { const name = await askName('Save this chain', byId(rack).name + ' live'); if (name) act('saveChain', { id: rack, name }); },
  loadChain: async () => { const name = await choose('Load a chain', S.chains.map((c) => [c.name, `${c.name} (${c.plugins.join(', ')})`]), 'Load it'); if (name) act('loadChain', { id: rack, name }); },
  copyChain: async () => { const to = await choose('Copy these plugins to', all().filter((s) => s.id !== rack).map((s) => [s.id, s.name + (s.plugins.length ? ', replaces its plugins' : '')]), 'Copy'); if (to) act('copyChain', { id: rack, to }); },
  copyMix: async () => { const m = S.mixes[mix], to = await choose(`Copy ${m.name}'s mix to`, S.mixes.filter((x) => x !== m).map((x) => [x.id, x.name]), 'Copy'); if (to) act('copyMix', { id: m.id, to }); },
  newScene: async () => { const name = await askName('Save this mix as a scene', S.scenes.length ? '' : 'Full band'); if (name) { const r = await act('saveScene', { name }); if (r.ok) { sceneId = r.id; peek(); } } },
  saveScene: async () => { const s = S.scenes.find((x) => x.id === sceneId); if (await sure(`Save over ${s.name}?`, 'It takes on the mix as it is now. The ticks stay the same.', 'Save')) { await act('saveScene', { id: sceneId }); peek(); } },
  renameScene: async () => { const s = S.scenes.find((x) => x.id === sceneId), name = await askName('Rename the scene', s.name); if (name) act('editScene', { id: sceneId, name }); },
  deleteScene: async () => { const s = S.scenes.find((x) => x.id === sceneId); if (await sure(`Delete ${s.name}?`, 'The mix doesn\u2019t change.', 'Delete')) act('deleteScene', { id: sceneId }); },
  goScene: async () => { await act('goScene', { id: sceneId }); peek(); },
  addChannel: async () => { const name = await askName('Add an instrument', '', 'Add'); if (name) act('addChannel', { name: name.toUpperCase() }); },
  addMix: async () => { const name = await askName('Add a monitor mix', '', 'Add'); if (name) act('addMix', { name: name.toUpperCase() }); },
  bad: async () => { plugins = await (await fetch('/api/plugins')).json(); if (await ask(`<h2>These didn\u2019t open</h2><div class="found">${plugins.bad.map((b) => `<div class="panel"><b>${esc(b.name)}</b><br><span class="soft">${esc(b.why)}</span></div>`).join('')}</div>${buttons('Try them again')}`)) act('scan', { again: true }); },
};
document.addEventListener('click', async (e) => {
  const b = e.target.closest('button');
  if (!b || b.closest('dialog')) return;
  const d = b.dataset;
  if (d.do) return DO[d.do] ? DO[d.do](b) : act(d.do, { ...(d.id && { id: d.id }), ...(d.to != null && { to: +d.to }) });
  if (d.view) return show(d.view);
  if (d.rack) { rack = d.rack; return show('Rack'); }
  if (d.mix) { mix = +d.mix; return show('Monitors'); }
  if (d.layer) { layer = d.layer; return draw(); }
  if (d.flip) { const [id, what] = d.flip.split('/'), on = !byId(id)[what]; keep(d.flip, on); draw(); return post('/api/set', [{ at: d.flip, to: on ? 1 : 0 }]).then(refresh); }
  if (d.slot) return post('/api/set', [{ at: `slot/${d.slot}/on`, to: +d.on }]).then(refresh);
  if (d.type) { const v = await ask(`<h2>Level in dB</h2><input type="number" name="v" min="-60" max="10" step="0.1" value="${levelOf(d.type) <= -60 ? '' : levelOf(d.type)}" required aria-label="Level in dB">${buttons('Set')}`); if (v && v.v !== '') moveTo(d.type, +v.v); return; }
  if (d.scene) { sceneId = d.scene; return show('Scenes'); }
  if (d.pick) { sceneId = d.pick; draw(); return peek(); }
  if (d.tick) { await act('editScene', { id: sceneId, ticks: [{ strip: d.tick, col: d.col, on: b.getAttribute('aria-pressed') !== 'true' }] }); return peek(); }
  if (d.glide) return act('editScene', { id: sceneId, glide: +d.glide });
  if (d.stereo) return act('edit', { id: d.stereo, stereo: b.getAttribute('aria-checked') !== 'true' });
  if (d.tone) return act('tone', { out: +d.tone });
  if (d.buffer) { if (S.sound && !await sure('Change the buffer?', 'The sound turns off while it changes. Turn it back on after.', 'Change it')) return; return act('card', { buffer: +d.buffer }); }
});
document.addEventListener('change', (e) => {
  const el = e.target;
  if (el.closest('dialog')) return;
  const v = el.value;
  el.blur();
  if (el.dataset.edit) { const [id, what] = el.dataset.edit.split(':'); act('edit', { id, [what]: what === 'name' ? v.toUpperCase() : what === 'part' ? v : +v }); }
  else if (el.id === 'solo') act('soloOut', { out: +v });
  else if (el.id === 'card' && v !== '') act('card', S.card.cards[v]);
});

//---------------------------------------------------------------- meters, and noticing changes
(async () => {
  await refresh();
  for (;;) {
    try {
      M = await (await fetch('/api/meters')).json();
      if (!live) { live = true; await refresh(); }
      if (!S || (M.rev !== S.rev && !drag && !waiting.size)) await refresh();
      paint();
    } catch { if (live) { live = false; if (S) head(); } }
    await new Promise((f) => setTimeout(f, live ? 50 : 1000));
  }
})();
