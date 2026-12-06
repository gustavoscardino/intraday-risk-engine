// Architecture, timing and degraded-feed results for the single-stock comparison.
import { fmt, t } from '../i18n.js';
import { load } from '../data.js';
import { escapeHtml, sortModels } from '../charts.js';
import { masthead } from '../layout.js';

let el;
let evaluation;
let scenario = "combined";
const openDiagrams = new Set();

export async function init(root) {
  el = root;
  evaluation = await load('evaluation');
  render();
}

function costRows() {
  const median = (values) => [...values].sort((a, b) => a - b)[Math.floor(values.length / 2)];
  const models = sortModels([...new Set(evaluation.xpet3_cost.map((row) => row.model))]);
  return models.map((model) => {
    const runs = evaluation.xpet3_cost.filter((row) => row.model === model);
    return `<tr><td>${escapeHtml(model)}</td>
      <td class="num">${fmt.num(median(runs.map((row) => row.mean_ns)), 1)}</td>
      <td class="num">${fmt.num(median(runs.map((row) => row.median_fit_ms)), 3)}</td></tr>`;
  }).join('');
}

function faultRows() {
  return evaluation.feed_faults.filter((row) => row.scenario === scenario).map((row) => {
    const affectedShare = row.scenario === 'faulty_feed'
      ? (row.shifted + row.clean_only + row.faulty_only) / (row.comparable + row.clean_only + row.faulty_only)
      : row.shifted / row.comparable;
    return `<tr><td>${t(`q.dataset.${row.dataset}`)}</td><td>${t(`q.scenario.${row.scenario}`)}</td>
      <td>${escapeHtml(row.model)}</td><td class="num">${fmt.pct(affectedShare, 2)}</td>
      <td class="num">${fmt.int(row.clean_only)}</td>
      <td class="num">${fmt.num(row.pinball_change_bp, 3)}</td></tr>`;
  }).join('');
}

export function render() {
  const scenarios = [...new Set(evaluation.feed_faults.map((row) => row.scenario))];
  const shocks = evaluation.shock_response.map((row) => `<tr><td>${escapeHtml(row.ticker)}</td>
    <td>${escapeHtml(row.model)}</td><td>${escapeHtml(row.shock_time.slice(11, 16))}</td>
    <td class="num">${fmt.int(row.delay_minutes)}</td>
    <td class="num">${row.shock_ratio === '' ? '—' : fmt.num(row.shock_ratio, 3)}</td>
    <td class="num">${fmt.num(row.first_issued_ratio, 3)}</td>
    <td class="num">${row.restored_after_minutes === '' ? '—' : fmt.int(row.restored_after_minutes)}</td></tr>`).join('');
  el.innerHTML = `
    ${masthead({ kicker: t('q.kicker'), title: t('q.title'), lead: t('q.lead') })}
    <section class="page-section" id="quality-cost">
      <h2>${t('q.cost')}</h2>
      <p class="overview-intro">${t('q.cost.note')}</p>
      <div class="card"><div class="table-wrap"><table><thead><tr><th>${t('tbl.model')}</th>
        <th class="num">${t('q.cost.update')}</th><th class="num">${t('q.cost.fit')}</th></tr></thead>
        <tbody>${costRows()}</tbody></table></div></div>
    </section>
    <section class="page-section" id="quality-faults">
      <h2>${t('q.robust')}</h2>
      <p class="overview-intro">${t('q.robust.note')}</p>
      <label for="fault-scenario">Scenario</label>
      <select id="fault-scenario">
        ${scenarios.map((name) => `<option value="${name}" ${name === scenario ? 'selected' : ''}>${t(`q.scenario.${name}`)}</option>`).join('')}
      </select>
      <div class="card"><div class="table-wrap"><table><thead><tr><th>${t('q.dataset')}</th><th>${t('q.scenario')}</th><th>${t('tbl.model')}</th>
        <th class="num">${t('q.affected')}</th><th class="num">${t('q.missing')}</th><th class="num">Pinball change (bp)</th></tr></thead>
        <tbody>${faultRows()}</tbody></table></div></div>
    </section>
    <section class="page-section">
      <h2>Response to genuine shocks</h2>
      <p class="overview-intro">Ratios compare screened VaR with unscreened VaR at the same issue time. Recovery is the first bar where screened VaR reaches 95% of unscreened VaR.</p>
      <div class="card"><div class="table-wrap"><table><thead><tr><th>Stock</th><th>Model</th><th>Shock time</th>
        <th class="num">Issuance delay (min)</th><th class="num">Ratio at shock</th><th class="num">First issued ratio</th><th class="num">Recovery (min)</th></tr></thead>
        <tbody>${shocks}</tbody></table></div></div>
    </section>
    <section class="page-section">
      <h2>${t('q.diagrams')}</h2>
      <div class="diagram-list">
        ${['replay', 'evaluation'].map((diagram) => `<details class="card" data-diagram="${diagram}" ${openDiagrams.has(diagram) ? 'open' : ''}>
          <summary>${t(`q.diagram.${diagram}`)}</summary>
          ${diagram === 'replay' ? `<p class="small"><a href="assets/replay.svg" target="_blank" rel="noopener">${t('q.diagram.replay.open')}</a></p>` : ''}
          <img class="diagram" src="assets/${diagram}.svg" alt="${escapeHtml(t(diagram === 'replay' ? 'q.diagram.replay.alt' : 'q.diagram.evaluation'))}">
        </details>`).join('')}
      </div>
    </section>`;
  el.querySelector('#fault-scenario').addEventListener('change', (event) => {
    scenario = event.target.value;
    el.querySelector('#quality-faults tbody').innerHTML = faultRows();
  });
  el.querySelectorAll('details[data-diagram]').forEach((details) => {
    details.addEventListener('toggle', () => {
      if (details.open) openDiagrams.add(details.dataset.diagram);
      else openDiagrams.delete(details.dataset.diagram);
    });
  });
}
