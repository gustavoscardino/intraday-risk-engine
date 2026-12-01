// Shared page header, so every tab opens like the overview masthead.
export function masthead({ kicker, title, lead }) {
  return `<header class="page-masthead">
    ${kicker ? `<p class="research-affiliation">${kicker}</p>` : ''}
    <h1>${title}</h1>
    ${lead ? `<p class="page-lead">${lead}</p>` : ''}
  </header>`;
}
