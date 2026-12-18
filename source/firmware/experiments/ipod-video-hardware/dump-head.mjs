// SPDX-License-Identifier: GPL-3.0-only
// H2: a read-only backup of the start of an iPod's disk (the MBR, Apple's firmware partition and
// any gap before the music volume), read twice and kept only when both reads match.
//   node dump-head.mjs --list                                     (Windows: which disk is the iPod)
//   node dump-head.mjs --disk N --out C:\ipod-backup\ipod-head.img    (Windows, Administrator)
//   node dump-head.mjs --device /dev/rdisk4 --sector-size 2048 --disk-bytes N --out FILE   (untested)
//   node dump-head.mjs --file drive.img [--sector-size 512] --out FILE   (rehearsal on an image file)
// The disk is opened with Node's read-only flag 'r' only. The dump is the restore source for every
// later step: it holds Apple firmware, so it stays private and outside this repository.
import { createHash } from 'node:crypto';
import * as fs from 'node:fs';
import * as path from 'node:path';
import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import {
    CHUNK_BYTES, check, checkWindowsDisk, diskSource, displayPath, examineHead, fileSource, hex, looksLikeIpod, mib,
    memorySource, newOutputPath, queryWindowsDisks, queryWindowsDriveLetters, readPartitionMap, sha256,
} from './disk-head.mjs';

export const TOOL = 'dump-head.mjs 1';

function writeAll(fd, bytes, position) {
    for (let done = 0; done < bytes.length;) done += fs.writeSync(fd, bytes, done, bytes.length - done, position + done);
}

function hashFile(file, length) {
    const hash = createHash('sha256');
    const fd = fs.openSync(file, 'r');
    try {
        check(fs.fstatSync(fd).size === length, 'The dump file has the wrong size');
        const buffer = Buffer.alloc(CHUNK_BYTES);
        for (let position = 0; position < length;) {
            const count = fs.readSync(fd, buffer, 0, Math.min(CHUNK_BYTES, length - position), position);
            check(count > 0, 'The dump file is short');
            hash.update(buffer.subarray(0, count));
            position += count;
        }
    } finally {
        fs.closeSync(fd);
    }
    return hash.digest('hex');
}

/** Checks the disk, reads its head twice, and keeps `out` plus `out.json` only if everything agrees. */
export function dumpHead(source, out, { sourceInfo = { kind: source.kind }, forbiddenDriveLetters = [] } = {}) {
    const head = examineHead(source);
    const output = newOutputPath(out, { forbiddenDriveLetters, suffixes: ['', '.json', '.partial'] });
    const partial = `${output}.partial`;
    const recordPath = `${output}.json`;
    const fd = fs.openSync(partial, 'wx');
    let open = true;
    let wroteRecord = false;
    let kept = false;
    try {
        const passes = [createHash('sha256'), createHash('sha256')];
        const chunks = [];
        let difference = -1;
        let firstSector;
        for (const pass of [0, 1]) {
            for (let position = 0, index = 0; position < head.headBytes; position += CHUNK_BYTES, ++index) {
                const bytes = source.read(position, Math.min(CHUNK_BYTES, head.headBytes - position));
                passes[pass].update(bytes);
                if (pass === 0) {
                    if (index === 0) firstSector = Buffer.from(bytes.subarray(0, source.sectorSize));
                    chunks.push(sha256(bytes));
                    writeAll(fd, bytes, position);
                } else if (difference < 0 && sha256(bytes) !== chunks[index]) {
                    difference = position;
                }
            }
        }
        fs.fsyncSync(fd);
        fs.closeSync(fd);
        open = false;
        const [first, second] = passes.map(hash => hash.digest('hex'));
        check(first === second && difference < 0,
            `The two reads differ in the MiB at ${hex(difference)}: the cable, the connection or the disk is unreliable. Nothing was kept.`);
        check(hashFile(partial, head.headBytes) === first, 'The dump does not read back as written. Nothing was kept.');
        check(source.read(0, source.sectorSize).equals(firstSector), 'Sector 0 changed during the dump. Nothing was kept.');
        const copied = fs.readFileSync(partial);
        const table = readPartitionMap(memorySource(copied, source.sectorSize, { size: source.size }));
        check(JSON.stringify(table.partitions) === JSON.stringify(head.partitions),
            'The partition map changed during the dump. Nothing was kept.');
        check(JSON.stringify(examineHead(source)) === JSON.stringify(head),
            'The disk layout or volume header changed during the dump. Nothing was kept.');
        const record = {
            tool: TOOL,
            note: 'Private: the dump holds Apple firmware. Keep it and a second copy off the iPod; never commit, upload or share it.',
            createdAt: new Date().toISOString(),
            source: sourceInfo,
            diskBytes: head.diskBytes,
            sectorSize: head.sectorSize,
            partitionMap: head.partitionMap,
            partitions: head.partitions,
            firmwarePartition: head.firmwarePartition,
            dataPartition: head.dataPartition,
            head: { bytes: head.headBytes, sha256: first, reads: 2, lba0Sha256: sha256(firstSector) },
            dump: path.basename(output),
        };
        fs.writeFileSync(recordPath, `${JSON.stringify(record, null, 2)}\n`, { flag: 'wx' });
        wroteRecord = true;
        check(!fs.existsSync(output), `${output} appeared during the dump; nothing is overwritten`);
        fs.renameSync(partial, output);
        kept = true;
        return { output, recordPath, record };
    } finally {
        if (open) fs.closeSync(fd);
        if (!kept) {
            fs.rmSync(partial, { force: true });
            if (wroteRecord) fs.rmSync(recordPath, { force: true });
        }
    }
}

function list() {
    const disks = queryWindowsDisks();
    for (const disk of disks) {
        console.log(`${looksLikeIpod(disk) ? '=> ' : '   '}disk ${disk.Number}: ${disk.FriendlyName || disk.Model}, ${disk.BusType}, ` +
            `${disk.PartitionStyle}, ${disk.LogicalSectorSize}-byte sectors, ${(disk.Size / 1e9).toFixed(1)} GB`);
    }
    const ipods = disks.filter(looksLikeIpod);
    console.log(ipods.length === 1 ? `The iPod is disk ${ipods[0].Number}.` :
        ipods.length ? 'More than one disk looks like an iPod; connect only one.' : 'No disk looks like an iPod. Is it connected and showing "Do not disconnect"?');
}

function main() {
    const { values } = parseArgs({
        options: {
            list: { type: 'boolean' }, disk: { type: 'string' }, device: { type: 'string' }, file: { type: 'string' },
            'sector-size': { type: 'string' }, 'disk-bytes': { type: 'string' }, out: { type: 'string' },
        },
    });
    if (values.list) return list();
    const kinds = ['disk', 'device', 'file'].filter(key => values[key] !== undefined);
    check(kinds.length === 1 && values.out,
        'usage: --list | --disk N --out FILE | --device PATH --sector-size N --disk-bytes N --out FILE | --file IMAGE [--sector-size N] --out FILE');
    let source;
    let sourceInfo;
    let forbiddenDriveLetters = [];
    if (values.disk !== undefined) {
        check(/^\d+$/.test(values.disk), '--disk takes the disk number that --list shows');
        const disk = checkWindowsDisk(queryWindowsDisks(), Number(values.disk), { allowMac: true });
        forbiddenDriveLetters = queryWindowsDriveLetters(disk.number);
        source = diskSource(disk.path, { sectorSize: disk.sectorSize, size: disk.size, description: `Windows disk ${disk.number}` });
        sourceInfo = { kind: 'windows-disk', ...disk };
    } else if (values.device !== undefined) {
        const sectorSize = Number(values['sector-size']);
        const size = Number(values['disk-bytes']);
        check(sectorSize && size, '--device needs --sector-size and --disk-bytes from diskutil or lsblk');
        source = diskSource(values.device, { sectorSize, size });
        sourceInfo = { kind: 'device', path: values.device, sectorSize, size };
    } else {
        source = fileSource(values.file, Number(values['sector-size'] ?? 512));
        sourceInfo = { kind: 'file', path: source.description };
    }
    try {
        const { output, recordPath, record } = dumpHead(source, values.out, { sourceInfo, forbiddenDriveLetters });
        console.log(`Read the first ${mib(record.head.bytes)} MiB twice; both reads match.`);
        console.log(`Disk: ${sourceInfo.name ?? sourceInfo.kind}, ${record.sectorSize}-byte sectors, ${(record.diskBytes / 1e9).toFixed(1)} GB`);
        console.log(`Dump:   ${displayPath(output)}\nRecord: ${displayPath(recordPath)}\nSHA-256 ${record.head.sha256}`);
        console.log(`Next: copy both files to a second drive, then run inspect-head.mjs on the dump.`);
    } finally {
        source.close();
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
