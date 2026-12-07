/* GUI.Forms documentation: full-screen figure viewer.
 *
 * A figure (figure.gf-figure holding an inline SVG) fits the text column and never scrolls
 * sideways. Clicking it, or Enter/Space when it has focus, opens it over the whole window at a
 * size where its labels read comfortably. Moving the pointer pans it: the pointer's place in the
 * window is the place in the figure shown (as on a product page). On touch, drag pans. A click
 * or tap without a drag, the close button, or Escape closes it and returns focus to the figure.
 * Colors come from the page's theme, so it follows light and dark.
 */
(function () {
  'use strict';

  const MIN_SCALE = 1.25;      // labels are drawn at 12.5 px or more; this shows them at 16 px or more
  const DRAG_SLOP = 6;         // px a pointer may move and still count as a click

  let overlay = null, stage = null, svg = null, opener = null;
  let natural = { w: 0, h: 0 }, scale = 1;
  let drag = null;

  function sizeOf(source) {
    const box = source.viewBox && source.viewBox.baseVal;
    if (box && box.width) return { w: box.width, h: box.height };
    const r = source.getBoundingClientRect();
    return { w: r.width, h: r.height };
  }

  function layout() {
    const vw = overlay.clientWidth, vh = overlay.clientHeight;
    scale = Math.max(MIN_SCALE, vw / natural.w, vh / natural.h);
    svg.style.width = natural.w * scale + 'px';
    svg.style.height = natural.h * scale + 'px';
  }

  function panTo(fx, fy) {
    const vw = overlay.clientWidth, vh = overlay.clientHeight;
    const sw = natural.w * scale, sh = natural.h * scale;
    const x = Math.min(0, (vw - sw) * Math.min(1, Math.max(0, fx)));
    const y = Math.min(0, (vh - sh) * Math.min(1, Math.max(0, fy)));
    stage.style.transform = `translate(${x}px, ${y}px)`;
    stage.dataset.fx = fx; stage.dataset.fy = fy;
  }

  function open(figure) {
    const source = figure.querySelector('svg');
    if (!source) return;
    opener = figure;
    natural = sizeOf(source);

    overlay = document.createElement('div');
    overlay.className = 'gf-zoom';
    overlay.setAttribute('role', 'dialog');
    overlay.setAttribute('aria-modal', 'true');
    overlay.setAttribute('aria-label', (source.getAttribute('aria-label') || 'Figure') + ', full screen');

    stage = document.createElement('div');
    stage.className = 'gf-zoom-stage';
    svg = source.cloneNode(true);
    svg.removeAttribute('width'); svg.removeAttribute('height');
    stage.appendChild(svg);

    const close = document.createElement('button');
    close.type = 'button';
    close.className = 'gf-zoom-close';
    close.setAttribute('aria-label', 'Close figure');
    close.textContent = '×';
    close.addEventListener('click', (e) => { e.stopPropagation(); shut(); });

    const hint = document.createElement('div');
    hint.className = 'gf-zoom-hint';
    hint.textContent = 'Move to pan · click or Esc to close';

    overlay.append(stage, close, hint);
    document.body.appendChild(overlay);
    document.documentElement.classList.add('gf-zoom-open');

    layout();
    panTo(0.5, 0.5);
    overlay.addEventListener('pointermove', onMove);
    overlay.addEventListener('pointerdown', onDown);
    overlay.addEventListener('pointerup', onUp);
    overlay.addEventListener('pointercancel', () => { drag = null; });
    window.addEventListener('resize', onResize);
    document.addEventListener('keydown', onKey, true);
    close.focus({ preventScroll: true });
  }

  function shut() {
    if (!overlay) return;
    window.removeEventListener('resize', onResize);
    document.removeEventListener('keydown', onKey, true);
    overlay.remove();
    overlay = stage = svg = null; drag = null;
    document.documentElement.classList.remove('gf-zoom-open');
    if (opener) opener.focus({ preventScroll: true });
    opener = null;
  }

  function fraction(e) {
    return { fx: e.clientX / overlay.clientWidth, fy: e.clientY / overlay.clientHeight };
  }

  function onMove(e) {
    if (drag && !drag.touch) {
      if (Math.abs(e.clientX - drag.x) + Math.abs(e.clientY - drag.y) > DRAG_SLOP) drag.moved = true;
    } else if (drag) {
      // Touch and pen: the figure follows the finger.
      const dx = e.clientX - drag.x, dy = e.clientY - drag.y;
      if (Math.abs(dx) + Math.abs(dy) > DRAG_SLOP) drag.moved = true;
      const sw = natural.w * scale - overlay.clientWidth, sh = natural.h * scale - overlay.clientHeight;
      panTo(sw > 0 ? drag.fx - dx / sw : 0.5, sh > 0 ? drag.fy - dy / sh : 0.5);
      return;
    }
    if (e.pointerType === 'mouse') { const f = fraction(e); panTo(f.fx, f.fy); }
  }

  function onDown(e) {
    if (e.target.closest('.gf-zoom-close')) return;
    drag = { x: e.clientX, y: e.clientY, fx: +stage.dataset.fx, fy: +stage.dataset.fy,
             moved: false, touch: e.pointerType !== 'mouse' };
  }

  function onUp(e) {
    if (!drag) return;
    const moved = drag.moved || (Math.abs(e.clientX - drag.x) + Math.abs(e.clientY - drag.y) > DRAG_SLOP);
    drag = null;
    if (!moved) shut();
  }

  function onResize() { layout(); panTo(+stage.dataset.fx, +stage.dataset.fy); }

  function onKey(e) {
    if (e.key === 'Escape') { e.preventDefault(); shut(); return; }
    if (e.key === 'Tab') { e.preventDefault(); overlay.querySelector('.gf-zoom-close').focus(); return; }
    // Arrow keys pan for keyboard users.
    const step = 0.1, fx = +stage.dataset.fx, fy = +stage.dataset.fy;
    const moves = { ArrowLeft: [-step, 0], ArrowRight: [step, 0], ArrowUp: [0, -step], ArrowDown: [0, step] };
    if (moves[e.key]) { e.preventDefault(); panTo(fx + moves[e.key][0], fy + moves[e.key][1]); }
  }

  function arm(figure) {
    if (figure.dataset.gfZoom) return;
    figure.dataset.gfZoom = '1';
    figure.tabIndex = 0;
    figure.setAttribute('role', 'button');
    const label = figure.querySelector('svg')?.getAttribute('aria-label') || 'Figure';
    figure.setAttribute('aria-label', label + '. Open full screen.');
    figure.addEventListener('click', () => open(figure));
    figure.addEventListener('keydown', (e) => {
      if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); open(figure); }
    });
  }

  function init() { document.querySelectorAll('figure.gf-figure').forEach(arm); }
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', init);
  else init();
})();
