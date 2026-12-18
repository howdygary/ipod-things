// SPDX-License-Identifier: GPL-3.0-only
// Puts a larger OSOS into a copy of a dump's head with the smallest change that fits, then reads
// every stage back:
//   in place   The new OSOS fits before rsrc.
//   move rsrc  rsrc is copied into free space in partition 0 and OSOS grows into its old place.
//              aupd, the hibernation area and the partition table stay as they are (iPod5.5Firm
//              does this on real 5.5G iPods). Two stages: after the first, the iPod still runs
//              Apple's firmware with rsrc in its new place; after the second, the new firmware.
//   shift      ../ipod-video-marker/virtual-disk.mjs: rsrc and aupd move up and partition 0 grows
//              into empty sectors before the music volume, which rewrites the partition table.
//              512-byte sectors and no hibernation area only.
import { memoryDisk, replaceOsos } from '../ipod-video-marker/virtual-disk.mjs';
import { check, hex, parseMbr, refuse, sha256 } from './disk-head.mjs';
import { PACKAGE_13, SLOT_BYTES, additive, isZero, readFirmwareLayout } from './firmware-layout.mjs';

// RetailOS refuses an image past 8 MB; iPod5.5Firm keeps a 32 KiB margin below that.
export const OSOS_LIMIT = 0x7f8000;
const alignUp = (value, unit) => Math.ceil(value / unit) * unit;

/** Partition 0 of a head (a dump or a planned copy), read through its own MBR. */
export function firmwareOf(head, sectorSize) {
    const mbr = parseMbr(head.subarray(0, 512));
    const start = mbr.firmware.startSector * sectorSize;
    const end = start + mbr.firmware.sectors * sectorSize;
    check(end <= head.length, 'Partition 0 runs past the end of the dump');
    const partition = head.subarray(start, end);
    return { mbr, start, end, partition, layout: readFirmwareLayout(partition, { sectorSize }) };
}

/** Regions of partition 0 that something claims, by name. */
export function claimedRegions(layout) {
    return [
        { tag: 'directory', from: 0, to: layout.directoryEnd },
        ...layout.images.map(image => ({ tag: image.tag, from: image.devOffset, to: image.contentEnd })),
        ...(layout.hibernation ? [{ tag: 'hibernation area', from: layout.hibernation.start, to: layout.hibernation.end }] : []),
    ];
}

const conflicts = (layout, from, to, allowed) => claimedRegions(layout)
    .filter(region => !allowed.includes(region.tag) && region.from < to && region.to > from).map(region => region.tag);

function writeOsos(partition, layout, osos, patched, sectorSize) {
    patched.copy(partition, osos.contentStart);
    partition.fill(0, osos.contentStart + patched.length, Math.max(osos.contentEnd, osos.contentStart + alignUp(patched.length, sectorSize)));
    const entry = layout.header.directoryOffset + osos.slot * SLOT_BYTES;
    partition.writeUInt32LE(patched.length, entry + 16);
    partition.writeUInt32LE(additive(patched), entry + 28);
}

function verifyStage(head, stage, before, { sectorSize, ososSha256, movable }) {
    const after = firmwareOf(stage, sectorSize);
    check(after.layout.problems.length === 0, `A planned stage does not read back: ${after.layout.problems.join('; ')}`);
    check(after.start === before.start && after.layout.imageBase === before.layout.imageBase, 'Partition 0 or its image base moved');
    check(after.layout.osos.sha256 === ososSha256, 'OSOS does not read back as planned');
    // Apple's image lookup (osos 0xc6100) fails unless offset and length are whole sectors.
    for (const image of after.layout.images) {
        const was = before.layout.images.find(entry => entry.tag === image.tag);
        if (was.devOffset === image.devOffset && was.length === image.length) continue;
        check(image.devOffset % sectorSize === 0 && image.length % sectorSize === 0,
            `${image.tag} would not start and end on ${sectorSize}-byte sector boundaries`);
    }
    for (const image of before.layout.images.filter(entry => entry.tag !== 'osos')) {
        const now = after.layout.images.find(entry => entry.tag === image.tag);
        check(now && now.length === image.length && now.slot === image.slot, `${image.tag} is missing or changed in the plan`);
        check(movable.includes(image.tag) || now.devOffset === image.devOffset, `${image.tag} would move`);
        check(before.partition.subarray(image.devOffset, image.contentEnd).equals(after.partition.subarray(now.devOffset, now.contentEnd)),
            `${image.tag}'s bytes would change`);
    }
    const hibernation = before.layout.hibernation;
    if (hibernation) {
        check(before.partition.subarray(hibernation.start, hibernation.end).equals(after.partition.subarray(hibernation.start, hibernation.end)),
            'The plan would write into the hibernation area');
    }
    const end = Math.max(before.end, after.end);
    check(stage.subarray(sectorSize, before.start).equals(head.subarray(sectorSize, before.start)) &&
        stage.subarray(end).equals(head.subarray(end)), 'The plan would write outside LBA 0 and partition 0');
    const mbr = Buffer.from(stage.subarray(0, sectorSize));
    mbr.writeUInt32LE(head.readUInt32LE(446 + 12), 446 + 12);
    check(mbr.equals(head.subarray(0, sectorSize)), 'The plan would change the partition table beyond the size of partition 0');
    return after;
}

/**
 * `head` is a dump from LBA 0 to the music volume; it is not modified. Returns the strategy and
 * one buffer per stage, each a whole head as it should be once that stage is written. With
 * `inPlaceOnly` (an upgrade from an installed build), only the in-place strategy is allowed.
 */
export function installOsos(head, patched, { sectorSize, baselineSha256 = PACKAGE_13, inPlaceOnly = false }) {
    const before = firmwareOf(head, sectorSize);
    const { layout } = before;
    check(layout.problems.length === 0, `The firmware partition is not understood: ${layout.problems.join('; ')}`);
    check(layout.osos.sha256 === baselineSha256, `The installed OSOS is not the accepted baseline (${layout.osos.identity})`);
    check(patched.length > 0 && patched.length <= OSOS_LIMIT, `The new OSOS is ${patched.length} bytes; the limit is ${hex(OSOS_LIMIT)}`);
    const osos = layout.images.find(image => image.tag === 'osos');
    const rsrc = layout.images.find(image => image.tag === 'rsrc');
    const partitionBytes = before.end - before.start;
    const ososEnd = osos.contentStart + alignUp(patched.length, sectorSize);
    const ososSha256 = sha256(patched);
    const finish = (strategy, stages, movable, details = {}) => {
        stages.forEach(stage => verifyStage(head, stage, before, {
            sectorSize, movable, ososSha256: stage === stages.at(-1) ? ososSha256 : layout.osos.sha256,
        }));
        return { strategy, stages, details };
    };

    if (ososEnd <= partitionBytes && conflicts(layout, osos.contentStart, ososEnd, ['osos']).length === 0) {
        const stage = Buffer.from(head);
        writeOsos(stage.subarray(before.start, before.end), layout, osos, patched, sectorSize);
        return finish('in place', [stage], []);
    }
    if (inPlaceOnly) {
        const blockers = conflicts(layout, osos.contentStart, ososEnd, ['osos']);
        refuse(`An upgrade must fit in place, and the new OSOS (${hex(patched.length)} bytes) would ` +
            (ososEnd > partitionBytes ? 'run past the end of partition 0' : `reach ${blockers.join(' and ')}`));
    }

    const blocking = conflicts(layout, osos.contentStart, ososEnd, ['osos', 'rsrc']);
    const need = alignUp(rsrc ? rsrc.contentEnd - rsrc.devOffset : 0, sectorSize);
    const destination = layout.freeRuns.find(run => run.bytes >= need && (run.start >= ososEnd || run.start + run.bytes <= osos.contentStart));
    if (rsrc && ososEnd <= partitionBytes && blocking.length === 0 && destination) {
        const intermediate = Buffer.from(head);
        const first = intermediate.subarray(before.start, before.end);
        first.set(before.partition.subarray(rsrc.devOffset, rsrc.contentEnd), destination.start);
        first.writeUInt32LE(destination.start, layout.header.directoryOffset + rsrc.slot * SLOT_BYTES + 12);
        const final = Buffer.from(intermediate);
        writeOsos(final.subarray(before.start, before.end), layout, osos, patched, sectorSize);
        return finish('move rsrc', [intermediate, final], ['rsrc'], { rsrcFrom: hex(rsrc.devOffset), rsrcTo: hex(destination.start) });
    }

    const reasons = [];
    if (sectorSize !== 512) reasons.push('shifting images is only implemented for 512-byte sectors');
    if (layout.hibernation) reasons.push(`partition 0 has a hibernation area (${layout.hibernation.source})`);
    if (!reasons.length) {
        // virtual-disk.mjs moves everything after OSOS up by `delta`; what that newly covers must be empty.
        const delta = alignUp(Math.max(0, osos.devOffset + layout.imageBase + alignUp(patched.length, 512) - rsrc.devOffset), 512);
        const lastEnd = Math.max(...layout.images.map(image => image.contentEnd));
        const tail = head.subarray(before.start + lastEnd, Math.min(head.length, before.start + lastEnd + delta));
        if (!isZero(tail)) reasons.push('the space after the last image is not empty');
    }
    if (!reasons.length) {
        const stage = Buffer.from(head);
        try {
            replaceOsos(memoryDisk(stage), patched, { expectedSha256: baselineSha256 });
        } catch (error) {
            refuse(`Not enough room for the new OSOS: ${error.message}`);
        }
        return finish('shift', [stage], ['rsrc', 'aupd'], { grownSectors: firmwareOf(stage, sectorSize).mbr.firmware.sectors - before.mbr.firmware.sectors });
    }
    refuse(`Not enough room for the new OSOS (${hex(patched.length)} bytes): ` +
        `no free run of ${hex(need)} bytes for rsrc in partition 0${blocking.length ? `, ${blocking.join(' and ')} in the way` : ''}, and ${reasons.join('; ')}`);
}
