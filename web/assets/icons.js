// All icons are local SVG strokes. Only this fixed library is used to build markup.
const icons = {
  hierarchy: '<rect x="8" y="3" width="8" height="5" rx="1"/><path d="M12 8v8M5 16v-4h14v4"/><rect x="2" y="16" width="5" height="5" rx="1"/><rect x="9.5" y="16" width="5" height="5" rx="1"/><rect x="17" y="16" width="5" height="5" rx="1"/>',
  panes: '<rect x="3" y="3.5" width="18" height="17" rx="2"/><path d="M12 4v16m4-12h2"/>',
  camera: '<rect x="2" y="5" width="14" height="14" rx="3"/><path d="m16 10 6-4v12l-6-4Z"/>',
  off: '<path d="m2 2 20 20M9 5h4q3 0 3 3v2l6-4v12M2 7v9a3 3 0 0 0 3 3h9l2-1M3 5h2"/>',
  phone: '<path d="m3.4 5.2 2.5-2.5c.8-.8 2-.6 2.6.3l2.1 4c.4.7.2 1.5-.4 2.1L8.7 10.5a14 14 0 0 0 5 5l1.7-1.6a1.7 1.7 0 0 1 2-.3l3.8 2.2c1 .6 1 1.8.3 2.6L19 20.9c-3.2 3.2-10.5-3-12.2-4.9S.2 8.4 3.4 5.2Z"/>',
  end: '<path fill="currentColor" stroke="none" d="M.5 14C.5 9.7 6.4 7 12 7s11.5 2.7 11.5 7c0 1.1-.8 2-2 2l-4.1-.8a1.7 1.7 0 0 1-1.3-1.7V11a13 13 0 0 0-8.2 0v2.5a1.7 1.7 0 0 1-1.3 1.7L2.5 16q-2 0-2-2Z"/>',
  mic: '<rect x="8.5" y="2" width="7" height="13" rx="3.5"/><path d="M5 11a7 7 0 0 0 14 0M12 18v4M9 22h6"/>',
  muted: '<path d="m2 2 20 20M8.5 5a3.5 3.5 0 0 1 7 0v6M8.5 9v3q0 3 4 3M5 11a7 7 0 0 0 11 6m3-6-1 4M12 18v4M9 22h6"/>',
  speaker: '<path d="M2 9h4l5-5v16l-5-5H2zM15 8a5 5 0 0 1 0 8m3-11a9 9 0 0 1 0 14"/>',
  silent: '<path d="M2 9h4l5-5v16l-5-5H2zM16 9l6 6m0-6-6 6"/>',
  gear: '<path d="m10 2-.5 2.2-2 .9-2-.9-2.2 2.4 1 2-.8 2-2 .6v3l2.3.5.8 1.8-.8 2.1 2.4 2.1 1.9-1 1.8.7.6 2h3l.6-2.3 1.9-.8 2 .8 2.1-2.4-1-2 .8-1.9 2.1-.5v-3l-2-.4-.9-2.1.9-2-2.4-2.1-2 .9-2-.9-.6-2Z"/><circle cx="12" cy="12" r="3.7"/>',
  network: '<path d="M2 9a16 16 0 0 1 20 0M5.5 13a10.5 10.5 0 0 1 13 0M9 17a5 5 0 0 1 6 0" stroke-width="2.5"/><circle cx="12" cy="20" r=".7" fill="currentColor"/>',
  monitor: '<rect x="2" y="4" width="20" height="14" rx="2"/><path d="M12 18v3M8 21h8"/>',
  minimize: '<path d="M5 12h14"/>',
  maximize: '<rect x="5" y="5" width="14" height="14" rx=".8"/>',
  close: '<path d="m5 5 14 14M19 5 5 19"/>',
  expand: '<path d="M3 9V3h6M15 3h6v6M3 15v6h6m6 0h6v-6"/>',
  collapse: '<path d="M3 9h6V3m6 0v6h6M3 15h6v6m6 0v-6h6"/>',
  wave: '<path stroke-width="1.7" d="M2 11v2M5.4 9v6M9 6v12M12.4 3v18M16 8v8M19.4 9v6M22.7 11v2"/>'
}

export function icon(el, name) {
  el.innerHTML = '<svg aria-hidden="true" viewBox="0 0 24 24">' + icons[name] + '</svg>'
}
export function decorate() {
  document.querySelectorAll('[data-icon]').forEach(el => icon(el, el.dataset.icon))
}

