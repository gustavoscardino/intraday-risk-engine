// Live replay (level B): the user picks a stock and the parameters, the WebAssembly engine computes
// the four models in the browser, and the result is played back bar by bar through a forecast
// source (sources.js), with exception counters updated as the playhead moves.
import { fmt, t } from '../i18n.js';
import { load } from '../data.js';
import { DEFAULT_RUN, runComparison } from '../engine.js';
import { Player, ReplaySource } from '../sources.js';
import { masthead } from '../layout.js';
import { BAD, MUTED, axis, baseOption, chartLegend, disposeChart, escapeHtml, makeChart, modelColor, modelLine, sortModels, wilson } from '../charts.js';

const WINDOW = { synthetic: 40, b3_real: 40 };
const SESSIONS = { synthetic: 150, b3_real: 87 };
const SPEEDS = [5, 20, 60, 240];
const VIEW = 240;  // bars visible while playing
const RETURN_COLOR = '#c2c2c2';

let el, datasets, chart = null, player = null, source = null, run = null;
const params = {
  dataset: DEFAULT_RUN.dataset,
  ticker: DEFAULT_RUN.ticker,
  windowDays: DEFAULT_RUN.windowDays,
  confidence: DEFAULT_RUN.confidence,
};
let speed = 20;
let pos = 0;
let busy = false;
let lastDraw = 0;
let pre = null;  // per-model hits and cumulative counts

export async function init(root) {
  el = root;
  datasets = await load('datasets');
  render();
  compute();
}

export function render() {
  if (chart) { disposeChart(chart); chart = null; }
  const ds = params.dataset;
  el.innerHTML = `
    ${masthead({ title: t('rp.title'), lead: t('rp.lead') })}
    <section class="page-section">
      <h2>${t('rp.sec.setup')}</h2>
      <div class="card">
        <div class="controls replay-controls">
          <label class="field">${t('rp.dataset')}<select id="rp-ds" ${busy ? 'disabled' : ''}>
            ${['b3_real', 'synthetic'].map((d) => `<option value="${d}" ${d === ds ? 'selected' : ''}>${t(`ds.${d}`)}</option>`).join('')}</select></label>
          <label class="field">${t('rp.ticker')}<select id="rp-ticker" ${busy ? 'disabled' : ''}>
            ${datasets[ds].map((a) => `<option value="${a.ticker}" ${a.ticker === params.ticker ? 'selected' : ''}>${escapeHtml(a.ticker)} · ${escapeHtml(a.name)}</option>`).join('')}</select></label>
          <label class="field">${t('rp.conf')}<select id="rp-conf" ${busy ? 'disabled' : ''}>
            ${[0.95, 0.975, 0.99].map((c) => `<option value="${c}" ${c === params.confidence ? 'selected' : ''}>${fmt.pct(c, 1)}</option>`).join('')}</select></label>
          <label class="field">${t('rp.window')}<input id="rp-window" type="number" min="5" max="${SESSIONS[ds] - 1}" value="${params.windowDays}" ${busy ? 'disabled' : ''}></label>
          <button class="btn" id="rp-run" type="button" ${busy ? 'disabled' : ''}>${t('rp.run')}</button>
        </div>
        <p class="status ${busy ? 'busy' : ''}" id="rp-status" role="status" style="margin-top:10px">${statusText()}</p>

        <div class="grid grid-side" id="rp-main">
          <section class="forecast" aria-labelledby="rp-forecast-title">
            <h2 id="rp-forecast-title">${t('rp.sec.play')}</h2>
            ${run ? `<p class="small muted">${t('rp.runContext', { ticker: escapeHtml(run.ticker), confidence: fmt.pct(run.confidence, 1), window: run.window_days })}</p>` : ''}
            <div class="player">
              <button class="btn" id="rp-play" ${busy || !run ? 'disabled' : ''}>${player?.playing ? t('rp.pause') : t('rp.play')}</button>
              <button class="btn secondary" id="rp-end" ${busy || !run ? 'disabled' : ''}>${t('rp.end')}</button>
              <label class="field" style="flex-direction:row;align-items:center;gap:6px">${t('rp.speed')}
                <select id="rp-speed">${SPEEDS.map((s) => `<option value="${s}" ${s === speed ? 'selected' : ''}>${s} ${t('rp.perSec')}</option>`).join('')}</select></label>
              <input id="rp-pos" type="range" min="0" max="${run ? run.forecasts.t.length - 1 : 0}" value="${pos}" aria-label="${escapeHtml(t('rp.position'))}" ${busy || !run ? 'disabled' : ''}>
              <span class="small muted" id="rp-clock"></span>
            </div>
            <div class="legend" id="rp-legend" role="group" aria-label="Forecast chart series"></div>
            <div id="rp-chart" class="chart tall"></div>
            <p class="small muted">${t('rp.chart.note')}</p>
          </section>
          <div class="card">
            <h3>${t('rp.counters')}</h3>
            <p class="small muted" id="rp-progress"></p>
            <div class="counters" id="rp-counters"></div>
          </div>
        </div>
      </div>
    </section>

    <section class="page-section">
      <h2 id="rp-results-title">${t('rp.sec.result')}</h2>
      <p class="overview-intro">${t('rp.summary.note')}</p>
      <div class="card">
        <div class="table-wrap" id="rp-table" tabindex="0" role="region" aria-labelledby="rp-results-title"></div>
      </div>
      <aside class="var-example"><h2>${t('rp.how.title')}</h2><p>${t('rp.how')}</p></aside>
    </section>`;

  bind();
  if (run) { setupChart(); draw(pos, true); table(); }
}

function statusText() {
  if (busy) return t('rp.computing', { ticker: params.ticker });
  if (!run) return '';
  return t('rp.done', { s: fmt.num(run.elapsed_ms / 1000, 1), n: fmt.int(run.forecasts.t.length), c: run.calibrations.length,
    w: run.window_days, ticker: run.ticker });
}

function bind() {
  const $ = (id) => el.querySelector(id);
  $('#rp-ds').addEventListener('change', (e) => {
    params.dataset = e.target.value;
    params.ticker = datasets[params.dataset][0].ticker;
    params.windowDays = WINDOW[params.dataset];
    render();
  });
  $('#rp-run').addEventListener('click', () => {
    params.ticker = $('#rp-ticker').value;
    params.confidence = Number($('#rp-conf').value);
    const w = Math.round(Number($('#rp-window').value));
    params.windowDays = Math.min(SESSIONS[params.dataset] - 1, Math.max(5, Number.isFinite(w) ? w : WINDOW[params.dataset]));
    compute();
  });
  $('#rp-play').addEventListener('click', () => {
    if (!player) return;
    if (player.playing) player.pause(); else player.play();
    $('#rp-play').textContent = player.playing ? t('rp.pause') : t('rp.play');
  });
  $('#rp-end').addEventListener('click', () => { if (player) { player.pause(); player.seek(source.size - 1); } });
  $('#rp-speed').addEventListener('change', (e) => { speed = Number(e.target.value); player?.setSpeed(speed); });
  $('#rp-pos').addEventListener('input', (e) => { if (player) { player.pause(); player.seek(Number(e.target.value)); } });
}

async function compute() {
  busy = true;
  player?.pause();
  render();
  try {
    run = await runComparison(params);
    source = new ReplaySource(run);
    precompute();
    player = new Player(source, { onFrame: (i, playing) => { pos = i; draw(i, !playing); } });
    player.setSpeed(speed);
    pos = source.size - 1;
    player.pos = pos;
  } catch (e) {
    run = null;
    player = null;
    busy = false;
    render();
    el.querySelector('#rp-status').textContent = `${t('app.error')}: ${e.message}`;
    return;
  }
  busy = false;
  render();
}

function precompute() {
  const f = run.forecasts, n = f.t.length, M = run.models.length;
  const hit = run.models.map((_, m) => f.y.map((y, i) => (f.eval[i] === 1 && y != null && y < f.q[m][i] ? 1 : 0)));
  const cumHit = hit.map((h) => { let s = 0; return h.map((x) => (s += x)); });
  let e = 0;
  const cumEval = f.eval.map((x) => (e += x));
  const anyHit = Array.from({ length: n }, (_, i) => hit.some((h) => h[i]));
  pre = { hit, cumHit, cumEval, anyHit, M };
}

function setupChart() {
  chart = makeChart(el.querySelector('#rp-chart'));
  const f = run.forecasts;
  const models = sortModels(run.models);
  const labels = f.t.map((x) => fmt.time(x + 900));
  const series = [
    { name: t('rp.chart.ret'), type: 'bar', data: [], barCategoryGap: '15%', large: false, itemStyle: { color: RETURN_COLOR } },
    ...models.map((m) => ({ name: m, type: 'line', step: 'end', showSymbol: false, data: [],
      lineStyle: { width: 2, color: modelColor(m), type: modelLine(m) }, itemStyle: { color: modelColor(m) } })),
  ];
  chart.setOption(baseOption({
    animation: false,
    legend: chartLegend(chart, el.querySelector('#rp-legend'), series),
    grid: { left: 60, right: 24, top: 30, bottom: 70 },
    tooltip: { trigger: 'axis', formatter: tooltip },
    xAxis: { type: 'category', data: labels, ...axis({ axisLabel: { color: MUTED, hideOverlap: true } }) },
    yAxis: { type: 'value', name: t('rp.chart.y'), ...axis({
      nameTextStyle: { color: MUTED, align: 'left' },
      axisLabel: { formatter: (v) => fmt.num(v, 1) + '%', color: MUTED },
    }) },
    dataZoom: [
      { type: 'slider', bottom: 18, height: 22, borderRadius: 0, handleIcon: 'path://M0 0h6v22H0z', moveHandleSize: 0 },
      { type: 'inside' },
    ],
    series,
  }), true);
}

function tooltip(items) {
  if (!items.length) return '';
  const i = items[0].dataIndex, f = run.forecasts;
  const y = f.y[i];
  const rows = sortModels(run.models).map((m) => {
    const k = run.models.indexOf(m), q = f.q[k][i], hit = pre.hit[k][i];
    const threshold = q == null ? t('rp.withheld') : `${fmt.num(100 * q, 3)}%`;
    return `<span style="color:${modelColor(m)}">●</span> ${escapeHtml(m)}: ${threshold}${hit ? ` <b style="color:${BAD}">${t('rp.exception')}</b>` : ''}`;
  });
  return `<b>${fmt.time(f.t[i] + 900)}</b><br>${t('rp.chart.ret')}: ${y == null ? t('rp.unavailable') : fmt.num(100 * y, 3) + '%'}<br>${rows.join('<br>')}`;
}

function draw(i, force = false) {
  if (!run || !chart) return;
  const now = performance.now();
  if (!force && now - lastDraw < 40) { counters(i); return; }
  lastDraw = now;
  const f = run.forecasts;
  const models = sortModels(run.models);
  const upto = (arr, map) => arr.map((v, k) => (k <= i ? map(v, k) : null));
  const bars = upto(f.y, (v, k) => (v == null ? null : { value: 100 * v, itemStyle: { color: pre.anyHit[k] ? BAD : RETURN_COLOR } }));
  const series = [{ data: bars }, ...models.map((m) => ({ data: upto(f.q[run.models.indexOf(m)], (v) => v == null ? null : 100 * v) }))];
  const playing = player?.playing;
  const opt = { series };
  if (playing) {
    opt.dataZoom = [{ startValue: Math.max(0, i - VIEW), endValue: i }];
  } else if (force) {
    const [{ start, end }] = chart.getOption().dataZoom;
    const last = f.t.length - 1;
    if (i < Math.round(start * last / 100) || i > Math.round(end * last / 100)) {
      opt.dataZoom = [{ startValue: Math.max(0, i - VIEW), endValue: i }];
    }
  }
  chart.setOption(opt);
  const range = el.querySelector('#rp-pos');
  if (range && Number(range.value) !== i) range.value = i;
  const clock = el.querySelector('#rp-clock');
  if (clock) clock.textContent = f.t[i] == null ? '–' : fmt.time(f.t[i] + 900);
  const play = el.querySelector('#rp-play');
  if (play) play.textContent = playing ? t('rp.pause') : t('rp.play');
  counters(i);
}

function counters(i) {
  const box = el.querySelector('#rp-counters');
  if (!box || !pre) return;
  const tau = 1 - run.confidence;
  const nEval = pre.cumEval[i];
  el.querySelector('#rp-progress').textContent = t('rp.progress', { n: fmt.int(nEval) });
  box.innerHTML = sortModels(run.models).map((m) => {
    const k = run.models.indexOf(m), x = pre.cumHit[k][i], expected = nEval * tau;
    const ratio = expected > 0 ? x / expected : 0;
    return `<div class="counter">
      <span class="name"><span class="dot" style="background:${modelColor(m)}"></span>${escapeHtml(m)}</span><span></span>
      <span class="val">${x} / ${fmt.num(expected, 1)}</span>
      <div class="bar-track"><div class="bar-fill" style="width:${Math.min(100, 50 * ratio)}%;background:${modelColor(m)}"></div><div class="bar-mark" style="left:50%"></div></div>
      <span class="meta">${t('rp.counter.meta', { rate: fmt.pct(nEval ? x / nEval : 0) })}</span>
    </div>`;
  }).join('');
}

function table() {
  const box = el.querySelector('#rp-table');
  const rows = sortModels(run.models).map((m) => {
    const s = run.summaries.find((r) => r.model === m);
    const [lo, hi] = wilson(s.exceptions, s.n);
    return `<tr><td><span class="dot" style="background:${modelColor(m)}"></span> ${escapeHtml(m)}</td>
      <td class="num">${fmt.int(s.n)}</td><td class="num">${s.exceptions}</td>
      <td class="num">${fmt.pct(s.rate)} <span class="muted small">[${fmt.pct(lo)}–${fmt.pct(hi)}]</span></td>
      <td class="num">${escapeHtml(fmt.p(s.kupiec_p))}</td><td class="num">${escapeHtml(fmt.p(s.cc_p))}</td>
      <td class="num">${fmt.num(1e4 * s.pinball, 3)}</td><td class="num">${fmt.num(s.mean_ns, 1)}</td><td class="num">${fmt.num(s.p99_ns, 1)}</td>
      <td class="num">${fmt.int(s.state_bytes)}</td></tr>`;
  }).join('');
  box.innerHTML = `<table><thead><tr><th>${t('tbl.model')}</th><th class="num">Scored</th><th class="num">${t('tbl.exc')}</th><th class="num">${t('tbl.rate')}</th>
    <th class="num">Kupiec p</th><th class="num">Conditional coverage p</th><th class="num">${t('tbl.pinball')}</th><th class="num">Mean (ns)</th><th class="num">p99 (ns)</th><th class="num">${t('tbl.state')}</th></tr></thead>
    <tbody>${rows}</tbody></table>`;
}
