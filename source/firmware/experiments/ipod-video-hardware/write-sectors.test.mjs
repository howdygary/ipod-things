// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import test from 'node:test';
import { sha256 } from './disk-head.mjs';
import { dumpOf, patchedOsos, syntheticDrive, syntheticMacDrive } from './fixtures.mjs';
import { inspectDump, readDump } from './inspect-head.mjs';
import { makePlan, savePlan } from './make-plan.mjs';
import { checkPlan, loadPlan, runPlan, writableTarget } from './write-sectors.mjs';

function memoryTarget(buffer, sectorSize, { failAfter = Infinity, tearBytes = 0 } = {}) {
    let writes = 0;
    return {
        size: buffer.length, sectorSize,
        read: (position, length) => Buffer.from(buffer.subarray(position, position + length)),
        write(position, bytes) {
            if (++writes > failAfter) {
                // A cut-off write may land part of the sector before it stops.
                bytes.subarray(0, tearBytes).copy(buffer, position);
                throw new Error('Unplugged');
            }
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

test('APM backups cannot load, check, apply or restore a write plan', () => {
    const fixture = syntheticMacDrive();
    const { dump, record } = dumpOf(fixture);
    const { bundle } = planFor({ slackBytes: 0x4000 });
    assert.throws(() => loadPlan('nonexistent-plan', dump, record), /Mac-formatted APM dumps are read-only/);
    assert.throws(() => checkPlan(bundle, dump, record), /Mac-formatted APM dumps are read-only/);
    const target = {
        read() { assert.fail('A Mac dump must be refused before touching the target'); },
        write() { assert.fail('A Mac dump must never authorize writes'); },
    };
    for (const restore of [false, true]) {
        assert.throws(() => runPlan(target, bundle, dump, record, {
            write: true, restore, allow2048: true, allowPartitionTable: true,
        }), /Mac-formatted APM dumps are read-only/);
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
    assert.equal(disk.readUInt32LE(446 + 12), fixture.firmwareBytes / 512 + 4);
    assert.throws(() => runPlan(target, bundle, dump, record, { write: true, allowPartitionTable: true }), /already written/);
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
    assert.throws(() => runPlan(memoryTarget(changed, 512), bundle, dump, record, { write: true }), /changed since the backup/);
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

test('erased flash (0xFF) counts as free space, and restoring puts it back', () => {
    for (const hibe of [0, 0x2000]) {
        const { fixture, dump, record, result, bundle } = planFor({ hibe, slackBytes: 0x4000, slackFill: 0xff });
        assert.equal(result.plan.strategy, 'move rsrc');
        const disk = Buffer.from(fixture.drive);
        runPlan(memoryTarget(disk, 512), bundle, dump, record, { write: true });
        runPlan(memoryTarget(disk, 512), bundle, dump, record, { write: true, restore: true });
        assert(disk.equals(fixture.drive));
    }
});

test('the hibernation area is the iPod\'s; any other change since the backup stops before writing', () => {
    const { fixture, dump, record, bundle } = planFor({ hibe: 0x2000, slackBytes: 0x4000 });
    const hibe = fixture.images[3];
    const ram = fixture.firmwareStart + fixture.base + hibe.devOffset + 0x900;
    const disk = Buffer.from(fixture.drive);
    disk[ram] ^= 0x55;
    const hibernated = Buffer.from(disk);
    runPlan(memoryTarget(disk, 512), bundle, dump, record, { write: true });
    disk[ram + 1] ^= 0x55;
    runPlan(memoryTarget(disk, 512), bundle, dump, record, { write: true, restore: true });
    hibernated[ram + 1] ^= 0x55;
    assert(disk.equals(hibernated), 'Everything is restored and the iPod\'s hibernation bytes are kept');

    // A sector the plan never writes: the old rsrc area past the new OSOS, which stage 1 relies on.
    const stale = fixture.firmwareStart + fixture.base + fixture.images[1].devOffset + 0x700;
    const changed = Buffer.from(fixture.drive);
    changed[stale] ^= 1;
    const snapshot = Buffer.from(changed);
    assert.throws(() => runPlan(memoryTarget(changed, 512), bundle, dump, record, { write: true }),
        new RegExp(`changed since the backup \\(first at LBA ${Math.floor(stale / 512)}\\)`));
    assert(changed.equals(snapshot));
    const applied = Buffer.from(fixture.drive);
    runPlan(memoryTarget(applied, 512), bundle, dump, record, { write: true });
    applied[fixture.firmwareStart + fixture.base + fixture.images[2].devOffset] ^= 1;
    assert.throws(() => runPlan(memoryTarget(applied, 512), bundle, dump, record, { write: true, restore: true }), /never writes, differs from the backup/);
});

test('restoring keeps what the iPod wrote into its own directory entries', () => {
    const { fixture, dump, record, bundle } = planFor({ hibe: 0x2000, slackBytes: 0x4000 });
    const disk = Buffer.from(fixture.drive);
    runPlan(memoryTarget(disk, 512), bundle, dump, record, { write: true });
    // As iPod5.5Firm saw after a flash: the hibe slot cleared and aupd's load address set.
    const directory = fixture.firmwareStart + 0x4200;
    disk.fill(0, directory + 3 * 40, directory + 3 * 40 + 36);
    disk.writeUInt32LE(0xffffffff, directory + 3 * 40 + 36);
    disk.writeUInt32LE(0x10000000, directory + 2 * 40 + 36);
    const owned = Buffer.from(disk.subarray(directory + 2 * 40, directory + 4 * 40));
    assert.throws(() => runPlan(memoryTarget(disk, 512), bundle, dump, record, { write: true }), /changed since the backup|already written/);
    const result = runPlan(memoryTarget(disk, 512), bundle, dump, record, { write: true, restore: true });
    assert.equal(result.keptIpodChanges, true);
    assert(disk.subarray(directory + 2 * 40, directory + 4 * 40).equals(owned), 'The iPod\'s own fields are kept');
    const expected = Buffer.from(fixture.drive);
    owned.copy(expected, directory + 2 * 40);
    assert(disk.equals(expected), 'Everything else is back to the original');
});

test('a write cut off inside a sector restores, but only at the sector being written', () => {
    const { fixture, dump, record, result, bundle } = planFor({ sectorSize: 2048, hibe: 0x2000, slackBytes: 0x8000 });
    const tears = step => !result.oldBytes.subarray(step * 2048, step * 2048 + 512).equals(result.newBytes.subarray(step * 2048, step * 2048 + 512));
    const candidates = [1, 2].map(stage => result.plan.steps.findIndex((step, index) => step.stage === stage && tears(index)));
    assert(candidates.every(index => index >= 0));
    for (const index of candidates) {
        const disk = Buffer.from(fixture.drive);
        assert.throws(() => runPlan(memoryTarget(disk, 2048, { failAfter: index, tearBytes: 512 }), bundle, dump, record, { write: true, allow2048: true }), /Unplugged/);
        const lba = result.plan.steps[index].lba;
        const torn = disk.subarray(lba * 2048, (lba + 1) * 2048);
        assert(!torn.equals(result.oldBytes.subarray(index * 2048, (index + 1) * 2048)) && !torn.equals(result.newBytes.subarray(index * 2048, (index + 1) * 2048)));
        runPlan(memoryTarget(disk, 2048), bundle, dump, record, { write: true, restore: true, allow2048: true });
        assert(disk.equals(fixture.drive), `restore after a write torn at step ${index}`);
    }
    // A damaged sector anywhere else is not a torn write: refuse.
    const disk = Buffer.from(fixture.drive);
    assert.throws(() => runPlan(memoryTarget(disk, 2048, { failAfter: 2 }), bundle, dump, record, { write: true, allow2048: true }), /Unplugged/);
    const later = result.plan.steps.slice(3).find(step => result.plan.steps.filter(other => other.lba === step.lba).length === 1);
    disk[later.lba * 2048 + 3] ^= 0xff;
    assert.throws(() => runPlan(memoryTarget(disk, 2048), bundle, dump, record, { write: true, restore: true, allow2048: true }),
        /hold something this plan never writes/);
});

test('an interrupted write is refused for re-applying but restores cleanly', () => {
    const { fixture, dump, record, result, bundle } = planFor({ hibe: 0x2000, slackBytes: 0x4000 });
    const firstStage = result.plan.steps.filter(step => step.stage === 1).length;
    // Before and after each stage's directory write, and inside stage 2.
    for (const failAfter of [1, firstStage - 1, firstStage, firstStage + 2, result.plan.steps.length - 1]) {
        const disk = Buffer.from(fixture.drive);
        assert.throws(() => runPlan(memoryTarget(disk, 512, { failAfter }), bundle, dump, record, { write: true }), /Unplugged/);
        assert(!disk.equals(fixture.drive));
        assert.throws(() => runPlan(memoryTarget(disk, 512), bundle, dump, record, { write: true }), /changed since the backup/);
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
