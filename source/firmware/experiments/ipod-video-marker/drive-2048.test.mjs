// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import test from 'node:test';
import { build2048, DATA_LBA, DEFAULT_SECTORS, FIRMWARE_LBA, HIBERNATION_BYTES, UNIT } from './drive-2048.mjs';
import { memoryDisk, readLayout } from './virtual-disk.mjs';

const sha256 = bytes => createHash('sha256').update(bytes).digest('hex');
const sum = bytes => bytes.reduce((total, byte) => (total + byte) >>> 0, 0);

// A make-disk style 512-byte drive: partition 0 at LBA 63, osos, rsrc and aupd each one 512-byte
// header past its offset, back to back.
function source() {
    const disk = Buffer.alloc(0x20000);
    disk.writeUInt16LE(0xaa55, 510);
    disk.writeUInt32LE(63, 446 + 8);
    disk.writeUInt32LE(128, 446 + 12);
    disk[462 + 4] = 0x0b;
    disk.writeUInt32LE(200, 462 + 8);
    disk.writeUInt32LE(56, 462 + 12);
    const base = 63 * 512;
    const contents = {
        osos: Buffer.from(Array.from({ length: 0xa00 }, (_, i) => (i * 13) & 0xff)),
        rsrc: Buffer.alloc(0x600, 2),
        aupd: Buffer.alloc(0x400, 3),
    };
    let dev = 0x4400;
    Object.entries(contents).forEach(([tag, content], index) => {
        const at = base + 0x4200 + index * 40;
        disk.write('!ATA', at, 'latin1');
        Buffer.from(tag, 'latin1').reverse().copy(disk, at + 4);
        disk.writeUInt32LE(dev, at + 12);
        disk.writeUInt32LE(content.length, at + 16);
        disk.writeUInt32LE(tag === 'aupd' ? 0x1234 : sum(content), at + 28);
        content.copy(disk, base + dev + 0x200);
        dev += 0x200 + content.length;
    });
    return { disk: memoryDisk(disk), contents };
}

// The 2 GiB output drive, holding only the 1 MiB chunks that were written with something non-zero.
function sparseDisk(size) {
    const CHUNK = 1 << 20, chunks = new Map();
    const each = (position, length, fn) => {
        for (let done = 0; done < length;) {
            const index = Math.floor((position + done) / CHUNK), offset = (position + done) % CHUNK;
            const n = Math.min(CHUNK - offset, length - done);
            fn(index, offset, n, done);
            done += n;
        }
    };
    return {
        size,
        read(position, length) {
            assert(position >= 0 && position + length <= size, 'Short read');
            const out = Buffer.alloc(length);
            each(position, length, (index, offset, n, done) => chunks.get(index)?.copy(out, done, offset, offset + n));
            return out;
        },
        write(position, bytes) {
            assert(position >= 0 && position + bytes.length <= size, 'Short write');
            each(position, bytes.length, (index, offset, n, done) => {
                const part = bytes.subarray(done, done + n);
                if (!chunks.has(index)) {
                    if (part.every(byte => byte === 0)) return;
                    chunks.set(index, Buffer.alloc(CHUNK));
                }
                part.copy(chunks.get(index), offset);
            });
        },
    };
}

test('counts the partition table and FAT32 in 2048-byte sectors and re-lays the images at base 0x800', () => {
    const { disk, contents } = source();
    const out = sparseDisk(DEFAULT_SECTORS * UNIT);
    const report = build2048(disk, out);
    const mbr = out.read(0, 512);
    assert.equal(mbr.readUInt16LE(510), 0xaa55);
    assert.deepEqual([mbr[446 + 4], mbr.readUInt32LE(446 + 8), mbr.readUInt32LE(446 + 12)],
        [0x00, FIRMWARE_LBA, DATA_LBA - FIRMWARE_LBA - 1]);
    assert.deepEqual([mbr[462 + 4], mbr.readUInt32LE(462 + 8), mbr.readUInt32LE(462 + 12)],
        [0x0b, DATA_LBA, DEFAULT_SECTORS - DATA_LBA]);

    // Apple's rule: the next image starts at the 2048-aligned end of the one before.
    const layout = readLayout(out);
    assert.equal(layout.unit, 2048);
    assert.equal(layout.header, 0x800);
    assert.deepEqual(layout.images.map(image => image.devOffset), [0x4800, 0x6000, 0x7000]);
    for (const image of layout.images)
        assert(out.read(layout.base + image.devOffset + 0x800, image.length).equals(contents[image.tag]));
    assert.equal(report.osos.sha256, sha256(contents.osos));
    assert.equal(report.bootPage, null);
    assert(report.firmwarePartition.freeBytesAfterImages > 60 * 1024 * 1024);

    const boot = out.read(DATA_LBA * UNIT, UNIT);
    assert.equal(boot.readUInt16LE(11), 2048);
    assert.equal(boot[13], 8);
    assert.equal(boot.readUInt32LE(32), DEFAULT_SECTORS - DATA_LBA);
    assert.equal(boot.toString('latin1', 82, 90), 'FAT32   ');
    assert.equal(boot.readUInt16LE(510), 0xaa55);
    assert(out.read((DATA_LBA + 6) * UNIT, UNIT).equals(boot));
    const fsinfo = out.read((DATA_LBA + 1) * UNIT, 512);
    assert.equal(fsinfo.toString('latin1', 0, 4), 'RRaA');
    assert.equal(fsinfo.toString('latin1', 484, 488), 'rrAa');
    assert.equal(fsinfo.readUInt32LE(488), report.dataPartition.clusters - 1);
    assert(report.dataPartition.clusters >= 65525);
    const fat = out.read((DATA_LBA + 32) * UNIT, 12);
    assert.deepEqual([fat.readUInt32LE(0), fat.readUInt32LE(4), fat.readUInt32LE(8)],
        [0x0ffffff8, 0x0fffffff, 0x0fffffff]);
});

test('adds the 5.5G boot page and hibernation image, in directory slot 3 or with the slot cleared', () => {
    for (const hibernation of ['image', 'cleared']) {
        const out = sparseDisk(DEFAULT_SECTORS * UNIT);
        const report = build2048(source().disk, out, { hibernation });
        const base = FIRMWARE_LBA * UNIT;
        assert.equal(report.bootPage, '0x8000');
        assert.equal(out.read(base + 0x8000, 8).toString('latin1'), 'booting!');
        assert.equal(out.read(base + 0x8200, 8).toString('latin1'), 'hotstuff');
        assert.deepEqual(report.images[3], {
            tag: 'hibe', devOffset: '0x8800', length: `0x${HIBERNATION_BYTES.toString(16)}`,
            ...(hibernation === 'cleared' ? { cleared: true } : {}),
        });
        assert.equal(out.read(base + 0x800 + 0x8800, 4).readUInt32LE(0), 1);
        assert.deepEqual(readLayout(out).images.map(image => image.tag),
            hibernation === 'image' ? ['osos', 'rsrc', 'aupd', 'hibe'] : ['osos', 'rsrc', 'aupd']);
        assert.equal(report.firmwarePartition.freeBytesAfterImages,
            (DATA_LBA - FIRMWARE_LBA - 1) * UNIT - (0x800 + 0x8800 + HIBERNATION_BYTES));
    }
});

test('refuses a source that is not a 512-byte drive, and an output of the wrong size', () => {
    const out = sparseDisk(DEFAULT_SECTORS * UNIT);
    build2048(source().disk, out);
    assert.throws(() => build2048(out, sparseDisk(DEFAULT_SECTORS * UNIT)), /not a 512-byte drive/);
    assert.throws(() => build2048(source().disk, sparseDisk(1000 * UNIT)), /Output size mismatch/);
});
