// Browser RTCPeerConnection + RTCDataChannel bridge for engine/src/net/net_transport_webrtc.c.
// Included via emcc --pre-js ONLY when -Dnet=true.
//
// Rules:
// - Re-read HEAPU8 / HEAPU32 / HEAP32 on every call (ALLOW_MEMORY_GROWTH=1).
// - Always copy out of SharedArrayBuffer via HEAPU8.slice() before TextDecoder / dc.send() (USE_PTHREADS=1).
Module['netWebRtc'] = (function () {
    'use strict';

    const decoder = new TextDecoder();
    const encoder = new TextEncoder();
    const peers = new Map();
    let nextId = 1;

    // Matching NET_PEER_STATE in engine/src/net/net_transport.h
    const STATE_DISCONNECTED = 0;
    const STATE_CONNECTING = 1;
    const STATE_CONNECTED = 2;
    const STATE_DISCONNECTING = 3;

    // Matching NET_WEBRTC_SIGNAL_EVENT_TYPE in engine/src/net/net_webrtc_plugin.h
    const SIG_LOCAL_OFFER = 1;
    const SIG_LOCAL_ANSWER = 2;
    const SIG_LOCAL_ICE = 3;
    const SIG_ICE_GATHERING_DONE = 4;

    const MAX_RX_QUEUE = 256;
    const MAX_SIG_QUEUE = 128;

    function readCString(ptr, len) {
        if (!ptr || len <= 0) return '';
        return decoder.decode(HEAPU8.slice(ptr, ptr + len));
    }

    function isAvailable() {
        return (typeof RTCPeerConnection === 'function') ? 1 : 0;
    }

    function pushSignal(entry, type, payloadStr, midStr) {
        if (entry.sigQueue.length >= MAX_SIG_QUEUE) return;
        const payloadBytes = payloadStr ? encoder.encode(payloadStr) : new Uint8Array(0);
        const midBytes = midStr ? encoder.encode(midStr) : new Uint8Array(0);
        entry.sigQueue.push({ type: type, payload: payloadBytes, mid: midBytes });
    }

    function attachChannel(entry, dc) {
        entry.dc = dc;
        dc.binaryType = 'arraybuffer';
        dc.onopen = function () {
            entry.state = STATE_CONNECTED;
        };
        dc.onclose = function () {
            entry.state = STATE_DISCONNECTED;
        };
        dc.onerror = function () {
            // Browser fires onclose / connectionstatechange if fatal.
        };
        dc.onmessage = function (ev) {
            let bytes;
            if (ev.data instanceof ArrayBuffer) {
                bytes = new Uint8Array(ev.data);
            } else if (typeof ev.data === 'string') {
                bytes = encoder.encode(ev.data);
            } else {
                return;
            }
            if (bytes.byteLength > entry.maxMsgBytes) return;
            if (entry.rxQueue.length < MAX_RX_QUEUE) {
                entry.rxQueue.push(bytes);
            }
        };
    }

    function createPeer(
        iceJsonPtr,
        iceJsonLen,
        labelPtr,
        labelLen,
        ordered,
        maxRetransmits,
        maxPacketLifeTimeMs,
        maxMsgBytes,
        isOfferer
    ) {
        if (!isAvailable()) return 0;
        let iceServers = [];
        try {
            const iceJson = readCString(iceJsonPtr, iceJsonLen);
            if (iceJson) iceServers = JSON.parse(iceJson);
        } catch (_) {
            return 0;
        }
        const label = readCString(labelPtr, labelLen) || 'ynet';
        const cap = maxMsgBytes > 0 ? maxMsgBytes : 1400;

        let pc;
        try {
            pc = new RTCPeerConnection({ iceServers: iceServers });
        } catch (_) {
            return 0;
        }

        const id = nextId++;
        const entry = {
            pc: pc,
            dc: null,
            state: STATE_CONNECTING,
            maxMsgBytes: cap,
            rxQueue: [],
            sigQueue: [],
            closed: false,
        };
        peers.set(id, entry);

        pc.onicecandidate = function (ev) {
            if (entry.closed) return;
            if (ev.candidate && ev.candidate.candidate) {
                pushSignal(entry, SIG_LOCAL_ICE, ev.candidate.candidate, ev.candidate.sdpMid || '');
            } else {
                pushSignal(entry, SIG_ICE_GATHERING_DONE, '', '');
            }
        };

        pc.onconnectionstatechange = function () {
            if (entry.closed) return;
            const st = pc.connectionState;
            if (st === 'failed' || st === 'closed') {
                entry.state = STATE_DISCONNECTED;
            } else if (st === 'disconnected') {
                entry.state = STATE_DISCONNECTING;
            }
        };

        if (isOfferer) {
            const dcOpts = { ordered: !!ordered };
            if (maxRetransmits >= 0) {
                dcOpts.maxRetransmits = maxRetransmits | 0;
            } else if (maxPacketLifeTimeMs >= 0) {
                dcOpts.maxPacketLifeTime = maxPacketLifeTimeMs | 0;
            }
            try {
                const dc = pc.createDataChannel(label, dcOpts);
                attachChannel(entry, dc);
                pc.createOffer().then(function (offer) {
                    if (entry.closed) return null;
                    return pc.setLocalDescription(offer).then(function () {
                        if (!entry.closed && pc.localDescription) {
                            pushSignal(entry, SIG_LOCAL_OFFER, pc.localDescription.sdp || offer.sdp || '', '');
                        }
                    });
                }).catch(function () {
                    if (!entry.closed) entry.state = STATE_DISCONNECTED;
                });
            } catch (_) {
                destroyPeer(id);
                return 0;
            }
        } else {
            pc.ondatachannel = function (ev) {
                if (entry.closed || !ev || !ev.channel) return;
                attachChannel(entry, ev.channel);
            };
        }

        return id;
    }

    function destroyPeer(id) {
        const entry = peers.get(id);
        if (!entry) return;
        peers.delete(id);
        entry.closed = true;
        entry.state = STATE_DISCONNECTED;
        if (entry.dc) {
            entry.dc.onopen = null;
            entry.dc.onclose = null;
            entry.dc.onerror = null;
            entry.dc.onmessage = null;
            try { entry.dc.close(); } catch (_) {}
            entry.dc = null;
        }
        entry.pc.onicecandidate = null;
        entry.pc.onconnectionstatechange = null;
        entry.pc.ondatachannel = null;
        try { entry.pc.close(); } catch (_) {}
    }

    function getState(id) {
        const entry = peers.get(id);
        return entry ? entry.state : STATE_DISCONNECTED;
    }

    function setRemoteDescription(id, isOffer, sdpPtr, sdpLen) {
        const entry = peers.get(id);
        if (!entry || entry.closed) return 0;
        const sdp = readCString(sdpPtr, sdpLen);
        if (!sdp) return 0;
        const desc = { type: isOffer ? 'offer' : 'answer', sdp: sdp };
        entry.pc.setRemoteDescription(desc).then(function () {
            if (entry.closed || !isOffer) return null;
            return entry.pc.createAnswer().then(function (answer) {
                if (entry.closed) return null;
                return entry.pc.setLocalDescription(answer).then(function () {
                    if (!entry.closed && entry.pc.localDescription) {
                        pushSignal(entry, SIG_LOCAL_ANSWER, entry.pc.localDescription.sdp || answer.sdp || '', '');
                    }
                });
            });
        }).catch(function () {
            if (!entry.closed) entry.state = STATE_DISCONNECTED;
        });
        return 1;
    }

    function addIceCandidate(id, candPtr, candLen, midPtr, midLen) {
        const entry = peers.get(id);
        if (!entry || entry.closed) return 0;
        const cand = readCString(candPtr, candLen);
        const mid = readCString(midPtr, midLen);
        if (!cand) return 0;
        const init = { candidate: cand };
        if (mid) init.sdpMid = mid;
        entry.pc.addIceCandidate(init).catch(function () {});
        return 1;
    }

    function send(id, dataPtr, size) {
        const entry = peers.get(id);
        if (!entry || entry.closed || !entry.dc) return -6;
        if (entry.dc.readyState === 'connecting') return 2;
        if (entry.dc.readyState !== 'open') return -6;
        const view = size > 0 ? HEAPU8.slice(dataPtr, dataPtr + size) : new Uint8Array(0);
        try {
            entry.dc.send(view);
            return 0;
        } catch (_) {
            return -7;
        }
    }

    function peekSignal(id, outMetaPtr) {
        const entry = peers.get(id);
        if (!entry || entry.sigQueue.length === 0) return 0;
        const sig = entry.sigQueue[0];
        const base = outMetaPtr >> 2;
        HEAPU32[base + 0] = sig.type >>> 0;
        HEAPU32[base + 1] = sig.payload.byteLength >>> 0;
        HEAPU32[base + 2] = sig.mid.byteLength >>> 0;
        return 1;
    }

    function popSignal(id, payloadPtr, payloadCap, midPtr, midCap) {
        const entry = peers.get(id);
        if (!entry || entry.sigQueue.length === 0) return 0;
        const sig = entry.sigQueue.shift();
        if (payloadPtr && payloadCap > 0 && sig.payload.byteLength > 0) {
            const n = Math.min(sig.payload.byteLength, payloadCap - 1);
            HEAPU8.set(sig.payload.subarray(0, n), payloadPtr);
            HEAPU8[payloadPtr + n] = 0;
        } else if (payloadPtr && payloadCap > 0) {
            HEAPU8[payloadPtr] = 0;
        }
        if (midPtr && midCap > 0 && sig.mid.byteLength > 0) {
            const m = Math.min(sig.mid.byteLength, midCap - 1);
            HEAPU8.set(sig.mid.subarray(0, m), midPtr);
            HEAPU8[midPtr + m] = 0;
        } else if (midPtr && midCap > 0) {
            HEAPU8[midPtr] = 0;
        }
        return 1;
    }

    function peekMessage(id, outSizePtr) {
        const entry = peers.get(id);
        if (!entry || entry.rxQueue.length === 0) return 0;
        HEAPU32[outSizePtr >> 2] = entry.rxQueue[0].byteLength >>> 0;
        return 1;
    }

    function popMessage(id, dstPtr, cap) {
        const entry = peers.get(id);
        if (!entry || entry.rxQueue.length === 0) return 0;
        const bytes = entry.rxQueue.shift();
        if (bytes.byteLength > cap) return -4;
        if (dstPtr && bytes.byteLength > 0) {
            HEAPU8.set(bytes, dstPtr);
        }
        return 1;
    }

    return {
        isAvailable: isAvailable,
        createPeer: createPeer,
        destroyPeer: destroyPeer,
        getState: getState,
        setRemoteDescription: setRemoteDescription,
        addIceCandidate: addIceCandidate,
        send: send,
        peekSignal: peekSignal,
        popSignal: popSignal,
        peekMessage: peekMessage,
        popMessage: popMessage,
    };
})();
