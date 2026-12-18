// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import test from 'node:test';
import { inspectLayout, memoryDisk, readLayout, replaceOsos } from './virtual-disk.mjs';

const hash = bytes => createHash('sha256').update(bytes).digest('hex');
const sum = bytes => bytes.reduce((total, byte) => (total + byte) >>> 0, 0);
const BASE = 512;

// Firmware partition at LBA 1 holding osos/rsrc/aupd back to back; data partition at LBA 48.
function fixture() {
    const disk = Buffer.alloc(0x8000);
    disk.writeUInt16LE(0xaa55, 510);
    disk.writeUInt32LE(1, 446 + 8);
    disk.writeUInt32LE(41, 446 + 12);
    disk[462 + 4] = 0x0b;
    disk.writeUInt32LE(48, 462 + 8);
    disk.writeUInt32LE(16, 462 + 12);
    disk.fill(0x5a, 48 * 512);
    const osos = Buffer.from(Array.from({ length: 0x400 }, (_, i) => i & 0xff));
    const images = [['osos', 0x4400, osos], ['rsrc', 0x4a00, Buffer.alloc(0x200, 2)],
        ['aupd', 0x4e00, Buffer.alloc(0x200, 3)]];
    images.forEach(([tag, devOffset, content], index) => {
        const at = BASE + 0x4200 + index * 40;
        disk.write('!ATA', at, 'latin1');
        Buffer.from(tag, 'latin1').reverse().copy(disk, at + 4);
        disk.writeUInt32LE(devOffset, at + 12);
        disk.writeUInt32LE(content.length, at + 16);
        disk.writeUInt32LE(tag === 'aupd' ? 0x1234 : sum(content), at + 28);
        disk.fill(0xe0 + index, BASE + devOffset, BASE + devOffset + 0x200);
        content.copy(disk, BASE + devOffset + 0x200);
    });
    return { disk, osos };
}

// The same three images on a 2048-byte drive: partition 0 at LBA 1, each image one 2048-byte header
// past its 2048-aligned offset, the partition exactly full and the data partition at LBA 24.
function fixture2048() {
    const unit = 2048, disk = Buffer.alloc(32 * unit);
    disk.writeUInt16LE(0xaa55, 510);
    disk.writeUInt32LE(1, 446 + 8);
    disk.writeUInt32LE(15, 446 + 12);
    disk[462 + 4] = 0x0b;
    disk.writeUInt32LE(24, 462 + 8);
    disk.writeUInt32LE(8, 462 + 12);
    disk.fill(0x5a, 24 * unit);
    const osos = Buffer.from(Array.from({ length: 0x800 }, (_, i) => (i * 7) & 0xff));
    const images = [['osos', 0x4800, osos], ['rsrc', 0x5800, Buffer.alloc(0x800, 2)],
        ['aupd', 0x6800, Buffer.alloc(0x800, 3)]];
    images.forEach(([tag, devOffset, content], index) => {
        const at = unit + 0x4200 + index * 40;
        disk.write('!ATA', at, 'latin1');
        Buffer.from(tag, 'latin1').reverse().copy(disk, at + 4);
        disk.writeUInt32LE(devOffset, at + 12);
        disk.writeUInt32LE(content.length, at + 16);
        disk.writeUInt32LE(tag === 'aupd' ? 0x1234 : sum(content), at + 28);
        disk.fill(0xe0 + index, unit + devOffset, unit + devOffset + 0x800);
        content.copy(disk, unit + devOffset + 0x800);
    });
    return { disk, osos };
}

test('replaces same-size OSOS in place', () => {
    const { disk, osos } = fixture();
    const before = Buffer.from(disk);
    const patched = Buffer.from(osos);
    patched.fill(9, 0x100, 0x110);
    const report = replaceOsos(memoryDisk(disk), patched, { expectedSha256: hash(osos) });
    assert.equal(report.movedBytes, 0);
    assert.equal(report.newFirmwareSectors, 41);
    assert(disk.subarray(BASE + 0x4600, BASE + 0x4a00).equals(patched));
    assert.equal(disk.readUInt32LE(BASE + 0x4200 + 28), sum(patched));
    assert(disk.subarray(BASE + 0x4a00).equals(before.subarray(BASE + 0x4a00)));
});

test('grows OSOS by moving later images into empty space before data', () => {
    const { disk, osos } = fixture();
    const before = Buffer.from(disk);
    const patched = Buffer.concat([osos, Buffer.alloc(0x200, 7)]);
    const report = replaceOsos(memoryDisk(disk), patched, { expectedSha256: hash(osos) });
    assert.equal(report.movedBytes, 0x200);
    assert.equal(disk.readUInt32LE(446 + 12), 42);
    const layout = readLayout(memoryDisk(disk));
    assert.deepEqual(layout.images.map(image => image.devOffset), [0x4400, 0x4c00, 0x5000]);
    assert(disk.subarray(BASE + 0x4c00, BASE + 0x5400)
        .equals(before.subarray(BASE + 0x4a00, BASE + 0x5200)));
    assert(disk.subarray(48 * 512).equals(before.subarray(48 * 512)));
});

test('reads a 2048-byte drive in its units and grows OSOS by whole 2048-byte sectors', () => {
    const { disk, osos } = fixture2048();
    const before = Buffer.from(disk);
    const layout = readLayout(memoryDisk(disk));
    assert.equal(layout.unit, 2048);
    assert.equal(layout.header, 0x800);
    assert.equal(inspectLayout(memoryDisk(disk)).sectorSize, 2048);
    const patched = Buffer.concat([osos, Buffer.alloc(0x200, 7)]);
    const report = replaceOsos(memoryDisk(disk), patched, { expectedSha256: hash(osos) });
    assert.equal(report.sectorSize, 2048);
    assert.equal(report.movedBytes, 0x800);
    assert.equal(report.newFirmwareSectors, 16);
    assert.equal(disk.readUInt32LE(446 + 12), 16);
    assert.deepEqual(readLayout(memoryDisk(disk)).images.map(image => image.devOffset),
        [0x4800, 0x6000, 0x7000]);
    assert(disk.subarray(2048 + 0x6000, 2048 + 0x8000)
        .equals(before.subarray(2048 + 0x5800, 2048 + 0x7800)));
    assert(disk.subarray(24 * 2048).equals(before.subarray(24 * 2048)));
});

test('inspection reports identity and room, and explains refusals', () => {
    const { disk, osos } = fixture();
    const { size, read } = memoryDisk(disk);
    const report = inspectLayout({ size, read });
    assert.equal(report.layoutUnderstood, true);
    assert.deepEqual(report.partitions.map(part => part.type), ['0x0', '0xb']);
    assert.deepEqual(report.images.map(image => image.tag), ['osos', 'rsrc', 'aupd']);
    assert.equal(report.osos.sha256, hash(osos));
    assert.match(report.osos.identity, /^Unknown/);
    assert.equal(report.slackBytesInFirmwarePartition, 0);
    assert.equal(report.sectorsBeforeNextPartition, 6);
    disk.writeUInt32LE(0x200, BASE + 0x4200 + 24);
    const appended = inspectLayout(memoryDisk(disk));
    assert.equal(appended.layoutUnderstood, false);
    assert.match(appended.problem, /appended entry/);
    assert.equal(appended.partitions.length, 2);
});

test('refuses unexpected baselines and unsafe layouts without writing', () => {
    let { disk, osos } = fixture();
    let before = Buffer.from(disk);
    assert.throws(() => replaceOsos(memoryDisk(disk), osos, { expectedSha256: '00' }), /baseline/);
    assert.throws(() => replaceOsos(memoryDisk(disk), Buffer.alloc(0x1600, 1),
        { expectedSha256: hash(osos) }), /overlap data/);
    disk[BASE + 41 * 512] = 1;
    assert.throws(() => replaceOsos(memoryDisk(disk), Buffer.alloc(0x600, 1),
        { expectedSha256: hash(osos) }), /not empty/);
    disk[BASE + 41 * 512] = 0;
    assert(disk.equals(before));
    ({ disk, osos } = fixture());
    disk.writeUInt32LE(0x200, BASE + 0x4200 + 24);
    assert.throws(() => replaceOsos(memoryDisk(disk), osos, { expectedSha256: hash(osos) }),
        /appended entry/);
});
