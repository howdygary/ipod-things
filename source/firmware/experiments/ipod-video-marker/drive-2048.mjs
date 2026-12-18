// SPDX-License-Identifier: GPL-3.0-only
// Builds an emulator drive in the layout of a Windows-formatted 5.5G iPod, from a drive that
// `ipod-boot make-disk` built (512-byte sectors). Regular image files only, never devices; the
// output must be outside this Git worktree.
//   - 2048-byte logical sectors: the partition table and the FAT32 volume count in them. Firmware
//     1.3 uses them only on a Gestalt revision of 0x11 or more (0x2657c8), so a 5G stays at 512
//     and booting this drive needs the emulator told so: --rdval=0x4001591c=0x000b0011 and
//     emulator-2048.patch (see the music sync's README).
//   - Apple's images one 2048-byte header past their directory offsets, the first at 0x4800, each
//     next one at the 2048-aligned end of the one before, as Apple's 5.5G package lays them out.
//     Their lengths stay package 13's; the 5.5G package rounds them to 2048 bytes, which is what
//     makes its OSOS the package-25 bytes.
//   - Partition 0 at LBA 63 and about 64 MiB long, with empty space after the images, as on an
//     iTunes-restored iPod rather than make-disk's exact fit; the FAT32 volume at 64 MiB, formatted
//     as make-disk formats it (16 KiB clusters, 32 reserved sectors, two FATs, label IPOD).
//   - --hibernation: what iPod5.5Firm measured after the last image on a 5.5G, a 4 KiB boot page
//     and a hibernation image (a 0x800-byte header and 32 MB of RAM) in directory slot 3;
//     --cleared: the same with slot 3 cleared, as the iPod's start code leaves it.
//   node drive-2048.mjs --disk STOCK.img --output DRIVE.img [--sectors N] [--hibernation | --cleared]
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import * as fs from 'node:fs';
import * as path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import { readLayout } from './virtual-disk.mjs';

export const UNIT = 2048;
const BASE = 0x800;                 // image base: one sector past the directory offset
const FIRST = 0x4800;               // the first image's directory offset with that base
const DIRECTORY = 0x4200;
export const FIRMWARE_LBA = 63;
export const DATA_LBA = 32768;      // 64 MiB
export const DEFAULT_SECTORS = 1 << 20;   // 2 GiB
const SPC = 8, RESERVED = 32, NFATS = 2, ENTRIES = UNIT / 4;
const MIN_CLUSTERS = 65525;
const BOOT_PAGE = 0x1000;
export const HIBERNATION_BYTES = 32 * 1024 * 1024 + 0x800;

const alignTo = (value, unit) => Math.ceil(value / unit) * unit;
const sha256 = bytes => createHash('sha256').update(bytes).digest('hex');
const hex = value => `0x${value.toString(16)}`;

function partitionEntry(mbr, index, type, start, sectors) {
    const at = 446 + index * 16;
    mbr.set([0x00, 0xfe, 0xff, 0xff, type, 0xfe, 0xff, 0xff], at);
    mbr.writeUInt32LE(start, at + 8);
    mbr.writeUInt32LE(sectors, at + 12);
}

/** The FAT size and cluster count of a FAT32 volume of `sectors` 2048-byte sectors. */
export function fat32Geometry(sectors) {
    let fatSectors = Math.ceil((sectors - RESERVED) / (SPC * ENTRIES + NFATS));
    for (;;) {
        const clusters = Math.floor((sectors - RESERVED - NFATS * fatSectors) / SPC);
        if (fatSectors * ENTRIES >= clusters + 2) {
            assert(clusters >= MIN_CLUSTERS, `${clusters} clusters is FAT16 territory, not FAT32`);
            return { fatSectors, clusters };
        }
        fatSectors++;
    }
}

/** An empty FAT32 volume of `sectors` 2048-byte sectors at LBA `start`, as (sector, bytes) writes. */
export function fat32(sectors, start) {
    const { fatSectors, clusters } = fat32Geometry(sectors);
    const boot = Buffer.alloc(UNIT);
    boot.set([0xeb, 0x58, 0x90], 0);
    boot.write('MSWIN4.1', 3, 'latin1');
    boot.writeUInt16LE(UNIT, 11);
    boot[13] = SPC;
    boot.writeUInt16LE(RESERVED, 14);
    boot[16] = NFATS;
    boot[21] = 0xf8;
    boot.writeUInt16LE(63, 24);
    boot.writeUInt16LE(255, 26);
    boot.writeUInt32LE(start, 28);
    boot.writeUInt32LE(sectors, 32);
    boot.writeUInt32LE(fatSectors, 36);
    boot.writeUInt32LE(2, 44);
    boot.writeUInt16LE(1, 48);
    boot.writeUInt16LE(6, 50);
    boot[64] = 0x80;
    boot[66] = 0x29;
    boot.writeUInt32LE(0x20480001, 67);
    boot.write('IPOD       ', 71, 'latin1');
    boot.write('FAT32   ', 82, 'latin1');
    boot.writeUInt16LE(0xaa55, 510);
    const fsinfo = Buffer.alloc(UNIT);
    fsinfo.write('RRaA', 0, 'latin1');
    fsinfo.write('rrAa', 484, 'latin1');
    fsinfo.writeUInt32LE(clusters - 1, 488);    // cluster 2 is the root directory
    fsinfo.writeUInt32LE(3, 492);
    fsinfo.writeUInt16LE(0xaa55, 510);
    const fat = Buffer.alloc(UNIT);
    fat.writeUInt32LE(0x0ffffff8, 0);
    fat.writeUInt32LE(0x0fffffff, 4);
    fat.writeUInt32LE(0x0fffffff, 8);
    const root = Buffer.alloc(UNIT);
    root.write('IPOD       ', 0, 'latin1');
    root[11] = 0x08;
    return {
        fatSectors, clusters,
        writes: [[0, boot], [1, fsinfo], [6, boot], [7, fsinfo], [RESERVED, fat],
            [RESERVED + fatSectors, fat], [RESERVED + NFATS * fatSectors, root]],
    };
}

/**
 * Partition 0 of the 2048-byte drive from a 512-byte drive's: its header, directory and images,
 * re-laid with the 2048-byte base. Returns the partition bytes and where everything went.
 */
export function relayFirmware(source, { hibernation = 'none', sectors = DATA_LBA - FIRMWARE_LBA - 1 } = {}) {
    const layout = readLayout(source);
    assert.equal(layout.unit, 512, 'The source drive is not a 512-byte drive');
    assert.deepEqual(layout.images.map(image => image.tag), ['osos', 'rsrc', 'aupd'],
        'The source drive does not hold exactly osos, rsrc and aupd');
    const partition = Buffer.alloc(sectors * UNIT);
    source.read(layout.base, DIRECTORY).copy(partition, 0);
    const directory = Buffer.alloc(0x200);
    let dev = FIRST;
    const placed = layout.images.map((image, slot) => {
        const bytes = source.read(layout.base + image.devOffset + layout.header, image.length);
        const entry = Buffer.from(layout.directory.subarray(image.at, image.at + 40));
        entry.writeUInt32LE(dev, 12);
        entry.copy(directory, slot * 40);
        bytes.copy(partition, BASE + dev);
        const at = { tag: image.tag, devOffset: dev, length: image.length, sha256: sha256(bytes) };
        dev = alignTo(BASE + dev + image.length, UNIT);
        return at;
    });
    const bootPage = dev;
    if (hibernation !== 'none') {
        partition.write('booting!', bootPage, 'latin1');
        partition.write('hotstuff', bootPage + 0x200, 'latin1');
        const hibeDev = bootPage + BOOT_PAGE - BASE;
        const ram = partition.subarray(BASE + hibeDev, BASE + hibeDev + HIBERNATION_BYTES);
        assert.equal(ram.length, HIBERNATION_BYTES, 'No room for the hibernation image');
        ram.writeUInt32LE(1, 0);
        for (let at = 0x800; at < ram.length; at += 4096) ram.writeUInt32LE((at * 2654435761) >>> 0, at);
        if (hibernation === 'cleared') {
            directory.writeUInt32LE(0xffffffff, 3 * 40 + 36);
        } else {
            directory.write('!ATA', 3 * 40, 'latin1');
            directory.write('ebih', 3 * 40 + 4, 'latin1');
            directory.writeUInt32LE(hibeDev, 3 * 40 + 12);
            directory.writeUInt32LE(HIBERNATION_BYTES, 3 * 40 + 16);
            directory.writeUInt32LE(0x10000000, 3 * 40 + 20);
        }
        placed.push({ tag: 'hibe', devOffset: hibeDev, length: HIBERNATION_BYTES, cleared: hibernation === 'cleared' });
        dev = BASE + hibeDev + HIBERNATION_BYTES;
    }
    directory.copy(partition, DIRECTORY);
    return { partition, sectors, images: placed, bootPage, freeBytes: partition.length - dev };
}

/** The whole drive, written into `out` (a disk of `sectors` 2048-byte sectors, all zero). */
export function build2048(source, out, { sectors = DEFAULT_SECTORS, hibernation = 'none' } = {}) {
    assert.equal(out.size, sectors * UNIT, 'Output size mismatch');
    const firmware = relayFirmware(source, { hibernation });
    const dataSectors = sectors - DATA_LBA;
    const mbr = Buffer.alloc(512);
    partitionEntry(mbr, 0, 0x00, FIRMWARE_LBA, firmware.sectors);
    partitionEntry(mbr, 1, 0x0b, DATA_LBA, dataSectors);
    mbr.writeUInt16LE(0xaa55, 510);
    out.write(0, mbr);
    out.write(FIRMWARE_LBA * UNIT, firmware.partition);
    const volume = fat32(dataSectors, DATA_LBA);
    for (const [sector, bytes] of volume.writes) out.write((DATA_LBA + sector) * UNIT, bytes);

    const check = readLayout(out);
    assert.equal(check.unit, UNIT, 'The new drive does not read as a 2048-byte drive');
    assert.equal(check.header, BASE, 'Image base is not 0x800');
    check.images.filter(image => image.tag !== 'hibe').forEach((image, index) => {
        assert.equal(sha256(out.read(check.base + image.devOffset + check.header, image.length)),
            firmware.images[index].sha256, `${image.tag} bytes changed`);
    });
    return {
        sectorSize: UNIT, sectors,
        firmwarePartition: { startSector: FIRMWARE_LBA, sectors: firmware.sectors, imageBase: hex(BASE),
            freeBytesAfterImages: firmware.freeBytes },
        images: firmware.images.map(({ tag, devOffset, length, cleared }) =>
            ({ tag, devOffset: hex(devOffset), length: hex(length), ...(cleared ? { cleared } : {}) })),
        bootPage: hibernation === 'none' ? null : hex(firmware.bootPage),
        dataPartition: { startSector: DATA_LBA, sectors: dataSectors, bytesPerSector: UNIT,
            sectorsPerCluster: SPC, fatSectors: volume.fatSectors, clusters: volume.clusters },
        osos: { sha256: firmware.images[0].sha256 },
    };
}

function fileDisk(fd) {
    return {
        size: fs.fstatSync(fd).size,
        read(position, length) {
            const bytes = Buffer.alloc(length);
            assert.equal(fs.readSync(fd, bytes, 0, length, position), length, 'Short read');
            return bytes;
        },
        write(position, bytes) {
            assert.equal(fs.writeSync(fd, bytes, 0, bytes.length, position), bytes.length, 'Short write');
        },
    };
}

function regularFile(value) {
    assert(value && !/^\\\\[.?]\\/.test(value) && !/^\/dev\//.test(value),
        'Device paths are not accepted');
    return path.resolve(value);
}

function main() {
    const { values } = parseArgs({
        options: {
            disk: { type: 'string' }, output: { type: 'string' }, sectors: { type: 'string' },
            hibernation: { type: 'boolean', default: false }, cleared: { type: 'boolean', default: false },
        },
    });
    assert(values.disk && values.output,
        'usage: --disk STOCK.img --output DRIVE.img [--sectors N] [--hibernation | --cleared]');
    assert(!(values.hibernation && values.cleared), 'Choose --hibernation or --cleared, not both');
    const input = regularFile(values.disk);
    const output = regularFile(values.output);
    assert(fs.statSync(input).isFile(), 'The source must be a regular drive image file');
    const repository = fs.realpathSync(path.resolve(path.dirname(fileURLToPath(import.meta.url)),
        '..', '..', '..', '..'));
    const relative = path.relative(repository, path.join(fs.realpathSync(path.dirname(output)),
        path.basename(output)));
    assert(relative.startsWith(`..${path.sep}`) || path.isAbsolute(relative),
        'Drive images must be outside this Git worktree');
    const sectors = values.sectors ? Number(values.sectors) : DEFAULT_SECTORS;
    assert(Number.isSafeInteger(sectors) && sectors > DATA_LBA, 'Unusable --sectors');
    const hibernation = values.cleared ? 'cleared' : values.hibernation ? 'image' : 'none';

    const sourceFd = fs.openSync(input, 'r');
    const outFd = fs.openSync(output, 'wx+');
    let completed = false;
    try {
        fs.ftruncateSync(outFd, sectors * UNIT);
        const report = build2048(fileDisk(sourceFd), fileDisk(outFd), { sectors, hibernation });
        fs.fsyncSync(outFd);
        completed = true;
        console.log(JSON.stringify({ status: 'Virtual emulator drive only; not for physical devices', output, ...report }, null, 2));
    } finally {
        fs.closeSync(sourceFd);
        fs.closeSync(outFd);
        if (!completed) fs.rmSync(output, { force: true });
    }
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
    try {
        main();
    } catch (error) {
        console.error(error.message);
        process.exitCode = 1;
    }
}
