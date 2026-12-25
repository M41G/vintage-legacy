// Joined to the end of vintage-menu.js (--post-js): the canvas's size and input, and the functions a page calls.
(() => {
  const canvas = Module.canvas;
  Module.print ??= () => {}; // the menu prints every change, for the game's console
  const call = (name, result, types = [], args = []) => Module.ccall(name, result, types, args);
  const pixels = event => {
    const box = canvas.getBoundingClientRect();
    return [(event.clientX - box.left) * canvas.width / box.width, (event.clientY - box.top) * canvas.height / box.height];
  };
  const stop = event => { event.preventDefault(); event.stopPropagation(); };

  const fit = () => {
    const screen = window.devicePixelRatio || 1;
    const ratio = screen < 2 ? screen * 2 : screen; // drawn double and scaled down: the menu snaps letters to whole pixels
    const width = Math.round(canvas.clientWidth * ratio), height = Math.round(canvas.clientHeight * ratio);
    if (!width || !height || (canvas.width === width && canvas.height === height)) return;
    canvas.width = width;
    canvas.height = height;
    call('vintage_size', null, ['number', 'number', 'number'], [width, height, ratio]);
  };

  Module.pages = () => {
    const names = [];
    for (let name; (name = call('vintage_page', 'string', ['number'], [names.length])); ) names.push(name);
    return names;
  };
  Module.getPage = () => call('vintage_page', 'string', ['number'], [-1]);
  Module.setPage = name => Boolean(call('vintage_set_page', 'number', ['string'], [name]));
  Module.setSize = (width, height) => { // CSS pixels; a canvas sized by the page's own CSS follows it without this
    canvas.style.width = `${width}px`;
    canvas.style.height = `${height}px`;
    fit();
  };

  const CURSORS = ['default', 'text', 'move', 'ns-resize', 'ew-resize', 'nesw-resize', 'nwse-resize', 'pointer', 'not-allowed']; // ImGuiMouseCursor_
  Module.showCursor = index => { canvas.style.cursor = CURSORS[index] ?? 'default'; };

  const mouse = event => call('vintage_mouse', null, ['number', 'number', 'number'], [...pixels(event), event.pointerType === 'touch']);
  const button = (index, down) => call('vintage_button', null, ['number', 'number'], [index, down]);
  const wheel = (x, y) => call('vintage_wheel', null, ['number', 'number'], [x, y]);
  const scrolls = notches => call('vintage_scrolls', 'number', ['number'], [notches]);

  const input = () => {
    let held = 0; // a second button pressed or let go during a drag comes as a pointermove
    const buttons = event => {
      for (const [index, bit] of [1, 2, 4].entries())
        if ((event.buttons ^ held) & bit) button(index, Boolean(event.buttons & bit));
      held = event.buttons;
    };
    let finger = null; // its press waits until it is known not to scroll: the menu acts on some presses at once
    canvas.tabIndex = canvas.tabIndex < 0 ? 0 : canvas.tabIndex;
    canvas.addEventListener('pointerdown', event => {
      if (event.pointerType === 'touch' && !event.isPrimary) return;
      canvas.focus({ preventScroll: true });
      canvas.setPointerCapture(event.pointerId);
      mouse(event);
      if (event.pointerType === 'touch') finger = { x: event.clientX, y: event.clientY, use: null };
      else buttons(event);
    });
    canvas.addEventListener('pointermove', event => {
      if (event.pointerType !== 'touch') {
        mouse(event);
        return buttons(event);
      }
      if (!event.isPrimary || !finger?.use) return;
      if (finger.use === 'press') return mouse(event);
      wheel(0, (event.clientY - finger.y) / 40);
      finger.y = event.clientY;
    });
    const away = () => call('vintage_mouse', null, ['number', 'number', 'number'], [-1e6, -1e6, false]);
    const release = event => {
      if (event.pointerType !== 'touch') return buttons(event);
      if (!event.isPrimary) return;
      if (event.type === 'pointercancel') away(); // the page took the finger: what it was on isn't clicked
      else if (finger?.use === null) button(0, true); // a tap
      button(0, false);
      finger = null;
    };
    canvas.addEventListener('pointerup', release);
    canvas.addEventListener('pointercancel', release);
    canvas.addEventListener('pointerleave', event => {
      if (!canvas.hasPointerCapture(event.pointerId) && event.pointerType !== 'touch') away();
    });
    // a finger moving up or down scrolls the page unless the menu has a use for it, settled by its first move; sideways is the menu's
    canvas.style.touchAction = 'pan-y pinch-zoom';
    canvas.addEventListener('touchmove', event => {
      if (!finger || event.touches.length > 1) return;
      if (finger.use === null) {
        const x = event.touches[0].clientX - finger.x, y = event.touches[0].clientY - finger.y;
        finger.use = Math.abs(x) > Math.abs(y) ? 'press' : ['', 'press', 'scroll'][scrolls(y)];
        if (finger.use === 'press') button(0, true);
      }
      if (finger.use && event.cancelable) event.preventDefault();
    }, { passive: false });
    // the wheel is the menu's once it was clicked, while there is something to scroll
    canvas.addEventListener('wheel', event => {
      if (document.activeElement !== canvas || event.ctrlKey || !scrolls(-event.deltaY)) return;
      stop(event);
      const notch = event.deltaMode ? 3 : 100;
      wheel(-event.deltaX / notch, -event.deltaY / notch);
    }, { passive: false });
    canvas.addEventListener('contextmenu', stop);

    const KEYS = { Digit: '', Key: '', Numpad: 'Keypad' };
    const NAMES = {
      ArrowLeft: 'LeftArrow', ArrowRight: 'RightArrow', ArrowUp: 'UpArrow', ArrowDown: 'DownArrow', ShiftLeft: 'LeftShift', ShiftRight: 'RightShift',
      ControlLeft: 'LeftCtrl', ControlRight: 'RightCtrl', AltLeft: 'LeftAlt', AltRight: 'RightAlt', MetaLeft: 'LeftSuper', MetaRight: 'RightSuper',
      Quote: 'Apostrophe', Backquote: 'GraveAccent', BracketLeft: 'LeftBracket', BracketRight: 'RightBracket', ContextMenu: 'Menu',
    };
    const key = down => event => {
      const name = NAMES[event.code] ?? event.code.replace(/^(Digit|Key|Numpad)(?=.)/, prefix => KEYS[prefix]);
      call('vintage_key', null, ['string', 'number', 'number'], [name, down, event.ctrlKey | event.shiftKey << 1 | event.altKey << 2 | event.metaKey << 3]);
      if (!down) return;
      const command = event.ctrlKey || event.metaKey;
      if (event.key.length === 1 && (!command || event.getModifierState('AltGraph'))) call('vintage_text', null, ['string'], [event.key]);
      // the browser keeps its shortcuts, Tab and the keys that scroll, unless the menu is waiting for a key
      const needs = call('vintage_keys', 'number');
      if (command ? event.code === 'KeyF' || (event.code === 'KeyA' && needs === 2) : needs && !/^F\d+$/.test(event.code) && (needs === 2 || event.code !== 'Tab')) event.preventDefault();
    };
    canvas.addEventListener('keydown', key(true));
    canvas.addEventListener('keyup', key(false));
    canvas.addEventListener('focus', () => call('vintage_focus', null, ['number'], [true]));
    canvas.addEventListener('blur', () => call('vintage_focus', null, ['number'], [false]));
    document.addEventListener('paste', event => {
      if (document.activeElement === canvas) call('vintage_paste', null, ['string'], [event.clipboardData.getData('text').slice(0, 65536)]);
    });
  };

  const loadPak = async () => {
    const packed = await fetch(locateFile('vintage-menu.pak'));
    if (!packed.ok) throw new Error(`vintage-menu.pak: ${packed.status}`);
    const pak = await new Response(packed.body.pipeThrough(new DecompressionStream('gzip'))).arrayBuffer();
    FS.writeFile('/app/csgo/pak01_dir.vpk', new Uint8Array(pak));
    call('vintage_pak_ready');
  };

  // Module.ready: the models and finishes are in; the menu itself works before that
  Module.onRuntimeInitialized = () => {
    FS.mkdirTree('/app/csgo');
    FS.chdir('/app');
    fit();
    if (!call('vintage_start', 'number')) {
      Module.started = false;
      Module.ready = Promise.reject(new Error('WebGL2 is not available'));
      return;
    }
    Module.started = true;
    input();
    new ResizeObserver(fit).observe(canvas);
    let onScreen = true;
    const run = () => call('vintage_run', null, ['number'], [onScreen && !document.hidden]);
    new IntersectionObserver(entries => { onScreen = entries.at(-1).isIntersecting; run(); }).observe(canvas);
    document.addEventListener('visibilitychange', run);
    Module.ready = loadPak();
    Module.ready.catch(error => console.warn(error));
  };
})();
