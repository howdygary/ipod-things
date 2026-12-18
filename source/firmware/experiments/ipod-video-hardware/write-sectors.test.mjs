// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import test from 'node:test';
import { sha256 } from './disk-head.mjs';
import { dumpOf, patchedOsos, syntheticDrive } from './fixtures.mjs';
import { inspectDump, readDump } from './inspect-head.mjs';
import { makePlan, savePlan } from './make-plan.mjs';
import { checkPlan, loadPlan, runPlan, writableTarget } from './write-sectors.mjs';

function memoryTarget(buffer, sectorSize, { failAfter = Infinity } = {}) {
    let writes = 0;
    return {
        size: buffer.length, sectorSize,
        read: (position, length) => Buffer.from(buffer.subarray(position, position + length)),
        write(position, bytes) {
            if (++writes > failAfter) throw new Error('Unplugged');
            bytes.copy(buffer, position);
        },
        flush() {},
        close() {},
    };
}

function planFor(options, planOptions = {}) {
    const fixture = syntheticDrive(options);
    const { dump, record } = dumpOf(fixture);
    const { stock, patched, report } = patchedOsos(fixture);
    const result = makePlan(dump, record, patched, {
        report, baselineSha256: sha256(stock), createdAt: 'test', allow2048: true, ...planOptions,
    });
    const lba0 = result.plan.partitionTable ? Buffer.from(dump.subarray(0, record.sectorSize)) : null;
    const bundle = checkPlan({ plan: result.plan, oldBytes: result.oldBytes, newBytes: result.newBytes, lba0 }, dump, record);
    return { fixture, dump, record, result, bundle, patched };
}

test('checks by default, applies with write, and restores the disk byte for byte', () => {
    for (const sectorSize of [512, 2048]) {
        const { fixture, dump, record, result, bundle } = planFor({ sectorSize, hibe: 0x2000, slackBytes: 0x4000 });
        const disk = Buffer.from(fixture.drive);
        const target = memoryTarget(disk, sectorSize);
        const checked = runPlan(target, bundle, dump, record, { allow2048: true });
        assert.deepEqual([checked.written, checked.pending], [0, result.plan.steps.length]);
        assert(disk.equals(fixture.drive), 'Checking writes nothing');
        assert.equal(runPlan(target, bundle, dump, record, { allow2048: true, write: true }).written, result.plan.steps.length);
        assert(disk.subarray(0, dump.length).equals(result.final));
        assert(disk.subarray(dump.length).equals(fixture.drive.subarray(dump.length)), 'The music volume is untouched');
        assert.throws(() => runPlan(target, bundle, dump, record, { allow2048: true, write: true }), /already written/);
        runPlan(target, bundle, dump, record, { allow2048: true, write: true, restore: true });
        assert(disk.equals(fixture.drive));
    }
});

test('a plan that rewrites LBA 0 needs --allow-partition-table and the saved sector 0', () => {
    const { fixture, dump, record, bundle } = planFor({ slackBytes: 0, gapSectors: 8 }, { allowPartitionTable: true });
    const disk = Buffer.from(fixture.drive);
    const target = memoryTarget(disk, 512);
    assert.throws(() => runPlan(target, bundle, dump, record, { write: true }), /--allow-partition-table/);
    assert.throws(() => runPlan(target, { ...bundle, lba0: null }, dump, record, { write: true, allowPartitionTable: true }), /lba0-original\.bin/);
    assert(disk.equals(fixture.drive));
    runPlan(target, bundle, dump, record, { write: true, allowPartitionTable: true });
    assert.equal(disk.readUInt32LE(446 + 12), fixture.firmwareBytes / 512 + 3);
    runPlan(target, bundle, dump, record, { write: true, restore: true, allowPartitionTable: true });
    assert(disk.equals(fixture.drive));
});

test('writes nothing to a different disk, a changed disk, or with a mismatched or tampered plan', () => {
    const { fixture, dump, record, result, bundle } = planFor({ slackBytes: 0x4000 });
    const other = planFor({ slackBytes: 0x4000, gapSectors: 5 });
    assert.throws(() => checkPlan(bundle, other.dump, other.record), /different dump/);
    const tampered = Buffer.from(bundle.newBytes);
    tampered[10] ^= 1;
    assert.throws(() => checkPlan({ ...bundle, newBytes: tampered }, dump, record), /does not match its bytes/);

    const changed = Buffer.from(fixture.drive);
    changed[result.plan.steps[3].lba * 512 + 7] ^= 1;
    const snapshot = Buffer.from(changed);
    assert.throws(() => runPlan(memoryTarget(changed, 512), bundle, dump, record, { write: true }), /changed since the dump/);
    assert.throws(() => runPlan(memoryTarget(changed, 512), bundle, dump, record, { write: true, restore: true }), /Something other than this plan/);
    assert(changed.equals(snapshot));

    const otherDisk = Buffer.from(fixture.drive);
    otherDisk[100] ^= 1;
    assert.throws(() => runPlan(memoryTarget(otherDisk, 512), bundle, dump, record, { write: true }), /Sector 0 differs/);
    assert.throws(() => runPlan(memoryTarget(Buffer.concat([fixture.drive, Buffer.alloc(512)]), 512), bundle, dump, record, { write: true }),
        /The disk is \d+ bytes/);
    assert.throws(() => runPlan(memoryTarget(Buffer.from(fixture.drive), 2048), bundle, dump, record, { write: true }), /2048-byte sectors; the dump has 512/);
    const large = planFor({ sectorSize: 2048, slackBytes: 0x4000 });
    assert.throws(() => runPlan(memoryTarget(Buffer.from(large.fixture.drive), 2048), large.bundle, large.dump, large.record, { write: true }),
        /--allow-2048-sectors/);
});

test('an interrupted write is refused for re-applying but restores cleanly', () => {
    const { fixture, dump, record, result, bundle } = planFor({ hibe: 0x2000, slackBytes: 0x4000 });
    const firstStage = result.plan.steps.filter(step => step.stage === 1).length;
    for (const failAfter of [5, firstStage, firstStage + 2]) {
        const disk = Buffer.from(fixture.drive);
        assert.throws(() => runPlan(memoryTarget(disk, 512, { failAfter }), bundle, dump, record, { write: true }), /Unplugged/);
        assert(!disk.equals(fixture.drive));
        assert.throws(() => runPlan(memoryTarget(disk, 512), bundle, dump, record, { write: true }), /changed since the dump/);
        runPlan(memoryTarget(disk, 512), bundle, dump, record, { write: true, restore: true });
        assert(disk.equals(fixture.drive), `restore after ${failAfter} writes`);
    }
});

test('saved plans load, run on an image file, and their planned layout inspects cleanly', () => {
    const { fixture, dump, record, result, patched } = planFor({ hibe: 0x2000, slackBytes: 0x4000 });
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ipod-hw-'));
    const folder = savePlan(path.join(dir, 'plan'), result, dump, record);
    assert.deepEqual(fs.readdirSync(folder).sort(), ['after.img', 'after.img.json', 'new-sectors.bin', 'old-sectors.bin', 'plan.json']);
    assert.throws(() => savePlan(path.join(dir, 'plan'), result, dump, record), /already exists/);
    const planned = readDump(path.join(folder, 'after.img'));
    const { report } = inspectDump(planned.dump, planned.record);
    assert.equal(report.layoutUnderstood, true);
    assert.equal(report.osos.sha256, sha256(patched));

    const image = path.join(dir, 'device.img');
    fs.writeFileSync(image, fixture.drive);
    const bundle = loadPlan(folder, dump, record);
    for (const restore of [false, true]) {
        const target = writableTarget(image, { sectorSize: 512, kind: 'file' });
        try {
            runPlan(target, bundle, dump, record, { write: true, restore });
        } finally {
            target.close();
        }
    }
    assert(fs.readFileSync(image).equals(fixture.drive));

    const grow = planFor({ slackBytes: 0, gapSectors: 8 }, { allowPartitionTable: true });
    const growFolder = savePlan(path.join(dir, 'grow'), grow.result, grow.dump, grow.record);
    assert(fs.readFileSync(path.join(growFolder, 'lba0-original.bin')).equals(grow.dump.subarray(0, 512)));
});
