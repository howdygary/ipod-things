// SPDX-License-Identifier: GPL-3.0-only
// Opt-in local emulator image. Does not change the GaryOS recipe or enable FLAC indexing.
import assert from 'node:assert/strict';
import * as fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';
import {parseArgs} from 'node:util';
import {spawnSync} from 'node:child_process';
import {recipe, applyPayload, validateInput, sha256} from '../ipod-video-sync/build.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, '../../../..');
export const sourceRecipe = Object.freeze({...recipe, sites: Object.freeze([
    Object.freeze({at: 0x1287c8, kind: 'b', word: 0xe92d41f0, hook: 'flac_source_factory'}),
    Object.freeze({at: 0xdc8b0, kind: 'b', word: 0xe92d40fe, hook: 'flac_source_classify'}),
])});

export function buildSourceProbe(inputPath, outputPath, toolchain) {
    assert(fs.statSync(inputPath).isFile(), 'Input must be a regular firmware file');
    const input = fs.readFileSync(inputPath);
    validateInput(input, sourceRecipe);
    const parent = fs.realpathSync(path.dirname(path.resolve(outputPath)));
    const destination = path.join(parent, path.basename(outputPath));
    const relative = path.relative(fs.realpathSync(root), destination);
    assert(relative.startsWith(`..${path.sep}`) || path.isAbsolute(relative), 'Output must be outside Git');
    fs.mkdirSync(destination);
    const out = name => path.join(destination, name);
    const run = (name, args) => {
        const r = spawnSync(path.join(toolchain, name), args, {encoding: 'utf8', maxBuffer: 8 << 20});
        assert.equal(r.status, 0, `${name}: ${r.error?.message || ''}\n${r.stderr}\n${r.stdout}`);
        return r.stdout;
    };
    const flags = ['--target=armv4t-none-eabi', '-mcpu=arm7tdmi', '-marm', '-mfloat-abi=soft',
        '-ffreestanding', '-fno-builtin', '-fno-pic', '-fno-stack-protector', '-fno-unwind-tables',
        '-fno-asynchronous-unwind-tables', '-ffunction-sections', '-fdata-sections', '-fstack-usage',
        '-O2', '-Wall', '-Wextra', '-Werror'];
    const sources = ['source-probe.c', 'source-probe.S', 'vflac.c', 'runtime.c',
        '../../extensions/flac/rbflac.c', '../../extensions/flac/rbflac_arm.S', '../ipod-video-sync/rt.c'];
    const objects = sources.map((source, k) => {
        const object = out(`${k}.o`);
        run('clang', [...flags, '-c', path.resolve(here, source), '-o', object]);
        return object;
    });
    const stack = fs.readdirSync(destination).filter(name => name.endsWith('.su'))
        .flatMap(name => fs.readFileSync(out(name), 'utf8').trim().split('\n'));
    assert(stack.length > 0, 'No stack-usage records');
    for (const line of stack) {
        assert(!line.includes('dynamic') && Number(line.split('\t')[1]) <= 4096,
            `Unbounded or excessive function stack: ${line}`);
    }
    fs.writeFileSync(out('source.ld'), `ENTRY(flac_source_factory)
fw_malloc = 0x7a794;
fw_free = 0x7a7b0;
SECTIONS {
  . = 0x${recipe.base.toString(16)};
  .payload : {
    KEEP(*(.text.flac_source_factory)) KEEP(*(.text.flac_source_classify))
    *(.text*) *(.rodata*) *(.data*)
    . = ALIGN(8);
    *(.bss*) *(COMMON)
    . = ALIGN(16);
  } =0x00000000
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) *(.ARM.attributes) }
}
ASSERT(. <= 0x${recipe.limit.toString(16)}, "Source experiment exceeds payload bounds")
`);
    run('ld.lld', ['-m', 'armelf', '--no-undefined', '--fatal-warnings', '--gc-sections',
        '-T', out('source.ld'), ...objects, '-o', out('source.elf')]);
    const symbols = {};
    for (const line of run('llvm-nm', ['--defined-only', out('source.elf')]).split('\n')) {
        const [value, , name] = line.trim().split(/\s+/);
        if (name) symbols[name] = parseInt(value, 16);
    }
    run('llvm-objcopy', ['-O', 'binary', '--only-section=.payload', out('source.elf'), out('source.bin')]);
    const payload = fs.readFileSync(out('source.bin'));
    const image = applyPayload(input, payload, symbols, sourceRecipe);
    fs.writeFileSync(out('emulator-source.osos.bin'), image, {flag: 'wx'});
    const dependencies = [...sources, 'vflac.h', '../../extensions/flac/rbflac.h',
        '../ipod-video-sync/fw13.h', 'source-probe.mjs', '../ipod-video-sync/build.mjs'];
    const report = {warning: 'EMULATOR EXPERIMENT ONLY; NOT APPROVED FOR INSTALLATION',
        sha256: sha256(image), payloadBytes: payload.length, symbols,
        toolchain: run('clang', ['--version']).trim(),
        sources: Object.fromEntries(dependencies.map(s =>
            [s, sha256(fs.readFileSync(path.resolve(here, s)))]))};
    fs.writeFileSync(out('source-report.json'), JSON.stringify(report, null, 2) + '\n', {flag: 'wx'});
    return report;
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) {
    const {values} = parseArgs({options: {input: {type: 'string'}, 'output-dir': {type: 'string'}}});
    assert(values.input && values['output-dir'] && process.env.VFLAC_TOOLCHAIN,
        'Use --input STOCK_OSOS --output-dir NEW_OUTSIDE_DIRECTORY and VFLAC_TOOLCHAIN');
    console.log(JSON.stringify(buildSourceProbe(values.input, values['output-dir'],
        process.env.VFLAC_TOOLCHAIN), null, 2));
}
