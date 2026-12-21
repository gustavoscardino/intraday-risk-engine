import { fmt, t } from '../i18n.js';
import { load } from '../data.js';
import { escapeHtml, modelColor } from '../charts.js';

const MODELS = ['EWMA-N', 'EWMA-t', 'GARCH-t', 'Realized-CAViaR'];
const STEPS = ['prices', 'checks', 'update', 'threshold', 'score'];
const TESTS = ['rate', 'coverage', 'clustering', 'loss', 'pairwise'];
const TARGET = 0.01;
const REPOSITORY_URL = 'https://github.com/gustavoscardino/intraday-risk-engine';
let el, comparison, evaluation, chartMax;
let dataset = 'b3_real';

const modelLabel = (model) => model === 'EWMA-N' ? 'EWMA-Normal' : model;

export async function init(root) {
  el = root;
  [comparison, evaluation] = await Promise.all([load('comparison'), load('evaluation')]);
  chartMax = Math.max(.025, ...comparison.summary.map(({ rate }) => rate));
  render();
}

function rates() {
  const summary = comparison.summary.filter((row) => row.dataset === dataset);
  const closest = summary.reduce((best, row) =>
    Math.abs(row.rate - TARGET) < Math.abs(best.rate - TARGET) ? row : best);
  return MODELS.map((model) => {
    const row = summary.find((item) => item.model === model);
    return `<tr class="${row === closest ? 'closest' : ''}">
      <th scope="row">${modelLabel(model)}</th>
      <td class="rate-track-cell" aria-hidden="true">
        <div class="rate-track" style="--model-color:${modelColor(model)}"><span style="width:${100 * row.rate / chartMax}%"></span></div>
      </td>
      <td class="rate-value">${fmt.pct(row.rate)}</td>
    </tr>`;
  }).join('');
}

function b3Results() {
  const results = comparison.summary.filter((row) => row.dataset === 'b3_real');
  const faults = evaluation.feed_faults.filter((row) => row.dataset === 'b3_real' && row.scenario === 'combined');
  return MODELS.map((model) => {
    const accuracy = results.find((row) => row.model === model);
    const fault = faults.find((row) => row.model === model);
    const cost = evaluation.xpet3_cost.filter((row) => row.model === model);
    const middleRun = (key) => cost.map((row) => row[key]).sort((a, b) => a - b)[Math.floor(cost.length / 2)];
    return {
      ...accuracy,
      update: middleRun('mean_ns'),
      fit: middleRun('median_fit_ms'),
      state: middleRun('state_bytes'),
      medianChange: fault.conditional_median_pct / 100,
      missing: fault.clean_only / fault.clean,
    };
  });
}

function findings(results) {
  const lowestLoss = results.reduce((best, row) => row.mean_pinball < best.mean_pinball ? row : best);
  const normal = results.find(({ model }) => model === 'EWMA-N');
  const student = results.find(({ model }) => model === 'EWMA-t');
  const caviar = results.find(({ model }) => model === 'Realized-CAViaR');
  const medianChange = results.map((row) => row.medianChange);
  return [
    {
      key: 'accuracy',
      number: `${lowestLoss.lowest_pinball_stocks} / ${lowestLoss.stocks}`,
      body: t('ov.accuracy.body', { model: lowestLoss.model, rate: fmt.pct(lowestLoss.rate) }),
      detail: t('ov.accuracy.detail', { drop: fmt.pct(1 - student.exceptions / normal.exceptions, 0) }),
      href: '#compare',
    },
    {
      key: 'cost',
      number: `${fmt.num(caviar.update, 2)} ns`,
      body: t('ov.cost.body', { fit: fmt.num(caviar.fit, 3) }),
      detail: t('ov.cost.detail', { bytes: fmt.int(caviar.state) }),
      href: '#quality/cost',
    },
    {
      key: 'faults',
      number: `${fmt.num(100 * Math.min(...medianChange), 2)}–${fmt.pct(Math.max(...medianChange), 2)}`,
      body: t('ov.faults.body', { missing: fmt.pct(caviar.missing, 1) }),
      detail: t('ov.faults.detail'),
      href: '#quality/faults',
    },
  ];
}

function scorecard(results) {
  const metrics = [
    { key: 'loss', value: (row) => row.mean_pinball, format: (value) => fmt.num(value * 1e4, 3) },
    { key: 'update', value: (row) => row.update, format: (value) => fmt.num(value, 2) },
    { key: 'fit', value: (row) => row.fit, format: (value) => fmt.num(value, 3) },
    { key: 'faults', value: (row) => row.medianChange, format: (value) => fmt.pct(value, 2) },
  ].map((metric) => ({ ...metric, minimum: Math.min(...results.map(metric.value)) }));
  return `<div class="card overview-scorecard">
    <div class="table-wrap" tabindex="0" role="region" aria-labelledby="overview-scorecard">
      <table aria-describedby="overview-scorecard-note">
        <thead><tr>
          <th scope="col">${t('tbl.model')}</th>
          ${metrics.map(({ key }) => `<th scope="col" class="num">${t(`ov.score.${key}`)}</th>`).join('')}
        </tr></thead>
        <tbody>${results.map((row) => `<tr>
          <th scope="row">${modelLabel(row.model)}</th>
          ${metrics.map(({ value, format, minimum }) => {
            const current = value(row);
            const label = format(current);
            return `<td class="num">${current === minimum ? `<strong>${label}</strong>` : label}</td>`;
          }).join('')}
        </tr>`).join('')}</tbody>
      </table>
    </div>
    <p id="overview-scorecard-note">${t('ov.score.note')}</p>
  </div>`;
}

export function render() {
  const total = ['b3_real', 'synthetic'].reduce((count, ds) =>
    count + comparison.summary.find((row) => row.dataset === ds).stocks, 0);
  const results = b3Results();

  el.innerHTML = `
    <header class="research-masthead">
      <p class="research-affiliation">${t('ov.affiliation')}</p>
      <h1>${t('ov.title')} <span>${t('ov.subtitle')}</span></h1>
      <p class="research-byline"><span>Gabriel Corteletti Prezotti Palassi,</span> <span>Gustavo Hess Vaz de Lima,</span> <span>Gustavo Scardino</span></p>
      <div class="research-navigation">
        <div class="research-actions">
          <a class="btn" href="assets/thesis.pdf" download="intraday-value-at-risk-thesis.pdf">${t('ov.download')}</a>
          <a class="btn" href="assets/presentation.pdf" download="intraday-value-at-risk-presentation.pdf">${t('ov.download.presentation')}</a>
          <a class="btn secondary" href="${REPOSITORY_URL}" target="_blank" rel="noopener">${t('ov.repository')}</a>
        </div>
        <nav class="research-links" aria-label="${escapeHtml(t('ov.contents'))}">
          <a href="#overview/methodology">${t('ov.method')}</a>
          <a href="#overview/results">${t('ov.findings')}</a>
          <a href="#replay">${t('ov.replay')}</a>
        </nav>
      </div>
    </header>

    <section class="overview-section research-abstract" aria-labelledby="overview-abstract">
      <h2 id="overview-abstract">${t('ov.abstract.title')}</h2>
      <p>${t('ov.abstract.body')}</p>
      <p>${t('ov.abstract.results')}</p>
    </section>

    <dl class="study-facts">
      <div><dt>${t('ov.stocks')}</dt><dd>${fmt.int(total)}</dd></div>
      <div><dt>${t('ov.horizon')}</dt><dd>${t('ov.minutes')}</dd></div>
      <div><dt>${t('ov.window')}</dt><dd>${fmt.int(comparison.windows.b3_real)}</dd></div>
      <div><dt>${t('ov.confidence')}</dt><dd>${fmt.pct(1 - TARGET, 0)}</dd></div>
    </dl>

    <aside class="var-example">
      <h2>${t('ov.example.title')}</h2>
      <p>${t('ov.example.body')}</p>
    </aside>

    <section class="overview-section" id="overview-methodology" aria-labelledby="overview-method">
      <h2 id="overview-method">${t('ov.method')}</h2>
      <p class="overview-intro">${t('ov.design.body')}</p>
      <ol class="overview-flow" aria-label="${escapeHtml(t('ov.flow.label'))}">
        ${STEPS.map((step) => `<li>${t(`ov.flow.${step}`)}</li>`).join('')}
      </ol>
      <section class="card overview-tests">
        <h3>${t('ov.eval.title')}</h3>
        <dl>
          ${TESTS.map((test) => `<div>
            <dt>${t(`ov.test.${test}.title`)}</dt>
            <dd>${t(`ov.test.${test}.body`)}</dd>
          </div>`).join('')}
        </dl>
      </section>
      <div class="grid grid-2 overview-method-notes">
        <section class="card overview-limits">
          <h3>${t('ov.limits.title')}</h3>
          <p>${t('ov.limits.body')}</p>
        </section>
        <section class="card overview-limits">
          <h3>${t('ov.inject.title')}</h3>
          <p>${t('ov.inject.body')}</p>
        </section>
      </div>
    </section>

    <section class="overview-section" aria-labelledby="overview-models">
      <h2 id="overview-models">${t('ov.models.title')}</h2>
      <p class="overview-intro">${t('ov.models.intro')}</p>
      <div class="grid grid-2 model-grid">
        ${MODELS.map((model, i) => `<article class="card overview-model">
          <h3>${modelLabel(model)}</h3>
          <p>${t(`ov.models.${['normal', 'student', 'garch', 'caviar'][i]}`)}</p>
        </article>`).join('')}
      </div>
      <a class="text-link overview-more" href="#how">${t('ov.models.link')} <span aria-hidden="true">↗</span></a>
    </section>

    <section class="overview-section" id="overview-results" aria-labelledby="overview-findings">
      <h2 id="overview-findings">${t('ov.findings')}</h2>
      <figure class="rate-panel" aria-labelledby="overview-rate-title" style="--target-position:${100 * TARGET / chartMax}%">
        <div class="rate-panel-head">
          <figcaption id="overview-rate-title">${t('ov.rate')}</figcaption>
          <div class="rate-tabs" role="group" aria-label="${escapeHtml(t('rp.dataset'))}">
            ${['b3_real', 'synthetic'].map((ds) => `<button type="button" data-rate-dataset="${ds}" aria-pressed="${ds === dataset}">${t(`ov.dataset.${ds}`)}</button>`).join('')}
          </div>
        </div>
        <p class="rate-description">${t('ov.rate.note')}</p>
        <table class="rate-table" aria-labelledby="overview-rate-title" aria-describedby="overview-rate-target">
          <tbody>${rates()}</tbody>
        </table>
        <div class="rate-legend" id="overview-rate-target"><span aria-hidden="true"></span>${t('ov.target')}</div>
      </figure>
      <div class="grid grid-3 findings-grid">
        ${findings(results).map(({ key, number, body, detail, href }) => `<article class="card result-card">
          <h3>${t(`ov.${key}.title`)}</h3>
          <p class="result-number">${number}</p>
          <p class="result-body">${body}</p>
          <p class="result-body result-detail">${detail}</p>
          <a class="text-link" href="${href}">${t(`ov.${key}.link`)} <span aria-hidden="true">↗</span></a>
        </article>`).join('')}
      </div>
      <h3 class="scorecard-title" id="overview-scorecard">${t('ov.score.title')}</h3>
      ${scorecard(results)}
      <p class="overview-evidence">${t('ov.score.interpretation')}</p>
    </section>`;

  const buttons = el.querySelectorAll('[data-rate-dataset]');
  const tableBody = el.querySelector('.rate-table tbody');
  buttons.forEach((button) => button.addEventListener('click', () => {
    dataset = button.dataset.rateDataset;
    buttons.forEach((option) => option.setAttribute('aria-pressed', String(option === button)));
    tableBody.innerHTML = rates();
  }));
}
