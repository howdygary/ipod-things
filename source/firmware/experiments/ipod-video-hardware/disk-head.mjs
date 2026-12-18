// SPDX-License-Identifier: GPL-3.0-only
// Shared, read-only helpers for the iPod Video hardware toolkit: byte sources (a regular file, or
// a whole disk opened with Node's read-only flag 'r'), the partition checks every tool repeats, the
// Windows disk identification, and the guards on new output files.
import { createHash } from 'node:crypto';
import { spawnSync } from 'node:child_process';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import { fileURLToPath } from 'node:url';

// Windows-formatted 5G iPods report 2048-byte logical sectors over USB (ipodpatcher logs); the
// emulator's drives use 512. Partition entries count in these units.
export const SECTOR_SIZES = Object.freeze([512, 2048]);
// Measured firmware partitions are 64 MiB, about 125 MiB and 192 MiB (iPod5.5Firm); the emulator's
// is 13 MiB. The dump covers LBA 0 up to the data partition.
export const MAX_HEAD_BYTES = 256 * 1024 * 1024;
export const CHUNK_BYTES = 1024 * 1024;
// The first 16 bytes of the banner Apple writes at the start of every firmware partition.
export const STOP_SIGN = Buffer.from('{{~~  /-----\\   ', 'latin1');
export const repository = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..', '..', '..');

export const sha256 = bytes => createHash('sha256').update(bytes).digest('hex');
export const hex = value => `0x${value.toString(16)}`;
export const mib = bytes => Math.round(bytes / 1048576 * 10) / 10;

/** An error meaning "stop here": a check failed and nothing was changed. */
export class Refusal extends Error {
    constructor(message) {
        super(message);
        this.name = 'Refusal';
    }
}
export function refuse(message) {
    throw new Refusal(message);
}
export function check(condition, message) {
    if (!condition) refuse(message);
}

export const isDevicePath = value => /^\\\\[.?]\\/.test(value) || /^\/dev\//.test(value);

/** A path for output people may paste back: the home folder shows as %USERPROFILE% (or ~). */
export function displayPath(file) {
    const resolved = path.resolve(file);
    const inside = path.relative(os.homedir(), resolved);
    if (!inside || inside.startsWith('..') || path.isAbsolute(inside)) return resolved;
    return path.join(process.platform === 'win32' ? '%USERPROFILE%' : '~', inside);
}

function sourceOver(fd, { kind, description, size, sectorSize }) {
    check(SECTOR_SIZES.includes(sectorSize), `${sectorSize}-byte sectors are not supported (only ${SECTOR_SIZES.join(' or ')})`);
    check(Number.isSafeInteger(size) && size > 0 && size % sectorSize === 0, `Unusable disk size ${size}`);
    return {
        kind, description, size, sectorSize,
        read(position, length) {
            // Raw disks only accept whole, aligned sectors; files get the same rule so rehearsals match.
            check(position % sectorSize === 0 && length % sectorSize === 0 && length > 0,
                `Unaligned read at ${hex(position)} (+${hex(length)})`);
            check(position + length <= size, `Read past the end of the disk at ${hex(position)}`);
            const bytes = Buffer.alloc(length);
            for (let done = 0; done < length;) {
                const count = fs.readSync(fd, bytes, done, length - done, position + done);
                check(count > 0, `Short read at ${hex(position + done)}`);
                done += count;
            }
            return bytes;
        },
        close() {
            fs.closeSync(fd);
        },
    };
}

/** A regular file standing in for a disk (lab rehearsals and tests). */
export function fileSource(file, sectorSize) {
    check(!isDevicePath(file), 'Use --disk or --device for disks, not --file');
    const resolved = path.resolve(file);
    check(fs.statSync(resolved).isFile(), `${displayPath(resolved)} is not a regular file`);
    const fd = fs.openSync(resolved, 'r');
    try {
        return sourceOver(fd, { kind: 'file', description: resolved, size: fs.fstatSync(fd).size, sectorSize });
    } catch (error) {
        fs.closeSync(fd);
        throw error;
    }
}

/** A whole disk, opened read-only. Size and sector size come from the operating system's report. */
export function diskSource(devicePath, { sectorSize, size, description = devicePath }) {
    check(isDevicePath(devicePath), `${devicePath} is not a disk path`);
    const fd = fs.openSync(devicePath, 'r');
    try {
        return sourceOver(fd, { kind: 'disk', description, size, sectorSize });
    } catch (error) {
        fs.closeSync(fd);
        throw error;
    }
}

/** A buffer standing in for a disk, for tests and for dumps that start at LBA 0. */
export function memorySource(buffer, sectorSize, { size = buffer.length } = {}) {
    return {
        kind: 'memory', description: 'memory', size, sectorSize,
        read(position, length) {
            check(position % sectorSize === 0 && length % sectorSize === 0 && length > 0,
                `Unaligned read at ${hex(position)} (+${hex(length)})`);
            check(position + length <= size, `Read past the end of the disk at ${hex(position)}`);
            const bytes = Buffer.alloc(length);
            if (position < buffer.length) buffer.copy(bytes, 0, position, Math.min(buffer.length, position + length));
            return bytes;
        },
        close() {},
    };
}

const describeType = type => ({ 0x07: 'exFAT or NTFS', 0x0b: 'FAT32', 0x0c: 'FAT32', 0xee: 'GPT' })[type] ?? hex(type);

/** The MBR of a Windows-formatted iPod: Apple's firmware partition, then FAT32, nothing else. */
export function parseMbr(sector0) {
    check(sector0.toString('latin1', 0, 2) !== 'ER',
        'This iPod is Mac-formatted (Apple Partition Map). These tools support Windows-formatted (FAT32) iPods only.');
    check(sector0.readUInt16LE(510) === 0xaa55, 'No MBR signature (0x55AA) in sector 0');
    const entries = [0, 1, 2, 3].map(index => {
        const at = 446 + index * 16;
        return { index, type: sector0[at + 4], startSector: sector0.readUInt32LE(at + 8), sectors: sector0.readUInt32LE(at + 12) };
    });
    check(!entries.some(entry => entry.type === 0xee), 'This disk uses a GPT partition table, not an iPod MBR');
    const [firmware, data, ...rest] = entries;
    check(firmware.type === 0 && firmware.startSector > 0 && firmware.sectors > 0,
        'Partition 0 is not an Apple firmware partition (type 0x00)');
    check((data.type === 0x0b || data.type === 0x0c) && data.startSector > 0 && data.sectors > 0,
        `Partition 1 is ${data.sectors ? describeType(data.type) : 'missing'}, not FAT32 (type 0x0B or 0x0C)`);
    check(rest.every(entry => entry.type === 0 && entry.sectors === 0), 'Unexpected partitions after the data partition');
    check(firmware.startSector + firmware.sectors <= data.startSector, 'The firmware partition overlaps the data partition');
    return {
        partitions: entries.slice(0, 2).map(entry => ({ ...entry, type: hex(entry.type) })),
        firmware: { startSector: firmware.startSector, sectors: firmware.sectors },
        data: { startSector: data.startSector, sectors: data.sectors, type: hex(data.type) },
    };
}

/** Apple's firmware partition header: the banner, `]ih[`, format version 3 and the directory offset. */
export function checkFirmwareHeader(bytes, sectorSize) {
    check(bytes.subarray(0, STOP_SIGN.length).equals(STOP_SIGN), "Partition 0 does not start with Apple's firmware header" +
        (sectorSize ? ` (does the partition table count in ${sectorSize}-byte sectors?)` : ''));
    check(bytes.toString('latin1', 0x100, 0x104) === ']ih[', 'Partition 0 has no firmware directory marker (]ih[)');
    const version = bytes.readUInt16LE(0x10a);
    check(version === 3, `Firmware partition format version ${version}; the iPod Video uses 3`);
    return { version, directoryOffset: bytes.readUInt32LE(0x104) + 0x200 };
}

/** The data partition's boot sector. Its sector size must match the disk's, which proves the units. */
export function checkFat32BootSector(sector, sectorSize) {
    check(sector.readUInt16LE(510) === 0xaa55,
        "No boot sector where partition 1 starts: the partition table's units do not match this sector size");
    const bytesPerSector = sector.readUInt16LE(11);
    check(bytesPerSector === sectorSize,
        `The data partition's FAT32 says ${bytesPerSector}-byte sectors but the disk reports ${sectorSize}`);
    check(sector.toString('latin1', 82, 90) === 'FAT32   ', 'The data partition is not FAT32');
    // The volume label (the iPod's name) is deliberately not read.
    return {
        bytesPerSector, sectorsPerCluster: sector[13], reservedSectors: sector.readUInt16LE(14), fats: sector[16],
        hiddenSectors: sector.readUInt32LE(28), totalSectors: sector.readUInt32LE(32), fatSectors: sector.readUInt32LE(36),
        fsType: 'FAT32',
    };
}

/** Everything the dump depends on, checked before a byte is copied. */
export function examineHead(source) {
    const { sectorSize, size } = source;
    check(SECTOR_SIZES.includes(sectorSize), `${sectorSize}-byte sectors are not supported`);
    const mbr = parseMbr(source.read(0, sectorSize));
    const firmwareStart = mbr.firmware.startSector * sectorSize;
    const headBytes = mbr.data.startSector * sectorSize;
    check(headBytes <= MAX_HEAD_BYTES,
        `The data partition starts ${mib(headBytes)} MiB in; this toolkit reads at most ${mib(MAX_HEAD_BYTES)} MiB`);
    check((mbr.data.startSector + mbr.data.sectors) * sectorSize <= size,
        `The partition table runs past the end of the disk (does it count in ${sectorSize}-byte sectors?)`);
    const header = checkFirmwareHeader(source.read(firmwareStart, sectorSize), sectorSize);
    check(header.directoryOffset + 400 <= mbr.firmware.sectors * sectorSize, 'The firmware directory is outside partition 0');
    const fat32 = checkFat32BootSector(source.read(headBytes, sectorSize), sectorSize);
    return {
        sectorSize,
        diskBytes: size,
        partitions: mbr.partitions,
        firmwarePartition: {
            startSector: mbr.firmware.startSector, sectors: mbr.firmware.sectors, startByte: firmwareStart,
            bytes: mbr.firmware.sectors * sectorSize, headerVersion: header.version, directoryOffset: hex(header.directoryOffset),
        },
        dataPartition: {
            startSector: mbr.data.startSector, sectors: mbr.data.sectors, startByte: headBytes,
            bytes: mbr.data.sectors * sectorSize, ...fat32,
        },
        headBytes,
    };
}

/**
 * A path for a new file that holds Apple bytes or iPod data: never a device, never inside this Git
 * worktree, never on the iPod's own volumes, and never replacing anything.
 */
export function newOutputPath(file, { forbiddenDriveLetters = [], suffixes = [''] } = {}) {
    check(typeof file === 'string' && file.length > 0, 'An output path is required');
    check(!isDevicePath(file), 'The output must be a file path, not a device');
    const resolved = path.resolve(file);
    const letter = /^([A-Za-z]):/.exec(resolved)?.[1]?.toUpperCase();
    check(!letter || !forbiddenDriveLetters.map(value => value.toUpperCase()).includes(letter),
        `${letter}: is the iPod itself; keep the backup on the computer`);
    // Resolve through the nearest existing folder first, so nothing is created inside the worktree.
    let existing = path.dirname(resolved);
    const rest = [path.basename(resolved)];
    while (!fs.existsSync(existing)) {
        rest.unshift(path.basename(existing));
        existing = path.dirname(existing);
    }
    const real = path.join(fs.realpathSync(existing), ...rest);
    const relative = path.relative(fs.realpathSync(repository), real);
    check(relative.startsWith(`..${path.sep}`) || path.isAbsolute(relative),
        'Keep this file outside the Git worktree: it holds Apple firmware and iPod data');
    fs.mkdirSync(path.dirname(real), { recursive: true });
    for (const suffix of suffixes) check(!fs.existsSync(real + suffix), `${displayPath(real + suffix)} already exists; nothing is overwritten`);
    return real;
}

function powershellJson(script) {
    const result = spawnSync('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command', script],
        { encoding: 'utf8', windowsHide: true, maxBuffer: 1 << 20 });
    if (result.error) throw result.error;
    check(result.status === 0, `PowerShell failed: ${result.stderr.trim()}`);
    const text = result.stdout.trim();
    return text ? JSON.parse(text) : [];
}

// Deliberately no SerialNumber, UniqueId or Location: nothing identifying leaves the machine.
const DISK_FIELDS = 'Number, FriendlyName, Model, BusType, PartitionStyle, LogicalSectorSize, PhysicalSectorSize, Size, NumberOfPartitions, IsOffline, IsReadOnly';

/** The disks Windows sees, with identifying fields left out. */
export function queryWindowsDisks() {
    check(process.platform === 'win32', '--disk and --list are for Windows; elsewhere use --device');
    const disks = powershellJson(`ConvertTo-Json -Compress -InputObject @(Get-Disk | Select-Object ${DISK_FIELDS})`);
    return (Array.isArray(disks) ? disks : [disks]).map(disk => ({
        ...disk, FriendlyName: String(disk.FriendlyName ?? '').trim(), Model: String(disk.Model ?? '').trim(),
        BusType: String(disk.BusType ?? ''), PartitionStyle: String(disk.PartitionStyle ?? ''),
    }));
}

/** Drive letters of a Windows disk's volumes, so the backup is never written onto the iPod. */
export function queryWindowsDriveLetters(number) {
    const letters = powershellJson('ConvertTo-Json -Compress -InputObject @(Get-Partition -DiskNumber ' +
        `${Number(number)} | ForEach-Object { [string]$_.DriveLetter })`);
    return (Array.isArray(letters) ? letters : [letters]).filter(letter => /^[A-Za-z]$/.test(letter));
}

export const looksLikeIpod = disk => /ipod/i.test(`${disk.FriendlyName} ${disk.Model}`);

/** Exactly one USB disk identifies as an iPod, it is the one asked for, and its format is supported. */
export function checkWindowsDisk(disks, number) {
    const disk = disks.find(candidate => candidate.Number === number);
    check(disk, `There is no disk ${number}; run --list`);
    check(looksLikeIpod(disk), `Disk ${number} (${disk.FriendlyName || disk.Model}) does not identify as an Apple iPod`);
    check(disk.BusType === 'USB', `Disk ${number} is on ${disk.BusType}, not USB`);
    check(disks.filter(looksLikeIpod).length === 1, 'More than one disk identifies as an iPod; connect only one');
    check(disk.PartitionStyle !== 'RAW',
        "Windows does not recognize this disk's partition table (Mac-formatted iPods show as RAW). Do not initialize or format it.");
    check(disk.PartitionStyle === 'MBR', `Disk ${number} uses ${disk.PartitionStyle}, not the MBR of a Windows-formatted iPod`);
    check(SECTOR_SIZES.includes(disk.LogicalSectorSize), `Disk ${number} has ${disk.LogicalSectorSize}-byte sectors`);
    return {
        number, path: `\\\\.\\PhysicalDrive${number}`, name: disk.FriendlyName || disk.Model, busType: disk.BusType,
        partitionStyle: disk.PartitionStyle, sectorSize: disk.LogicalSectorSize, physicalSectorSize: disk.PhysicalSectorSize,
        size: disk.Size,
    };
}
