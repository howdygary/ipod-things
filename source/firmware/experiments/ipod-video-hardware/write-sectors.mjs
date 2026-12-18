// SPDX-License-Identifier: GPL-3.0-only
// H5: writes a plan from make-plan.mjs to the iPod, or undoes it with --restore. Without --write it
// only checks. Before writing anything it requires the disk's size, sector size and sector 0 to
// match the dump, and every planned sector to hold exactly what the plan expects; otherwise it
// writes nothing. It writes only the planned sectors, reads each one back, flushes, then reads the
// whole head back and compares it with the plan's result (or, for --restore, with the dump).
//   node write-sectors.mjs --disk N --dump C:\ipod-backup\ipod-head.img --plan C:\ipod-backup\plan [--write]
//        [--restore] [--allow-partition-table] [--allow-2048-sectors]
//   node write-sectors.mjs --file drive.img [--sector-size N] --dump ... --plan ...   (rehearsal)
import { createHash } from 'node:crypto';
import * as fs from 'node:fs';
import * as path from 'node:path';
import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import {
    CHUNK_BYTES, SECTOR_SIZES, check, checkWindowsDisk, hex, isDevicePath, queryWindowsDisks, sha256,
} from './disk-head.mjs';
import { readDump } from './inspect-head.mjs';

/** A disk or image opened for reading and writing. */
export function writableTarget(file, { sectorSize, size, kind }) {
    check(SECTOR_SIZES.includes(sectorSize), `${sectorSize}-byte sectors are not supported`);
    if (kind === 'file') {
        check(!isDevicePath(file) && fs.statSync(file).isFile(), `${file} is not a regular file`);
        size = fs.statSync(file).size;
    }
    // 'rs+' asks Windows for write-through, so each write reaches the disk before the read-back.
    const fd = fs.openSync(file, kind === 'file' ? 'r+' : 'rs+');
    const aligned = (position, length) => check(position % sectorSize === 0 && length % sectorSize === 0 && length > 0 &&
        position + length <= size, `Unaligned or out-of-range access at ${hex(position)}`);
    return {
        size, sectorSize,
        read(position, length) {
            aligned(position, length);
            const bytes = Buffer.alloc(length);
            for (let done = 0; done < length;) {
                const count = fs.readSync(fd, bytes, done, length - done, position + done);
                check(count > 0, `Short read at ${hex(position + done)}`);
                done += count;
            }
            return bytes;
        },
        write(position, bytes) {
            aligned(position, bytes.length);
            for (let done = 0; done < bytes.length;) done += fs.writeSync(fd, bytes, done, bytes.length - done, position + done);
        },
        flush() {
            fs.fsyncSync(fd);
        },
        close() {
            fs.closeSync(fd);
        },
    };
}

/** Loads a plan folder and checks it against itself and against the dump it was made from. */
export function loadPlan(folder, dump, record) {
    const read = name => fs.readFileSync(path.join(folder, name));
    const plan = JSON.parse(read('plan.json').toString('utf8'));
    const lba0 = fs.existsSync(path.join(folder, 'lba0-original.bin')) ? read('lba0-original.bin') : null;
    return checkPlan({ plan, oldBytes: read('old-sectors.bin'), newBytes: read('new-sectors.bin'), lba0 }, dump, record);
}

export function checkPlan(bundle, dump, record) {
    const { plan, oldBytes, newBytes } = bundle;
    const sectorSize = record.sectorSize;
    check(plan.dump.sha256 === record.head.sha256 && sha256(dump) === record.head.sha256,
        'The plan was made from a different dump, or the dump changed');
    check(plan.disk.sectorSize === sectorSize && plan.disk.bytes === record.diskBytes, "The plan's disk does not match the dump's");
    check(oldBytes.length === plan.steps.length * sectorSize && newBytes.length === plan.steps.length * sectorSize,
        'The plan files have the wrong size');
    plan.steps.forEach((step, index) => {
        const at = index * sectorSize;
        check(sha256(oldBytes.subarray(at, at + sectorSize)) === step.before && sha256(newBytes.subarray(at, at + sectorSize)) === step.after,
            `Plan step ${index} does not match its bytes`);
        check((step.lba + 1) * sectorSize <= dump.length, `Plan step ${index} is outside the dump`);
        if (step.stage === 1) {
            check(sha256(dump.subarray(step.lba * sectorSize, (step.lba + 1) * sectorSize)) === step.before,
                `Plan step ${index} does not start from the dump's sector ${step.lba}`);
        }
    });
    return bundle;
}

function hashHead(target, bytes) {
    const hash = createHash('sha256');
    for (let position = 0; position < bytes; position += CHUNK_BYTES) hash.update(target.read(position, Math.min(CHUNK_BYTES, bytes - position)));
    return hash.digest('hex');
}

/**
 * Applies (or with `restore`, undoes) a checked plan on `target`. Without `write` it stops after the
 * checks. Applying requires every planned sector to be as in the dump. Restoring accepts each sector
 * in any state the plan passes through, so an interrupted write can be undone.
 */
export function runPlan(target, { plan, oldBytes, newBytes, lba0 }, dump, record, {
    restore = false, write = false, allowPartitionTable = false, allow2048 = false, log = () => {},
} = {}) {
    const { sectorSize } = record;
    check(target.sectorSize === sectorSize, `The disk has ${target.sectorSize}-byte sectors; the dump has ${sectorSize}`);
    check(sectorSize === 512 || allow2048, `${sectorSize}-byte sectors: add --allow-2048-sectors, as for the plan`);
    check(target.size === record.diskBytes, `The disk is ${target.size} bytes; the dump's disk was ${record.diskBytes}`);
    const steps = plan.steps.map((step, index) => ({
        ...step, oldBytes: oldBytes.subarray(index * sectorSize, (index + 1) * sectorSize), newBytes: newBytes.subarray(index * sectorSize, (index + 1) * sectorSize),
    }));
    const touchesLba0 = steps.some(step => step.lba === 0);
    if (touchesLba0) {
        check(allowPartitionTable, 'This plan rewrites the partition table (LBA 0); add --allow-partition-table');
        check(lba0?.equals(dump.subarray(0, sectorSize)), "lba0-original.bin is missing or differs from the dump's sector 0");
    }
    const states = new Map();
    const last = new Map();
    for (const step of steps) {
        if (!states.has(step.lba)) states.set(step.lba, new Set([step.before]));
        states.get(step.lba).add(step.after);
        last.set(step.lba, step.after);
    }
    const current = new Map([...states.keys()].map(lba => [lba, sha256(target.read(lba * sectorSize, sectorSize))]));
    check(restore || ![...states.keys()].every(lba => current.get(lba) === last.get(lba)),
        'This plan is already written to this disk. Nothing was written; use --restore to undo it.');
    const lba0Now = sha256(target.read(0, sectorSize));
    check(lba0Now === record.head.lba0Sha256 || (restore && lba0Now === last.get(0)),
        "Sector 0 differs from the dump's: this is not the disk the dump came from, or its partition table changed");
    const unexpected = [...states.keys()].filter(lba => restore ? !states.get(lba).has(current.get(lba))
        : current.get(lba) !== steps.find(step => step.lba === lba).before);
    check(unexpected.length === 0, `${unexpected.length} planned sector(s) differ from what the plan expects (first: LBA ${unexpected[0]}). ` +
        (restore ? 'Something other than this plan changed them.' : 'They changed since the dump.') + ' Nothing was written.');

    const pending = (restore ? [...steps].reverse() : steps).filter(step => {
        const [from, to] = restore ? [step.after, step.before] : [step.before, step.after];
        if (current.get(step.lba) !== from) return false;
        current.set(step.lba, to);
        return true;
    });
    if (!write) return { checked: states.size, pending: pending.length, written: 0 };

    let written = 0;
    for (const step of pending) {
        const [from, to, bytes] = restore ? [step.after, step.before, step.oldBytes] : [step.before, step.after, step.newBytes];
        const position = step.lba * sectorSize;
        check(sha256(target.read(position, sectorSize)) === from, `LBA ${step.lba} changed while writing; stopped after ${written} sector(s)`);
        target.write(position, bytes);
        check(sha256(target.read(position, sectorSize)) === to, `LBA ${step.lba} did not read back as written; stopped after ${written} sector(s)`);
        written += 1;
        if (written % 1024 === 0) log(`${written} of ${pending.length} sectors written`);
    }
    target.flush();
    const expected = restore ? record.head.sha256 : plan.after.sha256;
    check(hashHead(target, record.head.bytes) === expected,
        restore ? 'After restoring, the head does not match the dump' : "After writing, the head does not match the plan's result");
    return { checked: states.size, pending: pending.length, written };
}

function main() {
    const { values } = parseArgs({
        options: {
            disk: { type: 'string' }, file: { type: 'string' }, device: { type: 'string' }, 'sector-size': { type: 'string' },
            'disk-bytes': { type: 'string' }, dump: { type: 'string' }, plan: { type: 'string' }, restore: { type: 'boolean' },
            write: { type: 'boolean' }, 'allow-partition-table': { type: 'boolean' }, 'allow-2048-sectors': { type: 'boolean' },
        },
    });
    const kinds = ['disk', 'file', 'device'].filter(key => values[key] !== undefined);
    check(kinds.length === 1 && values.dump && values.plan,
        'usage: (--disk N | --file IMAGE | --device PATH --sector-size N --disk-bytes N) --dump DUMP --plan PLAN_FOLDER [--write] [--restore] [--allow-partition-table] [--allow-2048-sectors]');
    const { dump, record } = readDump(values.dump);
    const bundle = loadPlan(path.resolve(values.plan), dump, record);
    let target;
    if (values.disk !== undefined) {
        check(/^\d+$/.test(values.disk), '--disk takes the disk number that dump-head.mjs --list shows');
        const disk = checkWindowsDisk(queryWindowsDisks(), Number(values.disk));
        target = writableTarget(disk.path, { sectorSize: disk.sectorSize, size: disk.size, kind: 'disk' });
    } else if (values.device !== undefined) {
        target = writableTarget(values.device, { sectorSize: Number(values['sector-size']), size: Number(values['disk-bytes']), kind: 'disk' });
    } else {
        target = writableTarget(path.resolve(values.file), { sectorSize: Number(values['sector-size'] ?? record.sectorSize), kind: 'file' });
    }
    try {
        const result = runPlan(target, bundle, dump, record, {
            restore: values.restore, write: values.write, allowPartitionTable: values['allow-partition-table'],
            allow2048: values['allow-2048-sectors'], log: message => console.log(message),
        });
        const action = values.restore ? 'restore' : 'write';
        if (!values.write) {
            console.log(`Check passed: ${result.checked} sectors would change (${result.pending} writes; the directory sector once per stage). ` +
                `Nothing was written; add --write to ${action}.`);
        } else if (values.restore && result.written === 0) {
            console.log('Nothing to restore: the head already matches the dump.');
        } else {
            console.log(`${values.restore ? 'Restored' : 'Changed'} ${result.checked} sectors in ${result.written} writes; each read back correctly, and the whole head now matches ${values.restore ? 'the dump' : "the plan's result"}.`);
            console.log('Next: eject the iPod, unplug it, then hold Menu and Select until the Apple logo appears.');
        }
    } finally {
        target.close();
    }
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
    try {
        main();
    } catch (error) {
        console.error(`Stopped: ${error.message}`);
        process.exitCode = 1;
    }
}
