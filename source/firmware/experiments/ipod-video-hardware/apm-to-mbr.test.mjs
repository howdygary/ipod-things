// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import test from 'node:test';
import { buildMbrHead, fat32End } from './apm-to-mbr.mjs';
import { memorySource, parseMbr } from './disk-head.mjs';
import { dumpHead } from './dump-head.mjs';
import { syntheticDrive, syntheticMacDrive } from './fixtures.mjs';
import { inspectDump, readDump } from './inspect-head.mjs';

function dumpOf(fixture) {
    const out = path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'ipod-hw-')), 'head.img');
    dumpHead(memorySource(fixture.drive, fixture.sectorSize), out, { sourceInfo: { kind: 'file' } });
    return readDump(out);
}

// Room for a FAT32 partition at 1 MiB, with a hibernation image after aupd like the measured iPod.
const macDrive = (options = {}) => syntheticMacDrive({ hibe: 0x2000, dataSectors: 4096, ...options });

/** The head on a disk, followed by an empty FAT32 volume laid out the way newfs_msdos does it. */
function withFat32(head, diskBytes, { fatSectors = 4, sectorsPerCluster = 8, rootCluster = 2, usedCluster = 0, hidden, rootEntry, fatCopyByte } = {}) {
    const drive = Buffer.alloc(diskBytes);
    head.copy(drive);
    const { data } = parseMbr(drive.subarray(0, 512));
    const start = data.startSector * 512;
    const boot = drive.subarray(start, start + 512);
    Buffer.from([0xeb, 0x58, 0x90]).copy(boot, 0);
    boot.write('BSD  4.4', 3, 'latin1');
    boot.writeUInt16LE(512, 11);
    boot[13] = sectorsPerCluster;
    boot.writeUInt16LE(32, 14);
    boot[16] = 2;
    boot.writeUInt32LE(hidden ?? data.startSector, 28);
    boot.writeUInt32LE(data.sectors, 32);
    boot.writeUInt32LE(fatSectors, 36);
    boot.writeUInt32LE(rootCluster, 44);
    boot.write('FAT32   ', 82, 'latin1');
    boot.writeUInt16LE(0xaa55, 510);
    for (const copy of [0, 1]) {
        const fat = start + (32 + copy * fatSectors) * 512;
        drive.writeUInt32LE(0x0ffffff8, fat);
        drive.writeUInt32LE(0x0fffffff, fat + 4);
        drive.writeUInt32LE(0x0fffffff, fat + 8);
        if (usedCluster) drive.writeUInt32LE(0x0fffffff, fat + usedCluster * 4);
    }
    if (fatCopyByte !== undefined) drive[start + (32 + fatSectors) * 512 + 100] = fatCopyByte;
    const root = start + (32 + 2 * fatSectors) * 512;
    drive.write('IPOD       ', root, 'latin1');
    drive[root + 11] = 0x28;
    if (rootEntry) {
        drive.write('MUSIC      ', root + 32, 'latin1');
        drive[root + 32 + 11] = rootEntry;
    }
    return { drive, endSector: data.startSector + 32 + 2 * fatSectors + sectorsPerCluster };
}

test("a Mac dump becomes an iPod MBR with Apple's firmware in place and free space after it", () => {
    const fixture = macDrive();
    const { dump, record } = dumpOf(fixture);
    const { head, firmwarePartition, dataPartition } = buildMbrHead(dump, record, { dataStartSector: 2048 });
    const firmwareEnd = fixture.firmwareStart + fixture.firmwareBytes;

    assert.equal(head.length, 2048 * 512);
    assert.deepEqual(parseMbr(head.subarray(0, 512)).firmware, { startSector: 63, sectors: 2048 - 63 });
    assert.deepEqual(dataPartition, { startSector: 2048, sectors: record.diskBytes / 512 - 2048, type: '0xb' });
    assert.equal(firmwarePartition.freeBytesAdded, head.length - firmwareEnd);
    assert(head.subarray(fixture.firmwareStart, firmwareEnd).equals(fixture.drive.subarray(fixture.firmwareStart, firmwareEnd)));
    assert(head.subarray(512, fixture.firmwareStart).every(byte => byte === 0), 'The APM map is wiped');
    assert(head.subarray(firmwareEnd).every(byte => byte === 0), 'The added space is free');

    // With an empty FAT32 after it, the toolkit reads it as a Windows-format iPod it can plan for.
    const converted = dumpOf({ drive: withFat32(head, record.diskBytes).drive, sectorSize: 512 });
    const { report } = inspectDump(converted.dump, converted.record);
    assert.equal(report.partitionMap.scheme, 'MBR');
    assert.equal(report.installation.supported, true);
    assert.equal(report.layoutUnderstood, true);
    assert.deepEqual(report.problems, []);
    assert.equal(report.hibernation.source, 'directory entry');
    assert(report.largestFreeRuns[0].bytes >= firmwarePartition.freeBytesAdded);
});

test('refuses dumps and layouts it cannot convert', () => {
    const { dump, record } = dumpOf(macDrive());
    const tampered = Buffer.from(dump);
    tampered[600] ^= 1;
    assert.throws(() => buildMbrHead(tampered, record, { dataStartSector: 2048 }), /does not match its record/);
    for (const dataStartSector of [0, 2047, 3000]) {
        assert.throws(() => buildMbrHead(dump, record, { dataStartSector }), /whole MiB/);
    }
    assert.throws(() => buildMbrHead(dump, record, { dataStartSector: 8192 }), /does not fit/);

    const windows = dumpOf(syntheticDrive({ dataSectors: 4096 }));
    assert.throws(() => buildMbrHead(windows.dump, windows.record, { dataStartSector: 2048 }), /not a Mac-format/);
    const large = dumpOf(macDrive({ sectorSize: 2048, dataSectors: 1024 }));
    assert.throws(() => buildMbrHead(large.dump, large.record, { dataStartSector: 2048 }), /512-byte/);
    const long = dumpOf(macDrive({ slackBytes: 1 << 20, dataSectors: 8192 }));
    assert.throws(() => buildMbrHead(long.dump, long.record, { dataStartSector: 2048 }), /after Apple's firmware partition/);
});

test("the cut for the iPod ends after an empty FAT32 volume's root directory, and only while it is empty", () => {
    const { dump, record } = dumpOf(macDrive());
    const { head } = buildMbrHead(dump, record, { dataStartSector: 2048 });
    const end = options => fat32End(memorySource(withFat32(head, record.diskBytes, options).drive, 512));

    assert.equal(end(), withFat32(head, record.diskBytes).endSector * 512);
    assert.throws(() => end({ usedCluster: 3 }), /in use/);
    assert.throws(() => end({ rootEntry: 0x10 }), /not empty/);
    assert.throws(() => end({ rootEntry: 0x0f }), /not empty/);
    assert.throws(() => end({ rootCluster: 5 }), /first cluster/);
    assert.throws(() => end({ hidden: 63 }), /hidden-sector/);
    assert.throws(() => end({ fatCopyByte: 1 }), /FAT copy 2 differs/);
});
