// Puts the real menu (site/menu, the cheat's own menu code built for the web by scripts/build-web-menu.ps1) over its HTML
// copy once its first frame is drawn. On a phone it opens in a sheet of its own, on a tap: its text would be too small to
// read in the page. Saved data and browsers without WebGL2 keep the copy.
(() => {
  const stage = document.querySelector('.menu-stage');
  const wide = matchMedia('(min-width: 641px)'); // as in style.css
  if (!stage || !window.WebGL2RenderingContext || !window.WebAssembly || !window.DecompressionStream
    || navigator.connection?.saveData || matchMedia('(prefers-reduced-data: reduce)').matches) return;

  const copy = stage.querySelector('.menu');
  const open = document.querySelector('.menu-open');
  const sheet = document.querySelector('.menu-sheet');
  const real = document.createElement('div'); // the canvas and what the menu says; it moves between the page and the sheet
  real.className = 'menu-real';
  const canvas = real.appendChild(document.createElement('canvas'));
  const said = real.appendChild(document.createElement('p'));
  said.setAttribute('role', 'status');
  let failed = false;
  const giveUp = () => {
    failed = true;
    stage.classList.remove('loading', 'real');
    sheet.close();
    open.hidden = true;
    real.remove();
  };
  canvas.setAttribute('role', 'application');
  canvas.setAttribute('aria-label', 'The Vintage menu, drawn as in the game. Mouse and touch only; the features below are in text.');
  canvas.tabIndex = -1; // until it is shown
  canvas.addEventListener('webglcontextlost', giveUp);
  canvas.addEventListener('pointerdown', () => real.classList.add('clicked')); // no focus ring for the mouse
  canvas.addEventListener('blur', () => real.classList.remove('clicked'));
  stage.classList.add('loading'); // the copy lies flat in the real one's room
  stage.append(real);

  let quiet;
  const onMessage = (text) => {
    said.textContent = text.replace(/[\x01-\x07]/g, ''); // the game's colour codes
    said.classList.add('shown');
    clearTimeout(quiet);
    quiet = setTimeout(() => said.classList.remove('shown'), 5000);
  };

  const script = (src) => new Promise((resolve, reject) => {
    document.head.append(Object.assign(document.createElement('script'), { src, onload: resolve, onerror: reject }));
  });
  const frame = () => new Promise(requestAnimationFrame);

  async function start() {
    try {
      await script('site/menu/vintage-menu.js');
      const menu = await window.VintageMenu({ canvas, onMessage, onAbort: giveUp });
      menu.ready.catch(giveUp); // without its models it would say "Loading..." for ever
      if (!menu.started) throw new Error('no WebGL2');
      const page = copy.dataset.page; // the copy can still be clicked meanwhile
      menu.setPage(page);
      while (menu.getPage() !== page) await frame();
      await frame();
      if (failed) return;
      canvas.tabIndex = 0;
      stage.classList.add('real');
      real.classList.add('shown');
    } catch {
      giveUp();
    }
  }
  let started;
  const load = () => { started ??= start(); };

  open.hidden = false;
  open.addEventListener('click', () => {
    sheet.append(real);
    sheet.showModal();
    load();
  });
  sheet.addEventListener('close', () => { if (!failed) stage.append(real); });

  const near = new IntersectionObserver((entries) => {
    if (!wide.matches || !entries.some((entry) => entry.isIntersecting)) return;
    near.disconnect();
    wide.removeEventListener('change', look);
    if (document.readyState === 'complete') load();
    else addEventListener('load', load, { once: true });
  }, { rootMargin: '400px' });
  const look = () => {
    near.unobserve(stage);
    near.observe(stage);
  };
  look();
  wide.addEventListener('change', look); // a phone turned on its side
})();
