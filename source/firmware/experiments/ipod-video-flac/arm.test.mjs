// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import {test} from 'node:test';
import {mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {spawnSync} from 'node:child_process';
import {fixture, wav} from './fixtures.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const toolchain = process.env.VFLAC_TOOLCHAIN;
const trace = process.env.VFLAC_TRACE;
const run = (command, args, options = {}) => {
    const r = spawnSync(command, args, {encoding: 'utf8', timeout: 120000, maxBuffer: 8 << 20, ...options});
    assert.equal(r.status, 0, `${command}: ${r.error?.message || ''}\n${r.stderr}\n${r.stdout}`);
    return r.stdout;
};

test('freestanding ARM7 decoder linkage and optional emulator sample conformance', {
    skip: !toolchain ? 'set VFLAC_TOOLCHAIN to LLVM bin directory; VFLAC_TRACE also enables execution' : false,
}, async t => {
    const temp = mkdtempSync(path.join(tmpdir(), 'video-flac-arm-'));
    try {
        const tool = name => path.join(toolchain, name);
        const common = ['--target=armv4t-none-eabi', '-mcpu=arm7tdmi', '-marm', '-mfloat-abi=soft',
            '-ffreestanding', '-fno-builtin', '-fno-pic', '-fno-stack-protector', '-fno-unwind-tables',
            '-fno-asynchronous-unwind-tables', '-ffunction-sections', '-fdata-sections', '-fstack-usage',
            '-O2', '-g', '-Wall', '-Wextra', '-Werror'];
        const sources = ['arm-start.S', 'arm-probe.c', 'vflac.c', 'runtime.c',
            '../../extensions/flac/rbflac.c', '../../extensions/flac/rbflac_arm.S', '../ipod-video-sync/rt.c'];
        const objects = sources.map((source, k) => {
            const object = path.join(temp, `${k}.o`);
            run(tool('clang'), [...common, '-c', path.join(here, source), '-o', object]);
            return object;
        });
        const linker = path.join(temp, 'probe.ld');
        writeFileSync(linker, `ENTRY(_start)
SECTIONS {
  . = 0x10000000;
  .text : { KEEP(*(.text.start)) *(.text*) }
  .rodata : { *(.rodata*) }
  .data : { *(.data*) }
  .bss (NOLOAD) : { *(.bss*) *(COMMON) }
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) }
}
ASSERT(. < 0x10100000, "Probe must fit below 1 MiB")
`);
        const stack = readdirSync(temp).filter(f => f.endsWith('.su'))
            .flatMap(f => readFileSync(path.join(temp, f), 'utf8').trim().split('\n'));
        assert(stack.length > 0);
        for (const line of stack) {
            assert(!line.includes('dynamic'), line);
            assert(Number(line.split('\t')[1]) <= 4096, line);
        }
        const fixtures = [
            ['verbatim/refill', fixture()],
            ['fixed/Rice', fixture({blocks: [4608, 4608, 31], mode: 'fixed'})],
            ['narrow LPC/ARM assembly', fixture({blocks: [4608, 4608, 31], mode: 'lpc'})],
            ['wide LPC/ARM assembly', fixture({blocks: [4608, 4608, 31], mode: 'wide-lpc'})],
            ['mid-side/wasted/variable', fixture({assignment: 10, wasted: 2, variable: true})],
        ];
        if (process.platform === 'darwin') {
            const input = path.join(temp, 'reference.wav'), output = path.join(temp, 'native.flac');
            const pcm = Buffer.alloc(12000 * 4);
            for (let k = 0; k < 12000; k++) {
                pcm.writeInt16LE(Math.round(Math.sin(k * 0.062) * 20000), k * 4);
                pcm.writeInt16LE(Math.round(Math.sin(k * 0.081) * 17000), k * 4 + 2);
            }
            writeFileSync(input, wav(pcm));
            run('/usr/bin/afconvert', ['-f', 'flac', '-d', 'flac', input, output]);
            fixtures.push(['independent native encoder', {flac: readFileSync(output), pcm}]);
        }
        for (const [label, f] of fixtures) {
            await t.test(label, () => {
                writeFileSync(path.join(temp, 'input.flac'), f.flac);
                writeFileSync(path.join(temp, 'expected.pcm'), f.pcm);
                const assembly = path.join(temp, 'fixture.S'), object = path.join(temp, 'fixture.o');
                writeFileSync(assembly, `.section .rodata.fixture, "a", %progbits
.balign 4
.global fixture_flac_bytes, fixture_pcm_frames, fixture_flac, fixture_pcm
fixture_flac_bytes: .word ${f.flac.length}
fixture_pcm_frames: .word ${f.pcm.length / 4}
fixture_flac: .incbin "input.flac"
fixture_pcm: .incbin "expected.pcm"
`);
                run(tool('clang'), [...common, '-c', assembly, '-o', object], {cwd: temp});
                const elf = path.join(temp, 'probe.elf'), binary = path.join(temp, 'probe.bin');
                run(tool('ld.lld'), ['-m', 'armelf', '--no-undefined', '--fatal-warnings', '--gc-sections',
                    '-T', linker, ...objects, object, '-o', elf]);
                assert.equal(run(tool('llvm-nm'), ['--undefined-only', elf]).trim(), '');
                const attributes = run(tool('llvm-readelf'), ['-A', elf]);
                assert.match(attributes, /(?:ARM v4T|v4T)/);
                const symbols = run(tool('llvm-nm'), ['--defined-only', elf]);
                const done = /^([0-9a-f]+) T vflac_probe_done$/m.exec(symbols)?.[1];
                assert(done, 'missing completion sentinel');
                run(tool('llvm-objcopy'), ['-O', 'binary', elf, binary]);
                if (!trace) {
                    t.diagnostic(`${label}: ARM7 linked only; VFLAC_TRACE not supplied, no target execution`);
                    return;
                }
                const log = run(trace, ['150000000', `--osos=${binary}`, '--boot-osos', '--no-second-core',
                    `--stop-at=0x${done}`, '--dump-words=0x11f00000:20']);
                const words = [...log.matchAll(/^word ([0-9a-f]+) ([0-9a-f]+)$/gm)]
                    .map(m => parseInt(m[2], 16));
                assert.deepEqual(words.slice(0, 4), [0x56464c41, 0, 0, f.pcm.length / 4], log);
                assert(words[4] < 72 * 1024, log);
                assert.match(log, /LAB-RUN-COMPLETE/);
                t.diagnostic(`${label}: ARM execution passed, state=${words[4]} bytes`);
            });
        }
    } finally {
        rmSync(temp, {recursive: true, force: true});
    }
});
