// SPDX-License-Identifier: GPL-3.0-only
// Mac format (APM) to Windows format (MBR/FAT32) for a 5G iPod Video, so GaryOS can be installed on
// an iPod last restored on a Mac. Writing the result to the iPod erases its music volume: only with
// the owner's approval, following MACOS.md. This tool only writes new files.
//   node apm-to-mbr.mjs --dump ipod-head-apm.img --data-start-mib 72 --out mbr-head.bin
//     The new start of the disk, from a dump-head.mjs dump of the Mac-format iPod: an MBR whose
//     partition 0 (type 0x00) is Apple's firmware partition at the same sector, extended to the new
//     FAT32 start, and whose partition 1 (type 0x0B) runs to the end of the disk; Apple's firmware
//     partition copied byte for byte; zeros elsewhere, including the APM map and the added space.
//   node apm-to-mbr.mjs --fat32-end rehearsal.img
//     After newfs_msdos has made an empty FAT32 volume in an iPod-sized image holding that start:
//     how many bytes from LBA 0 hold the new layout (through the root directory cluster).
import * as fs from 'node:fs';
import * as path from 'node:path';
import { pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import {
    CHUNK_BYTES, MAX_HEAD_BYTES, check, checkFat32BootSector, checkFirmwareHeader, displayPath, fileSource, newOutputPath,
    parseMbr, sha256,
} from './disk-head.mjs';
import { dumpGeometry, readDump } from './inspect-head.mjs';

export const TOOL = 'apm-to-mbr.mjs 1';
const SECTOR = 512;
const MIB_SECTORS = 2048;

/** CHS for an MBR entry with the usual 255 heads and 63 sectors per track, saturating past 1023 cylinders. */
function chs(lba) {
    let cylinder = Math.floor(lba / (255 * 63));
    let head = Math.floor(lba / 63) % 255;
    let sector = (lba % 63) + 1;
    if (cylinder > 1023) [cylinder, head, sector] = [1023, 254, 63];
    return [head, (sector & 0x3f) | ((cylinder >> 2) & 0xc0), cylinder & 0xff];
}

function setEntry(mbr, index, type, startSector, sectors) {
    const at = 446 + index * 16;
    mbr[at] = 0;
    mbr.set(chs(startSector), at + 1);
    mbr[at + 4] = type;
    mbr.set(chs(startSector + sectors - 1), at + 5);
    mbr.writeUInt32LE(startSector, at + 8);
    mbr.writeUInt32LE(sectors, at + 12);
}

/** The new disk start, from LBA 0 up to the FAT32 partition, built from a Mac-format dump. */
export function buildMbrHead(dump, record, { dataStartSector }) {
    const { sectorSize, mbr, firmwareStart, firmwareEnd } = dumpGeometry(dump, record);
    check(mbr.scheme === 'APM', 'This is not a Mac-format (APM) dump; a Windows-format iPod needs no conversion');
    check(sectorSize === SECTOR, `${sectorSize}-byte sectors: only the 5G's 512-byte layout is supported`);
    checkFirmwareHeader(dump.subarray(firmwareStart, firmwareStart + SECTOR), SECTOR);
    check(Number.isSafeInteger(dataStartSector) && dataStartSector > 0 && dataStartSector % MIB_SECTORS === 0,
        'The FAT32 partition must start on a whole MiB');
    check(dataStartSector * SECTOR >= firmwareEnd,
        `The FAT32 partition must start after Apple's firmware partition, which ends at sector ${firmwareEnd / SECTOR}`);
    check(dataStartSector * SECTOR <= MAX_HEAD_BYTES, 'The firmware partition would be longer than the 256 MiB this toolkit reads');
    const dataSectors = record.diskBytes / SECTOR - dataStartSector;
    check(Number.isSafeInteger(dataSectors) && dataSectors > 0 && dataSectors < 2 ** 32,
        'The FAT32 partition does not fit the disk or an MBR entry');

    const head = Buffer.alloc(dataStartSector * SECTOR);
    dump.copy(head, firmwareStart, firmwareStart, firmwareEnd);
    setEntry(head, 0, 0x00, mbr.firmware.startSector, dataStartSector - mbr.firmware.startSector);
    setEntry(head, 1, 0x0b, dataStartSector, dataSectors);
    head.writeUInt16LE(0xaa55, 510);
    const table = parseMbr(head.subarray(0, SECTOR));
    return {
        head,
        firmwarePartition: { ...table.firmware, copiedSectors: mbr.firmware.sectors, freeBytesAdded: head.length - firmwareEnd },
        dataPartition: table.data,
        firmwareSha256: sha256(dump.subarray(firmwareStart, firmwareEnd)),
    };
}

function readChunked(source, position, length, visit) {
    for (let done = 0; done < length;) {
        const count = Math.min(CHUNK_BYTES, length - done);
        visit(source.read(position + done, count), done);
        done += count;
    }
}

/**
 * Where an empty FAT32 volume's structures end: its reserved sectors, its FATs and the root directory
 * cluster. Refuses a volume that has been used (mounted, written): anything allocated past the root
 * directory would be missing from the part cut out for the iPod.
 */
export function fat32End(source) {
    check(source.sectorSize === SECTOR, 'Only 512-byte sectors are supported');
    const table = parseMbr(source.read(0, SECTOR));
    const start = table.data.startSector;
    const boot = source.read(start * SECTOR, SECTOR);
    const fat = checkFat32BootSector(boot, SECTOR);
    check(fat.hiddenSectors === start, "The FAT32 volume's hidden-sector count is not its partition's start");
    check(fat.totalSectors === table.data.sectors, 'The FAT32 volume is not as long as its partition');
    check(fat.reservedSectors > 0 && fat.fats > 0 && fat.fatSectors > 0 && fat.sectorsPerCluster > 0,
        'The FAT32 boot sector has zero-sized fields');
    check(boot.readUInt32LE(44) === 2, 'The root directory is not the first cluster; format a fresh image');

    const fatStart = (start + fat.reservedSectors) * SECTOR;
    const fatBytes = fat.fatSectors * SECTOR;
    const first = [];
    readChunked(source, fatStart, fatBytes, (bytes, offset) => {
        first.push(sha256(bytes));
        const from = offset === 0 ? 12 : 0;
        if (offset === 0) check((bytes.readUInt32LE(8) & 0x0fffffff) >= 0x0ffffff8, 'The root directory is not a single cluster');
        check(bytes.subarray(from).every(byte => byte === 0),
            'Clusters past the root directory are in use: format a fresh image and never mount it');
    });
    for (let copy = 1; copy < fat.fats; ++copy) {
        readChunked(source, fatStart + copy * fatBytes, fatBytes, (bytes, offset) => {
            check(sha256(bytes) === first[offset / CHUNK_BYTES], `FAT copy ${copy + 1} differs from the first`);
        });
    }
    const dataStart = start + fat.reservedSectors + fat.fats * fat.fatSectors;
    const root = source.read(dataStart * SECTOR, fat.sectorsPerCluster * SECTOR);
    for (let at = 0; at < root.length && root[at] !== 0; at += 32) {
        const attributes = root[at + 11];
        // newfs_msdos writes its label as 0x28 (archive and volume label); 0x0F is a long-name entry.
        const label = (attributes & 0x18) === 0x08 && (attributes & 0x0f) !== 0x0f;
        check(root[at] === 0xe5 || label, 'The FAT32 root directory is not empty');
    }
    return (dataStart + fat.sectorsPerCluster) * SECTOR;
}

function main() {
    const usage = 'usage: --dump APM_DUMP --data-start-mib N --out FILE | --fat32-end IMAGE';
    const { values } = parseArgs({
        options: { dump: { type: 'string' }, 'data-start-mib': { type: 'string' }, out: { type: 'string' }, 'fat32-end': { type: 'string' } },
    });
    if (values['fat32-end'] !== undefined) {
        check(values.dump === undefined && values.out === undefined, usage);
        const source = fileSource(values['fat32-end'], SECTOR);
        try {
            console.log(fat32End(source));
        } finally {
            source.close();
        }
        return;
    }
    check(values.dump && values['data-start-mib'] && values.out, usage);
    check(/^\d+$/.test(values['data-start-mib']), '--data-start-mib takes a whole number of MiB');
    const { dump, record } = readDump(values.dump);
    const result = buildMbrHead(dump, record, { dataStartSector: Number(values['data-start-mib']) * MIB_SECTORS });
    const out = newOutputPath(values.out);
    fs.writeFileSync(out, result.head, { flag: 'wx' });
    console.log(JSON.stringify({
        tool: TOOL, out: displayPath(out), bytes: result.head.length, sha256: sha256(result.head),
        firmwarePartition: result.firmwarePartition, dataPartition: result.dataPartition, firmwareSha256: result.firmwareSha256,
    }, null, 2));
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
    try {
        main();
    } catch (error) {
        console.error(`Stopped: ${error.message}`);
        process.exitCode = 1;
    }
}
