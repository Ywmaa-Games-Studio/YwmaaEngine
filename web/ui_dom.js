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
          OP_SET_CHECKED = 8, OP_SET_RANGE = 9, OP_SET_SCROLL = 10, OP_SET_TOOLTIP = 11, OP_SET_IMAGE = 12, OP_SET_PAINT = 13, OP_SET_RUNS = 14, OP_FOCUS = 15;
    // UI_HTML_CREATE_* bits, next to the role
    const CREATE_MULTILINE = 0x100, CREATE_NUMBER = 0x200;
    // E_UI_HTML_EVENT
    const EVENT_CLICK = 1, EVENT_TEXT_CHANGED = 2, EVENT_FOCUS = 3, EVENT_BLUR = 4, EVENT_SUBMIT = 5,
          EVENT_VALUE_CHANGED = 6, EVENT_SCROLL = 7, EVENT_OUTSIDE_CLICK = 8, EVENT_DRAG = 9, EVENT_POINTER = 10, EVENT_RECT = 11, EVENT_WHEEL = 12,
          EVENT_EXTRA_CLICK = 13, EVENT_CONTEXT_MENU = 14, EVENT_STEP = 15, EVENT_PRESS = 16, EVENT_HOVER = 17, EVENT_KEY = 18,
          EVENT_POPUP_CANCEL = 19, EVENT_RELEASE = 20;
    // E_UI_KEY
    const KEYS = { ArrowLeft: 1, ArrowRight: 2, ArrowUp: 3, ArrowDown: 4 }, KEY_ENTER = 9;
    // E_UI_EXTRA_CLICK
    const EXTRA_RIGHT = 0, EXTRA_MIDDLE = 1, EXTRA_DOUBLE = 2;
    // E_UI_BOX_FLAGS
    const FLAG_FOCUSABLE = 0x02, FLAG_DISABLED = 0x40, FLAG_DRAGGABLE = 0x80, FLAG_MODAL = 0x100, FLAG_POPUP = 0x200, FLAG_CONTEXT_MENU = 0x800, FLAG_READ_ONLY = 0x2000, FLAG_WINDOW = 0x8000;
    // E_UI_FLOAT_ANCHOR, in the flags from this bit up (UI_HTML_FLAGS_ANCHOR_SHIFT)
    const ANCHOR_SHIFT = 16, ANCHOR_BELOW = 1, ANCHOR_WINDOW = 2, ANCHOR_BESIDE = 3;
    // E_UI_ROLE
    const ROLE_TEXT = 1, ROLE_BUTTON = 2, ROLE_CHECKBOX = 3, ROLE_SLIDER = 4, ROLE_TEXT_INPUT = 5, ROLE_IMAGE = 6, ROLE_CUSTOM = 7, ROLE_VIEWPORT = 8;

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
.ui-text { user-select: text; -webkit-user-select: text; unicode-bidi: plaintext; }
.ui-button { cursor: pointer; user-select: none; -webkit-user-select: none; unicode-bidi: plaintext; text-align: start; transition: background-color 120ms ease, border-color 120ms ease, filter 120ms ease, opacity 120ms ease; }
.ui-button .ui-text { user-select: none; -webkit-user-select: none; pointer-events: none; }
.ui-button:hover { filter: brightness(1.25); }
.ui-button:active { filter: brightness(0.85); }
.ui-button:disabled { opacity: 0.5; cursor: default; filter: none; }
.ui-box:focus-visible { outline: 2px solid var(--ui-focus-ring); outline-offset: 2px; }
.ui-input { cursor: text; user-select: text; -webkit-user-select: text; line-height: 1.5; transition: border-color 120ms ease, background-color 120ms ease; }
.ui-input:focus-visible { outline: none; }
.ui-link { cursor: pointer; }
.ui-link:focus-visible { outline: 2px solid var(--ui-focus-ring); }
.ui-number:not(:focus) { cursor: ew-resize; touch-action: pan-y; }
.ui-checkbox { display: flex; flex-direction: row; align-items: center; gap: 8px; cursor: pointer; user-select: none; -webkit-user-select: none; }
.ui-checkbox input[type="checkbox"] { all: revert; margin: 0; width: 16px; height: 16px; accent-color: var(--ui-accent); cursor: pointer; }
.ui-slider { all: revert; margin: 0; accent-color: var(--ui-accent); cursor: pointer; height: 22px; }
.ui-box::-webkit-scrollbar { width: 8px; height: 8px; }
.ui-box::-webkit-scrollbar-corner { background: transparent; }
.ui-box::-webkit-scrollbar-track { background: var(--ui-scrollbar-track, rgba(255,255,255,0.05)); border-radius: 4px; }
.ui-box::-webkit-scrollbar-thumb { background: var(--ui-scrollbar-thumb, rgba(255,255,255,0.25)); border-radius: 4px; }
.ui-image { object-fit: contain; user-select: none; -webkit-user-drag: none; }
.ui-custom { display: block; cursor: crosshair; touch-action: none; }
.ui-viewport { background: transparent; pointer-events: none; }
`;

    function ensureRoot() {
        if (root) return root;
        const style = document.createElement('style');
        style.textContent = css;
        document.head.appendChild(style);
        root = document.createElement('div');
        root.id = 'ui-root';
        document.body.appendChild(root);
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
        document.addEventListener('keydown', onPopupKey);
        document.addEventListener('pointermove', onPointerTrack, { passive: true });
        document.addEventListener('pointerdown', onPointerDown, { passive: true });
        document.addEventListener('pointerup', onPointerUp, { passive: true });
        document.addEventListener('pointercancel', onPointerUp, { passive: true });
        document.addEventListener('pointerleave', onPointerLeave, { passive: true });
        root.addEventListener('scroll', placePopups, { capture: true, passive: true });
        window.addEventListener('blur', onPointerUp);
        window.addEventListener('resize', placePopups, { passive: true });
        return root;
    }

    let dragHandle = 0, dragLastX = 0, dragLastY = 0;

    function onPointerTrack(e) {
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
        const button = placed.size && e.pointerType !== 'touch' && e.target.closest ? e.target.closest('.ui-button') : null;
        const handle = button && root.contains(button) ? button._uiHandle : 0;
        if (handle === hoverHandle) return;
        hoverHandle = handle;
        pushEvent(EVENT_HOVER, handle);
    }

    function pushKey(el, key) {
        pushEventBytes(EVENT_KEY, el._uiHandle, new Uint8Array([key, 0, 0, 0]));
    }

    function onPointerDown(e) {
        pointerOver = !!root && e.target !== root && root.contains(e.target);
        focusBeforePopup = null;
        // A press on the game gives it the keyboard back. The canvas cancels mousedown, so the browser
        // doesn't take focus from the UI element itself.
        if (root && !pointerOver && root.contains(document.activeElement)) document.activeElement.blur();
        const dragEl = e.target && e.target.closest ? e.target.closest('[data-ui-draggable="1"]') : null;
        const pressedButton = dragEl ? e.target.closest('.ui-button') : null;
        if (dragEl && root && root.contains(dragEl) && (!pressedButton || pressedButton === dragEl)) {
            // Where things are is only reported when their size changes, and a drag may be over any of them.
            for (const el of observed) pushRect(el);
            dragHandle = dragEl._uiHandle || 0;
            dragLastX = e.clientX;
            dragLastY = e.clientY;
        }
        pushPress(e.target, e.clientX, e.clientY);
        // Dismiss open popups/dropdowns when clicking outside explicit [data-ui-popup] elements.
        if (root && root.querySelector('[data-ui-popup="1"]')) {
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
    function pushPress(target, x, y) {
        const el = target && target.closest && root ? target.closest('[data-ui-draggable="1"],[data-ui-window="1"]') : null;
        if (el && root.contains(el)) pushFloatEvent(EVENT_PRESS, el._uiHandle, x, y);
    }

    // Popups anchored to their parent or the window. They go in the browser's top layer, which no
    // ancestor clips and no panel covers, and are placed like float_position in ui_layout.c.
    const placed = new Set();

    function setAnchor(el, anchor) {
        el._uiAnchor = anchor;
        if (anchor) {
            placed.add(el);
            if (el.showPopover) el.setAttribute('popover', 'manual');
        } else if (placed.delete(el)) {
            el.removeAttribute('popover');
        }
    }

    function placePopups() {
        for (const el of placed) {
            const parent = el.parentElement;
            if (!el.isConnected || !parent) {
                placed.delete(el);
                continue;
            }
            if (el.showPopover && !el.matches(':popover-open')) el.showPopover();
            // As wide as the button it belongs to, at least. C doesn't know that width.
            if (el._uiAnchor === ANCHOR_BELOW) el.style.minWidth = Math.min(parent.offsetWidth, innerWidth) + 'px';
            const w = el.offsetWidth, h = el.offsetHeight;
            const offset = el._uiOffset || [0, 0];
            let x = offset[0], y = offset[1];
            if (el._uiAnchor === ANCHOR_BELOW) {
                const r = parent.getBoundingClientRect();
                x = getComputedStyle(parent).direction === 'rtl' ? r.right - w - offset[0] : r.left + offset[0];
                y = r.bottom + offset[1];
                const above = r.top - offset[1] - h;
                if (y + h > innerHeight && above >= 0) y = above;
            }
            if (el._uiAnchor === ANCHOR_BESIDE) {
                const r = parent.getBoundingClientRect();
                const right = r.right + offset[0], left = r.left - offset[0] - w;
                const fitsRight = right + w <= innerWidth, fitsLeft = left >= 0;
                const rtl = getComputedStyle(parent).direction === 'rtl';
                x = rtl ? (fitsLeft || !fitsRight ? left : right) : (fitsRight || !fitsLeft ? right : left);
                y = r.top + offset[1];
            }
            el.style.left = Math.max(0, Math.min(x, innerWidth - w)) + 'px';
            el.style.top = Math.max(0, Math.min(y, innerHeight - h)) + 'px';
        }
    }

    function onPointerUp(e) {
        // Also when the window loses focus: then what was dragged stays where it was.
        if (dragHandle) pushEventBytes(EVENT_RELEASE, dragHandle, new Uint8Array([e.type === 'pointerup' ? 0 : 1, 0, 0, 0]));
        dragHandle = 0;
    }

    function onWheel(e) {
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
        if (delta !== 0.0) pushFloatEvent(EVENT_WHEEL, dragEl._uiHandle || 0, delta);
    }

    function onPointerLeave() {
        pointerOver = false;
    }

    function pushEventBytes(type, handle, bytes) {
        if (!eventsPointer || (!handle && type !== EVENT_OUTSIDE_CLICK && type !== EVENT_WHEEL && type !== EVENT_HOVER && type !== EVENT_POPUP_CANCEL)) return;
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
        pushFloatEvent(EVENT_DRAG, el._uiHandle, steps, 0);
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
            pushFloatEvent(EVENT_VALUE_CHANGED, target._uiHandle, parseFloat(target.value) || 0);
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
        if (win) pushFloatEvent(EVENT_PRESS, win._uiHandle, 0, 0);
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
            if (button && (!isUpOrDown || !placed.size)) pushKey(button, key);
            // The text field of a dropdown with a filter.
            if (target.tagName === 'INPUT' && target.type === 'text' && isUpOrDown && target.closest('[data-ui-popup="1"]')) {
                e.preventDefault();
                pushKey(target, key);
            }
        }
        const step = { ArrowDown: 1, ArrowUp: -1, Home: 0, End: 0 }[e.key];
        if (step === undefined || !placed.size || (e.target.matches && e.target.matches('input[type="text"],textarea'))) return;
        const popup = [...placed].pop();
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
        if (!focusBeforePopup || placed.size) return;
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

    function pushLink(link) {
        const el = link.closest('.ui-text');
        if (el && root.contains(el)) pushFloatEvent(EVENT_VALUE_CHANGED, el._uiHandle, link._uiLink);
    }

    function onClick(e) {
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
            e.preventDefault();
            let x = e.clientX, y = e.clientY;
            if (!x && !y) {  // from the keyboard, in some browsers
                const r = e.target.getBoundingClientRect();
                x = r.left;
                y = r.bottom;
            }
            pushFloatEvent(EVENT_CONTEXT_MENU, el._uiHandle, x, y);
            return;
        }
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
        }
        if (el._uiText.data !== text) el._uiText.data = text;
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
        if (flags & FLAG_WINDOW) {
            el.dataset.uiWindow = '1';
            observeRect(el);  // resizing starts from its size
        }
        el._uiContextMenu = (flags & FLAG_CONTEXT_MENU) !== 0;
        setAnchor(el, flags >>> ANCHOR_SHIFT);
        const target = el._uiInput || el;
        if (target.tagName === 'BUTTON' || target.tagName === 'INPUT' || target.tagName === 'TEXTAREA') {
            if (target.tagName !== 'BUTTON') target.readOnly = (flags & FLAG_READ_ONLY) !== 0;
            target.disabled = (flags & FLAG_DISABLED) !== 0;
            if (flags & FLAG_FOCUSABLE) target.removeAttribute('tabindex'); else target.tabIndex = -1;
        } else if (flags & FLAG_FOCUSABLE) {
            target.tabIndex = 0;
        } else {
            target.removeAttribute('tabindex');
        }
    }

    function setThemeVars(cssText) {
        if (!root || !cssText) return;
        const parts = cssText.split(';');
        for (let p = 0; p < parts.length; p++) {
            const colon = parts[p].indexOf(':');
            if (colon > 0) {
                const name = parts[p].slice(0, colon).trim();
                const value = parts[p].slice(colon + 1).trim();
                if (name.startsWith('--')) root.style.setProperty(name, value);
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
                    else if (op === OP_SET_THEME) setThemeVars(text);
                    else if (op === OP_SET_TOOLTIP) {
                        const el = nodes[handle];
                        if (el) {
                            if (text) el.title = text; else el.removeAttribute('title');
                        }
                    } else if (op === OP_SET_IMAGE) {
                        const el = nodes[handle];
                        if (el) {
                            if (text) el.src = imageUrl(text); else el.removeAttribute('src');
                        }
                    } else if (nodes[handle]) {
                        const el = nodes[handle];
                        el.style.cssText = text;
                        el._uiOffset = [parseFloat(el.style.left) || 0, parseFloat(el.style.top) || 0];
                        if (text.includes('overflow')) observeRect(el);
                    }
                    i += 3 + ((length + 3) >> 2);
                    break;
                }
                case OP_FOCUS: focusNext = nodes[handle]; i += 2; break;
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
                        const val = f[i + 2], min = f[i + 3], max = f[i + 4];
                        el.min = String(min);
                        el.max = String(max);
                        if (Math.abs((parseFloat(el.value) || 0) - val) > 1e-4) el.value = String(val);
                    }
                    i += 5;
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
        if (focusNext) {  // now that its popup is shown
            const active = document.activeElement;
            if (placed.size && !focusBeforePopup && root.contains(active)) focusBeforePopup = active;
            focusNext.focus();
        }
        restoreFocus();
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
        // Something in the UI can take focus, so Tab should move it.
        hasFocusable() {
            return !!root && root.querySelector('button:not([disabled]):not([tabindex="-1"]),input:not([disabled]):not([tabindex="-1"]),textarea:not([disabled]):not([tabindex="-1"]),[tabindex]:not([tabindex="-1"])') !== null;
        },
        stats() { return { flushes: flushCount, elements: nodes.filter(Boolean).length }; },
    };
    // For the browser console and tests: YwmaaUiDom.stats().
    if (typeof window !== 'undefined' && typeof document !== 'undefined') window.YwmaaUiDom = api;
    return api;
})();
