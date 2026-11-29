import { STRINGS } from './strings.js';

const LOCALE = 'en-US';

export function t(key, vars = {}) {
  const s = STRINGS[key] ?? key;
  return s.replace(/\{(\w+)\}/g, (_, k) => (k in vars ? vars[k] : `{${k}}`));
}

// Number formatting for the dashboard.
export const fmt = {
  num(x, digits = 2) {
    if (x == null || !Number.isFinite(x)) return '–';
    return new Intl.NumberFormat(LOCALE, { minimumFractionDigits: digits, maximumFractionDigits: digits }).format(x);
  },
  int(x) { return x == null ? '–' : new Intl.NumberFormat(LOCALE).format(x); },
  pct(x, digits = 2) {
    if (x == null || !Number.isFinite(x)) return '–';
    return new Intl.NumberFormat(LOCALE, { style: 'percent', minimumFractionDigits: digits, maximumFractionDigits: digits }).format(x);
  },
  p(x) {
    if (x == null || !Number.isFinite(x)) return '–';
    return x < 0.001 ? `< ${fmt.num(0.001, 3)}` : fmt.num(x, x < 0.01 ? 4 : 3);
  },
  // forecast times are exchange-local wall-clock seconds, formatted as UTC to keep the clock
  time(sec, withDate = true) {
    if (sec == null || !Number.isFinite(sec)) return '–';
    const o = { timeZone: 'UTC', hour: '2-digit', minute: '2-digit' };
    if (withDate) Object.assign(o, { day: '2-digit', month: '2-digit' });
    return new Intl.DateTimeFormat(LOCALE, o).format(new Date(sec * 1000));
  },
  date(sec) {
    return new Intl.DateTimeFormat(LOCALE, { timeZone: 'UTC', day: '2-digit', month: '2-digit', year: 'numeric' }).format(new Date(sec * 1000));
  },
};
