// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import * as fs from 'node:fs';
import * as os from 'node:os';
import * as path from 'node:path';
import test from 'node:test';
import { MAX_HEAD_BYTES, checkWindowsDisk, fileSource, memorySource, repository, sha256 } from './disk-head.mjs';
import { dumpHead } from './dump-head.mjs';
import { syntheticDrive, syntheticMacDrive } from './fixtures.mjs';

const scratch = () => fs.mkdtempSync(path.join(os.tmpdir(), 'ipod-hw-'));

test('512-byte drive: two matching reads, one verified dump and a record, never overwritten', () => {
    const fixture = syntheticDrive();
    const dir = scratch();
    const image = path.join(dir, 'device.img');
    fs.writeFileSync(image, fixture.drive);
    const source = fileSource(image, 512);
    try {
        const { output, record } = dumpHead(source, path.join(dir, 'backup', 'head.img'), { sourceInfo: { kind: 'file' } });
        const head = fixture.drive.subarray(0, fixture.dataStart);
        assert(fs.readFileSync(output).equals(head));
        assert.equal(record.head.sha256, sha256(head));
        assert.equal(record.head.reads, 2);
        assert.equal(record.head.lba0Sha256, sha256(fixture.drive.subarray(0, 512)));
        assert.equal(record.sectorSize, 512);
        assert.equal(record.firmwarePartition.startByte, 63 * 512);
        assert.equal(record.dataPartition.bytesPerSector, 512);
        assert.deepEqual(fs.readdirSync(path.dirname(output)).sort(), ['head.img', 'head.img.json']);
        assert.throws(() => dumpHead(source, output), /already exists/);
    } finally {
        source.close();
    }
});

test('2048-byte drive: partition units follow the sector size and every read is whole sectors', () => {
    const fixture = syntheticDrive({ sectorSize: 2048 });
    const source = memorySource(fixture.drive, 2048);
    const reads = [];
    const read = source.read;
    source.read = (position, length) => {
        reads.push([position, length]);
        return read(position, length);
    };
    const { output, record } = dumpHead(source, path.join(scratch(), 'head.img'));
    assert(fs.readFileSync(output).equals(fixture.drive.subarray(0, fixture.dataStart)));
    assert.equal(record.firmwarePartition.startByte, 63 * 2048);
    assert.equal(record.dataPartition.bytesPerSector, 2048);
    assert(reads.every(([position, length]) => position % 2048 === 0 && length % 2048 === 0));
});

test('refuses a sector size the layout does not prove, and unsupported sizes', () => {
    const out = () => path.join(scratch(), 'head.img');
    const small = syntheticDrive();
    const large = syntheticDrive({ sectorSize: 2048 });
    assert.throws(() => dumpHead(memorySource(large.drive, 512), out()), /firmware header/);
    assert.throws(() => dumpHead(memorySource(small.drive, 2048), out()), /past the end of the disk/);
    assert.throws(() => dumpHead(memorySource(small.drive, 4096), out()), /4096-byte sectors are not supported/);
    const odd = syntheticDrive();
    odd.drive.writeUInt16LE(2048, odd.dataStart + 11);
    assert.throws(() => dumpHead(memorySource(odd.drive, 512), out()), /FAT32 says 2048-byte sectors but the disk reports 512/);
});

test('refuses invalid APM, GPT and other partition tables it does not recognize, without writing', () => {
    const cases = [
        [(drive) => drive.write('ER', 0, 'latin1'), /APM block size/],
        [(drive) => drive.writeUInt16LE(0, 510), /No MBR signature/],
        [(drive) => { drive[446 + 4] = 0xee; }, /GPT/],
        [(drive) => { drive[446 + 4] = 0x0b; }, /not an Apple firmware partition/],
        [(drive) => { drive[462 + 4] = 0x07; }, /exFAT or NTFS/],
        [(drive) => { drive[478 + 4] = 0x0b; drive.writeUInt32LE(9, 478 + 12); }, /Unexpected partitions/],
        [(drive, fixture) => drive.fill(0, fixture.firmwareStart, fixture.firmwareStart + 16), /firmware header/],
        [(drive, fixture) => drive.writeUInt16LE(2, fixture.firmwareStart + 0x10a), /format version 2/],
        [(drive) => drive.writeUInt32LE(0x10000, 462 + 12), /past the end of the disk/],
        [(drive, fixture) => drive.write('NTFS    ', fixture.dataStart + 82, 'latin1'), /not FAT32/],
    ];
    for (const [mutate, message] of cases) {
        const fixture = syntheticDrive();
        mutate(fixture.drive, fixture);
        const dir = scratch();
        assert.throws(() => dumpHead(memorySource(fixture.drive, 512), path.join(dir, 'head.img')), message);
        assert.deepEqual(fs.readdirSync(dir), []);
    }
});

test('APM/HFS-family drives: bounded, aligned double-read backups without names or music data', () => {
    for (const sectorSize of [512, 2048]) for (const fsType of ['HFS', 'HFS+', 'HFSX']) {
        const fixture = syntheticMacDrive({ sectorSize, fsType });
        const source = memorySource(fixture.drive, sectorSize);
        const read = source.read;
        source.read = (position, length) => {
            assert.equal(position % sectorSize, 0);
            assert.equal(length % sectorSize, 0);
            assert(position + length <= fixture.dataStart + Math.max(2048, sectorSize),
                'Only the volume-header probe may extend into the data partition');
            return read(position, length);
        };
        const { output, record } = dumpHead(source, path.join(scratch(), 'head.img'));
        assert(fs.readFileSync(output).equals(fixture.drive.subarray(0, fixture.dataStart)));
        assert.equal(record.head.reads, 2);
        assert.equal(record.partitionMap.scheme, 'APM');
        assert.equal(record.partitionMap.blockSize, sectorSize);
        assert.equal(record.dataPartition.fsType, fsType);
        assert.equal(record.partitions[1].type, 'Apple_MDFW');
        assert(!JSON.stringify(record).includes('Private volume name'));
    }
});

test('APM malformed, ambiguous or unsupported layouts are refused before any backup is created', () => {
    const cases = [
        [f => f.drive.writeUInt16BE(4096, 2), /APM block size/],
        [f => f.drive.writeUInt32BE(0xffffffff, 4), /driver descriptor/],
        [f => f.drive.write('XX', 512, 'latin1'), /signature at block 1/],
        [f => f.drive.writeUInt32BE(65, 512 + 4), /entry count/],
        [f => f.drive.writeUInt32BE(2, 1024 + 4), /different map count/],
        [f => f.drive.write('Private_unknown_type', 1536 + 48, 'latin1'), /Unsupported APM partition type/],
        [f => f.drive.writeUInt32BE(0, 1024 + 12), /empty or runs past/],
        [f => f.drive.writeUInt32BE(0xffffffff, 1536 + 12), /past the end/],
        [f => f.drive.writeUInt32BE(2, 512 + 12), /does not contain its entries/],
        [f => f.drive.writeUInt32BE(1, 1024 + 8), /overlap/],
        [f => { f.drive.fill(0, 1536 + 48, 1536 + 80); f.drive.write('Apple_MDFW', 1536 + 48); }, /exactly one/],
        [f => f.drive.fill(0, f.firmwareStart, f.firmwareStart + 16), /firmware header/],
        [f => f.drive.write('??', f.dataStart + 1024), /no HFS/],
        [f => f.drive.writeUInt16BE(3, f.dataStart + 1026), /volume version/],
        [f => f.drive.writeUInt32BE(513, f.dataStart + 1024 + 40), /allocation blocks/],
        [f => f.drive.writeUInt32BE(0xffffffff, f.dataStart + 1024 + 44), /allocation blocks/],
    ];
    for (const [mutate, message] of cases) {
        const fixture = syntheticMacDrive();
        mutate(fixture);
        const dir = scratch();
        assert.throws(() => dumpHead(memorySource(fixture.drive, 512), path.join(dir, 'head.img')), message);
        assert.deepEqual(fs.readdirSync(dir), []);
    }
    const wrapped = syntheticMacDrive({ fsType: 'HFS' });
    wrapped.drive.write('H+', wrapped.dataStart + 1024 + 124);
    assert.throws(() => dumpHead(memorySource(wrapped.drive, 512), path.join(scratch(), 'head.img')), /Wrapped HFS/);
});

test('APM metadata changed before the two matching passes is still detected', () => {
    const fixture = syntheticMacDrive();
    const source = memorySource(fixture.drive, 512);
    const read = source.read;
    source.read = (position, length) => {
        if (position === 0 && length === fixture.dataStart) fixture.drive.writeUInt32BE(61, 512 + 12);
        return read(position, length);
    };
    const dir = scratch();
    assert.throws(() => dumpHead(source, path.join(dir, 'head.img')), /partition map changed/);
    assert.deepEqual(fs.readdirSync(dir), []);
});

test('APM dump limits and changed HFS geometry keep no output', () => {
    const huge = syntheticMacDrive();
    huge.drive.writeUInt32BE(MAX_HEAD_BYTES * 2 / 512, 4);
    huge.drive.writeUInt32BE(MAX_HEAD_BYTES / 512 + 1, 3 * 512 + 8);
    assert.throws(() => dumpHead(memorySource(huge.drive, 512, { size: MAX_HEAD_BYTES * 2 }),
        path.join(scratch(), 'head.img')), /reads at most 256 MiB/);
    const fixture = syntheticMacDrive();
    const source = memorySource(fixture.drive, 512);
    const read = source.read;
    let passes = 0;
    source.read = (position, length) => {
        if (position === 0 && length === fixture.dataStart && ++passes === 2) {
            fixture.drive.writeUInt32BE(32, fixture.dataStart + 1024 + 44);
        }
        return read(position, length);
    };
    const dir = scratch();
    assert.throws(() => dumpHead(source, path.join(dir, 'head.img')), /layout or volume header changed/);
    assert.deepEqual(fs.readdirSync(dir), []);
});

test('refuses a head above the size limit before reading it', () => {
    const mbr = Buffer.from(syntheticDrive().drive.subarray(0, 512));
    mbr.writeUInt32LE(MAX_HEAD_BYTES / 512 + 1, 462 + 8);
    const source = memorySource(mbr, 512, { size: MAX_HEAD_BYTES * 2 });
    const read = source.read;
    source.read = (position, length) => {
        assert.equal(position, 0, 'Only sector 0 may be read');
        return read(position, length);
    };
    assert.throws(() => dumpHead(source, path.join(scratch(), 'head.img')), /reads at most 256 MiB/);
});

test('reads that differ keep nothing', () => {
    const fixture = syntheticDrive();
    const source = memorySource(fixture.drive, 512);
    const read = source.read;
    let passes = 0;
    source.read = (position, length) => {
        const bytes = read(position, length);
        if (position === 0 && length === fixture.dataStart && ++passes === 2) bytes[0x5000] ^= 1;
        return bytes;
    };
    const dir = scratch();
    assert.throws(() => dumpHead(source, path.join(dir, 'head.img')), /two reads differ/);
    assert.equal(passes, 2);
    assert.deepEqual(fs.readdirSync(dir), []);
});

test('refuses outputs inside the worktree, on the iPod, on a device or already present', () => {
    const source = memorySource(syntheticDrive().drive, 512);
    assert.throws(() => dumpHead(source, path.join(repository, 'new-folder', 'head.img')), /outside the Git worktree/);
    assert(!fs.existsSync(path.join(repository, 'new-folder')));
    assert.throws(() => dumpHead(source, '\\\\.\\PhysicalDrive1'), /not a device/);
    const dir = scratch();
    fs.writeFileSync(path.join(dir, 'a.img.json'), '{}');
    assert.throws(() => dumpHead(source, path.join(dir, 'a.img')), /a\.img\.json already exists/);
    fs.writeFileSync(path.join(dir, 'b.img.partial'), '');
    assert.throws(() => dumpHead(source, path.join(dir, 'b.img')), /b\.img\.partial already exists/);
    if (process.platform === 'win32') {
        const letter = path.parse(dir).root[0];
        assert.throws(() => dumpHead(source, path.join(dir, 'c.img'), { forbiddenDriveLetters: [letter] }), /is the iPod itself/);
    }
    assert.deepEqual(fs.readdirSync(dir).sort(), ['a.img.json', 'b.img.partial']);
});

test('Windows: exactly one USB iPod with an MBR and a supported sector size', () => {
    const ipod = {
        Number: 3, FriendlyName: 'Apple iPod', Model: 'iPod', BusType: 'USB', PartitionStyle: 'MBR',
        LogicalSectorSize: 2048, PhysicalSectorSize: 2048, Size: 128e9,
    };
    const system = { Number: 0, FriendlyName: 'Example SSD', Model: 'Example SSD', BusType: 'NVMe', PartitionStyle: 'GPT', LogicalSectorSize: 512, Size: 1e12 };
    const disk = checkWindowsDisk([system, ipod], 3);
    assert.equal(disk.path, '\\\\.\\PhysicalDrive3');
    assert.equal(disk.sectorSize, 2048);
    assert.equal(disk.size, 128e9);
    assert.throws(() => checkWindowsDisk([system, ipod], 5), /no disk 5/);
    assert.throws(() => checkWindowsDisk([system, ipod], 0), /does not identify as an Apple iPod/);
    assert.throws(() => checkWindowsDisk([{ ...ipod, BusType: 'SATA' }], 3), /not USB/);
    assert.throws(() => checkWindowsDisk([ipod, { ...ipod, Number: 4 }], 3), /More than one/);
    assert.throws(() => checkWindowsDisk([{ ...ipod, PartitionStyle: 'RAW' }], 3), /Mac-formatted iPods show as RAW/);
    assert.equal(checkWindowsDisk([{ ...ipod, PartitionStyle: 'RAW' }], 3, { allowMac: true }).partitionStyle, 'RAW');
    assert.throws(() => checkWindowsDisk([{ ...ipod, PartitionStyle: 'GPT' }], 3, { allowMac: true }), /uses GPT/);
    assert.throws(() => checkWindowsDisk([{ ...ipod, PartitionStyle: 'GPT' }], 3), /uses GPT/);
    assert.throws(() => checkWindowsDisk([{ ...ipod, LogicalSectorSize: 4096 }], 3), /4096-byte sectors/);
});
