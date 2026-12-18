// SPDX-License-Identifier: GPL-3.0-only
// Reads Apple's firmware partition from a buffer: the image directory (including the hibernation
// entry real iPods have and the emulator's drives do not), the image base, checksums, the OSOS
// identity and the free space. Read-only; the plan step builds on it.
import { checkFirmwareHeader, hex, sha256 } from './disk-head.mjs';

export const PACKAGE_13 = 'f7b7670bafd1d6ac45effa00b4d314550c030218a953468cfc6057d6d80e6ea7';
export const KNOWN_OSOS = new Map([
    [PACKAGE_13, 'Apple iPod_13.1.3 (package 13): the baseline these tools accept'],
    ['784ae3d5540fd2f89e8c947b93629e97f62a06dc311d9745aab143e4db6bb251',
        'Apple iPod_25.1.3 (package 25, 5.5G): not accepted'],
]);
export const TAGS = Object.freeze(['osos', 'rsrc', 'aupd', 'hibe', 'osbk']);
export const SLOTS = 10;
export const SLOT_BYTES = 40;
// iPod5.5Firm (re/hibernation-restore.md, measured on a 5.5G): a 4 KiB boot page follows the last
// image, then the hibernation image: a 0x800-byte header and the iPod's RAM. The iPod's start code
// can clear the `hibe` entry and leave the stale image in place.
export const BOOT_PAGE = 0x1000;
export const DUMP_HEADER = 0x800;
const MiB = 1 << 20;
const MARKERS = ['booting!', 'hotstuff', 'battislo'];
const BASES = [0x200, 0x800, 0x400, 0x1000, 0];

export function additive(bytes) {
    let total = 0;
    for (let index = 0; index < bytes.length; ++index) total = (total + bytes[index]) >>> 0;
    return total;
}

const zeroes = new Map();
export function isZero(bytes) {
    if (!zeroes.has(bytes.length)) zeroes.set(bytes.length, Buffer.alloc(bytes.length));
    return bytes.equals(zeroes.get(bytes.length));
}

// Erased flash often reads as 0xFF rather than 0x00.
const ones = new Map();
export function isBlank(bytes) {
    if (!ones.has(bytes.length)) ones.set(bytes.length, Buffer.alloc(bytes.length, 0xff));
    return isZero(bytes) || bytes.equals(ones.get(bytes.length));
}

function parseSlot(raw, slot) {
    if (isZero(raw)) return { slot, kind: 'empty' };
    if (isZero(raw.subarray(0, 36)) && raw.readUInt32LE(36) === 0xffffffff) return { slot, kind: 'cleared' };
    const tag = Buffer.from(raw.subarray(4, 8)).reverse().toString('latin1');
    if (raw.toString('latin1', 0, 4) !== '!ATA' || !TAGS.includes(tag)) return { slot, kind: 'unknown', head: raw.toString('hex', 0, 8) };
    return {
        slot, kind: 'image', tag, id: raw.readUInt32LE(8), devOffset: raw.readUInt32LE(12), length: raw.readUInt32LE(16),
        address: raw.readUInt32LE(20), entryOffset: raw.readUInt32LE(24), checksum: raw.readUInt32LE(28),
        version: raw.readUInt32LE(32), loadAddress: raw.readUInt32LE(36),
    };
}

/**
 * `partition` holds partition 0 from its first byte. Offsets in the result are relative to it.
 * Anything not understood is listed in `problems`; callers treat a non-empty list as "stop".
 */
export function readFirmwareLayout(partition, { sectorSize }) {
    const problems = [];
    const header = checkFirmwareHeader(partition.subarray(0, 0x200));
    const directoryEnd = header.directoryOffset + SLOTS * SLOT_BYTES;
    const directory = partition.subarray(header.directoryOffset, directoryEnd);
    const slots = Array.from({ length: SLOTS }, (_, slot) => parseSlot(directory.subarray(slot * SLOT_BYTES, (slot + 1) * SLOT_BYTES), slot));
    const images = slots.filter(slot => slot.kind === 'image');
    const result = { header, directoryEnd, slots, images, problems, imageBase: undefined, osos: undefined, hibernation: null };

    for (const slot of slots.filter(entry => entry.kind === 'unknown')) problems.push(`Directory slot ${slot.slot} holds an unknown entry`);
    const firstGap = slots.findIndex(slot => slot.kind !== 'image');
    if (firstGap >= 0 && slots.slice(firstGap).some(slot => slot.kind === 'image')) problems.push('The directory has an image after an empty or cleared slot');
    if (new Set(images.map(image => image.tag)).size !== images.length) problems.push('The directory names an image twice');
    const osos = images[0]?.tag === 'osos' ? images[0] : undefined;
    if (!osos) {
        problems.push('Directory slot 0 is not OSOS');
        return result;
    }
    if (osos.entryOffset !== 0) problems.push('OSOS has an appended entry point (a Rockbox bootloader?)');

    const candidates = [...new Set([sectorSize, ...BASES])];
    const imageBase = candidates.find(base => base + osos.devOffset + osos.length <= partition.length &&
        additive(partition.subarray(base + osos.devOffset, base + osos.devOffset + osos.length)) === osos.checksum);
    if (imageBase === undefined) {
        problems.push('The OSOS checksum does not reproduce at any known image base');
        return result;
    }
    result.imageBase = imageBase;
    for (const image of images) {
        image.contentStart = imageBase + image.devOffset;
        image.contentEnd = image.contentStart + image.length;
        if (image.contentEnd > partition.length) {
            problems.push(`${image.tag} runs past the end of partition 0`);
            image.checksumStatus = 'outside the partition';
        } else if (image.tag === 'aupd' || image.tag === 'hibe') {
            // aupd is encrypted and hibe is a RAM image; neither has a plain byte sum.
            image.checksumStatus = 'not checked';
        } else {
            image.checksumStatus = additive(partition.subarray(image.contentStart, image.contentEnd)) === image.checksum ? 'ok' : 'mismatch';
            if (image.checksumStatus === 'mismatch') problems.push(`${image.tag} checksum does not reproduce`);
        }
    }
    if (problems.length) return result;

    const physical = [...images].sort((a, b) => a.devOffset - b.devOffset);
    if (physical[0].devOffset < directoryEnd) problems.push('An image overlaps the firmware directory');
    for (let index = 1; index < physical.length; ++index) {
        if (physical[index - 1].contentEnd > physical[index].devOffset) {
            problems.push(`${physical[index - 1].tag} overlaps ${physical[index].tag}`);
        }
    }
    const ososSha256 = sha256(partition.subarray(osos.contentStart, osos.contentEnd));
    result.osos = {
        bytes: osos.length, sha256: ososSha256, identity: KNOWN_OSOS.get(ososSha256) ?? 'Unknown: not a baseline these tools accept',
        accepted: ososSha256 === PACKAGE_13,
    };
    const next = physical[physical.indexOf(osos) + 1];
    result.roomAfterOsos = { bytes: (next ? next.devOffset : partition.length) - osos.contentEnd, before: next?.tag ?? 'partition end' };

    const hibe = images.find(image => image.tag === 'hibe');
    const others = images.filter(image => image !== hibe);
    // Apple's layout ends with aupd, then the boot page and hibernation image; once rsrc has been
    // moved past them, aupd is still the anchor.
    const anchor = others.find(image => image.tag === 'aupd') ?? others.reduce((a, b) => (b.contentEnd > a.contentEnd ? b : a));
    const lastEnd = anchor.contentEnd;
    if (hibe) {
        // The boot page sits between the image before hibe and hibe itself.
        const ends = others.map(image => image.contentEnd).filter(end => end <= hibe.devOffset);
        const start = ends.length ? Math.max(...ends) : hibe.devOffset;
        result.hibernation = { source: 'directory entry', start, end: hibe.contentEnd, ramBytes: hibe.length - DUMP_HEADER };
    } else {
        const cleared = slots.some(slot => slot.kind === 'cleared');
        const page = partition.subarray(lastEnd, Math.min(partition.length, lastEnd + BOOT_PAGE));
        if (cleared || !isBlank(page)) {
            // As iPod5.5Firm: reserve for 64 MB of RAM if it fits, otherwise 32 MB, otherwise all of it.
            const ramBytes = lastEnd + BOOT_PAGE + 64 * MiB + DUMP_HEADER <= partition.length ? 64 * MiB : 32 * MiB;
            result.hibernation = {
                source: cleared ? 'cleared directory slot' : 'data after the last image',
                start: lastEnd, end: Math.min(partition.length, lastEnd + BOOT_PAGE + ramBytes + DUMP_HEADER), ramBytes,
            };
        }
    }
    if (result.hibernation) {
        const page = partition.subarray(result.hibernation.start, Math.min(partition.length, result.hibernation.start + BOOT_PAGE));
        result.hibernation.markers = MARKERS.filter(marker => page.includes(marker, 0, 'latin1'));
    }

    const occupied = [[0, directoryEnd], ...images.map(image => [image.devOffset, image.contentEnd])];
    if (result.hibernation) occupied.push([result.hibernation.start, result.hibernation.end]);
    result.occupied = occupied.sort((a, b) => a[0] - b[0]);
    result.freeRuns = freeRuns(partition, sectorSize, result.occupied);
    return result;
}

/** Whole-sector runs, all 0x00 or all 0xFF, that no image, directory or hibernation area claims. */
export function freeRuns(partition, sectorSize, occupied) {
    const runs = [];
    let start = -1;
    let claim = 0;
    const sectors = Math.floor(partition.length / sectorSize);
    for (let sector = 0; sector <= sectors; ++sector) {
        const at = sector * sectorSize;
        let free = sector < sectors;
        if (free) {
            while (claim < occupied.length && occupied[claim][1] <= at) ++claim;
            free = !occupied.slice(claim).some(([from, to]) => from < at + sectorSize && to > at) &&
                isBlank(partition.subarray(at, at + sectorSize));
        }
        if (free && start < 0) start = at;
        if (!free && start >= 0) {
            runs.push({ start, bytes: at - start });
            start = -1;
        }
    }
    return runs;
}

/** The parts of a layout worth printing, with offsets in hex. */
export function describeLayout(layout) {
    const image = entry => ({
        slot: entry.slot, tag: entry.tag, devOffset: hex(entry.devOffset), length: hex(entry.length),
        entryOffset: hex(entry.entryOffset), checksum: entry.checksumStatus,
        ...(entry.contentStart !== undefined ? { content: [hex(entry.contentStart), hex(entry.contentEnd)] } : {}),
    });
    return {
        layoutUnderstood: layout.problems.length === 0,
        problems: layout.problems,
        headerVersion: layout.header.version,
        directoryOffset: hex(layout.header.directoryOffset),
        imageBase: layout.imageBase === undefined ? null : hex(layout.imageBase),
        directory: layout.slots.map(slot => slot.kind === 'image' ? image(slot) : { slot: slot.slot, kind: slot.kind }),
        osos: layout.osos ?? null,
        roomAfterOsos: layout.roomAfterOsos ?? null,
        hibernation: layout.hibernation && {
            source: layout.hibernation.source, area: [hex(layout.hibernation.start), hex(layout.hibernation.end)],
            ramMiB: layout.hibernation.ramBytes / MiB, markers: layout.hibernation.markers,
        },
        largestFreeRuns: (layout.freeRuns ?? []).toSorted((a, b) => b.bytes - a.bytes || a.start - b.start).slice(0, 5)
            .map(run => ({ start: hex(run.start), bytes: run.bytes })),
    };
}
