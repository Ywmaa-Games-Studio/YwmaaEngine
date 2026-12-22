// UI DOM backend (UISystem.md, section 6), included with emcc --pre-js so it runs inside the
// module and can read the WASM heap.
//
// C -> JS: ui_html.c writes every change of a frame to one command buffer, and flush() applies it
// in one pass. An idle panel produces no buffer, so flush() is not called at all.
// JS -> C: DOM events are written straight into a buffer C owns ({count, capacity, then
// {type, handle} records}); C reads and clears it at the start of each frame.
//
// Rules from the design: text goes through textContent/Text nodes, never innerHTML; a focused
// element is never moved; the heap views are looked up on every call, because memory can grow;
// strings are copied out of the shared heap before decoding (TextDecoder can't read a
// SharedArrayBuffer).
Module['uiDom'] = (function () {
    'use strict';

    // E_UI_HTML_OP
    const OP_CREATE = 1, OP_REMOVE = 2, OP_INSERT = 3, OP_SET_TEXT = 4, OP_SET_STYLE = 5, OP_SET_FLAGS = 6;
    // E_UI_HTML_EVENT
    const EVENT_CLICK = 1;
    // E_UI_BOX_FLAGS
    const FLAG_FOCUSABLE = 0x02, FLAG_DISABLED = 0x40;
    // E_UI_ROLE
    const ROLE_TEXT = 1, ROLE_BUTTON = 2;

    const nodes = [];  // handle -> element
    const decoder = new TextDecoder();
    let root = null;
    let eventsPointer = 0;
    let flushCount = 0;

    const css = `
#ui-root {
    --ui-font: system-ui, "Noto Sans", "Noto Sans Arabic", "Segoe UI", sans-serif;
    position: fixed; inset: 0; display: flex; flex-direction: column; align-items: flex-start;
    pointer-events: none; font-family: var(--ui-font); font-size: 16px; line-height: 1.5;
    color: #ebedf2;
}
#ui-root > * { pointer-events: auto; }
.ui-box { all: unset; box-sizing: border-box; position: relative; display: flex; flex-direction: column; font: inherit; color: inherit; }
.ui-text { user-select: text; -webkit-user-select: text; unicode-bidi: plaintext; }
.ui-button { cursor: pointer; user-select: none; -webkit-user-select: none; unicode-bidi: plaintext; text-align: start; }
.ui-button:hover { filter: brightness(1.25); }
.ui-button:active { filter: brightness(0.85); }
.ui-button:disabled { opacity: 0.5; cursor: default; filter: none; }
.ui-box:focus-visible { outline: 2px solid #6ea8fe; outline-offset: 2px; }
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
        return root;
    }

    function pushEvent(type, handle) {
        if (!eventsPointer) return;
        const heap = HEAPU32, base = eventsPointer >> 2;
        const count = heap[base], capacity = heap[base + 1];
        if (count >= capacity) return;  // C drops nothing it saw; this click is lost
        heap[base + 2 + count * 2] = type;
        heap[base + 3 + count * 2] = handle;
        heap[base] = count + 1;
    }

    function onClick(e) {
        const button = e.target.closest('.ui-button');
        if (button && root.contains(button) && !button.disabled) pushEvent(EVENT_CLICK, button._uiHandle);
    }

    function create(handle, role) {
        let el;
        if (role === ROLE_BUTTON) {
            el = document.createElement('button');
            el.type = 'button';
            el.className = 'ui-box ui-button';
        } else if (role === ROLE_TEXT) {
            el = document.createElement('span');
            el.className = 'ui-box ui-text';
        } else {
            el = document.createElement('div');
            el.className = 'ui-box';
        }
        if (role === ROLE_TEXT || role === ROLE_BUTTON) el.dir = 'auto';
        el._uiHandle = handle;
        el.dataset.uiId = handle;
        nodes[handle] = el;
    }

    function remove(handle) {
        const el = nodes[handle];
        if (el) el.remove();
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
        parent.insertBefore(el, previous ? previous.nextSibling : firstChildSlot(parent));
    }

    function setText(handle, text) {
        const el = nodes[handle];
        if (!el) return;
        if (!el._uiText) {
            el._uiText = document.createTextNode('');
            el.insertBefore(el._uiText, el.firstChild);
        }
        if (el._uiText.data !== text) el._uiText.data = text;
    }

    function setFlags(handle, flags) {
        const el = nodes[handle];
        if (!el) return;
        if (el.tagName === 'BUTTON') {
            el.disabled = (flags & FLAG_DISABLED) !== 0;
            if (flags & FLAG_FOCUSABLE) el.removeAttribute('tabindex'); else el.tabIndex = -1;
        } else if (flags & FLAG_FOCUSABLE) {
            el.tabIndex = 0;
        } else {
            el.removeAttribute('tabindex');
        }
    }

    function readString(byteOffset, length) {
        return length ? decoder.decode(HEAPU8.slice(byteOffset, byteOffset + length)) : '';
    }

    function flush(pointer, size) {
        ensureRoot();
        flushCount++;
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
                case OP_SET_STYLE: {
                    const length = words[i + 2];
                    const text = readString((i + 3) * 4, length);
                    if (op === OP_SET_TEXT) setText(handle, text);
                    else if (nodes[handle]) nodes[handle].style.cssText = text;
                    i += 3 + ((length + 3) >> 2);
                    break;
                }
                case OP_SET_FLAGS: setFlags(handle, words[i + 2]); i += 3; break;
                default:
                    console.error('ui_dom: unknown command ' + op + '; the rest of this flush is skipped');
                    return;
            }
        }
    }

    const api = {
        init(pointer) { eventsPointer = pointer; ensureRoot(); },
        flush,
        // Keyboard focus is on a UI element: the engine should leave keys to the browser.
        hasFocus() { return !!root && root.contains(document.activeElement); },
        // Something in the UI can take focus, so Tab should move it.
        hasFocusable() {
            return !!root && root.querySelector('button:not([disabled]):not([tabindex="-1"]),[tabindex]:not([tabindex="-1"])') !== null;
        },
        stats() { return { flushes: flushCount, elements: nodes.filter(Boolean).length }; },
    };
    // For the browser console and tests: YwmaaUiDom.stats().
    if (typeof window !== 'undefined' && typeof document !== 'undefined') window.YwmaaUiDom = api;
    return api;
})();
