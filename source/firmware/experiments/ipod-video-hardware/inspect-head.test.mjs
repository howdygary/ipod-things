// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import test from 'node:test';
import { hex, memorySource } from './disk-head.mjs';
import { dumpHead } from './dump-head.mjs';
import { syntheticDrive, syntheticMacDrive } from './fixtures.mjs';
import { inspectDump, readDump } from './inspect-head.mjs';

function dumpOf(fixture) {
    const out = path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'ipod-hw-')), 'head.img');
    dumpHead(memorySource(fixture.drive, fixture.sectorSize), out, { sourceInfo: { kind: 'file' } });
    return readDump(out);
}
const inspect = fixture => {
    const { dump, record } = dumpOf(fixture);
    return inspectDump(dump, record).report;
};

test('512-byte dump: layout, room and free space, and the marker tool agrees', () => {
    const fixture = syntheticDrive();
    const report = inspect(fixture);
    assert.equal(report.layoutUnderstood, true);
    assert.equal(report.imageBase, '0x200');
    assert.deepEqual(report.directory.slice(0, 4).map(slot => slot.tag ?? slot.kind), ['osos', 'rsrc', 'aupd', 'empty']);
    assert.deepEqual(report.directory.slice(0, 3).map(slot => slot.checksum), ['ok', 'ok', 'not checked']);
    assert.match(report.osos.identity, /^Unknown/);
    assert.equal(report.osos.accepted, false);
    assert.deepEqual(report.roomAfterOsos, { bytes: 0, before: 'rsrc' });
    assert.equal(report.hibernation, null);
    assert.deepEqual(report.largestFreeRuns, [{ start: hex(fixture.lastEnd), bytes: 4 * 512 }]);
    assert.deepEqual(report.gapBeforeData, { bytes: 4 * 512, allZero: true });
    assert.equal(report.markerTool.layoutUnderstood, true);
    assert.equal(report.markerTool.slackBytesInFirmwarePartition, 4 * 512);
    assert.equal(report.markerTool.sectorsBeforeNextPartition, 4);
    assert(!JSON.stringify(report).includes(os.tmpdir()), 'The report must not contain paths');
});

test('2048-byte dump with a hibernation entry: image base 0x800 and the area stays reserved', () => {
    const fixture = syntheticDrive({ sectorSize: 2048, hibe: 0x2000 });
    const report = inspect(fixture);
    assert.equal(report.layoutUnderstood, true);
    assert.equal(report.imageBase, '0x800');
    assert.deepEqual(report.directory.slice(0, 4).map(slot => slot.tag), ['osos', 'rsrc', 'aupd', 'hibe']);
    const hibe = fixture.images[3];
    assert.deepEqual(report.hibernation.area, [hex(fixture.lastEnd), hex(0x800 + hibe.devOffset + hibe.length)]);
    assert.equal(report.hibernation.source, 'directory entry');
    assert(report.largestFreeRuns.every(run => parseInt(run.start, 16) >= 0x800 + hibe.devOffset + hibe.length));
    assert.equal(report.markerTool.layoutUnderstood, true);
    assert.equal(report.markerTool.sectorSize, 2048);
});

test('a cleared slot or stale data after the last image is a hibernation area, not free space', () => {
    const cleared = inspect(syntheticDrive({ cleared: true, tail: Buffer.from('booting!'), slackBytes: 0x10000 }));
    assert.equal(cleared.layoutUnderstood, true);
    assert.equal(cleared.directory[3].kind, 'cleared');
    assert.equal(cleared.hibernation.source, 'cleared directory slot');
    assert.deepEqual(cleared.hibernation.markers, ['booting!']);
    assert.deepEqual(cleared.largestFreeRuns, []);
    const stale = inspect(syntheticDrive({ tail: Buffer.from('hotstuff'), slackBytes: 0x10000 }));
    assert.equal(stale.hibernation.source, 'data after the last image');
    assert.deepEqual(stale.largestFreeRuns, []);
});

test('layouts it does not understand are reported, not guessed', () => {
    const cases = [
        [fixture => fixture.drive.write('JUNKJUNK', fixture.firmwareStart + 0x4200 + 5 * 40, 'latin1'), /slot 5 holds an unknown entry/],
        [fixture => { fixture.drive[fixture.firmwareStart + fixture.base + fixture.images[1].devOffset] ^= 1; }, /rsrc checksum/],
        [fixture => fixture.drive.writeUInt32LE(0x200, fixture.firmwareStart + 0x4200 + 24), /appended entry point/],
        [fixture => fixture.drive.writeUInt32LE(0, fixture.firmwareStart + 0x4200 + 28), /OSOS checksum does not reproduce/],
    ];
    for (const [mutate, problem] of cases) {
        const fixture = syntheticDrive();
        mutate(fixture);
        const report = inspect(fixture);
        assert.equal(report.layoutUnderstood, false);
        assert.match(report.problems.join('\n'), problem);
    }
});

test('a dump that does not match its record is refused', () => {
    const { dump, record } = dumpOf(syntheticDrive());
    dump[0x5000] ^= 1;
    assert.throws(() => inspectDump(dump, record), /does not match its record/);
});

test('Mac dumps inspect firmware without pretending the MBR cross-check or installation is supported', () => {
    for (const sectorSize of [512, 2048]) {
        const fixture = syntheticMacDrive({ sectorSize });
        const report = inspect(fixture);
        assert.equal(report.layoutUnderstood, true);
        assert.equal(report.partitionMap.scheme, 'APM');
        assert.equal(report.partitionMap.blockSize, sectorSize);
        assert.equal(report.firmwarePartition.startSector, fixture.firmwareStart / sectorSize);
        assert.equal(report.dataPartition.fsType, 'HFS+');
        assert.equal(report.installation.supported, false);
        assert.match(report.installation.reason, /read-only/i);
        assert.equal(report.markerTool.supported, false);
        assert.deepEqual(report.problems, []);
        assert(!JSON.stringify(report).includes('Private volume name'));
        const { dump, record } = dumpOf(fixture);
        const changedRecord = { ...record, partitionMap: { ...record.partitionMap, blockSize: sectorSize * 2 } };
        assert.throws(() => inspectDump(dump, changedRecord), /format differs/);
    }
});
