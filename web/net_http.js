// Web Fetch API bridge for engine/src/net/net_http.c.
// Included via emcc --pre-js ONLY when -Dnet=true.
//
// Rules:
// - Re-read HEAPU8 / HEAPU32 on every call (ALLOW_MEMORY_GROWTH=1).
// - Always copy out of SharedArrayBuffer via HEAPU8.slice() before TextDecoder / fetch (USE_PTHREADS=1).
// - Enforce maxResponseBytes while streaming so oversized responses never OOM the tab.
Module['netHttp'] = (function () {
    'use strict';

    const decoder = new TextDecoder();
    const encoder = new TextEncoder();
    const requests = new Map();
    const completed = [];
    let nextId = 1;

    // Status codes matching NET_HTTP_STATUS in engine/src/net/net_http.h
    const STATUS_OK = 0;
    const STATUS_PENDING = 1;
    const STATUS_CANCELLED = 2;
    const STATUS_ERR_CONNECT = -6;
    const STATUS_ERR_TIMEOUT = -9;
    const STATUS_ERR_RESPONSE_TOO_LARGE = -11;
    const STATUS_ERR_IO = -12;

    function readCString(ptr, len) {
        if (!ptr || len <= 0) return '';
        return decoder.decode(HEAPU8.slice(ptr, ptr + len));
    }

    function start(methodStr, urlPtr, urlLen, headersJsonPtr, headersJsonLen, bodyPtr, bodyLen, timeoutMs, maxResponseBytes) {
        const id = nextId++;
        const url = readCString(urlPtr, urlLen);
        const headersJson = readCString(headersJsonPtr, headersJsonLen);
        const headers = headersJson ? JSON.parse(headersJson) : {};
        const body = (bodyPtr && bodyLen > 0) ? HEAPU8.slice(bodyPtr, bodyPtr + bodyLen) : undefined;
        const maxBytes = maxResponseBytes > 0 ? maxResponseBytes : (16 * 1024 * 1024);

        const controller = new AbortController();
        const entry = {
            id: id,
            status: STATUS_PENDING,
            httpStatus: 0,
            controller: controller,
            timer: 0,
            cancelled: false,
            timedOut: false,
            headersBytes: null,
            bodyBytes: null,
        };
        requests.set(id, entry);

        if (timeoutMs > 0) {
            entry.timer = setTimeout(function () {
                entry.timedOut = true;
                controller.abort();
            }, timeoutMs);
        }

        const opts = { method: methodStr, headers: headers, signal: controller.signal };
        if (body !== undefined && methodStr !== 'GET' && methodStr !== 'HEAD') {
            opts.body = body;
        }

        fetch(url, opts).then(async function (resp) {
            entry.httpStatus = resp.status | 0;
            let headerLines = '';
            resp.headers.forEach(function (val, key) {
                headerLines += key + ': ' + val + '\r\n';
            });
            entry.headersBytes = encoder.encode(headerLines);

            const clHeader = resp.headers.get('content-length');
            if (clHeader) {
                const cl = parseInt(clHeader, 10);
                if (!Number.isNaN(cl) && cl > maxBytes) {
                    controller.abort();
                    finish(entry, STATUS_ERR_RESPONSE_TOO_LARGE, new Uint8Array(0));
                    return;
                }
            }

            if (!resp.body || methodStr === 'HEAD') {
                finish(entry, STATUS_OK, new Uint8Array(0));
                return;
            }

            const reader = resp.body.getReader();
            const chunks = [];
            let total = 0;
            while (true) {
                const step = await reader.read();
                if (step.done) break;
                const chunk = step.value;
                total += chunk.byteLength;
                if (total > maxBytes) {
                    try { await reader.cancel(); } catch (_) {}
                    finish(entry, STATUS_ERR_RESPONSE_TOO_LARGE, new Uint8Array(0));
                    return;
                }
                chunks.push(chunk);
            }
            const out = new Uint8Array(total);
            let off = 0;
            for (let i = 0; i < chunks.length; ++i) {
                out.set(chunks[i], off);
                off += chunks[i].byteLength;
            }
            finish(entry, STATUS_OK, out);
        }).catch(function () {
            if (entry.cancelled) {
                finish(entry, STATUS_CANCELLED, new Uint8Array(0));
            } else if (entry.timedOut) {
                finish(entry, STATUS_ERR_TIMEOUT, new Uint8Array(0));
            } else {
                finish(entry, STATUS_ERR_CONNECT, new Uint8Array(0));
            }
        });

        return id;
    }

    function finish(entry, status, bodyBytes) {
        if (entry.timer) {
            clearTimeout(entry.timer);
            entry.timer = 0;
        }
        if (entry.status !== STATUS_PENDING) return;
        entry.status = status;
        entry.bodyBytes = bodyBytes || new Uint8Array(0);
        if (!entry.headersBytes) entry.headersBytes = new Uint8Array(0);
        completed.push(entry);
    }

    function cancel(id) {
        const entry = requests.get(id);
        if (!entry || entry.status !== STATUS_PENDING) return;
        entry.cancelled = true;
        entry.controller.abort();
    }

    function getStatus(id) {
        const entry = requests.get(id);
        return entry ? entry.status : STATUS_ERR_IO;
    }

    function peekCompletedSizes(outMetaPtr) {
        if (completed.length === 0) return 0;
        const entry = completed[0];
        const base = outMetaPtr >> 2;
        HEAPU32[base + 0] = entry.id >>> 0;
        HEAP32[base + 1] = entry.status | 0;
        HEAP32[base + 2] = entry.httpStatus | 0;
        HEAPU32[base + 3] = entry.headersBytes.byteLength >>> 0;
        HEAPU32[base + 4] = entry.bodyBytes.byteLength >>> 0;
        return 1;
    }

    function popCompletedData(headersPtr, headersCap, bodyPtr, bodyCap) {
        if (completed.length === 0) return 0;
        const entry = completed.shift();
        requests.delete(entry.id);
        if (headersPtr && headersCap >= entry.headersBytes.byteLength && entry.headersBytes.byteLength > 0) {
            HEAPU8.set(entry.headersBytes, headersPtr);
        }
        if (bodyPtr && bodyCap >= entry.bodyBytes.byteLength && entry.bodyBytes.byteLength > 0) {
            HEAPU8.set(entry.bodyBytes, bodyPtr);
        }
        return 1;
    }

    function destroyAll() {
        requests.forEach(function (entry) {
            if (entry.timer) clearTimeout(entry.timer);
            if (entry.status === STATUS_PENDING) {
                entry.cancelled = true;
                try { entry.controller.abort(); } catch (_) {}
            }
        });
        requests.clear();
        completed.length = 0;
    }

    return {
        start: start,
        cancel: cancel,
        getStatus: getStatus,
        peekCompletedSizes: peekCompletedSizes,
        popCompletedData: popCompletedData,
        destroyAll: destroyAll,
    };
})();

