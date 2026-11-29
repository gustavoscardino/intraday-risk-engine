// Hash routing and lazy tab initialization.
import { t } from './i18n.js';
import * as overview from './tabs/overview.js';
import * as how from './tabs/how.js';
import * as replay from './tabs/replay.js';
import * as compare from './tabs/compare.js';
import * as quality from './tabs/quality.js';

const TABS = { overview, how, replay, compare, quality };
const started = new Map();

async function show() {
  const hash = location.hash;
  const [tab, subsection] = hash.slice(1).split('/');
  const name = Object.hasOwn(TABS, tab) ? tab : 'overview';
  for (const key of Object.keys(TABS)) {
    document.getElementById(`tab-${key}`).hidden = key !== name;
    const link = document.querySelector(`[data-tab="${key}"]`);
    if (key === name) link.setAttribute('aria-current', 'page');
    else link.removeAttribute('aria-current');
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
