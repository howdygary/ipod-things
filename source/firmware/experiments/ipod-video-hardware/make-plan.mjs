// SPDX-License-Identifier: GPL-3.0-only
// H4: the write plan. Puts the music folder sync build into a copy of the dump (osos-install.mjs),
// compares it with the dump sector by sector and saves, for every sector that changes, its LBA and
// its old and new SHA-256, with the old and new bytes. Nothing touches the iPod.
//   node make-plan.mjs --dump C:\ipod-backup\ipod-head.img --build C:\ipod-work\vsync-build --out C:\ipod-backup\plan
//        [--expect-osos-sha256 HASH] [--allow-partition-table] [--allow-2048-sectors]
// An iPod that already runs a GaryOS build is upgraded in place: add the installed build's folder
// and Apple's OSOS it was built from, --installed-build OLD_BUILD --stock-osos package-13.osos.bin.
// The plan folder holds Apple bytes (new-sectors.bin, old-sectors.bin, after.img): keep it private.
import * as fs from 'node:fs';
import * as path from 'node:path';
import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import { Refusal, check, displayPath, hex, mib, newOutputPath, sha256 } from './disk-head.mjs';
import { PACKAGE_13, describeLayout } from './firmware-layout.mjs';
import { claimedRegions, firmwareOf, installOsos } from './osos-install.mjs';
import { dumpGeometry, readDump } from './inspect-head.mjs';

export const TOOL = 'make-plan.mjs 1';
// The sync build moves at most rsrc (5 MiB) and aupd (1 MiB) plus about 100 KiB of OSOS.
export const MAX_PLAN_BYTES = 32 * 1024 * 1024;

const STAGES = {
    'in place': ['The new firmware'],
    'move rsrc': ["rsrc copied into free space and the directory pointed at it: Apple's firmware still runs", 'The new firmware'],
    shift: ['The new firmware, rsrc and aupd moved up and partition 0 grown'],
};

/**
 * The build must change Apple's code only at the words its report lists: the sync's sites, and with UI
 * features (build.mjs --ui) report.ui.sites, whose `was`/`now` are word lists (a resource table entry
 * spans several words and may keep one, such as a size that stays the same).
 */
export function checkBuild(stock, patched, report) {
    check(report.inputSha256 === sha256(stock), "The build was not made from the OSOS on this iPod");
    check(report.outputSha256 === sha256(patched), 'The OSOS file does not match its build report');
    check(patched.length >= stock.length, 'The new OSOS is shorter than Apple\'s');
    const word = value => parseInt(value, 16) >>> 0;
    const words = [
        ...report.sites.map(site => ({ at: parseInt(site.at, 16), was: word(site.was), now: word(site.now) })),
        ...(report.ui?.sites ?? []).flatMap(site => {
            check(Array.isArray(site.was) && Array.isArray(site.now) && site.was.length === site.now.length,
                `UI site ${site.at} lists its words badly`);
            return site.was.map((was, i) => ({ at: parseInt(site.at, 16) + 4 * i, was: word(was), now: word(site.now[i]) }));
        }),
    ];
    check(new Set(words.map(w => w.at)).size === words.length, 'The build report lists a word twice');
    const changed = [];
    for (let at = 0; at + 4 <= stock.length; at += 4) if (stock.readUInt32LE(at) !== patched.readUInt32LE(at)) changed.push(at);
    check(JSON.stringify(changed) === JSON.stringify(words.filter(w => w.was !== w.now).map(w => w.at).sort((a, b) => a - b)),
        "The build changes Apple's code outside the words its report lists");
    for (const site of words) {
        check(stock.readUInt32LE(site.at) === site.was && patched.readUInt32LE(site.at) === site.now, `Patch site ${hex(site.at)} differs from the report`);
    }
    return words.length;
}

function sectorRanks(head, sectorSize) {
    const { start, layout } = firmwareOf(head, sectorSize);
    const regions = claimedRegions(layout).map(region => [start + region.from, start + region.to]);
    const directory = start + layout.header.directoryOffset;
    const directorySectors = new Set();
    for (let at = directory; at < start + layout.directoryEnd; at += 1) directorySectors.add(Math.floor(at / sectorSize));
    // 0: space nothing refers to yet; 1: referenced data; 2: the directory; 3: the partition table.
    return lba => {
        if (lba === 0) return 3;
        if (directorySectors.has(lba)) return 2;
        const from = lba * sectorSize;
        return regions.some(([a, b]) => a < from + sectorSize && b > from) ? 1 : 0;
    };
}

function ranges(lbas) {
    const sorted = [...new Set(lbas)].sort((a, b) => a - b);
    const out = [];
    for (const lba of sorted) {
        const last = out.at(-1);
        if (last && last[1] === lba - 1) last[1] = lba;
        else out.push([lba, lba]);
    }
    return out.map(([a, b]) => (a === b ? `${a}` : `${a}-${b}`));
}

/**
 * `dump` and `record` come from dump-head.mjs. Returns the plan and the bytes to save; writes
 * nothing. `installed` ({ osos, report, stock }) upgrades an iPod that already runs a build: both
 * builds must be builds of `stock`, Apple's baseline, and the iPod's OSOS must be `installed.osos`.
 * `baselineSha256` and `maxBytes` exist for tests with synthetic firmware.
 */
export function makePlan(dump, record, patched, {
    report = null, installed = null, allowPartitionTable = false, allow2048 = false, baselineSha256 = PACKAGE_13,
    maxBytes = MAX_PLAN_BYTES, createdAt = new Date().toISOString(),
} = {}) {
    const { sectorSize, mbr } = dumpGeometry(dump, record);
    check(mbr.scheme === 'MBR', 'Mac-formatted APM dumps are read-only: GaryOS installation requires MBR/FAT32; no plan was made');
    check(sectorSize === 512 || (sectorSize === 2048 && allow2048),
        `This iPod uses ${sectorSize}-byte sectors. Writing them has been rehearsed on lab images but not booted in the emulator; add --allow-2048-sectors only after reviewing that.`);
    const before = firmwareOf(dump, sectorSize);
    const current = before.layout.images.find(image => image.tag === 'osos');
    const currentBytes = current && before.partition.subarray(current.contentStart, current.contentEnd);
    let accepted = baselineSha256;
    if (installed) {
        check(sha256(installed.stock) === baselineSha256, "The stock OSOS given is not Apple's accepted baseline");
        checkBuild(installed.stock, installed.osos, installed.report);
        check(currentBytes?.equals(installed.osos), 'The OSOS on this iPod is not the installed build given');
        if (report) checkBuild(installed.stock, patched, report);
        accepted = sha256(installed.osos);
    } else {
        check(before.layout.osos?.sha256 === baselineSha256 || before.layout.problems.length > 0,
            `The installed OSOS is not the accepted baseline (${before.layout.osos?.identity}); ` +
            'to upgrade an installed GaryOS build, give --installed-build and --stock-osos');
        if (report && currentBytes) checkBuild(currentBytes, patched, report);
    }
    const install = installOsos(dump, patched, { sectorSize, baselineSha256: accepted, inPlaceOnly: Boolean(installed) });

    const steps = [];
    const oldSectors = [];
    const newSectors = [];
    let previous = dump;
    install.stages.forEach((next, index) => {
        const rank = sectorRanks(previous, sectorSize);
        const changed = [];
        for (let lba = 0; lba * sectorSize < dump.length; ++lba) {
            const at = lba * sectorSize;
            if (!previous.subarray(at, at + sectorSize).equals(next.subarray(at, at + sectorSize))) changed.push(lba);
        }
        changed.sort((a, b) => rank(a) - rank(b) || a - b);
        for (const lba of changed) {
            const old = previous.subarray(lba * sectorSize, (lba + 1) * sectorSize);
            const now = next.subarray(lba * sectorSize, (lba + 1) * sectorSize);
            steps.push({ stage: index + 1, lba, before: sha256(old), after: sha256(now) });
            oldSectors.push(old);
            newSectors.push(now);
        }
        previous = next;
    });
    const final = install.stages.at(-1);
    check(steps.length > 0, 'Nothing would change: the iPod already has this firmware');
    check(steps.length * sectorSize <= maxBytes, `The plan writes ${mib(steps.length * sectorSize)} MiB; the limit is ${mib(maxBytes)} MiB`);
    const partitionTable = steps.some(step => step.lba === 0);
    const after = firmwareOf(final, sectorSize);
    check(steps.every(step => step.lba === 0 || (step.lba * sectorSize >= after.start && (step.lba + 1) * sectorSize <= after.end)),
        'A planned write falls outside partition 0');

    const plan = {
        tool: TOOL,
        note: 'Private: new-sectors.bin, old-sectors.bin and after.img hold Apple firmware. Never commit, upload or share them.',
        createdAt,
        dump: { file: record.dump, bytes: dump.length, sha256: record.head.sha256, lba0Sha256: record.head.lba0Sha256 },
        disk: { bytes: record.diskBytes, sectorSize },
        osos: { from: before.layout.osos.sha256, to: sha256(patched), bytes: patched.length, sites: report?.sites?.length ?? null, ...(report?.ui ? { uiSites: report.ui.sites.length } : {}) },
        strategy: install.strategy,
        ...install.details,
        partitionTable,
        stages: STAGES[install.strategy].map((meaning, index) => ({
            stage: index + 1, meaning, sectors: steps.filter(step => step.stage === index + 1).length,
        })),
        lbas: ranges(steps.map(step => step.lba)),
        totals: { sectors: steps.length, bytes: steps.length * sectorSize },
        directory: {
            before: describeLayout(before.layout).directory.filter(slot => slot.tag),
            after: describeLayout(after.layout).directory.filter(slot => slot.tag),
        },
        after: { sha256: sha256(final), firmwareSectors: after.mbr.firmware.sectors },
        steps,
    };
    if (partitionTable && !allowPartitionTable) {
        const refusal = new Refusal('This plan rewrites the partition table (LBA 0) to grow partition 0. Nothing was saved; ' +
            'review the plan above, then run again with --allow-partition-table.');
        refusal.plan = plan;
        throw refusal;
    }
    return { plan, oldBytes: Buffer.concat(oldSectors), newBytes: Buffer.concat(newSectors), final, after };
}

/** What make-plan.mjs prints: everything needed to review the plan, nothing private. */
export function summarize(plan) {
    return {
        strategy: plan.strategy, partitionTable: plan.partitionTable, sectors: plan.totals.sectors, mib: mib(plan.totals.bytes),
        stages: plan.stages, lbas: plan.lbas, osos: plan.osos, directory: plan.directory,
        ...(plan.rsrcTo ? { rsrcFrom: plan.rsrcFrom, rsrcTo: plan.rsrcTo } : {}),
        ...(plan.grownSectors ? { grownSectors: plan.grownSectors } : {}),
    };
}

/** Saves a plan into a new folder outside the repository. */
export function savePlan(folder, { plan, oldBytes, newBytes, final, after }, dump, record) {
    const out = newOutputPath(folder);
    fs.mkdirSync(out);
    const write = (name, bytes) => fs.writeFileSync(path.join(out, name), bytes, { flag: 'wx' });
    write('new-sectors.bin', newBytes);
    write('old-sectors.bin', oldBytes);
    write('after.img', final);
    // A record like dump-head's, so inspect-head.mjs can show the planned layout.
    write('after.img.json', `${JSON.stringify({
        ...record, tool: TOOL, source: { kind: 'plan' }, createdAt: plan.createdAt, partitions: after.mbr.partitions,
        firmwarePartition: { ...record.firmwarePartition, sectors: after.mbr.firmware.sectors, bytes: after.end - after.start },
        head: { bytes: final.length, sha256: sha256(final), reads: 0, lba0Sha256: sha256(final.subarray(0, record.sectorSize)) },
        dump: 'after.img',
    }, null, 2)}\n`);
    if (plan.partitionTable) write('lba0-original.bin', dump.subarray(0, record.sectorSize));
    write('plan.json', `${JSON.stringify(plan, null, 2)}\n`);
    return out;
}

function main() {
    const { values } = parseArgs({
        options: {
            dump: { type: 'string' }, build: { type: 'string' }, out: { type: 'string' },
            'expect-osos-sha256': { type: 'string' }, 'allow-partition-table': { type: 'boolean' },
            'allow-2048-sectors': { type: 'boolean' }, 'installed-build': { type: 'string' }, 'stock-osos': { type: 'string' },
        },
    });
    check(values.dump && values.build && values.out,
        'usage: --dump DUMP --build BUILD_FOLDER --out NEW_PLAN_FOLDER [--expect-osos-sha256 HASH] [--allow-partition-table] ' +
        '[--allow-2048-sectors] [--installed-build OLD_BUILD_FOLDER --stock-osos STOCK_OSOS]');
    check(!values['installed-build'] === !values['stock-osos'], '--installed-build and --stock-osos go together');
    const { dump, record } = readDump(values.dump);
    const readBuild = folder => ({
        osos: fs.readFileSync(path.join(path.resolve(folder), 'osos-vsync.bin')),
        report: JSON.parse(fs.readFileSync(path.join(path.resolve(folder), 'report.json'), 'utf8')),
    });
    const { osos: patched, report } = readBuild(values.build);
    const installed = values['installed-build'] &&
        { ...readBuild(values['installed-build']), stock: fs.readFileSync(path.resolve(values['stock-osos'])) };
    if (values['expect-osos-sha256']) {
        check(sha256(patched) === values['expect-osos-sha256'].toLowerCase(),
            'This build is not byte-identical to the rehearsed one; check the compiler version');
    }
    let result;
    try {
        result = makePlan(dump, record, patched, {
            report, installed: installed || null, allowPartitionTable: values['allow-partition-table'], allow2048: values['allow-2048-sectors'],
        });
    } catch (error) {
        if (error.plan) console.log(JSON.stringify({ status: 'Plan only; not saved', ...summarize(error.plan) }, null, 2));
        throw error;
    }
    const out = savePlan(values.out, result, dump, record);
    console.log(JSON.stringify({ status: 'Plan only; nothing was written to the iPod', ...summarize(result.plan) }, null, 2));
    console.log(`Plan folder: ${displayPath(out)}`);
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
    try {
        main();
    } catch (error) {
        console.error(`Stopped: ${error.message}`);
        process.exitCode = 1;
    }
}
