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
      <td class="num">${fmt.num(median(runs.map((row) => row.mean_ns)), 2)}</td>
      <td class="num">${fmt.num(median(runs.map((row) => row.median_fit_ms)), 3)}</td></tr>`;
  }).join('');
}

function faultRows() {
  return evaluation.feed_faults.filter((row) => row.scenario === scenario).map((row) => {
    const loss = row.pinball_change_bp;
    const digits = loss === 0 ? 3 : Math.max(3, 1 - Math.floor(Math.log10(Math.abs(loss))));
    return `<tr><td>${t(`q.dataset.${row.dataset}`)}</td>
      <td>${escapeHtml(row.model)}</td><td class="num">${fmt.num(row.frequency_pct, 2)}% (${fmt.int(row.changed)})</td>
      <td class="num">${fmt.num(row.conditional_median_pct, 2)}%</td>
      <td class="num">${fmt.num(row.conditional_p95_pct, 2)}%</td>
      <td class="num">${fmt.num(row.withheld_pct, 2)}% (${fmt.int(row.clean_only)})</td>
      <td class="num">${fmt.num(loss, digits)}</td></tr>`;
  }).join('');
}

function faultBenchmark() {
  if (scenario === 'delay') return t('q.robust.arrival');
  return t(`q.robust.${scenario === 'combined' ? 'combined' : 'single'}`);
}

export function render() {
  const scenarios = [...new Set(evaluation.feed_faults.map((row) => row.scenario))];
  el.innerHTML = `
    ${masthead({ title: t('q.title'), lead: t('q.lead') })}
    <section class="page-section" id="quality-cost">
      <h2 id="quality-cost-title">${t('q.cost')}</h2>
      <p class="overview-intro">${t('q.cost.note')}</p>
      <div class="card"><div class="table-wrap" tabindex="0" role="region" aria-labelledby="quality-cost-title"><table class="compact-table"><thead><tr><th>${t('tbl.model')}</th>
        <th class="num">${t('q.cost.update')}</th><th class="num">${t('q.cost.fit')}</th></tr></thead>
        <tbody>${costRows()}</tbody></table></div></div>
      <p class="small">${t('q.cost.tests')}</p>
    </section>
    <section class="page-section" id="quality-faults">
      <h2 id="quality-faults-title">${t('q.robust')}</h2>
      <p class="overview-intro">${t('q.robust.note')}</p>
      <label for="fault-scenario">Scenario</label>
      <select id="fault-scenario">
        ${scenarios.map((name) => `<option value="${name}" ${name === scenario ? 'selected' : ''}>${t(`q.scenario.${name}`)}</option>`).join('')}
      </select>
      <p class="small" id="quality-fault-benchmark" role="status">${faultBenchmark()}</p>
      <div class="card"><div class="table-wrap" tabindex="0" role="region" aria-labelledby="quality-faults-title"><table class="compact-table"><thead><tr><th>${t('q.dataset')}</th><th>${t('tbl.model')}</th>
        <th class="num">${t('q.changed')}</th><th class="num">${t('q.medianChange')}</th><th class="num">${t('q.p95Change')}</th><th class="num">${t('q.missing')}</th><th class="num">Loss change (bp)</th></tr></thead>
        <tbody>${faultRows()}</tbody></table></div></div>
    </section>
    <section class="page-section" id="quality-diagrams">
      <h2>${t('q.diagrams')}</h2>
      <div class="diagram-list">
        ${['replay-components', 'replay', 'evaluation'].map((diagram) => `<details class="card" data-diagram="${diagram}" ${openDiagrams.has(diagram) ? 'open' : ''}>
          <summary>${t(`q.diagram.${diagram}`)}</summary>
          <p class="small"><a href="assets/${diagram}.svg" target="_blank" rel="noopener">${t('q.diagram.open')}</a></p>
          <img class="diagram" src="assets/${diagram}.svg" alt="${escapeHtml(t(`q.diagram.${diagram}.alt`))}">
        </details>`).join('')}
      </div>
    </section>`;
  el.querySelector('#fault-scenario').addEventListener('change', (event) => {
    scenario = event.target.value;
    el.querySelector('#quality-faults tbody').innerHTML = faultRows();
    el.querySelector('#quality-fault-benchmark').textContent = faultBenchmark();
  });
  el.querySelectorAll('details[data-diagram]').forEach((details) => {
    details.addEventListener('toggle', () => {
      if (details.open) openDiagrams.add(details.dataset.diagram);
      else openDiagrams.delete(details.dataset.diagram);
    });
  });
}
