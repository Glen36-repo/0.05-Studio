// One person's own monitor, on their phone. The key in the link says whose.
'use strict';
const $ = (q) => document.querySelector(q);
let key = location.hash.slice(1);
try { if (key) localStorage.setItem('key', key); else key = localStorage.getItem('key') || ''; } catch { /* private window: the link still works */ }
const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => `&#${c.charCodeAt(0)};`);
// 0 dB sits at 80 % of the way along, +6 at the end
const toPos = (v) => v <= -60 ? 0 : v <= -20 ? 0.25 * (v + 60) / 40 : v <= 0 ? 0.25 + 0.55 * (v + 20) / 20 : 0.8 + 0.2 * Math.min(1, v / 6);
const toDb = (p) => p <= 0.01 ? -100 : p < 0.25 ? -60 + 40 * p / 0.25 : p < 0.8 ? -20 + 20 * (p - 0.25) / 0.55 : 6 * (p - 0.8) / 0.2;
const text = (v) => v <= -60 ? 'Off' : (v > 0.4 ? '+' : v < -0.4 ? '\u2212' : '') + Math.abs(Math.round(v));
let me = null, drag = null, waiting = null, busy = false, shape = '';

const send = async (body) => {
  waiting = { ...waiting, ...body, sends: [...(waiting?.sends ?? []).filter((a) => !(body.sends ?? []).some((b) => b.id === a.id)), ...(body.sends ?? [])] };
  if (busy) return;
  busy = true;
  while (waiting) {
    const b = waiting;
    waiting = null;
    try { const r = await (await fetch('/api/me', { method: 'POST', headers: { 'X-Studio': '1', 'X-Key': key, 'Content-Type': 'application/json' }, body: JSON.stringify(b) })).json(); if (!r.ok) flash(r.error); } catch { /* the loop says so */ }
    await new Promise((f) => setTimeout(f, 50));
  }
  busy = false;
};
const flash = (t) => { $('#state').textContent = t; };
const mine = () => me.sends.filter((s) => s.mine);
const loudest = () => { const m = mine(); return m.length ? Math.max(...m.map((s) => s.level)) : -100; };
const slider = (id, name, v, cls) => `<div class="s ${cls}" data-id="${esc(id)}" tabindex="0" role="slider" aria-label="${esc(name)}" aria-valuemin="-60" aria-valuemax="6" aria-valuenow="${Math.round(v)}" style="--pos:${toPos(v)}"><div><span>${esc(name)}</span><b>${text(v)}</b></div><i></i></div>`;
const draw = () => {
  $('#who').textContent = me.who;
  $('#state').innerHTML = `<span class="dot"></span>${me.sound ? 'Connected' : 'Sound is off'}`;
  $('#foot').hidden = false; $('#msg').hidden = true;
  $('#auto').hidden = !me.built;
  $('#mute').textContent = me.mute ? 'Muted. Turn on' : 'Mute my speaker'; $('#mute').className = me.mute ? 'on' : '';
  const m = mine(), now = me.sends.map((s) => s.id + s.name + s.mine).join();
  if (now !== shape) {
    shape = now;
    $('#main').innerHTML = (m.length ? slider('me', 'More me', loudest(), 'me') : '') + (m.length > 1 ? m : []).map((s) => slider(s.id, s.name, s.level, s.part)).join('') + me.sends.filter((s) => !s.mine).map((s) => slider(s.id, s.name, s.level, s.part)).join('') + slider('all', 'My speaker', me.level, 'o');
  }
  document.querySelectorAll('.s').forEach((el) => paint(el, levelOf(el.dataset.id)));
};
const levelOf = (id) => id === 'me' ? loudest() : id === 'all' ? me.level : me.sends.find((s) => s.id === id).level;
const paint = (el, v) => { el.style.setProperty('--pos', toPos(v)); el.querySelector('b').textContent = text(v); el.setAttribute('aria-valuenow', Math.round(v)); };
const move = (id, v) => {
  v = Math.round(Math.max(-100, Math.min(6, v)) * 10) / 10;
  if (id === 'all') { me.level = v; send({ level: v }); }
  else if (id === 'me') {                                   // my voice and guitar move together
    const by = v - Math.max(loudest(), -60), m = mine();
    m.forEach((s) => { s.level = v <= -60 ? -100 : Math.max(-60, Math.min(6, (s.level <= -60 ? -60 : s.level) + by)); });
    send({ sends: m.map((s) => ({ id: s.id, to: s.level })) });
  } else { me.sends.find((s) => s.id === id).level = v; send({ sends: [{ id, to: v }] }); }
  draw();
};
document.addEventListener('pointerdown', (e) => { const el = e.target.closest('.s'); if (!el || !me) return; const b = el.querySelector('i').getBoundingClientRect(); drag = { el, id: e.pointerId, x: e.clientX, w: b.width, from: toPos(levelOf(el.dataset.id)) }; });
document.addEventListener('pointermove', (e) => {
  if (!drag || drag.id !== e.pointerId) return;
  const by = e.clientX - drag.x;
  if (!drag.on) { if (Math.abs(by) < 6) return; drag.on = true; drag.x = e.clientX; drag.el.setPointerCapture(e.pointerId); return; }
  move(drag.el.dataset.id, toDb(Math.max(0, Math.min(1, drag.from + by / drag.w))));
});
const end = () => { drag = null; };
document.addEventListener('pointerup', end); document.addEventListener('pointercancel', end);
document.addEventListener('keydown', (e) => { const by = { ArrowRight: 1, ArrowUp: 1, ArrowLeft: -1, ArrowDown: -1 }[e.key], id = document.activeElement?.dataset?.id; if (by && id) { e.preventDefault(); const v = levelOf(id); move(id, v <= -60 ? (by > 0 ? -40 : -100) : v + by); } });
$('#mute').onclick = () => { me.mute = !me.mute; send({ mute: me.mute }); draw(); };
$('#auto').onclick = () => send({ auto: true });

const lost = (t) => { me = null; shape = ''; $('#main').innerHTML = ''; $('#foot').hidden = true; $('#msg').hidden = false; $('#msg').textContent = t; $('#state').innerHTML = ''; };
(async () => {
  let misses = 0;
  for (;;) {
    if (!key) { lost('Scan your code on the mixer\u2019s Monitors screen.'); return; }
    if (!document.hidden) {
      try {
        const r = await fetch('/api/me', { headers: { 'X-Key': key } });
        misses = 0;
        if (r.status === 403) lost('This link has stopped working. Ask Glen for a new code.');
        else if (!drag && !busy) { me = await r.json(); draw(); }
      } catch { if (++misses > 2) lost('Can\u2019t reach the mixer. Is this phone on the band\u2019s Wi-Fi?'); }
    }
    await new Promise((f) => setTimeout(f, me ? 400 : 2000));
  }
})();
