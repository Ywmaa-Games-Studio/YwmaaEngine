// Browser native WebAssembly bridge for engine/src/scripting/script_wasm.c.
// Included via emcc --pre-js ONLY when -Dscript-wasm=true on wasm32-emscripten.
//
// Zero extra WASM runtime bytes: delegates directly to browser WebAssembly.Module / Instance.
// Rules:
// - Re-read HEAPU8 / HEAPU32 / HEAPF32 on every call (ALLOW_MEMORY_GROWTH=1).
// - Always copy out of SharedArrayBuffer via HEAPU8.slice() (USE_PTHREADS=1).
// - Split 64-bit handles/names into (u32 lo, u32 hi) inside YWASM_WEB_PACKET (no WASM_BIGINT required).
Module['scriptWasm'] = (function () {
    'use strict';

    const modules = new Map();
    const instances = new Map();
    let nextModId = 1;
    let nextInstId = 1;

    // Matching E_YSCRIPT_STATUS in engine/src/scripting/yscript_backend.h
    const STATUS_OK = 0;
    const STATUS_LOAD_FAILED = 6;
    const STATUS_NO_MEMORY = 7;
    const STATUS_RUNTIME_TRAP = 9;

    // Matching YWASM_WEB_PACKET layout in engine/src/scripting/script_wasm.c
    const PKT_U_OFF = 0;
    const PKT_F_OFF = 64;
    const PKT_RET_U_OFF = 96;
    const PKT_RET_F_OFF = 112;
    const PKT_BUF_OFF = 144;
    const PKT_BUF_CAP = 4096;

    const MASK32 = BigInt(0xFFFFFFFF);
    const SHIFT32 = BigInt(32);

    function splitU64(pktPtr, uIndex, val) {
        const b = typeof val === 'bigint' ? val : BigInt(val >>> 0);
        const base = (pktPtr + PKT_U_OFF) >> 2;
        HEAPU32[base + uIndex] = Number(b & MASK32);
        HEAPU32[base + uIndex + 1] = Number((b >> SHIFT32) & MASK32);
    }

    function readRetU64(pktPtr) {
        const base = (pktPtr + PKT_RET_U_OFF) >> 2;
        const lo = BigInt(HEAPU32[base] >>> 0);
        const hi = BigInt(HEAPU32[base + 1] >>> 0);
        return (hi << SHIFT32) | lo;
    }

    function readRetU32(pktPtr, idx) {
        return HEAPU32[((pktPtr + PKT_RET_U_OFF) >> 2) + (idx || 0)] >>> 0;
    }

    function readRetF32(pktPtr, idx) {
        return HEAPF32[((pktPtr + PKT_RET_F_OFF) >> 2) + (idx || 0)];
    }

    function setF32(pktPtr, idx, val) {
        HEAPF32[((pktPtr + PKT_F_OFF) >> 2) + idx] = val;
    }

    function setU32(pktPtr, idx, val) {
        HEAPU32[((pktPtr + PKT_U_OFF) >> 2) + idx] = val >>> 0;
    }

    function copyGuestBytes(inst, guestPtr, len) {
        if (!inst.memory || guestPtr === 0 || len === 0 || len > PKT_BUF_CAP) return null;
        const buf = inst.memory.buffer;
        if (guestPtr + len > buf.byteLength || guestPtr < 0) return null;
        return new Uint8Array(buf, guestPtr, len);
    }

    function copyGuestToPacket(inst, pktPtr, guestPtr, len) {
        const src = copyGuestBytes(inst, guestPtr, len);
        if (!src) return false;
        HEAPU8.set(src, pktPtr + PKT_BUF_OFF);
        return true;
    }

    function copyPacketToGuest(inst, pktPtr, guestPtr, len) {
        const dst = copyGuestBytes(inst, guestPtr, len);
        if (!dst) return false;
        dst.set(HEAPU8.subarray(pktPtr + PKT_BUF_OFF, pktPtr + PKT_BUF_OFF + len));
        return true;
    }

    function dispatch(op, pktPtr) {
        const fn = Module['_ywasm_web_host_dispatch'];
        return fn ? fn(op, pktPtr) : 0;
    }

    function buildImports(instRef, pktPtr) {
        const yhost = {
            yname_hash: function (ptr, len) {
                if (!copyGuestToPacket(instRef, pktPtr, ptr >>> 0, len >>> 0)) return BigInt(0);
                setU32(pktPtr, 0, len);
                return dispatch(1, pktPtr) ? readRetU64(pktPtr) : BigInt(0);
            },
            last_error: function (w) {
                splitU64(pktPtr, 0, w);
                dispatch(2, pktPtr);
                return readRetU32(pktPtr, 0) | 0;
            },
            entity_is_alive: function (w, e) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                return dispatch(10, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            entity_spawn: function (w, n) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, n);
                return dispatch(11, pktPtr) ? readRetU64(pktPtr) : BigInt(0);
            },
            entity_despawn: function (w, e) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                return dispatch(12, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            entity_name_get: function (w, e) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                return dispatch(13, pktPtr) ? readRetU64(pktPtr) : BigInt(0);
            },
            entity_name_set: function (w, e, n) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e); splitU64(pktPtr, 4, n);
                return dispatch(14, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            entity_find_by_name: function (w, n) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, n);
                return dispatch(15, pktPtr) ? readRetU64(pktPtr) : BigInt(0);
            },
            entity_parent_set: function (w, e, p) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e); splitU64(pktPtr, 4, p);
                return dispatch(16, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            position_get: function (w, e, outPtr) {
                const dst = copyGuestBytes(instRef, outPtr >>> 0, 12);
                if (!dst) return 0;
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                if (!dispatch(20, pktPtr)) return 0;
                const dv = new DataView(dst.buffer, dst.byteOffset, 12);
                dv.setFloat32(0, readRetF32(pktPtr, 0), true);
                dv.setFloat32(4, readRetF32(pktPtr, 1), true);
                dv.setFloat32(8, readRetF32(pktPtr, 2), true);
                return 1;
            },
            position_set: function (w, e, x, y, z) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                setF32(pktPtr, 0, x); setF32(pktPtr, 1, y); setF32(pktPtr, 2, z);
                return dispatch(21, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            translate: function (w, e, dx, dy, dz) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                setF32(pktPtr, 0, dx); setF32(pktPtr, 1, dy); setF32(pktPtr, 2, dz);
                return dispatch(22, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            rotation_get: function (w, e, outPtr) {
                const dst = copyGuestBytes(instRef, outPtr >>> 0, 16);
                if (!dst) return 0;
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                if (!dispatch(23, pktPtr)) return 0;
                const dv = new DataView(dst.buffer, dst.byteOffset, 16);
                for (let i = 0; i < 4; ++i) dv.setFloat32(i * 4, readRetF32(pktPtr, i), true);
                return 1;
            },
            rotation_set: function (w, e, x, y, z, rw) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                setF32(pktPtr, 0, x); setF32(pktPtr, 1, y); setF32(pktPtr, 2, z); setF32(pktPtr, 3, rw);
                return dispatch(24, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            rotate_axis_angle: function (w, e, ax, ay, az, rad) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                setF32(pktPtr, 0, ax); setF32(pktPtr, 1, ay); setF32(pktPtr, 2, az); setF32(pktPtr, 3, rad);
                return dispatch(25, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            scale_get: function (w, e, outPtr) {
                const dst = copyGuestBytes(instRef, outPtr >>> 0, 12);
                if (!dst) return 0;
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                if (!dispatch(26, pktPtr)) return 0;
                const dv = new DataView(dst.buffer, dst.byteOffset, 12);
                dv.setFloat32(0, readRetF32(pktPtr, 0), true);
                dv.setFloat32(4, readRetF32(pktPtr, 1), true);
                dv.setFloat32(8, readRetF32(pktPtr, 2), true);
                return 1;
            },
            scale_set: function (w, e, x, y, z) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                setF32(pktPtr, 0, x); setF32(pktPtr, 1, y); setF32(pktPtr, 2, z);
                return dispatch(27, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            component_has: function (w, e, c) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e); splitU64(pktPtr, 4, c);
                return dispatch(30, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            property_get_bytes: function (w, e, c, p, outPtr, sz) {
                if (sz === 0 || sz > PKT_BUF_CAP) return 0;
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e); splitU64(pktPtr, 4, c); splitU64(pktPtr, 6, p);
                setU32(pktPtr, 8, sz);
                if (!dispatch(31, pktPtr)) return 0;
                return copyPacketToGuest(instRef, pktPtr, outPtr >>> 0, sz >>> 0) ? 1 : 0;
            },
            property_set_bytes: function (w, e, c, p, ptr, sz) {
                if (!copyGuestToPacket(instRef, pktPtr, ptr >>> 0, sz >>> 0)) return 0;
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e); splitU64(pktPtr, 4, c); splitU64(pktPtr, 6, p);
                setU32(pktPtr, 8, sz);
                return dispatch(32, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            property_get_f32: function (w, e, c, p, outPtr) {
                const dst = copyGuestBytes(instRef, outPtr >>> 0, 4);
                if (!dst) return 0;
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e); splitU64(pktPtr, 4, c); splitU64(pktPtr, 6, p);
                if (!dispatch(33, pktPtr)) return 0;
                new DataView(dst.buffer, dst.byteOffset, 4).setFloat32(0, readRetF32(pktPtr, 0), true);
                return 1;
            },
            property_set_f32: function (w, e, c, p, val) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e); splitU64(pktPtr, 4, c); splitU64(pktPtr, 6, p);
                setF32(pktPtr, 0, val);
                return dispatch(34, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            property_get_i32: function (w, e, c, p, outPtr) {
                const dst = copyGuestBytes(instRef, outPtr >>> 0, 4);
                if (!dst) return 0;
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e); splitU64(pktPtr, 4, c); splitU64(pktPtr, 6, p);
                if (!dispatch(35, pktPtr)) return 0;
                new DataView(dst.buffer, dst.byteOffset, 4).setInt32(0, readRetU32(pktPtr, 0) | 0, true);
                return 1;
            },
            property_set_i32: function (w, e, c, p, val) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e); splitU64(pktPtr, 4, c); splitU64(pktPtr, 6, p);
                setU32(pktPtr, 8, val);
                return dispatch(36, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            property_get_bool: function (w, e, c, p, outPtr) {
                const dst = copyGuestBytes(instRef, outPtr >>> 0, 1);
                if (!dst) return 0;
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e); splitU64(pktPtr, 4, c); splitU64(pktPtr, 6, p);
                if (!dispatch(37, pktPtr)) return 0;
                dst[0] = readRetU32(pktPtr, 0) ? 1 : 0;
                return 1;
            },
            property_set_bool: function (w, e, c, p, val) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e); splitU64(pktPtr, 4, c); splitU64(pktPtr, 6, p);
                setU32(pktPtr, 8, val ? 1 : 0);
                return dispatch(38, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            property_get_vec3: function (w, e, c, p, outPtr) {
                const dst = copyGuestBytes(instRef, outPtr >>> 0, 12);
                if (!dst) return 0;
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e); splitU64(pktPtr, 4, c); splitU64(pktPtr, 6, p);
                if (!dispatch(39, pktPtr)) return 0;
                const dv = new DataView(dst.buffer, dst.byteOffset, 12);
                dv.setFloat32(0, readRetF32(pktPtr, 0), true);
                dv.setFloat32(4, readRetF32(pktPtr, 1), true);
                dv.setFloat32(8, readRetF32(pktPtr, 2), true);
                return 1;
            },
            property_set_vec3: function (w, e, c, p, x, y, z) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e); splitU64(pktPtr, 4, c); splitU64(pktPtr, 6, p);
                setF32(pktPtr, 0, x); setF32(pktPtr, 1, y); setF32(pktPtr, 2, z);
                return dispatch(40, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            input_action_down: function (w, ptr, len) {
                if (!copyGuestToPacket(instRef, pktPtr, ptr >>> 0, len >>> 0)) return 0;
                splitU64(pktPtr, 0, w); setU32(pktPtr, 2, len);
                return dispatch(50, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            input_action_just_pressed: function (w, ptr, len) {
                if (!copyGuestToPacket(instRef, pktPtr, ptr >>> 0, len >>> 0)) return 0;
                splitU64(pktPtr, 0, w); setU32(pktPtr, 2, len);
                return dispatch(51, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            input_action_just_released: function (w, ptr, len) {
                if (!copyGuestToPacket(instRef, pktPtr, ptr >>> 0, len >>> 0)) return 0;
                splitU64(pktPtr, 0, w); setU32(pktPtr, 2, len);
                return dispatch(52, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            input_action_value: function (w, ptr, len) {
                if (!copyGuestToPacket(instRef, pktPtr, ptr >>> 0, len >>> 0)) return 0;
                splitU64(pktPtr, 0, w); setU32(pktPtr, 2, len);
                return dispatch(53, pktPtr) ? readRetF32(pktPtr, 0) : 0;
            },
            input_action_vector2: function (w, ptr, len, outPtr) {
                const dst = copyGuestBytes(instRef, outPtr >>> 0, 8);
                if (!dst || !copyGuestToPacket(instRef, pktPtr, ptr >>> 0, len >>> 0)) return 0;
                splitU64(pktPtr, 0, w); setU32(pktPtr, 2, len);
                if (!dispatch(54, pktPtr)) return 0;
                const dv = new DataView(dst.buffer, dst.byteOffset, 8);
                dv.setFloat32(0, readRetF32(pktPtr, 0), true);
                dv.setFloat32(4, readRetF32(pktPtr, 1), true);
                return 1;
            },
            physics_raycast: function (w, ox, oy, oz, dx, dy, dz, maxDist, outHitPtr) {
                const dst = copyGuestBytes(instRef, outHitPtr >>> 0, 40);
                if (!dst) return 0;
                splitU64(pktPtr, 0, w);
                setF32(pktPtr, 0, ox); setF32(pktPtr, 1, oy); setF32(pktPtr, 2, oz);
                setF32(pktPtr, 3, dx); setF32(pktPtr, 4, dy); setF32(pktPtr, 5, dz);
                setF32(pktPtr, 6, maxDist);
                if (!dispatch(60, pktPtr)) return 0;
                const dv = new DataView(dst.buffer, dst.byteOffset, 40);
                dv.setUint32(0, readRetU32(pktPtr, 0), true);
                dv.setUint32(4, readRetU32(pktPtr, 1), true);
                for (let i = 0; i < 7; ++i) dv.setFloat32(8 + i * 4, readRetF32(pktPtr, i), true);
                dv.setFloat32(36, 0, true);
                return 1;
            },
            physics_force_add: function (w, e, fx, fy, fz) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                setF32(pktPtr, 0, fx); setF32(pktPtr, 1, fy); setF32(pktPtr, 2, fz);
                return dispatch(61, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            physics_impulse_add: function (w, e, ix, iy, iz) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                setF32(pktPtr, 0, ix); setF32(pktPtr, 1, iy); setF32(pktPtr, 2, iz);
                return dispatch(62, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            physics_torque_add: function (w, e, tx, ty, tz) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                setF32(pktPtr, 0, tx); setF32(pktPtr, 1, ty); setF32(pktPtr, 2, tz);
                return dispatch(63, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            physics_velocity_set: function (w, e, lx, ly, lz, ax, ay, az) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                setF32(pktPtr, 0, lx); setF32(pktPtr, 1, ly); setF32(pktPtr, 2, lz);
                setF32(pktPtr, 3, ax); setF32(pktPtr, 4, ay); setF32(pktPtr, 5, az);
                return dispatch(64, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            audio_play: function (w, e) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                return dispatch(70, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            audio_stop: function (w, e) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                return dispatch(71, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            audio_pause: function (w, e, paused) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e); setU32(pktPtr, 4, paused ? 1 : 0);
                return dispatch(72, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            audio_is_playing: function (w, e) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, e);
                return dispatch(73, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            event_emit: function (w, name, sender, p0, p1) {
                splitU64(pktPtr, 0, w); splitU64(pktPtr, 2, name); splitU64(pktPtr, 4, sender);
                splitU64(pktPtr, 6, p0); splitU64(pktPtr, 8, p1);
                return dispatch(80, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
            log: function (w, level, ptr, len) {
                if (!copyGuestToPacket(instRef, pktPtr, ptr >>> 0, len >>> 0)) return 0;
                splitU64(pktPtr, 0, w); setU32(pktPtr, 2, level); setU32(pktPtr, 3, len);
                return dispatch(90, pktPtr) ? (readRetU32(pktPtr, 0) | 0) : 0;
            },
        };
        return { yhost: yhost };
    }

    function readCStr(ptr) {
        if (!ptr) return '';
        let end = ptr;
        while (HEAPU8[end] !== 0) ++end;
        return new TextDecoder().decode(HEAPU8.slice(ptr, end));
    }

    return {
        isAvailable: function () {
            return typeof WebAssembly === 'object' && typeof WebAssembly.Module === 'function' && typeof WebAssembly.Instance === 'function';
        },
        loadModule: function (bytesPtr, size, memCapBytes) {
            try {
                const copy = HEAPU8.slice(bytesPtr, bytesPtr + size);
                const compiled = new WebAssembly.Module(copy);
                const id = nextModId++;
                modules.set(id, { module: compiled, memCapBytes: memCapBytes >>> 0 });
                return id;
            } catch (_) {
                return -1;
            }
        },
        unloadModule: function (modId) {
            modules.delete(modId);
        },
        createInstance: function (modId, pktPtr) {
            const modEntry = modules.get(modId);
            if (!modEntry) return 0;
            const instRef = { memory: null, exports: null, memCapBytes: modEntry.memCapBytes };
            try {
                const wasmInst = new WebAssembly.Instance(modEntry.module, buildImports(instRef, pktPtr));
                instRef.exports = wasmInst.exports;
                instRef.memory = wasmInst.exports.memory || null;
                if (instRef.memory && modEntry.memCapBytes > 0 && instRef.memory.buffer.byteLength > modEntry.memCapBytes) {
                    return -2;
                }
                const id = nextInstId++;
                instances.set(id, instRef);
                return id;
            } catch (e) {
                return (e instanceof RangeError) ? -2 : -1;
            }
        },
        destroyInstance: function (instId) {
            instances.delete(instId);
        },
        callLifecycle: function (instId, hook, wLo, wHi, eLo, eHi, dt, evLo, evHi, sLo, sHi, p0Lo, p0Hi, p1Lo, p1Hi) {
            const inst = instances.get(instId);
            if (!inst || !inst.exports) return STATUS_RUNTIME_TRAP;
            const w = (BigInt(wHi >>> 0) << SHIFT32) | BigInt(wLo >>> 0);
            const e = (BigInt(eHi >>> 0) << SHIFT32) | BigInt(eLo >>> 0);
            try {
                if (hook === 0 && typeof inst.exports.on_create === 'function') {
                    inst.exports.on_create(w, e);
                } else if (hook === 1 && typeof inst.exports.on_fixed_update === 'function') {
                    inst.exports.on_fixed_update(w, e, dt);
                } else if (hook === 2 && typeof inst.exports.on_update === 'function') {
                    inst.exports.on_update(w, e, dt);
                } else if (hook === 3 && typeof inst.exports.on_event === 'function') {
                    const ev = (BigInt(evHi >>> 0) << SHIFT32) | BigInt(evLo >>> 0);
                    const s = (BigInt(sHi >>> 0) << SHIFT32) | BigInt(sLo >>> 0);
                    const p0 = (BigInt(p0Hi >>> 0) << SHIFT32) | BigInt(p0Lo >>> 0);
                    const p1 = (BigInt(p1Hi >>> 0) << SHIFT32) | BigInt(p1Lo >>> 0);
                    inst.exports.on_event(w, e, ev, s, p0, p1);
                } else if (hook === 4 && typeof inst.exports.on_destroy === 'function') {
                    inst.exports.on_destroy(w, e);
                }
                return STATUS_OK;
            } catch (err) {
                if (err instanceof RangeError) return STATUS_NO_MEMORY;
                return STATUS_RUNTIME_TRAP;
            }
        },
        getExportU32: function (instId, namePtr, outValPtr) {
            const inst = instances.get(instId);
            if (!inst || !inst.exports) return 0;
            const fn = inst.exports[readCStr(namePtr)];
            if (typeof fn !== 'function') return 0;
            try {
                HEAPU32[outValPtr >> 2] = (fn() >>> 0);
                return 1;
            } catch (_) {
                return 0;
            }
        },
        readMemory: function (instId, guestPtr, dstPtr, size) {
            const inst = instances.get(instId);
            if (!inst || !inst.memory) return 0;
            const buf = inst.memory.buffer;
            if ((guestPtr >>> 0) + (size >>> 0) > buf.byteLength) return 0;
            HEAPU8.set(new Uint8Array(buf, guestPtr >>> 0, size >>> 0), dstPtr);
            return 1;
        },
        writeMemory: function (instId, guestPtr, srcPtr, size) {
            const inst = instances.get(instId);
            if (!inst || !inst.memory) return 0;
            const buf = inst.memory.buffer;
            if ((guestPtr >>> 0) + (size >>> 0) > buf.byteLength) return 0;
            new Uint8Array(buf, guestPtr >>> 0, size >>> 0).set(HEAPU8.subarray(srcPtr, srcPtr + size));
            return 1;
        },
        getMemorySize: function (instId) {
            const inst = instances.get(instId);
            return (inst && inst.memory) ? (inst.memory.buffer.byteLength >>> 0) : 0;
        },
        growMemory: function (instId, deltaPages) {
            const inst = instances.get(instId);
            if (!inst || !inst.memory) return 0;
            const newSize = inst.memory.buffer.byteLength + (deltaPages >>> 0) * 65536;
            if (inst.memCapBytes > 0 && newSize > inst.memCapBytes) return 0;
            try {
                inst.memory.grow(deltaPages >>> 0);
                return 1;
            } catch (_) {
                return 0;
            }
        },
    };
})();
