// SPDX-License-Identifier: GPL-3.0-only
// Replace OSOS inside an emulator's virtual drive image. Regular image files only, never devices.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import * as fs from 'node:fs';
import * as path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import { recipe } from './build.mjs';

const SECTOR = 512;
// Partition entries count in the drive's logical sectors: 512 bytes on the emulator's own drives
// and on a 5G, 2048 on a Windows-formatted 5.5G (firmware 1.3 picks the size from the hardware,
// see drive-2048.mjs). The unit is the one that puts Apple's directory where partition 0 starts.
const UNITS = [512, 2048];
const DIRECTORY = 0x4200;
const HEADERS = [0x200, 0x800, 0, 0x400, 0x1000];
// Only these checksums reproduce: aupd is encrypted, a hibernation image has none.
const CHECKSUMMED = new Set(['osos', 'rsrc']);
const CHUNK = 1 << 20;
const KNOWN_OSOS = new Map([
    [recipe.sha256, 'Apple iPod_13.1.3 (package 13): the baseline these recipes accept'],
    ['784ae3d5540fd2f89e8c947b93629e97f62a06dc311d9745aab143e4db6bb251',
        'Apple iPod_25.1.3 (package 25): package 13 plus 1,536 zero bytes; not accepted'],
]);
const alignTo = (value, unit) => Math.ceil(value / unit) * unit;
const hex = value => `0x${value.toString(16)}`;
const sha256 = bytes => createHash('sha256').update(bytes).digest('hex');
const additive = bytes => bytes.reduce((total, byte) => (total + byte) >>> 0, 0);

export function memoryDisk(buffer) {
    return {
        size: buffer.length,
        read(position, length) {
            assert(position >= 0 && position + length <= buffer.length, 'Short read');
            return Buffer.from(buffer.subarray(position, position + length));
        },
        write(position, bytes) {
            assert(position >= 0 && position + bytes.length <= buffer.length, 'Short write');
            bytes.copy(buffer, position);
        },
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

export function readLayout(disk) {
    const mbr = disk.read(0, SECTOR);
    assert.equal(mbr.readUInt16LE(510), 0xaa55, 'No MBR signature');
    const entry = index => {
        const at = 446 + index * 16;
        return { type: mbr[at + 4], start: mbr.readUInt32LE(at + 8), sectors: mbr.readUInt32LE(at + 12) };
    };
    const firmware = entry(0);
    assert(firmware.type === 0 && firmware.start > 0 && firmware.sectors > 0,
        'Partition 0 is not an Apple firmware partition');
    const unit = UNITS.find(size => firmware.start * size + DIRECTORY + 4 <= disk.size &&
        disk.read(firmware.start * size + DIRECTORY, 4).toString('latin1') === '!ATA');
    assert(unit, 'No firmware directory in partition 0 with 512- or 2048-byte sectors');
    const nextStart = Math.min(...[1, 2, 3].map(entry).filter(part => part.sectors > 0)
        .map(part => part.start), Math.floor(disk.size / unit));
    assert(nextStart >= firmware.start + firmware.sectors, 'Partitions overlap');
    const base = firmware.start * unit;
    const directory = disk.read(base + DIRECTORY, SECTOR);
    const images = [];
    for (let at = 0; at + 40 <= SECTOR; at += 40) {
        const magic = directory.toString('latin1', at, at + 4);
        if (magic !== '!ATA' && magic !== 'ATA!') break;
        images.push({
            at,
            tag: Buffer.from(directory.subarray(at + 4, at + 8)).reverse().toString('latin1'),
            devOffset: directory.readUInt32LE(at + 12),
            length: directory.readUInt32LE(at + 16),
            entry: directory.readUInt32LE(at + 24),
            checksum: directory.readUInt32LE(at + 28),
        });
    }
    assert(images.length > 0 && images[0].tag === 'osos', 'Image 0 is not OSOS');
    assert.equal(images[0].entry, 0, 'OSOS already has an appended entry point');
    const osos = images[0];
    const header = [...new Set([unit, ...HEADERS])].find(candidate =>
        base + osos.devOffset + candidate + osos.length <= disk.size &&
        additive(disk.read(base + osos.devOffset + candidate, osos.length)) === osos.checksum);
    assert(header !== undefined, 'OSOS checksum does not reproduce at a known header offset');
    for (let index = 0; index < images.length; ++index) {
        const image = images[index];
        const end = image.devOffset + header + image.length;
        assert(end <= (images[index + 1]?.devOffset ?? firmware.sectors * unit),
            `${image.tag} overlaps the next image or partition end`);
        if (CHECKSUMMED.has(image.tag)) {
            assert.equal(additive(disk.read(base + image.devOffset + header, image.length)),
                image.checksum, `${image.tag} checksum does not reproduce`);
        }
    }
    return { mbr, unit, firmware, nextStart, base, directory, images, header };
}

/** Read-only summary of a drive image or a dump that starts at LBA 0. */
export function inspectLayout(disk) {
    const mbr = disk.read(0, SECTOR);
    const report = {
        mbrSignature: mbr.readUInt16LE(510) === 0xaa55,
        partitions: [0, 1, 2, 3].map(index => {
            const at = 446 + index * 16;
            return { type: hex(mbr[at + 4]), start: mbr.readUInt32LE(at + 8), sectors: mbr.readUInt32LE(at + 12) };
        }).filter(part => part.sectors > 0),
    };
    let layout;
    try {
        layout = readLayout(disk);
    } catch (error) {
        return { ...report, layoutUnderstood: false, problem: error.message };
    }
    const { unit, firmware, nextStart, base, images, header } = layout;
    const osos = disk.read(base + images[0].devOffset + header, images[0].length);
    const last = images.at(-1);
    return {
        ...report,
        layoutUnderstood: true,
        sectorSize: unit,
        header,
        images: images.map(({ tag, devOffset, length, entry }) =>
            ({ tag, devOffset: hex(devOffset), length: hex(length), entryOffset: hex(entry) })),
        osos: {
            bytes: osos.length,
            sha256: sha256(osos),
            identity: KNOWN_OSOS.get(sha256(osos)) ?? 'Unknown: not a baseline these recipes accept',
        },
        // M1b needs 1,536 bytes here, or a grown partition 0 using the empty sectors below.
        slackBytesInFirmwarePartition: firmware.sectors * unit - (last.devOffset + header + last.length),
        sectorsBeforeNextPartition: nextStart - firmware.start - firmware.sectors,
    };
}

export function replaceOsos(disk, patched, { expectedSha256 = recipe.sha256 } = {}) {
    assert(patched.length > 0 && patched.length <= 0x800000, 'Unexpected OSOS size');
    const layout = readLayout(disk);
    const { unit, firmware, base, images, header } = layout;
    const align = value => alignTo(value, unit);
    const [osos, ...following] = images;
    const original = disk.read(base + osos.devOffset + header, osos.length);
    assert.equal(sha256(original), expectedSha256, 'Drive OSOS is not the expected baseline');
    const contents = following.map(image =>
        sha256(disk.read(base + image.devOffset + header, image.length)));

    const ososEnd = osos.devOffset + header + align(patched.length);
    const delta = following.length ? align(Math.max(0, ososEnd - following[0].devOffset)) : 0;
    const last = following.at(-1);
    const required = Math.max(ososEnd, last ? last.devOffset + delta + header + last.length : 0);
    const sectors = Math.max(firmware.sectors, Math.ceil(required / unit));
    assert(firmware.start + sectors <= layout.nextStart, 'Grown firmware partition would overlap data');
    if (sectors > firmware.sectors) {
        assert(disk.read(base + firmware.sectors * unit, (sectors - firmware.sectors) * unit)
            .every(byte => byte === 0), 'Space after the firmware partition is not empty');
    }

    for (const image of [...following].reverse()) {
        if (!delta) break;
        for (let offset = header + image.length; offset > 0; offset -= CHUNK) {
            const length = Math.min(CHUNK, offset);
            const start = base + image.devOffset + offset - length;
            disk.write(start + delta, disk.read(start, length));
        }
    }
    const contentStart = base + osos.devOffset + header;
    const nextBlock = base + (following.length ? following[0].devOffset + delta : ososEnd);
    disk.write(contentStart, patched);
    disk.write(contentStart + patched.length, Buffer.alloc(nextBlock - contentStart - patched.length));

    const directory = Buffer.from(layout.directory);
    directory.writeUInt32LE(patched.length, osos.at + 16);
    directory.writeUInt32LE(additive(patched), osos.at + 28);
    for (const image of following) directory.writeUInt32LE(image.devOffset + delta, image.at + 12);
    disk.write(base + DIRECTORY, directory);
    if (sectors !== firmware.sectors) {
        const mbr = Buffer.from(layout.mbr);
        mbr.writeUInt32LE(sectors, 446 + 12);
        disk.write(0, mbr);
    }

    const result = readLayout(disk);
    assert.equal(result.header, header, 'Header offset changed');
    assert.equal(sha256(disk.read(base + result.images[0].devOffset + header, patched.length)),
        sha256(patched), 'OSOS read-back mismatch');
    result.images.slice(1).forEach((image, index) => {
        assert.equal(image.devOffset, following[index].devOffset + delta, `${image.tag} offset mismatch`);
        assert.equal(sha256(disk.read(base + image.devOffset + header, image.length)), contents[index],
            `${image.tag} content changed`);
    });
    return {
        sectorSize: unit,
        header,
        oldOsosBytes: osos.length,
        newOsosBytes: patched.length,
        movedBytes: delta,
        oldFirmwareSectors: firmware.sectors,
        newFirmwareSectors: sectors,
        images: result.images.map(({ tag, devOffset, length }) =>
            ({ tag, devOffset: `0x${devOffset.toString(16)}`, length: `0x${length.toString(16)}` })),
    };
}

function regularFile(value) {
    assert(value && !/^\\\\[.?]\\/.test(value), 'Device and extended device paths are not accepted');
    return path.resolve(value);
}

function main() {
    const { values } = parseArgs({
        options: {
            disk: { type: 'string' }, osos: { type: 'string' }, output: { type: 'string' },
            'expected-osos-sha256': { type: 'string', default: recipe.sha256 },
            inspect: { type: 'string' },
        },
    });
    if (values.inspect) {
        const file = regularFile(values.inspect);
        assert(fs.statSync(file).isFile(), 'Inspect a regular file such as a dump, not a device');
        const fd = fs.openSync(file, 'r');
        try {
            const { size, read } = fileDisk(fd);
            console.log(JSON.stringify({
                status: 'Read-only inspection', file,
                ...inspectLayout({ size, read }),
            }, null, 2));
        } finally {
            fs.closeSync(fd);
        }
        return;
    }
    assert(values.disk && values.osos && values.output,
        'usage: --disk DRIVE.img --osos PATCHED.bin --output NEW.img, or --inspect FILE');
    const input = regularFile(values.disk);
    const osos = regularFile(values.osos);
    const output = regularFile(values.output);
    assert(fs.statSync(input).isFile() && fs.statSync(osos).isFile(), 'Inputs must be regular files');
    const repository = fs.realpathSync(path.resolve(path.dirname(fileURLToPath(import.meta.url)),
        '..', '..', '..', '..'));
    const relative = path.relative(repository, path.join(fs.realpathSync(path.dirname(output)),
        path.basename(output)));
    assert(relative.startsWith(`..${path.sep}`) || path.isAbsolute(relative),
        'Drive images must be outside this Git worktree');

    fs.copyFileSync(input, output, fs.constants.COPYFILE_EXCL);
    const writes = [];
    const fd = fs.openSync(output, 'r+');
    let completed = false;
    try {
        const disk = fileDisk(fd);
        const write = disk.write;
        disk.write = (position, bytes) => {
            writes.push([position, position + bytes.length]);
            write(position, bytes);
        };
        const report = replaceOsos(disk, fs.readFileSync(osos), {
            expectedSha256: values['expected-osos-sha256'],
        });
        const firmwareStart = disk.read(0, SECTOR).readUInt32LE(446 + 8) * report.sectorSize;
        const firmwareEnd = firmwareStart + report.newFirmwareSectors * report.sectorSize;
        assert(writes.every(([start, end]) => end <= SECTOR || (start >= firmwareStart && end <= firmwareEnd)),
            'A write escaped the MBR and firmware partition');
        fs.fsyncSync(fd);
        completed = true;
        console.log(JSON.stringify({
            status: 'Virtual emulator drive only; not for physical devices',
            output, ososSha256: sha256(fs.readFileSync(osos)), ...report,
        }, null, 2));
    } finally {
        fs.closeSync(fd);
        // A partly rewritten copy must not be mistaken for a usable drive.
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
