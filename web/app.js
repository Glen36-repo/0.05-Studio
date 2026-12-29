// The screen. Everything it shows comes from /api/state; everything it changes goes back through /api/set and /api/do.
'use strict';
const $ = (q, el = document) => el.querySelector(q), $$ = (q, el = document) => [...el.querySelectorAll(q)];
const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => `&#${c.charCodeAt(0)};`);
const OFF = -100;
const db = (v) => v <= -99.5 ? 'Off' : (v > 0.04 ? '+' : v < -0.04 ? '\u2212' : '') + Math.abs(v).toFixed(1);
const ms = (v) => v.toFixed(1) + ' ms';
const panText = (v, st) => Math.abs(v) < 0.01 ? (st ? 'St' : 'C') : (v < 0 ? 'L ' : 'R ') + Math.round(Math.abs(v) * 100);
const PARTS = { v: 'Vocal', g: 'Guitar', b: 'Bass', d: 'Drums', o: 'Other' };
const SCREENS = ['Mix', 'Rack', 'Monitors', 'Tune', 'Soundcheck', 'Scenes', 'Recordings', 'Setup'];
const HOST = { Mix: 'Racks', Rack: 'Plugins', Scenes: 'Scenes', Recordings: 'Recordings', Setup: 'Setup' };       // the Plugin Host's screens: the same ones, less the mixing

let S = null, M = null, plugins = null;
let view = 'Mix', layer = 'All', rack = null, mix = 0, sceneId = null, moves = null, locked = false, message = '', live = true, held = false, byStep = false, withMonitors = true, learnTab = '', qr = null;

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
const set = (at, to, glide) => { waiting.set(at, { at, to, ...(glide && { glide }) }); if (!sending) send(); };
const send = async () => {
  sending = true;
  while (waiting.size) {
    const list = [...waiting.values()];
    waiting.clear();
    const r = await post('/api/set', list);
    if (!r.ok) say(r.error);
    await new Promise((f) => setTimeout(f, 33));
  }
  sending = false;
};
let fetching = null, claudeSeen = -1;
const refresh = () => fetching ??= (async () => {
  try { S = await (await fetch('/api/state')).json(); if (locked !== S.locked) locked = S.locked; if (claudeSeen >= 0 && S.claude.count !== claudeSeen) message = 'Claude ' + S.claude.said + '.'; claudeSeen = S.claude.count; draw(); if (view === 'Tune') peekTune(); } catch { /* the meter loop says so */ } finally { fetching = null; }
})();
const say = (t) => { message = t || ''; foot(); };

//---------------------------------------------------------------- finding things
const PC = 100;                                     // the input number for the PC's own sound
const band = () => S.inputs.filter((s) => s.in < PC);  // everyone but that
const sources = () => [...S.inputs, ...S.fx];
const all = () => S.host ? S.inputs : [...S.inputs, ...S.fx, ...S.mixes, S.main];
const byId = (id) => all().find((s) => s.id === id);
const cls = (s) => s.id === 'main' ? 'm' : S.mixes.includes(s) ? 'o' : s.part;
const saysMs = () => S.card.name ? S.card.inMs + S.card.outMs : 0;
// The Plugin Host can time the trip to the desk and back. That counts once it's been done on this buffer.
const timed = () => S.usb && S.usb.ms != null && S.card.name && S.usb.buffer === S.card.buffer && S.usb.rate === S.card.rate;
const cardMs = () => timed() ? S.usb.ms : saysMs();
const usbHtml = () => `<div class="row soft"><span>${timed() ? `Timed on channel ${S.usb.ch + 1}. The card says ${ms(saysMs())}` : 'What the sound card says, not timed yet'}</span></div>
    ${S.usb.said ? `<div class="amber">${esc(S.usb.said)}.</div>` : ''}<button data-do="delay" ${S.usb.running || S.sound ? 'disabled' : ''}>${S.usb.running ? 'Timing\u2026' : 'Time the USB delay'}</button>
    <span class="soft">Plays a short hiss down one rack\u2019s way back, with the sound off. On the desk that channel\u2019s input has to be USB with Digital Send on Pre. Leave it muted and out of Main: it still works.</span>`;
const slowest = () => Math.max(0, ...S.inputs.map((s) => s.ms));
const clock = (t) => `${Math.floor(t / 60)}:${String(Math.floor(t % 60)).padStart(2, '0')}`;
const signed = (v) => (v > 0.04 ? '+' : v < -0.04 ? '\u2212' : '') + Math.abs(v).toFixed(1);
const speed = (t) => t <= 10 ? 'ok' : 'amber';

//---------------------------------------------------------------- faders
// Where each level sits on the fader, bottom to top.
const SCALE = [[0, OFF], [0.03, -60], [0.1, -40], [0.28, -20], [0.55, -10], [0.82, 0], [1, 10]];
const toPos = (v) => { if (v <= -60) return v <= -99.5 ? 0 : 0.03 * (v + 100) / 40; for (let i = 2; i < SCALE.length; i++) if (v <= SCALE[i][1]) { const [a, x] = SCALE[i - 1], [b, y] = SCALE[i]; return a + (b - a) * (v - x) / (y - x); } return 1; };
const toDb = (p) => { if (p <= 0.012) return OFF; if (p < 0.03) return -60; for (let i = 2; i < SCALE.length; i++) if (p <= SCALE[i][0]) { const [a, x] = SCALE[i - 1], [b, y] = SCALE[i]; return Math.round((x + (y - x) * (p - a) / (b - a)) * 10) / 10; } return 10; };
const fader = (at, v, name, meters) => `<div class="fader" tabindex="0" role="slider" aria-orientation="vertical" aria-label="${esc(name)} level" aria-valuemin="-100" aria-valuemax="10" aria-valuenow="${v}" aria-valuetext="${db(v)} dB" data-fader="${at}" style="--pos:${toPos(v)}">
  ${TICKS}<div class="slot"></div>${meters}${MARKS}<div class="cap"></div></div>`;
const TICKS = [10, 5, 0, -5, -10, -20, -30, -40].map((v) => `<div class="tick ${v ? v % 10 ? 'fine' : '' : 'zero'}" style="bottom:${toPos(v) * 100}%"><span>${signed(v).replace('.0', '')}</span></div>`).join('');
const MARKS = `<div class="marks" aria-hidden="true">${[0, 6, 12, 18, 24, 36, 48, 60].map((n) => `<span style="bottom:${100 - n / 0.6}%">${n}</span>`).join('')}</div>`;      // the meter's own scale, dB under full
const meter = (id, n) => `<div class="meter"><i data-meter="${id}:${n}"></i><u></u></div>`;
// how far the compressor that's turning down the most is doing it: a bar down from the top, 20 dB in all
const squash = (s) => { const p = s.dry ? [] : s.plugins.filter((p) => p.says && p.on && !p.fault); return p.length ? `<div class="squash" data-squash="${p.map((x) => x.id).join(' ')}" title="Gain reduction: ${esc(p.map((x) => x.name).join(', '))}"><b></b><i></i></div>` : ''; };
const reading = (at, v, name) => `<button class="db" data-type="${at}" data-db="${at}" aria-label="${esc(name)} level, type a number">${db(v)}</button>`;
const slide = (at, v, name, col = 'f') => `<div class="slide ${col}" tabindex="0" role="slider" aria-label="${esc(name)}" aria-valuemin="-100" aria-valuemax="10" aria-valuenow="${v}" aria-valuetext="${db(v)} dB" data-fader="${at}" data-flat style="--pos:${toPos(v)}"><span>${esc(name)}</span><i></i><b data-db="${at}">${db(v)}</b></div>`;
const RANGE = { pos: (v, lo, hi, log) => log ? Math.log(v / lo) / Math.log(hi / lo) : (v - lo) / (hi - lo), at: (p, lo, hi, log) => log ? lo * (hi / lo) ** p : lo + p * (hi - lo) };
const rangeText = (v, log) => log ? (v < 1000 ? Math.round(v) + ' Hz' : (v / 1000).toFixed(1) + ' k') : signed(v);
const range = (at, v, name, lo, hi, log = '') => `<div class="slide o" tabindex="0" role="slider" aria-label="${esc(name)}" aria-valuemin="${lo}" aria-valuemax="${hi}" aria-valuenow="${v}" data-range="${at}" data-lo="${lo}" data-hi="${hi}" data-log="${log}" style="--pos:${RANGE.pos(v, lo, hi, log)}"><span>${esc(name)}</span><i></i><b>${rangeText(v, log)}</b></div>`;
const pan = (s) => `<div class="pan" tabindex="0" role="slider" aria-label="${esc(s.name)} pan" aria-valuemin="-100" aria-valuemax="100" aria-valuenow="${Math.round(s.pan * 100)}" aria-valuetext="${panText(s.pan, s.stereo)}" data-pan="${s.id}"><span>Pan</span><i style="--at:${(s.pan + 1) * 50}%"></i><b>${panText(s.pan, s.stereo)}</b></div>`;

// The same pan as a round knob, for the strips: lit from the middle out to where it points
const arc = (r, from, to, c) => { const pt = (t) => { const a = (135 + 270 * t) * Math.PI / 180; return `${(c + r * Math.cos(a)).toFixed(2)} ${(c + r * Math.sin(a)).toFixed(2)}`; }; return `M${pt(from)}A${r} ${r} 0 ${to - from > 2 / 3 ? 1 : 0} 1 ${pt(to)}`; };
const panSvg = (v) => { const p = (v + 1) / 2, a = 270 * p - 135; return `<svg width="44" height="42" viewBox="0 0 44 42" aria-hidden="true"><path class="track" d="${arc(18.5, 0, 1, 22)}"/><path class="lit" d="${arc(18.5, Math.min(0.488, p), Math.max(0.512, p), 22)}"/><circle cx="22" cy="22" r="13.5" fill="url(#metal)"/><path class="hand" d="M22 16V10" transform="rotate(${a} 22 22)"/></svg>`; };
const panKnob = (s) => pan(s).replace('class="pan"', 'class="pan round"').replace(/<i .*?<\/i>/, panSvg(s.pan));

const keep = (at, v) => {              // our own copy, so it shows straight away
  const [id, what, n] = at.split('/');
  if (id === 'group') { S.groups[what].level = v; return; }
  const s = byId(id);
  if (!s) return;
  if (what === 'send') s.sends[n] = v; else if (what === 'fx') s.fx[n] = v; else if (what === 'lane') s.split.levels[n] = v; else if (what === 'hz') s.split.hz = v; else if (what === 'knob') s.knobs[n].value = v; else s[what] = v;
};
const levelOf = (at) => { const [id, what, n] = at.split('/'); if (id === 'group') return S.groups[what].level; const s = byId(id); return what === 'send' ? s.sends[n] : what === 'fx' ? s.fx[n] : what === 'lane' ? s.split.levels[n] : what === 'hz' ? s.split.hz : what === 'knob' ? s.knobs[n].value : s[what]; };
const moveTo = (at, v, glide) => {
  v = Math.max(OFF, Math.min(10, v));
  set(at, v, glide); showLevel(at, v);
};
const showLevel = (at, v) => {
  keep(at, v);
  $$(`[data-fader="${at}"]`).forEach((el) => { el.style.setProperty('--pos', toPos(v)); el.setAttribute('aria-valuenow', v); el.setAttribute('aria-valuetext', db(v) + ' dB'); });
  $$(`[data-db="${at}"]`).forEach((el) => { el.textContent = db(v); });
};
const panTo = (id, v) => {
  v = Math.max(-1, Math.min(1, Math.abs(v) < 0.04 ? 0 : v));
  keep(id + '/pan', v); set(id + '/pan', v);
  $$(`[data-pan="${id}"]`).forEach((el) => { if (el.matches('.round')) $('svg', el).outerHTML = panSvg(v); else $('i', el).style.setProperty('--at', (v + 1) * 50 + '%'); $('b', el).textContent = panText(v, byId(id).stereo); el.setAttribute('aria-valuenow', Math.round(v * 100)); el.setAttribute('aria-valuetext', panText(v, byId(id).stereo)); });
};
const knobTo = (at, v) => {
  v = Math.round(Math.max(0, Math.min(1, v)) * 200) / 200;
  keep(at, v); set(at, v);
  $$(`[data-knob="${at}"]`).forEach((el) => { $('svg', el).outerHTML = knobSvg(v); el.setAttribute('aria-valuenow', Math.round(v * 100)); });
};
const rangeTo = (el, v, fine = false) => {
  const lo = +el.dataset.lo, hi = +el.dataset.hi;
  const log = el.dataset.log;
  v = Math.max(lo, Math.min(hi, v)); v = log ? Math.round(v) : fine ? Math.round(v * 10) / 10 : Math.round(v * 2) / 2;
  keep(el.dataset.range, v); set(el.dataset.range, v);
  el.style.setProperty('--pos', RANGE.pos(v, lo, hi, log)); el.setAttribute('aria-valuenow', v); $('b', el).textContent = rangeText(v, log);
};

// Touching a fader never makes it jump: it moves by how far the finger moves.
let drag = null;
document.addEventListener('pointerdown', (e) => {
  const el = e.target.closest('[data-fader],[data-pan],[data-range],[data-knob]');
  held = true;
  if (!el || e.button || e.target.closest('[data-type],.knob button')) return;
  if (e.ctrlKey && (el.dataset.fader || el.dataset.pan)) {     // Ctrl and click: 0 dB, or the centre
    if (locked) return;
    if (el.dataset.pan) panTo(el.dataset.pan, 0); else moveTo(el.dataset.fader, 0, 0.5);
    return;
  }
  el.setPointerCapture(e.pointerId);
  const box = (el.matches('.slide,.pan:not(.round)') ? $('i', el) : el).getBoundingClientRect(), d = el.dataset;
  drag = { el, id: e.pointerId, x: e.clientX, y: e.clientY, box, flat: el.matches('.slide,.pan'), from: d.fader ? toPos(levelOf(d.fader)) : d.pan ? (byId(d.pan).pan + 1) / 2 : d.knob ? levelOf(d.knob) : RANGE.pos(levelOf(d.range), +d.lo, +d.hi, d.log), moved: false };
  if (d.knob) drag.box = { height: 220 };
  if (el.matches('.round')) drag.box = { width: 160 };
});
document.addEventListener('pointermove', (e) => {
  if (!drag || e.pointerId !== drag.id) return;
  const by = drag.flat ? (e.clientX - drag.x + (drag.el.matches('.round') ? drag.y - e.clientY : 0)) / drag.box.width : (drag.y - e.clientY) / drag.box.height;
  if (!drag.moved && Math.abs(by) * (drag.flat ? drag.box.width : drag.box.height) < 3) return;
  drag.moved = true;
  const p = Math.max(0, Math.min(1, drag.from + by * (e.shiftKey ? 0.2 : 1))), d = drag.el.dataset;
  if (d.fader) moveTo(d.fader, toDb(p)); else if (d.pan) panTo(d.pan, p * 2 - 1); else if (d.knob) knobTo(d.knob, p); else rangeTo(drag.el, RANGE.at(p, +d.lo, +d.hi, d.log));
});
const drop = (e) => { setTimeout(() => { held = false; }, 30);  if (drag && e.pointerId === drag.id) { drag = null; setTimeout(refresh, 80); } };
document.addEventListener('pointerup', drop);
document.addEventListener('pointercancel', drop);
// The scroll wheel moves whatever fader, pan or knob it's over. Shift is finer. A scroll that started somewhere else
// carries on scrolling, so running down a page doesn't move the faders it passes.
const DIALS = ['fader', 'pan', 'range', 'knob'];
let wheel = { key: '', at: 0, left: 0 }, wheeling = '', wheelEnd = 0;
document.addEventListener('wheel', (e) => {
  const el = e.target.closest?.('[data-fader],[data-pan],[data-range],[data-knob]'), kind = el && DIALS.find((k) => el.dataset[k]), key = el ? kind + el.dataset[kind] : '';
  const now = performance.now(), same = now - wheel.at < 250;
  if (same && !wheel.key) { wheel.at = now; return; }
  if (!same || key !== wheel.key) wheel = { key, at: now, left: 0 };
  wheel.at = now;
  if (!el || e.ctrlKey || locked || drag) return;
  e.preventDefault();
  const by = -(e.deltaY || (e.shiftKey ? e.deltaX : 0)) / (e.deltaMode === 1 ? 3 : e.deltaMode === 2 ? 1 : 100);
  wheel.left += Math.max(-3, Math.min(3, by));
  const n = Math.trunc(wheel.left + Math.sign(wheel.left) * 0.01), d = el.dataset, up = n > 0, fine = e.shiftKey;
  if (!n) return;
  wheel.left -= n;
  wheeling = el.dataset[kind];
  clearTimeout(wheelEnd);
  wheelEnd = setTimeout(() => { wheeling = ''; refresh(); }, 300);
  if (kind === 'fader') {
    let v = levelOf(d.fader);
    for (let i = 0; i < Math.abs(n); i++) {
      if (v <= -60) v = up ? -40 : OFF;
      else { const s = v > -20 || (v === -20 && up) ? (fine ? 0.1 : 0.5) : fine ? 0.5 : 2; v = Math.round((v + (up ? s : -s)) * 10) / 10; if (v < -40) v = up ? -40 : OFF; }
    }
    moveTo(d.fader, v);
  } else if (kind === 'pan') panTo(d.pan, Math.round((byId(d.pan).pan + n * 0.05) * 20) / 20);
  else if (kind === 'knob') knobTo(d.knob, levelOf(d.knob) + n * (fine ? 0.005 : 0.02));
  else rangeTo(el, d.log ? levelOf(d.range) * 2 ** (n / (fine ? 24 : 12)) : levelOf(d.range) + n * (fine ? 0.1 : 0.5), fine);
}, { passive: false });
document.addEventListener('dblclick', (e) => { const p = e.target.closest('[data-pan]'); if (p) panTo(p.dataset.pan, 0); });
document.addEventListener('keydown', (e) => {
  const el = document.activeElement, d = el?.dataset ?? {};
  const by = { ArrowUp: 1, ArrowRight: 1, ArrowDown: -1, ArrowLeft: -1, PageUp: 6, PageDown: -6 }[e.key];
  if (!by || locked || !(d.fader || d.pan || d.range || d.knob)) return;
  e.preventDefault();
  if (d.fader) { const v = levelOf(d.fader); moveTo(d.fader, v <= -60 ? (by > 0 ? -40 : OFF) : v + by * 0.5); }
  else if (d.pan) panTo(d.pan, byId(d.pan).pan + by * 0.05);
  else if (d.knob) knobTo(d.knob, levelOf(d.knob) + by * 0.02);
  else rangeTo(el, d.log ? levelOf(d.range) * 2 ** (by / 12) : levelOf(d.range) + by * 0.5);
});

//---------------------------------------------------------------- Mix
const LAYERS = { All: () => true, Vocals: (s) => s.part === 'v', Band: (s) => 'gbdo'.includes(s.part), FX: (s) => s.part === 'f' };
// The light switches a plugin off and on, and it stays where it is with its settings. The name opens its window.
const plugRow = (s, p) => p.fault ? `<button class="fault" data-rack="${s.id}" title="Something went wrong. Look in the Rack">${esc(p.name)} !</button>`
  : `<div class="plug ${p.on ? '' : 'off'}"><button class="light" role="switch" aria-checked="${p.on}" aria-label="${esc(p.name)} on" data-slot="${p.id}" data-on="${p.on ? 0 : 1}" title="${p.on ? 'Tap to switch it off. It keeps its place and settings' : 'Off. Tap to switch it on'}"></button><button data-window="${p.id}" title="Open its window">${esc(p.name)}</button></div>`;
const plugList = (s) => { const n = s.plugins.length; return s.plugins.slice(0, n > 4 ? 3 : 4).map((p) => plugRow(s, p)).join('') + (n > 4 ? `<button class="add" data-rack="${s.id}">${n - 3} more</button>` : n < 4 ? `<button class="add" data-rack="${s.id}" aria-label="${esc(s.name)} plugins">${n ? '+' : '+ Plugin'}</button>` : ''); };
const stripHtml = (s) => `<section class="strip ${cls(s)}" aria-label="${esc(s.name)}">
  <div class="plugs">${plugList(s)}</div>
  <div class="mini"><span>${s.dry ? 'Plugins off' : 'Plugins'}</span><b class="${s.ms > 0.05 ? 'amber' : ''}">${ms(s.ms)}</b></div>
  ${fader(s.id + '/fader', s.fader, s.name, meter(s.id, 2) + (s.stereo ? meter(s.id, 3) : '') + squash(s))}
  ${panKnob(s)}
  ${reading(s.id + '/fader', s.fader, s.name)}
  <div class="chip" data-chip="${s.id}">&nbsp;</div>
  <div class="ms"><button class="mute" data-flip="${s.id}/mute" aria-pressed="${s.mute}" aria-label="Mute ${esc(s.name)}">M</button>${S.soloOut >= 0 ? `<button class="solo" data-flip="${s.id}/solo" aria-pressed="${s.solo}" aria-label="Solo ${esc(s.name)}">S</button>` : ''}</div>
  <button class="name" data-rack="${s.id}">${esc(s.name)}</button>
</section>`;
// The name under an output's fader mutes it. Its plugins are in the Rack, a monitor's mix in Monitors.
const plate = (s) => `<button class="who" data-flip="${s.id}/mute" aria-pressed="${s.mute}" aria-label="Mute ${esc(s.name)}" title="${s.mute ? 'Muted. Tap to turn it back on' : 'Tap to mute'}">${esc(s.name)}</button>`;
const drawMix = () => {
  const fxOff = S.fx.every((s) => s.mute), dry = all().every((s) => s.dry || !s.plugins.length) && all().some((s) => s.dry);
  return `<div class="scenebar"><span class="soft">Scene</span>${S.scenes.map((s) => `<button class="${s.id === S.sceneNow ? 'on' : ''}" data-scene="${s.id}">${esc(s.name)}</button>`).join('') || '<span class="soft">None saved yet. Set a mix up, then save it in Scenes.</span>'}
    <div class="seg end">${Object.keys(LAYERS).map((l) => `<button data-layer="${l}" aria-pressed="${l === layer}">${l}</button>`).join('')}</div></div>
  <div class="row grow" style="align-items:stretch;gap:12px;min-height:0"><div class="strips">${sources().filter(LAYERS[layer]).map(stripHtml).join('')}</div>
  <aside class="panel outs col" aria-label="Outputs" style="padding:12px"><h2 style="font-size:15px">Outputs</h2>
    <div class="set">${S.mixes.map((m, i) => `<div class="o">${reading(m.id + '/fader', m.fader, m.name)}${fader(m.id + '/fader', m.fader, m.name + ' monitor', meter(m.id, 2))}${plate(m)}</div>`).join('')}
    <div class="m">${reading('main/fader', S.main.fader, 'Main')}${fader('main/fader', S.main.fader, 'Main', meter('main', 2) + meter('main', 3) + squash(S.main))}${plate(S.main)}</div></div>
    <div><span class="soft">Groups</span>${S.groups.map((g, i) => slide('group/' + i, g.level, g.name, 'vgf'[i])).join('')}</div>
    <div class="keys"><button data-do="mutefx" aria-pressed="${fxOff}" class="${fxOff ? 'on' : ''}">Mute FX</button><button data-do="tap">Tap ${Math.round(S.bpm)}</button><button data-do="dry" aria-pressed="${dry}" class="${dry ? 'on' : ''}">Plugins off</button></div>
  </aside></div>`;
};

//---------------------------------------------------------------- Racks: the Plugin Host's Mix
const allDry = () => all().some((s) => s.dry) && all().every((s) => s.dry || !s.plugins.length);
const route = (s) => `<div class="route ${s.in < 0 || s.out < 0 ? 'amber' : ''}">${s.in < 0 ? 'No input' : inName(s)} \u2192 ${s.out < 0 ? 'nowhere' : outName(s)}</div>`;
const rackStrip = (s) => `<section class="strip ${cls(s)}" aria-label="${esc(s.name)}">
  ${route(s)}
  <div class="plugs">${plugList(s)}</div>
  <div class="mini"><span>${s.dry ? 'Plugins off' : 'Plugins'}</span><b class="${s.ms > 0.05 ? 'amber' : ''}">${ms(s.ms)}</b></div>
  ${fader(s.id + '/fader', s.fader, s.name, meter(s.id, 2) + (s.stereo ? meter(s.id, 3) : '') + squash(s))}
  ${reading(s.id + '/fader', s.fader, s.name)}
  <div class="chip" data-chip="${s.id}">&nbsp;</div>
  <div class="ms"><button class="mute" data-flip="${s.id}/mute" aria-pressed="${s.mute}" aria-label="Mute ${esc(s.name)}">M</button><button class="solo" data-flip="${s.id}/dry" aria-pressed="${s.dry}" aria-label="${esc(s.name)} plugins off">DRY</button></div>
  <button class="name" data-rack="${s.id}">${esc(s.name)}</button>
</section>`;
const drawRacks = () => { const worst = cardMs() + slowest();
  return `<div class="scenebar"><span class="soft">Scene</span>${S.scenes.map((s) => `<button class="${s.id === S.sceneNow ? 'on' : ''}" data-scene="${s.id}">${esc(s.name)}</button>`).join('') || '<span class="soft">None saved yet. Get the plugins right, then save them in Scenes.</span>'}</div>
  <div class="row grow" style="align-items:stretch;gap:12px;min-height:0"><div class="strips">${S.inputs.map(rackStrip).join('') || '<div class="panel">No racks yet. Add one in Setup.</div>'}</div>
  <aside class="panel col" aria-label="Delay" style="width:300px;flex:none"><div class="row"><h2 class="grow">Delay</h2><b class="${speed(worst)}" style="font-size:24px">${ms(worst)}</b></div>
    <div class="bar" aria-hidden="true"><i style="width:${cardMs() / 0.2}%"></i><i style="width:${slowest() / 0.2}%"></i></div><div class="row soft"><span>USB, there and back</span><b class="end">${ms(cardMs())}</b></div><div class="row soft"><span>Plugins, slowest rack</span><b class="end">${ms(slowest())}</b></div>
    ${usbHtml()}
    <span class="soft">Under 10 ms is fine in the PA, as long as the monitors stay on the dry channels.</span>
    <button data-do="tap">Tap ${Math.round(S.bpm)}</button>
    <span class="soft" style="margin-top:auto">DRY sends that channel back without its plugins. If this program stops, Auto Mix Live (with Control on) puts the channels\u2019 own strips back in Main. If the whole PC stops, do that on the desk.</span></aside></div>`;
};

//---------------------------------------------------------------- Rack
const extraDelay = (p) => p.measuredMs != null && p.measuredMs - p.ms > 0.4;
const delayText = (p) => `<b class="${p.ms > 0.5 || extraDelay(p) ? 'amber' : 'soft'}">${p.ms < 0.05 && !extraDelay(p) ? 'No delay' : 'Adds ' + ms(p.ms)}</b>`;
const toggle = (p) => `<button class="switch" role="switch" aria-checked="${p.on}" aria-label="${esc(p.name)} on" data-slot="${p.id}" data-on="${p.on ? 0 : 1}"></button>`;
const openOr = (p) => p.fault ? `<button data-do="retryPlugin" data-id="${p.id}">Try again</button>` : `<button class="open" data-window="${p.id}">${p.open ? 'Bring to front' : 'Open plugin'}</button>`;
const mover = (p, back, on) => `<button class="small" data-do="movePlugin" data-id="${p.id}" data-by="-1" ${back ? '' : 'disabled'} aria-label="Move ${esc(p.name)} earlier">\u25C0</button><button class="small" data-do="movePlugin" data-id="${p.id}" data-by="1" ${on ? '' : 'disabled'} aria-label="Move ${esc(p.name)} later">\u25B6</button>`;
const card = (p, i, back, on) => `<section class="card ${p.fault ? 'fault' : p.on ? '' : 'off'}" aria-label="${esc(p.name)}">
  <div class="row"><span class="soft">${i + 1}</span><span class="soft grow">${esc(p.maker)}</span>${toggle(p)}</div>
  ${p.fault ? `<div class="title">${esc(p.name)}</div>` : `<button class="title" data-window="${p.id}" title="Open its window">${esc(p.name)}</button>`}
  ${p.fault ? `<div class="amber grow">${esc(p.fault)}. ${p.missing ? 'Its settings are kept.' : 'The channel is running without it.'}</div>`
    : `<div class="grow">${delayText(p)}${extraDelay(p) ? `<div class="amber">Measured ${ms(p.measuredMs)}. It doesn\u2019t say so.</div>` : ''}${p.says ? `<div class="soft" data-less="${p.id}"></div>` : ''}</div>`}${openOr(p)}
  <div class="row">${mover(p, back, on)}<button class="x end" data-do="removePlugin" data-id="${p.id}" aria-label="Remove ${esc(p.name)}">\u2715</button></div>
</section>`;
const laneRow = (p) => `<div class="lanerow ${p.fault ? 'fault' : p.on ? '' : 'off'}">${toggle(p)}<div class="grow"><b>${esc(p.name)}</b><br><span class="soft">${p.fault ? esc(p.fault) : delayText(p) + (p.says ? `. <span data-less="${p.id}"></span>` : '')}</span></div>${openOr(p).replace('class="open"', '').replace('<button', '<button class="small"').replace('Open plugin', 'Open')}${mover(p, true, true)}<button class="x" data-do="removePlugin" data-id="${p.id}" aria-label="Remove ${esc(p.name)}">\u2715</button></div>`;
const addTo = (lane, text = 'Add<br>plugin') => `<button class="add" data-do="add" data-lane="${lane}">${text}</button>`;
const splitHtml = (s) => { const f = s.split.freq, side = (n) => s.plugins.filter((p) => p.lane === n), room = s.plugins.length < 8;
  return `<section class="split" aria-label="Split"><div class="row"><b>Split in two</b><div class="seg"><button class="small" data-freq="0" aria-pressed="${!f}">Side by side</button><button class="small" data-freq="1" aria-pressed="${f}">By frequency</button></div><button class="small end" data-do="unsplit">Remove split</button></div>
    ${[1, 2].map((n) => `<div class="side"><div class="row"><b style="color:var(--col)">${f ? ['', 'Lows', 'Highs'][n] : ['', 'A', 'B'][n]}</b><div class="grow">${slide(`${s.id}/lane/${n - 1}`, s.split.levels[n - 1], 'Level', cls(s))}</div></div>${side(n).map(laneRow).join('')}${room ? `<button class="small add" data-do="add" data-lane="${n}">Add plugin${side(n).length || f ? '' : '. Empty is the plain sound'}</button>` : ''}</div>`).join('')}
    ${f ? range(s.id + '/hz', s.split.hz, 'Split at', 40, 8000, 'log') : ''}</section>`; };
const knobSvg = (v) => `<svg width="92" height="84" viewBox="0 0 80 74" aria-hidden="true"><path class="track" d="${arc(31, 0, 1, 40)}"/>${v > 0.004 ? `<path class="lit" d="${arc(31, 0, v, 40)}"/>` : ''}<circle cx="40" cy="40" r="23" fill="url(#metal)"/><path class="hand" d="M40 30V20" transform="rotate(${270 * v - 135} 40 40)"/></svg>`;
const knobHtml = (s, k, i) => k.targets.length ? `<div class="knob" tabindex="0" role="slider" aria-label="${esc(k.name)}" aria-valuemin="0" aria-valuemax="100" aria-valuenow="${Math.round(k.value * 100)}" data-knob="${s.id}/knob/${i}">${knobSvg(k.value)}<b>${esc(k.name)}</b><span class="soft">${esc(k.targets[0].now ?? '')}${k.targets.length > 1 ? ` +${k.targets.length - 1}` : ''}</span><button class="small" data-editknob="${i}">Edit</button></div>`
  : `<button class="knob empty" data-editknob="${i}">Set up<br>knob ${i + 1}</button>`;
const drawRack = () => {
  const s = byId(rack) ?? S.inputs[0] ?? S.main, host = S.host;
  if (host && !S.inputs.length) return '<div class="panel">No racks yet. Add one in Setup.</div>';
  rack = s.id;
  const isIn = S.inputs.includes(s), isFx = S.fx.includes(s), isMix = S.mixes.includes(s), item = (x) => `<button class="${cls(x)}" data-rack="${x.id}" ${x === s ? 'aria-current="true"' : ''}>${esc(x.name)}</button>`;
  const after = isIn ? S.main.ms : 0, total = cardMs() + s.ms + after, sp = s.split.on, n = s.plugins.length, room = n < 8;
  const cards = (lane) => { const l = s.plugins.filter((p) => p.lane === lane); return l.map((p, i) => card(p, s.plugins.indexOf(p), i > 0 || lane === 3, i < l.length - 1 || (sp && lane === 0))).join(''); };
  return `<div class="list"><h3>${host ? 'Racks' : 'Channels'}</h3>${S.inputs.map(item).join('')}${host ? '' : `<h3>FX and main</h3>${S.fx.map(item).join('')}${item(S.main)}<h3>Monitors</h3>${S.mixes.map(item).join('')}`}</div>
  <div class="grow col scroll ${cls(s)}">
    <div class="row" style="flex-wrap:wrap"><h2 style="font-size:24px;color:var(--col)">${esc(s.name)}</h2><span class="soft">${host ? `From ${inName(s)}, back on ${outName(s)}` : isIn ? 'Input ' + inName(s) : isFx ? 'FX return' : isMix ? 'Monitor mix' : 'Main mix'}</span>
      <button class="end" data-do="loadChain" ${S.chains.length ? '' : 'disabled'}>Load chain</button><button data-do="saveChain" ${n ? '' : 'disabled'}>Save chain</button><button data-do="copyChain" ${n ? '' : 'disabled'}>Copy to</button><button data-do="ab" ${n ? '' : 'disabled'} title="Two versions of this channel\u2019s plugin settings, to compare">Settings ${s.ab === 'B' ? 'B' : 'A'}</button><button data-flip="${s.id}/dry" aria-pressed="${s.dry}" class="${s.dry ? 'on' : ''}">All off</button></div>
    <div class="chain ${sp ? 'tall' : ''}"><div class="panel io"><b>IN</b><div class="bars">${meter(s.id, 0)}${s.stereo ? meter(s.id, 1) : ''}</div><b data-num="${s.id}:0"></b></div>
      ${cards(0)}${sp ? splitHtml(s) + cards(3) + (room ? addTo(3, 'Add<br>after') : '') : (room ? addTo(0) : '') + '<button class="add" data-do="split">Split<br>in two</button>'}
      <div class="panel io end"><b>OUT</b><div class="bars">${meter(s.id, 2)}${s.stereo ? meter(s.id, 3) : ''}</div><b data-num="${s.id}:2"></b></div></div>
    <section class="panel" aria-label="Big knobs"><div class="row" style="margin-bottom:10px"><h3>Big knobs</h3><span class="soft">One knob can move several plugin settings at once.</span></div><div class="knobs">${s.knobs.map((k, i) => knobHtml(s, k, i)).join('')}</div></section>
    <div class="two">
      <section class="panel col"><h3>${host ? 'Back to the desk' : isIn ? 'Level' : isFx ? 'Return' : 'Output'}</h3>${isIn ? range(s.id + '/trim', s.trim, 'Trim', -20, 20) : ''}${slide(s.id + '/fader', s.fader, !host && (isIn || isFx) ? 'In main' : 'Level', cls(s))}${host || isMix || s === S.main ? range(s.id + '/ceiling', s.ceiling, 'Loudest', -30, -1) + '<span class="soft">Nothing louder than this gets out. 0 is as loud as the output goes.</span>' : ''}${!host && (isIn || isFx) ? pan(s) : ''}${isIn ? S.fx.map((f, i) => slide(`${s.id}/fx/${i}`, s.fx[i], f.name)).join('') : ''}</section>
      <section class="panel col"><div class="row"><h3>${isFx ? 'Delay here' : 'Delay to the ' + (isMix ? 'monitor' : 'PA speakers')}</h3><b class="end ${speed(total)}">${ms(total)}</b></div><div class="bar" aria-hidden="true"><i style="width:${cardMs() / 0.2}%"></i><i style="width:${(s.ms + after) / 0.2}%"></i></div>
        <div class="row soft"><span>Sound card ${ms(cardMs())}</span><span class="end">These plugins ${ms(s.ms)}${after ? ', main ' + ms(after) : ''}</span></div>
        <span class="soft">${isMix ? 'Add the singer\u2019s own channel delay to this. ' : ''}${sp ? 'In a split the slower side counts. ' : ''}Under 10 ms feels instant. Over 15 ms singers notice.</span>
        ${n && !isFx ? '<button data-do="measure">Check the real delay</button>' : ''}</section>
      <section class="panel col"><h3>${isFx ? 'Setting up an FX return' : 'If a plugin goes wrong'}</h3><span class="soft">${isFx ? 'Set its plugins to fully wet, no dry. With no plugin on, this stays silent. Feed it with ' + esc(s.name) + ' on each channel\u2019s rack.' : 'It\u2019s switched off straight away and the channel carries on without it. One that takes the whole program down stops the sound for a few seconds, until it opens again by itself.'}</span></section>
    </div></div>`;
};
const outName = (s) => s.stereo ? `${s.out + 1} and ${s.out + 2}` : s.out < 0 ? 'nothing' : s.out + 1;
const inName = (s) => s.in < 0 ? 'not set' : s.stereo ? `${s.in + 1} and ${s.in + 2}` : s.in + 1;

//---------------------------------------------------------------- Monitors
const RECIPE = { me: 'Me, over the band', mine: 'My instrument', singers: 'Other singers', guitars: 'Guitars', low: 'Drums and bass' };
const stepper = (name, v, attr, text = signed(v), who = name) => `<div class="stepper"><span>${esc(name)}</span><button ${attr} data-by="-1" aria-label="Less ${esc(who)}">\u2212</button><b>${text}</b><button ${attr} data-by="1" aria-label="More ${esc(who)}">+</button></div>`;
const drawMonitors = () => {
  mix = Math.min(mix, S.mixes.length - 1);
  if (mix < 0) return '<div class="panel">No monitor mixes yet. Add one in Setup.</div>';
  const m = S.mixes[mix];
  return `<div class="tabs">${S.mixes.map((x, i) => `<button data-mix="${i}" aria-pressed="${i === mix}"><b>${esc(x.name)}</b><small>${x.out < 0 ? 'No output' : 'Output ' + (x.out + 1)}${x.mute ? ', muted' : ''}</small></button>`).join('')}<button data-do="phones" style="flex:none;width:130px;text-align:center" class="${S.phones ? 'on' : ''}">Phones<small>${S.phones ? 'On' : 'Off'}</small></button></div>
  <div class="row grow" style="align-items:stretch;gap:12px;min-height:0"><section class="panel grow col"><div class="row"><h2>What ${esc(m.name)} hears</h2><span class="soft">These only change this mix. Mutes are shared with the PA. Tap MINE on what\u2019s ${esc(m.name)}\u2019s own.</span></div>
    <div class="strips">${sources().map((s) => `<div class="strip ${cls(s)}">${fader(`${s.id}/send/${mix}`, s.sends[mix], `${s.name} in ${m.name}'s mix`, meter(s.id, 2))}${reading(`${s.id}/send/${mix}`, s.sends[mix], s.name)}${s.part === 'f' ? '<div class="chip" style="min-height:40px">&nbsp;</div>' : `<button class="minebtn" data-mine="${s.id}" aria-pressed="${m.mine.includes(s.id)}">MINE</button>`}<button class="name" data-rack="${s.id}">${esc(s.name)}</button></div>`).join('')}</div></section>
  <aside class="col scroll" style="width:330px;flex:none"><section class="panel grow col" style="gap:8px"><h2>Auto recipe</h2><span class="soft">How loud each is against the others. AUTO builds this at soundcheck, unless Learn has saved a mix for this speaker.</span>
      ${Object.entries(RECIPE).map(([k, t]) => stepper(t, m.recipe[k], `data-recipe="${k}"`)).join('')}
      <div class="row" style="margin-top:auto"><button class="go grow" data-do="buildMix">Build this mix</button><button data-do="buildAll">Build all</button></div></section>
    <section class="panel col o" style="gap:4px"><div class="row"><h2>Speaker</h2><span class="end soft" data-lim="${m.id}"></span></div>${slide(m.id + '/fader', m.fader, 'Level', 'o')}${range(m.id + '/ceiling', m.ceiling, 'Loudest', -30, -1)}
      <div class="row soft"><span>Delay</span><b class="end ${speed(cardMs() + m.ms)}">${ms(cardMs() + m.ms)} plus the channel</b></div>
      <div class="row" style="margin-top:8px"><button class="grow ${m.mute ? 'on' : ''}" data-flip="${m.id}/mute" aria-pressed="${m.mute}">${m.mute ? 'Muted' : 'Mute'}</button><button class="grow" data-rack="${m.id}">Plugins (${m.plugins.length})</button><button class="grow" data-do="copyMix">Copy to</button></div></section></aside></div>`;
};

//---------------------------------------------------------------- Soundcheck
const kindCls = (k) => 'vgbdo'.includes(k) ? k : k === 'x' ? 'wrong' : k === 'k' ? 'k' : 'm';
const STEP = { band: 'Band together', mon: 'Monitor mixes', lock: 'Lock' };
const checkOn = () => M?.check && M.check.state === 'running';
const checkSteps = (c) => c.byStep ? `<ol class="steps">${c.steps.map((x, i) => `<li class="${x.state}"><button data-goto="${i}" ${c.state === 'running' ? '' : 'disabled'}><span>${i + 1}</span>${esc(x.id ? byId(x.id)?.name : STEP[x.what])}<small>${x.state === 'done' ? 'Done' : ''}</small></button></li>`).join('')}</ol>` : '<p class="soft" style="line-height:1.6">Play anything, all together or in bits. It slowly corrects the faders and monitors while you play, and locks once it has heard everyone and the mix has settled.</p>';
const checkPrompt = (c) => `<span class="over">${esc(c.prompt.over)}</span><h2>${esc(c.prompt.big)}</h2><span class="under">${esc(c.prompt.under)}</span>`;
const checkCards = (c) => c.cards.map((x) => { const s = byId(x.id); return s ? `<button class="cc ${cls(s)} ${x.state.replace(/ /g, '')}" data-card="${x.id}"><b>${esc(s.name)}</b><span class="lev2"><i style="width:${x.heard * 100}%"></i></span><span class="row"><small>${esc(x.note)}</small><b class="end">${db(x.fader)}</b></span></button>` : ''; }).join('');
// What Learn saved: the PA's balance, and what each person had in their speaker. A soundcheck goes back to these.
const learnedMix = (id) => S.learned.mon[id]?.sends;
const sendText = (v) => v <= -60 ? 'Off' : signed(v);
const goBack = (was, now, attr, name, text = signed) => was === undefined || Math.abs(was - now) < 0.05 ? '' : `<button class="small" ${attr} aria-label="Put ${esc(name)} back to what was learned">Learned ${text(was)}. Go back</button>`;
const learnedRows = () => {
  const m = S.mixes.find((x) => x.id === learnTab);
  if (!m) return band().map((s) => `<div class="target ${cls(s)}"><b>${esc(s.name)}</b><span class="soft grow" data-off="${s.id}"></span>${goBack(S.learned.was[s.id], s.target, `data-unlearn="${s.id}"`, s.name)}${stepper('', s.target, `data-target="${s.id}"`, signed(s.target), s.name)}</div>`).join('');
  const sends = learnedMix(m.id);
  if (!sends) return `<p class="soft" style="line-height:1.6">Nothing learned for this speaker yet, so a soundcheck builds it from its Auto recipe. Get it how ${esc(m.name)} likes it, then press Learn while the band plays.</p>`;
  return band().map((s) => { const x = sends[s.id]; return `<div class="target ${cls(s)}"><b>${esc(s.name)}</b>${x ? `<span class="grow"></span>${goBack(x.was, x.send, `data-unsend="${s.id}"`, s.name, sendText)}${stepper('', x.send, `data-lsend="${s.id}"`, sendText(x.send), s.name)}` : '<span class="soft grow">Not heard, so it\u2019s left where it is</span>'}</div>`; }).join('');
};
const learnedPanel = () => {
  const m = S.mixes.find((x) => x.id === learnTab);
  return `<section class="panel grow col" style="flex-grow:1.35"><div class="row"><div class="grow"><h2>What it learned${S.sceneNow ? ' for ' + esc(S.scenes.find((x) => x.id === S.sceneNow)?.name) : ''}</h2><span class="soft">${m ? `How much of each part ${esc(m.name)} gets, in dB. If someone\u2019s louder or quieter on the day, a soundcheck allows for it.` : 'How loud each part sits in the PA, in dB against the whole band without vocals.'} Changes here are used at the next soundcheck.</span></div><button data-do="learn">Learn this mix</button></div>
    <div class="seg wrap">${[{ id: '', name: 'PA' }, ...S.mixes].map((x) => `<button data-learntab="${x.id}" aria-pressed="${m ? m.id === x.id : !x.id}">${esc(x.name)}</button>`).join('')}</div>
    <div class="scroll grow">${learnedRows()}</div>${m && learnedMix(m.id) ? `<div class="row"><button class="small end" data-do="forgetMix" data-id="${m.id}">Forget this one and use the recipe</button></div>` : ''}</section>`;
};
const monitorPlan = () => {
  const [a, b] = [S.mixes.filter((m) => learnedMix(m.id)), S.mixes.filter((m) => !learnedMix(m.id))].map((l) => l.map((m) => esc(m.name)).join(', '));
  return !S.mixes.length ? '' : `<span class="soft">${[a && `As learned: ${a}.`, b && `From the Auto recipe: ${b}.`].filter(Boolean).join(' ')}</span>`;
};
const drawCheck = () => {
  const c = M?.check;
  if (S.check && c) {
    const on = c.state === 'running';
    return `<aside class="panel col" style="width:248px;flex:none"><div class="seg wide"><button data-mode="0" aria-pressed="${!c.byStep}" ${on ? '' : 'disabled'}>On the fly</button><button data-mode="1" aria-pressed="${c.byStep}" ${on ? '' : 'disabled'}>Step by step</button></div><div id="csteps" class="scroll grow">${checkSteps(c)}</div><span class="soft">Faders move 6 dB at most. Pans and plugins stay put.</span></aside>
    <div class="grow col"><section id="cprompt" class="prompt ${kindCls(c.prompt.kind)}" aria-live="polite">${checkPrompt(c)}</section><div id="ccards" class="ccards">${checkCards(c)}</div>
    <div class="row">${on ? `${c.byStep ? '<button data-press="redo">Do this step again</button><button data-press="skip">Skip</button>' : ''}<button data-press="lock">Lock what\u2019s set</button><button class="end" data-do="stopCheck">Stop the soundcheck</button>` : '<button class="go" data-do="closeCheck">Done</button><button data-do="startCheck">Go again</button>'}</div></div>`;
  }
  const down = band().filter((s) => s.fader <= -60 && !s.mute && s.in >= 0).length, f = S.finds;
  return `<section class="panel col" style="width:360px;flex:none"><h2>AUTO soundcheck</h2><span class="soft">Listens to each part after its plugins and sets the faders to their targets. Then it locks, and nothing moves by itself.</span>
    <div class="seg wide"><button data-pickmode="0" aria-pressed="${!byStep}">On the fly</button><button data-pickmode="1" aria-pressed="${byStep}">Step by step</button></div>
    <span class="soft">${byStep ? 'Calls people up one at a time: instruments, the band together, then each singer.' : 'The band mucks around, in any order. It slowly corrects the mix as you play, then locks once it settles.'}</span>
    <div class="row"><span class="grow">Set the monitor mixes too</span><button class="switch" role="switch" aria-checked="${withMonitors}" aria-label="Set the monitor mixes too" data-do="withMonitors"></button></div>${withMonitors ? monitorPlan() : ''}
    ${down ? `<div class="amber">${down} fader${down > 1 ? 's are' : ' is'} all the way down, so there\u2019s nothing to start from.</div><button data-do="bringUp">Bring ${down > 1 ? 'them' : 'it'} up to \u221212</button>` : ''}
    <button class="go" style="min-height:64px;font-size:20px;margin-top:auto" data-do="startCheck">START</button></section>
  ${learnedPanel()}
  <section class="panel grow col"><div class="row"><div class="grow"><h2>Analyse</h2><span class="soft">What the levels say that ears might miss.</span></div><button data-do="analyse">Analyse</button></div>
    <div class="scroll grow">${!f ? '<span class="soft">Uses the last 5 minutes of playing.</span>' : f.list.length ? f.list.map((x) => `<div class="find"><b>${esc(x.title)}</b><span class="soft">${esc(x.fix)}</span>${x.moves.length ? `<div class="row"><button class="small" data-fix="${esc(x.id)}">Fix</button><button class="small" data-keep="${esc(x.id)}">Keep</button></div>` : ''}</div>`).join('') : `<b class="ok">Nothing to fix.</b> <span class="soft">Heard ${f.seconds} seconds of playing.</span>`}</div></section>`;
};
const swap = (sel, html) => { const el = $(sel); if (el && el.dataset.was !== html) { el.dataset.was = html; el.innerHTML = html; } };
const paintCheck = () => {
  const c = M.check;
  if (!c) return;
  if (c.state === 'running') c.cards.forEach((x) => { const s = byId(x.id); if (s && Math.abs(s.fader - x.fader) > 0.02 && !waiting.has(x.id + '/fader') && wheeling !== x.id + '/fader' && !(drag && drag.el.dataset.fader === x.id + '/fader')) showLevel(x.id + '/fader', x.fader); });
  if (view !== 'Soundcheck' || held) return;
  swap('#csteps', checkSteps(c)); swap('#cprompt', checkPrompt(c)); swap('#ccards', checkCards(c));
  const p = $('#cprompt'); if (p) p.className = 'prompt ' + kindCls(c.prompt.kind);
};

//---------------------------------------------------------------- Recordings
const drawTape = () => {
  const t = M?.tape ?? {}, list = S.tape;
  return `<section class="panel col" style="width:380px;flex:none"><h2>Record</h2><div class="row" ${S.host ? 'hidden' : ''}><button class="grow ${S.taping.inputs ? 'on' : ''}" aria-pressed="${S.taping.inputs}" data-taping="inputs" ${t.recording ? 'disabled' : ''}>Every input</button><button class="grow ${S.taping.main ? 'on' : ''}" aria-pressed="${S.taping.main}" data-taping="main" ${t.recording ? 'disabled' : ''}>Main output</button></div><span class="soft">${S.taping.inputs ? `Each input goes to its own file before any plugins, so you can play it back later and work on the ${S.host ? 'plugins' : 'mix'} without the band. ` : ''}${S.taping.main ? 'Main is one stereo file, as mixed, even with the sound off.' : ''}</span>
    <div class="big" id="tclock">${clock(t.recording || t.playing ? t.at : 0)}</div><button class="${t.recording ? 'rec on' : 'rec'}" data-do="record">${t.recording ? 'STOP RECORDING' : 'RECORD'}</button><span class="soft">${[S.taping.inputs && `${band().filter((s) => s.in >= 0).length} inputs`, S.taping.main && 'the main output'].filter(Boolean).join(' and ')}, 24 bit. About ${Math.round(((S.taping.inputs ? band().reduce((n, s) => n + (s.in < 0 ? 0 : s.stereo ? 2 : 1), 0) : 0) + (S.taping.main ? 2 : 0)) * (S.card.rate || 48000) * 3 * 3600 / 1e9 * 10) / 10} GB an hour.</span><div><span class="soft">Saved in</span><br><b class="path">${esc(S.taping.folder)}</b></div><div class="row"><button class="grow" data-do="pickTakes" ${t.recording || t.playing ? 'disabled' : ''}>Change folder</button><button class="grow" data-do="showTakes">Show the files</button></div></section>
  <section class="panel grow col"><h2>Recordings</h2>${t.playing ? `<div class="playing"><div class="row"><b>Playing. The band\u2019s mics are off while this plays.</b><button class="end" data-do="stopPlay">Stop</button></div><input type="range" id="tseek" min="0" max="${Math.floor(t.length)}" value="${Math.floor(t.at)}" aria-label="Place in the recording"></div>` : ''}
    <div class="scroll grow">${list.length ? list.map((x) => `<div class="take"><div class="grow"><b>${esc(x.name)}</b><br><span class="soft">${esc(x.when)}, ${clock(x.secs)}, ${x.mb < 1000 ? Math.round(x.mb) + ' MB' : (x.mb / 1000).toFixed(1) + ' GB'}${x.onlyMain ? ', main output only' : ''}${x.lost ? ', has gaps' : ''}</span></div><button data-do="play" data-id="${esc(x.id)}" ${t.recording || x.onlyMain || t.playing === x.id ? 'disabled' : ''}>${t.playing === x.id ? 'Playing' : 'Play'}</button><button class="x" data-do="deleteTake" data-id="${esc(x.id)}" aria-label="Delete ${esc(x.name)}">\u2715</button></div>`).join('') : '<span class="soft">None yet.</span>'}</div></section>`;
};

//---------------------------------------------------------------- Scenes
const cols = () => S.host ? { fader: 'Level', mute: 'Mute', plugins: 'Plugins' } : COLS;
const COLS = { fader: 'Fader and FX', mute: 'Mute', pan: 'Pan', plugins: 'Plugins', monitors: 'Monitors' };
const moveText = (m) => m.what === 'mute' ? (m.to ? 'mutes' : 'unmutes') : m.what === 'pan' ? `pan ${panText(m.from)} to ${panText(m.to)}` : m.from === 'settings' ? `${esc(m.what)} settings` : typeof m.from === 'string' ? `${esc(m.what)} ${m.to}` : `${m.what === 'fader' ? '' : esc(m.what) + ' '}${db(m.from)} to ${db(m.to)}`;
const drawScenes = () => {
  const sc = S.scenes.find((x) => x.id === sceneId) ?? S.scenes.find((x) => x.id === S.sceneNow) ?? S.scenes[0];
  if (sc && sc.id !== sceneId) { sceneId = sc.id; peek(); }
  const list = `<aside class="col" style="width:240px;flex:none;gap:8px;overflow-y:auto">${S.scenes.map((x) => `<button data-pick="${x.id}" class="${x === sc ? 'on' : ''}" style="min-height:68px;text-align:left"><b>${esc(x.name)}</b><br><span class="soft">${x.id === S.sceneNow ? 'In use' : 'Saved ' + x.when}</span></button>`).join('')}<button data-do="newScene" style="border-style:dashed;background:none;min-height:56px">Save as new</button></aside>`;
  if (!sc) return list + `<section class="panel grow"><h2>No scenes yet</h2><p class="soft" style="margin-top:8px">Get a mix sounding right, then tap Save as new. It keeps ${S.host ? 'levels, mutes and plugin settings' : 'faders, mutes, pans, FX, monitor mixes and plugin settings'}.</p></section>`;
  const rows = (S.host ? S.inputs : [...sources(), S.main]).filter((s) => sc.ticks[s.id]);
  return `${list}<section class="panel grow col"><div class="row"><div class="grow"><h2>What ${esc(sc.name)} changes</h2><span class="soft">Ticked: the scene sets it. Empty: it stays as it is now.</span></div><button data-do="renameScene">Rename</button><button data-do="deleteScene">Delete</button><button data-do="saveScene">Save over it</button></div>
    <div class="scroll grow"><table class="ticks"><thead><tr><th scope="col">Part</th>${Object.values(cols()).map((c) => `<th scope="col">${c}</th>`).join('')}</tr></thead><tbody>${rows.map((s) => `<tr class="${cls(s)}"><th scope="row">${esc(s.name)}</th>${Object.keys(cols()).map((c) => s.id === 'main' && ['pan', 'monitors'].includes(c) ? '<td></td>' : `<td><button data-tick="${s.id}" data-col="${c}" aria-pressed="${!!sc.ticks[s.id][c]}" aria-label="${esc(s.name)} ${cols()[c]}"></button></td>`).join('')}</tr>`).join('')}</tbody></table></div>
    <div class="row"><span>Faders glide for</span>${[0.5, 2, 4, 8].map((g) => `<button data-glide="${g}" class="small ${Math.abs(sc.glide - g) < 0.01 ? 'on' : ''}">${g} s</button>`).join('')}</div></section>
  <aside class="panel col" style="width:320px;flex:none"><h2>If you switch now</h2><span class="soft">${moves == null ? 'Looking\u2026' : moves.length ? `${moves.length} thing${moves.length > 1 ? 's' : ''} will change.` : 'Nothing would change.'}</span><div class="moves grow">${(moves ?? []).map((m) => `<div class="${m.strip === 'main' ? 'm' : m.part}"><b>${esc(m.name)}</b><span>${moveText(m)}</span></div>`).join('')}</div>
    <button class="go" style="min-height:56px" data-do="goScene" ${moves?.length ? '' : 'disabled'}>Switch to ${esc(sc.name)}</button></aside>`;
};
const peek = async () => { const id = sceneId; moves = null; const r = await post('/api/do', { do: 'previewScene', id }); if (id === sceneId && r.ok) { moves = r.moves; if (view === 'Scenes') draw(); } };

//---------------------------------------------------------------- Tune
// One speaker at a time: a monitor, or one side of Main. T is what the mixer last said about the one that's showing.
let T = null, tuneAt = 'main/0', picker = null;      // the file picker isn't on the page, as that's drawn again while Windows' window is open
const speakers = () => [{ key: 'main/0', id: 'main', side: 0, name: `${S.main.name} left`, out: S.main.out }, { key: 'main/1', id: 'main', side: 1, name: `${S.main.name} right`, out: S.main.out < 0 ? -1 : S.main.out + 1 }, ...S.mixes.map((m) => ({ key: m.id + '/0', id: m.id, side: 0, name: m.name, out: m.out }))];
const speaker = () => speakers().find((x) => x.key === tuneAt) ?? speakers()[0];
const peekTune = async () => { const x = speaker(), r = await post('/api/do', { do: 'tuneSee', id: x.id, side: x.side }); if (r.ok && speaker().key === x.key) { T = { ...r, key: x.key }; if (view === 'Tune') draw(); } };
const hz = (v) => v < 1000 ? `${Math.round(v)} Hz` : `${(v / 1000).toFixed(v < 9950 ? 1 : 0)} kHz`;
const GX = (f) => 44 + 846 * Math.log2(f / 20) / 10, GY = (d) => 150 - 8 * Math.max(-17, Math.min(17, d));
const trace = (c, cl) => c ? `<path class="${cl}" d="M${c.map((d, i) => `${GX(20 * 2 ** (i / 24)).toFixed(1)} ${GY(d).toFixed(1)}`).join('L')}"/>` : '';
const graph = (t) => `<svg class="graph" viewBox="0 0 900 312" role="img" aria-label="How loud the speaker is from low to high">
  ${[-15, -10, -5, 0, 5, 10, 15].map((d) => `<path class="${d ? 'g' : 'g z'}" d="M44 ${GY(d)}H890"/><text x="38" y="${GY(d) + 4}" text-anchor="end">${d > 0 ? '+' : d < 0 ? '\u2212' : ''}${Math.abs(d)}</text>`).join('')}
  ${[20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000].map((f) => `<path class="g" d="M${GX(f)} 14V286"/><text x="${GX(f)}" y="304" text-anchor="${f === 20000 ? 'end' : 'middle'}">${f < 1000 ? f : f / 1000 + 'k'}</text>`).join('')}
  ${t.level ? `${t.lo > 21 ? `<rect class="gone" x="44" y="14" width="${GX(t.lo) - 44}" height="272"/>` : ''}${t.hi < 20000 ? `<rect class="gone" x="${GX(t.hi)}" y="14" width="${890 - GX(t.hi)}" height="272"/>` : ''}` : ''}
  ${trace(t.want, 'want')}${trace(t.level, 'was')}${trace(t.after ?? t.eq, 'now')}${trace(t.checked, 'checked')}
  ${t.bands.map((b, i) => b.on ? `<circle cx="${GX(b.hz)}" cy="${GY(b.db)}" r="10" class="${b.ring ? 'ring' : ''}"/><text class="n" x="${GX(b.hz)}" y="${GY(b.db) + 4}" text-anchor="middle">${i + 1}</text>` : '').join('')}</svg>`;
const bandRow = (b, i) => `<tr><th scope="row">${i + 1}</th><td><input type="number" min="20" max="20000" step="1" value="${b.hz}" data-band="${i}:hz" aria-label="Band ${i + 1} frequency in Hz"></td><td><input type="number" min="-15" max="6" step="0.5" value="${b.db}" data-band="${i}:db" aria-label="Band ${i + 1} dB"></td><td><input type="number" min="0.3" max="20" step="0.1" value="${b.q}" data-band="${i}:q" aria-label="Band ${i + 1} narrowness"></td><td class="soft">${b.ring ? 'Ringing' : 'Tone'}</td><td><button class="switch" role="switch" aria-checked="${b.on}" aria-label="Band ${i + 1} on" data-bandon="${i}"></button></td><td><button class="x" data-banddrop="${i}" aria-label="Remove band ${i + 1}">\u2715</button></td></tr>`;
const STAGES = { quiet: 'Listening to the room', level: 'Finding the level', sweep: 'Playing low to high', sums: 'Working it out' };
const tuneRunning = () => M?.tune ?? null;
const ringText = (r) => {
  const left = -r.after, buys = r.before - r.after;
  return `<div class="big small">${hz(r.hz)}</div><span>${left > 0 ? `rings first, and has <b>${left.toFixed(0)} dB</b> to go before it does` : `<b class="amber">would ring at this level.</b> It\u2019s ${(-left).toFixed(0)} dB over`}.${buys >= 1 ? ` The notches buy you ${buys.toFixed(0)} dB.` : ''}</span>
  <span class="soft">Heard by ${esc(r.mics.join(', '))}. ${r.guess ? 'Nobody\u2019s turned up in this speaker yet, so it\u2019s worked out as if they were all at 0. ' : 'It follows the faders. '}Plugins aren\u2019t counted, so a compressor that adds level leaves you less.</span>`;
};
const drawTune = () => {
  const x = speaker(), run = tuneRunning(), t = T?.key === x.key ? T : { bands: [], eq: null, spots: 0 }, tm = S.tune, ins = S.card.ins ?? [];
  if (T?.key !== x.key) setTimeout(peekTune);
  const uses = S.inputs.find((s) => s.in >= 0 && (s.in === tm.mic || (s.stereo && s.in + 1 === tm.mic)));
  const item = (y) => { const s = tm.speakers[y.key], live = byId(y.id).tuning; return `<button class="${y.id === 'main' ? 'm' : 'o'}" data-speaker="${y.key}" ${y.key === x.key ? 'aria-current="true"' : ''} ${run ? 'disabled' : ''}><span class="grow">${esc(y.name)}<br><small class="soft">${s?.draft ? 'Suggestion waiting' : live?.bands[y.side].length ? (live.on ? 'Tuned' : 'Tuned, off') : 'Not tuned'}</small></span></button>`; };
  const off = S.sound ? '<span class="amber">Turn the sound off first. It plays with everyone\u2019s mics off, so nothing can feed back.</span>' : '', dis = run || S.sound || x.out < 0 ? 'disabled' : '';
  return `<div class="list">${speakers().map(item).join('')}</div>
  <section class="panel grow col scroll"><div class="row"><h2>${esc(x.name)}</h2><span class="soft">${x.out < 0 ? 'No output. Set one in Setup' : 'Output ' + (x.out + 1)}</span>${t.used ? `<span class="end">EQ in use</span><button class="switch" role="switch" aria-checked="${t.on}" aria-label="EQ in use" data-do="tuneOn"></button>` : ''}</div>
    ${run ? `<div class="prompt m" style="min-height:300px"><span class="over">${STAGES[run.stage]}</span><h2 style="font-size:64px;letter-spacing:-1px">Keep quiet</h2><div class="lev2" style="max-width:420px"><i id="tdone" style="width:0"></i></div><button data-do="tuneStop">Stop</button></div>`
    : `${tm.said ? `<span aria-live="polite"><b>${esc(tm.said)}.</b></span>` : ''}${graph(t)}
    <div class="row key" style="flex-wrap:wrap">${t.level ? `<span class="was">Before</span><span class="now">${t.draft ? 'With the suggestion' : 'With the EQ'}</span><span class="want">Aiming for</span>${t.checked ? '<span class="checked">Checked</span>' : ''}` : '<span class="now">The EQ</span>'}${t.level && (t.lo > 21 || t.hi < 20000) ? `<span class="soft end">Plays from ${hz(t.lo)} to ${hz(t.hi)}. Outside that it\u2019s left alone.</span>` : ''}</div>`}
    ${t.draft && !run ? `<div class="row waiting"><b class="grow">This is a suggestion. The speaker doesn\u2019t have it yet.</b><button class="go" data-do="tuneUse">Use it</button><button data-do="tuneBin">Drop it</button></div>` : ''}
    ${t.bands.length ? `<table class="bands"><thead><tr><th></th><th>Hz</th><th>dB</th><th>Narrowness</th><th>For</th><th>On</th><th></th></tr></thead><tbody>${t.bands.map(bandRow).join('')}</tbody></table>` : ''}
    <div class="row"><button data-do="tuneAdd" ${run || t.bands.length >= 12 ? 'disabled' : ''}>Add a band</button>${t.used && !t.draft ? `<button data-do="tuneCheck" ${dis}>Check it with the mic</button>` : ''}${t.bands.length || t.spots || t.ring ? `<button class="end" data-do="tuneClear" ${run ? 'disabled' : ''}>Clear this speaker</button>` : ''}</div></section>
  <aside class="col scroll" style="width:340px;flex:none"><section class="panel col" style="gap:10px"><h2>Tone</h2><span class="soft">Uses the tuning mic. It plays quietly, then a slide from low to high, about 15 seconds in all. Put the mic where people listen, at ear height.</span>${off}
      <label class="col" style="gap:4px"><span class="soft">The tuning mic is in</span><select id="tmic" ${run ? 'disabled' : ''}>${option(-1, 'Pick an input', tm.mic)}${ins.map((n, i) => option(i, `${n.startsWith(i + 1) ? '' : i + 1 + '  '}${n}`, tm.mic)).join('')}</select></label>
      <span class="soft">It needs 48V. ${uses ? `<b class="amber">That\u2019s ${esc(uses.name)}\u2019s input: turn 48V off and plug ${esc(uses.name)} back in before you turn the sound on.</b>` : 'Turn 48V off before you plug anything else in there.'}</span>
      <div class="row"><span class="soft grow">${tm.file ? 'Using the mic\u2019s own file, <b>' + esc(tm.file) + '</b>' : 'The mic\u2019s own .txt file makes the top end right.'}</span><button class="small" data-do="${tm.file ? 'tuneNoFile' : 'tuneFile'}" ${run ? 'disabled' : ''}>${tm.file ? 'Remove' : 'Load it'}</button></div>
      <button class="go" style="min-height:56px" data-do="tuneSound" ${dis || (tm.mic < 0 ? 'disabled' : '')}>${t.spots ? 'Add another spot' : 'Measure'}</button>
      ${t.spots ? `<div class="row"><span class="grow soft">${t.spots} spot${t.spots > 1 ? 's' : ''} so far. Three or four around where people listen is best.</span><button class="small" data-do="tuneFresh" ${dis}>Start again</button></div>` : ''}
      <div class="seg wide"><button data-warm="0" aria-pressed="${!t.warm}" ${run ? 'disabled' : ''}>Flat</button><button data-warm="1" aria-pressed="${!!t.warm}" ${run ? 'disabled' : ''}>Warm</button></div><span class="soft">Flat is clearest for monitors. Warm has more bottom and a softer top, for the main speakers.</span></section>
    <section class="panel col" style="gap:10px"><h2>Ringing</h2><span class="soft">Uses the singers\u2019 own mics. Put them on their stands, switched on, with everything where it goes. It finds what would feed back first without it feeding back.</span>
      ${t.ring ? ringText(t.ring) : ''}<button data-do="tuneRing" ${dis}>Find ringing</button></section></aside>`;
};
const startTune = async (what, fresh = false) => { const x = speaker(), r = await act('tune', { id: x.id, side: x.side, kind: what, fresh }); if (r.ok) { await meters(); draw(); } };

//---------------------------------------------------------------- Setup
const option = (v, t, now) => `<option value="${esc(v)}" ${String(v) === String(now) ? 'selected' : ''}>${esc(t)}</option>`;
const ports = (names, now, pair, none = 'None') => option(-1, none, now) + names.map((n, i) => pair && i + 1 >= names.length ? '' : option(i, pair ? `${i + 1} and ${i + 2}` : n.startsWith(i + 1) ? n : `${i + 1}  ${n}`, now)).join('') + (now >= names.length ? option(now, `${now + 1} (not on this card)`, now) : '');
const updateHtml = () => {
  const u = S.update, t = u.state === 'downloading' ? `Downloading ${esc(u.found)}\u2026` : u.state === 'installing' ? 'Say Yes to Windows. The mixer closes, then opens again.' : u.text ? esc(u.text) : u.found ? `${esc(u.found)} is ready. It takes about a minute, and the sound has to be off.` : u.looked ? 'Up to date when it last looked.' : 'It looks for updates when it opens, then every four hours.';
  return `<section class="panel col"><div class="row"><h2 class="grow">Version ${esc(S.version)}</h2>${u.on && !u.state ? '<button class="small" data-do="updateCheck">Look for updates</button>' : ''}</div>
    ${u.on ? `<span class="${u.text ? 'amber' : 'soft'}">${t}</span>${u.found && !u.state ? `<button class="go" data-do="updateNow" ${S.sound ? 'disabled' : ''}>Update to ${esc(u.found)}</button>` : ''}` : ''}<span class="soft">Free and open source (AGPLv3). The code is at github.com/Glen36-repo/0.05-Studio</span></section>`;
};
const cardHtml = (c, on) => `<section class="panel col"><div class="row"><h2>Sound card</h2>${on ? `<b class="end ${speed(cardMs())}" style="font-size:24px">${ms(cardMs())}</b>` : ''}</div>
    <select id="card" aria-label="Sound card">${option('', 'Pick one', c.name || c.want ? 'x' : '')}${c.cards.map((x, i) => option(i, `${x.name}${x.type === 'ASIO' || S.pretend ? '' : ' (' + x.type + ', slow)'}`, x.name === (c.name || c.want) ? i : -1)).join('')}</select>
    ${c.problem ? `<span class="amber">${esc(c.problem)}</span><button data-do="card">Try again</button><span class="soft">It keeps looking for it, so it\u2019s picked up when it comes on.</span>` : ''}
    ${on ? `<span class="soft">Buffer. Smaller is quicker but works the PC harder.</span><div class="row" style="flex-wrap:wrap">${c.sizes.filter((n) => [16, 32, 64, 128, 256, 512].includes(n) || n === c.buffer).map((n) => `<button class="small ${n === c.buffer ? 'on' : ''}" data-buffer="${n}">${n}</button>`).join('')}${c.panel ? '<button class="small" data-do="panel">Its own settings</button>' : ''}</div>
    <div class="row"><span>${c.rate / 1000} kHz. Delay is what the card says. Test it to be sure.</span></div><div class="row"><span>Slowest moment just now</span><b id="worst" class="end"></b></div><span class="soft">Over 100% is a dropout. The bar along the top counts them. If Plugins goes up, pick a bigger buffer or switch a plugin off. If only In or Out does, look at the USB lead and what else the PC is doing.</span>` : ''}
    ${S.host ? '' : '<span class="soft">Turn the Studio 192\u2019s own mixer down in Universal Control, or everyone hears everything twice.</span>'}</section>`;
const pluginsHtml = (p) => `<section class="panel col"><div class="row"><h2>Plugins</h2><b class="end">${p.found} found</b></div>${p.on ? `<span>Looking in ${esc(p.now)}, ${p.done} of ${p.total}. WaveShell holds all your Waves plugins and can take a few minutes.</span><button data-do="stopScan">Stop looking</button>` : `<span class="soft">VST3 plugins, FabFilter and Waves included.</span><div class="row"><button class="grow ${p.found ? '' : 'go'}" data-do="scan">Find plugins</button>${p.bad ? `<button data-do="bad">${p.bad} didn\u2019t open</button>` : ''}</div>`}</section>`;
const startsHtml = () => `<section class="panel col"><div class="row"><h2 class="grow">Open when Windows starts</h2><button class="switch" role="switch" aria-checked="${S.startsUp}" aria-label="Open when Windows starts" data-do="startUp"></button></div><span class="soft">The sound still starts off.</span></section>`;
// The band's tablet, the Plugin Host's only
const tabletHtml = () => {
  const t = S.tablet, at = `${S.addresses[0] ?? 'this PC'}:${t.port}`;
  return `<section class="panel col"><div class="row"><h2 class="grow">Tablet</h2><button class="switch" role="switch" aria-checked="${t.on}" aria-label="Tablet" data-do="tablet"></button></div>
    <span class="soft">The band\u2019s Android tablet can work the racks: levels, big knobs, plugin settings, A and B, and dry. Only on your own network.</span>
    ${t.pin ? `<b style="font-size:26px">PIN ${t.pin.slice(0, 3)} ${t.pin.slice(3)}</b><span class="soft">Type it on the tablet in the next ${Math.ceil(t.left / 60)} min. It works once. If the tablet can\u2019t find this PC, type ${esc(at)}.</span>` : t.on ? `<div class="row"><span class="grow soft">This PC is ${esc(at)}</span><button class="small" data-do="tabletPin">Add a tablet</button></div>` : ''}
    ${t.tablets.map((x) => `<div class="row"><span class="grow">${esc(x.name)}, added ${esc(x.when)}</span><button class="small" data-do="tabletForget" data-id="${esc(x.id)}">Forget</button></div>`).join('')}</section>`;
};
// The Plugin Host's own two boxes in Setup
const rackSetup = (c, on) => `<section class="panel col"><div><h2>Racks</h2><span class="soft">Each vocal comes off the desk by USB, goes through its plugins, and goes back on its own spare channel.</span></div><table><thead><tr><th style="width:22%">Name</th><th style="width:20%">From the desk</th><th style="width:20%">Back to the desk</th><th style="width:62px">Stereo</th><th></th><th style="width:120px"></th></tr></thead><tbody>${S.inputs.map((s) => `<tr class="${cls(s)}"><td><input type="text" maxlength="18" value="${esc(s.name)}" data-edit="${s.id}:name" aria-label="Name"></td>
    <td><select data-edit="${s.id}:in" aria-label="${esc(s.name)} from">${ports(c.ins, s.in, s.stereo)}</select></td><td><select data-edit="${s.id}:out" aria-label="${esc(s.name)} back on">${ports(c.outs, s.out, s.stereo)}</select></td>
    <td><button class="switch" role="switch" aria-checked="${s.stereo}" aria-label="${esc(s.name)} stereo" data-stereo="${s.id}"></button></td><td><span class="lev"><i data-lev="${s.in}"></i></span></td><td><button class="small" data-tone="${s.out}" ${on && s.out >= 0 ? '' : 'disabled'}>Tone</button><button class="x" data-do="remove" data-id="${s.id}" aria-label="Remove ${esc(s.name)}">\u2715</button></td></tr>`).join('')}</tbody></table><span class="soft">Tone goes back to the desk quietly for 2 seconds, even with the sound off, to check it lands on the right channel.</span><button data-do="addChannel" style="border-style:dashed;background:none">Add a rack</button></section>
  <section class="panel col"><h2>On the desk</h2><ol class="how"><li><b>Save the scene first</b>, so it all goes back with one press.</li><li><b>Each channel\u2019s own strip:</b> Digital Send Options on Pre. Leave the rest as it is, in Main and in the monitors.</li><li><b>Each channel it comes back on</b> (${S.inputs.filter((s) => s.out >= 0).map(outName).join(', ') || 'none picked yet'}): input source USB, out of Main, out of every monitor, effect sends off. Its EQ, compressor and gate off.</li><li><b>Switch each one in Auto Mix Live:</b> Plugins at the top, with Control on. It puts the way back in Main and takes the channel\u2019s own strip out, and goes back to dry if this program stops.</li><li><b>Never both in Main.</b> The dry and the plugin sound together are hollow. Without Auto Mix Live, swap the two by hand.</li></ol><span class="soft">If this PC dies, recall a scene on the desk that has everything dry.</span></section>`;
// Spotify and anything else Windows plays, on a channel of its own
const pcSound = () => !S.inputs.some((s) => s.in >= PC) ? '<button data-do="addPc" style="border-style:dashed;background:none">Add PC sound, like Spotify</button>'
  : S.pc.problem ? `<span class="amber">PC sound: ${esc(S.pc.problem)}.</span>`
  : S.card.type !== 'ASIO' && !S.pretend ? '<span class="amber">PC sound needs an ASIO sound card. On this one it would feed back.</span>'
  : `<span class="soft">PC sound is whatever Windows is playing${S.pc.from ? ` to ${esc(S.pc.from)}` : ''}. The sound has to be on to hear it, so mute the mics if it\u2019s only music. AUTO and Learn leave it alone.</span>`;
const drawSetup = () => {
  const c = S.card, p = S.plugins, on = !!c.name && !c.stopped;
  if (S.host) return `<div class="grow setup scroll" style="display:grid;grid-template-columns:minmax(0,1.6fr) minmax(0,.95fr) minmax(0,.9fr);gap:12px;align-items:start">${rackSetup(c, on)}<div class="col">${cardHtml(c, on)}${pluginsHtml(p)}${tabletHtml()}${startsHtml()}${updateHtml()}</div></div>`;
  return `<div class="grow setup scroll" style="display:grid;grid-template-columns:minmax(0,1.5fr) minmax(0,1.05fr) minmax(0,.9fr);gap:12px;align-items:start">
  <section class="panel col"><div><h2>Inputs</h2><span class="soft">Play something and watch for it moving.</span></div><table><thead><tr><th style="width:25%">Name</th><th style="width:20%">What</th><th style="width:22%">Input</th><th style="width:62px">Stereo</th><th></th><th style="width:48px"></th></tr></thead><tbody>${S.inputs.map((s) => `<tr class="${cls(s)}"><td><input type="text" maxlength="18" value="${esc(s.name)}" data-edit="${s.id}:name" aria-label="Name"></td>
    <td><select data-edit="${s.id}:part" aria-label="${esc(s.name)} is">${Object.entries(PARTS).map(([k, t]) => option(k, t, s.part)).join('')}</select></td><td><select data-edit="${s.id}:in" aria-label="${esc(s.name)} input">${s.in >= PC ? ports(c.ins, -1, true).replace(' selected', '') : ports(c.ins, s.in, s.stereo)}${option(PC, 'PC sound', s.in)}</select></td>
    <td><button class="switch" role="switch" aria-checked="${s.stereo}" aria-label="${esc(s.name)} stereo" data-stereo="${s.id}" ${s.in >= PC ? 'disabled' : ''}></button></td><td><span class="lev"><i data-lev="${s.in}"></i></span></td><td><button class="x" data-do="remove" data-id="${s.id}" aria-label="Remove ${esc(s.name)}">\u2715</button></td></tr>`).join('')}</tbody></table><button data-do="addChannel" style="border-style:dashed;background:none">Add an instrument</button>${pcSound()}</section>
  <section class="panel col"><div><h2>Outputs</h2><span class="soft">Tone plays quietly for 2 seconds, even with the sound off.</span></div><table><tbody>
    <tr class="m"><th scope="row">MAIN</th><td><select data-edit="main:out" aria-label="Main outputs">${ports(c.outs, S.main.out, true)}</select></td><td><button class="small" data-tone="${S.main.out}" ${on ? '' : 'disabled'}>Tone L</button><button class="small" data-tone="${S.main.out + 1}" ${on ? '' : 'disabled'}>R</button></td></tr>
    ${S.mixes.map((m) => `<tr><td><input type="text" maxlength="18" value="${esc(m.name)}" data-edit="${m.id}:name" aria-label="Mix name"></td><td><select data-edit="${m.id}:out" aria-label="${esc(m.name)} output">${ports(c.outs, m.out)}</select></td><td><button class="small" data-tone="${m.out}" ${on && m.out >= 0 ? '' : 'disabled'}>Tone</button><button class="x" data-do="remove" data-id="${m.id}" aria-label="Remove ${esc(m.name)}">\u2715</button></td></tr>`).join('')}
    <tr><th scope="row" style="color:inherit">Solo</th><td colspan="2"><select id="solo" aria-label="Solo output">${ports(c.outs, S.soloOut, true, 'No solo')}</select></td></tr></tbody></table><button data-do="addMix" style="border-style:dashed;background:none">Add a monitor mix</button></section>
  <div class="col">${cardHtml(c, on)}
  ${pluginsHtml(p)}
  <section class="panel col"><div class="row"><h2 class="grow">Claude can change the mix</h2><button class="switch" role="switch" aria-checked="${S.claude.may}" aria-label="Claude can change the mix" data-do="claude"></button></div><span class="soft">${S.claude.may ? 'From Claude Desktop on this PC. It can change everything, and turn the sound on. Levels go up 6 dB at a time, and Undo works. It can change the Studio 192\u2019s own mixer too. This switch and Lock stop it.' : 'Claude can look, but not change anything.'}${S.claude.said ? ' Last thing: it ' + esc(S.claude.said) + '.' : ''}</span></section>
  <section class="panel col"><h2>Speakers</h2>${S.speakers.set ? `<div class="row"><span class="grow soft">On and Off are at the top. They go to Home Assistant at ${esc(S.speakers.at)}, which decides what gets switched.</span><button class="small" data-do="noSpeakers">Remove</button></div>` : '<span class="soft">Turn the speakers on and off from here, through Home Assistant. Paste its webhook address.</span><input type="text" id="hook" autocomplete="off" spellcheck="false" placeholder="http://homeassistant.local:8123/api/webhook/\u2026" aria-label="Webhook address">'}</section>
  ${startsHtml()}
  ${updateHtml()}</div></div>`;
};

//---------------------------------------------------------------- drawing
const busy = () => drag || held || wheeling || (document.activeElement?.closest?.('main') && document.activeElement.matches('input,select'));
const draw = () => {
  if (!S) return;
  if (S.host && !document.body.classList.contains('host')) { document.body.classList.add('host'); document.title = '0.05 Plugin Host'; $('.logo h1').textContent = 'PLUGIN HOST'; }
  $('#nav').innerHTML = (S.host ? Object.keys(HOST) : SCREENS).map((n) => `<button data-view="${n}" ${n === view ? 'aria-current="page"' : ''}>${S.host ? HOST[n] : n}${n === 'Setup' && S.update.found ? ' <span class="dot" title="There\u2019s an update"></span>' : ''}</button>`).join('');
  foot(); head();
  if (busy()) return;
  const main = $('#main'), spots = $$('.scroll,.strips,.list,.moves', main).map((e) => [e.scrollTop, e.scrollLeft]), was = main.dataset.view, f = document.activeElement?.dataset, key = f && Object.entries(f).map(([k, v]) => `[data-${k}="${CSS.escape(v)}"]`).join('');
  main.className = ['Mix', 'Monitors'].includes(view) ? 'stack' : '';
  main.innerHTML = { Mix: S.host ? drawRacks : drawMix, Rack: drawRack, Monitors: drawMonitors, Tune: drawTune, Soundcheck: drawCheck, Scenes: drawScenes, Recordings: drawTape, Setup: drawSetup }[view]();
  main.dataset.view = view;
  if (was === view) { $$('.scroll,.strips,.list,.moves', main).forEach((e, i) => { if (spots[i]) [e.scrollTop, e.scrollLeft] = spots[i]; }); if (key) $(key, main)?.focus({ preventScroll: true }); }
  paint();
};
const head = () => {
  const c = S.card, on = c.name && !c.stopped, total = cardMs() + slowest() + S.main.ms;
  $('#status').innerHTML = `<span id="tapeflag"></span><span class="cardname"><span class="dot ${on ? '' : 'bad'}"></span>${esc(on ? c.name : c.problem || 'Sound card stopped')}</span>${on ? `<span class="extra" title="Sound card and the slowest ${S.host ? 'rack' : 'channel and main plugins'} together">Delay <b class="${speed(total) === 'ok' ? '' : 'amber'}">${ms(total)}</b></span>` : ''}${S.speakers.set ? `<span class="speak">Speakers<button data-do="speakers" data-on="1" class="${S.speakers.last === true ? 'on' : ''}">On</button><button data-do="speakers" data-on="0" class="${S.speakers.last === false ? 'on' : ''}">Off</button></span>` : ''}<button data-do="lock" aria-pressed="${locked}" class="${locked ? 'on' : ''}">${locked ? 'Unlock' : 'Lock'}</button>`;
  const broken = all().flatMap((s) => s.plugins.filter((p) => p.fault).map((p) => `${p.name} on ${s.name} is off: ${p.fault.toLowerCase()}`));
  const t = !live ? 'The mixer has stopped answering. Is the program still open?' + (S.host ? ' If the PA has lost the vocals, bring the dry ones up on the desk.' : '') : S.note || (broken.length ? broken.join('. ') + '.' : '');
  $('#alert').hidden = !t;
  $('#alert').innerHTML = esc(t) + (S.note && live ? '<button class="small end" data-do="noted">OK</button>' : '');
};
const foot = () => {
  if (!S) return;
  $('#foot').innerHTML = `<button id="sound" data-do="sound" class="${S.sound ? '' : 'go'}" aria-pressed="${S.sound}">${S.sound ? 'SOUND IS ON' : 'TURN SOUND ON'}</button>${S.host ? `<button data-do="dry" aria-pressed="${allDry()}" class="${allDry() ? 'on' : ''}">ALL DRY</button>` : '<button id="autobtn" data-view="Soundcheck">AUTO</button>'}<button id="undo" data-do="undo" ${S.undo ? '' : 'disabled'}>Undo</button><span aria-live="polite">${esc(message || (S.sound ? '' : S.host ? 'Nothing goes back to the desk until you turn the sound on.' : 'The band can\u2019t hear anything until you turn the sound on.'))}</span><button class="stop" data-do="stop">STOP</button>`;
  document.body.classList.toggle('locked', locked);
};
const peaks = {};       // the line that hangs above each meter, falling 6 dB a second
let painted = 0;
const paint = () => {
  if (!M) return;
  const now = performance.now(), fall = Math.min(1, (now - painted) / 1000) * 6; painted = now;
  paintCheck();
  const t = M.tape, flag = $('#tapeflag'), say2 = t.recording ? `<b class="recflag">REC ${clock(t.at)}</b>` : t.playing ? `<b class="amber">PLAYING ${clock(t.at)}</b>` : M.tune ? '<b class="amber">TUNING</b>' : checkOn() ? '<b class="ok">SOUNDCHECK</b>' : '';
  const td = $('#tdone'); if (td && M.tune) { td.style.width = Math.round(100 * M.tune.done) + '%'; $('.prompt .over').textContent = STAGES[M.tune.stage]; }
  if (flag && flag.innerHTML !== say2) flag.innerHTML = say2;
  const tc = $('#tclock'); if (tc) tc.textContent = clock(t.recording || t.playing ? t.at : 0);
  const sk = $('#tseek'); if (sk && !held && document.activeElement !== sk) sk.value = t.at;
  $$('[data-off]').forEach((el) => { const v = M.off?.[el.dataset.off]; el.textContent = v == null ? '' : Math.abs(v) < 1.5 ? 'on target' : `${Math.abs(v).toFixed(1)} dB ${v < 0 ? 'low' : 'high'}`; });
  $$('[data-meter]').forEach((el) => { const [id, n] = el.dataset.meter.split(':'); const v = M.strips[id]?.[n] ?? -100, top = peaks[el.dataset.meter] = Math.max(v, (peaks[el.dataset.meter] ?? -100) - fall); el.style.transform = `scaleY(${1 - Math.max(0, Math.min(1, (v + 60) / 60))})`; const u = el.nextElementSibling; u.style.bottom = Math.min(99, (top + 60) / 0.6) + '%'; u.className = top <= -59 ? 'none' : top > -3 ? 'bad' : top > -10 ? 'warn' : ''; });
  $$('[data-num]').forEach((el) => { const [id, n] = el.dataset.num.split(':'), v = M.strips[id]?.[n] ?? -100; el.textContent = v < -70 ? '\u2013' : db(v); });
  $$('[data-lev]').forEach((el) => { el.style.clipPath = `inset(0 ${100 - 100 * Math.max(0, Math.min(1, (((+el.dataset.lev >= PC ? M.pc : M.ins[el.dataset.lev]) ?? -100) + 60) / 60))}% 0 0)`; });
  $$('[data-lim]').forEach((el) => { const v = M.strips[el.dataset.lim]?.[4] ?? 0; el.textContent = v < -0.3 ? `Held back ${Math.abs(v).toFixed(0)} dB` : ''; });
  $$('[data-squash]').forEach((el) => { const v = Math.max(0, ...el.dataset.squash.split(' ').map((id) => -(M.less?.[id] ?? 0))); el.lastChild.style.height = Math.min(100, v * 5) + '%'; el.firstChild.textContent = v > 0.05 ? v.toFixed(v < 9.95 ? 1 : 0) : ''; });
  $$('[data-less]').forEach((el) => { const v = M.less?.[el.dataset.less] ?? 0; el.textContent = v < -0.05 ? `Turning down ${Math.abs(v).toFixed(1)} dB` : 'Not turning down'; });
  $$('[data-chip]').forEach((el) => {
    const s = byId(el.dataset.chip), m = M.strips[s?.id];
    if (!s || !m) return;
    const v = Math.max(m[2], m[3]), bad = s.plugins.find((p) => p.fault), hot = Math.max(m[0], m[1]) > -0.5;
    const [t, c] = s.mute ? ['MUTED', 'bad'] : hot ? ['TOO HOT', 'bad'] : bad ? ['PLUGIN OFF', 'warn'] : s.part === 'f' && !s.plugins.some((p) => p.on) ? ['NO PLUGIN', ''] : v < -70 ? ['QUIET', ''] : M.off?.[s.id] != null ? (Math.abs(M.off[s.id]) < 1.5 ? ['ON TARGET', 'good'] : [`${M.off[s.id] < 0 ? 'LOW' : 'HIGH'} ${Math.abs(M.off[s.id]).toFixed(1)}`, 'warn']) : [Math.round(v) + ' dB', ''];
    el.textContent = t.replace('-', '\u2212'); el.className = 'chip ' + c;
  });
  health();
  const worst = $('#worst'); if (worst) { worst.textContent = Math.round(M.worst) + '%'; worst.className = 'end' + (M.worst > 80 ? ' amber' : ''); }
};
// The bar along the top. It's part of the page and never drawn again, only filled in.
const health = () => {
  const fill = (id, v, warn, bad) => { const known = v != null && v >= 0; $(`#${id}n`).textContent = known ? Math.round(v) + '%' : '\u2013'; const el = $('#' + id); el.style[id === 'hpeak' ? 'left' : 'width'] = Math.min(100, known ? v : 0) + '%'; el.className = v > bad ? 'bad' : v > warn ? 'warn' : ''; };
  const on = M.running && live;
  fill('hload', on ? M.load : null, 60, 85); fill('hpeak', on ? M.peak : null, 80, 100); fill('hcpu', live ? M.cpu : null, 80, 95); fill('hmem', live ? M.memory : null, 85, 95);
  for (const [id, n] of [['hin', M.lostIn], ['hout', M.lostOut], ['late', M.late]]) { const el = $('#' + id); el.textContent = n; el.className = n ? 'some' : ''; }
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
const buttons = (t) => `<div class="row"><button value="ok" class="go end">${t}</button><button value="" formnovalidate>Cancel</button></div>`;
const askName = async (title, was = '', t = 'Save') => (await ask(`<h2>${esc(title)}</h2><input type="text" name="name" maxlength="18" value="${esc(was)}" required aria-label="Name">${buttons(t)}`))?.name.trim();
const choose = async (title, list, t) => list.length ? (await ask(`<h2>${esc(title)}</h2><select name="to" aria-label="${esc(title)}">${list.map(([v, n]) => option(v, n)).join('')}</select>${buttons(t)}`))?.to : null;
const sure = (title, text, t) => ask(`<h2>${esc(title)}</h2><p>${esc(text)}</p>${buttons(t)}`);

const addPlugin = async (from) => {
  const lane = +(from?.dataset.lane ?? 0);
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
    $('.found', dialog).innerHTML = `<p>Opening ${esc(b.firstChild.textContent)}\u2026</p><p class="soft">The first time, it\u2019s tested away from the mix, so it can take a little while.</p>`;
    const r = await act('addPlugin', { id: rack, plugin: b.dataset.plugin, lane });
    dialog.close();
    if (!r.ok) return;
    if (r.askMs != null) {
      const s = byId(rack), total = cardMs() + s.ms + r.askMs + (s === S.main ? slowest() : S.main.ms);
      if (await sure(`${r.name} adds ${ms(r.askMs)}`, `That makes ${ms(total)} to the PA. Under 10 ms feels instant, over 15 ms singers notice. It\u2019s in the chain, switched off for now.`, 'Turn it on')) { await post('/api/set', [{ at: `slot/${r.slot}/on`, to: 1 }]); await refresh(); }
    }
    if (r.slot) act('openPlugin', { id: r.slot });
  };
};
// Move a setting in the plugin's own window and it shows up here, ready to go on the knob.
const editKnob = async (n) => {
  const id = rack, s = byId(id), k = structuredClone(s.knobs[n]);
  let last = null, open = true;
  await post('/api/do', { do: 'lastMoved', id, clear: true });
  const save = () => post('/api/do', { do: 'setKnob', id, n, name: k.name || $('input', dialog).value || 'KNOB ' + (n + 1), targets: k.targets.map(({ slot, index, fx, param, lo, hi }) => ({ slot, index, ...(fx != null && { fx }), param, lo, hi })) }).then((r) => { if (r.ok) return refresh().then(() => { k.targets = structuredClone(byId(id).knobs[n].targets); body(); }); say(r.error); });
  const body = () => { $('#ktargets').innerHTML = k.targets.map((t, i) => `<div class="ktarget"><div class="row"><b class="grow">${esc(t.plugin ? `${t.plugin}: ${t.param}` : `${t.param} send`)}</b><button class="x" data-kdel="${i}" aria-label="Take ${esc(t.param)} off the knob">\u2715</button></div><label>Knob down <input type="range" min="${t.fx != null ? -60 : 0}" max="${t.fx != null ? 10 : 1}" step="${t.fx != null ? 1 : 0.005}" value="${t.lo}" data-klo="${i}"><b>${esc(t.fx != null ? db(t.lo) : t.loText)}</b></label><label>Knob up <input type="range" min="${t.fx != null ? -60 : 0}" max="${t.fx != null ? 10 : 1}" step="${t.fx != null ? 1 : 0.005}" value="${t.hi}" data-khi="${i}"><b>${esc(t.fx != null ? db(t.hi) : t.hiText)}</b></label></div>`).join('') || '<p class="soft">Nothing on it yet.</p>'; };
  dialog.innerHTML = `<div class="row"><h2 class="grow">Big knob ${n + 1} on ${esc(s.name)}</h2><button data-close class="go">Done</button></div><input type="text" maxlength="12" placeholder="Name, like Boom or Air" value="${esc(k.name)}" aria-label="Knob name"><div class="panel col" style="gap:8px"><span class="soft">Open a plugin and move the setting you want on this knob.</span><div class="row" style="flex-wrap:wrap">${s.plugins.filter((p) => !p.fault).map((p) => `<button class="small" data-kopen="${p.id}">Open ${esc(p.name)}</button>`).join('')}${S.inputs.includes(s) ? S.fx.map((f, i) => `<button class="small" data-kfx="${i}">Add ${esc(f.name)} send</button>`).join('') : ''}</div><div class="row"><span class="grow" id="klast">Waiting for you to move something\u2026</span><button id="kadd" disabled>Add it</button></div></div><div id="ktargets" class="scroll"></div>`;
  body();
  dialog.onclose = () => { open = false; };
  dialog.onclick = (e) => {
    const b = e.target.closest('button'), d = b?.dataset;
    if (!b) return;
    if (d.kopen) post('/api/do', { do: 'openPlugin', id: d.kopen });
    if (d.kfx) { k.targets.push({ fx: +d.kfx, param: S.fx[d.kfx].name, lo: -40, hi: 0 }); save(); }
    if (d.kdel) { k.targets.splice(+d.kdel, 1); save(); }
    if (b.id === 'kadd' && last) { k.targets.push({ slot: last.slot, index: last.index, param: last.param, lo: Math.max(0, last.value - 0.15), hi: Math.min(1, last.value + 0.15) }); save(); }
  };
  dialog.onchange = (e) => { const d = e.target.dataset; if (d.klo) k.targets[d.klo].lo = +e.target.value; else if (d.khi) k.targets[d.khi].hi = +e.target.value; else k.name = e.target.value.toUpperCase(); save(); };
  dialog.showModal();
  while (open) {
    const r = await post('/api/do', { do: 'lastMoved', id });
    if (!open) break;
    if (r.slot) { last = r; $('#klast').innerHTML = `<b>${esc(r.plugin)}: ${esc(r.param)}</b> ${esc(r.text)}`; $('#kadd').disabled = false; }
    await new Promise((f) => setTimeout(f, 300));
  }
  dialog.onclick = dialog.onchange = null;
};
const phonesDialog = async () => {
  if (!S.phones) { const r = await act('phones', { on: true }); if (!r.ok) return; }
  let who = S.mixes[mix], address = S.addresses[0];
  const body = () => {
    who = S.mixes.find((m) => m.id === who.id) ?? S.mixes[0];
    const url = `http://${address}:${S.phones}/#${who.key}`, q = qrcode(0, 'M');
    q.addData(url); q.make();
    dialog.innerHTML = `<div class="row"><h2 class="grow">Phones</h2><button data-close class="go">Done</button></div><span class="soft">Each person scans their own code, on the same Wi-Fi as this PC. Their phone only changes their own monitor.</span><div class="seg" style="flex-wrap:wrap">${S.mixes.map((m) => `<button data-who="${m.id}" aria-pressed="${m === who}">${esc(m.name)}</button>`).join('')}</div>
    <div class="qr">${address ? q.createSvgTag({ cellSize: 6, margin: 12, scalable: true }) : 'This PC isn\u2019t on a network.'}</div>${address ? `<span class="soft" style="user-select:text;-webkit-user-select:text;overflow-wrap:anywhere;text-align:center">${esc(url)}</span>` : ''}
    ${S.addresses.length > 1 ? `<label class="row"><span class="soft">Doesn\u2019t open? Try this PC\u2019s other address</span><select id="paddr">${S.addresses.map((a) => option(a, a, address)).join('')}</select></label>` : ''}<div class="row"><button data-newkey>New code for ${esc(who.name)}</button><button class="end" data-off2>Turn phones off</button></div>`;
  };
  body();
  dialog.onclose = () => { dialog.onclick = dialog.onchange = null; };
  dialog.onclick = async (e) => { const b = e.target.closest('button'); if (!b) return; if (b.dataset.who) { who = S.mixes.find((m) => m.id === b.dataset.who); body(); } if ('newkey' in b.dataset) { await act('newKey', { id: who.id }); body(); } if ('off2' in b.dataset) { await act('phones', { on: false }); dialog.close(); } };
  dialog.onchange = (e) => { if (e.target.id === 'paddr') { address = e.target.value; body(); } };
  dialog.showModal();
};
dialog.addEventListener('click', (e) => { if (e.target.closest('[data-close]')) dialog.close(); });

//---------------------------------------------------------------- buttons
const show = (v) => { document.activeElement?.blur(); view = v; if (v === 'Scenes') peek(); if (v === 'Tune') peekTune(); draw(); };
const DO = {
  sound: () => act('sound', { on: !S.sound }), stop: () => act('stop'), undo: () => act('undo'), noted: () => act('noted'),
  lock: async () => { await act('lock', { on: !locked }); say(locked ? 'Locked, for Claude too. STOP still works.' : ''); },
  startUp: () => act('startUp', { on: !S.startsUp }), noSpeakers: () => act('speakersAt', { address: '' }),
  updateCheck: async () => { say('Looking\u2026'); const r = await act('updateCheck'); if (r.ok) { await refresh(); say(S.update.found ? `${S.update.found} is ready.` : 'You have the newest.'); } }, updateNow: () => act('updateNow'),
  tablet: () => act('tablet', { what: S.tablet.on ? 'off' : 'on' }), tabletPin: () => act('tablet', { what: 'pin' }), tabletForget: (b) => act('tablet', { what: 'forget', id: b.dataset.id }),
  speakers: async (b) => {
    const on = b.dataset.on === '1';
    if (!on && S.sound && !await sure('Turn the speakers off?', 'The sound fades out first, and stays off.', 'Turn them off')) return;
    say(on ? 'Turning the speakers on\u2026' : 'Turning the speakers off\u2026');
    if ((await act('speakers', { on })).ok) say(`Asked Home Assistant to turn the speakers ${on ? 'on' : 'off'}.`);
  },
  claude: () => act('claude', { on: !S.claude.may }),
  mutefx: () => { const on = !S.fx.every((s) => s.mute); post('/api/set', S.fx.map((s) => ({ at: s.id + '/mute', to: on ? 1 : 0 }))).then(refresh); },
  dry: () => { const on = !all().every((s) => s.dry || !s.plugins.length) || !all().some((s) => s.dry); post('/api/set', all().map((s) => ({ at: s.id + '/dry', to: on ? 1 : 0 }))).then(refresh); },
  tap: () => act('tap'), add: addPlugin, split: () => act('split', { id: rack, on: true, freq: false }), unsplit: () => act('split', { id: rack, on: false }), ab: () => act('ab', { id: rack }), phones: phonesDialog,
  buildMix: () => act('buildMix', { id: S.mixes[mix].id }), buildAll: () => act('buildMix'),
  withMonitors: () => { withMonitors = !withMonitors; draw(); }, startCheck: async () => { const c = M?.check; const r = await act('startCheck', { steps: S.check && c ? c.byStep : byStep, monitors: withMonitors }); if (r.ok) { await meters(); draw(); } },
  bringUp: async () => { if (await sure('Bring the faders up?', 'Every fader that\u2019s down goes to \u221212. If the sound is on, the band will hear it.', 'Bring them up')) act('bringUp'); },
  record: async () => { if (M?.tape.recording) return act('record', { on: false }); await act('record', { on: true }); await meters(); draw(); },
  play: async (b) => { const r = await act('play', { id: b.dataset.id }); if (r.ok) { await meters(); draw(); } }, stopPlay: async () => { await act('stopPlay'); await meters(); draw(); },
  deleteTake: async (b) => { const x = S.tape.find((t) => t.id === b.dataset.id); if (await sure(`Delete ${x.name}?`, 'It goes to the recycle bin.', 'Delete')) act('deleteTake', { id: x.id }); }, measure: () => { say('Checking\u2026'); return act('measure', { id: rack }); }, delay: () => act('delay', {}),
  saveChain: async () => { const name = await askName('Save this chain', byId(rack).name + ' live'); if (name) act('saveChain', { id: rack, name }); },
  loadChain: async () => { const name = await choose('Load a chain', S.chains.map((c) => [c.name, `${c.name} (${c.plugins.join(', ')})`]), 'Load it'); if (name) act('loadChain', { id: rack, name }); },
  copyChain: async () => { const to = await choose('Copy these plugins to', all().filter((s) => s.id !== rack).map((s) => [s.id, s.name + (s.plugins.length ? ', replaces its plugins' : '')]), 'Copy'); if (to) act('copyChain', { id: rack, to }); },
  copyMix: async () => { const m = S.mixes[mix], to = await choose(`Copy ${m.name}'s mix to`, S.mixes.filter((x) => x !== m).map((x) => [x.id, x.name]), 'Copy'); if (to) act('copyMix', { id: m.id, to }); },
  newScene: async () => { const name = await askName(S.host ? 'Save these plugins as a scene' : 'Save this mix as a scene', S.scenes.length ? '' : 'Full band'); if (name) { const r = await act('saveScene', { name }); if (r.ok) { sceneId = r.id; peek(); } } },
  saveScene: async () => { const s = S.scenes.find((x) => x.id === sceneId); if (await sure(`Save over ${s.name}?`, 'It takes on the mix as it is now. The ticks stay the same.', 'Save')) { await act('saveScene', { id: sceneId }); peek(); } },
  renameScene: async () => { const s = S.scenes.find((x) => x.id === sceneId), name = await askName('Rename the scene', s.name); if (name) act('editScene', { id: sceneId, name }); },
  deleteScene: async () => { const s = S.scenes.find((x) => x.id === sceneId); if (await sure(`Delete ${s.name}?`, 'The mix doesn\u2019t change.', 'Delete')) act('deleteScene', { id: sceneId }); },
  goScene: async () => { await act('goScene', { id: sceneId }); peek(); },
  addPc: () => act('addChannel', { name: 'PC', pc: true }),
  addChannel: async () => { const name = await askName(S.host ? 'Add a rack' : 'Add an instrument', '', 'Add'); if (name) act('addChannel', { name: name.toUpperCase() }); },
  tuneSound: () => startTune('sound'), tuneRing: () => startTune('ring'), tuneCheck: () => startTune('check'), tuneFresh: () => startTune('sound', true), tuneStop: () => act('tuneStop'),
  tuneUse: () => { const x = speaker(); return act('tuneUse', { id: x.id, side: x.side, use: true }); }, tuneBin: () => { const x = speaker(); return act('tuneUse', { id: x.id, side: x.side, use: false }); },
  tuneOn: () => { const x = speaker(); return act('tuneOn', { id: x.id, on: !T.on }); }, tuneAdd: () => { const x = speaker(); return act('tuneAdd', { id: x.id, side: x.side }); },
  tuneNoFile: () => act('tuneFile', { name: '', text: '' }),
  tuneFile: () => { picker = document.createElement('input'); picker.type = 'file'; picker.accept = '.txt,.cal,.frd,.csv'; picker.onchange = async () => { const f = picker.files[0]; if (f) act('tuneFile', { name: f.name, text: await f.text() }); }; picker.click(); },
  tuneClear: async () => { const x = speaker(); if (await sure(`Clear ${x.name}?`, 'Its EQ and measurements go. Undo brings them back.', 'Clear')) act('tuneClear', { id: x.id, side: x.side }); },
  addMix: async () => { const name = await askName('Add a monitor mix', '', 'Add'); if (name) act('addMix', { name: name.toUpperCase() }); },
  bad: async () => { plugins = await (await fetch('/api/plugins')).json(); if (await ask(`<h2>These didn\u2019t open</h2><div class="found">${plugins.bad.map((b) => `<div class="panel"><b>${esc(b.name)}</b><br><span class="soft">${esc(b.why)}</span></div>`).join('')}</div>${buttons('Try them again')}`)) act('scan', { again: true }); },
};
document.addEventListener('click', async (e) => {
  held = false;
  const b = e.target.closest('button');
  if (!b || b.closest('dialog')) return;
  const d = b.dataset;
  if (d.do) return DO[d.do] ? DO[d.do](b) : act(d.do, { ...(d.id && { id: d.id }), ...(d.by && { by: +d.by }) });
  if (d.window) { const r = await act('openPlugin', { id: d.window }); if (r.ok) say('Its window is open. Close it with its X when you\u2019re done.'); return; }
  if (d.view) return show(d.view);
  if (d.rack) { rack = d.rack; return show('Rack'); }
  if (d.recipe) { const m = S.mixes[mix]; return act('recipe', { id: m.id, key: d.recipe, to: m.recipe[d.recipe] + +d.by }); }
  if (d.target) return act('target', { id: d.target, to: Math.round((byId(d.target).target + d.by * 0.5) * 10) / 10 });
  if (d.unlearn) return act('target', { id: d.unlearn, back: true });
  if ('learntab' in d) { learnTab = d.learntab; return draw(); }
  if (d.unsend) return act('learnedSend', { id: learnTab, strip: d.unsend, back: true });
  if (d.lsend) { const v = learnedMix(learnTab)[d.lsend].send; return act('learnedSend', { id: learnTab, strip: d.lsend, to: v <= -60 ? (d.by > 0 ? -30 : -100) : Math.round((v + d.by * 0.5) * 10) / 10 }); }
  if (d.mine) return act('mine', { id: S.mixes[mix].id, strip: d.mine, on: b.getAttribute('aria-pressed') !== 'true' });
  if (d.freq) return act('split', { id: rack, on: true, freq: d.freq === '1' });
  if (d.editknob) return editKnob(+d.editknob);
  if (d.pickmode) { byStep = d.pickmode === '1'; return draw(); }
  if (d.mode) { await act('check', { button: 'mode', step: +d.mode }); await meters(); return draw(); }
  if (d.press) return act('check', { button: d.press });
  if (d.goto) return act('check', { button: 'goto', step: +d.goto });
  if (d.card) { const c = M.check.cards.find((x) => x.id === d.card); return act('check', { id: d.card, button: ['skipped', 'not heard', 'listening', 'hiss', 'fader down'].includes(c.state) ? 'skip' : 'redo' }); }
  if (d.speaker) { tuneAt = d.speaker; draw(); return peekTune(); }
  if (d.warm) { const x = speaker(); return act('tuneShape', { id: x.id, side: x.side, warm: d.warm === '1' }); }
  if (d.bandon) { const x = speaker(); return act('tuneBand', { id: x.id, side: x.side, n: +d.bandon, on: b.getAttribute('aria-checked') !== 'true' }); }
  if (d.banddrop) { const x = speaker(); return act('tuneDrop', { id: x.id, side: x.side, n: +d.banddrop }); }
  if (d.fix) return act('fix', { id: d.fix });
  if (d.keep) return act('keep', { id: d.keep });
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
  if (d.taping) return act('taping', { [d.taping]: !S.taping[d.taping] });
  if (d.tone) return act('tone', { out: +d.tone });
  if (d.buffer) { if (S.sound && !await sure('Change the buffer?', 'The sound turns off while it changes. Turn it back on after.', 'Change it')) return; return act('card', { buffer: +d.buffer }); }
});
document.addEventListener('change', (e) => {
  const el = e.target;
  if (el.closest('dialog')) return;
  const v = el.value;
  el.blur();
  if (el.dataset.edit) { const [id, what] = el.dataset.edit.split(':'); act('edit', { id, [what]: what === 'name' ? v.toUpperCase() : what === 'part' ? v : +v }); }
  else if (el.dataset.band) { const [n, what] = el.dataset.band.split(':'), x = speaker(); if (v !== '') act('tuneBand', { id: x.id, side: x.side, n: +n, [what]: +v }); else draw(); }
  else if (el.id === 'tmic') act('tuneMic', { in: +v });
  else if (el.id === 'tseek') act('seek', { to: +v });
  else if (el.id === 'hook') { if (v.trim()) act('speakersAt', { address: v }).then((r) => r.ok && say('Saved. On and Off are at the top.')); }
  else if (el.id === 'solo') act('soloOut', { out: +v });
  else if (el.id === 'card' && v !== '') act('card', S.card.cards[v]);
});

//---------------------------------------------------------------- meters, and noticing changes
const meters = async () => { M = await (await fetch('/api/meters')).json(); };
let tapeWas = '';
(async () => {
  await refresh();
  for (;;) {
    try {
      await meters();
      const now = `${M.tape.recording}${M.tape.playing}${M.check?.state}${M.check?.byStep}${!!M.tune}`;
      if (now !== tapeWas) { tapeWas = now; if (S) await refresh(); }
      if (!live) { live = true; await refresh(); }
      if (!S || (M.rev !== S.rev && !drag && !wheeling && !waiting.size)) await refresh();
      paint();
    } catch { if (live) { live = false; if (S) head(); if (M) health(); } }
    await new Promise((f) => setTimeout(f, live ? 50 : 1000));
  }
})();
