// SPDX-License-Identifier: GPL-3.0-only
// Guarded, local-only recipe for the iPod Video music folder sync (package-13 OSOS only). It
// builds the payload (the music sync, album art and photos), appends it after Apple's image in the
// extended area iPod5.5Firm uses (0x736800 up to 0x7F8000) and changes six checked words of
// Apple's code. Output goes only to a fresh folder outside this worktree; Apple bytes never enter Git.
//   node build.mjs --input package-13.osos.bin --output-dir OUT [--ui none|all|split,coverflow,games] [--flac]
// --ui adds GaryOS's UI features (../ipod-video-ui: the iPod classic's split main menu and Cover Flow;
// ../ipod-video-games: 2048 in Extras > Games) to the same payload, with their own checked words and
// resource entries; none (the default) is the sync alone. --flac (opt-in, off by default) adds native
// FLAC playback and indexing (../ipod-video-flac): two more checked words and the bridge and decoder,
// linked into the same payload. Every option links one payload; no built image is ever overlaid.
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import * as fs from 'node:fs';
import * as path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { parseArgs } from 'node:util';
import { parseFeatures, uiModule, uiSourceNames, folder as uiFolder } from '../ipod-video-ui/recipe.mjs';
import { flacSites, flacSources, flacDependencies } from '../ipod-video-flac/recipe.mjs';

const source = path.dirname(fileURLToPath(import.meta.url));
const repository = path.resolve(source, '..', '..', '..', '..');

/**
 * foldersync's libsync and JPEG decoder, as tested on hardware: a pinned copy in ./foldersync, so a
 * newer foldersync elsewhere in the repository can never change this build. Updating the copy is
 * deliberate: replace the files, regenerate SHA256SUMS, and record the new build's hash.
 */
export function checkVendored(folder = path.join(source, 'foldersync')) {
    const listed = fs.readFileSync(path.join(folder, 'SHA256SUMS'), 'utf8').trim().split(/\r?\n/)
        .map(line => /^([0-9a-f]{64}) {2}(\S+)$/.exec(line))
        .map(match => (assert(match, 'Malformed foldersync/SHA256SUMS'), { sha256: match[1], name: match[2] }));
    const present = fs.readdirSync(folder).filter(name => /\.[ch]$/.test(name)).sort();
    assert.deepEqual(present, listed.map(entry => entry.name).sort(), 'foldersync/ holds files SHA256SUMS does not list, or misses some');
    for (const { name, sha256: expected } of listed) {
        assert.equal(sha256(fs.readFileSync(path.join(folder, name))), expected, `foldersync/${name} differs from its pinned hash`);
    }
    return listed;
}

/** SHA-256 of every source that can reach the firmware: this folder's C files and headers and the pinned copy. */
export function sourceManifest(folder = source) {
    const names = [
        ...fs.readdirSync(folder).filter(name => /\.[ch]$/.test(name) && !/\.test\.c$/.test(name)),
        ...fs.readdirSync(path.join(folder, 'foldersync')).filter(name => /\.[ch]$/.test(name)).map(name => `foldersync/${name}`),
    ].sort();
    return Object.fromEntries(names.map(name => [name, sha256(fs.readFileSync(path.join(folder, name)))]));
}

export const recipe = Object.freeze({
    sha256: 'f7b7670bafd1d6ac45effa00b4d314550c030218a953468cfc6057d6d80e6ea7',
    bytes: 0x735a00,
    codeEnd: 0x7358c0,          // Apple's code ends at the 55 AA 55 AA marker
    base: 0x736800,             // the extended area: after Apple's rsrc start, 16-byte aligned
    limit: 0x7f8000,            // RetailOS refuses an image past 8 MB; keep iPod5.5Firm's margin
    round: 0x800,
    sites: Object.freeze([
        // the loader's call of the iTunesDB parse, boot and after USB (0xb4a64)
        Object.freeze({ at: 0x0b4bd4, kind: 'bl', original: 0x0af930, hook: 'vs_parse_hook' }),
        // the track parser's call of the location setter, its only caller
        Object.freeze({ at: 0x117aa0, kind: 'bl', original: 0x119fbc, hook: 'vs_loc_db_hook' }),
        // the first word of the path builder (push {r4, r5, r6, lr}), replaced as a whole
        Object.freeze({ at: 0x0b78b8, kind: 'b', word: 0xe92d4070, hook: 'vs_loc_path_hook' }),
        // the first word of the FAT path resolver (push {r4, r5, r6, r7, lr}); the hook runs it
        // itself before going on at 0x27a2b4 (vs_resolve_orig)
        Object.freeze({ at: 0x27a2b0, kind: 'b', word: 0xe92d40f0, hook: 'vs_resolve_hook' }),
        // the library reload after disk mode (blne 0xb4a64): noted, then the loader
        Object.freeze({ at: 0x1ed2d0, kind: 'bl', cond: 1, original: 0x0b4a64, hook: 'vs_usb_hook' }),
        // the About screen's call of the version formatter, its only caller: "1.3 GaryOS"
        Object.freeze({ at: 0x1e8a94, kind: 'bl', original: 0x09ee70, hook: 'vs_version_hook' }),
    ]),
});

// Firmware entry points (fw13.h), as image offsets.
export const fw13 = Object.freeze({
    fw_malloc: 0x07a794, fw_free: 0x07a7b0, fw_heap_free: 0x0c7444,
    fw_file_open: 0x08f38c, fw_file_open_rw: 0x08f3f8, fw_file_read: 0x08f464,
    fw_file_write: 0x08f6f4, fw_file_seek: 0x08f5c4, fw_file_close: 0x08f184,
    fw_file_delete: 0x0a4770, fw_file_create: 0x0a449c, fw_ref_close: 0x0a4400,
    fw_vol_lock: 0x1fa76c, fw_vol_get: 0x19f784, fw_vol_unlock: 0x1fa798,
    fw_vol_fatpath: 0x1c3fd0, fw_str_init: 0x2263f8, fw_str_destroy: 0x226470,
    fw_str_utf8: 0x256610, fw_find_first: 0x27af50, fw_find_next: 0x27b07c,
    fw_find_close: 0x27a99c, fw_parse_music_db: 0x0af930, fw_track_set_location: 0x119fbc,
    fw_fat_vol: 0x2793ac, fw_fat_lock: 0x2772a8, fw_fat_unlock: 0x2772e0, fw_fat_iter: 0x27acd0,
    fw_fat_fill: 0x27d638, fw_fat_cluster: 0x27a050, fw_fat_unref: 0x27a634,
    fw_fat_entry_new: 0x278db4, fw_fat_release: 0x27a6a0, fw_fat_open_dir: 0x27ad9c,
    fw_fat_drive: 0x27c444, fw_fat_root: 0x27aea8, fw_fat_component: 0x27c3b4,
    fw_fat_is_dot: 0x27b744, fw_fat_is_dotdot: 0x27b798, fw_fat_resolve_rest: 0x27a2b4,
    fw_load_music_db: 0x0b4a64, fw_disp_bind: 0x164878, fw_disp_dirty: 0x16492c, fw_disp_flush: 0x1650f8,
    fw_version_format: 0x09ee70, fw_art_load: 0x0a1ff0, fw_photo_load: 0x0a2458,
});

export function sha256(bytes) {
    return createHash('sha256').update(bytes).digest('hex');
}

/** ARM-state branch at `from` to `to`; `link` gives bl, `cond` the condition (14 = always). */
export function branch(from, to, { link = true, cond = 14 } = {}) {
    const offset = (to - from - 8) / 4;
    assert(from % 4 === 0 && to % 4 === 0 && Number.isInteger(offset) &&
        offset >= -0x800000 && offset < 0x800000, 'Branch target out of range');
    return ((cond << 28) | (link ? 0x0b000000 : 0x0a000000) | (offset & 0xffffff)) >>> 0;
}

/**
 * A site's original word. Kinds: 'bl' (a call to `original`), 'b' (`word`, replaced by a branch), 'word' (a
 * vtable slot or literal holding `word`, replaced by the hook's address) and 'data' (`expect`, consecutive
 * words such as a resource table entry, replaced by `words(symbols)`).
 */
export function expectedWord(site) {
    if (site.kind === 'bl') return branch(site.at, site.original, { cond: site.cond ?? 14 });
    if (site.kind === 'data') return site.expect[0];
    return site.word;
}

function siteWords(site) {
    return site.kind === 'data' ? site.expect.map((_, i) => site.at + 4 * i) : [site.at];
}

export function validateInput(input, spec = recipe) {
    assert.equal(input.length, spec.bytes, 'OSOS size mismatch');
    assert.equal(sha256(input), spec.sha256, 'OSOS SHA-256 mismatch');
    assert.equal(input.readUInt32LE(spec.codeEnd), 0xaa55aa55, 'End marker mismatch');
    assert(input.subarray(spec.codeEnd + 4).every(byte => byte === 0), 'Image tail is not empty');
    const seen = new Set();
    for (const site of spec.sites) {
        assert(['bl', 'b', 'word', 'data'].includes(site.kind), `Unknown site kind ${site.kind}`);
        for (const at of siteWords(site)) {
            assert(at % 4 === 0 && at + 4 <= spec.codeEnd, 'Patch site outside Apple code');
            assert(!seen.has(at), `Patch site 0x${at.toString(16)} given twice`);
            seen.add(at);
        }
        const expected = site.kind === 'data' ? site.expect : [expectedWord(site)];
        expected.forEach((word, i) => assert.equal(input.readUInt32LE(site.at + 4 * i), word >>> 0,
            `Patch site 0x${(site.at + 4 * i).toString(16)} mismatch`));
    }
}

/** The patched image: Apple's bytes, zeros up to base, the payload, zeros to the next 0x800. */
export function applyPayload(input, payload, hooks, spec = recipe) {
    validateInput(input, spec);
    assert(payload.length > 0 && spec.base + payload.length <= spec.limit, 'Payload exceeds recipe bounds');
    const end = spec.base + payload.length;
    const output = Buffer.alloc(Math.ceil(end / spec.round) * spec.round);
    input.copy(output);
    payload.copy(output, spec.base);
    for (const site of spec.sites) {
        if (site.kind === 'data') {
            const words = site.words(hooks);
            assert(Array.isArray(words) && words.length === site.expect.length && words.every(Number.isInteger),
                `Data site 0x${site.at.toString(16)} needs ${site.expect.length} words`);
            words.forEach((word, i) => output.writeUInt32LE(word >>> 0, site.at + 4 * i));
            continue;
        }
        const to = hooks[site.hook];
        assert(Number.isInteger(to) && to >= spec.base && to < end, `Hook ${site.hook} outside the payload`);
        output.writeUInt32LE(site.kind === 'word' ? to
            : branch(site.at, to, { link: site.kind === 'bl', cond: site.cond ?? 14 }), site.at);
    }
    const changed = [];
    for (let at = 0; at < input.length; at += 4)
        if (input.readUInt32LE(at) !== output.readUInt32LE(at)) changed.push(at);
    // every code site changes; a data word may keep its value (a size that stays the same)
    const declared = new Set(spec.sites.flatMap(siteWords));
    assert(changed.every(at => declared.has(at)), 'Unexpected changes');
    assert(spec.sites.every(site => site.kind === 'data' || changed.includes(site.at)), 'Unexpected changes');
    assert(output.subarray(input.length, spec.base).every(byte => byte === 0));
    assert(output.subarray(end).every(byte => byte === 0));
    return output;
}

function run(command, args) {
    const result = spawnSync(command, args, { encoding: 'utf8', windowsHide: true, maxBuffer: 64 << 20 });
    if (result.error) throw result.error;
    if (result.status !== 0)
        throw new Error(`${command} failed (${result.status}):\n${result.stderr}\n${result.stdout}`);
    return result.stdout;
}

function normalFilePath(value) {
    assert(value && !/^\\\\[.?]\\/.test(value), 'Device and extended device paths are not accepted');
    return path.resolve(value);
}

const cflags = [
    '--target=armv4t-none-eabi', '-mcpu=arm7tdmi', '-marm', '-mfloat-abi=soft', '-std=gnu11',
    '-ffreestanding', '-fno-builtin', '-fno-pic', '-fno-stack-protector', '-fno-unwind-tables',
    '-fno-asynchronous-unwind-tables', '-ffunction-sections', '-fdata-sections', '-fstack-usage',
    '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-unused-but-set-global',
];

/** The sync's sites, with --flac also FLAC's two (the report's `sites`; UI sites are listed apart). */
export function buildRecipe({ flac = false } = {}) {
    return flac ? { ...recipe, sites: [...recipe.sites, ...flacSites] } : recipe;
}

/** The linker script: the sync's alone, or with FLAC's kept hooks (after the sync's) and a UI module's
 *  firmware names and kept sections (after both). */
export function linkerScript(ui = null, { flac = false } = {}) {
    const names = { ...fw13 };
    if (ui) for (const [name, value] of Object.entries(ui.symbols)) {
        assert(!(name in names), `UI firmware name ${name} repeats the sync's`);
        names[name] = value;
    }
    const keep = [...buildRecipe({ flac }).sites.map(site => `KEEP(*(.text.${site.hook}))`),
        ...(ui ? [...ui.sites.filter(site => site.hook).map(site => `KEEP(*(.text.${site.hook}))`),
            ...ui.keep.map(section => `KEEP(*(${section}))`)] : [])];
    return `
ENTRY(vs_parse_hook)
${Object.entries(names).map(([name, value]) => `${name} = 0x${value.toString(16)};`).join('\n')}
SECTIONS {
  . = 0x${recipe.base.toString(16)};
  .payload : {
    ${keep.join(' ')}
    *(.text*) *(.rodata*)
    . = ALIGN(4);
    *(.data*)
    . = ALIGN(8);
    __vs_bss = .;
    *(.bss*) *(COMMON)
    . = ALIGN(16);
    __vs_end = .;
  } =0x00000000
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.note*) *(.ARM.attributes) }
}
ASSERT(__vs_end <= 0x${recipe.limit.toString(16)}, "Payload too large")
`;
}

/** Bytes each object put in the payload, from ld.lld's map (input sections by file). */
function objectSizes(map, objects) {
    const sizes = Object.fromEntries(objects.map(name => [path.basename(name), 0]));
    for (const line of map.split(/\r?\n/)) {
        const m = /^\s*[0-9a-f]+\s+[0-9a-f]+\s+([0-9a-f]+)\s+\d+\s+(\S+):\((\.[^)]+)\)/.exec(line);
        if (m && m[2].length && path.basename(m[2]) in sizes) sizes[path.basename(m[2])] += parseInt(m[1], 16);
    }
    return sizes;
}

function build() {
    const { values } = parseArgs({ options: {
        input: { type: 'string' }, 'output-dir': { type: 'string' }, ui: { type: 'string', default: 'none' },
        flac: { type: 'boolean', default: false },
    } });
    const inputPath = normalFilePath(values.input);
    const outputPath = normalFilePath(values['output-dir']);
    assert(fs.statSync(inputPath).isFile(), 'Input must be a regular OSOS file');
    const input = fs.readFileSync(inputPath);
    validateInput(input);
    checkVendored();
    // --ui none (the default) builds the sync alone, byte for byte as before; see ../ipod-video-ui/
    const ui = uiModule({ featureList: parseFeatures(values.ui), input });
    // --flac (default off) adds FLAC's two sites to the sync's; see ../ipod-video-flac/
    const sync = buildRecipe({ flac: values.flac });
    const spec = ui ? { ...sync, sites: [...sync.sites, ...ui.sites] } : sync;
    validateInput(input, spec);   // and no word is claimed twice across the sync, FLAC and the UI

    // Resolve the existing parent too, so a repository junction cannot hide the output.
    const parent = fs.realpathSync(path.dirname(outputPath));
    const destination = path.join(parent, path.basename(outputPath));
    const relative = path.relative(fs.realpathSync(repository), destination);
    assert(relative.startsWith(`..${path.sep}`) || path.isAbsolute(relative),
        'Firmware output must be outside this Git worktree');
    fs.mkdirSync(destination); // a fresh directory: never overwrite a previous build
    const out = name => path.join(destination, name);

    run('clang', [...cflags, ...(values.flac ? ['-DVS_NATIVE_FLAC=1'] : []),
        '-Oz', '-c', path.join(source, 'vsync.c'), '-o', out('vsync.o')]);
    run('clang', [...cflags, '-Oz', '-c', path.join(source, 'vart.c'), '-o', out('vart.o')]);
    run('clang', [...cflags, '-Oz', '-c', path.join(source, 'vphoto.c'), '-o', out('vphoto.o')]);
    // the album art decoder (foldersync's rbjpeg and its dither table), at -O2: it runs per cover
    const foldersync = path.join(source, 'foldersync');
    run('clang', [...cflags, '-O2', '-c', path.join(foldersync, 'rbjpeg.c'), '-o', out('rbjpeg.o')]);
    run('clang', [...cflags, '-O2', '-c', path.join(foldersync, 'dither565.c'), '-o', out('dither565.o')]);
    // -O2: at -Oz LLVM may turn the 64-bit shift helpers back into calls of themselves
    run('clang', [...cflags, '-O2', '-c', path.join(source, 'rt.c'), '-o', out('rt.o')]);
    const objects = [out('vsync.o'), out('vart.o'), out('vphoto.o'), out('rbjpeg.o'), out('dither565.o'), out('rt.o')];
    // --flac: the source bridge and the decoder, at -O2, linked after the sync's objects into this payload
    const flacFolder = path.resolve(source, '../ipod-video-flac');
    const flacObjects = values.flac ? flacSources.map((name, k) => {
        const object = out(`flac-${k}.o`);
        run('clang', [...cflags, '-O2', '-c', path.resolve(flacFolder, name), '-o', object]);
        return object;
    }) : [];
    const uiObjects = [];
    if (ui) {
        // generated C holds Apple's stock records copied from the input: it stays in this output folder
        for (const file of ui.generated) fs.writeFileSync(out(file.name), file.text, { flag: 'wx' });
        const includes = [source, ...ui.includes].flatMap(dir => ['-I', dir]);
        for (const { path: file, opt } of [...ui.sources, ...ui.generated.map(file => ({ path: out(file.name), opt: '-Oz' }))]) {
            const object = out(`ui-${path.basename(file, '.c')}.o`);
            run('clang', [...cflags, ...includes, ...ui.defines, opt, '-c', file, '-o', object]);
            uiObjects.push(object);
        }
    }
    fs.writeFileSync(out('vsync.ld'), linkerScript(ui, { flac: values.flac }), { flag: 'wx' });
    run('ld.lld', ['-m', 'armelf', '--no-undefined', '--fatal-warnings', '--gc-sections', '--emit-relocs',
        '-T', out('vsync.ld'), ...objects, ...flacObjects, ...uiObjects,
        ...(ui || values.flac ? ['-Map', out('vsync.map')] : []), '-o', out('vsync.elf')]);
    const elf = fs.readFileSync(out('vsync.elf'));
    assert.equal(elf.toString('hex', 0, 7), '7f454c46010101', 'Expected little-endian ELF32');
    assert.equal(elf.readUInt16LE(18), 40, 'Expected ARM ELF');

    const symbols = {};
    for (const line of run('llvm-nm', ['--defined-only', out('vsync.elf')]).split(/\r?\n/)) {
        const [value, , name] = line.trim().split(/\s+/);
        if (name) symbols[name] = parseInt(value, 16);
    }
    const sections = run('llvm-readelf', ['-S', out('vsync.elf')]);
    assert(!/\.(data|bss)\S*\s+(PROGBITS|NOBITS)/.test(sections.replace(/\.payload.*\n/, '')),
        'All data must be inside the payload image');
    fs.writeFileSync(out('vsync.readelf.txt'), run('llvm-readelf', ['-h', '-S', '-s', out('vsync.elf')]), { flag: 'wx' });
    fs.writeFileSync(out('vsync.objdump.txt'), run('llvm-objdump', ['-d', '-r', out('vsync.elf')]), { flag: 'wx' });
    run('llvm-objcopy', ['-O', 'binary', '--only-section=.payload', out('vsync.elf'), out('vsync.bin')]);
    const payload = fs.readFileSync(out('vsync.bin'));
    assert.equal(payload.length, symbols.__vs_end - recipe.base, 'Binary does not cover the payload');
    assert(payload.subarray(symbols.__vs_bss - recipe.base).every(byte => byte === 0), 'bss must start zeroed');

    const output = applyPayload(input, payload, symbols, spec);
    fs.writeFileSync(out('osos-vsync.bin'), output, { flag: 'wx' });
    const frames = names => names.filter(name => fs.existsSync(out(`${name}.su`)))  // none for data-only sources
        .flatMap(name => fs.readFileSync(out(`${name}.su`), 'utf8').split(/\r?\n/))
        .filter(Boolean).map(line => line.split('\t')).map(([fn, bytes]) => [fn.split(':').at(-1), Number(bytes)])
        .sort((a, b) => b[1] - a[1]).slice(0, 8);
    const stack = frames(['vsync', 'vart', 'vphoto', 'rbjpeg']);
    if (values.flac) for (const name of fs.readdirSync(destination).filter(name => /^flac-.*\.su$/.test(name))) {
        for (const line of fs.readFileSync(out(name), 'utf8').trim().split(/\r?\n/))
            assert(!line.includes('dynamic') && Number(line.split('\t')[1]) <= 4096,
                `Unbounded or excessive FLAC function stack: ${line}`);
    }
    const report = {
        inputSha256: sha256(input),
        outputSha256: sha256(output),
        payloadSha256: sha256(payload),
        outputBytes: `0x${output.length.toString(16)}`,
        payload: { base: `0x${recipe.base.toString(16)}`, bytes: payload.length, bss: symbols.__vs_end - symbols.__vs_bss },
        symbols: Object.fromEntries([...sync.sites.map(site => site.hook), 'vs_diag', 'ls_sync_stream', 'art_sync', 'vp_sync',
            ...(values.flac ? ['flac_source_diagnostics'] : [])]
            .map(name => [name, `0x${symbols[name].toString(16)}`])),
        sites: sync.sites.map(site => ({
            at: `0x${site.at.toString(16)}`,
            was: `0x${expectedWord(site).toString(16)}`,
            now: `0x${output.readUInt32LE(site.at).toString(16)}`,
            to: site.hook,
        })),
        largestStackFrames: Object.fromEntries(stack),
        compiler: run('clang', ['--version']).split(/\r?\n/)[0],
        sources: sourceManifest(),
        ...(values.flac ? {
            features: { nativeFlac: true },
            warning: 'OPT-IN HARDWARE TEST BUILD; INSTALLATION REQUIRES SEPARATE OWNER APPROVAL',
            flac: { sourceBytes: 70344, decoderBytes: 69736, fastSeek: false,
                files: Object.fromEntries(flacDependencies.map(name =>
                    [name, sha256(fs.readFileSync(path.resolve(flacFolder, name)))])) },
        } : {}),
    };
    if (ui) {
        const map = fs.readFileSync(out('vsync.map'), 'utf8');
        report.ui = {
            features: ui.features,
            compiled: uiObjects.map(name => path.basename(name)),
            bytes: objectSizes(map, uiObjects),
            imageRoom: recipe.limit - (recipe.base + payload.length),
            sites: ui.sites.map(site => ({
                at: `0x${site.at.toString(16)}`,
                kind: site.kind,
                was: (site.kind === 'data' ? site.expect : [expectedWord(site)]).map(w => `0x${(w >>> 0).toString(16)}`),
                now: (site.kind === 'data' ? site.expect : [0]).map((_, i) => `0x${output.readUInt32LE(site.at + 4 * i).toString(16)}`),
                to: site.hook ?? site.name,
            })),
            largestStackFrames: Object.fromEntries(frames(uiObjects.map(name => path.basename(name, '.o')))),
            sources: Object.fromEntries(uiSourceNames(ui.features).map(name =>
                [name, sha256(fs.readFileSync(path.join(uiFolder, '..', name)))])),
        };
    }
    fs.writeFileSync(out('report.json'), `${JSON.stringify(report, null, 2)}\n`, { flag: 'wx' });
    console.log(JSON.stringify(report, null, 2));
}

if (process.argv[1] && import.meta.url === pathToFileURL(path.resolve(process.argv[1])).href) build();
