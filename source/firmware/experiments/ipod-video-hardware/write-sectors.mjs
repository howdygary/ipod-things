// SPDX-License-Identifier: GPL-3.0-only
// H5: writes a plan from make-plan.mjs to the iPod, or undoes it with --restore. Without --write it
// only checks. Before writing anything it requires the disk's size, sector size and sector 0 to
// match the dump, the whole head to equal the dump (outside the hibernation area, which the iPod
// rewrites itself), and every planned sector to hold exactly what the plan expects; otherwise it
// writes nothing. It writes only the planned sectors, reads each one back, flushes, then reads the
// whole head back and compares it with the plan's result (or, for --restore, with the dump).
//   node write-sectors.mjs --disk N --dump C:\ipod-backup\ipod-head.img --plan C:\ipod-backup\plan [--write]
//        [--restore] [--allow-partition-table] [--allow-2048-sectors]
//   node write-sectors.mjs --file drive.img [--sector-size N] --dump ... --plan ...   (rehearsal)
import * as fs from 'node:fs';
import * as path from 'node:path';
import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import {
    CHUNK_BYTES, SECTOR_SIZES, check, checkWindowsDisk, displayPath, hex, isDevicePath, parseMbr, queryWindowsDisks, sha256,
} from './disk-head.mjs';
import { SLOT_BYTES } from './firmware-layout.mjs';
import { readDump } from './inspect-head.mjs';
import { firmwareOf } from './osos-install.mjs';

/** A disk or image opened for reading and writing. */
export function writableTarget(file, { sectorSize, size, kind }) {
    check(SECTOR_SIZES.includes(sectorSize), `${sectorSize}-byte sectors are not supported`);
    if (kind === 'file') {
        check(!isDevicePath(file) && fs.statSync(file).isFile(), `${displayPath(file)} is not a regular file`);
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
    parseMbr(dump.subarray(0, 512));
    const read = name => fs.readFileSync(path.join(folder, name));
    const plan = JSON.parse(read('plan.json').toString('utf8'));
    const lba0 = fs.existsSync(path.join(folder, 'lba0-original.bin')) ? read('lba0-original.bin') : null;
    return checkPlan({ plan, oldBytes: read('old-sectors.bin'), newBytes: read('new-sectors.bin'), lba0 }, dump, record);
}

export function checkPlan(bundle, dump, record) {
    parseMbr(dump.subarray(0, 512));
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

function scanHead(target, bytes, sectorSize, visit) {
    for (let position = 0; position < bytes; position += CHUNK_BYTES) {
        const chunk = target.read(position, Math.min(CHUNK_BYTES, bytes - position));
        for (let at = 0; at < chunk.length; at += sectorSize) visit((position + at) / sectorSize, chunk.subarray(at, at + sectorSize));
    }
}

// Directory bytes the iPod itself may rewrite after a flash: the hibernation slot (entry or cleared)
// and aupd's id, address and load address (iPod5.5Firm, re/hibernation-restore.md). A restore keeps
// what the iPod wrote there rather than recreating a hibernation entry.
function ownedBytes(layout, firmwareStart, sectorSize) {
    const at = firmwareStart + layout.header.directoryOffset;
    const owned = new Map();
    const add = (offset, length) => {
        for (let index = 0; index < length; ++index) {
            const lba = Math.floor((at + offset + index) / sectorSize);
            if (!owned.has(lba)) owned.set(lba, new Set());
            owned.get(lba).add(at + offset + index - lba * sectorSize);
        }
    };
    for (const slot of layout.slots) {
        if (slot.kind === 'cleared' || slot.tag === 'hibe') add(slot.slot * SLOT_BYTES, SLOT_BYTES);
        if (slot.tag === 'aupd') for (const word of [8, 20, 36]) add(slot.slot * SLOT_BYTES + word, 4);
    }
    return owned;
}

function sameExcept(a, b, skip) {
    if (!skip) return a.equals(b);
    for (let index = 0; index < a.length; ++index) if (a[index] !== b[index] && !skip.has(index)) return false;
    return true;
}

function keepOwned(bytes, current, skip) {
    if (!skip) return bytes;
    const merged = Buffer.from(bytes);
    for (const index of skip) merged[index] = current[index];
    return merged;
}

/**
 * Applies (or with `restore`, undoes) a checked plan on `target`; without `write` it stops after the
 * checks. The hibernation area is never compared: the iPod rewrites it itself.
 * Applying requires the whole head to equal the dump. Restoring requires every sector the plan never
 * writes to equal the dump and every planned sector to be in a state the plan passes through; the
 * directory may also carry the iPod's own updates, which are kept. One sector may be torn, if it is
 * the one an interrupted write was writing.
 */
export function runPlan(target, { plan, oldBytes, newBytes, lba0 }, dump, record, {
    restore = false, write = false, allowPartitionTable = false, allow2048 = false, log = () => {},
} = {}) {
    parseMbr(dump.subarray(0, 512));
    const { sectorSize } = record;
    check(target.sectorSize === sectorSize, `The disk has ${target.sectorSize}-byte sectors; the dump has ${sectorSize}`);
    check(sectorSize === 512 || allow2048, `${sectorSize}-byte sectors: add --allow-2048-sectors, as for the plan`);
    check(target.size === record.diskBytes, `The disk is ${target.size} bytes; the dump's disk was ${record.diskBytes}`);
    const steps = plan.steps.map((step, index) => ({
        ...step, index,
        oldBytes: oldBytes.subarray(index * sectorSize, (index + 1) * sectorSize),
        newBytes: newBytes.subarray(index * sectorSize, (index + 1) * sectorSize),
    }));
    if (steps.some(step => step.lba === 0)) {
        check(allowPartitionTable, 'This plan rewrites the partition table (LBA 0); add --allow-partition-table');
        check(lba0?.equals(dump.subarray(0, sectorSize)), "lba0-original.bin is missing or differs from the dump's sector 0");
    }
    const { start, layout } = firmwareOf(dump, sectorSize);
    const area = layout.hibernation;
    const iPodWrites = lba => Boolean(area) && lba * sectorSize < start + area.end && (lba + 1) * sectorSize > start + area.start;
    check(!steps.some(step => iPodWrites(step.lba)), 'The plan writes into the hibernation area');
    const owned = restore ? ownedBytes(layout, start, sectorSize) : new Map();
    const original = lba => dump.subarray(lba * sectorSize, (lba + 1) * sectorSize);
    const planned = new Set(steps.map(step => step.lba));
    const finalBytes = new Map(steps.map(step => [step.lba, step.newBytes]));
    const planResult = lba => finalBytes.get(lba) ?? original(lba);
    const matches = (lba, bytes, expected) => iPodWrites(lba) || sameExcept(bytes, expected, owned.get(lba));

    const current = new Map();
    let changed = -1;
    let unwritten = -1;
    scanHead(target, record.head.bytes, sectorSize, (lba, bytes) => {
        if (planned.has(lba)) current.set(lba, Buffer.from(bytes));
        if (changed < 0 && !(restore && planned.has(lba)) && !matches(lba, bytes, original(lba))) changed = lba;
        if (unwritten < 0 && !matches(lba, bytes, planResult(lba))) unwritten = lba;
    });
    const sector0 = "Sector 0 differs from the dump's: this is not the disk the dump came from, or its partition table changed";

    let pending;
    if (!restore) {
        check(unwritten >= 0, 'This plan is already written to this disk. Nothing was written; use --restore to undo it.');
        check(changed !== 0, sector0);
        check(changed < 0, `The iPod's firmware area changed since the backup (first at LBA ${changed}). Nothing was written; make a new backup and plan.`);
        pending = steps.map(step => ({ step, from: step.oldBytes, bytes: step.newBytes }));
    } else {
        check(changed !== 0, sector0);
        check(changed < 0, `LBA ${changed}, which this plan never writes, differs from the backup. Nothing was written.`);
        const walk = torn => {
            const state = new Map(current);
            const out = [];
            for (const step of [...steps].reverse()) {
                if (torn && step.lba === torn.lba && step.index > torn.index) continue;
                const now = state.get(step.lba);
                const skip = owned.get(step.lba);
                if (step === torn || sameExcept(now, step.newBytes, skip)) {
                    const bytes = keepOwned(step.oldBytes, now, skip);
                    out.push({ step, from: now, bytes });
                    state.set(step.lba, bytes);
                } else if (!steps.some(other => other.lba === step.lba && other.index <= step.index && sameExcept(now, other.oldBytes, skip))) {
                    // Neither written by this step nor in a state from before it.
                    return null;
                }
            }
            return out;
        };
        pending = walk(null);
        if (!pending) {
            // A write cut off inside a sector: only the step being written then may be unknown, with
            // every earlier step written and every later one not.
            const known = lba => steps.some(step => step.lba === lba &&
                (sameExcept(current.get(lba), step.oldBytes, owned.get(lba)) || sameExcept(current.get(lba), step.newBytes, owned.get(lba))));
            const unknown = [...planned].filter(lba => !known(lba));
            const prefix = k => {
                const state = new Map();
                for (const step of steps) if (!state.has(step.lba)) state.set(step.lba, step.oldBytes);
                for (const step of steps.slice(0, k)) state.set(step.lba, step.newBytes);
                return [...planned].every(lba => lba === steps[k].lba || sameExcept(current.get(lba), state.get(lba), owned.get(lba)));
            };
            const torn = unknown.length === 1 ? steps.find(step => step.lba === unknown[0] && prefix(step.index)) : undefined;
            pending = torn ? walk(torn) : null;
            check(pending, `${unknown.length || 'Some'} planned sector(s) hold something this plan never writes (first: LBA ${unknown[0] ?? '?'}). ` +
                'Something other than this plan changed them. Nothing was written.');
        }
    }
    if (!write) return { checked: planned.size, pending: pending.length, written: 0 };

    let written = 0;
    for (const { step, from, bytes } of pending) {
        const position = step.lba * sectorSize;
        check(target.read(position, sectorSize).equals(from), `LBA ${step.lba} changed while writing; stopped after ${written} write(s)`);
        target.write(position, bytes);
        check(target.read(position, sectorSize).equals(bytes), `LBA ${step.lba} did not read back as written; stopped after ${written} write(s)`);
        written += 1;
        if (written % 1024 === 0) log(`${written} of ${pending.length} sectors written`);
    }
    target.flush();
    let wrong = -1;
    let kept = false;
    scanHead(target, record.head.bytes, sectorSize, (lba, bytes) => {
        if (wrong < 0 && !matches(lba, bytes, restore ? original(lba) : planResult(lba))) wrong = lba;
        if (owned.has(lba) && !bytes.equals(original(lba))) kept = true;
    });
    check(wrong < 0, `${restore ? 'After restoring, the head does not match the dump' : "After writing, the head does not match the plan's result"} (first at LBA ${wrong})`);
    return { checked: planned.size, pending: pending.length, written, keptIpodChanges: kept };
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
            const extra = result.pending > result.checked ? ' (the directory sector is written once per stage)' : '';
            console.log(`Check passed: ${result.checked} sectors would change in ${result.pending} writes${extra}. ` +
                `Nothing was written; add --write to ${action}.`);
        } else if (values.restore && result.written === 0) {
            console.log('Nothing to restore: the head already matches the dump.');
        } else {
            console.log(`${values.restore ? 'Restored' : 'Changed'} ${result.checked} sectors in ${result.written} writes; each read back correctly, and the whole head now matches ${values.restore ? 'the dump' : "the plan's result"}.`);
            if (result.keptIpodChanges) console.log("The iPod had updated its own entries in the firmware directory (hibernation, updater); those were kept.");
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
