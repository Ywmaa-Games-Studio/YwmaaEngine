// UI DOM backend (UISystem.md, section 6), included with emcc --pre-js so it runs inside the
// module and can read the WASM heap.
//
// C -> JS: ui_html.c writes every change of a frame to one command buffer, and flush() applies it
// in one pass. An idle panel produces no buffer, so flush() is not called at all.
// JS -> C: DOM events are written straight into a buffer C owns ({words used, words of space,
// then {type, handle, byte length, UTF-8 bytes padded to 4} records}, see ui_html.h); C reads and
// clears it at the start of each frame.
//
// Text inputs are real <input>s and <textarea>s: typing, the caret, selection, the clipboard and IMEs are the
// browser's. Each change sends the whole value to C. C sends its value back as text, which is set
// only when it differs from what the element holds (so echoes do nothing) and never while an
// IME is composing.
//
// Rules from the design: text goes through textContent/Text nodes, never innerHTML; a focused
// element is never moved; the heap views are looked up on every call, because memory can grow;
// strings are copied out of the shared heap before decoding (TextDecoder can't read a
// SharedArrayBuffer).
Module['uiDom'] = (function () {
    'use strict';

    // E_UI_HTML_OP
    const OP_CREATE = 1, OP_REMOVE = 2, OP_INSERT = 3, OP_SET_TEXT = 4, OP_SET_STYLE = 5, OP_SET_FLAGS = 6, OP_SET_THEME = 7,
          OP_SET_CHECKED = 8, OP_SET_RANGE = 9, OP_SET_SCROLL = 10, OP_SET_TOOLTIP = 11, OP_SET_IMAGE = 12, OP_SET_PAINT = 13, OP_SET_RUNS = 14, OP_FOCUS = 15, OP_SET_ARIA = 16, OP_INSPECT = 17;
    // UI_HTML_CREATE_* bits, next to the role
    const CREATE_MULTILINE = 0x100, CREATE_NUMBER = 0x200;
    // E_UI_HTML_EVENT
    const EVENT_CLICK = 1, EVENT_TEXT_CHANGED = 2, EVENT_FOCUS = 3, EVENT_BLUR = 4, EVENT_SUBMIT = 5,
          EVENT_VALUE_CHANGED = 6, EVENT_SCROLL = 7, EVENT_OUTSIDE_CLICK = 8, EVENT_DRAG = 9, EVENT_POINTER = 10, EVENT_RECT = 11, EVENT_WHEEL = 12,
          EVENT_EXTRA_CLICK = 13, EVENT_CONTEXT_MENU = 14, EVENT_STEP = 15, EVENT_PRESS = 16, EVENT_HOVER = 17, EVENT_KEY = 18,
          EVENT_POPUP_CANCEL = 19, EVENT_RELEASE = 20, EVENT_ZOOM_OVER = 21, EVENT_INSPECT = 22, EVENT_FILES = 23, EVENT_SOURCE = 24;
    const SOURCE_MOVED = 0, SOURCE_HELD = 1, SOURCE_RELEASED = 2, SOURCE_CANCELLED = 3;  // E_UI_SOURCE_EVENT
    const INSPECT_PICKING = 2;  // E_UI_HTML_INSPECT
    // E_UI_KEY
    const KEYS = { ArrowLeft: 1, ArrowRight: 2, ArrowUp: 3, ArrowDown: 4 }, KEY_ENTER = 9, KEY_ESCAPE = 10, KEY_PAGE_UP = 13, KEY_PAGE_DOWN = 14;
    // E_UI_NAV_ACTION
    const NAV_NEXT = 1, NAV_PREV = 2, NAV_UP = 3, NAV_DOWN = 4, NAV_LEFT = 5, NAV_RIGHT = 6, NAV_ACTIVATE = 7, NAV_CANCEL = 8,
          NAV_DECREASE = 9, NAV_INCREASE = 10, NAV_TAB_PREV = 11, NAV_TAB_NEXT = 12, NAV_MENU = 13, NAV_BEGIN = 14, NAV_END = 15;
    // E_UI_EXTRA_CLICK
    const EXTRA_RIGHT = 0, EXTRA_MIDDLE = 1, EXTRA_DOUBLE = 2;
    // E_UI_BOX_FLAGS
    const FLAG_FOCUSABLE = 0x02, FLAG_DISABLED = 0x40, FLAG_DRAGGABLE = 0x80, FLAG_MODAL = 0x100, FLAG_POPUP = 0x200, FLAG_CONTEXT_MENU = 0x800, FLAG_READ_ONLY = 0x2000, FLAG_WINDOW = 0x8000;
    const FLAG_TABS = 0x01, FLAG_ZOOM = 0x04, FLAG_TOOL = 0x08, FLAG_SOURCE = 0x10, FLAG_FILES_OVER = 0x20;  // UI_HTML_FLAG_*
    // In the flags from these bits up (UI_HTML_FLAGS_*_SHIFT): E_UI_FLOAT_ANCHOR, and E_UI_FLOAT_SIDE for x and y
    const ANCHOR_SHIFT = 16, FLOAT_X_SHIFT = 18, FLOAT_Y_SHIFT = 21;
    const ANCHOR_BELOW = 1, ANCHOR_WINDOW = 2, ANCHOR_BESIDE = 3;
    const SIDE_LEFT = 0, SIDE_CENTER = 1, SIDE_RIGHT = 2, SIDE_START = 3, SIDE_END = 4;
    // E_UI_ROLE
    const ROLE_TEXT = 1, ROLE_BUTTON = 2, ROLE_CHECKBOX = 3, ROLE_SLIDER = 4, ROLE_TEXT_INPUT = 5, ROLE_IMAGE = 6, ROLE_CUSTOM = 7, ROLE_VIEWPORT = 8;

    // E_UI_ARIA -> the role. HIDDEN, STATUS and ALERT are not roles here: see setAria.
    const ARIA_ROLES = ['', '', 'tablist', 'tab', 'combobox', 'listbox', 'option', 'menubar', 'menu', 'menuitem', 'tree', 'group', 'treeitem', 'grid', 'rowgroup',
                        'row', 'columnheader', 'gridcell', 'radio', 'switch', 'progressbar', 'dialog', 'separator', '', ''];
    const ARIA_HIDDEN = 1, ARIA_COMBO_BOX = 4, ARIA_MENU_ITEM = 9, ARIA_TREE_ITEM = 12, ARIA_GRID = 13, ARIA_ROW = 15, ARIA_COLUMN_HEADER = 16,
          ARIA_PROGRESS = 20, ARIA_STATUS = 23, ARIA_ALERT = 24;
    // E_UI_ARIA_STATE
    const CAN_EXPAND = 0x01, EXPANDED = 0x02, CAN_SELECT = 0x04, SELECTED = 0x08, CAN_CHECK = 0x10, CHECKED = 0x20, MODAL = 0x40, SORTED_UP = 0x80,
          SORTED_DOWN = 0x100, HAS_MENU = 0x200, HIGHLIGHTED = 0x400;

    const FOCUSABLE = 'button:not([disabled]):not([tabindex="-1"]),input:not([disabled]):not([tabindex="-1"]),textarea:not([disabled]):not([tabindex="-1"]),[tabindex]:not([tabindex="-1"])';

    const nodes = [];  // handle -> element
    const decoder = new TextDecoder();
    const encoder = new TextEncoder();
    let root = null;
    let eventsPointer = 0;
    let flushCount = 0;
    let pointerOver = false;

    const css = `
#ui-root {
    --ui-font: "ui-icons", system-ui, "Noto Sans", "Noto Sans Arabic", "Segoe UI", sans-serif;
    --ui-focus-ring: #6ea8fe;
    --ui-accent: #4c8ff5;
    --ui-tooltip-bg: rgba(13, 15, 20, 0.96);
    position: fixed; display: flex; flex-direction: column; align-items: flex-start;
    inset: env(safe-area-inset-top, 0px) env(safe-area-inset-right, 0px) env(safe-area-inset-bottom, 0px) env(safe-area-inset-left, 0px);
    pointer-events: none; font-family: var(--ui-font); font-size: 16px; line-height: 1.5;
    color: var(--ui-text, #ebedf2);
}
#ui-root > * { pointer-events: auto; }
.ui-box { all: unset; box-sizing: border-box; position: relative; display: flex; flex-direction: column; font: inherit; color: inherit; }
.ui-box[popover] { margin: 0; right: auto; bottom: auto; pointer-events: auto; }
[data-ui-draggable] { touch-action: none; }
[data-ui-source] { user-select: none; -webkit-user-select: none; -webkit-touch-callout: none; }
.ui-files-over { outline: 2px solid var(--ui-accent) !important; outline-offset: -2px !important; }
.ui-files-over:not(.ui-files-scroll)::after { content: ""; position: absolute; inset: 0; border-radius: inherit; background: var(--ui-accent); opacity: 0.16; pointer-events: none; }
.ui-files-scroll { background-image: linear-gradient(color-mix(in srgb, var(--ui-accent) 16%, transparent) 0 0) !important; }
.ui-theme { color: var(--ui-text); }
.ui-text { user-select: text; -webkit-user-select: text; unicode-bidi: plaintext; }
.ui-button { cursor: pointer; user-select: none; -webkit-user-select: none; unicode-bidi: plaintext; text-align: start; transition: background-color 120ms ease, border-color 120ms ease, filter 120ms ease, opacity 120ms ease; }
.ui-button .ui-text { user-select: none; -webkit-user-select: none; pointer-events: none; }
.ui-button:hover { filter: brightness(1.25); }
.ui-button:active { filter: brightness(0.85); }
.ui-button:disabled { opacity: 0.5; cursor: default; filter: none; }
.ui-box:focus-visible { outline: 2px solid var(--ui-focus-ring); outline-offset: 2px; }
.ui-input { cursor: text; user-select: text; -webkit-user-select: text; line-height: 1.5; transition: border-color 120ms ease, background-color 120ms ease; }
.ui-input:focus-visible { outline: none; }
@media (prefers-reduced-motion: reduce) { .ui-button, .ui-input { transition: none; } }
/* The browser doesn't count a gamepad as a keyboard. */
#ui-root.ui-nav :focus { outline: 2px solid var(--ui-focus-ring); outline-offset: 2px; }
.ui-link { cursor: pointer; }
.ui-announcer { position: fixed; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); white-space: nowrap; }
.ui-link:focus-visible { outline: 2px solid var(--ui-focus-ring); }
.ui-number:not(:focus) { cursor: ew-resize; touch-action: pan-y; }
.ui-checkbox { display: flex; flex-direction: row; align-items: center; gap: 8px; cursor: pointer; user-select: none; -webkit-user-select: none; }
.ui-checkbox input[type="checkbox"] { all: revert; margin: 0; flex-shrink: 0; width: var(--ui-mark, 16px); height: var(--ui-mark, 16px); accent-color: var(--ui-accent); color-scheme: var(--ui-color-scheme, dark); cursor: pointer; }
.ui-slider { all: revert; margin: 0; color-scheme: var(--ui-color-scheme, dark); accent-color: var(--ui-accent); cursor: pointer; height: 22px; }
.ui-box::-webkit-scrollbar { width: 8px; height: 8px; }
.ui-box::-webkit-scrollbar-corner { background: transparent; }
.ui-box::-webkit-scrollbar-track { background: var(--ui-scrollbar-track, rgba(255,255,255,0.05)); border-radius: 4px; }
.ui-box::-webkit-scrollbar-thumb { background: var(--ui-scrollbar-thumb, rgba(255,255,255,0.25)); border-radius: 4px; }
.ui-image { object-fit: contain; user-select: none; -webkit-user-drag: none; }
.ui-custom { display: block; cursor: crosshair; touch-action: none; }
.ui-viewport { background: transparent; pointer-events: none; }
.ui-inspected { position: fixed; margin: 0; padding: 0; inset: auto; overflow: hidden; box-sizing: border-box; pointer-events: none; border: 1px solid rgb(89,166,255); background: rgba(77,143,245,0.25); }
`;

    function ensureRoot() {
        if (root) return root;
        const style = document.createElement('style');
        style.textContent = css;
        document.head.appendChild(style);
        root = document.createElement('div');
        root.id = 'ui-root';
        root.setAttribute('role', 'main');
        document.body.appendChild(root);
        for (const role of ['status', 'alert']) {  // readers only notice what changes in one that was there before
            announcers[role] = document.createElement('div');
            announcers[role].className = 'ui-announcer';
            announcers[role].setAttribute('role', role);
            document.body.appendChild(announcers[role]);
        }
        root.addEventListener('click', onClick);
        root.addEventListener('change', onChange);
        root.addEventListener('mousedown', onNumberMouseDown);
        root.addEventListener('touchmove', onNumberTouchMove, { passive: true });
        root.addEventListener('auxclick', onAuxClick);
        root.addEventListener('dblclick', (e) => pushExtraClick(e, EXTRA_DOUBLE));
        document.addEventListener('contextmenu', onContextMenu);
        root.addEventListener('input', onInput);
        root.addEventListener('scroll', onScroll, { capture: true, passive: true });
        root.addEventListener('compositionstart', onCompositionStart);
        root.addEventListener('compositionend', onCompositionEnd);
        root.addEventListener('focusin', onFocus);
        root.addEventListener('focusout', onBlur);
        root.addEventListener('keydown', onKeyDown);
        root.addEventListener('wheel', onWheel, { passive: false });
        // Safari on a computer. With fingers on a screen it sends them too, and there the page may zoom.
        if ('ongesturestart' in window && !(navigator.maxTouchPoints > 0)) {
            for (const type of ['gesturestart', 'gesturechange', 'gestureend']) root.addEventListener(type, onGesture, { passive: false });
        }
        document.addEventListener('keydown', onPopupKey);
        document.addEventListener('keydown', () => { pressIsTouch = false; }, { capture: true, passive: true });
        document.addEventListener('pointermove', onPointerTrack, { passive: true });
        document.addEventListener('pointerdown', onPointerDown, { passive: true });
        document.addEventListener('pointerup', onPointerUp, { passive: true });
        document.addEventListener('pointercancel', onPointerUp, { passive: true });
        document.addEventListener('pointerleave', onPointerLeave, { passive: true });
        root.addEventListener('scroll', placePopups, { capture: true, passive: true });
        document.addEventListener('dragover', onFilesOver, { passive: true });
        document.addEventListener('drop', onFilesDrop, { passive: true });
        document.addEventListener('dragleave', onFilesLeave, { passive: true });
        window.addEventListener('mousedown', (e) => { pressTarget = e.button === 0 ? e.target : null; }, { capture: true, passive: true });
        window.addEventListener('mouseup', clickFocusEnd, { passive: true });
        window.addEventListener('blur', onPointerUp);
        window.addEventListener('resize', placePopups, { passive: true });
        return root;
    }

    let dragHandle = 0, dragLastX = 0, dragLastY = 0;
    let pressIsTouch = false;  // a finger was the last to do something, not a mouse, key or gamepad

    //START Files dragged from other programs. platform_web.c reads them; here it is only found what they are over
    let filesOver = null;  // as C was told last

    function onFilesOver(e) {
        if (!e.dataTransfer || !Array.from(e.dataTransfer.types).includes('Files')) return;
        // There are no pointer events while the browser drags.
        pointerOver = !!root && e.target !== root && root.contains(e.target);
        const box = pointerOver && e.target.closest ? e.target.closest('.ui-box') : null;
        const handle = box ? box._uiHandle : 0, key = handle + ' ' + pointerOver;
        if (key === filesOver) return;
        filesOver = key;
        pushEventBytes(EVENT_FILES, handle, new Uint8Array([pointerOver ? 1 : 0, 0, 0, 0]));
    }

    // C keeps what they were over: it gets the files once the page has read them.
    function onFilesDrop(e) {
        onFilesOver(e);
        filesOver = null;
    }

    function onFilesLeave(e) {
        if (e.relatedTarget || filesOver === null) return;
        filesOver = null;
        pointerOver = false;
    }
    //END Files dragged from other programs

    //START Drag sources (ui_drag_source). C picks them up and shows the preview. The page says where the pointer is
    const HOLD_TIME = 500;  // UI_LONG_PRESS_TIME
    let source = null;      // { id, el, x, y, isTouch, isMine, timer }

    function pushSource(event, x, y, over) {
        const view = new DataView(new ArrayBuffer(12));
        view.setFloat32(0, x, true);
        view.setFloat32(4, y, true);
        view.setUint32(8, event, true);
        pushEventBytes(EVENT_SOURCE, over, new Uint8Array(view.buffer));
    }

    function hasContextMenu(el) {
        for (; el && el !== root; el = el.parentElement) if (el._uiContextMenu) return true;
        return false;
    }

    function sourceBegin(el, e) {
        const isTouch = e.pointerType === 'touch';
        // A finger may still want to scroll, or open a menu.
        source = { id: e.pointerId, el, x: e.clientX, y: e.clientY, isTouch, isMine: !isTouch, timer: 0 };
        if (isTouch && !hasContextMenu(el)) {
            source.timer = setTimeout(() => {
                if (!source || source.isMine) return;
                source.isMine = true;
                pushSource(SOURCE_HELD, source.x, source.y, 0);
            }, HOLD_TIME);
        }
    }

    function sourceTrack(e) {
        if (!source || e.pointerId !== source.id) return;
        if (source.isMine) pushSource(SOURCE_MOVED, e.clientX, e.clientY, 0);
        else if (Math.abs(e.clientX - source.x) + Math.abs(e.clientY - source.y) > 8) clearTimeout(source.timer);
    }

    // The first move of a finger decides whether it scrolls or drags. Where nothing scrolls, it drags.
    function onSourceTouchMove(e) {
        if (!source || !source.isTouch || !e.cancelable) return;
        if (!source.isMine) {
            const dx = Math.abs(e.touches[0].clientX - source.x), dy = Math.abs(e.touches[0].clientY - source.y);
            if (e.touches.length > 1 || dx + dy < 3) return;
            for (let el = source.el; el && el !== root; el = el.parentElement) if (canScroll(el, dx > dy)) return;
            clearTimeout(source.timer);
            source.isMine = true;
        }
        e.preventDefault();
    }

    function sourceEnd(e) {
        if (!source || (e.pointerId !== undefined && e.pointerId !== source.id)) return;
        clearTimeout(source.timer);
        source = null;
        if (e.type !== 'pointerup') {
            pushSource(SOURCE_CANCELLED, 0, 0, 0);
            return;
        }
        const over = document.elementFromPoint(e.clientX, e.clientY);
        const box = over && root.contains(over) ? over.closest('.ui-box') : null;
        pushSource(SOURCE_RELEASED, e.clientX, e.clientY, box ? box._uiHandle : 0);
    }
    //END Drag sources

    // A click doesn't keep the keyboard, so that the game's keys go on working. Text fields do, and so does what had it
    // before. Afterwards Tab goes on from there.
    let pressTarget = null, focusAtPress = null;

    function clickFocusEnd() {
        const el = document.activeElement;
        if (!pressTarget || !root || el === focusAtPress || !root.contains(el) || el.matches('textarea,input[type="text"]')) return;
        const label = el.closest('label');
        if (el.contains(pressTarget) || (label && label.contains(pressTarget))) el.blur();
    }

    function onPointerTrack(e) {
        sourceTrack(e);
        pointerOver = !!root && e.target !== root && root.contains(e.target);
        hoverUpdate(e);
        if (dragHandle) {
            const dx = e.clientX - dragLastX, dy = e.clientY - dragLastY;
            dragLastX = e.clientX;
            dragLastY = e.clientY;
            if (dx || dy) pushFloatEvent(EVENT_DRAG, dragHandle, dx, dy);
        }
    }

    // Menus open and close as the pointer moves over their items.
    let hoverHandle = 0;

    function hoverUpdate(e) {
        if (inspectMode === INSPECT_PICKING) return;  // they stay as they are
        const button = openPopup() && e.pointerType !== 'touch' && e.target.closest ? e.target.closest('.ui-button') : null;
        const handle = button && root.contains(button) ? button._uiHandle : 0;
        if (handle === hoverHandle) return;
        hoverHandle = handle;
        pushEvent(EVENT_HOVER, handle);
    }

    function pushKey(el, key) {
        pushEventBytes(EVENT_KEY, el._uiHandle, new Uint8Array([key, 0, 0, 0]));
    }

    function onPointerDown(e) {
        pressIsTouch = e.pointerType === 'touch';
        focusAtPress = document.activeElement;
        pointerOver = !!root && e.target !== root && root.contains(e.target);
        if (inspectMode === INSPECT_PICKING && !pointerOver) return;  // it picks what the engine draws
        focusBeforePopup = null;
        // A press on the game gives it the keyboard back. The canvas cancels mousedown, so the browser
        // doesn't take focus from the UI element itself.
        if (root && !pointerOver && root.contains(document.activeElement)) document.activeElement.blur();
        const sourceEl = e.button === 0 && e.isPrimary && e.target && e.target.closest ? e.target.closest('[data-ui-draggable="1"],[data-ui-source="1"]') : null;
        const isSource = !!sourceEl && !!sourceEl.dataset.uiSource && root.contains(sourceEl) && !sourceEl.disabled;
        const pressedInside = isSource ? e.target.closest('button,input,textarea,canvas,label') : null;  // it has a use of its own
        if (isSource && (!pressedInside || pressedInside.contains(sourceEl))) sourceBegin(sourceEl, e);
        const dragEl = !isSource && e.target && e.target.closest ? e.target.closest('[data-ui-draggable="1"]') : null;
        const pressedButton = dragEl ? e.target.closest('.ui-button,input,textarea,label') : null;
        if (dragEl && root && root.contains(dragEl) && (!pressedButton || pressedButton === dragEl)) {
            // Where things are is only reported when their size changes, and a drag may be over any of them.
            for (const el of observed) pushRect(el);
            dragHandle = dragEl._uiHandle || 0;
            dragLastX = e.clientX;
            dragLastY = e.clientY;
        }
        pushPress(e.target, e.clientX, e.clientY, e.pointerType === 'touch');
        // Dismiss open popups/dropdowns when clicking outside explicit [data-ui-popup] elements.
        if (root && root.querySelector('[data-ui-popup="1"]') && !inTool(e.target)) {
            const inPopup = e.target && e.target.closest && e.target.closest('[data-ui-popup="1"]');
            // The parent of a popup placed next to it holds the button that toggles it.
            let inOwner = false;
            for (const el of placed) {
                if (el._uiAnchor !== ANCHOR_WINDOW && el.parentElement && el.parentElement.contains(e.target)) inOwner = true;
            }
            if (!inOwner && !inPopup) {
                pushEvent(EVENT_OUTSIDE_CLICK, 0);
            }
        }
    }

    // Brings the window to the front. A drag also starts with it.
    function pushPress(target, x, y, isTouch) {
        const el = target && target.closest && root ? target.closest(source ? '[data-ui-source="1"]' : '[data-ui-draggable="1"],[data-ui-window="1"]') : null;
        if (el && root.contains(el)) pushPressEvent(el, x, y, isTouch);
    }

    function pushPressEvent(el, x, y, isTouch) {
        const view = new DataView(new ArrayBuffer(12));
        view.setFloat32(0, x, true);
        view.setFloat32(4, y, true);
        view.setUint32(8, isTouch ? 1 : 0, true);
        pushEventBytes(EVENT_PRESS, el._uiHandle, new Uint8Array(view.buffer));
    }

    // Boxes placed next to their parent or in the window: popups, toasts, dialogs. They go in the browser's top layer,
    // which no ancestor clips and no panel covers, and are placed like float_position in ui_layout.c.
    const placed = new Set();

    // The menu or dropdown opened last, or null.
    function openPopup() {
        let popup = null;
        for (const el of placed) if (el.dataset.uiPopup) popup = el;
        return popup;
    }

    function setAnchor(el, anchor, sideX, sideY) {
        el._uiAnchor = anchor;
        el._uiSides = [sideX, sideY];
        if (anchor) {
            placed.add(el);
            if (el.showPopover) el.setAttribute('popover', 'manual');
        } else if (placed.delete(el)) {
            el.removeAttribute('popover');
        }
    }

    function sidePlace(side, space, size, offset, rtl) {
        if (side === SIDE_START) side = rtl ? SIDE_RIGHT : SIDE_LEFT;
        if (side === SIDE_END) side = rtl ? SIDE_LEFT : SIDE_RIGHT;
        if (side === SIDE_CENTER) return (space - size) / 2 + offset;
        return side === SIDE_RIGHT ? space - size - offset : offset;
    }

    function placePopups() {
        if (!placed.size) return;
        const safe = root.getBoundingClientRect();  // the window without the safe area
        let isCovered = false;
        for (const el of placed) {
            const parent = el.parentElement;
            if (!el.isConnected || !parent) {
                placed.delete(el);
                continue;
            }
            if (el.showPopover && !el.matches(':popover-open')) {
                el.showPopover();
                isCovered = true;
            }
            // As wide as the button it belongs to, at least. C doesn't know that width.
            if (el._uiAnchor === ANCHOR_BELOW) el.style.minWidth = Math.min(parent.offsetWidth, safe.width) + 'px';
            if (el._uiAnchor === ANCHOR_WINDOW) el.style.left = '0px';  // or it is measured with only the room right of its last place
            const w = el.offsetWidth, h = el.offsetHeight;
            const offset = el._uiOffset || [0, 0], sides = el._uiSides;
            const rtlSelf = sides[0] >= SIDE_START && getComputedStyle(el).direction === 'rtl';
            let x = sidePlace(sides[0], innerWidth, w, offset[0], rtlSelf), y = sidePlace(sides[1], innerHeight, h, offset[1], false);
            if (el._uiAnchor === ANCHOR_BELOW) {
                const r = parent.getBoundingClientRect();
                x = getComputedStyle(parent).direction === 'rtl' ? r.right - w - offset[0] : r.left + offset[0];
                y = r.bottom + offset[1];
                const above = r.top - offset[1] - h;
                if (y + h > safe.bottom && above >= safe.top) y = above;
            }
            if (el._uiAnchor === ANCHOR_BESIDE) {
                const r = parent.getBoundingClientRect();
                const right = r.right + offset[0], left = r.left - offset[0] - w;
                const fitsRight = right + w <= safe.right, fitsLeft = left >= safe.left;
                const rtl = getComputedStyle(parent).direction === 'rtl';
                x = rtl ? (fitsLeft || !fitsRight ? left : right) : (fitsRight || !fitsLeft ? right : left);
                y = r.top + offset[1];
            }
            el.style.left = Math.max(safe.left, Math.min(x, safe.right - w)) + 'px';
            el.style.top = Math.max(safe.top, Math.min(y, safe.bottom - h)) + 'px';
        }
        if (isCovered && inspectMode) inspectRaise();
    }

    //START Inspector (ui_inspector.h). C says what to outline, and the page what is under the pointer and where it is
    let inspectMode = 0, inspectHandle = 0;
    let inspectOver = 0;       // the handle that C was told last
    let inspectPick = null;    // the last press: where, and how many boxes down
    let outline = null;
    let tool = null;           // the inspector's window
    let inspectRequest = 0;    // of the next inspectFrame

    const inTool = (target) => !!tool && tool.contains(target);

    // In the top layer, what is shown last is in front. Hiding loses scroll positions.
    function inspectRaise() {
        for (const el of [outline, tool]) {
            if (!el || !el.showPopover || !el.isConnected) continue;
            if (el.matches(':popover-open')) el.hidePopover();
            el.showPopover();
        }
        if (!tool) return;
        for (const inner of observed) {
            if (inner._uiScroll && tool.contains(inner)) inner.scrollTo({ left: inner._uiScroll[0], top: inner._uiScroll[1], behavior: 'instant' });
        }
    }

    // The boxes at a point from the top down, without the inspector. None if that is there.
    function inspectBoxes(x, y) {
        const boxes = [];
        for (const el of document.elementsFromPoint(x, y)) {
            const box = el.closest('.ui-box');
            if (!box || !root.contains(box)) continue;
            if (inTool(box)) return [];
            if (!boxes.includes(box)) boxes.push(box);
        }
        return boxes;
    }

    function pushInspect(handle, isPressed) {
        inspectOver = handle;
        pushEventBytes(EVENT_INSPECT, handle, new Uint8Array([isPressed ? 1 : 0, 0, 0, 0]));
    }

    function onInspectMove(e) {
        let over = 0;
        if (inTool(e.target)) {
            const button = e.target.closest('.ui-button');
            if (button) over = button._uiHandle;
        } else if (inspectMode === INSPECT_PICKING) {
            const box = inspectBoxes(e.clientX, e.clientY)[0];
            if (box) over = box._uiHandle;
        }
        if (over !== inspectOver) pushInspect(over, false);
    }

    // While picking, nothing in the UI hears of a press.
    function onInspectPress(e) {
        if (inspectMode !== INSPECT_PICKING || e.target === root || !root.contains(e.target) || inTool(e.target)) return;
        e.stopImmediatePropagation();
        if (e.cancelable) e.preventDefault();
        if (e.type !== 'pointerdown' || e.button !== 0) return;
        pointerOver = true;
        const boxes = inspectBoxes(e.clientX, e.clientY);
        if (!boxes.length) return;
        const last = inspectPick;
        const isSame = !!last && Math.abs(last.x - e.clientX) <= 4 && Math.abs(last.y - e.clientY) <= 4;
        inspectPick = { x: e.clientX, y: e.clientY, depth: isSame ? (last.depth + 1) % boxes.length : 0 };
        pushInspect(boxes[inspectPick.depth]._uiHandle, true);
    }

    // The tool must not take the focus from what it inspects.
    function onInspectMouseDown(e) {
        if (inTool(e.target) && e.offsetX <= e.target.clientWidth) e.preventDefault();
    }

    const INSPECT_PRESSES = ['pointerdown', 'pointerup', 'mousedown', 'mouseup', 'click', 'dblclick', 'auxclick', 'contextmenu', 'touchstart', 'touchend'];

    function inspectFrame() {
        inspectRequest = requestAnimationFrame(inspectFrame);
        const el = nodes[inspectHandle];
        const r = el ? el.getBoundingClientRect() : null;
        const key = r ? [inspectHandle, r.left, r.top, r.width, r.height].join() : '';
        if (key === outline._uiKey) return;
        outline._uiKey = key;
        outline.style.display = r ? 'block' : 'none';
        if (!r) return;
        outline.style.left = r.left + 'px';
        outline.style.top = r.top + 'px';
        outline.style.width = r.width + 'px';
        outline.style.height = r.height + 'px';
        pushRect(el);
    }

    function inspectSet(handle, mode) {
        const before = inspectMode;
        inspectMode = mode;
        inspectHandle = handle;
        if (mode !== before) {
            inspectOver = 0;
            inspectPick = null;
        }
        if (mode && !before) {
            for (const type of INSPECT_PRESSES) window.addEventListener(type, onInspectPress, { capture: true, passive: false });
            root.addEventListener('mousedown', onInspectMouseDown);
            document.addEventListener('pointermove', onInspectMove, { passive: true });
            outline = document.createElement('div');
            outline.className = 'ui-inspected';
            outline.style.display = 'none';
            if (outline.showPopover) outline.setAttribute('popover', 'manual');
            document.body.appendChild(outline);
            inspectRaise();
            inspectRequest = requestAnimationFrame(inspectFrame);
        } else if (!mode && before) {
            for (const type of INSPECT_PRESSES) window.removeEventListener(type, onInspectPress, { capture: true });
            root.removeEventListener('mousedown', onInspectMouseDown);
            document.removeEventListener('pointermove', onInspectMove);
            cancelAnimationFrame(inspectRequest);
            outline.remove();
            outline = null;
        }
    }
    //END Inspector

    function onPointerUp(e) {
        // Also when the window loses focus: then what was dragged stays where it was.
        sourceEnd(e);
        if (dragHandle) pushEventBytes(EVENT_RELEASE, dragHandle, new Uint8Array([e.type === 'pointerup' ? 0 : 1, 0, 0, 0]));
        dragHandle = 0;
    }

    //START Zoom: touchpad pinches and Ctrl+wheel. Over the UI they never zoom the page
    // The box with UI_BOX_FLAG_ZOOM that they are for, or null.
    function zoomTarget(e) {
        for (let el = e.target; el && el !== root; el = el.parentElement) {
            if (el.dataset.uiZoom) return el;
            if (el.dataset.uiPopup || el.dataset.uiModal) break;  // not what is behind it
        }
        // Viewports let the pointer through, so the event comes from the box around them.
        const inside = (el) => {
            const r = el.getBoundingClientRect();
            return e.clientX >= r.left && e.clientX < r.right && e.clientY >= r.top && e.clientY < r.bottom;
        };
        for (const viewport of e.target.querySelectorAll('.ui-viewport[data-ui-zoom]')) {
            let el = viewport;
            while (el !== e.target && inside(el)) el = el.parentElement;  // it may be scrolled away
            if (el === e.target) return viewport;
        }
        return null;
    }

    function pushZoomOver(el) {
        pushRect(el);  // it may have moved since its size changed
        pushEvent(EVENT_ZOOM_OVER, el._uiHandle);
    }

    // The engine's canvas takes it like its own (platform_web.c), and the widget gets it from the engine.
    function sendToGame(e) {
        const canvas = document.getElementById('RenderingSurface');
        if (canvas) canvas.dispatchEvent(e);
    }

    let gestureTarget = null;

    function onGesture(e) {
        e.preventDefault();
        if (e.type === 'gesturestart') gestureTarget = zoomTarget(e);
        if (!gestureTarget) return;
        pushZoomOver(gestureTarget);
        const { scale, rotation, clientX, clientY } = e;
        sendToGame(Object.assign(new Event(e.type, { cancelable: true }), { scale, rotation, clientX, clientY }));
        if (e.type === 'gestureend') gestureTarget = null;
    }

    // Two fingers on a box that zooms. The first two that land on it go to the canvas until one of them lifts.
    let fingers = null;

    function sendFingers(type) {
        const canvas = document.getElementById('RenderingSurface');
        if (!canvas) return;
        const touches = fingers.list.map((f) => new Touch({ identifier: f.id, target: canvas, clientX: f.x, clientY: f.y }));
        const remaining = type === 'touchstart' || type === 'touchmove' ? touches : [];
        canvas.dispatchEvent(new TouchEvent(type, { touches: remaining, targetTouches: remaining, changedTouches: touches, cancelable: true }));
    }

    function onFingersStart(e) {
        if (fingers) {
            if (e.cancelable) e.preventDefault();
            return;
        }
        // Not cancelable: the browser scrolls with the first one already.
        if (e.touches.length !== 2 || !e.cancelable) return;
        const list = [...e.touches].map((t) => ({ id: t.identifier, x: t.clientX, y: t.clientY, target: t.target }));
        // By place, because what the first one landed on may be gone.
        const boxes = list.map((f) => {
            const target = document.elementFromPoint(f.x, f.y);
            return target && root.contains(target) ? zoomTarget({ target, clientX: f.x, clientY: f.y }) : null;
        });
        if (!boxes[0] || boxes[0] !== boxes[1]) return;
        e.preventDefault();
        if (dragHandle || source) onPointerUp({ type: 'pointercancel' });  // what the first one dragged stays where it is
        fingers = { list, box: boxes[0], last: null };
        // On what they landed on: it still gets their events after it was removed, like a node that leaves the graph.
        for (const f of list) {
            f.target.addEventListener('touchmove', onFingersMove, { passive: false });
            f.target.addEventListener('touchend', onFingersMove);
            f.target.addEventListener('touchcancel', onFingersMove);
        }
        pushZoomOver(fingers.box);
        sendFingers('touchstart');
    }

    function onFingersMove(e) {
        if (!fingers || e === fingers.last) return;  // one can be inside the other
        fingers.last = e;
        if (e.cancelable) e.preventDefault();
        let isMine = false;
        for (const t of e.changedTouches) {
            const f = fingers.list.find((finger) => finger.id === t.identifier);
            if (!f) continue;
            isMine = true;
            f.x = t.clientX;
            f.y = t.clientY;
        }
        if (!isMine) return;
        pushZoomOver(fingers.box);
        sendFingers(e.type);
        if (e.type === 'touchmove') return;
        for (const f of fingers.list) {
            for (const type of ['touchmove', 'touchend', 'touchcancel']) f.target.removeEventListener(type, onFingersMove);
        }
        fingers = null;
    }

    // Only with something to zoom: the browser waits for this listener before it scrolls.
    let fingersListened = false;

    function fingersListen() {
        if (fingersListened) return;
        fingersListened = true;
        root.addEventListener('touchstart', onFingersStart, { passive: false });
    }
    //END Zoom

    function onWheel(e) {
        const zoomed = zoomTarget(e);
        if (e.ctrlKey) {
            e.preventDefault();
            if (!zoomed) return;
            pushZoomOver(zoomed);
            const { deltaX, deltaY, deltaMode, clientX, clientY } = e;
            sendToGame(new WheelEvent('wheel', { deltaX, deltaY, deltaMode, clientX, clientY, ctrlKey: true, cancelable: true }));
            return;
        }
        const dragEl = e.target && e.target.closest ? e.target.closest('[data-ui-draggable="1"]') : null;
        if (!dragEl || !root || !root.contains(dragEl)) return;
        // Let scrollable lists/containers inside UI scroll natively.
        let cur = e.target;
        while (cur && cur !== root) {
            const ov = getComputedStyle(cur).overflowY;
            if ((ov === 'auto' || ov === 'scroll') && cur.scrollHeight > cur.clientHeight + 1) return;
            cur = cur.parentElement;
        }
        e.preventDefault();
        const delta = e.deltaY < 0 ? 1.0 : (e.deltaY > 0 ? -1.0 : 0.0);
        if (delta !== 0.0 && zoomed) pushZoomOver(zoomed);
        if (delta !== 0.0) pushFloatEvent(EVENT_WHEEL, dragEl._uiHandle || 0, delta);
    }

    function onPointerLeave() {
        pointerOver = false;
    }

    function pushEventBytes(type, handle, bytes) {
        if (!eventsPointer || (!handle && type !== EVENT_OUTSIDE_CLICK && type !== EVENT_WHEEL && type !== EVENT_HOVER && type !== EVENT_POPUP_CANCEL && type !== EVENT_INSPECT && type !== EVENT_FILES && type !== EVENT_SOURCE)) return;
        const length = bytes ? bytes.length : 0;
        const words = 3 + ((length + 3) >> 2);
        const heap = HEAPU32, base = eventsPointer >> 2;
        const used = heap[base], capacity = heap[base + 1];
        if (used + words > capacity) {
            console.warn('ui_dom: event buffer full; an event was dropped');
            return;
        }
        const at = base + 2 + used;
        heap[at] = type;
        heap[at + 1] = handle;
        heap[at + 2] = length;
        if (bytes) {
            const start = (at + 3) * 4;
            HEAPU8.fill(0, start, start + ((length + 3) & ~3));
            HEAPU8.set(bytes, start);
        }
        heap[base] = used + words;
    }

    // text: a string for TEXT_CHANGED, otherwise undefined.
    function pushEvent(type, handle, text) {
        pushEventBytes(type, handle, text === undefined ? null : encoder.encode(text));
    }

    function pushFloatEvent(type, handle, a, b) {
        const buf = new ArrayBuffer(b === undefined ? 4 : 8);
        const view = new DataView(buf);
        view.setFloat32(0, a, true);
        if (b !== undefined) view.setFloat32(4, b, true);
        pushEventBytes(type, handle, new Uint8Array(buf));
    }

    // What a slider, checkbox (values: [value]) or number (values: [steps, 0]) was changed to, and whether by a finger.
    function pushChange(type, handle, values, isTouch) {
        const view = new DataView(new ArrayBuffer(values.length * 4 + 4));
        values.forEach((value, i) => view.setFloat32(i * 4, value, true));
        view.setUint32(values.length * 4, isTouch ? 1 : 0, true);
        pushEventBytes(type, handle, new Uint8Array(view.buffer));
    }

    function inputOf(e) {
        const el = e.target;
        return el && (el.tagName === 'TEXTAREA' || (el.tagName === 'INPUT' && el.type === 'text')) && el._uiHandle && root.contains(el) ? el : null;
    }

    // Dragging a number sideways changes it, 4 pixels a step; a click without a drag starts typing.
    let numberDrag = null;

    function onNumberMouseDown(e) {
        const el = inputOf(e);
        if (!el || !el._uiNumber || e.button !== 0 || document.activeElement === el) return;
        e.preventDefault();  // no focus yet
        if (root.contains(document.activeElement)) document.activeElement.blur();
        numberDrag = { el, x: e.clientX, steps: 0, moved: false };
        const move = (m) => {
            const dx = m.clientX - numberDrag.x;
            if (Math.abs(dx) > 3) numberDrag.moved = true;
            if (!numberDrag.moved) return;
            const steps = Math.round(dx / 4);
            if (steps !== numberDrag.steps) pushFloatEvent(EVENT_DRAG, el._uiHandle, steps - numberDrag.steps, 0);
            numberDrag.steps = steps;
        };
        const up = () => {
            window.removeEventListener('mousemove', move);
            window.removeEventListener('mouseup', up);
            if (!numberDrag.moved && el.isConnected) { el.focus(); el.select(); }
            numberDrag = null;
        };
        window.addEventListener('mousemove', move);
        window.addEventListener('mouseup', up);
    }

    let numberTouch = null;

    function onNumberTouchMove(e) {
        const el = inputOf(e), touch = e.touches[0];
        if (!el || !el._uiNumber || !touch || document.activeElement === el) return;
        if (!numberTouch || numberTouch.id !== touch.identifier || numberTouch.el !== el) numberTouch = { el, id: touch.identifier, x: touch.clientX };
        const steps = Math.trunc((touch.clientX - numberTouch.x) / 8);
        if (!steps) return;
        numberTouch.x += steps * 8;
        pushChange(EVENT_DRAG, el._uiHandle, [steps, 0], true);
    }

    function onChange(e) {
        const el = e.target;
        if (el && el.tagName === 'INPUT' && el.type === 'checkbox' && el._uiHandle && root.contains(el)) {
            pushFloatEvent(EVENT_VALUE_CHANGED, el._uiHandle, el.checked ? 1.0 : 0.0);
        }
    }

    function onScroll(e) {
        const el = e.target;
        if (el && el._uiHandle && root.contains(el)) {
            el._uiScroll = [el.scrollLeft || 0, el.scrollTop || 0];
            pushFloatEvent(EVENT_SCROLL, el._uiHandle, el._uiScroll[0], el._uiScroll[1]);
        }
    }

    function onInput(e) {
        const target = e.target;
        if (target && target.tagName === 'INPUT' && target.type === 'range' && target._uiHandle && root.contains(target)) {
            pushChange(EVENT_VALUE_CHANGED, target._uiHandle, [parseFloat(target.value) || 0], pressIsTouch);
            return;
        }
        const el = inputOf(e);
        // Mid-composition values are the IME's preview; compositionend sends the result.
        if (el && !e.isComposing && !el._uiComposing) pushEvent(EVENT_TEXT_CHANGED, el._uiHandle, el.value);
    }

    function onCompositionStart(e) {
        const el = inputOf(e);
        if (el) el._uiComposing = true;
    }

    function onCompositionEnd(e) {
        const el = inputOf(e);
        if (!el) return;
        el._uiComposing = false;
        pushEvent(EVENT_TEXT_CHANGED, el._uiHandle, el.value);
        // C takes this value and sends it back (or its own, if it had to cut it to fit).
    }

    function onFocus(e) {
        const win = e.target.closest('[data-ui-window="1"]');
        if (win) pushPressEvent(win, 0, 0, false);
        const el = inputOf(e);
        if (!el) return;
        el._uiValueAtFocus = el.value;
        pushEvent(EVENT_FOCUS, el._uiHandle);
    }

    function onBlur(e) {
        const el = inputOf(e);
        if (el) pushEvent(EVENT_BLUR, el._uiHandle);
    }

    // Arrow keys, Home and End move between the items of an open menu or dropdown.
    let focusBeforePopup = null;

    function onPopupKey(e) {
        const key = KEYS[e.key], target = e.target;
        if (key && target.closest && root.contains(target)) {
            const isUpOrDown = e.key === 'ArrowUp' || e.key === 'ArrowDown';
            const button = target.closest('.ui-button');
            if (button && (!isUpOrDown || !openPopup())) pushKey(button, key);
            // The text field of a dropdown with a filter.
            if (target.tagName === 'INPUT' && target.type === 'text' && isUpOrDown && target.closest('[data-ui-popup="1"]')) {
                e.preventDefault();
                pushKey(target, key);
            }
        }
        const step = { ArrowDown: 1, ArrowUp: -1, Home: 0, End: 0 }[e.key];
        const popup = step === undefined ? null : openPopup();
        if (!popup || (e.target.matches && e.target.matches('input[type="text"],textarea'))) return;
        const items = [...popup.querySelectorAll('button:not([disabled]):not([tabindex="-1"]),input:not([disabled]):not([tabindex="-1"])')];
        if (!items.length) return;
        e.preventDefault();  // no page or list scrolling
        const active = document.activeElement, at = items.indexOf(active);
        if (at < 0 && root.contains(active)) focusBeforePopup = active;
        let next = at + step;
        if (e.key === 'Home' || next >= items.length) next = 0;
        else if (e.key === 'End' || next < 0) next = items.length - 1;
        items[next].focus();
    }

    // The browser drops focus with the closed popup's items: give it back to what opened it.
    function restoreFocus() {
        if (!focusBeforePopup || openPopup()) return;
        if (focusBeforePopup.isConnected && document.activeElement === document.body) focusBeforePopup.focus();
        focusBeforePopup = null;
    }

    function onKeyDown(e) {
        // The engine gets no keys while a UI element has focus, so Escape closes a popup from here.
        if (e.key === 'Escape' && !e.isComposing && root.querySelector('[data-ui-popup="1"]')) {
            pushEvent(EVENT_POPUP_CANCEL, 0);
            return;
        }
        const link = e.key === 'Enter' && e.target.closest ? e.target.closest('.ui-link') : null;
        if (link) {
            pushLink(link);
            return;
        }
        const el = inputOf(e);
        if (!el || e.isComposing || el._uiComposing) return;  // Enter that ends a composition isn't a submit
        if (e.key === 'Enter') {
            if (el.tagName !== 'TEXTAREA' || e.ctrlKey || e.metaKey) pushEvent(EVENT_SUBMIT, el._uiHandle);
        } else if (e.key === 'Escape') {
            if (el._uiNumber && el.value !== el._uiValueAtFocus) {  // what was typed doesn't count
                el.value = el._uiValueAtFocus;
                pushEvent(EVENT_TEXT_CHANGED, el._uiHandle, el.value);
            }
            el.blur();
        } else if (el._uiNumber && (e.key === 'ArrowUp' || e.key === 'ArrowDown')) {
            e.preventDefault();
            pushFloatEvent(EVENT_STEP, el._uiHandle, e.key === 'ArrowUp' ? 1 : -1);
        }
    }

    //START Accessibility
    const announcers = {};
    let linksWanted = false, scrollStopsTimer = 0;

    function setAttribute(el, name, value) {
        if (value === null || value === '') el.removeAttribute(name);
        else if (el.getAttribute(name) !== String(value)) el.setAttribute(name, value);
    }

    function announce(role, text) {
        const line = document.createElement('div');
        line.textContent = text;
        announcers[role].appendChild(line);
        setTimeout(() => line.remove(), 10000);
    }

    function setAria(handle, aria, state, index, count, name) {
        const el = nodes[handle];
        if (!el) return;
        if (aria === ARIA_STATUS || aria === ARIA_ALERT) {
            if (el._uiAnnounced !== name) announce(aria === ARIA_ALERT ? 'alert' : 'status', name);
            el._uiAnnounced = name;
            return;
        }
        const is = (can, on) => (state & can ? String((state & on) !== 0) : null);
        let role = ARIA_ROLES[aria] || '';
        if (aria === ARIA_MENU_ITEM && (state & CAN_CHECK)) role = 'menuitemcheckbox';
        if (!role && name && (el.tagName === 'CANVAS' || el.classList.contains('ui-viewport'))) role = 'img';
        if (el._uiNumber) role = 'spinbutton';
        setAttribute(el, 'role', role);
        setAttribute(el, 'aria-hidden', aria === ARIA_HIDDEN ? 'true' : null);
        setAttribute(el, 'aria-expanded', is(CAN_EXPAND, EXPANDED));
        setAttribute(el, 'aria-selected', is(CAN_SELECT, SELECTED));
        setAttribute(el, 'aria-checked', is(CAN_CHECK, CHECKED));
        setAttribute(el, 'aria-modal', state & MODAL ? 'true' : null);
        setAttribute(el, 'aria-haspopup', state & HAS_MENU ? 'menu' : aria === ARIA_COMBO_BOX ? 'listbox' : null);
        setAttribute(el, 'aria-sort', aria !== ARIA_COLUMN_HEADER ? null : state & SORTED_UP ? 'ascending' : state & SORTED_DOWN ? 'descending' : null);
        setAttribute(el, 'aria-level', aria === ARIA_TREE_ITEM ? index : null);
        setAttribute(el, 'aria-rowindex', aria === ARIA_ROW ? index : null);
        setAttribute(el, 'aria-rowcount', aria === ARIA_GRID ? count : null);
        if (aria === ARIA_PROGRESS) {
            setAttribute(el, 'aria-valuemin', count ? 0 : null);
            setAttribute(el, 'aria-valuemax', count || null);
            setAttribute(el, 'aria-valuenow', count ? index : null);
        }
        el._uiHighlighted = (state & HIGHLIGHTED) !== 0;
        el._uiName = name;
        nameUpdate(el);
        if (aria === ARIA_COMBO_BOX || (state & HIGHLIGHTED)) linksWanted = true;
    }

    // Icons are characters that a reader can't say.
    const ICONS = /[\uE000-\uF8FF]/g;

    function nameUpdate(el) {
        const target = el._uiInput || el;
        let name = (el._uiName || '').replace(ICONS, '').trim();
        if (!name && el.tagName === 'BUTTON') {
            const text = el._uiText ? el._uiText.data : '';
            const spoken = text.replace(ICONS, '').trim();
            if (spoken !== text) name = spoken || el.title;
            else if (!text && !el.children.length) name = el.title;
        }
        if (el.tagName === 'IMG') el.alt = name;  // empty: decoration
        else setAttribute(target, 'aria-label', name);
    }

    // Which list belongs to a dropdown, and which option its text field would choose.
    function linksUpdate() {
        linksWanted = false;
        const idOf = (el) => (el ? el.id || (el.id = 'ui-' + el._uiHandle) : null);
        for (const trigger of root.querySelectorAll('[role="combobox"]')) {
            const list = trigger.parentElement && trigger.parentElement.querySelector('[role="listbox"]');
            setAttribute(trigger, 'aria-controls', idOf(list));
            const filter = list && list.parentElement.querySelector(':scope > input');
            if (!filter) continue;
            setAttribute(filter, 'aria-controls', idOf(list));
            setAttribute(filter, 'aria-activedescendant', idOf([...list.children].find((item) => item._uiHighlighted)));
        }
    }

    // What scrolls and has nothing to focus gets a tab stop, so that the arrow keys can scroll it.
    function scrollStopsUpdate() {
        scrollStopsTimer = 0;
        for (const el of observed) {
            const wanted = navShown(el) && !el.matches('input,textarea,button,canvas') && !hasFocusableInside(el) && (canScroll(el, false) || canScroll(el, true));
            if (wanted === !!el._uiScrollStop) continue;
            if (!wanted && el === document.activeElement) continue;
            el._uiScrollStop = wanted;
            if (wanted) el.tabIndex = 0; else el.removeAttribute('tabindex');
        }
    }

    function hasFocusableInside(el) {
        for (const inner of el.querySelectorAll(FOCUSABLE)) if (!inner._uiScrollStop) return true;
        return false;
    }

    const roundedText = (value) => String(Number(Number(value).toFixed(2)));
    //END Accessibility

    //START Gamepad: moves the page's own focus, by the same rules as ui_core.c does for what the engine draws
    const NAV_SCROLL_STEP = 48, NAV_SCROLL_SPEED = 900;  // pixels; pixels per second
    let navActive = false;
    let navLast = null;          // what had focus when it was last active
    let navTyping = null;        // the text input that was activated: the directional pad moves its caret
    let navRect = null;          // where the focus was last

    function navShown(el) {
        if (!el.getClientRects().length) return false;
        return getComputedStyle(el).visibility !== 'hidden';
    }

    function canScroll(el, sideways) {
        const overflow = getComputedStyle(el)[sideways ? 'overflowX' : 'overflowY'];
        if (overflow !== 'auto' && overflow !== 'scroll') return false;
        return sideways ? el.scrollWidth > el.clientWidth + 1 : el.scrollHeight > el.clientHeight + 1;
    }

    // Scrolls and holds nothing to focus, so it gets focus itself.
    function isScrollTarget(el) {
        return !el.matches('input,textarea') && !hasFocusableInside(el) && (canScroll(el, false) || canScroll(el, true));
    }

    // What focus can't leave: the open menu, or the modal.
    function navScope() {
        const popup = openPopup();
        if (popup) return popup;
        const modals = root.querySelectorAll('[data-ui-modal="1"]');
        return modals.length ? modals[modals.length - 1] : root;
    }

    function navTargets(scope) {
        const targets = [...scope.querySelectorAll(FOCUSABLE)];
        for (const el of observed) {  // everything that scrolls is among them
            if (scope.contains(el) && !el.matches(FOCUSABLE) && isScrollTarget(el)) targets.push(el);
        }
        return targets.filter(navShown);
    }

    function navFocus(el) {
        if (!el) return;
        if (!el.matches(FOCUSABLE)) el.tabIndex = -1;  // or it can't have focus
        el.focus({ preventScroll: true });
        el.scrollIntoView({ block: 'nearest', inline: 'nearest' });
        navRect = el.getBoundingClientRect();
    }

    // What is scrolled away counts as being at the edge of the box it scrolls in, seen from outside of that.
    function navRectOf(el, from) {
        let { left, top, right, bottom } = el.getBoundingClientRect();
        const clamp = (v, min, max) => Math.max(min, Math.min(v, max));
        for (let p = el.parentElement; p && p !== root && !(from && p.contains(from)); p = p.parentElement) {
            if (!canScroll(p, false) && !canScroll(p, true)) continue;
            const r = p.getBoundingClientRect();
            left = clamp(left, r.left, r.right); right = clamp(right, r.left, r.right);
            top = clamp(top, r.top, r.bottom); bottom = clamp(bottom, r.top, r.bottom);
        }
        return { left, top, right, bottom };
    }

    const rangeGap = (a0, a1, b0, b1) => Math.max(0, b0 - a1, a0 - b1);
    const centerDistance = (a0, a1, b0, b1) => Math.abs((a0 + a1) - (b0 + b1)) / 2;
    const SEARCH_NEAR = 0, SEARCH_ANYWHERE = 1, SEARCH_OVERLAP = 2;

    function navPanel(el) {
        while (el.parentElement && el.parentElement !== root) el = el.parentElement;
        return el;
    }

    function navFind(from, targets, sideways, forward, search) {
        const a = from.getBoundingClientRect();
        let best = null, bestScore = Infinity;
        for (const el of targets) {
            if (el === from || el.contains(from)) continue;
            const b = navRectOf(el, from);
            const a0 = sideways ? a.left : a.top, a1 = sideways ? a.right : a.bottom;
            const b0 = sideways ? b.left : b.top, b1 = sideways ? b.right : b.bottom;
            let along;
            if (search === SEARCH_OVERLAP) {
                along = (b0 + b1 - a0 - a1) / 2 * (forward ? 1 : -1);
                if (along <= 0.5) continue;
            } else {
                along = forward ? b0 - a1 : a0 - b1;
                if (along < -1) continue;
            }
            const aside = sideways ? rangeGap(a.top, a.bottom, b.top, b.bottom) : rangeGap(a.left, a.right, b.left, b.right);
            // To the left and right only in the same row, or to another panel.
            if (sideways && aside > 0 && (search === SEARCH_NEAR || navPanel(el) === navPanel(from))) continue;
            if (search === SEARCH_OVERLAP && (rangeGap(a.left, a.right, b.left, b.right) > 0 || rangeGap(a.top, a.bottom, b.top, b.bottom) > 0)) continue;
            const offCenter = sideways ? centerDistance(a.top, a.bottom, b.top, b.bottom) : centerDistance(a.left, a.right, b.left, b.right);
            // Up and down go through every row, also one that is short and to the side of this element.
            const penalty = !sideways && search === SEARCH_NEAR ? Math.min(aside * 2.5, 24) : aside * 2.5;
            const score = Math.max(0, along) + penalty + offCenter * 0.05;
            if (score < bestScore) { bestScore = score; best = el; }
        }
        return best;
    }

    function navMove(from, sideways, forward) {
        const scope = navScope(), targets = navTargets(scope);
        if (!targets.length) return;
        if (!from || !scope.contains(from)) {
            navFocus(forward ? targets[0] : targets[targets.length - 1]);
            return;
        }
        if ((from._uiScrollStop || !from.matches(FOCUSABLE)) && canScroll(from, sideways)) {
            const property = sideways ? 'scrollLeft' : 'scrollTop', before = from[property];
            from[property] += forward ? NAV_SCROLL_STEP : -NAV_SCROLL_STEP;
            if (Math.abs(from[property] - before) > 0.5) return;
        }
        // First in the box it scrolls in, then in the one around that, and so on.
        let next = null;
        for (let p = from.parentElement; p && p !== scope && p !== root && !next; p = p.parentElement) {
            if (p.parentElement !== root && !canScroll(p, false) && !canScroll(p, true)) continue;
            next = navFind(from, targets.filter((el) => p.contains(el)), sideways, forward, SEARCH_NEAR);
        }
        navFocus(next || navFind(from, targets, sideways, forward, SEARCH_ANYWHERE) || navFind(from, targets, sideways, forward, SEARCH_OVERLAP));
    }

    // The nearest one takes over when what had focus is gone: a button whose label changed is another element.
    function navFocusKeep() {
        if (!navActive) return;
        const active = document.activeElement, scope = navScope();
        if (active !== document.body && root.contains(active)) {
            navRect = active.getBoundingClientRect();
            return;
        }
        if (active !== document.body && active !== document.documentElement && active !== Module['canvas']) return;  // the page's own
        const a = navRect || { left: 0, top: 0, right: 0, bottom: 0 };
        let best = null, bestScore = Infinity;
        for (const el of navTargets(scope)) {
            const b = navRectOf(el, null);
            const score = rangeGap(a.left, a.right, b.left, b.right) + rangeGap(a.top, a.bottom, b.top, b.bottom) +
                          (centerDistance(a.left, a.right, b.left, b.right) + centerDistance(a.top, a.bottom, b.top, b.bottom)) * 0.05;
            if (score < bestScore) { bestScore = score; best = el; }
        }
        navFocus(best);
    }

    // For what the key handlers above, or the browser, do already.
    function navKey(el, key) {
        el.dispatchEvent(new KeyboardEvent('keydown', { key, bubbles: true, cancelable: true }));
    }

    function navSlider(el, forward) {
        const min = parseFloat(el.min) || 0, max = parseFloat(el.max) || 0;
        const step = parseFloat(el.step) || (max - min) * 0.05;  // "any": no steps
        el.value = String(Math.max(min, Math.min(max, parseFloat(el.value) + (forward ? step : -step))));
        pressIsTouch = false;
        el.dispatchEvent(new Event('input', { bubbles: true }));
    }

    function navTabs(from, forward) {
        for (let p = from; p && p !== root; p = p.parentElement) {
            const tabs = p.dataset.uiTabs ? p : [...p.children].find((child) => child.dataset.uiTabs);
            if (tabs) {
                pushKey(tabs, forward ? KEY_PAGE_DOWN : KEY_PAGE_UP);
                return;
            }
            if (p.dataset.uiPopup || p.dataset.uiModal) return;
        }
    }

    function navCaret(el, action) {
        const at = el.selectionStart, end = el.value.length;
        const next = action === NAV_LEFT ? at - 1 : action === NAV_RIGHT ? at + 1 : action === NAV_UP ? 0 : end;
        el.setSelectionRange(Math.max(0, Math.min(next, end)), Math.max(0, Math.min(next, end)));
    }

    function navEnd() {
        if (!navActive) return;
        navActive = false;
        navTyping = null;
        root.classList.remove('ui-nav');
        if (root.contains(document.activeElement)) {
            navLast = document.activeElement;
            navLast.blur();
        }
    }

    // Returns false when there was nothing to go back from.
    function nav(action) {
        ensureRoot();
        const from = root.contains(document.activeElement) ? document.activeElement : null;
        const isText = !!from && (from.tagName === 'TEXTAREA' || (from.tagName === 'INPUT' && from.type === 'text'));
        const isSlider = !!from && from.tagName === 'INPUT' && from.type === 'range';
        const sideways = action === NAV_LEFT || action === NAV_RIGHT, forward = action === NAV_DOWN || action === NAV_RIGHT;
        if (navTyping !== from) navTyping = null;
        switch (action) {
            case NAV_BEGIN:
                navActive = true;
                root.classList.add('ui-nav');
                if (!from) navFocus(navLast && navLast.isConnected && navScope().contains(navLast) && navShown(navLast) ? navLast : navTargets(navScope())[0]);
                break;
            case NAV_END:
                navEnd();
                break;
            case NAV_NEXT:
            case NAV_PREV: {
                const targets = navTargets(navScope()), step = action === NAV_NEXT ? 1 : -1, at = targets.indexOf(from);
                if (targets.length) navFocus(targets[at < 0 ? 0 : (at + step + targets.length) % targets.length]);
                break;
            }
            case NAV_UP:
            case NAV_DOWN:
            case NAV_LEFT:
            case NAV_RIGHT: {
                const key = { [NAV_UP]: 'ArrowUp', [NAV_DOWN]: 'ArrowDown', [NAV_LEFT]: 'ArrowLeft', [NAV_RIGHT]: 'ArrowRight' }[action];
                if (navTyping) navCaret(from, action);
                else if (openPopup() && from) navKey(from, key);  // moves between the items, opens and closes submenus
                else if (sideways && isSlider) navSlider(from, forward !== (getComputedStyle(from).direction === 'rtl'));
                else navMove(from, sideways, forward);
                break;
            }
            case NAV_ACTIVATE:
                if (!from) break;
                if (!isText) {
                    if (!isSlider) from.click();
                } else if (openPopup() || navTyping) {
                    navTyping = null;
                    if (openPopup() || from.tagName !== 'TEXTAREA') navKey(from, 'Enter');
                } else {
                    navTyping = from;
                }
                break;
            case NAV_CANCEL:
                if (navTyping) navTyping = null;
                else if (openPopup()) pushEvent(EVENT_POPUP_CANCEL, 0);
                else if (navScope() !== root) pushKey(navScope(), KEY_ESCAPE);  // the modal closes itself
                else {
                    navEnd();
                    return false;
                }
                break;
            case NAV_DECREASE:
            case NAV_INCREASE:
                if (isSlider) navSlider(from, action === NAV_INCREASE);
                else if (isText && from._uiNumber) navKey(from, action === NAV_INCREASE ? 'ArrowUp' : 'ArrowDown');
                else navTabs(from, action === NAV_INCREASE);
                break;
            case NAV_TAB_PREV:
            case NAV_TAB_NEXT:
                navTabs(from, action === NAV_TAB_NEXT);
                break;
            case NAV_MENU:
                if (from) from.dispatchEvent(new MouseEvent('contextmenu', { bubbles: true, cancelable: true }));
                break;
        }
        return true;
    }

    // The stick, times the seconds of the frame. Scrolls the first box around the focus that can.
    function navScroll(x, y) {
        const from = root && root.contains(document.activeElement) ? document.activeElement : null;
        let dx = x * NAV_SCROLL_SPEED, dy = -y * NAV_SCROLL_SPEED;
        for (let p = from; navActive && p && p !== root && (dx || dy); p = p.parentElement) {
            if (dy && canScroll(p, false)) { p.scrollTop += dy; dy = 0; }
            if (dx && canScroll(p, true)) { p.scrollLeft += dx; dx = 0; }
            if (p.dataset.uiPopup) break;
        }
    }
    //END Gamepad

    function pushLink(link) {
        const el = link.closest('.ui-text');
        if (el && root.contains(el)) pushFloatEvent(EVENT_VALUE_CHANGED, el._uiHandle, link._uiLink);
    }

    function onClick(e) {
        if (e.detail > 0) setTimeout(clickFocusEnd, 0);  // a finger's focus comes after it lifted, and a label's after its click
        const link = e.target.closest('.ui-link');
        if (link && !String(getSelection())) {
            pushLink(link);
            return;
        }
        const button = e.target.closest('.ui-button');
        if (button && root.contains(button) && !button.disabled) {
            if (e.detail === 0) pushKey(button, KEY_ENTER);  // from the keyboard
            pushEvent(EVENT_CLICK, button._uiHandle);
        }
    }

    function pushExtraClick(e, kind) {
        const button = e.target.closest('.ui-button');
        if (button && root.contains(button) && !button.disabled) pushEventBytes(EVENT_EXTRA_CLICK, button._uiHandle, new Uint8Array([kind, 0, 0, 0]));
    }

    function onAuxClick(e) {
        if (e.button === 1) pushExtraClick(e, EXTRA_MIDDLE);
        else if (e.button === 2) pushExtraClick(e, EXTRA_RIGHT);
    }

    // Right click, long press, or the Menu key. The browser's own menu stays on text and on elements
    // without a menu, but not on the game.
    function onContextMenu(e) {
        if (e.target.tagName === 'CANVAS' && !root.contains(e.target)) {
            e.preventDefault();
            return;
        }
        for (let el = e.target; el && el !== root; el = el.parentElement) {
            if (!el._uiContextMenu || !root.contains(el)) continue;
            // Chrome vibrates by itself for a long press that is handled here.
            e.preventDefault();
            if ((dragHandle || source) && e.pointerType === 'touch') onPointerUp({ type: 'pointercancel' });  // the menu, not a drag
            let x = e.clientX, y = e.clientY;
            if (!x && !y) {  // from the keyboard, in some browsers
                const r = e.target.getBoundingClientRect();
                x = r.left;
                y = r.bottom;
            }
            pushFloatEvent(EVENT_CONTEXT_MENU, el._uiHandle, x, y);
            return;
        }
        if (source && source.isTouch) e.preventDefault();  // it is being picked up
    }

    function pushPointerEvent(handle, x, y, buttons, phase) {
        const buf = new ArrayBuffer(16);
        const view = new DataView(buf);
        view.setFloat32(0, x, true);
        view.setFloat32(4, y, true);
        view.setUint32(8, buttons, true);
        view.setUint32(12, phase, true);
        pushEventBytes(EVENT_POINTER, handle, new Uint8Array(buf));
    }

    function colorCss(f, idx) {
        const r = Math.round(Math.max(0, Math.min(1, f[idx])) * 255);
        const g = Math.round(Math.max(0, Math.min(1, f[idx + 1])) * 255);
        const b = Math.round(Math.max(0, Math.min(1, f[idx + 2])) * 255);
        const a = Math.max(0, Math.min(1, f[idx + 3]));
        return `rgba(${r},${g},${b},${a.toFixed(3)})`;
    }

    let gradCanvas = null, gradCtx = null, gradImg = null;
    function drawBilinearGradient(ctx, x, y, w, h, f, w0) {
        if (w <= 0 || h <= 0) return;
        const S = 32;
        if (!gradCanvas) {
            gradCanvas = document.createElement('canvas');
            gradCanvas.width = S;
            gradCanvas.height = S;
            gradCtx = gradCanvas.getContext('2d');
            gradImg = gradCtx.createImageData(S, S);
        }
        const d = gradImg.data;
        const tl = w0 + 16, tr = w0 + 20, br = w0 + 24, bl = w0 + 28;
        for (let py = 0; py < S; py++) {
            const v = py / (S - 1), iv = 1 - v;
            for (let px = 0; px < S; px++) {
                const u = px / (S - 1), iu = 1 - u;
                const off = (py * S + px) * 4;
                for (let c = 0; c < 4; c++) {
                    const top = f[tl + c] * iu + f[tr + c] * u;
                    const bot = f[bl + c] * iu + f[br + c] * u;
                    const val = top * iv + bot * v;
                    d[off + c] = Math.round(Math.max(0, Math.min(1, val)) * 255);
                }
            }
        }
        gradCtx.putImageData(gradImg, 0, 0);
        const prevSmooth = ctx.imageSmoothingEnabled;
        ctx.imageSmoothingEnabled = true;
        ctx.drawImage(gradCanvas, x, y, w, h);
        ctx.imageSmoothingEnabled = prevSmooth;
    }

    function replayPaintData(el, cmdBufferU32, cmdCount, textRaw) {
        if (!el || el.tagName !== 'CANVAS') return;
        const rect = el.getBoundingClientRect();
        const dpr = window.devicePixelRatio || 1;
        const cssW = rect.width || parseFloat(el.style.width) || 200;
        const cssH = rect.height || parseFloat(el.style.height) || 150;
        const w = Math.max(1, Math.round(cssW * dpr));
        const h = Math.max(1, Math.round(cssH * dpr));
        if (el.width !== w || el.height !== h) {
            el.width = w;
            el.height = h;
        }
        const ctx = el.getContext('2d');
        if (!ctx) return;
        ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
        ctx.clearRect(0, 0, cssW, cssH);

        const u = cmdBufferU32;
        const f = new Float32Array(u.buffer, u.byteOffset, u.length);
        for (let k = 0; k < cmdCount; k++) {
            const w0 = k * 32;  // 128 bytes = 32 u32 words
            const op = u[w0];
            const tOff = u[w0 + 1], tLen = u[w0 + 2];
            const p0 = f[w0 + 4], p1 = f[w0 + 5], p2 = f[w0 + 6], p3 = f[w0 + 7];
            const p4 = f[w0 + 8], p5 = f[w0 + 9], p6 = f[w0 + 10], p7 = f[w0 + 11];
            const thickness = f[w0 + 12], param = f[w0 + 13];
            const c1 = colorCss(f, w0 + 16);
            ctx.beginPath();
            if (op === 1) {  // RECT
                ctx.fillStyle = c1;
                if (thickness > 0 && ctx.roundRect) ctx.roundRect(p0, p1, p2, p3, thickness);
                else ctx.rect(p0, p1, p2, p3);
                ctx.fill();
            } else if (op === 2) {  // RECT_OUTLINE
                ctx.strokeStyle = c1;
                ctx.lineWidth = thickness || 1;
                if (param > 0 && ctx.roundRect) ctx.roundRect(p0, p1, p2, p3, param);
                else ctx.rect(p0, p1, p2, p3);
                ctx.stroke();
            } else if (op === 3) {  // CIRCLE
                ctx.fillStyle = c1;
                ctx.arc(p0, p1, Math.max(0, p2), 0, Math.PI * 2);
                ctx.fill();
            } else if (op === 4) {  // LINE
                ctx.strokeStyle = c1;
                ctx.lineWidth = thickness || 1;
                ctx.moveTo(p0, p1);
                ctx.lineTo(p2, p3);
                ctx.stroke();
            } else if (op === 5) {  // BEZIER
                ctx.strokeStyle = c1;
                ctx.lineWidth = thickness || 1;
                ctx.moveTo(p0, p1);
                ctx.bezierCurveTo(p2, p3, p4, p5, p6, p7);
                ctx.stroke();
            } else if (op === 6) {  // GRADIENT_RECT (exact 4-corner bilinear interpolation)
                drawBilinearGradient(ctx, p0, p1, p2, p3, f, w0);
            } else if (op === 8) {  // DOTS
                ctx.fillStyle = c1;
                for (let y = p1; p2 > 0 && y - p3 / 2 < p5; y += p2) {
                    for (let x = p0; x - p3 / 2 < p4; x += p2) ctx.rect(x - p3 / 2, y - p3 / 2, p3, p3);
                }
                ctx.fill();
            } else if (op === 7 && textRaw && tLen > 0) {  // TEXT
                ctx.fillStyle = c1;
                ctx.font = `${thickness || 14}px ${getComputedStyle(root).fontFamily}`;
                ctx.textBaseline = 'top';
                ctx.fillText(decoder.decode(textRaw.subarray(tOff, tOff + tLen)), p0, p1);
            }
        }
    }

    function replayPaint(el, cmdWordOffset, cmdCount, textBytes) {
        if (!el || el.tagName !== 'CANVAS') return;
        const cmdWords = cmdCount * 32;
        const cmdCopy = new Uint32Array(HEAPU32.subarray(cmdWordOffset, cmdWordOffset + cmdWords));
        const textStartByte = (cmdWordOffset + cmdWords) * 4;
        const textRaw = textBytes > 0 ? new Uint8Array(HEAPU8.subarray(textStartByte, textStartByte + textBytes)) : null;
        el._uiLastPaint = { cmdCopy, cmdCount, textRaw };
        replayPaintData(el, cmdCopy, cmdCount, textRaw);
    }

    function bindCanvasPointer(el, handle) {
        const send = (e, phase) => {
            const r = el.getBoundingClientRect();
            pushPointerEvent(handle, e.clientX - r.left, e.clientY - r.top, e.buttons || 0, phase);
        };
        el.addEventListener('pointerdown', (e) => { el.setPointerCapture(e.pointerId); send(e, 1); });
        el.addEventListener('pointermove', (e) => { send(e, 0); });
        el.addEventListener('pointerup', (e) => { send(e, 2); });
    }

    let resizeObserver = null;
    function ensureResizeObserver() {
        if (resizeObserver || typeof ResizeObserver === 'undefined') return resizeObserver;
        resizeObserver = new ResizeObserver((entries) => {
            for (const entry of entries) {
                const el = entry.target;
                if (!el || !el._uiHandle) continue;
                pushRect(el);
                if (el._uiLastPaint) {
                    replayPaintData(el, el._uiLastPaint.cmdCopy, el._uiLastPaint.cmdCount, el._uiLastPaint.textRaw);
                }
            }
        });
        return resizeObserver;
    }

    const observed = new Set();

    function pushRect(el) {
        const r = el.getBoundingClientRect();
        const buf = new ArrayBuffer(16);
        const view = new DataView(buf);
        view.setFloat32(0, r.left, true);
        view.setFloat32(4, r.top, true);
        view.setFloat32(8, r.width, true);
        view.setFloat32(12, r.height, true);
        pushEventBytes(EVENT_RECT, el._uiHandle, new Uint8Array(buf));
    }

    // C gets the element's rectangle whenever its size changes.
    function observeRect(el) {
        const observer = el._uiObserved ? null : ensureResizeObserver();
        if (!observer) return;
        observer.observe(el);
        observed.add(el);
        el._uiObserved = true;
    }

    function create(handle, kind) {
        const role = kind & 0xff;
        let el;
        if (role === ROLE_BUTTON) {
            el = document.createElement('button');
            el.type = 'button';
            el.className = 'ui-box ui-button';
        } else if (role === ROLE_TEXT) {
            el = document.createElement('span');
            el.className = 'ui-box ui-text';
        } else if (role === ROLE_CHECKBOX) {
            el = document.createElement('label');
            el.className = 'ui-box ui-checkbox';
            const input = document.createElement('input');
            input.type = 'checkbox';
            input._uiHandle = handle;
            const span = document.createElement('span');
            span.dir = 'auto';
            el.appendChild(input);
            el.appendChild(span);
            el._uiInput = input;
            el._uiLabel = span;
        } else if (role === ROLE_SLIDER) {
            el = document.createElement('input');
            el.type = 'range';
            el.step = 'any';
            el.className = 'ui-box ui-slider';
        } else if (role === ROLE_TEXT_INPUT) {
            el = document.createElement(kind & CREATE_MULTILINE ? 'textarea' : 'input');
            if (!(kind & CREATE_MULTILINE)) el.type = 'text';
            el.className = 'ui-box ui-input ui-scroll';
            if (kind & CREATE_NUMBER) {
                el._uiNumber = true;
                el.classList.add('ui-number');
                el.inputMode = 'decimal';
            }
            el.spellcheck = false;
            el.autocomplete = 'off';
        } else if (role === ROLE_IMAGE) {
            el = document.createElement('img');
            el.className = 'ui-box ui-image';
            el.draggable = false;
        } else if (role === ROLE_CUSTOM) {
            el = document.createElement('canvas');
            el.className = 'ui-box ui-custom';
            el.tabIndex = 0;
            bindCanvasPointer(el, handle);
            const ro = ensureResizeObserver();
            if (ro) ro.observe(el);
        } else if (role === ROLE_VIEWPORT) {
            el = document.createElement('div');
            el.className = 'ui-box ui-viewport';
            const ro = ensureResizeObserver();
            if (ro) ro.observe(el);
        } else {
            el = document.createElement('div');
            el.className = 'ui-box';
        }
        if (role === ROLE_TEXT || role === ROLE_BUTTON || role === ROLE_TEXT_INPUT) el.dir = 'auto';
        el._uiHandle = handle;
        el.dataset.uiId = handle;
        nodes[handle] = el;
    }

    function remove(handle) {
        const el = nodes[handle];
        if (el) {
            if (el === tool) tool = null;
            if (resizeObserver && el._uiObserved) resizeObserver.unobserve(el);
            observed.delete(el);
            if (resizeObserver && el.classList && (el.classList.contains('ui-viewport') || el.classList.contains('ui-custom'))) resizeObserver.unobserve(el);
            el.remove();
        }
        nodes[handle] = undefined;
    }

    // Text lives in the element's first Text node, so children can follow it.
    function firstChildSlot(parent) {
        return parent._uiText ? parent._uiText.nextSibling : parent.firstChild;
    }

    function insert(handle, parentHandle, previousHandle) {
        const el = nodes[handle];
        const parent = parentHandle ? nodes[parentHandle] : root;
        const previous = previousHandle ? nodes[previousHandle] : null;
        if (!el || !parent) return;
        // Already in place: don't touch it, a move would drop focus and selection.
        if (el.parentNode === parent && el.previousSibling === (previous || parent._uiText || null)) return;
        const focused = el.isConnected && el.contains(document.activeElement) ? document.activeElement : null;
        parent.insertBefore(el, previous ? previous.nextSibling : firstChildSlot(parent));
        // A button made of parts, such as a dropdown: they are in the order of the panel, whatever the parts say.
        if (parent.tagName === 'BUTTON' && !parent._uiText) parent.removeAttribute('dir');
        // An element that moves loses its scroll position and the focus.
        if (el._uiPlaced) {
            for (const inner of observed) {
                if (inner._uiScroll && el.contains(inner)) inner.scrollTo({ left: inner._uiScroll[0], top: inner._uiScroll[1], behavior: 'instant' });
            }
            if (focused && document.activeElement !== focused) focused.focus({ preventScroll: true });
        }
        el._uiPlaced = true;
    }

    function setText(handle, text) {
        const el = nodes[handle];
        if (!el) return;
        if (el.tagName === 'TEXTAREA') {
            if (!el._uiComposing && el.value !== text) el.value = text;
            return;
        }
        if (el.tagName === 'INPUT') {
            // Only what the app changed itself; setting the same value would move the caret.
            if (el.type === 'text' && !el._uiComposing && el.value !== text) el.value = text;
            return;
        }
        if (el._uiLabel) {
            if (el._uiLabel.textContent !== text) el._uiLabel.textContent = text;
            return;
        }
        if (el._uiRuns) {  // the runs are for this text: they come next
            el._uiFullText = text;
            return;
        }
        if (!el._uiText) {
            el._uiText = document.createTextNode('');
            el.insertBefore(el._uiText, el.firstChild);
            if (el.tagName === 'BUTTON') el.dir = 'auto';
        }
        if (el._uiText.data !== text) el._uiText.data = text;
        if (el.tagName === 'BUTTON') nameUpdate(el);
    }

    // Rich text: a span for every run. Offsets are UTF-8 bytes.
    function setRuns(handle, runs) {
        const el = nodes[handle];
        if (!el) return;
        const text = el._uiRuns ? el._uiFullText : (el._uiText ? el._uiText.data : '');
        el.textContent = '';
        el._uiText = null;
        el._uiRuns = runs.length ? runs : null;
        el._uiFullText = text;
        if (!runs.length) {
            setText(handle, text);
            return;
        }
        const bytes = encoder.encode(text);
        const slice = (start, end) => decoder.decode(bytes.subarray(start, end));
        let at = 0;
        for (const run of runs) {
            if (run.start > at) el.appendChild(document.createTextNode(slice(at, run.start)));
            const span = document.createElement('span');
            span.style.cssText = run.css;
            span.textContent = slice(run.start, run.end);
            if (run.link) {
                span.className = 'ui-link';
                span.setAttribute('role', 'link');
                span.tabIndex = 0;
                span._uiLink = run.link;
            }
            el.appendChild(span);
            at = run.end;
        }
        if (at < bytes.length) el.appendChild(document.createTextNode(slice(at, bytes.length)));
    }

    function setFlags(handle, flags) {
        const el = nodes[handle];
        if (!el) return;
        if (flags & FLAG_DRAGGABLE) el.dataset.uiDraggable = '1'; else delete el.dataset.uiDraggable;
        if (flags & FLAG_MODAL) el.dataset.uiModal = '1'; else delete el.dataset.uiModal;
        if (flags & FLAG_POPUP) el.dataset.uiPopup = '1'; else delete el.dataset.uiPopup;
        if (flags & FLAG_TABS) el.dataset.uiTabs = '1'; else delete el.dataset.uiTabs;
        if (flags & FLAG_ZOOM) {
            el.dataset.uiZoom = '1';
            fingersListen();
        } else {
            delete el.dataset.uiZoom;
        }
        if (flags & FLAG_SOURCE) {
            el.dataset.uiSource = '1';
            if (!el._uiSourceBound) el.addEventListener('touchmove', onSourceTouchMove, { passive: false });
            el._uiSourceBound = true;
        } else {
            delete el.dataset.uiSource;
        }
        const isFilesOver = (flags & FLAG_FILES_OVER) !== 0;
        el.classList.toggle('ui-files-over', isFilesOver);
        // What is placed in an element that scrolls would scroll with it.
        el.classList.toggle('ui-files-scroll', isFilesOver && /auto|scroll/.test(el.style.overflowX + el.style.overflowY));
        if (flags & FLAG_WINDOW) {
            el.dataset.uiWindow = '1';
            observeRect(el);  // resizing starts from its size
        }
        if (flags & FLAG_TOOL) {
            tool = el;
            observeRect(el);  // the same
        }
        el._uiContextMenu = (flags & FLAG_CONTEXT_MENU) !== 0;
        setAnchor(el, (flags >>> ANCHOR_SHIFT) & 3, (flags >>> FLOAT_X_SHIFT) & 7, (flags >>> FLOAT_Y_SHIFT) & 7);
        const target = el._uiInput || el;
        if (target.tagName === 'BUTTON' || target.tagName === 'INPUT' || target.tagName === 'TEXTAREA') {
            if (target.tagName !== 'BUTTON') target.readOnly = (flags & FLAG_READ_ONLY) !== 0;
            target.disabled = (flags & FLAG_DISABLED) !== 0;
            if (flags & FLAG_FOCUSABLE) target.removeAttribute('tabindex'); else target.tabIndex = -1;
        } else if (flags & FLAG_FOCUSABLE) {
            target.tabIndex = 0;
        } else {
            target.removeAttribute('tabindex');
            el._uiScrollStop = false;
        }
    }

    // A theme for one element and what is in it. No text: like around it again.
    function setTheme(handle, cssText) {
        const el = nodes[handle];
        if (!el) return;
        for (const name of (el._uiTheme || '').match(/--[\w-]+(?=:)/g) || []) el.style.removeProperty(name);
        el._uiTheme = cssText;
        el.classList.toggle('ui-theme', !!cssText);
        setThemeVars(el, cssText);
    }

    function setThemeVars(el, cssText) {
        if (!el || !cssText) return;
        const parts = cssText.split(';');
        for (let p = 0; p < parts.length; p++) {
            const colon = parts[p].indexOf(':');
            if (colon > 0) {
                const name = parts[p].slice(0, colon).trim();
                const value = parts[p].slice(colon + 1).trim();
                if (name.startsWith('--')) el.style.setProperty(name, value);
            }
        }
    }

    // Files of the program are in its own file system, which the page can't load from.
    const imageUrls = new Map();

    function imageUrl(source) {
        if (typeof FS === 'undefined' || /^(\w+:|\/\/)/.test(source)) return source;
        if (imageUrls.has(source)) return imageUrls.get(source);
        let url = source;
        try {
            const type = /\.jpe?g$/i.test(source) ? 'image/jpeg' : /\.webp$/i.test(source) ? 'image/webp' : 'image/png';
            url = URL.createObjectURL(new Blob([FS.readFile(source)], { type }));
        } catch (error) {}  // not one of them: next to the page, then
        imageUrls.set(source, url);
        return url;
    }

    function readString(byteOffset, length) {
        return length ? decoder.decode(HEAPU8.slice(byteOffset, byteOffset + length)) : '';
    }

    function flush(pointer, size) {
        ensureRoot();
        flushCount++;
        let focusNext = null;
        const words = HEAPU32;
        let i = pointer >> 2;
        const end = (pointer + size) >> 2;
        while (i < end) {
            const op = words[i], handle = words[i + 1];
            switch (op) {
                case OP_CREATE: create(handle, words[i + 2]); i += 3; break;
                case OP_REMOVE: remove(handle); i += 2; break;
                case OP_INSERT: insert(handle, words[i + 2], words[i + 3]); i += 4; break;
                case OP_SET_TEXT:
                case OP_SET_STYLE:
                case OP_SET_THEME:
                case OP_SET_TOOLTIP:
                case OP_SET_IMAGE: {
                    const length = words[i + 2];
                    const text = readString((i + 3) * 4, length);
                    if (op === OP_SET_TEXT) setText(handle, text);
                    else if (op === OP_SET_THEME) { if (handle) setTheme(handle, text); else setThemeVars(root, text); }
                    else if (op === OP_SET_TOOLTIP) {
                        const el = nodes[handle];
                        if (el) {
                            if (text) el.title = text; else el.removeAttribute('title');
                            nameUpdate(el);
                        }
                    } else if (op === OP_SET_IMAGE) {
                        const el = nodes[handle];
                        if (el) {
                            if (text) el.src = imageUrl(text); else el.removeAttribute('src');
                        }
                    } else if (nodes[handle]) {
                        const el = nodes[handle];
                        el.style.cssText = text + (el._uiTheme || '');
                        el._uiOffset = [parseFloat(el.style.left) || 0, parseFloat(el.style.top) || 0];
                        if (text.includes('overflow')) observeRect(el);
                    }
                    i += 3 + ((length + 3) >> 2);
                    break;
                }
                case OP_SET_ARIA: {
                    const length = words[i + 6];
                    setAria(handle, words[i + 2], words[i + 3], words[i + 4], words[i + 5], readString((i + 7) * 4, length));
                    i += 7 + ((length + 3) >> 2);
                    break;
                }
                case OP_FOCUS: focusNext = nodes[handle]; i += 2; break;
                case OP_INSPECT: inspectSet(handle, words[i + 2]); i += 3; break;
                case OP_SET_FLAGS: setFlags(handle, words[i + 2]); i += 3; break;
                case OP_SET_CHECKED: {
                    const el = nodes[handle];
                    if (el && el._uiInput) el._uiInput.checked = words[i + 2] !== 0;
                    i += 3;
                    break;
                }
                case OP_SET_RANGE: {
                    const el = nodes[handle];
                    if (el && el.tagName === 'INPUT' && el.type === 'range') {
                        const f = HEAPF32;
                        const val = f[i + 2], min = f[i + 3], max = f[i + 4], step = f[i + 5];
                        el.min = String(min);
                        el.max = String(max);
                        el.step = step > 0 ? String(step) : 'any';
                        if (Math.abs((parseFloat(el.value) || 0) - val) > 1e-4) el.value = String(+val.toFixed(4));  // a 32-bit 0.35 would be read as 0.349999994
                        setAttribute(el, 'aria-valuetext', roundedText(val));
                    } else if (el && el._uiNumber) {
                        const f = HEAPF32, min = f[i + 3], max = f[i + 4], isLimited = max > min && max < 2147483000;
                        setAttribute(el, 'aria-valuenow', roundedText(f[i + 2]));
                        setAttribute(el, 'aria-valuemin', isLimited ? min : null);
                        setAttribute(el, 'aria-valuemax', isLimited ? max : null);
                    }
                    i += 6;
                    break;
                }
                case OP_SET_SCROLL: {
                    const el = nodes[handle];
                    if (el) {
                        const f = HEAPF32;
                        el.scrollLeft = f[i + 2];
                        el.scrollTop = f[i + 3];
                    }
                    i += 4;
                    break;
                }
                case OP_SET_RUNS: {
                    const count = words[i + 2], runs = [];
                    i += 3;
                    for (let k = 0; k < count; k++) {
                        const length = words[i + 3];
                        runs.push({ start: words[i], end: words[i + 1], link: words[i + 2], css: readString((i + 4) * 4, length) });
                        i += 4 + ((length + 3) >> 2);
                    }
                    setRuns(handle, runs);
                    break;
                }
                case OP_SET_PAINT: {
                    const cmdCount = words[i + 2], textBytes = words[i + 3];
                    const cmdWords = cmdCount * 32;
                    const textWords = (textBytes + 3) >> 2;
                    replayPaint(nodes[handle], i + 4, cmdCount, textBytes);
                    i += 4 + cmdWords + textWords;
                    break;
                }
                default:
                    console.error('ui_dom: unknown command ' + op + '; the rest of this flush is skipped');
                    return;
            }
        }
        placePopups();
        if (linksWanted) linksUpdate();
        if (!scrollStopsTimer) scrollStopsTimer = setTimeout(scrollStopsUpdate, 200);
        if (focusNext) {  // now that its popup is shown
            const active = document.activeElement;
            if (openPopup() && !focusBeforePopup && root.contains(active)) focusBeforePopup = active;
            focusNext.focus();
        }
        restoreFocus();
        navFocusKeep();
    }

    const api = {
        init(pointer) { eventsPointer = pointer; ensureRoot(); },
        flush,
        // The font of ui_icons.h, as the bytes of its file. Used for those characters only.
        iconFont(pointer, size) {
            const face = new FontFace('ui-icons', HEAPU8.slice(pointer, pointer + size), { unicodeRange: 'U+E000-F8FF' });
            document.fonts.add(face);
            face.load().catch((error) => console.warn('ui_dom: the icon font could not be read: ' + error));
        },
        // Keyboard focus is on a UI element: the engine should leave keys to the browser.
        hasFocus() { return !!root && root.contains(document.activeElement); },
        wantsPointer() { return pointerOver; },
        nav,
        navScroll,
        // Something in the UI can take focus, so Tab should move it.
        hasFocusable() {
            return !!root && root.querySelector(FOCUSABLE) !== null;
        },
        stats() { return { flushes: flushCount, elements: nodes.filter(Boolean).length }; },
    };
    // For the browser console and tests: YwmaaUiDom.stats().
    if (typeof window !== 'undefined' && typeof document !== 'undefined') window.YwmaaUiDom = api;
    return api;
})();
