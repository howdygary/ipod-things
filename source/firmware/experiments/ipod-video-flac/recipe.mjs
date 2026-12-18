// SPDX-License-Identifier: GPL-3.0-only
// Shared by the stock-source experiment and GaryOS's default-off --flac build.
export const flacSites = Object.freeze([
    Object.freeze({at: 0x1287c8, kind: 'b', word: 0xe92d41f0, hook: 'flac_source_factory'}),
    Object.freeze({at: 0xdc8b0, kind: 'b', word: 0xe92d40fe, hook: 'flac_source_classify'}),
]);

export const flacSources = Object.freeze([
    'source-probe.c', 'source-probe.S', 'vflac.c', 'runtime.c',
    '../../extensions/flac/rbflac.c', '../../extensions/flac/rbflac_arm.S',
]);

export const flacDependencies = Object.freeze([
    ...flacSources, 'vflac.h', '../../extensions/flac/rbflac.h', '../ipod-video-sync/fw13.h',
    'recipe.mjs',
]);
