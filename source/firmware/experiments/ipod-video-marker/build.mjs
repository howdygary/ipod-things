// SPDX-License-Identifier: GPL-3.0-only
// Guarded, local-only recipe following iPod5.5Firm's hash/expected-word pattern.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import * as fs from 'node:fs';
import * as path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';

const source = path.dirname(fileURLToPath(import.meta.url));
const repository = path.resolve(source, '..', '..', '..', '..');
export const recipe = Object.freeze({
    sha256: 'f7b7670bafd1d6ac45effa00b4d314550c030218a953468cfc6057d6d80e6ea7',
    bytes: 0x735a00,
    marker: 0x7358c0,
    markerWord: 0xaa55aa55,
    start: 0x7358d0,
    limit: 0x735a00,
    // The About version provider's call to Apple's version formatter, its only caller.
    site: 0x1e8a94,
    original: 0x9ee70,
});
export const fileRecipe = Object.freeze({
    ...recipe,
    // Exactly the observed package-25 zero-extension boundary, below the same 8 MiB region.
    limit: 0x736000,
    outputBytes: 0x736000,
    stateBytes: 4,
});

export function sha256(bytes) {
    return createHash('sha256').update(bytes).digest('hex');
}

/** ARM-state `bl to` placed at `from`. */
export function branchLink(from, to) {
    const offset = (to - from - 8) / 4;
    assert(from % 4 === 0 && Number.isInteger(offset) && offset >= -0x800000 && offset < 0x800000,
        'Call target out of range');
    return (0xeb000000 | (offset & 0xffffff)) >>> 0;
}

export function validateInput(input, spec = recipe) {
    assert.equal(input.length, spec.bytes, 'OSOS size mismatch');
    assert.equal(sha256(input), spec.sha256, 'OSOS SHA-256 mismatch');
    assert(spec.start % 4 === 0 && spec.start > spec.marker + 4 &&
        spec.start < spec.limit && spec.limit <= (spec.outputBytes ?? input.length) &&
        (spec.outputBytes ?? input.length) >= input.length &&
        (spec.outputBytes ?? input.length) <= 0x800000, 'Invalid payload bounds');
    assert(spec.site + 4 <= spec.start || spec.site >= spec.limit, 'Overlapping patch sites');
    assert.equal(input.readUInt32LE(spec.marker), spec.markerWord, 'End marker mismatch');
    assert.equal(input.readUInt32LE(spec.site), branchLink(spec.site, spec.original),
        'Call site mismatch');
    assert(input.subarray(spec.marker + 4, spec.limit).every(byte => byte === 0),
        'Expected image padding is not empty');
}

export function applyPayload(input, payload, spec = recipe) {
    validateInput(input, spec);
    assert(payload.length > 0 && payload.length <= spec.limit - spec.start,
        'Payload exceeds recipe bounds');
    if (spec.stateBytes) {
        assert(payload.length >= spec.stateBytes &&
            payload.subarray(-spec.stateBytes).every(byte => byte === 0),
            'Cache state must start at zero');
    }
    const output = Buffer.alloc(spec.outputBytes ?? input.length);
    input.copy(output);
    payload.copy(output, spec.start);
    output.writeUInt32LE(branchLink(spec.site, spec.start), spec.site);
    assert(output.subarray(0, spec.site).equals(input.subarray(0, spec.site)));
    assert(output.subarray(spec.site + 4, spec.start)
        .equals(input.subarray(spec.site + 4, spec.start)));
    assert(output.subarray(spec.start + payload.length, input.length)
        .equals(input.subarray(spec.start + payload.length)));
    assert(output.subarray(Math.max(input.length, spec.start + payload.length))
        .every(byte => byte === 0));
    return output;
}

function run(command, args) {
    const result = spawnSync(command, args, { encoding: 'utf8', windowsHide: true });
    if (result.error) throw result.error;
    if (result.status !== 0) {
        throw new Error(`${command} failed (${result.status}):\n${result.stderr}\n${result.stdout}`);
    }
    return result.stdout;
}

function normalFilePath(value) {
    assert(value && !/^\\\\[.?]\\/.test(value), 'Device and extended device paths are not accepted');
    return path.resolve(value);
}

function build() {
    const { values } = parseArgs({
        options: {
            input: { type: 'string' }, 'output-dir': { type: 'string' },
            variant: { type: 'string', default: 'marker' },
        },
    });
    assert(values.variant === 'marker' || values.variant === 'file', 'Unknown marker variant');
    const spec = values.variant === 'file' ? fileRecipe : recipe;
    const inputPath = normalFilePath(values.input);
    const outputPath = normalFilePath(values['output-dir']);
    assert(fs.statSync(inputPath).isFile(), 'Input must be a regular OSOS file');
    const input = fs.readFileSync(inputPath);
    validateInput(input, spec);

    // Resolve the existing parent too, so a repository junction cannot hide the output.
    const parent = fs.realpathSync(path.dirname(outputPath));
    const destination = path.join(parent, path.basename(outputPath));
    const relative = path.relative(fs.realpathSync(repository), destination);
    assert(relative.startsWith(`..${path.sep}`) || path.isAbsolute(relative),
        'Firmware output must be outside this Git worktree');
    fs.mkdirSync(destination); // A fresh directory is required; never overwrite a previous build.
    const out = name => path.join(destination, name);

    run('clang', [
        '--target=armv4t-none-eabi', '-mcpu=arm7tdmi', '-marm', '-mfloat-abi=soft',
        '-Oz', '-std=c11', '-ffreestanding', '-fno-builtin', '-fno-pic',
        '-fno-stack-protector', '-fno-unwind-tables', '-fno-asynchronous-unwind-tables',
        '-fstack-usage', '-Wall', '-Wextra', '-Werror',
        ...(values.variant === 'file' ? ['-ffunction-sections'] : []),
        '-c', path.join(source, values.variant === 'file' ? 'file-marker.c' : 'marker.c'),
        '-o', out('marker.o'),
    ]);
    const symbols = {
        version_format: spec.original,
        ...(values.variant === 'file' ? {
            fw_alloc: 0x25a974, fw_free: 0x25a8e4,
            file_open: 0x08f38c, file_read: 0x08f464, file_close: 0x08f184,
        } : {}),
    };
    fs.writeFileSync(out('marker.ld'), `
ENTRY(video_version_hook)
${Object.entries(symbols).map(([name, value]) => `${name} = 0x${value.toString(16)};`).join('\n')}
SECTIONS {
  . = 0x${spec.start.toString(16)};
  .payload : {
    *(.text.video_version_hook) *(.text*) *(.rodata*)
    ${spec.stateBytes ? '. = ALIGN(4);' : ''}
    __marker_state_start = .;
    KEEP(*(.marker_state))
    __marker_state_end = .;
  }
  .forbidden : { *(.data*) *(.bss*) *(COMMON) *(.got*) }
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) }
}
ASSERT(SIZEOF(.forbidden) == 0, "Mutable data is forbidden")
ASSERT(__marker_state_end - __marker_state_start == ${spec.stateBytes ?? 0}, "Unexpected cache state")
ASSERT(ADDR(.payload) + SIZEOF(.payload) <= 0x${spec.limit.toString(16)}, "Payload too large")
`, { flag: 'wx' });
    run('ld.lld', ['-m', 'armelf', '--no-undefined', '--fatal-warnings', '--emit-relocs',
        '-T', out('marker.ld'), out('marker.o'), '-o', out('marker.elf')]);
    const elf = fs.readFileSync(out('marker.elf'));
    assert.equal(elf.toString('hex', 0, 7), '7f454c46010101', 'Expected little-endian ELF32');
    assert.equal(elf.readUInt16LE(18), 40, 'Expected ARM ELF');
    assert.equal(elf.readUInt32LE(24), spec.start, 'Hook entry must start the payload');
    const attributes = run('llvm-readelf', ['-A', out('marker.elf')]);
    assert(/ARM v4T/.test(attributes), 'Expected ARMv4T attributes');
    fs.writeFileSync(out('elf-analysis.txt'), attributes +
        run('llvm-readelf', ['-h', '-S', '-s', '-r', out('marker.elf')]), { flag: 'wx' });
    fs.writeFileSync(out('disassembly.txt'),
        run('llvm-objdump', ['-d', '-r', out('marker.elf')]), { flag: 'wx' });
    run('llvm-objcopy', ['-O', 'binary', '--only-section=.payload',
        out('marker.elf'), out('marker.bin')]);
    const payload = fs.readFileSync(out('marker.bin'));
    const output = applyPayload(input, payload, spec);
    fs.writeFileSync(out('patched.osos.bin'), output, { flag: 'wx' });
    const report = {
        status: 'Offline candidate; not emulator- or hardware-validated',
        variant: values.variant,
        inputSha256: sha256(input),
        outputSha256: sha256(output),
        payloadSha256: sha256(payload),
        imageBytes: output.length,
        payloadBytes: payload.length,
        payloadBudget: spec.limit - spec.start,
        extraImageBytes: output.length - input.length,
        writableStateBytes: spec.stateBytes ?? 0,
        entry: `0x${spec.start.toString(16)}`,
        callSite: `0x${spec.site.toString(16)}`,
        originalCall: `0x${spec.original.toString(16)}`,
        compiler: run('clang', ['--version']).split(/\r?\n/)[0],
        stackUsage: fs.readFileSync(out('marker.su'), 'utf8').trim(),
    };
    fs.writeFileSync(out('build.json'), JSON.stringify(report, null, 2) + '\n', { flag: 'wx' });
    console.log(JSON.stringify(report, null, 2));
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
    try {
        build();
    } catch (error) {
        console.error(error.message);
        process.exitCode = 1;
    }
}
