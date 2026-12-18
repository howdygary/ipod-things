// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import test from 'node:test';
import { sha256 } from './disk-head.mjs';
import { readFirmwareLayout } from './firmware-layout.mjs';
import { dumpOf, patchedOsos, syntheticDrive, syntheticMacDrive } from './fixtures.mjs';
import { makePlan } from './make-plan.mjs';

const synthetic = stock => ({ baselineSha256: sha256(stock), createdAt: 'test' });

test('moves rsrc into free space; aupd, the hibernation area and the partition table stay put', () => {
    for (const sectorSize of [512, 2048]) {
        const fixture = syntheticDrive({ sectorSize, hibe: 0x2000, slackBytes: 0x4000 });
        const { dump, record } = dumpOf(fixture);
        const { stock, patched, report } = patchedOsos(fixture);
        const { plan, final } = makePlan(dump, record, patched, { report, allow2048: true, ...synthetic(stock) });
        assert.equal(plan.strategy, 'move rsrc');
        assert.equal(plan.partitionTable, false);
        assert.deepEqual(plan.stages.map(stage => stage.stage), [1, 2]);
        const start = fixture.firmwareStart;
        const [osos, , aupd, hibe] = fixture.images;
        const kept = [start + aupd.devOffset, start + fixture.base + hibe.devOffset + hibe.length];
        assert(plan.steps.every(step => step.lba !== 0 && ((step.lba + 1) * sectorSize <= kept[0] || step.lba * sectorSize >= kept[1])),
            'No write may touch aupd, the boot page or the hibernation image');
        const directory = Math.floor((start + 0x4200) / sectorSize);
        for (const stage of [1, 2]) assert.equal(plan.steps.filter(step => step.stage === stage).at(-1).lba, directory);
        // Stage 2 writes the OSOS bytes past the old image (unreferenced by then) before its hook words.
        const order = plan.steps.filter(step => step.stage === 2).map(step => step.lba);
        const content = start + fixture.base + osos.devOffset;
        const [hook, payload] = [content + 0x100, content + osos.length].map(at => order.indexOf(Math.floor(at / sectorSize)));
        assert(payload >= 0 && payload < hook);
        const layout = readFirmwareLayout(final.subarray(start, start + fixture.firmwareBytes), { sectorSize });
        assert.deepEqual(layout.problems, []);
        assert.equal(layout.osos.sha256, sha256(patched));
        const rsrc = layout.images.find(image => image.tag === 'rsrc');
        assert.equal(rsrc.checksumStatus, 'ok');
        assert(rsrc.devOffset >= fixture.base + hibe.devOffset + hibe.length, 'rsrc lands after the hibernation image');
        assert.equal(plan.after.sha256, sha256(final));
    }
});

test('shift grows partition 0 only with --allow-partition-table, and writes LBA 0 last', () => {
    const fixture = syntheticDrive({ slackBytes: 0, gapSectors: 8 });
    const { dump, record } = dumpOf(fixture);
    const { stock, patched, report } = patchedOsos(fixture);
    assert.throws(() => makePlan(dump, record, patched, { report, ...synthetic(stock) }), /--allow-partition-table/);
    const { plan } = makePlan(dump, record, patched, { report, allowPartitionTable: true, ...synthetic(stock) });
    assert.equal(plan.strategy, 'shift');
    assert.equal(plan.partitionTable, true);
    assert.equal(plan.grownSectors, 4);
    assert.equal(plan.steps.at(-1).lba, 0);
    assert.equal(plan.steps.filter(step => step.lba === 0).length, 1);
});

test('refuses unknown firmware, builds that differ from their report, and 2048-byte sectors without the flag', () => {
    const fixture = syntheticDrive({ slackBytes: 0x4000 });
    const { dump, record } = dumpOf(fixture);
    const { stock, patched, report } = patchedOsos(fixture);
    assert.throws(() => makePlan(dump, record, patched, { report }), /not the accepted baseline/);
    const unlisted = Buffer.from(patched);
    unlisted.writeUInt32LE(0x12345678, 0x300);
    assert.throws(() => makePlan(dump, record, unlisted, { report: { ...report, outputSha256: sha256(unlisted) }, ...synthetic(stock) }),
        /outside the words its report lists/);
    assert.throws(() => makePlan(dump, record, unlisted, { report, ...synthetic(stock) }), /does not match its build report/);
    const large = syntheticDrive({ sectorSize: 2048, slackBytes: 0x4000 });
    const big = dumpOf(large);
    const build = patchedOsos(large);
    assert.throws(() => makePlan(big.dump, big.record, build.patched, synthetic(build.stock)), /2048-byte sectors/);
    const odd = patchedOsos(large, { extra: 0x600 });
    assert.throws(() => makePlan(big.dump, big.record, odd.patched, { allow2048: true, ...synthetic(odd.stock) }),
        /osos would not start and end on 2048-byte sector boundaries/);
});

test('accepts the UI words a build report lists (a data entry may keep a word) and refuses any other', () => {
    const fixture = syntheticDrive({ slackBytes: 0x4000 });
    const { dump, record } = dumpOf(fixture);
    const { stock, patched, report } = patchedOsos(fixture);
    const hex = n => `0x${(n >>> 0).toString(16)}`;
    const ui = Buffer.from(patched);
    ui.writeUInt32LE(0x7368d4, 0x300);                         // a vtable word now points into the payload
    ui.writeUInt32LE(0x3fe20c, 0x400);                         // a resource entry: new offset, same size
    const uiReport = {
        ...report, outputSha256: sha256(ui),
        ui: { sites: [
            { at: hex(0x300), kind: 'word', was: [hex(stock.readUInt32LE(0x300))], now: [hex(0x7368d4)] },
            { at: hex(0x400), kind: 'data', was: [hex(stock.readUInt32LE(0x400)), hex(stock.readUInt32LE(0x404))],
                now: [hex(0x3fe20c), hex(stock.readUInt32LE(0x404))] },
        ] },
    };
    const { plan } = makePlan(dump, record, ui, { report: uiReport, ...synthetic(stock) });
    assert.equal(plan.osos.to, sha256(ui));
    const stray = Buffer.from(ui);
    stray.writeUInt32LE(0x1, 0x404);                           // the size word changed too, unlisted
    assert.throws(() => makePlan(dump, record, stray, { report: { ...uiReport, outputSha256: sha256(stray) }, ...synthetic(stock) }),
        /outside the words its report lists/);
    const doubled = { ...uiReport, ui: { sites: [...uiReport.ui.sites, uiReport.ui.sites[0]] } };
    assert.throws(() => makePlan(dump, record, ui, { report: doubled, ...synthetic(stock) }), /lists a word twice/);
});

test('refuses when there is no room, rather than writing into the hibernation area or the music volume', () => {
    const cases = [
        [{ hibe: 0x2000, slackBytes: 0 }, /hibernation area \(directory entry\)/],
        [{ cleared: true, tail: Buffer.from('booting!'), slackBytes: 0x800 }, /hibernation area \(cleared directory slot\)/],
        [{ tail: Buffer.from('hotstuff'), slackBytes: 0x800 }, /hibernation area \(data after the last image\)/],
        [{ slackBytes: 0, gapSectors: 1 }, /Grown firmware partition would overlap data/],
        [{ sectorSize: 2048, slackBytes: 0 }, /only implemented for 512-byte sectors/],
    ];
    for (const [options, message] of cases) {
        const fixture = syntheticDrive(options);
        const { dump, record } = dumpOf(fixture);
        const { stock, patched, report } = patchedOsos(fixture);
        assert.throws(() => makePlan(dump, record, patched, { report, allowPartitionTable: true, allow2048: true, ...synthetic(stock) }),
            error => /Not enough room/.test(error.message) && message.test(error.message));
    }
});

test('refuses a dump that changed, a Mac dump, and plans over the size limit', () => {
    const fixture = syntheticDrive({ slackBytes: 0x4000 });
    const { dump, record } = dumpOf(fixture);
    const { stock, patched, report } = patchedOsos(fixture);
    const changed = Buffer.from(dump);
    changed[0x5000] ^= 1;
    assert.throws(() => makePlan(changed, record, patched, { report, ...synthetic(stock) }), /does not match its record/);
    const mac = Buffer.from(dump);
    mac.write('ER', 0, 'latin1');
    assert.throws(() => makePlan(mac, { ...record, head: { ...record.head, sha256: sha256(mac) } }, patched, synthetic(stock)), /APM block size/);
    assert.throws(() => makePlan(dump, record, patched, { report, maxBytes: 4 * 512, ...synthetic(stock) }), /the limit is/);
});

test('Mac backup support never enables a GaryOS installation plan, even with both override flags', () => {
    const fixture = syntheticMacDrive({ slackBytes: 0x4000 });
    const { dump, record } = dumpOf(fixture);
    const { stock, patched, report } = patchedOsos(fixture);
    assert.throws(() => makePlan(dump, record, patched, {
        report, allowPartitionTable: true, allow2048: true, ...synthetic(stock),
    }), /Mac-formatted APM dumps are read-only/);
});

/** The dump of a drive whose head is a plan's result: the iPod after that plan was written. */
function installedDump(fixture, final) {
    const drive = Buffer.from(fixture.drive);
    final.copy(drive);
    return dumpOf({ ...fixture, drive });
}

function upgradeFixture() {
    const fixture = syntheticDrive({ hibe: 0x2000, slackBytes: 0x4000 });
    const first = patchedOsos(fixture);
    const { dump, record } = dumpOf(fixture);
    const installedHead = makePlan(dump, record, first.patched, { report: first.report, ...synthetic(first.stock) }).final;
    return { fixture, first, installedHead, now: installedDump(fixture, installedHead), installed: { osos: first.patched, report: first.report, stock: first.stock } };
}

test('upgrades an installed build in place, proven against the stock OSOS; rsrc, aupd and the hibernation area stay put', () => {
    const { fixture, first, installedHead, now, installed } = upgradeFixture();
    const next = patchedOsos(fixture, { extra: 0xa00 });
    const { plan, final } = makePlan(now.dump, now.record, next.patched, { report: next.report, installed, ...synthetic(first.stock) });
    assert.equal(plan.strategy, 'in place');
    assert.equal(plan.partitionTable, false);
    assert.deepEqual(plan.osos, { from: sha256(first.patched), to: sha256(next.patched), bytes: next.patched.length, sites: 2 });
    const start = fixture.firmwareStart;
    const [before, after] = [installedHead, final].map(head => readFirmwareLayout(head.subarray(start, start + fixture.firmwareBytes), { sectorSize: 512 }));
    assert.deepEqual(after.problems, []);
    assert.equal(after.osos.sha256, sha256(next.patched));
    for (const tag of ['rsrc', 'aupd', 'hibe']) {
        const [was, is] = [before, after].map(layout => layout.images.find(image => image.tag === tag));
        assert.equal(is.devOffset, was.devOffset, `${tag} stays put`);
    }
    assert.equal(plan.steps.at(-1).lba, Math.floor((start + 0x4200) / 512), 'The directory is written last');
});

test('refuses an upgrade it cannot prove or fit', () => {
    const { fixture, first, now, installed } = upgradeFixture();
    const next = patchedOsos(fixture, { extra: 0xa00 });
    const upgrade = (options, patched = next.patched) =>
        makePlan(now.dump, now.record, patched, { report: next.report, installed, ...synthetic(first.stock), ...options });
    assert.throws(() => upgrade({ installed: null }), /not the accepted baseline.*--installed-build/);
    const wrongStock = Buffer.from(first.stock);
    wrongStock[0] ^= 1;
    assert.throws(() => upgrade({ installed: { ...installed, stock: wrongStock } }), /not Apple's accepted baseline/);
    const other = patchedOsos(fixture, { extra: 0x400 });
    assert.throws(() => upgrade({ installed: { ...installed, osos: other.patched, report: other.report } }), /not the installed build given/);
    assert.throws(() => upgrade({ installed: { ...installed, report: { ...first.report, outputSha256: sha256(other.patched) } } }),
        /does not match its build report/);
    const big = patchedOsos(fixture, { extra: 0x2000 });
    assert.throws(() => upgrade({ report: big.report }, big.patched), /must fit in place.*aupd/);
});
