import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { createHash, randomUUID } from 'node:crypto';
import { spawnSync } from 'node:child_process';
import { inflateSync } from 'node:zlib';
import { prepareWkttLogo } from './tools/prepare-wktt-logo.mjs';
import { reencodeChunk } from './tools/reencode-chunk.mjs';

const packageRoot = path.dirname(fileURLToPath(import.meta.url));
import { SetupTransaction, assertUnredirectedPaths, withLock, readJson, writeJson, digest as hash, exists, check as assert } from './tools/setup-transaction.mjs';

const legacyPlugin = 'SpotifyRadioTrial.dll';
// File names from before 2.2.0, when the mod was called Spotify Radio. adoptLegacy renames them.
const legacyNames = Object.freeze({
    manifest: 'SpotifyRadio-install.json', config: 'SpotifyRadio.ini', owners: 'SpotifyRadio-game.json', backup: '.spotify-radio-original',
    unfinished: ['SpotifyRadio-pending-game.json', 'SpotifyRadio-transaction.json'], gameUnfinished: 'SpotifyRadio-game-transaction.json',
    lock: 'SpotifyRadio-setup-lock.sqlite',
    processes: ['SpotifySpatialAudio', 'SpotifyRadioMetadata'],
    mods: {
        'zSpotifyRadioTrial.dll': 'zTheBigRadVIo.dll', 'SpotifyRadioVise.asi': 'TheBigRadVIoVise.asi',
        'SpotifySpatialAudio.exe': 'TheBigRadVIoAudio.exe', 'SpotifyRadioMetadata.exe': 'TheBigRadVIoMetadata.exe',
        'SpotifyRadio.ini': 'TheBigRadVIo.ini', 'SpotifyMixerRecovery.ini': 'TheBigRadVIoMixerRecovery.ini',
        'SpotifyAudioRouteRecovery.ini': 'TheBigRadVIoRouteRecovery.ini', 'SpotifyRadioLogo.txt': 'TheBigRadVIoLogo.txt',
        'SpotifyRadioUpdate.txt': 'TheBigRadVIoUpdate.txt', 'SpotifyRadioDesktop.log': 'TheBigRadVIoDesktop.log',
        'SpotifySpatialAudio.log': 'TheBigRadVIoAudio.log',
    },
});
const legacyBinaries = ['zSpotifyRadioTrial.dll', 'SpotifyRadioVise.asi', 'SpotifySpatialAudio.exe', 'SpotifyRadioMetadata.exe'];
const plugin = 'zTheBigRadVIo.dll';
const helpers = ['TheBigRadVIoAudio.exe', 'TheBigRadVIoMetadata.exe'];
const visePlugin = 'TheBigRadVIoVise.asi';
const config = 'TheBigRadVIo.ini';
const legacyYtmFiles = ['zYTMusicRadioTrial.dll', 'YTMusicSpatialAudio.exe', 'YTMusicRadioMetadata.exe', 'YTMusicRadio.ini'];
const mixerJournal = 'TheBigRadVIoMixerRecovery.ini';
const iniBackupPrefix = 'Destination INI backup: ';
const logs = ['TheBigRadVIoDesktop.log', 'TheBigRadVIoAudio.log'];
const stationTexture = 'data/ttdb/ui/ttdb_ui.ttpf';
const stationArtwork = {
    previous: '913340f6b74602446485e6237b02117a074008d1586bc837184d1ed1bfdfc779',
    current: '979f75acce4dc7c46065b3e819d44b44b6041496deb885fdf8ec368a8fe5d512',
};
const artworkFiles = Object.freeze({app: 'SpotifyStation.rgb', ytmdesktop: 'YTMusicRadio.rgb', ytmrs: 'YTMusicRadio.rgb', folder: 'LocalMusicRadio.rgb'});
const artworkMode = mode => Object.hasOwn(artworkFiles, mode) ? mode : 'app';
const artworkDeferred = 'The source was saved. The shared game artwork was kept because other runners may use it.';
const artworkChanged = 'Updated the station artwork and preserved the original backup.';
const recoveredArtworkDeferred = 'The artwork was kept because the game owner list was recovered and could be incomplete.';
const soleArtworkOwner = (shared, root) => shared?.owners.length === 1 && key(shared.owners[0]) === key(root);

const resources = [
    ['data.rpf', 'e5af629ef458bb7be55cae3dc890c69613c8028060ac765d54a4ccd73991640c'],
    [stationTexture, 'dc983ed7f6b78d1693fa5757f17c03bafb790e851594fdf4d412579b61d867f6'],
];
function requireStopped(root) {
    if (process.platform !== 'win32') throw new Error('This package requires Windows.');
    // Official 0.5.2 has no OriginalFilename. Keep the same release identity as RunnerIdentity.cs.
    const identify = [
        'Get-Process -ErrorAction Stop | ForEach-Object {',
        '  $_.ProcessName',
        '  $image = $_.Path',
        '  if ($image) {',
        '    try {',
        '      $directory = [IO.Path]::GetDirectoryName($image)',
        '      if ([string]$_.Id -ne $env:BIGRADVIO_INSTALLER_PID -and ($directory -eq $env:BIGRADVIO_RUNNER_ROOT -or',
        '          $directory -eq (Join-Path $env:BIGRADVIO_RUNNER_ROOT "bin"))) { "thebigradvio-selected-runner" }',
        '      ([Diagnostics.FileVersionInfo]::GetVersionInfo($image)).OriginalFilename -replace "[.]exe$", ""',
        '      if ((Get-Item -LiteralPath $image -ErrorAction SilentlyContinue).Length -eq 26645504 -and',
        '          (Get-FileHash -LiteralPath $image -Algorithm SHA256 -ErrorAction SilentlyContinue).Hash -eq',
        '          "07EE3CDCC213AD32D77B9B8420ECD9F68546C7C1F04203A9DCAE4535E5A96912") { "vodka" }',
        '    } catch [System.IO.IOException] {} catch [System.UnauthorizedAccessException] {}',
        '  }',
        '}',
    ].join('\n');
    const list = spawnSync(path.join(process.env.SystemRoot, 'System32', 'WindowsPowerShell', 'v1.0', 'powershell.exe'), ['-NoProfile', '-NonInteractive', '-Command',
        identify], {encoding: 'utf8', windowsHide: true, env: {...process.env, BIGRADVIO_RUNNER_ROOT: root}});
    assert(list.status === 0, 'Unable to check running programs.');
    const active = list.stdout.split(/\r?\n/).map(name => name.trim()).filter(name =>
        /^(?:larp(?!gpufixer$)\S*|vodka\S*|tequila(?!-mods$)\S*|game_scarlett\S*|TheBigRadVIoAudio|TheBigRadVIoMetadata|thebigradvio-selected-runner)$/i.test(name) ||
        legacyNames.processes.includes(name));
    assert(!active.length, 'Setup stopped before making changes. Close the game runner and wait for the TheBigRadVIo helpers to exit. ' +
        'Keep Spotify desktop open for the audio command. Running: ' + [...new Set(active)].join(', ') + '.');
}

function prepareName(original, stage) {
    const offset = 0x7a24010;
    const packed = Buffer.alloc(1408914);
    const fd = fs.openSync(original, 'r');
    try {
        assert(fs.readSync(fd, packed, 0, packed.length, offset) === packed.length, 'Truncated localization chunk.');
    } finally { fs.closeSync(fd); }
    const text = inflateSync(packed);
    const oldName = Buffer.from('WKTT (Sabemos la verdad)\0', 'utf8');
    for (const position of [1521970, 1595087]) {
        assert(text.subarray(position, position + oldName.length).equals(oldName), 'Unexpected Spanish localization.');
        text.fill(0, position, position + oldName.length);
        text.write('Spotify Radio', position, 'utf8');
    }
    const edited = reencodeChunk(packed, text, 24);
    assert(edited.length === packed.length && inflateSync(edited).equals(text), 'Invalid localization output.');
    fs.copyFileSync(original, stage, fs.constants.COPYFILE_EXCL);
    const out = fs.openSync(stage, 'r+');
    try {
        assert(fs.writeSync(out, edited, 0, edited.length, offset) === edited.length, 'Incomplete localization write.');
    } finally { fs.closeSync(out); }
}

const ownerFile = game => path.join(game, 'TheBigRadVIo-game.json');
const pendingFile = root => path.join(root, 'TheBigRadVIo-pending-game.json');
const key = filename => filename.toLowerCase();
// Where the runner's own settings say the game is: game-dir.txt, VODKA's launcher-config.json or Larp More Better's lmb.toml.
export const readGamePath = root => {
    const read = name => {
        try { return fs.readFileSync(path.join(root, name), 'utf8').replace(/^\uFEFF/, ''); } catch { return ''; }
    };
    const listed = read('game-dir.txt').trim();
    if (listed) return listed;
    const candidates = [];
    try { candidates.push(JSON.parse(read('launcher-config.json')).paths?.gameDir); } catch { /* Not a VODKA launcher file. */ }
    const toml = /^\s*game_dir\s*=\s*(?:"((?:[^"\\]|\\.)*)"|'([^']*)')/m.exec(read('lmb.toml'));
    if (toml) candidates.push(toml[2] ?? toml[1].replace(/\\(.)/g, '$1'));
    return candidates.find(folder => typeof folder === 'string' && path.isAbsolute(folder) &&
        exists(path.join(folder, 'data.rpf'))) ?? '';
};
const nameFor = loader => loader === 'vise' ? visePlugin : plugin;

function windowsX64Dll(filename) {
    let handle;
    try {
        if (!fs.lstatSync(filename).isFile()) return false;
        handle = fs.openSync(filename, 'r');
        const dos = Buffer.alloc(64), pe = Buffer.alloc(26);
        if (fs.readSync(handle, dos, 0, dos.length, 0) !== dos.length || dos.readUInt16LE(0) !== 0x5a4d) return false;
        const offset = dos.readUInt32LE(60);
        return offset >= dos.length && fs.readSync(handle, pe, 0, pe.length, offset) === pe.length &&
            pe.readUInt32LE(0) === 0x4550 && pe.readUInt16LE(4) === 0x8664 &&
            (pe.readUInt16LE(22) & 0x2000) !== 0 && pe.readUInt16LE(24) === 0x20b;
    } catch {
        return false;
    } finally {
        if (handle !== undefined) fs.closeSync(handle);
    }
}

function nativeFolder(folder) {
    const existing = exists(folder) ? folder : path.dirname(folder);
    try { return fs.statSync(existing).isDirectory() && key(fs.realpathSync(existing)) === key(existing); }
    catch { return false; }
}

function findLoader(locations, filename) {
    let first;
    for (const location of locations) {
        const binary = path.join(location.host, filename);
        if (!exists(binary)) continue;
        let reason = 'available';
        if (!windowsX64Dll(binary)) reason = 'invalidImage';
        else if (location.proxy && !windowsX64Dll(path.join(location.host, 'xinput1_4.dll'))) reason = 'missingProxy';
        else if (!nativeFolder(location.mods)) reason = 'redirected';
        const result = {installed: true, available: reason === 'available', reason, mods: location.mods};
        if (result.available) return result;
        first ??= result;
    }
    return first ?? {installed: false, available: false, reason: 'missing', mods: null};
}

function installations(root) {
    const bin = path.join(root, 'bin');
    const vice = [path.join(root, 'mods'), path.join(bin, 'mods')].map(mods => ({host: mods, mods}));
    const vise = [path.join(bin, 'vise'), path.join(root, 'vise'), bin, root]
        .map((host, index) => ({host, mods: path.join(host, 'plugins'), proxy: index >= 2}));
    return {loaders: {
        vicehook: findLoader(vice, 'ViceHook.dll'),
        vise: findLoader(vise, 'vise_core.dll'),
    }, allowed: [...vice, ...vise].map(location => location.mods)};
}

function renamedManifest(manifest) {
    const mods = Object.fromEntries(Object.entries(manifest.mods ?? {}).map(([name, sha]) => [legacyNames.mods[name] ?? name, sha]));
    return {...manifest, mods};
}

// Gives an installation from before 2.2.0 the new file names, in the runner and in the game folder. Every step can be
// repeated, so an interrupted upgrade continues the next time. Returns what puts the old names back.
export function adoptLegacy(layout, game) {
    const {root, legacy, mods, journal} = layout;
    const targets = game ? resources.map(([name]) => path.join(game, ...name.split('/'))) : [];
    const moves = [
        ...(legacy ? Object.entries(legacyNames.mods).map(([from, to]) => [path.join(mods, from), path.join(mods, to)]) : []),
        ...targets.map(file => [file + legacyNames.backup, file + '.thebigradvio-original']),
        ...(game ? [[path.join(game, legacyNames.owners), ownerFile(game)],
            [path.join(game, 'SpotifyRadio-logo-pending.json'), path.join(game, 'TheBigRadVIo-logo-pending.json')]] : []),
    ].filter(([from]) => exists(from));
    if (!moves.length && !legacy) return () => {};
    const unfinished = [...legacyNames.unfinished.map(name => path.join(root, name)),
        ...(game ? [path.join(game, legacyNames.gameUnfinished)] : [])].find(exists);
    assert(!unfinished, 'A setup operation of the older version was interrupted. Open the older installer (2.1.0) once to finish it, then run this one again: ' + unfinished);
    assertUnredirectedPaths([...moves.flat(), ...(legacy ? [legacy, journal] : [])]);
    for (const [from, to] of moves) assert(!exists(to) || to.endsWith('.log'), 'Both the old and the new file exist. Remove one of them: ' + from + ' and ' + to);
    const done = [];
    const undo = () => {
        for (const [from, to] of done.reverse()) if (exists(to) && !exists(from)) fs.renameSync(to, from);
        if (legacy && exists(legacy) && exists(journal)) fs.unlinkSync(journal);
    };
    try {
        for (const [from, to] of moves) {
            if (exists(to)) fs.unlinkSync(to); // an old log
            fs.renameSync(from, to);
            done.push([from, to]);
        }
        if (legacy) writeJson(journal, layout.manifest);
    } catch (error) { undo(); throw error; }
    return undo;
}

// Runs a setup action on an installation of any version.
export async function upgradeSetup(action, layout, game, options) {
    const undo = adoptLegacy(layout, game);
    let result;
    try { result = await runSetup(action, layout.legacy ? {...installationLayout(layout.root), legacy: null} : layout, game, options); }
    catch (error) {
        // A committed transaction is finished by the next run, under the new names.
        const started = [path.join(layout.root, 'TheBigRadVIo-transaction.json'), ...(game ? [path.join(game, 'TheBigRadVIo-game-transaction.json')] : [])];
        if (!started.some(exists)) undo();
        throw error;
    }
    const stale = ['', 'bin'].map(folder => path.join(layout.root, folder, legacyNames.manifest)).filter(exists);
    if (stale.length) {
        for (const file of stale) fs.unlinkSync(file);
        for (const folder of [layout.root, ...(game ? [game] : [])])
            try { fs.rmSync(path.join(folder, legacyNames.lock), {force: true}); } catch { /* Still open in the older installer. */ }
    }
    return result;
}

export function installationLayout(argument) {
    const selected = fs.realpathSync(argument);
    const root = path.basename(selected).toLowerCase() === 'bin' ? path.dirname(selected) : selected;
    const options = installations(root);
    const journals = ['', 'bin'].map(folder => path.join(root, folder, 'TheBigRadVIo-install.json'));
    const found = [...new Set(journals)].filter(exists);
    assert(found.length <= 1, 'Multiple TheBigRadVIo installation manifests found.');
    const older = found.length ? [] : ['', 'bin'].map(folder => path.join(root, folder, legacyNames.manifest)).filter(exists);
    assert(older.length <= 1, 'Multiple installation manifests of the older version found.');
    const legacy = older[0] ?? null;
    const journal = found[0] ?? (legacy ? path.join(path.dirname(legacy), 'TheBigRadVIo-install.json') : journals[0]);
    const manifest = found.length ? readJson(journal) : legacy ? renamedManifest(readJson(legacy)) : null;
    const available = Object.keys(options.loaders).filter(loader => options.loaders[loader].available);
    const loader = manifest ? manifest.loader ?? 'vicehook' : available.length === 1 ? available[0] : null;
    assert(!manifest || Object.hasOwn(options.loaders, loader), 'Unknown mod loader in the installation manifest.');
    const mods = manifest
        ? path.resolve(path.dirname(journal), 'mods')
        : options.loaders[loader]?.mods ?? path.join(root, 'mods');
    const installedMods = manifest?.modsFolder === undefined ? mods : path.resolve(root, manifest.modsFolder);
    assert(options.allowed.some(folder => key(folder) === key(installedMods)), 'Unsupported mods folder in the installation manifest.');
    const marker = fs.lstatSync(pendingFile(root), {throwIfNoEntry: false});
    assert(!marker || (marker.isFile() && !marker.isSymbolicLink() && marker.nlink === 1 && marker.size <= 32768),
        'Unsafe runner recovery marker.');
    const pending = marker ? readJson(pendingFile(root)).game : '';
    assert(!marker || (typeof pending === 'string' && path.isAbsolute(pending)), 'Invalid runner recovery marker.');
    const legacyYtm = [...new Set(options.allowed.flatMap(folder => legacyYtmFiles
        .filter(name => exists(path.join(folder, name))).map(name => path.join(folder, name))))];
    return {root, options, mods: installedMods, journal, manifest, legacy, loader, available,
        viceHook: options.loaders.vicehook.available, vise: options.loaders.vise.available, pending, legacyYtm};
}

function selectLoader(layout, requested) {
    const {available, manifest, options} = layout;
    if (requested === undefined && manifest) requested = layout.loader;
    if (!requested || requested === 'auto') {
        assert(available.length > 0, 'No compatible mod loader was found.');
        assert(available.length === 1, 'Choose ViceHook or VISE explicitly when both mod loaders are available.');
        assert(!manifest || layout.loader === available[0], 'Choose the new mod loader explicitly before migrating.');
        requested = available[0];
    }
    assert(Object.hasOwn(options.loaders, requested), 'Unknown mod loader selection.');
    return requested;
}

function relativeMods(root, mods) { return path.relative(root, mods).split(path.sep).join('/'); }

function loaderAvailableAt(layout, loader, mods) {
    const {root} = layout;
    if (loader === 'vicehook') return findLoader([{host: mods, mods}], 'ViceHook.dll').available;
    const host = path.dirname(mods);
    const proxy = key(host) === key(root) || key(host) === key(path.join(root, 'bin'));
    return findLoader([{host, mods, proxy}], 'vise_core.dll').available;
}

async function stageMigratedConfig(transaction, from, to, hashes, preparations, payload) {
    const source = transaction.file(path.join(from, config));
    const destination = transaction.file(path.join(to, config));
    const baseline = hashes[config];
    delete hashes[config];
    if (!exists(source)) {
        const queue = await stageBinaries(transaction, to, [config], payload, hashes, preparations);
        queue();
        return null;
    }
    const sourceHash = await hash(source);
    const destinationHash = exists(destination) ? await hash(destination) : null;
    const backup = destinationHash && destinationHash !== sourceHash
        ? path.join(to, config + '.backup-' + randomUUID() + '.bak') : null;
    if (backup) transaction.move(destination, backup, destinationHash);
    if (destinationHash === sourceHash) {
        transaction.move(source, transaction.hold(source), sourceHash);
    } else {
        transaction.move(source, destination, sourceHash);
        if (baseline) hashes[config] = baseline;
    }
    return {backup, verify() {
        const currentHash = file => exists(file) ? hashText(fs.readFileSync(transaction.file(file))) : null;
        assert(currentHash(source) === sourceHash && currentHash(destination) === destinationHash,
            'TheBigRadVIo.ini changed while preparing the loader migration. Try again.');
        if (backup) assert(!exists(backup), 'The destination INI backup path already exists. Try again.');
    }};
}

function verifyLayout(layout) {
    const {root, mods, options} = layout;
    for (const folder of options.allowed) {
        if (key(folder) === key(mods) || !exists(folder)) continue;
        for (const file of [legacyPlugin, plugin, visePlugin, ...legacyBinaries.slice(0, 2)])
            assert(!exists(path.join(folder, file)), 'Another loader contains TheBigRadVIo: ' + folder);
    }
    assert(!exists(path.join(mods, 'TheBigRadVIoRouteRecovery.ini')), 'Restore the pending media output route before continuing.');
    if (exists(mods)) assert(key(fs.realpathSync(mods)) === key(mods), 'Redirected mods folder in ' + root);
}

// Volume Mixer mode lowers the player in Windows and keeps its own level in this journal until it is restored. Once the
// helper is gone nothing else would restore it, so this runs before the helper is removed or moved to another folder.
function restorePlayerVolume(mods, payload, runHelper) {
    const journal = path.join(mods, mixerJournal);
    if (!exists(journal)) return;
    runHelper(path.join(payload, 'mods', 'TheBigRadVIoAudio.exe'), mods);
    assert(!exists(journal), 'Your music player is still turned down in the Windows Volume Mixer. Open the player, play a song ' +
        'and run setup again so its volume can be restored. If you already raised it yourself, delete ' + journal);
}

const runVolumeHelper = (helper, mods) => spawnSync(helper, ['--restore-player-volume', mods], {windowsHide: true, timeout: 15000});

// A custom logo.png is applied by the metadata helper after the game closes. If that stopped between the game archive
// and the manifests, this file names both hashes (LogoPatch in RadioExtras.cs) and the record is completed here.
async function finishPendingLogo(layout, game) {
    if (!game) return;
    const pending = path.join(game, 'TheBigRadVIo-logo-pending.json');
    if (!exists(pending)) return;
    const sharedFile = ownerFile(game);
    assertUnredirectedPaths([pending, sharedFile, layout.journal]);
    let change = null;
    try { change = readJson(pending); } catch { /* An unreadable note is dropped; the hash checks still apply. */ }
    const valid = [change?.before, change?.after].every(value => /^[a-f0-9]{64}$/.test(value));
    const texture = path.join(game, ...stationTexture.split('/'));
    if (valid && exists(texture) && await hash(texture) === change.after) {
        for (const [file, record] of [[sharedFile, exists(sharedFile) ? readJson(sharedFile) : null], [layout.journal, layout.manifest]]) {
            if (record?.patched?.[stationTexture] !== change.before) continue;
            record.patched[stationTexture] = change.after;
            writeJson(file, record);
        }
    }
    fs.unlinkSync(pending);
}

function gameFiles(game, resourceList) {
    return resourceList.map(([name, original]) => ({
        name, original, file: path.join(game, ...name.split('/')),
        backup: path.join(game, ...name.split('/')) + '.thebigradvio-original',
    }));
}

export function recoveryPolicy(layout, game, resourceList = resources) {
    const managed = ['', 'bin'].map(folder => path.join(layout.root, folder, 'TheBigRadVIo-install.json'));
    const inis = layout.options.allowed.map(folder => path.join(folder, config));
    managed.push(...layout.options.allowed.flatMap(folder =>
        [legacyPlugin, plugin, visePlugin, config, ...helpers, ...logs].map(name => path.join(folder, name))));
    const originals = game ? gameFiles(game, resourceList) : [];
    if (game) managed.push(ownerFile(game), ...originals.map(item => item.file));
    return {managed, inis, originals};
}

// A pending marker is a lookup hint. The journal cannot establish the
// selected game or vouch for its own copy of the game resource hashes.
export async function authorizeRecoveryGame(layout, game, resourceList = resources) {
    const registered = layout.manifest?.game;
    assert(!registered || (typeof registered === 'string' && key(path.resolve(registered)) === key(game)),
        'The pending recovery does not match the registered game folder.');
    const targets = gameFiles(game, resourceList);
    assertUnredirectedPaths([game, layout.journal, pendingFile(layout.root),
        ...targets.flatMap(item => [item.file, item.backup])]);
    for (const {file, backup, original, name} of targets) {
        const backupEntry = fs.lstatSync(backup, {throwIfNoEntry: false});
        const fileEntry = fs.lstatSync(file, {throwIfNoEntry: false});
        assert(!backupEntry || backupEntry.isFile(), 'Invalid recovery resource: ' + backup);
        assert(!fileEntry || fileEntry.isFile(), 'Invalid recovery resource: ' + file);
        if (backupEntry && await hash(backup) === original) continue;
        const current = fileEntry && await hash(file);
        assert(current && (current === original || (registered && current === layout.manifest.patched?.[name])),
            'Cannot verify the game folder for the pending recovery: ' + game);
    }
}

async function verifyPatched(targets, patched, verifyBackups = true) {
    for (const item of targets) {
        if (verifyBackups)
            assert(exists(item.backup) && await hash(item.backup) === item.original, 'Original backup is missing or has changed: ' + item.backup);
        assert(exists(item.file) && await hash(item.file) === patched?.[item.name], 'Game resource was changed after installation: ' + item.file);
    }
}

function renderArtwork(backup, stage, mode, payload) {
    prepareWkttLogo(backup, path.join(payload, 'assets', artworkFiles[mode]), stage);
}

async function planArtworkChange(transaction, item, patched, mode, patchArtwork) {
    transaction.file(item.backup);
    await verifyPatched([item], patched);
    const stage = transaction.stage(item.file);
    const previous = patched[item.name];
    return async () => {
        await patchArtwork(item.backup, stage, mode);
        assert(await hash(item.backup) === item.original, 'The original artwork backup changed while preparing setup.');
        assert(await hash(item.file) === previous, 'Game resource was changed while preparing the station artwork.');
        const next = await hash(stage);
        transaction.move(item.file, transaction.hold(item.file), previous);
        transaction.move(stage, item.file, next);
        patched[item.name] = next;
    };
}

async function verifyRecoveredArtwork(transaction, targets, patched) {
    // The texture is verified separately by planArtworkChange. Verify the
    // other managed resource too before applying artwork to a recovered game.
    const others = targets.filter(item => item.name !== stationTexture);
    for (const item of others) {
        transaction.file(item.file);
        transaction.file(item.backup);
    }
    await verifyPatched(others, patched);
}

function validateOwners(shared) {
    // Old installers reject incomplete ownership records instead of assuming the known list is exhaustive.
    assert(Array.isArray(shared?.owners) && (shared.version === 2 || (shared.version === 1 && shared.owners.length)) &&
        shared.owners.every(owner => typeof owner === 'string' && path.isAbsolute(owner)) &&
        new Set(shared.owners.map(key)).size === shared.owners.length &&
        (shared.artworkMode === undefined || Object.hasOwn(artworkFiles, shared.artworkMode)),
        'Invalid shared game manifest.');
    return shared;
}

async function storeJson(transaction, filename, value, preparations) {
    const stage = transaction.stage(filename);
    if (exists(filename)) transaction.move(filename, transaction.hold(filename), await hash(filename));
    const content = JSON.stringify(value, null, 2) + '\n';
    preparations.push(() => fs.writeFileSync(stage, content, {flag: 'wx'}));
    return {stage, content};
}

async function verifiedFiles(mods, manifest, names, action) {
    const checked = {};
    for (const name of names) {
        const file = path.join(mods, name);
        assert(manifest.mods?.[name], 'Installation manifest does not identify ' + name);
        if (!exists(file) && action === 'uninstall') continue;
        const actual = await hash(file);
        // The earlier local audio fix replaced only the helper. Recognize that
        // exact, verified transition so this update can reconcile the manifest.
        const previousAudioFix = name === 'TheBigRadVIoAudio.exe' &&
            manifest.mods[name] === '3fa068b16e490aeb9b4044fc026cd302df7e833413dbe41b388f9034f9c855fd' &&
            actual === 'ae5d76dd059899f5947237d845879bb20fd687ada3d1c4de6fb382c0b1d31520';
        assert(actual === manifest.mods[name] || (action === 'update' && previousAudioFix),
            'Installed file was changed: ' + name + (previousAudioFix ? '. Update TheBigRadVIo first.' : ''));
        checked[name] = actual;
    }
    return checked;
}

export async function runSetup(action, layout, game, {
    payload = packageRoot, resourceList = resources, beforeCommit = () => requireStopped(layout.root), requestedLoader,
    artwork = stationArtwork,
    allowRecoveredArtwork = false,
    patchArtwork = (backup, stage, mode) => renderArtwork(backup, stage, mode, payload),
    runHelper = runVolumeHelper,
    patchResource = (item, stage) => item.name === 'data.rpf'
        ? prepareName(item.file, stage)
        : patchArtwork(item.file, stage, 'app'),
} = {}) {
    const {root, mods, journal, manifest} = layout;
    const loader = action === 'uninstall' ? layout.loader : selectLoader(layout, requestedLoader);
    if (action !== 'uninstall' && layout.legacyYtm?.length)
        throw new Error('A standalone YTMDesktop Spotify Radio variant is present: ' + layout.legacyYtm.join(', ') +
            '. Close the runner and remove that variant with its original installer before installing the unified edition.');
    const destination = layout.options.loaders[loader];
    const sameLoader = Boolean(manifest && loader === layout.loader);
    const targetMods = action === 'uninstall' || sameLoader ? mods : destination.mods;
    if (action !== 'uninstall') {
        assert(destination.available, 'Selected mod loader is unavailable (' + destination.reason + '): ' + loader);
        assert(!sameLoader || loaderAvailableAt(layout, loader, mods), 'The registered mod loader is unavailable at its installed path: ' + mods);
    }
    const transaction = new SetupTransaction(root, game);
    const preparations = [];
    let finalize = () => {};
    const pluginName = nameFor(loader);
    const installedPlugin = manifest?.mods?.[legacyPlugin] ? legacyPlugin : nameFor(layout.loader);
    verifyLayout(manifest ? layout : {...layout, mods: targetMods});
    if (action === 'install') assert(!manifest, 'TheBigRadVIo is already installed here.');
    else assert(manifest, 'No managed TheBigRadVIo installation found.');
    if (action === 'uninstall' || !sameLoader && manifest) restorePlayerVolume(mods, payload, runHelper);
    await finishPendingLogo(layout, game);
    const targets = game ? gameFiles(game, resourceList) : [];
    const sharedFile = game && ownerFile(game);
    const shared = sharedFile && exists(sharedFile) ? validateOwners(readJson(sharedFile)) : null;
    const patched = {};
    const addJson = async (file, value) => {
        const data = await storeJson(transaction, file, value, preparations);
        transaction.move(data.stage, file, hashText(data.content));
    };
    let artworkMessage = '';
    const refreshArtwork = async resourceHashes => {
        const item = targets.find(candidate => candidate.name === stationTexture);
        if (!item || resourceHashes[stationTexture] !== artwork.previous) return false;
        if (!exists(item.backup) || await hash(transaction.file(item.backup)) !== item.original) {
            artworkMessage = '\nThe previous station artwork was kept because the original backup could not be verified.';
            return false;
        }
        await verifyPatched([item], resourceHashes, false);
        const stage = transaction.stage(item.file);
        preparations.push(async () => {
            await patchResource({...item, file: item.backup}, stage);
            assert(await hash(stage) === artwork.current, 'The new station artwork archive failed verification.');
            assert(await hash(item.file) === artwork.previous, 'Game resource was changed while preparing the station artwork.');
        });
        transaction.move(item.file, transaction.hold(item.file), artwork.previous);
        transaction.move(stage, item.file, artwork.current);
        resourceHashes[stationTexture] = artwork.current;
        artworkMessage = '\nUpdated the station artwork and preserved the original backup.';
        return true;
    };
    if (action === 'install') {
        assert(game, 'Select the game resources folder.');
        if (shared) {
            assert(!shared.owners.map(key).includes(key(root)),
                'The runner installation manifest is missing, but this runner is registered in the shared game manifest.');
            await verifyPatched(targets, shared.patched, shared.version === 1);
            Object.assign(patched, shared.patched);
            await refreshArtwork(patched);
        } else {
            for (const item of targets) {
                assert(!exists(item.backup), 'An unregistered TheBigRadVIo backup already exists: ' + item.backup);
                assert(await hash(item.file) === item.original, 'Unsupported or modified game resource: ' + item.file);
            }
        }
        for (const name of [legacyPlugin, plugin, visePlugin, ...helpers, ...logs, ...legacyBinaries])
            assert(!exists(path.join(targetMods, name)), 'Previous TheBigRadVIo file in mods: ' + name);
        if (!exists(targetMods)) fs.mkdirSync(targetMods);
        const hashes = {};
        if (!shared) {
            const stages = targets.map(item => [item, transaction.stage(item.file)]);
            console.log('@stage:resources');
            finalize = async () => {
                for (const [item, stage] of stages) {
                    await patchResource(item, stage);
                    patched[item.name] = await hash(stage);
                    transaction.move(item.file, item.backup, item.original);
                    transaction.move(stage, item.file, patched[item.name]);
                }
            };
        }
        const queue = await stageBinaries(transaction, targetMods, [config, ...helpers, pluginName], payload, hashes, preparations);
        const appliedMode = artworkMode(shared?.artworkMode);
        const state = {version: 2, loader, game, modsFolder: relativeMods(root, targetMods),
            mods: hashes, patched, shared: true, artworkMode: appliedMode};
        // Register staging paths before patching either large resource.
        const ownerStage = transaction.stage(sharedFile), runnerStage = transaction.stage(journal);
        await transaction.execute(async () => {
            await finalize();
            queue();
            if (shared) transaction.move(sharedFile, transaction.hold(sharedFile), await hash(sharedFile));
            await stageJson(transaction, ownerStage, sharedFile,
                {version: shared?.version ?? 1, owners: [...(shared?.owners ?? []), root], patched, artworkMode: appliedMode});
            await stageJson(transaction, runnerStage, journal, state);
            for (const prepare of preparations) await prepare();
        }, beforeCommit);
        return 'Installed TheBigRadVIo.' + artworkMessage +
            (appliedMode !== 'app' ? '\n' + artworkDeferred : '');
    }
    const owners = shared?.owners ?? [];
    const recoveringOwners = Boolean(game && !owners.some(owner => key(owner) === key(root)));
    const recordedPatch = manifest.patched;
    if (shared)
        assert(targets.every(item => item.name === stationTexture ||
            shared.patched?.[item.name] === recordedPatch?.[item.name]),
            'The game and runner manifests record different resource hashes.');
    // Other runners can still hold an older artwork hash after one owner updates
    // the shared archive or applies a custom logo. The shared record is the one
    // checked against the archive. Every other hash must still match.
    const patchedByRunner = shared?.patched ?? recordedPatch;
    if (recoveringOwners) await verifyPatched(targets, patchedByRunner, false);
    const old = await verifiedFiles(mods, manifest, [installedPlugin, ...helpers], action);
    if (action === 'update') {
        const migrating = !sameLoader;
        const replaced = {...manifest, loader, modsFolder: relativeMods(root, targetMods), mods: {...manifest.mods}};
        delete replaced.mods[installedPlugin];
        for (const file of [legacyPlugin, plugin, visePlugin])
            if (file !== installedPlugin) assert(!exists(path.join(mods, file)), 'Another TheBigRadVIo adapter already exists: ' + file);
        if (migrating) {
            assert(nativeFolder(targetMods), 'Redirected destination mods folder: ' + targetMods);
            for (const file of [...helpers, 'TheBigRadVIoRouteRecovery.ini'])
                assert(!exists(path.join(targetMods, file)), 'Destination already contains a TheBigRadVIo file: ' + file);
            if (!exists(targetMods)) fs.mkdirSync(targetMods);
        }
        for (const [name, sha] of Object.entries(old)) {
            const file = path.join(mods, name);
            transaction.move(file, transaction.hold(file), sha);
        }
        if (migrating) {
            for (const name of logs) {
                const file = transaction.file(path.join(mods, name));
                if (exists(file)) transaction.move(file, transaction.hold(file), await hash(file));
            }
        }
        const iniMigration = migrating
            ? await stageMigratedConfig(transaction, mods, targetMods, replaced.mods, preparations, payload) : null;
        const queue = await stageBinaries(transaction, targetMods, [...helpers, pluginName], payload, replaced.mods, preparations);
        queue();
        replaced.patched = {...patchedByRunner};
        replaced.artworkMode = artworkMode(shared?.artworkMode ?? manifest.artworkMode);
        let switchArtwork = null, savedSource = null, sourceIni = null;
        if (game && soleArtworkOwner(shared, root)) {
            sourceIni = transaction.file(path.join(mods, config));
            if (exists(sourceIni)) {
                try { savedSource = readSourceSettings(sourceIni); } catch { /* Preserve unreadable legacy preferences. */ }
            }
            const desired = artworkMode(savedSource?.mode);
            if (savedSource && desired !== replaced.artworkMode) {
                if (shared.version === 2 && !allowRecoveredArtwork) {
                    artworkMessage = '\n' + recoveredArtworkDeferred;
                } else {
                    const texture = targets.find(item => item.name === stationTexture);
                    if (shared.version === 2) await verifyRecoveredArtwork(transaction, targets, shared.patched);
                    switchArtwork = await planArtworkChange(transaction, texture, replaced.patched, desired, patchArtwork);
                    replaced.artworkMode = desired;
                    artworkMessage = '\n' + artworkChanged;
                }
            }
        }
        const artworkUpdated = !switchArtwork && replaced.artworkMode === 'app' && await refreshArtwork(replaced.patched);
        if (recoveringOwners) {
            await addJson(sharedFile, {version: 2, owners: [...owners, root], patched: replaced.patched,
                artworkMode: replaced.artworkMode});
            replaced.shared = true;
            replaced.version = 2;
        } else if (artworkUpdated) {
            await addJson(sharedFile, {...shared, patched: replaced.patched, artworkMode: replaced.artworkMode});
        }
        let artworkOwnerStage, artworkRunnerStage;
        if (switchArtwork) {
            artworkOwnerStage = transaction.stage(sharedFile);
            artworkRunnerStage = transaction.stage(journal);
        } else {
            await addJson(journal, replaced);
        }
        await transaction.execute(async () => {
            for (const prepare of preparations) await prepare();
            if (switchArtwork) {
                await switchArtwork();
                transaction.move(sharedFile, transaction.hold(sharedFile), await hash(sharedFile));
                await stageJson(transaction, artworkOwnerStage, sharedFile,
                    {...shared, patched: replaced.patched, artworkMode: replaced.artworkMode});
                transaction.move(journal, transaction.hold(journal), await hash(journal));
                await stageJson(transaction, artworkRunnerStage, journal, replaced);
            }
        }, () => {
            beforeCommit();
            iniMigration?.verify();
            if (switchArtwork) assert(fs.readFileSync(sourceIni).equals(savedSource.original),
                'TheBigRadVIo.ini changed while preparing the station artwork. Try again.');
        });
        const updated = migrating ? 'Changed the mod loader and preserved your settings.' : 'Updated TheBigRadVIo and preserved your settings.';
        const registration = recoveringOwners
            ? '\nRecovered this runner registration. Shared resources and backups were kept because other owners may exist.' : '';
        const backup = iniMigration?.backup ? '\n' + iniBackupPrefix + iniMigration.backup : '';
        return updated + registration + backup + artworkMessage;
    }
    assert(game, 'Select a valid game resources folder.');
    const keep = owners.filter(owner => key(owner) !== key(root));
    const cannotRestore = recoveringOwners || shared.version === 2 ||
        (!keep.length && targets.some(item => !exists(item.backup)));
    if (keep.length || cannotRestore) {
        if (!recoveringOwners) await verifyPatched(targets, shared.patched, false);
        await addJson(sharedFile, {version: cannotRestore ? 2 : 1, owners: keep, patched: patchedByRunner,
            artworkMode: artworkMode(shared?.artworkMode ?? manifest.artworkMode)});
    } else {
        await verifyPatched(targets, shared.patched);
        for (const item of targets) {
            transaction.move(item.file, transaction.hold(item.file), shared.patched[item.name]);
            transaction.move(item.backup, item.file, item.original);
        }
        if (shared) transaction.move(sharedFile, transaction.hold(sharedFile), await hash(sharedFile));
    }
    for (const [name, sha] of Object.entries(old)) {
        const file = path.join(mods, name);
        transaction.move(file, transaction.hold(file), sha);
    }
    for (const name of [config, ...logs]) {
        const file = path.join(mods, name);
        if (!exists(file)) continue;
        const sha = await hash(file);
        if (name !== config || sha === manifest.mods?.[config]) transaction.move(file, transaction.hold(file), sha);
    }
    transaction.move(journal, transaction.hold(journal), await hash(journal));
    await transaction.execute(async () => {
        for (const prepare of preparations) await prepare();
    }, beforeCommit);
    if (cannotRestore) return 'Uninstalled this runner only. Shared resources and backups were kept because ownership or original backups could not be verified.';
    return keep.length ? 'Uninstalled. The game patch is still used by another runner.' : 'Uninstalled. Restored both original game resources.';
}

async function stageBinaries(transaction, mods, names, payload, hashes, preparations) {
    const staged = [];
    for (const name of names) {
        const file = path.join(mods, name);
        if (name === config && exists(file)) continue;
        const source = path.join(payload, 'mods', name);
        const stage = transaction.stage(file);
        hashes[name] = await hash(source);
        staged.push({stage, file, hash: hashes[name]});
        preparations.push(() => fs.copyFileSync(source, stage, fs.constants.COPYFILE_EXCL));
    }
    return () => staged.forEach(item => transaction.move(item.stage, item.file, item.hash));
}

function hashText(content) { return createHash('sha256').update(content).digest('hex'); }

async function stageJson(transaction, stage, file, value) {
    const content = JSON.stringify(value, null, 2) + '\n';
    fs.writeFileSync(stage, content, {flag: 'wx'});
    transaction.move(stage, file, hashText(content));
}

async function audioTool() {
    const source = exists(path.join(packageRoot, 'audio-setup.mjs')) ? './audio-setup.mjs' : './installer/src/audio-setup.mjs';
    return import(source);
}

function readMusicSettings(bytes) {
    if (bytes.length >= 2 && bytes[0] === 0xff && bytes[1] === 0xfe)
        return new TextDecoder('utf-16le', {fatal: true}).decode(bytes);
    if (bytes.length >= 2 && bytes[0] === 0xfe && bytes[1] === 0xff)
        return new TextDecoder('utf-16be', {fatal: true}).decode(bytes);
    try {
        return new TextDecoder('utf-8', {fatal: true}).decode(bytes);
    } catch (error) {
        if (bytes[0] === 0xef && bytes[1] === 0xbb && bytes[2] === 0xbf) throw error;
    }

    // Old Win32 profile files without a BOM can use the machine's ANSI code page.
    // Use the Windows encoding with strict decoding instead of replacing old characters.
    const decode = [
        '$ErrorActionPreference = "Stop"',
        '$bytes = [Convert]::FromBase64String([Console]::In.ReadToEnd())',
        '$encoding = [Text.Encoding]::GetEncoding([Text.Encoding]::Default.CodePage, [Text.EncoderFallback]::ExceptionFallback, [Text.DecoderFallback]::ExceptionFallback)',
        '$text = $encoding.GetString($bytes)',
        '[Console]::Write([Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($text)))',
    ].join('\n');
    const result = spawnSync(path.join(process.env.SystemRoot, 'System32', 'WindowsPowerShell', 'v1.0', 'powershell.exe'),
        ['-NoProfile', '-NonInteractive', '-Command', decode],
        {input: bytes.toString('base64'), encoding: 'ascii', windowsHide: true, maxBuffer: Math.max(65536, 4 * bytes.length)});
    assert(result.status === 0 && result.stdout, 'Could not read the existing TheBigRadVIo.ini encoding. Settings were preserved.');
    return Buffer.from(result.stdout, 'base64').toString('utf16le');
}

function readSourceSettings(ini) {
    const original = fs.readFileSync(ini);
    const contents = readMusicSettings(original);
    assert(!contents.includes('\u0000'), 'Could not read the existing TheBigRadVIo.ini encoding. Settings were preserved.');
    const eol = contents.includes('\r\n') ? '\r\n' : '\n';
    const lines = contents.split(/\r?\n/);
    const start = lines.findIndex(line => /^\s*\[Source\]\s*$/i.test(line));
    let end = start < 0 ? 0 : start + 1;
    while (end < lines.length && !/^\s*\[/.test(lines[end])) ++end;
    const source = start < 0 ? [] : lines.slice(start + 1, end);
    const value = pattern => source.find(line => pattern.test(line))
        ?.replace(/^[^=]*=/, '').trim().replace(/^(['"])(.*)\1$/, '$2');
    const rawMode = (value(/^\s*Mode\s*=/i) ?? 'app').toLowerCase();
    const mode = {spotify: 'app', 'ytm-rs': 'ytmrs', 'youtube-music-desktop': 'ytmdesktop', local: 'folder'}[rawMode] ?? rawMode;
    return {original, lines, eol, start, end, source, mode,
        folder: value(/^\s*Folder\s*=/i) ?? ''};
}

function existingMusicFolder(folder) {
    const expanded = folder.replace(/%([^%]+)%/g, (variable, name) => process.env[name] ?? variable);
    if (!path.isAbsolute(expanded) || /[\r\n]/.test(expanded)) return null;
    try { return fs.statSync(expanded).isDirectory() ? fs.realpathSync(expanded) : null; }
    catch (error) {
        if (error.code === 'ENOENT' || error.code === 'ENOTDIR' || error.code === 'EACCES' || error.code === 'EPERM') return null;
        throw error;
    }
}

export async function configureSource(layout, mode, folder, beforeCommit = () => requireStopped(layout.root), {
    resourceList = resources,
    allowRecoveredArtwork = false,
    patchArtwork = (backup, stage, source) => renderArtwork(backup, stage, source, packageRoot),
    reportArtwork = () => {},
} = {}) {
    assert(!layout.pending, 'Recover the previous setup operation first.');
    assert(layout.manifest, 'Install TheBigRadVIo first.');
    assert(mode === 'app' || mode === 'folder' || mode === 'ytmdesktop' || mode === 'ytmrs',
        'Choose Spotify, local music, YTMDesktop or ytm-rs.');
    assert(folder == null || mode === 'folder', 'A music folder can only be selected in local music mode.');
    verifyLayout(layout);
    const ini = path.join(layout.mods, config);
    const settings = readSourceSettings(ini);
    const {original, lines, eol, start, end, source} = settings;
    const selected = mode === 'folder' ? existingMusicFolder(folder ?? settings.folder) : null;
    assert(mode !== 'folder' || selected, 'Choose an existing music folder.');
    let game = layout.manifest.game || null;
    if (game) {
        assert(path.isAbsolute(game), 'Invalid registered game folder.');
        assertUnredirectedPaths([game]);
        game = fs.realpathSync(game);
    }
    let transaction = new SetupTransaction(layout.root, game);
    await finishPendingLogo(layout, game);
    const sharedFile = game && transaction.file(ownerFile(game));
    const shared = sharedFile && exists(sharedFile) ? validateOwners(readJson(sharedFile)) : null;
    const currentArtwork = artworkMode(shared?.artworkMode ?? layout.manifest.artworkMode);
    let switchArtwork = null, patched = null, sharedStage, runnerStage;
    if (mode !== currentArtwork) {
        const soleOwner = soleArtworkOwner(shared, layout.root);
        if (soleOwner && (shared.version === 1 || allowRecoveredArtwork)) {
            const targets = gameFiles(game, resourceList);
            const target = targets.find(item => item.name === stationTexture);
            assert(shared.patched?.['data.rpf'] === layout.manifest.patched?.['data.rpf'],
                'The game and runner manifests record different resource hashes.');
            patched = {...shared.patched};
            if (shared.version === 2) await verifyRecoveredArtwork(transaction, targets, patched);
            switchArtwork = await planArtworkChange(transaction, target, patched, mode, patchArtwork);
            sharedStage = transaction.stage(sharedFile);
            runnerStage = transaction.stage(layout.journal);
        } else {
            reportArtwork(soleOwner ? recoveredArtworkDeferred : artworkDeferred);
        }
    }
    const changeIni = folder != null || mode !== settings.mode;
    if (!switchArtwork && !changeIni) {
        beforeCommit();
        return selected;
    }

    if (changeIni && folder != null) {
        const body = source.filter(line => !/^\s*(Mode|Folder)\s*=/i.test(line));
        if (start < 0) lines.push('[Source]', 'Mode=folder', 'Folder=' + selected);
        else lines.splice(start + 1, end - start - 1, 'Mode=folder', 'Folder=' + selected, ...body);
    } else if (changeIni) {
        const modeLine = source.findIndex(line => /^\s*Mode\s*=/i.test(line));
        if (start < 0) lines.push('[Source]', 'Mode=' + mode);
        else if (modeLine < 0) lines.splice(start + 1, 0, 'Mode=' + mode);
        else lines[start + 1 + modeLine] = source[modeLine].replace(/^(\s*Mode\s*=\s*).*$/i, '$1' + mode);
    }
    if (!switchArtwork && game) transaction = new SetupTransaction(layout.root, null);
    const safeIni = transaction.file(ini);
    let stage, updated;
    if (changeIni) {
        stage = transaction.stage(safeIni);
        // Win32 profile reads require the UTF-16LE BOM for arbitrary Windows paths.
        updated = Buffer.from('\uFEFF' + lines.join(eol), 'utf16le');
        transaction.move(safeIni, transaction.hold(safeIni), hashText(original));
        transaction.move(stage, safeIni, hashText(updated));
    }
    await transaction.execute(async () => {
        if (stage) fs.writeFileSync(stage, updated, {flag: 'wx'});
        if (switchArtwork) {
            await switchArtwork();
            transaction.move(sharedFile, transaction.hold(sharedFile), await hash(sharedFile));
            await stageJson(transaction, sharedStage, sharedFile, {...shared, patched, artworkMode: mode});
            transaction.move(layout.journal, transaction.hold(layout.journal), await hash(layout.journal));
            await stageJson(transaction, runnerStage, layout.journal, {...layout.manifest, patched, artworkMode: mode});
        }
    }, () => {
        beforeCommit();
        assert(fs.readFileSync(ini).equals(original), 'TheBigRadVIo.ini changed while saving. Try again.');
    });
    if (switchArtwork) reportArtwork(artworkChanged);
    return selected;
}

export async function configureMusicFolder(layout, folder, beforeCommit, options) {
    assert(folder, 'Choose an existing music folder.');
    return configureSource(layout, 'folder', folder, beforeCommit, options);
}

const ytmPreferenceSources = Object.freeze({
    ytmdesktop: {name: 'YTMDesktop', section: 'YTMDesktop'},
    ytmrs: {name: 'ytm-rs', section: 'YTMRs'},
});

export async function configureYtmPreferences(layout, autoplay, popups, beforeCommit = () => requireStopped(layout.root), masterVolume = null) {
    assert(!layout.pending, 'Recover the previous setup operation first.');
    assert(layout.manifest, 'Install TheBigRadVIo first.');
    verifyLayout(layout);
    const ini = path.join(layout.mods, config);
    const settings = readSourceSettings(ini);
    const source = ytmPreferenceSources[settings.mode];
    assert(source, 'Select YTMDesktop or ytm-rs before changing its preferences.');
    const {original, lines, eol} = settings;
    const values = {AutoPlayOnTune: autoplay ? '1' : '0', Popups: popups ? '1' : '0'};
    if (masterVolume != null) {
        assert(Number.isInteger(masterVolume) && masterVolume >= 0 && masterVolume <= 200,
            `${source.name} master volume must be between 0 and 200 percent.`);
        values.MasterVolume = String(masterVolume);
    }
    const sectionPattern = new RegExp(`^\\s*\\[${source.section}\\]\\s*$`, 'i');
    const start = lines.findIndex(line => sectionPattern.test(line));
    if (start < 0) {
        lines.push('', `[${source.section}]`, ...Object.entries(values).map(([key, value]) => `${key}=${value}`));
    } else {
        let end = start + 1;
        while (end < lines.length && !/^\s*\[/.test(lines[end])) ++end;
        for (const [key, value] of Object.entries(values)) {
            const index = lines.findIndex((line, i) => i > start && i < end && new RegExp(`^\\s*${key}\\s*=`, 'i').test(line));
            if (index >= 0) lines[index] = lines[index].replace(/^(\s*[^=]*=\s*).*$/, `$1${value}`);
            else lines.splice(end++, 0, `${key}=${value}`);
        }
    }
    const transaction = new SetupTransaction(layout.root, null);
    const stage = transaction.stage(ini);
    const updated = Buffer.from('\uFEFF' + lines.join(eol), 'utf16le');
    transaction.move(ini, transaction.hold(ini), hashText(original));
    transaction.move(stage, ini, hashText(updated));
    await transaction.execute(() => fs.writeFileSync(stage, updated, {flag: 'wx'}), () => {
        beforeCommit();
        assert(fs.readFileSync(ini).equals(original), `TheBigRadVIo.ini changed while saving ${source.name} preferences.`);
    });
}

export async function configureYtmOptions(layout, input, beforeCommit) {
    const values = String(input ?? '').split(',');
    let source = 'YTMDesktop';
    try {
        const settings = readSourceSettings(path.join(layout.mods, config));
        if (settings.mode === 'ytmrs') source = 'ytm-rs';
    } catch { /* Preserve the legacy validation message for unreadable settings. */ }
    assert((values.length === 2 || values.length === 3) &&
        values.slice(0, 2).every(value => value === '0' || value === '1') &&
        (values.length === 2 || /^\d{1,3}$/.test(values[2]) && Number(values[2]) <= 200),
        `Invalid ${source} preference values.`);
    const volume = values.length === 3 ? Number(values[2]) : null;
    return configureYtmPreferences(layout, values[0] === '1', values[1] === '1', beforeCommit, volume);
}

async function main() {
    const args = process.argv.slice(2);
    const consent = '--allow-recovered-artwork';
    const allowRecoveredArtwork = args.includes(consent);
    const [action, argument = '.', gameArg] = args.filter(arg => !arg.startsWith('--loader=') && arg !== consent);
    const requestedLoader = args.find(arg => arg.startsWith('--loader='))?.slice('--loader='.length);
        assert(['install', 'update', 'uninstall', 'status', 'recover', 'audio', 'verify-audio', 'scan-audio', 'diagnose', 'folder', 'source', 'ytm-options'].includes(action),
        'Usage: node Install.mjs install|update|uninstall|recover|status|audio|folder|source <runner folder> [folder or source mode] [--loader=auto|vicehook|vise]');
    const layout = installationLayout(argument);
    const {root, mods, journal, manifest, loader, viceHook, vise, pending} = layout;
    if (action === 'status') {
        let sourceMode = 'app', musicFolder = null, ytmAutoplay = false, ytmPopups = false, ytmMasterVolume = 100;
        const ini = path.join(mods, layout.legacy ? legacyNames.config : config);
        if (manifest && exists(ini)) {
            try {
                const settings = readSourceSettings(ini);
                sourceMode = settings.mode;
                musicFolder = existingMusicFolder(settings.folder);
                const preferenceSection = settings.mode === 'ytmrs' ? 'YTMRs' : 'YTMDesktop';
                const sectionPattern = new RegExp(`^\\s*\\[${preferenceSection}\\]\\s*$`, 'i');
                const section = settings.lines.findIndex(line => sectionPattern.test(line));
                const end = section < 0 ? section : settings.lines.findIndex((line, i) => i > section && /^\s*\[/.test(line));
                const values = section < 0 ? [] : settings.lines.slice(section + 1, end < 0 ? undefined : end);
                const enabled = key => values.some(line => new RegExp(`^\\s*${key}\\s*=\\s*1\\s*(?:;.*)?$`, 'i').test(line));
                ytmAutoplay = enabled('AutoPlayOnTune');
                ytmPopups = enabled('Popups');
                const master = values.find(line => /^\s*MasterVolume\s*=/i.test(line))
                    ?.replace(/^[^=]*=/, '').split(';', 1)[0].trim().replace(/^(['"])(.*)\1$/, '$2');
                if (master && /^[+-]?(?:\d+\.?\d*|\.\d+)(?:e[+-]?\d+)?$/i.test(master)) {
                    const parsedMaster = Number(master);
                    if (Number.isFinite(parsedMaster)) ytmMasterVolume = Math.round(Math.min(200, Math.max(0, parsedMaster)));
                }
            } catch { sourceMode = null; }
        }
        let artworkOwnershipIncomplete = false;
        if (manifest?.game && path.isAbsolute(manifest.game)) {
            const file = exists(ownerFile(manifest.game)) ? ownerFile(manifest.game) : path.join(manifest.game, legacyNames.owners);
            try {
                assertUnredirectedPaths([file]);
                if (exists(file)) {
                    const shared = validateOwners(readJson(file));
                    artworkOwnershipIncomplete = shared.version === 2 && soleArtworkOwner(shared, root);
                }
            } catch { /* The mutation commands verify ownership under the game lock. */ }
        }
        console.log(JSON.stringify({root, mods, loader, legacy: Boolean(layout.legacy), viceHook, vise, installed: Boolean(manifest), legacyYtm: layout.legacyYtm,
            loaders: layout.options.loaders, installedLoaderAvailable: Boolean(manifest && loaderAvailableAt(layout, loader, mods)),
            game: pending || manifest?.game || readGamePath(root),
            sourceMode, musicFolder, ytmAutoplay, ytmPopups, ytmMasterVolume,
            artworkMode: artworkMode(manifest?.artworkMode), artworkOwnershipIncomplete,
            pending: Boolean(pending || exists(path.join(root, 'TheBigRadVIo-transaction.json')))}));
        return;
    }
    if (action === 'diagnose') {
        const {collectDiagnostics} = await audioTool();
        console.log(JSON.stringify(collectDiagnostics(packageRoot, root, mods, journal), null, 2));
        return;
    }
    if (action === 'scan-audio') {
        const {runAudioCheck} = await audioTool();
        const probe = runAudioCheck(packageRoot, mods, '--inventory');
        if (probe.stdout) console.log(probe.stdout.trim());
        assert(probe.status === 0, probe.error?.message ?? 'Could not inspect Windows audio.');
        return;
    }
    assertUnredirectedPaths([path.resolve(argument)]);
    requireStopped(root);
    console.log('@stage:checks');
    const reportRecoveredIniBackup = plan => {
        for (const {to} of plan.moves)
            if (/^TheBigRadVIo\.ini\.backup-[0-9a-f-]{36}\.bak$/.test(path.basename(to))) console.log(iniBackupPrefix + to);
    };
    await withLock(root, async () => {
        if (await SetupTransaction.recover(root, null, recoveryPolicy(layout, null), reportRecoveredIniBackup))
            console.log('Recovered the previous runner transaction.');
        const current = installationLayout(root);
        const sourceChange = action === 'folder' || action === 'source';
        assert(!current.legacy || ['update', 'uninstall', 'recover'].includes(action), 'This runner has an older version. Click Update first.');
        if (action === 'ytm-options') {
            await configureYtmOptions(current, gameArg);
            console.log(`${readSourceSettings(path.join(current.mods, config)).mode === 'ytmrs' ? 'ytm-rs' : 'YTMDesktop'} preferences saved.`);
            return;
        }
        const target = current.pending || current.manifest?.game ||
            (!sourceChange && (gameArg || readGamePath(root)));
        if (action === 'audio' || action === 'verify-audio') {
            assert(!current.pending, 'Recover the previous setup operation first.');
            assert(current.manifest, 'Install TheBigRadVIo first.');
            const helper = path.join(current.mods, 'TheBigRadVIoAudio.exe');
            assert(await hash(helper) === current.manifest.mods['TheBigRadVIoAudio.exe'], 'Installed audio helper was changed.');
            if (exists(path.join(packageRoot, 'audio-check.exe'))) {
                const {runAudioCheck} = await audioTool();
                console.log('@stage:audio');
                const confirm = action === 'audio';
                if (confirm) {
                    const bundledHelper = path.join(packageRoot, 'mods', 'TheBigRadVIoAudio.exe');
                    assert(await hash(bundledHelper) === current.manifest.mods['TheBigRadVIoAudio.exe'],
                        'Update TheBigRadVIo before confirming the output with this installer.');
                }
                const result = runAudioCheck(packageRoot, current.mods, action === 'verify-audio' ? '--preview' : '--confirm');
                if (result.stdout) console.log(result.stdout.trim());
                assert(result.status === 0, result.error?.message ?? 'The Spotify audio check did not pass.');
                if (confirm) {
                    // Windows stores mixer assignments by application. Check the installed
                    // helper's identity after confirming the route with the independent probe.
                    const output = spawnSync(helper, ['--repair-playback-output'], {windowsHide: true, timeout: 10000});
                    if (output.status !== 0) console.log('AudioCheck status=35 hr=00000000 played=0');
                    assert(output.status === 0, output.error?.message ?? 'Could not reset the conflicting TheBigRadVIo playback output.');
                }
            } else {
                assert(action === 'audio', 'The standalone audio preview is available in the graphical setup.');
                const result = spawnSync(helper, ['--confirm-silent-route'], {windowsHide: true});
                assert(result.status === 0, result.error?.message ?? 'Could not confirm the Spotify output.');
            }
            return;
        }
        if (target) assertUnredirectedPaths([path.resolve(target)]);
        const game = target && exists(target) ? fs.realpathSync(target) : null;
        assert(game || action === 'update' || action === 'recover', 'Select a valid game resources folder.');
        assert(!current.pending || game, 'The game folder for the interrupted transaction is unavailable.');
        const gameJournal = game && new SetupTransaction(root, game).journal;
        const hasGameRecovery = () => game && (current.pending || fs.lstatSync(gameJournal, {throwIfNoEntry: false}));
        const prechecked = Boolean(hasGameRecovery());
        if (prechecked) await authorizeRecoveryGame(current, game);
        const operation = async () => {
            if (!prechecked && hasGameRecovery()) await authorizeRecoveryGame(current, game);
            if (game && await SetupTransaction.recover(root, game, recoveryPolicy(current, game), reportRecoveredIniBackup)) {
                console.log('Recovered the previous game transaction. Refresh the installation status.');
                return;
            }
            if (current.pending && exists(pendingFile(root))) fs.unlinkSync(pendingFile(root));
            if (action === 'recover') return;
            if (sourceChange) {
                const layout = installationLayout(root);
                const artwork = [];
                const options = {allowRecoveredArtwork, reportArtwork: message => artwork.push(message)};
                const selected = action === 'folder'
                    ? await configureMusicFolder(layout, gameArg, undefined, options)
                    : await configureSource(layout, gameArg, undefined, undefined, options);
                if (selected) console.log(selected);
                else {
                    const savedMode = readSourceSettings(path.join(current.mods, config)).mode;
                    console.log(savedMode === 'ytmdesktop' ? 'YTMDesktop selected.' :
                        savedMode === 'ytmrs' ? 'ytm-rs selected.' : 'Spotify desktop selected.');
                }
                for (const message of artwork) console.log(message);
                return;
            }
            console.log('@stage:' + (action === 'uninstall' ? 'restore' : 'files'));
            console.log(await upgradeSetup(action, installationLayout(root), game, {requestedLoader, allowRecoveredArtwork}));
        };
        if (game && key(root) !== key(game)) await withLock(game, operation);
        else await operation();
    });
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url))
    main().catch(error => { console.error(error.message); process.exitCode = 1; });
