// SPDX-License-Identifier: GPL-3.0-only
// Synthetic iPod drives for the tests: Apple's container format (MBR, firmware partition header,
// image directory, FAT32 boot sector) around made-up image bytes, in either sector size. No Apple
// code or data.
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import { STOP_SIGN, hex, memorySource, sha256 } from './disk-head.mjs';
import { dumpHead } from './dump-head.mjs';
import { additive } from './firmware-layout.mjs';
import { readDump } from './inspect-head.mjs';

export const pattern = (length, seed) => Buffer.from(Array.from({ length }, (_, index) => (index * 7 + seed * 13) & 0xff));

/** dump-head.mjs's dump of a fixture, read back with its record. */
export function dumpOf(fixture) {
    const out = path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'ipod-hw-')), 'head.img');
    dumpHead(memorySource(fixture.drive, fixture.sectorSize), out, { sourceInfo: { kind: 'file' } });
    return readDump(out);
}

/** A longer "build" of the fixture's OSOS: two words changed and bytes appended, with its report. */
export function patchedOsos(fixture, { extra = 0x800, sites = [0x100, 0x200] } = {}) {
    const stock = fixture.images[0].bytes;
    const patched = Buffer.concat([stock, pattern(extra, 5)]);
    for (const at of sites) patched.writeUInt32LE((stock.readUInt32LE(at) ^ 0xffffffff) >>> 0, at);
    const report = {
        inputSha256: sha256(stock), outputSha256: sha256(patched),
        sites: sites.map(at => ({ at: hex(at), was: hex(stock.readUInt32LE(at)), now: hex(patched.readUInt32LE(at)) })),
    };
    return { stock, patched, report };
}

/**
 * Images sit back to back the way Apple lays them out: each image's directory offset is the end of
 * the previous image's bytes, and its bytes start one image base later.
 *   hibe     bytes of a hibernation image added after the others (0: none), 0x800 past aupd
 *   cleared  a cleared directory slot after the last entry, as the iPod's start code leaves it
 *   tail     bytes written right after the last image (a stale boot page)
 */
export function syntheticDrive({
    sectorSize = 512, base = sectorSize, firmwareStartSector = 63,
    images = [['osos', 0x1000], ['rsrc', 0x800], ['aupd', 0x800]],
    hibe = 0, cleared = false, tail = null, slackBytes = 4 * sectorSize, slackFill = 0, gapSectors = 4, dataSectors = 64,
} = {}) {
    let devOffset = base >= 0x800 ? 0x4800 : 0x4400;
    const placed = images.map(([tag, length], index) => {
        const image = { tag, devOffset, length, bytes: pattern(length, index + 1) };
        devOffset = base + devOffset + length;
        return image;
    });
    const lastEnd = devOffset;
    if (hibe) {
        const bytes = pattern(hibe, 9);
        bytes.writeUInt32LE(1, 0);
        placed.push({ tag: 'hibe', devOffset: lastEnd + 0x800, length: hibe, bytes });
    }
    const used = Math.max(...placed.map(image => base + image.devOffset + image.length)) + (tail?.length ?? 0);
    const firmwareBytes = Math.ceil((used + slackBytes) / sectorSize) * sectorSize;
    const firmwareSectors = firmwareBytes / sectorSize;
    const dataStartSector = firmwareStartSector + firmwareSectors + gapSectors;
    const drive = Buffer.alloc((dataStartSector + dataSectors) * sectorSize);

    drive.writeUInt16LE(0xaa55, 510);
    drive.writeUInt32LE(firmwareStartSector, 446 + 8);
    drive.writeUInt32LE(firmwareSectors, 446 + 12);
    drive[462 + 4] = 0x0b;
    drive.writeUInt32LE(dataStartSector, 462 + 8);
    drive.writeUInt32LE(dataSectors, 462 + 12);

    const firmwareStart = firmwareStartSector * sectorSize;
    const partition = drive.subarray(firmwareStart, firmwareStart + firmwareBytes);
    STOP_SIGN.copy(partition, 0);
    partition.write(']ih[', 0x100, 'latin1');
    partition.writeUInt32LE(0x4000, 0x104);
    partition.writeUInt16LE(3, 0x10a);
    placed.forEach((image, slot) => {
        const at = 0x4200 + slot * 40;
        partition.write('!ATA', at, 'latin1');
        Buffer.from(image.tag, 'latin1').reverse().copy(partition, at + 4);
        partition.writeUInt32LE(image.tag === 'aupd' ? 1 : 0, at + 8);
        partition.writeUInt32LE(image.devOffset, at + 12);
        partition.writeUInt32LE(image.length, at + 16);
        partition.writeUInt32LE(0x10000000, at + 20);
        // aupd is encrypted on a real iPod and its sum does not reproduce; mimic that.
        partition.writeUInt32LE(image.tag === 'aupd' ? 0x1234 : additive(image.bytes), at + 28);
        partition.writeUInt32LE(0xb012, at + 32);
        image.bytes.copy(partition, base + image.devOffset);
    });
    if (cleared) partition.writeUInt32LE(0xffffffff, 0x4200 + placed.length * 40 + 36);
    partition.fill(slackFill, used);
    if (tail) tail.copy(partition, lastEnd);

    const dataStart = dataStartSector * sectorSize;
    const boot = drive.subarray(dataStart, dataStart + sectorSize);
    Buffer.from([0xeb, 0x58, 0x90]).copy(boot, 0);
    boot.write('MSWIN4.1', 3, 'latin1');
    boot.writeUInt16LE(sectorSize, 11);
    boot[13] = 8;
    boot.writeUInt16LE(32, 14);
    boot[16] = 2;
    boot.writeUInt32LE(dataStartSector, 28);
    boot.writeUInt32LE(dataSectors, 32);
    boot.writeUInt32LE(1, 36);
    boot.write('FAT32   ', 82, 'latin1');
    boot.writeUInt16LE(0xaa55, 510);

    return { drive, sectorSize, base, firmwareStart, firmwareBytes, dataStart, lastEnd, images: placed };
}

/** An Apple Partition Map and a minimal HFS-family volume header around the same firmware. */
export function syntheticMacDrive({ fsType = 'HFS+', ...options } = {}) {
    const fixture = syntheticDrive(options);
    const { drive, sectorSize, firmwareStart, firmwareBytes, dataStart } = fixture;
    const dataBytes = drive.length - dataStart;
    drive.fill(0, 0, firmwareStart);
    drive.write('ER', 0, 'latin1');
    drive.writeUInt16BE(sectorSize, 2);
    drive.writeUInt32BE(drive.length / sectorSize, 4);
    const entries = [
        ['Apple_partition_map', 1, firmwareStart / sectorSize - 1],
        ['Apple_MDFW', firmwareStart / sectorSize, firmwareBytes / sectorSize],
        ['Apple_HFS', dataStart / sectorSize, dataBytes / sectorSize],
    ];
    for (const [index, [type, start, blocks]] of entries.entries()) {
        const at = (index + 1) * sectorSize;
        drive.write('PM', at, 'latin1');
        drive.writeUInt32BE(entries.length, at + 4);
        drive.writeUInt32BE(start, at + 8);
        drive.writeUInt32BE(blocks, at + 12);
        drive.write('Private volume name', at + 16, 'latin1');
        drive.write(type, at + 48, 'latin1');
    }
    drive.fill(0, dataStart, dataStart + Math.max(2048, sectorSize));
    const at = dataStart + 1024;
    if (fsType === 'HFS') {
        drive.write('BD', at, 'latin1');
        drive.writeUInt16BE((dataBytes - 2048) / 512, at + 18);
        drive.writeUInt32BE(512, at + 20);
        drive.writeUInt16BE(4, at + 28);
    } else {
        drive.write(fsType === 'HFSX' ? 'HX' : 'H+', at, 'latin1');
        drive.writeUInt16BE(fsType === 'HFSX' ? 5 : 4, at + 2);
        drive.writeUInt32BE(512, at + 40);
        drive.writeUInt32BE(dataBytes / 512, at + 44);
    }
    return fixture;
}
