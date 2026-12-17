// The menu preview, made to work like the real one: the sidebar switches pages, condition and view tabs switch,
// toggles flip, sliders drag, dropdowns open, and the page scrolls. Nothing is saved: it is a demo.
// Pages come from menu-data.js (scripts/site-menu.py reads the menu's own tables); Anti-aim is the page
// written into index.html.
(() => {
  const menu = document.querySelector('.menu');
  if (!menu || !window.VINTAGE_MENU) return;

  const cardsBox = menu.querySelector('.menu-cards');
  const pageTabs = menu.querySelector('.page-tabs');
  const scroller = menu.querySelector('.menu-scroll');
  const thumb = menu.querySelector('.scrollbar');
  const pageName = menu.querySelector('.menu-page');
  const pageGroup = menu.querySelector('.menu-group');

  const pages = {
    'Anti-aim': { category: 'Aimbot', html: cardsBox.innerHTML, tabsHtml: pageTabs.innerHTML },
    ...window.VINTAGE_MENU,
  };
  const esc = (text) => String(text).replace(/[&<>"']/g, (c) => `&#${c.charCodeAt(0)};`);

  /* ---- rows ---- */

  const sliderText = (value, dec, unit) => Number(value).toFixed(dec) + unit;
  const share = (value, min, max) => (max > min ? ((value - min) / (max - min)) * 100 : 0);
  const pickedText = (options, picked) => picked.map((i) => options[i]).join(', ') || 'None';

  function rowHtml(row) {
    const label = `<span>${esc(row.l)}</span>${row.info ? `<i class="info" title="${esc(row.info)}">i</i>` : ''}`;
    const swatch = row.sw ? `<i class="swatch" style="background:${esc(row.sw)}"></i>` : '';
    switch (row.t) {
      case 'toggle':
        return `<label class="toggle${row.v ? ' on' : ''}">${label}${swatch}</label>`;
      case 'slider':
        return `<div class="slider" data-min="${row.min}" data-max="${row.max}" data-dec="${row.dec}" data-unit="${esc(row.unit)}">${label}`
          + `<div class="track"><div style="width:${share(row.v, row.min, row.max)}%"></div></div><em>${esc(sliderText(row.v, row.dec, row.unit))}</em></div>`;
      case 'select':
        return `<div class="select" data-options="${esc(JSON.stringify(row.o))}" data-v="${row.v}">${label}${swatch}<b>${esc(row.o[row.v] ?? row.o[0])}</b></div>`;
      case 'multi':
        return `<div class="select" data-multi data-options="${esc(JSON.stringify(row.o))}" data-v="${esc(JSON.stringify(row.v))}">${label}<b>${esc(pickedText(row.o, row.v))}</b></div>`;
      case 'color':
        return `<div class="color">${label}<i class="swatch" style="background:${esc(row.v)}"></i></div>`;
      case 'text':
        return `<div class="select text">${label}<b>${esc(row.v)}</b></div>`;
      case 'panel': // a row that opens its own rows, here under it
        return `<div class="panel-row">${label}</div><div class="subpanel" hidden>${row.rows.map(rowHtml).join('')}</div>`;
      default: // an action: a button
        return `<div class="action"><b>${esc(row.l)}</b></div>`;
    }
  }

  // two columns, each card going to the shorter one
  function cardsHtml(cards) {
    const columns = [[], []], heights = [0, 0];
    for (const card of cards) {
      const side = heights[0] <= heights[1] ? 0 : 1;
      columns[side].push(`<div class="card-title">${esc(card.title)}</div><div class="card">${card.rows.map(rowHtml).join('')}</div>`);
      heights[side] += card.rows.length + 1.5;
    }
    return columns.map((column) => `<div class="col">${column.join('')}</div>`).join('');
  }

  /* ---- pages ---- */

  function showPage(name, view) {
    const page = pages[name];
    pageName.textContent = name;
    pageGroup.textContent = page.category;
    menu.querySelectorAll('.menu-side .tab').forEach((tab) => tab.classList.toggle('active', tab.textContent.trim() === name));

    if (page.html) { // the hand-written Anti-aim page
      pageTabs.hidden = false;
      pageTabs.innerHTML = page.tabsHtml;
      cardsBox.innerHTML = page.html;
    } else {
      pageTabs.hidden = !page.tabs;
      const current = view ?? page.tabs?.[0];
      if (page.tabs)
        pageTabs.innerHTML = page.tabs.map((tab) => `<span${tab === current ? ' class="on"' : ''}>${esc(tab)}</span>`).join('');
      cardsBox.innerHTML = cardsHtml(page.cards.filter((card) => !page.tabs || card.view === current));
    }
    menu.dataset.page = name;
    scroller.scrollTop = 0;
    placeThumb();
  }

  /* ---- scrolling: the real scroll, the menu's own thin bar ---- */

  function placeThumb() {
    const { scrollTop, scrollHeight, clientHeight } = scroller;
    thumb.hidden = scrollHeight <= clientHeight + 1;
    const height = (clientHeight * clientHeight) / scrollHeight;
    thumb.style.height = `${height}px`;
    thumb.style.top = `${scrollTop + (scrollTop / (scrollHeight - clientHeight || 1)) * (clientHeight - height)}px`;
  }
  scroller.addEventListener('scroll', placeThumb);

  /* ---- dropdowns ---- */

  let open = null; // the row whose list is showing
  function closeList() {
    open?.querySelector('.dropdown')?.remove();
    open = null;
  }

  function openList(row) {
    closeList();
    const options = JSON.parse(row.dataset.options);
    const multi = 'multi' in row.dataset;
    const picked = multi ? JSON.parse(row.dataset.v) : [Number(row.dataset.v)];
    const list = document.createElement('div');
    list.className = 'dropdown';
    list.innerHTML = options.map((option, i) => `<span data-i="${i}"${picked.includes(i) ? ' class="picked"' : ''}>${esc(option)}</span>`).join('');
    row.append(list);
    open = row;
  }

  function pick(row, index) {
    const options = JSON.parse(row.dataset.options);
    if ('multi' in row.dataset) {
      let picked = JSON.parse(row.dataset.v);
      picked = picked.includes(index) ? picked.filter((i) => i !== index) : [...picked, index].sort((a, b) => a - b);
      row.dataset.v = JSON.stringify(picked);
      row.querySelector('b').textContent = pickedText(options, picked);
      row.querySelector(`.dropdown [data-i="${index}"]`).classList.toggle('picked');
    } else {
      row.dataset.v = index;
      row.querySelector('b').textContent = options[index];
      closeList();
    }
  }

  // the hand-written Anti-aim page names its lists (data-list) instead of carrying them
  function resolveLists(root) {
    root.querySelectorAll('.select[data-list]').forEach((row) => {
      const options = window.VINTAGE_OPTIONS?.[row.dataset.list];
      if (!options) return;
      row.dataset.options = JSON.stringify(options);
      if ('multi' in row.dataset) // the page gives its picks (the shown text is cut short)
        row.querySelector('b').textContent = pickedText(options, JSON.parse(row.dataset.v));
      else
        row.dataset.v = Math.max(0, options.indexOf(row.querySelector('b').textContent));
    });
  }

  /* ---- sliders ---- */

  function drag(track, x) {
    const row = track.closest('.slider');
    const { min, max, dec, unit } = row.dataset;
    const box = track.getBoundingClientRect();
    const t = Math.min(1, Math.max(0, (x - box.left) / box.width));
    const step = 10 ** -Number(dec);
    const value = Math.round((Number(min) + t * (Number(max) - Number(min))) / step) * step;
    track.firstElementChild.style.width = `${share(value, Number(min), Number(max))}%`;
    row.querySelector('em').textContent = sliderText(value, Number(dec), unit);
  }

  menu.addEventListener('pointerdown', (event) => {
    const track = event.target.closest('.slider[data-min] .track');
    if (!track) return;
    event.preventDefault();
    track.setPointerCapture(event.pointerId);
    drag(track, event.clientX);
    const move = (e) => drag(track, e.clientX);
    track.addEventListener('pointermove', move);
    track.addEventListener('pointerup', () => track.removeEventListener('pointermove', move), { once: true });
  });

  /* ---- clicks ---- */

  menu.addEventListener('click', (event) => {
    const target = event.target;
    const option = target.closest('.dropdown [data-i]');
    if (option) return pick(option.closest('.select'), Number(option.dataset.i));

    const tab = target.closest('.menu-side .tab');
    if (tab) return showPage(tab.textContent.trim());

    const pageTab = target.closest('.page-tabs span');
    if (pageTab) {
      const page = pages[menu.dataset.page];
      if (page.tabs) return showPage(menu.dataset.page, pageTab.textContent.trim());
      pageTabs.querySelectorAll('span').forEach((span) => span.classList.toggle('on', span === pageTab));
      return;
    }

    const panelRow = target.closest('.panel-row');
    if (panelRow) {
      panelRow.classList.toggle('open');
      panelRow.nextElementSibling.hidden = !panelRow.classList.contains('open');
      return placeThumb();
    }

    const toggle = target.closest('.toggle');
    if (toggle) {
      event.preventDefault();
      toggle.classList.toggle('on');
      return;
    }

    const select = target.closest('.select[data-options]');
    if (select) return open === select ? closeList() : openList(select);
    closeList();
  });
  document.addEventListener('click', (event) => { if (!menu.contains(event.target)) closeList(); });

  resolveLists(cardsBox);
  pages['Anti-aim'].html = cardsBox.innerHTML;
  menu.dataset.page = 'Anti-aim';
  menu.classList.add('live');
  placeThumb();
})();
