// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import { test } from 'node:test';
import { applyPayload, sha256, validateInput } from './build.mjs';

function fixture() {
    const input = Buffer.alloc(128);
    input.writeUInt32LE(0x12345678, 16);
    input.writeUInt32LE(0xabcdef01, 64);
    const spec = {
        sha256: sha256(input), bytes: 128, marker: 64, markerWord: 0xabcdef01,
        start: 80, limit: 128, site: 16, expected: 0x12345678,
    };
    return { input, spec };
}

test('only the pointer and bounded payload change, without mutating the input', () => {
    const { input, spec } = fixture();
    const before = Buffer.from(input);
    const payload = Buffer.from('local test payload');
    const result = applyPayload(input, payload, spec);
    assert(input.equals(before));
    const expected = Buffer.from(before);
    expected.writeUInt32LE(spec.start, spec.site);
    payload.copy(expected, spec.start);
    assert(result.equals(expected));
    assert.equal(result.length, before.length);
});

test('rejects different images, unexpected pointers, and occupied padding', () => {
    const { input, spec } = fixture();
    const changed = Buffer.from(input);
    changed[0] ^= 1;
    assert.throws(() => validateInput(changed, spec), /SHA-256 mismatch/);
    assert.throws(() => validateInput(input.subarray(1), spec), /size mismatch/);
    assert.throws(() => validateInput(input, { ...spec, expected: 1 }), /pointer mismatch/);
    assert.throws(() => validateInput(input, { ...spec, markerWord: 1 }), /marker mismatch/);
    const occupied = Buffer.from(input);
    occupied[90] = 1;
    assert.throws(() => validateInput(occupied, { ...spec, sha256: sha256(occupied) }),
        /padding is not empty/);
});

test('rejects empty/oversized payloads and overlapping patch sites', () => {
    const { input, spec } = fixture();
    assert.throws(() => applyPayload(input, Buffer.alloc(0), spec), /exceeds/);
    assert.throws(() => applyPayload(input, Buffer.alloc(49), spec), /exceeds/);
    assert.throws(() => validateInput(input, { ...spec, site: 84, expected: 0 }),
        /Overlapping/);
    assert.throws(() => validateInput(input, { ...spec, start: 81 }), /bounds/);
});

test('bounded image growth zero-fills only the declared extension', () => {
    const { input, spec } = fixture();
    const expanded = { ...spec, limit: 160, outputBytes: 160 };
    const payload = Buffer.alloc(60, 7);
    const result = applyPayload(input, payload, expanded);
    assert.equal(result.length, 160);
    assert(result.subarray(80, 140).equals(payload));
    assert(result.subarray(140).every(byte => byte === 0));
    assert(input.subarray(80).every(byte => byte === 0));
    assert.throws(() => applyPayload(input, Buffer.alloc(81), expanded), /exceeds/);
    assert.throws(() => validateInput(input, { ...expanded, outputBytes: 159 }), /bounds/);
    const stateful = { ...expanded, stateBytes: 4 };
    assert.throws(() => applyPayload(input, Buffer.alloc(8, 1), stateful), /state must start/);
    assert.doesNotThrow(() => applyPayload(input, Buffer.from([1, 2, 0, 0, 0, 0]), stateful));
});
