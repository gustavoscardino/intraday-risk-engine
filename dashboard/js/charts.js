// ECharts helpers: one look for every chart, the model colors and automatic resizing.
/* global echarts */

export const MODEL_COLORS = {
  'Realized-CAViaR': '#a04d1e',
  'EWMA-N': '#285b99',
  'EWMA-N (ref)': '#818181',
  'EWMA-t': '#1b754f',
  'GARCH-t': '#772d77',
};
export const modelColor = (m) => MODEL_COLORS[m] || '#666666';
const MODEL_LINES = {
  'EWMA-N': 'solid',
  'EWMA-t': 'dashed',
  'GARCH-t': 'dotted',
  'Realized-CAViaR': [8, 3, 2, 3],
};

export const modelLine = (model) => MODEL_LINES[model] || 'solid';
export const MODEL_ORDER = ['Realized-CAViaR', 'EWMA-N', 'EWMA-t', 'GARCH-t'];
export const sortModels = (ms) => [...ms].sort((a, b) => (MODEL_ORDER.indexOf(a) + 99 * (MODEL_ORDER.indexOf(a) < 0)) - (MODEL_ORDER.indexOf(b) + 99 * (MODEL_ORDER.indexOf(b) < 0)));

export const INK = '#202020';
export const INK2 = '#383838';
export const MUTED = '#565656';
export const GRID = '#eeeeee';
export const ACCENT = '#484848';
export const BAD = '#a52e3a';

const observers = new WeakMap();

export function makeChart(el) {
  const chart = echarts.init(el, null, { renderer: 'canvas' });
  const observer = new ResizeObserver(([entry]) => {
    if (!chart.isDisposed() && entry.contentRect.width && entry.contentRect.height) chart.resize();
  });
  observer.observe(el);
  observers.set(chart, observer);
  return chart;
}

export function disposeChart(chart) {
  observers.get(chart)?.disconnect();
  observers.delete(chart);
  chart.dispose();
}

export function chartLegend(chart, element, series) {
  const buttons = series.map(({ name, type, itemStyle, lineStyle }) => {
    const button = document.createElement('button');
    button.type = 'button';
    button.textContent = name;
    button.setAttribute('aria-pressed', 'true');
    button.style.setProperty('--series-color', itemStyle.color);
    button.dataset.swatch = Array.isArray(lineStyle?.type) ? 'dash-dot' : lineStyle?.type || type;
    button.addEventListener('click', () => chart.dispatchAction({ type: 'legendToggleSelect', name }));
    return button;
  });
  element.replaceChildren(...buttons);
  chart.on('legendselectchanged', ({ selected }) => {
    buttons.forEach((button) => button.setAttribute('aria-pressed', String(selected[button.textContent])));
  });
  // Keep ECharts' series selection while letting the DOM lay out the buttons.
  return { show: false, data: series.map(({ name }) => name) };
}

export const textStyle = { fontFamily: '"Segoe UI", system-ui, -apple-system, Roboto, Arial, sans-serif', color: INK2 };

export function axis(extra = {}) {
  return {
    axisLine: { lineStyle: { color: '#cccccc' } },
    axisTick: { lineStyle: { color: '#cccccc' } },
    axisLabel: { color: MUTED },
    splitLine: { lineStyle: { color: GRID } },
    nameTextStyle: { color: MUTED },
    ...extra,
  };
}

export function baseOption(extra = {}) {
  return {
    textStyle,
    color: Object.values(MODEL_COLORS),
    animation: !window.matchMedia('(prefers-reduced-motion: reduce)').matches,
    animationDuration: 300,
    grid: { left: 60, right: 24, top: 36, bottom: 44 },
    ...extra,
    tooltip: { trigger: 'axis', backgroundColor: '#fff', borderColor: '#d1d1d1', textStyle: { color: INK },
      className: 'chart-tooltip', extraCssText: 'border-radius:0;', ...extra.tooltip },
  };
}

// Wilson 95% interval of k exceptions in n (as in the engines' backtests).
export function wilson(k, n, z = 1.959963984540054) {
  if (!n) return [NaN, NaN];
  const p = k / n, z2 = z * z, den = 1 + z2 / n;
  const centre = (p + z2 / (2 * n)) / den;
  const half = (z * Math.sqrt(p * (1 - p) / n + z2 / (4 * n * n))) / den;
  return [Math.max(0, centre - half), Math.min(1, centre + half)];
}

export const escapeHtml = (s) => String(s).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
