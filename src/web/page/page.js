'use strict';

const uk = (navigator.language || '').toLowerCase().startsWith('uk');
const words = uk ? {
  code: 'Код доступу (він є у вікні програми)', enter: 'Увійти', wrong: 'Неправильний код',
  many: 'Забагато спроб. Зачекайте хвилину.', none: 'Програма ще не отримує даних.',
  busy: 'Забагато глядачів. Закрийте іншу сторінку.', lost: 'Немає зв\'язку з програмою',
  yes: 'так', no: 'ні', minute: 'остання хвилина',
  stopped: 'не з\'єднано', connecting: 'з\'єднання', connected: 'з\'єднано', silent: 'мовчить',
  waiting: 'повторне з\'єднання', ended: 'відтворення завершено',
  counters: (s) => `Добрих ${s.good} · битих ${s.broken} · втрачено ${s.lost} · ${s.rate} пакетів/с`,
} : {
  code: 'Access code (shown in the window of the program)', enter: 'Enter', wrong: 'Wrong code',
  many: 'Too many attempts. Wait a minute.', none: 'The program does not receive data yet.',
  busy: 'Too many viewers. Close another page.', lost: 'No connection to the program',
  yes: 'yes', no: 'no', minute: 'last minute',
  stopped: 'not connected', connecting: 'connecting', connected: 'connected', silent: 'silent',
  waiting: 'reconnecting', ended: 'replay finished',
  counters: (s) => `Good ${s.good} · broken ${s.broken} · lost ${s.lost} · ${s.rate} packets/s`,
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
  $('device').textContent = state.device;
  const mark = state.state === 'connected' ? 'good'
    : ['stopped', 'ended'].includes(state.state) ? '' : 'warning';
  setState(words[state.state], mark);
  makeCards(state.fields.length);
  state.fields.forEach((field, i) => {
    const card = $('cards').children[i];
    const [name, value, unit] = card.children;
    name.textContent = uk ? field.uk : field.en;
    value.textContent = (field.limit > 0 ? '▲ ' : field.limit < 0 ? '▼ ' : '') + valueText(field);
    unit.textContent = field.unit;
    card.classList.toggle('alarm', field.limit !== 0);
    card.setAttribute('aria-pressed', String(state.graph && state.graph.field === i));
  });
  $('counters').textContent = words.counters(state);
  draw();
}

function draw() {
  if (!last || !last.graph || $('live').hidden) return;
  const field = last.fields[last.graph.field];
  $('graphTitle').textContent =
    `${uk ? field.uk : field.en}${field.unit ? ', ' + field.unit : ''} · ${words.minute}`;
  const canvas = $('graph');
  const scale = window.devicePixelRatio || 1;
  const width = canvas.clientWidth;
  const height = canvas.clientHeight;
  canvas.width = width * scale;
  canvas.height = height * scale;
  const g = canvas.getContext('2d');
  g.scale(scale, scale);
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
  let before = null;
  for (const [ago, bottom, top] of points) {
    if (before === null || before - ago > 3) g.moveTo(x(ago), y(bottom));
    else g.lineTo(x(ago), y(bottom));
    if (top !== bottom) g.lineTo(x(ago), y(top));
    before = ago;
  }
  g.stroke();
}

function connect() {
  socket = new WebSocket(`ws://${location.host}/ws`);
  socket.onopen = () => { pause = 500; socket.send(`graph ${chosen}`); };
  socket.onmessage = (event) => render(JSON.parse(event.data));
  socket.onclose = () => {
    setState(words.lost, 'warning');
    pause = Math.min(pause * 2, 10000);
    setTimeout(begin, pause);
  };
}

async function begin() {
  try {
    const answer = await fetch('session');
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
    setState(words.lost, 'warning');
    pause = Math.min(pause * 2, 10000);
    setTimeout(begin, pause);
  }
}

$('login').addEventListener('submit', async (event) => {
  event.preventDefault();
  const answer = await fetch('login', { method: 'POST', body: $('code').value.trim().toUpperCase() });
  if (answer.ok) { $('loginError').textContent = ''; show(''); connect(); return; }
  $('loginError').textContent = answer.status === 429 ? words.many : words.wrong;
});

window.addEventListener('resize', draw);
begin();
