// SPDX-License-Identifier: GPL-3.0-only
// The split main menu's Music preview on the host: pane_music.test.c (pan paths, frame times, crossfades and
// pane_music.c against stand-ins for Apple's clock, heap, drive and backlight and for uiart), built with the
// host's clang (Apple's on macOS), with the first cover at once and, as the other choice, faded in from black.
//   node --test pane_music.test.mjs
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import * as fs from 'node:fs';
import * as path from 'node:path';
import { after, test } from 'node:test';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const sync = path.join(here, '..', 'ipod-video-sync');
const clang = process.platform === 'darwin' && fs.existsSync('/usr/bin/clang') ? '/usr/bin/clang' : 'clang';
const work = path.join(here, 'build', `pane-music-test-${process.pid}`);   // build/ is ignored by Git
fs.mkdirSync(work, { recursive: true });
const noClang = spawnSync(clang, ['--version'], { stdio: 'ignore' }).error && 'needs clang';

after(() => {
    fs.rmSync(work, { recursive: true, force: true });
    try {
        fs.rmdirSync(path.join(here, 'build'));
    } catch {
        // not empty: other files' outputs
    }
});

for (const first of [1, 0]) {
    test(`the Music preview: paths, frames, crossfades, drive, backlight, memory (first cover ${first ? 'at once' : 'from black'})`,
        { skip: noClang }, () => {
            const exe = path.join(work, `pane-music-${first}${process.platform === 'win32' ? '.exe' : ''}`);
            const build = spawnSync(clang, ['-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unknown-warning-option',
                `-DFIRST_AT_ONCE=${first}`, '-I', here, '-I', sync, path.join(here, 'pane_music.test.c'), '-o', exe],
            { encoding: 'utf8' });
            assert.equal(build.status, 0, build.stderr);
            const run = spawnSync(exe, [], { encoding: 'utf8' });
            assert.equal(run.status, 0, run.stdout + run.stderr);
            assert.match(run.stdout, /pane_music: all tests passed/);
        });
}
