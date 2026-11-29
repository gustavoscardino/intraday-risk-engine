// Hash routing and lazy tab initialization.
import { t } from './i18n.js';
import * as overview from './tabs/overview.js';
import * as how from './tabs/how.js';
import * as replay from './tabs/replay.js';
import * as compare from './tabs/compare.js';
import * as quality from './tabs/quality.js';

const TABS = { overview, how, replay, compare, quality };
const started = new Map();
const nav = document.getElementById('dashboard-nav');
const navCurrent = document.getElementById('nav-current');
const navToggle = document.querySelector('.nav-toggle');
const navWidth = window.matchMedia('(max-width: 720px)');

function closeNav(restoreFocus = false) {
  if (navToggle.getAttribute('aria-expanded') !== 'true') return;
  navToggle.setAttribute('aria-expanded', 'false');
  if (restoreFocus) navToggle.focus();
}

navToggle.addEventListener('click', () => {
  const open = navToggle.getAttribute('aria-expanded') === 'true';
  navToggle.setAttribute('aria-expanded', String(!open));
});
nav.addEventListener('click', (event) => {
  if (event.target.closest('a') && !event.defaultPrevented &&
      !event.metaKey && !event.ctrlKey && !event.shiftKey && !event.altKey) closeNav(true);
});
document.addEventListener('click', (event) => {
  if (!nav.contains(event.target) && !navToggle.contains(event.target)) closeNav();
});
document.addEventListener('focusin', (event) => {
  if (!nav.contains(event.target) && event.target !== navToggle) closeNav();
});
document.addEventListener('keydown', (event) => {
  if (event.key === 'Escape') closeNav(true);
});
navWidth.addEventListener('change', () => closeNav());

async function show() {
  const hash = location.hash;
  const [tab, subsection] = hash.slice(1).split('/');
  const name = Object.hasOwn(TABS, tab) ? tab : 'overview';
  closeNav(nav.contains(document.activeElement));
  for (const key of Object.keys(TABS)) {
    document.getElementById(`tab-${key}`).hidden = key !== name;
    const link = nav.querySelector(`[data-tab="${key}"]`);
    if (key === name) {
      link.setAttribute('aria-current', 'page');
      navCurrent.textContent = link.textContent;
    } else link.removeAttribute('aria-current');
  }

  if (!started.has(name)) {
    const element = document.getElementById(`tab-${name}`);
    const ready = Promise.resolve(TABS[name].init(element))
      .catch((error) => {
        const message = document.createElement('div');
        message.className = 'note warn';
        message.textContent = `${t('app.error')}: ${error.message}`;
        element.replaceChildren(message);
        console.error(error);
      });
    started.set(name, ready);
  }
  await started.get(name);
  if (location.hash !== hash) return;
  const target = subsection && document.getElementById(`${name}-${subsection}`);
  if (target) target.scrollIntoView();
  else window.scrollTo(0, 0);
}

window.addEventListener('hashchange', show);
show();
