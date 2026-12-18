// SPDX-License-Identifier: GPL-3.0-only
import assert from 'node:assert/strict';
import * as path from 'node:path';
import { test } from 'node:test';
import { fw13, recipe } from '../ipod-video-sync/build.mjs';
import { flacSites } from '../ipod-video-flac/recipe.mjs';
import { features, fw13ui, modules, parseFeatures, uiModule, uiSites, uiSourceNames } from './recipe.mjs';

test('features parse in a fixed order; unknown ones are refused', () => {
    assert.deepEqual(parseFeatures('none'), []);
    assert.deepEqual(parseFeatures(), []);
    assert.deepEqual(parseFeatures('all'), [...features]);
    assert.deepEqual(parseFeatures('coverflow,split'), ['split', 'coverflow']);
    assert.throws(() => parseFeatures('split,flip'), /Unknown UI feature: flip/);
    assert.equal(uiModule({ featureList: [], input: Buffer.alloc(0) }), null);
});

test("UI sites are aligned, inside Apple's code, unique, and clear of the sync's and FLAC's sites", () => {
    // --ui all --flac changes every one of these words once; only the UI dispatcher shares a word between features
    const sync = new Set([...recipe.sites, ...flacSites].map(site => site.at));
    const seen = new Set();
    for (const site of uiSites) {
        assert(site.at % 4 === 0 && site.at < recipe.codeEnd, `0x${site.at.toString(16)}`);
        assert(!sync.has(site.at) && !seen.has(site.at), `0x${site.at.toString(16)} repeats`);
        seen.add(site.at);
        assert(['word', 'b'].includes(site.kind) && /^ui_hook_/.test(site.hook));
        assert(site.features.length && site.features.every(name => features.includes(name)));
    }
    // the lookup's first instruction is the push the hook's wrapper replays
    assert.equal(uiSites.find(site => site.at === 0x21f254).word, 0xe92d40f8);
});

test("UI firmware names neither repeat the sync's nor point outside Apple's image", () => {
    for (const [name, value] of Object.entries(fw13ui)) {
        assert(!(name in fw13), `${name} repeats the sync's`);
        assert(Number.isInteger(value) && value > 0 && value < recipe.codeEnd, name);
    }
    // each hooked word's original is linked under a name (uihooks.c calls it)
    const originals = { 0x6772c0: 'fw_list_event', 0x6701f0: 'fw_ui_event', 0x17ef8c: 'fw_display_damage',
        0x6776f8: 'fw_menu_activate', 0x677a14: 'fw_label_draw', 0x6701ec: 'fw_status_event', 0x670fa8: 'fw_notify',
        0x66c94c: 'fw_settings_get', 0x66c950: 'fw_settings_set', 0x17ef94: 'fw_display_end',
        0x666544: 'fw_games_lookup', 0x66655c: 'fw_games_row', 0x4fd670: 'fw_games_busy' };
    for (const site of uiSites.filter(site => site.kind === 'word'))
        assert.equal(fw13ui[originals[site.at]], site.word, `0x${site.at.toString(16)}`);
    assert.equal(fw13ui.fw_lookup_continue, 0x21f258);
});

test('every feature module is listed once', () => {
    const files = Object.values(modules).flat().map(([file]) => file);
    assert.equal(new Set(files).size, files.length);
});

test('games: its sources, the generated tiles, its own words and the three it shares; none without it', () => {
    assert.deepEqual(parseFeatures('games,split'), ['split', 'games']);
    const games = uiModule({ featureList: ['games'], input: Buffer.alloc(0) });
    assert.deepEqual(games.sources.map(source => path.basename(source.path)).slice(-3), ['games.c', 'g2048.c', 'game.c']);
    assert.deepEqual(games.generated.map(file => file.name), ['g2048_tiles.c']);
    assert.deepEqual(games.sites.map(site => site.at).sort((a, b) => a - b),
        [0x17ef8c, 0x4fd670, 0x666544, 0x66655c, 0x6701f0, 0x6772c0]);
    // without games: none of its words, sources or files
    assert(!uiSites.filter(site => !site.features.includes('games')).some(site => /games/.test(site.hook)));
    assert(![...modules.common, ...modules.split, ...modules.coverflow].some(([file]) => /ipod-video-games/.test(file)));
    assert(!uiSourceNames(['split']).some(name => name.startsWith('ipod-video-games/')));
    assert(uiSourceNames(['games']).includes('ipod-video-games/rockbox-2048/tiles.bmp'));
});
