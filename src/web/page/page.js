'use strict';

const uk = (navigator.language || '').toLowerCase().startsWith('uk');
const words = uk ? {
  code: 'Код доступу (він є у вікні програми)', enter: 'Увійти', wrong: 'Неправильний код',
  many: 'Забагато спроб. Зачекайте хвилину.', none: 'Програма ще не отримує даних.',
  busy: 'Забагато глядачів. Закрийте іншу сторінку.', lost: 'Немає зв\'язку з програмою',
  yes: 'так', no: 'ні', minute: 'остання хвилина',
  stopped: 'не з\'єднано', connecting: 'з\'єднання', connected: 'з\'єднано', silent: 'мовчить',
  waiting: 'повторне з\'єднання', ended: 'відтворення завершено',
  counters: (s) => `Добрих ${s.good} · битих ${s.broken} · втрачено ${s.lost ?? '—'} · ${s.rate}\u00a0пакетів/с`,
} : {
  code: 'Access code (shown in the window of the program)', enter: 'Enter', wrong: 'Wrong code',
  many: 'Too many attempts. Wait a minute.', none: 'The program does not receive data yet.',
  busy: 'Too many viewers. Close another page.', lost: 'No connection to the program',
  yes: 'yes', no: 'no', minute: 'last minute',
  stopped: 'not connected', connecting: 'connecting', connected: 'connected', silent: 'silent',
  waiting: 'reconnecting', ended: 'replay finished',
  counters: (s) => `Good ${s.good} · broken ${s.broken} · lost ${s.lost ?? '—'} · ${s.rate}\u00a0packets/s`,
};

const $ = (id) => document.getElementById(id);
document.documentElement.lang = uk ? 'uk' : 'en';
$('codeLabel').textContent = words.code;
$('enter').textContent = words.enter;
$('empty').textContent = words.none;

let socket = null;
let pause = 500;
let chosen = 1;
let last = null;
// The program speaks twice a second. When it falls silent, the link is dead, although the browser
// gives no error: the computer sleeps, or its Wi-Fi is gone.
let heard = 0;
const SILENCE = 5000;
const local = (text) => (uk ? text.uk : text.en);
const within = (ms) => (AbortSignal.timeout ? AbortSignal.timeout(ms) : undefined);

function show(part) {
  for (const id of ['login', 'live', 'empty']) $(id).hidden = id !== part;
}

function setState(text, mark) {
  $('state').textContent = text;
  $('mark').className = mark;
}

function valueText(field) {
  if (field.value === null) return '—';
  if (field.bool) return field.value ? words.yes : words.no;
  return field.value.toFixed(field.decimals);
}

function makeCards(count) {
  const cards = $('cards');
  while (cards.children.length > count) cards.lastChild.remove();
  while (cards.children.length < count) {
    const index = cards.children.length;
    const card = document.createElement('button');
    card.type = 'button';
    card.className = 'card';
    for (const name of ['name', 'value', 'unit']) {
      const part = document.createElement('span');
      part.className = name;
      card.append(part, ' ');
    }
    card.addEventListener('click', () => {
      chosen = index;
      if (socket && socket.readyState === WebSocket.OPEN) socket.send(`graph ${index}`);
    });
    cards.append(card);
  }
}

function render(state) {
  last = state;
  if (!state.fields.length) { show('empty'); setState(words[state.state], ''); return; }
  show('live');
  $('device').textContent = local(state.device);
  const mark = state.state === 'connected' ? 'good'
    : ['stopped', 'ended'].includes(state.state) ? '' : 'warning';
  setState(words[state.state], mark);
  makeCards(state.fields.length);
  state.fields.forEach((field, i) => {
    const card = $('cards').children[i];
    const [name, value, unit] = card.children;
    name.textContent = local(field);
    value.textContent = (field.limit > 0 ? '▲ ' : field.limit < 0 ? '▼ ' : '') + valueText(field);
    unit.textContent = local(field.unit);
    card.classList.toggle('alarm', field.limit !== 0);
    card.setAttribute('aria-pressed', String(Boolean(state.graph) && state.graph.field === i));
  });
  $('counters').textContent = words.counters(state);
  draw();
}

function draw() {
  if (!last || $('live').hidden) return;
  const canvas = $('graph');
  const scale = window.devicePixelRatio || 1;
  const width = canvas.clientWidth;
  const height = canvas.clientHeight;
  canvas.width = width * scale;
  canvas.height = height * scale;
  const g = canvas.getContext('2d');
  g.scale(scale, scale);
  $('graphTitle').textContent = '';
  if (!last.graph) return; // the canvas is empty by now, the old device is not on it any more
  const field = last.fields[last.graph.field];
  const unitName = local(field.unit);
  $('graphTitle').textContent =
    `${local(field)}${unitName ? ', ' + unitName : ''} · ${words.minute}`;
  const css = getComputedStyle(document.documentElement);
  const points = last.graph.points.filter((p) => p[1] !== null);
  if (!points.length) return;
  let low = Math.min(...points.map((p) => p[1]));
  let high = Math.max(...points.map((p) => p[2]));
  const margin = (high - low) * 0.08 || Math.max(Math.abs(high) * 0.05, 0.5);
  low -= margin;
  high += margin;
  g.font = '12px system-ui, sans-serif';
  g.textBaseline = 'middle';
  const digits = field.bool ? 0 : Math.max(field.decimals, high - low < 5 ? 1 : 0);
  const marks = [0.1, 0.5, 0.9].map((part) => low + (high - low) * part);
  const left = Math.max(...marks.map((m) => g.measureText(m.toFixed(digits)).width)) + 10;
  const x = (ago) => width - 4 - (ago / 60) * (width - left - 4);
  const y = (value) => 6 + (high - value) / (high - low) * (height - 12);
  for (const mark of marks) {
    g.strokeStyle = css.getPropertyValue('--line');
    g.beginPath(); g.moveTo(left, y(mark)); g.lineTo(width, y(mark)); g.stroke();
    g.fillStyle = css.getPropertyValue('--muted');
    g.fillText(mark.toFixed(digits), 0, y(mark));
  }
  g.strokeStyle = css.getPropertyValue('--accent');
  g.lineWidth = 2;
  g.lineJoin = 'round';
  g.beginPath();
  // The same rule as in the window: a device that speaks once in ten seconds has no holes.
  const usual = (points[0][0] - points[points.length - 1][0]) / Math.max(points.length - 1, 1);
  const hole = Math.max(3, 4 * usual);
  const alone = [];
  points.forEach(([ago, bottom, top], i) => {
    const joined = i > 0 && points[i - 1][0] - ago <= hole;
    if (joined) g.lineTo(x(ago), y(bottom));
    else g.moveTo(x(ago), y(bottom));
    if (top !== bottom) g.lineTo(x(ago), y(top));
    const next = i + 1 < points.length && ago - points[i + 1][0] <= hole;
    if (!joined && !next && top === bottom) alone.push([x(ago), y(top)]);
  });
  g.stroke();
  g.fillStyle = css.getPropertyValue('--accent');
  for (const [across, down] of alone) {
    g.beginPath(); g.arc(across, down, 3, 0, 2 * Math.PI); g.fill();
  }
}

function lose() {
  setState(words.lost, 'warning');
  pause = Math.min(pause * 2, 10000);
  setTimeout(begin, pause);
}

function connect() {
  heard = Date.now();
  socket = new WebSocket(`ws://${location.host}/ws`);
  socket.onopen = () => { pause = 500; socket.send(`graph ${chosen}`); };
  socket.onmessage = (event) => { heard = Date.now(); render(JSON.parse(event.data)); };
  socket.onclose = () => { socket = null; lose(); };
}

function checkSilence() {
  if (!socket || Date.now() - heard < SILENCE) return;
  // The end of a dead connection is reported much later and must not start a second one.
  socket.onopen = socket.onmessage = socket.onclose = null;
  socket.close();
  socket = null;
  lose();
}

async function begin() {
  try {
    const answer = await fetch('session', { signal: within(3000) });
    const session = await answer.json();
    if (session.allowed && session.full) {
      setState(words.busy, 'warning');
      setTimeout(begin, 3000);
      return;
    }
    if (session.allowed) { connect(); return; }
    show('login');
    setState('', '');
    $('code').focus();
  } catch {
    lose();
  }
}

$('login').addEventListener('submit', async (event) => {
  event.preventDefault();
  let answer;
  try {
    const body = $('code').value.trim().toUpperCase();
    answer = await fetch('login', { method: 'POST', body, signal: within(5000) });
  } catch {
    $('loginError').textContent = words.lost; // the next press of the button tries again
    return;
  }
  if (answer.ok) { $('loginError').textContent = ''; show(''); connect(); return; }
  $('loginError').textContent = answer.status === 429 ? words.many : words.wrong;
});

window.addEventListener('resize', draw);
setInterval(checkSilence, 1000);
document.addEventListener('visibilitychange', checkSilence); // timers rest in a hidden page
begin();
