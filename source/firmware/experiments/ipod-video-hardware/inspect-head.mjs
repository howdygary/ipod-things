// SPDX-License-Identifier: GPL-3.0-only
// H3: what is on the iPod, from the dump alone. Read-only. The report leaves out paths, serial
// numbers and the iPod's name, so it can be pasted back to whoever is helping.
//   node inspect-head.mjs C:\ipod-backup\ipod-head.img
import * as fs from 'node:fs';
import * as path from 'node:path';
import { pathToFileURL } from 'node:url';
import { inspectLayout, memoryDisk } from '../ipod-video-marker/virtual-disk.mjs';
import { SECTOR_SIZES, check, displayPath, mib, parseMbr, sha256 } from './disk-head.mjs';
import { describeLayout, isZero, readFirmwareLayout } from './firmware-layout.mjs';

/** A dump and the record dump-head.mjs wrote beside it, checked against each other. */
export function readDump(file) {
    const dumpPath = path.resolve(file);
    check(fs.existsSync(`${dumpPath}.json`), `${displayPath(`${dumpPath}.json`)} is missing; inspect dumps made by dump-head.mjs`);
    const record = JSON.parse(fs.readFileSync(`${dumpPath}.json`, 'utf8'));
    const dump = fs.readFileSync(dumpPath);
    return { dump, record };
}

/** The firmware partition and data-partition position, from a dump that starts at LBA 0. */
export function dumpGeometry(dump, record) {
    const { sectorSize } = record;
    check(SECTOR_SIZES.includes(sectorSize), `Unsupported sector size ${sectorSize}`);
    check(dump.length === record.head.bytes && sha256(dump) === record.head.sha256, 'The dump does not match its record');
    const mbr = parseMbr(dump.subarray(0, 512));
    check(JSON.stringify(mbr.partitions) === JSON.stringify(record.partitions), "The dump's partition table differs from its record");
    const firmwareStart = mbr.firmware.startSector * sectorSize;
    const firmwareEnd = firmwareStart + mbr.firmware.sectors * sectorSize;
    check(mbr.data.startSector * sectorSize === dump.length, 'The dump does not end where the data partition starts');
    return { sectorSize, mbr, firmwareStart, firmwareEnd, dataStart: dump.length };
}

export function inspectDump(dump, record) {
    const geometry = dumpGeometry(dump, record);
    const { sectorSize, mbr, firmwareStart, firmwareEnd, dataStart } = geometry;
    const layout = readFirmwareLayout(dump.subarray(firmwareStart, firmwareEnd), { sectorSize });
    let markerTool = 'Not applicable: it assumes 512-byte sectors';
    if (sectorSize === 512) {
        const legacy = inspectLayout(memoryDisk(dump));
        markerTool = {
            layoutUnderstood: legacy.layoutUnderstood, problem: legacy.problem, identity: legacy.osos?.identity,
            slackBytesInFirmwarePartition: legacy.slackBytesInFirmwarePartition, sectorsBeforeNextPartition: legacy.sectorsBeforeNextPartition,
        };
    }
    const source = record.source ?? {};
    const report = {
        status: 'Read-only inspection of a dump; nothing was written',
        dump: { file: record.dump, bytes: dump.length, sha256: record.head.sha256, matchingReads: record.head.reads },
        disk: {
            name: source.name ?? source.kind, busType: source.busType, sectorSize, physicalSectorSize: source.physicalSectorSize,
            gigabytes: Number((record.diskBytes / 1e9).toFixed(1)),
        },
        firmwarePartition: { startSector: mbr.firmware.startSector, sectors: mbr.firmware.sectors, mib: mib(firmwareEnd - firmwareStart) },
        dataPartition: {
            startSector: mbr.data.startSector, sectors: mbr.data.sectors, type: mbr.data.type,
            bytesPerSector: record.dataPartition.bytesPerSector, sectorsPerCluster: record.dataPartition.sectorsPerCluster,
        },
        gapBeforeData: { bytes: dataStart - firmwareEnd, allZero: isZero(dump.subarray(firmwareEnd, dataStart)) },
        ...describeLayout(layout),
        markerTool,
    };
    return { report, layout, geometry };
}

function main() {
    const file = process.argv[2];
    check(file && process.argv.length === 3, 'usage: node inspect-head.mjs DUMP (the file dump-head.mjs wrote)');
    const { dump, record } = readDump(file);
    console.log(JSON.stringify(inspectDump(dump, record).report, null, 2));
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
    try {
        main();
    } catch (error) {
        console.error(`Stopped: ${error.message}`);
        process.exitCode = 1;
    }
}
