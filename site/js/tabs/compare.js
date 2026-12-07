// Comparison over every stock (native engine, data/comparison.json): exception rate with its 95%
// interval, per-stock pinball loss, Diebold-Mariano tests, quality x cost, and time of day.
import { fmt, t } from '../i18n.js';
import { load } from '../data.js';
import { masthead } from '../layout.js';
import { MUTED, axis, baseOption, chartLegend, disposeChart, escapeHtml, makeChart, modelColor, modelLine, sortModels, wilson } from '../charts.js';

let el, comp, charts = [];
let ds = 'b3_real';
let selectedPeriod = 0;
const PERIODS = [
  ['full', 'full_session', 'Full session'],
  ['opening', 'full_session', 'Opening hour'],
  ['post_opening', 'full_session', '11:00 onward'],
  ['post_opening_matched', 'full_session', 'Matched 11:00 onward · full-session inputs'],
  ['post_opening_matched', 'session_only', 'Matched 11:00 onward · same-session inputs'],
];

export async function init(root) {
  el = root;
  comp = await load('comparison');
  render();
}

const chart = (id) => { const c = makeChart(el.querySelector(id)); charts.push(c); return c; };

export function render() {
  charts.forEach(disposeChart);
  charts = [];
  const sum = comp.summary.filter((s) => s.dataset === ds);
  const models = sortModels(sum.map((s) => s.model));
  const stocks = sum[0]?.stocks ?? 0;
  el.innerHTML = `
    ${masthead({ title: t('cmp.title'), lead: t('cmp.lead', { w: comp.windows[ds], stocks }) })}
    <div class="page-toolbar">
      <div class="seg" role="group" aria-label="${escapeHtml(t('rp.dataset'))}">
        ${['b3_real', 'synthetic'].map((d) => `<button type="button" data-ds="${d}" aria-pressed="${d === ds}">${t(`ds.${d}`)}</button>`).join('')}
      </div>
    </div>

    <section class="page-section">
      <h2>${t('cmp.sec.coverage')}</h2>
      <div class="grid grid-2">
        <div class="card"><h3>${t('cmp.rate')}</h3><p class="small muted">${t('cmp.rate.note')}</p><div id="c-rate" class="chart"></div></div>
        <div class="card"><h3>${t('cmp.hour')}</h3><p class="small muted">${t('cmp.hour.note')}</p>
          <div class="legend" id="c-hour-legend" role="group" aria-label="Hourly exception chart series"></div>
          <div id="c-hour" class="chart"></div>
        </div>
      </div>
    </section>

    <section class="page-section">
      <h2 id="c-period-title">Accuracy by session period</h2>
      ${primaryComparison()}
      <div class="card">
        <label class="field period-filter">Period or input rule<select id="c-period">
          ${PERIODS.map(([, , label], i) => `<option value="${i}" ${i === selectedPeriod ? 'selected' : ''}>${label}</option>`).join('')}
        </select></label>
        <p class="small muted">Loss pools the scored intervals across stocks. The two matched options use identical outcomes from 11:00 onward. Same-session inputs use only bars after the open for Realized-CAViaR.</p>
        <div class="table-wrap" id="c-period-table" tabindex="0" role="region" aria-labelledby="c-period-title">${periodTable(models)}</div>
      </div>
    </section>

    <section class="page-section">
      <h2>${t('cmp.sec.loss')}</h2>
      <div class="grid grid-2">
        <div class="card"><h3>${t('cmp.cost')}</h3><p class="small muted">${t('cmp.cost.note')}</p><div id="c-cost" class="chart"></div></div>
        <div class="card"><h3 id="c-dm-title">${t('cmp.dm')}</h3><p class="small muted">${t('cmp.dm.note')}</p>
          <div class="table-wrap" tabindex="0" role="region" aria-labelledby="c-dm-title">${dmTable()}</div></div>
      </div>
      <div class="card stack">
        <h3>${t('cmp.heat')}</h3><p class="small muted">${t('cmp.heat.note')}</p>
        <div id="c-heat" class="chart" style="height:${Math.max(360, 26 * stocks + 90)}px"></div>
      </div>
    </section>

    <section class="page-section">
      <h2 id="c-summary-title">${t('cmp.sec.table')}</h2>
      <p class="overview-intro">${t('cmp.summary.note')}</p>
      <div class="card">
        <div class="table-wrap" tabindex="0" role="region" aria-labelledby="c-summary-title">${summaryTable(sum, models)}</div>
      </div>
    </section>`;

  el.querySelectorAll('[data-ds]').forEach((button) => button.addEventListener('click', () => {
    if (ds === button.dataset.ds) return;
    ds = button.dataset.ds;
    render();
    el.querySelector('[data-ds][aria-pressed="true"]').focus();
  }));
  el.querySelector('#c-period').addEventListener('change', (event) => {
    selectedPeriod = Number(event.target.value);
    el.querySelector('#c-period-table').innerHTML = periodTable(models);
  });
  rate(sum, models);
  cost(sum, models);
  hour(models);
  heat(models);
}

function primaryComparison() {
  const primary = comp.primary_comparison.find((row) => row.dataset === ds);
  if (!primary) return '';
  return `<p class="overview-intro">Over the full B3 session, Realized-CAViaR’s mean loss was
    <strong>${fmt.num(primary.mean_loss_diff_bp, 3)} bp</strong> higher than GARCH-t’s
    (95% confidence interval ${fmt.num(primary.ci95_low_bp, 3)} to ${fmt.num(primary.ci95_high_bp, 3)} bp).
    The interval comes from resampling blocks of ${primary.block_sessions} trading sessions, keeping all stocks together.</p>`;
}

function periodTable(models) {
  const [period, version] = PERIODS[selectedPeriod];
  const data = comp.by_period.filter((row) => row.dataset === ds && row.period === period && row.version === version);
  const showIssued = period !== 'post_opening_matched';
  const rows = models.map((model) => {
    const row = data.find((item) => item.model === model);
    return `<tr><th scope="row">${escapeHtml(model)}</th>
      ${showIssued ? `<td class="num">${fmt.int(row.issued)}</td>` : ''}
      <td class="num">${fmt.int(row.n)}</td><td class="num">${fmt.pct(row.rate)}</td>
      <td class="num">${fmt.num(row.mean_pinball * 1e4, 3)}</td></tr>`;
  }).join('');
  return `<table class="compact-table"><thead><tr><th>Model</th>${showIssued ? '<th class="num">Issued</th>' : ''}<th class="num">Scored</th>
    <th class="num">Exception rate</th><th class="num">${t('tbl.pinball')}</th></tr></thead><tbody>${rows}</tbody></table>`;
}

function summaryTable(sum, models) {
  const rows = models.map((m) => {
    const s = sum.find((x) => x.model === m);
    const [lo, hi] = wilson(s.exceptions, s.n);
    return `<tr><td><span class="dot" style="background:${modelColor(m)}"></span> ${escapeHtml(m)}</td>
      <td class="num">${fmt.int(s.n)}</td><td class="num">${fmt.int(s.exceptions)}</td>
      <td class="num">${fmt.pct(s.rate)} <span class="muted small">[${fmt.pct(lo)}–${fmt.pct(hi)}]</span></td>
      <td class="num">${s.kupiec_rejections}/${s.stocks}</td><td class="num">${s.cc_rejections}/${s.stocks}</td>
      <td class="num">${fmt.num(1e4 * s.mean_pinball, 4)}</td><td class="num">${s.lowest_pinball_stocks}/${s.stocks}</td>
      <td class="num">${fmt.num(s.median_latency_ns, 1)}</td><td class="num">${fmt.int(s.state_bytes)}</td></tr>`;
  }).join('');
  return `<table><thead><tr><th>${t('tbl.model')}</th><th class="num">Scored</th><th class="num">${t('tbl.exc')}</th><th class="num">${t('tbl.rate')}</th>
    <th class="num">${t('tbl.kupiec')}</th><th class="num">${t('tbl.cc')}</th><th class="num">${t('tbl.pinball')}</th><th class="num">${t('tbl.lowest')}</th>
    <th class="num">Forecast step (ns)</th><th class="num">${t('tbl.state')}</th></tr></thead><tbody>${rows}</tbody></table>`;
}

function rate(sum, models) {
  const c = chart('#c-rate');
  const data = models.map((m) => { const s = sum.find((x) => x.model === m); const [lo, hi] = wilson(s.exceptions, s.n); return { m, r: s.rate, lo, hi }; });
  const expected = sum[0].expected_rate;
  c.setOption(baseOption({
    grid: { left: 105, right: 26, top: 30, bottom: 42 },
    tooltip: { trigger: 'item', formatter: (p) => {
      const d = data[p.dataIndex];
      return `<b>${escapeHtml(d.m)}</b><br>${fmt.pct(d.r)} [${fmt.pct(d.lo)}–${fmt.pct(d.hi)}]`;
    } },
    xAxis: { type: 'value', min: 0, ...axis({ axisLabel: { formatter: (v) => fmt.pct(v, 1), color: MUTED } }) },
    yAxis: { type: 'category', inverse: true, data: models, ...axis({
      axisLabel: { color: MUTED, interval: 0, fontSize: 11 },
      axisTick: { show: false },
      axisLine: { show: false },
    }) },
    series: [
      { type: 'bar', data: data.map((d) => ({ value: d.r, itemStyle: { color: modelColor(d.m) } })),
        barMaxWidth: 32,
        label: { show: true, position: 'insideLeft', formatter: (p) => fmt.pct(p.value), color: '#fff', fontWeight: 700 },
        markLine: { silent: true, symbol: 'none', lineStyle: { type: 'dashed', color: '#484848', width: 2 },
          label: { show: false }, data: [{ xAxis: expected }] } },
      { type: 'custom', name: 'CI', renderItem: (params, api) => {
        const y = api.value(0), lo = api.coord([api.value(1), y]), hi = api.coord([api.value(2), y]);
        const h = Math.min(6, api.size([0, 1])[1] * 0.12);
        const style = { stroke: '#202020', lineWidth: 1.5 };
        return { type: 'group', children: [
          { type: 'line', shape: { x1: lo[0], y1: lo[1], x2: hi[0], y2: hi[1] }, style },
          { type: 'line', shape: { x1: lo[0], y1: lo[1] - h, x2: lo[0], y2: lo[1] + h }, style },
          { type: 'line', shape: { x1: hi[0], y1: hi[1] - h, x2: hi[0], y2: hi[1] + h }, style },
        ] };
      }, data: data.map((d, i) => [i, d.lo, d.hi]), encode: { x: [1, 2], y: 0 }, z: 10, tooltip: { show: false } },
    ],
  }));
}

function cost(sum, models) {
  const c = chart('#c-cost');
  c.setOption(baseOption({
    tooltip: { trigger: 'item', formatter: (p) => `<b>${escapeHtml(p.seriesName)}</b><br>${fmt.num(p.value[0], 1)} ns · ${fmt.num(p.value[1], 4)} bp` },
    grid: { left: 70, right: 30, top: 30, bottom: 50 },
    xAxis: { type: 'value', name: t('cmp.cost.x'), nameLocation: 'middle', nameGap: 30, scale: true, ...axis() },
    yAxis: { type: 'value', name: t('cmp.cost.y'), scale: true, ...axis({ axisLabel: { formatter: (v) => fmt.num(v, 3), color: MUTED } }) },
    series: models.map((m) => {
      const s = sum.find((x) => x.model === m);
      return { name: m, type: 'scatter', symbolSize: 22, data: [[s.median_latency_ns, 1e4 * s.mean_pinball]], itemStyle: { color: modelColor(m), borderColor: '#fff', borderWidth: 2 },
        label: { show: true, position: 'top', formatter: m, color: '#202020', fontWeight: 600 } };
    }),
  }));
}

function dmTable() {
  const pooled = comp.diebold_mariano.filter((row) => row.dataset === ds && row.scope === 'pooled');
  const rows = pooled.map((row) => {
    const p = escapeHtml(fmt.p(row.p_holm));
    return `<tr><td>${escapeHtml(row.model_a)}</td><td>${escapeHtml(row.model_b)}</td>
      <td class="num">${fmt.num(1e4 * row.mean_loss_diff, 3)}</td>
      <td class="num">${row.p_holm < 0.05 ? `<strong>${p}</strong>` : p}</td></tr>`;
  }).join('');
  return `<table class="compact-table"><thead><tr><th>First model</th><th>Second model</th>
    <th class="num">Loss difference (bp)</th><th class="num">Adjusted p</th></tr></thead><tbody>${rows}</tbody></table>`;
}

function hour(models) {
  const c = chart('#c-hour');
  const rows = comp.by_hour.filter((r) => r.dataset === ds);
  const hours = [...new Set(rows.map((r) => r.hour))].sort((a, b) => a - b);
  const expected = comp.summary.find((s) => s.dataset === ds).expected_rate;
  const series = models.map((m, k) => ({ name: m, type: 'line', symbolSize: 7, data: hours.map((h) => rows.find((r) => r.model === m && r.hour === h)?.rate ?? null),
    lineStyle: { color: modelColor(m), type: modelLine(m), width: 2 }, itemStyle: { color: modelColor(m) },
    ...(k === 0 ? { markLine: { silent: true, symbol: 'none', lineStyle: { type: 'dashed', color: '#484848' }, label: { formatter: fmt.pct(expected, 0), color: '#484848' }, data: [{ yAxis: expected }] } } : {}) }));
  c.setOption(baseOption({
    legend: chartLegend(c, el.querySelector('#c-hour-legend'), series),
    tooltip: { trigger: 'axis', valueFormatter: (v) => fmt.pct(v) },
    grid: { left: 60, right: 24, top: 20, bottom: 44 },
    xAxis: { type: 'category', data: hours.map((h) => `${h}h–${h + 1}h`), ...axis() },
    yAxis: { type: 'value', min: 0, ...axis({ axisLabel: { formatter: (v) => fmt.pct(v, 1), color: MUTED } }) },
    series,
  }));
}

function heat(models) {
  const c = chart('#c-heat');
  const rows = comp.by_stock.filter((r) => r.dataset === ds);
  const tickers = [...new Set(rows.map((r) => r.ticker))];
  const data = [];
  let max = 0;
  tickers.forEach((tk, i) => {
    const mine = rows.filter((r) => r.ticker === tk);
    const best = Math.min(...mine.map((r) => r.mean_pinball));
    models.forEach((m, j) => {
      const r = mine.find((x) => x.model === m);
      const excess = 100 * (r.mean_pinball / best - 1);
      max = Math.max(max, excess);
      data.push([j, i, excess, r.exceptions, r.n, r.kupiec_p]);
    });
  });
  c.setOption(baseOption({
    tooltip: { trigger: 'item', formatter: (p) => `<b>${escapeHtml(tickers[p.value[1]])} · ${escapeHtml(models[p.value[0]])}</b><br>
      ${t('cmp.heat.excess')}: +${fmt.num(p.value[2], 1)}%<br>${t('tbl.exc')}: ${p.value[3]}/${p.value[4]} · Kupiec p ${fmt.p(p.value[5])}` },
    grid: { left: 80, right: 30, top: 10, bottom: 70 },
    xAxis: { type: 'category', data: models, ...axis({ axisLabel: { color: MUTED, interval: 0 } }) },
    yAxis: { type: 'category', data: tickers, inverse: true, ...axis({ axisLabel: { color: MUTED } }) },
    visualMap: { dimension: 2, min: 0, max: Math.max(5, Math.ceil(max)), calculable: false, orient: 'horizontal', left: 'center', bottom: 6, itemHeight: 160,
      inRange: { color: ['#FFFFFF', '#e8e8e8', '#bcbcbc', '#909090'] }, text: [`+${Math.ceil(max)}%`, t('cmp.heat.best')], textStyle: { color: MUTED } },
    series: [{ type: 'heatmap', data, label: { show: true, formatter: (p) => (p.value[2] < 0.05 ? '★' : `+${fmt.num(p.value[2], 1)}%`), color: '#202020', fontSize: 11 },
      itemStyle: { borderColor: '#fff', borderWidth: 1 } }],
  }));
}
