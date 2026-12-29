// Browser WebSocket API bridge for engine/src/net/net_ws.c.
// Included via emcc --pre-js ONLY when -Dnet=true.
//
// Rules:
// - Re-read HEAPU8 / HEAPU32 on every call (ALLOW_MEMORY_GROWTH=1).
// - Always copy out of SharedArrayBuffer via HEAPU8.slice() before ws.send() (USE_PTHREADS=1).
Module['netWs'] = (function () {
    'use strict';

    const decoder = new TextDecoder();
    const encoder = new TextEncoder();
    const conns = new Map();
    let nextId = 1;

    // Matching NET_WS_STATE and NET_WS_MSG_TYPE in engine/src/net/net_ws.h
    const STATE_CLOSED = 0;
    const STATE_CONNECTING = 1;
    const STATE_OPEN = 2;
    const STATE_CLOSING = 3;

    const MSG_TEXT = 1;
    const MSG_BINARY = 2;

    const MAX_QUEUE_LEN = 256;

    function connect(urlPtr, urlLen, protoPtr, protoLen, maxMsgBytes) {
        const url = decoder.decode(HEAPU8.slice(urlPtr, urlPtr + urlLen));
        const proto = (protoPtr && protoLen > 0) ? decoder.decode(HEAPU8.slice(protoPtr, protoPtr + protoLen)) : '';
        const cap = maxMsgBytes > 0 ? maxMsgBytes : (4 * 1024 * 1024);

        let ws;
        try {
            ws = proto ? new WebSocket(url, proto) : new WebSocket(url);
        } catch (_) {
            return 0;
        }
        ws.binaryType = 'arraybuffer';

        const id = nextId++;
        const entry = {
            ws: ws,
            state: STATE_CONNECTING,
            closeCode: 0,
            maxMsgBytes: cap,
            queue: [],
        };
        conns.set(id, entry);

        ws.onopen = function () {
            entry.state = STATE_OPEN;
        };
        ws.onmessage = function (ev) {
            let bytes;
            let type;
            if (typeof ev.data === 'string') {
                bytes = encoder.encode(ev.data);
                type = MSG_TEXT;
            } else if (ev.data instanceof ArrayBuffer) {
                bytes = new Uint8Array(ev.data);
                type = MSG_BINARY;
            } else {
                return;
            }
            if (bytes.byteLength > entry.maxMsgBytes) {
                entry.closeCode = 1009;
                entry.state = STATE_CLOSING;
                try { ws.close(1009, 'message too large'); } catch (_) {}
                return;
            }
            if (entry.queue.length < MAX_QUEUE_LEN) {
                entry.queue.push({ type: type, bytes: bytes });
            }
        };
        ws.onerror = function () {
            // Browser fires onclose shortly after onerror.
        };
        ws.onclose = function (ev) {
            entry.closeCode = ev && ev.code ? (ev.code | 0) : 1006;
            entry.state = STATE_CLOSED;
        };

        return id;
    }

    function destroy(id) {
        const entry = conns.get(id);
        if (!entry) return;
        conns.delete(id);
        entry.ws.onopen = null;
        entry.ws.onmessage = null;
        entry.ws.onerror = null;
        entry.ws.onclose = null;
        try {
            if (entry.ws.readyState === WebSocket.OPEN || entry.ws.readyState === WebSocket.CONNECTING) {
                entry.ws.close(1000);
            }
        } catch (_) {}
    }

    function getState(id) {
        const entry = conns.get(id);
        return entry ? entry.state : STATE_CLOSED;
    }

    function getCloseCode(id) {
        const entry = conns.get(id);
        return entry ? entry.closeCode : 0;
    }

    function send(id, msgType, dataPtr, size) {
        const entry = conns.get(id);
        if (!entry || entry.state !== STATE_OPEN) return -9;
        const view = size > 0 ? HEAPU8.slice(dataPtr, dataPtr + size) : new Uint8Array(0);
        try {
            if (msgType === MSG_TEXT) {
                entry.ws.send(decoder.decode(view));
            } else {
                entry.ws.send(view);
            }
            return 0;
        } catch (_) {
            return -8;
        }
    }

    function close(id, code, reasonPtr, reasonLen) {
        const entry = conns.get(id);
        if (!entry || entry.state === STATE_CLOSED) return;
        entry.state = STATE_CLOSING;
        const reason = (reasonPtr && reasonLen > 0) ? decoder.decode(HEAPU8.slice(reasonPtr, reasonPtr + reasonLen)) : '';
        try {
            entry.ws.close(code || 1000, reason);
        } catch (_) {}
    }

    function peekMessage(id, outMetaPtr) {
        const entry = conns.get(id);
        if (!entry || entry.queue.length === 0) return 0;
        const msg = entry.queue[0];
        const base = outMetaPtr >> 2;
        HEAPU32[base + 0] = msg.bytes.byteLength >>> 0;
        HEAPU32[base + 1] = msg.type >>> 0;
        return 1;
    }

    function popMessage(id, dstPtr, cap) {
        const entry = conns.get(id);
        if (!entry || entry.queue.length === 0) return 0;
        const msg = entry.queue.shift();
        if (msg.bytes.byteLength > cap) return -4;
        if (dstPtr && msg.bytes.byteLength > 0) {
            HEAPU8.set(msg.bytes, dstPtr);
        }
        return 1;
    }

    return {
        connect: connect,
        destroy: destroy,
        getState: getState,
        getCloseCode: getCloseCode,
        send: send,
        close: close,
        peekMessage: peekMessage,
        popMessage: popMessage,
    };
})();

