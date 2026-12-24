import fs from 'node:fs';
import path from 'node:path';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { deflateSync, inflateSync } from 'node:zlib';
import { prepareWkttLogo } from './prepare-wktt-logo.mjs';
import { createHash } from 'node:crypto';
import { fileURLToPath } from 'node:url';
import { authorizeRecoveryGame, configureMusicFolder, configureSource, configureYtmPreferences, configureYtmOptions,
    installationLayout, readGamePath, recoveryPolicy, runSetup, upgradeSetup } from '../Install.mjs';
import { digest, SetupTransaction, withLock } from './setup-transaction.mjs';

const project = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const fixtures = path.join(project, 'build');
fs.mkdirSync(fixtures, {recursive: true});
const resourceNames = ['data.rpf', 'data/ttdb/ui/ttdb_ui.ttpf'];
const files = ['zTheBigRadVIo.dll', 'TheBigRadVIoVise.asi', 'TheBigRadVIoAudio.exe', 'TheBigRadVIoMetadata.exe', 'TheBigRadVIo.ini'];

function paths(root) {
    return {root, game: path.join(root, 'game'), payload: path.join(root, 'payload'),
        vice: path.join(root, 'vice'), vise: path.join(root, 'vise')};
}

function makeDll(file, machine = 0x8664) {
    const pe = Buffer.alloc(128);
    pe.writeUInt16LE(0x5a4d, 0);
    pe.writeUInt32LE(64, 60);
    pe.writeUInt32LE(0x4550, 64);
    pe.writeUInt16LE(machine, 68);
    pe.writeUInt16LE(0x2000, 86);
    pe.writeUInt16LE(0x20b, 88);
    fs.writeFileSync(file, pe);
}

async function create(root) {
    const fixture = paths(root);
    for (const folder of [path.join(fixture.game, 'data/ttdb/ui'), path.join(fixture.payload, 'mods'),
        path.join(fixture.vice, 'mods'), path.join(fixture.vise, 'bin/vise/plugins')])
        fs.mkdirSync(folder, {recursive: true});
    makeDll(path.join(fixture.vice, 'mods/ViceHook.dll'));
    makeDll(path.join(fixture.vise, 'bin/vise/vise_core.dll'));
    for (const name of files) fs.writeFileSync(path.join(fixture.payload, 'mods', name), name + ' fixture');
    for (const name of resourceNames) fs.writeFileSync(path.join(fixture.game, name), name + ' original fixture');
    return fixture;
}

async function settings(fixture) {
    return {
        payload: fixture.payload,
        resourceList: await Promise.all(resourceNames.map(async name => [name,
            await digest(path.join(fixture.game, name + (fs.existsSync(path.join(fixture.game, name + '.thebigradvio-original')) ?
                '.thebigradvio-original' : '')))])),
        beforeCommit() {},
        patchResource(item, stage) { fs.writeFileSync(stage, 'patched: ' + item.name, {flag: 'wx'}); },
        patchArtwork(backup, stage, mode) { fs.writeFileSync(stage, 'artwork: ' + mode, {flag: 'wx'}); },
    };
}

async function test(fixture) {
    const options = await settings(fixture);
    const first = installationLayout(fixture.vice);
    const second = installationLayout(fixture.vise);
    assert.equal(first.loader, 'vicehook');
    assert.equal(second.loader, 'vise');
    await runSetup('install', first, fixture.game, options);
    const patched = fs.readFileSync(path.join(fixture.game, 'data.rpf'), 'utf8');
    const settingsPath = path.join(first.mods, 'TheBigRadVIo.ini');
    fs.appendFileSync(settingsPath, '; fixture customization');
    const personalHash = await digest(settingsPath);
    await runSetup('install', second, fixture.game, {...options, patchResource() { throw Error('Shared patch applied twice'); }});
    assert.deepEqual(JSON.parse(fs.readFileSync(path.join(fixture.game, 'TheBigRadVIo-game.json'))).owners, [fixture.vice, fixture.vise]);
    const updateFile = path.join(fixture.payload, 'mods', 'zTheBigRadVIo.dll');
    fs.appendFileSync(updateFile, 'latest');
    await runSetup('update', installationLayout(fixture.vice), fixture.game, options);
    assert.equal(await digest(path.join(first.mods, 'zTheBigRadVIo.dll')), await digest(updateFile));
    assert.equal(await digest(settingsPath), personalHash);
    fs.writeFileSync(path.join(fixture.game, 'data.rpf'), 'another mod changed it');
    await assert.rejects(runSetup('uninstall', installationLayout(fixture.vice), fixture.game, options), /changed after installation/);
    fs.writeFileSync(path.join(fixture.game, 'data.rpf'), patched);
    await runSetup('uninstall', installationLayout(fixture.vice), fixture.game, options);
    assert.equal(await digest(settingsPath), personalHash);
    assert.equal(fs.readFileSync(path.join(fixture.game, 'data.rpf'), 'utf8'), patched);
    await runSetup('uninstall', installationLayout(fixture.vise), fixture.game, options);
    for (const [name, sha] of options.resourceList)
        assert.equal(await digest(path.join(fixture.game, name)), sha);
}

async function artworkUpgrade(fixture) {
    const options = await settings(fixture);
    const first = () => installationLayout(fixture.vice);
    const second = () => installationLayout(fixture.vise);
    const name = resourceNames[1];
    const texture = path.join(fixture.game, name);
    const original = texture + '.thebigradvio-original';
    const gameManifest = path.join(fixture.game, 'TheBigRadVIo-game.json');
    await runSetup('install', first(), fixture.game, options);
    await runSetup('install', second(), fixture.game, options);
    const old = await digest(texture);
    const newBytes = Buffer.from('new branded texture');
    const next = createHash('sha256').update(newBytes).digest('hex');
    const upgraded = {...options, artwork: {previous: old, current: next}};
    const patchResource = (item, stage) => {
        assert.equal(item.file, original);
        assert.equal(item.name, name);
        fs.writeFileSync(stage, newBytes, {flag: 'wx'});
    };
    const before = await digest(original);
    const unrelated = await digest(path.join(fixture.game, resourceNames[0]));
    const ini = path.join(first().mods, 'TheBigRadVIo.ini');
    fs.appendFileSync(ini, '\n[PersonalRadio]\nEnabled=0\n');
    const iniHash = await digest(ini);
    const oldBytes = fs.readFileSync(texture);
    const originalBytes = fs.readFileSync(original);
    fs.appendFileSync(texture, ' foreign edit');
    await assert.rejects(runSetup('update', first(), fixture.game, {...upgraded, patchResource}), /Game resource was changed/);
    fs.writeFileSync(texture, oldBytes);
    fs.unlinkSync(original);
    assert.match(await runSetup('update', first(), fixture.game, {...upgraded, patchResource}),
        /original backup could not be verified/);
    assert.equal(await digest(texture), old);
    fs.writeFileSync(original, originalBytes);
    await assert.rejects(runSetup('update', first(), fixture.game, {...upgraded, patchResource(item, stage) {
        fs.writeFileSync(stage, 'incorrect artwork', {flag: 'wx'});
    }}), /new station artwork archive failed verification/);
    assert.equal(await digest(texture), old);
    assert.equal(JSON.parse(fs.readFileSync(gameManifest, 'utf8')).patched[name], old);
    assert.match(await runSetup('update', first(), fixture.game, {...upgraded, patchResource}), /Updated the station artwork/);
    assert.equal(await digest(texture), next);
    assert.equal(await digest(original), before);
    assert.equal(await digest(ini), iniHash);
    assert.equal(await digest(path.join(fixture.game, resourceNames[0])), unrelated);
    assert.equal(first().manifest.patched[name], next);
    assert.equal(second().manifest.patched[name], old);
    await runSetup('update', second(), fixture.game, {...upgraded, patchResource() { throw new Error('Already upgraded'); }});
    assert.equal(second().manifest.patched[name], next);
    await runSetup('uninstall', second(), fixture.game, upgraded);
    assert.equal(await digest(texture), next);
    await runSetup('uninstall', first(), fixture.game, upgraded);
    for (const [filename, sha] of options.resourceList) assert.equal(await digest(path.join(fixture.game, filename)), sha);
}

function addVise(runner) {
    const load = path.join(runner, 'plugins');
    fs.mkdirSync(load, {recursive: true});
    makeDll(path.join(runner, 'vise_core.dll'));
    makeDll(path.join(runner, 'xinput1_4.dll'));
    return load;
}

async function missingOwnership(fixture, removeRecord) {
    const options = await settings(fixture);
    const ownerFile = path.join(fixture.game, 'TheBigRadVIo-game.json');
    const first = () => installationLayout(fixture.vice);
    const second = () => installationLayout(fixture.vise);
    await runSetup('install', first(), fixture.game, options);
    await runSetup('install', second(), fixture.game, options);
    const ownerRecord = JSON.parse(fs.readFileSync(ownerFile, 'utf8'));
    const sharedFiles = resourceNames.flatMap(name =>
        [path.join(fixture.game, name), path.join(fixture.game, name + '.thebigradvio-original')]);
    const expected = await Promise.all(sharedFiles.map(digest));
    const originalIni = path.join(first().mods, 'TheBigRadVIo.ini');
    fs.appendFileSync(originalIni, '; retain selected music');
    const iniHash = await digest(originalIni);
    if (removeRecord) fs.unlinkSync(ownerFile);
    else fs.writeFileSync(ownerFile, JSON.stringify({...ownerRecord, owners: [fixture.vise]}));
    const destination = addVise(fixture.vice);
    const update = () => runSetup('update', first(), fixture.game, {...options, requestedLoader:'vise'});
    const original = fs.readFileSync(sharedFiles[0]);
    fs.appendFileSync(sharedFiles[0], ' foreign edit');
    await assert.rejects(update, /Game resource was changed/);
    fs.writeFileSync(sharedFiles[0], original);
    assert.match(await update(), /Recovered this runner registration/);
    const recovered = () => JSON.parse(fs.readFileSync(ownerFile, 'utf8'));
    assert.equal(recovered().version, 2);
    assert.deepEqual(recovered().owners, removeRecord ? [fixture.vice] : [fixture.vise, fixture.vice]);
    assert.equal(await digest(path.join(destination, 'TheBigRadVIo.ini')), iniHash);
    assert.match(await runSetup('uninstall', first(), fixture.game, options), /Uninstalled this runner only/);
    assert.equal(await digest(path.join(destination, 'TheBigRadVIo.ini')), iniHash);
    assert(existsMod(second(), 'TheBigRadVIoVise.asi'));
    assert.match(await runSetup('uninstall', second(), fixture.game, options), /Uninstalled this runner only/);
    assert.equal(recovered().version, 2);
    assert.deepEqual(recovered().owners, []);
    assert.deepEqual(await Promise.all(sharedFiles.map(digest)), expected);
    await runSetup('install', second(), fixture.game, options);
    assert.equal(recovered().version, 2);
    assert.match(await runSetup('uninstall', second(), fixture.game, options), /Uninstalled this runner only/);
    assert.deepEqual(await Promise.all(sharedFiles.map(digest)), expected);
}

function existsMod(layout, filename) {
    return fs.existsSync(path.join(layout.mods, filename));
}

async function missingBackup(fixture) {
    const options = await settings(fixture);
    const runner = () => installationLayout(fixture.vice);
    await runSetup('install', runner(), fixture.game, options);
    const resource = path.join(fixture.game, resourceNames[0]);
    const otherBackup = path.join(fixture.game, resourceNames[1] + '.thebigradvio-original');
    const expected = await Promise.all([resource, otherBackup].map(digest));
    fs.unlinkSync(resource + '.thebigradvio-original');
    assert.match(await runSetup('uninstall', runner(), fixture.game, options), /Uninstalled this runner only/);
    assert.deepEqual(await Promise.all([resource, otherBackup].map(digest)), expected);
    assert(!existsMod(runner(), 'zTheBigRadVIo.dll'));
}

async function selectionAndMigration(fixture) {
    const options = await settings(fixture);
    const root = fixture.vice;
    const oldMods = path.join(root, 'mods');
    const vicePath = path.join(oldMods, 'ViceHook.dll');
    const newMods = addVise(root);
    const core = path.join(root, 'vise_core.dll'), proxy = path.join(root, 'xinput1_4.dll');
    const reasons = () => installationLayout(root).options.loaders;

    fs.unlinkSync(proxy);
    assert.equal(reasons().vise.reason, 'missingProxy');
    makeDll(proxy);
    makeDll(vicePath, 0x14c);
    assert.equal(reasons().vicehook.reason, 'invalidImage');
    await assert.rejects(runSetup('install', installationLayout(root), fixture.game, {...options, requestedLoader: 'vicehook'}), /invalidImage/);
    fs.unlinkSync(vicePath);
    fs.unlinkSync(core);
    assert.deepEqual(installationLayout(root).available, []);
    await assert.rejects(runSetup('install', installationLayout(root), fixture.game, {...options, requestedLoader: 'auto'}), /No compatible/);
    makeDll(vicePath);
    assert.deepEqual(installationLayout(root).available, ['vicehook']);
    fs.unlinkSync(vicePath);
    makeDll(core);
    assert.deepEqual(installationLayout(root).available, ['vise']);
    makeDll(vicePath);
    assert.deepEqual(installationLayout(root).available, ['vicehook','vise']);
    await assert.rejects(runSetup('install', installationLayout(root), fixture.game, {...options, requestedLoader: 'auto'}), /explicitly/);
    assert(!fs.existsSync(path.join(root, 'TheBigRadVIo-install.json')));
    await runSetup('install', installationLayout(root), fixture.game, {...options, requestedLoader: 'vise'});
    const tracked = () => installationLayout(root).manifest;
    assert.equal(tracked().loader, 'vise');
    assert(!fs.existsSync(path.join(oldMods, 'zTheBigRadVIo.dll')));
    await runSetup('install', installationLayout(fixture.vise), fixture.game, options);
    const locals = ['data.rpf','data.rpf.thebigradvio-original','data/ttdb/ui/ttdb_ui.ttpf',
        'data/ttdb/ui/ttdb_ui.ttpf.thebigradvio-original','TheBigRadVIo-game.json'].map(file => path.join(fixture.game, file));
    const unmanaged = path.join(oldMods, 'OtherMod.asi');
    fs.writeFileSync(unmanaged, 'unmanaged fixture');
    const unchanged = [...locals, vicePath, core, proxy, unmanaged];
    const prior = await Promise.all(unchanged.map(digest));
    const localIni = Buffer.from('\uFEFF[Source]\r\nMode=folder\r\nFolder=C:\\Música\\Canciones de José\r\n' +
        '[Spatial]\r\nRadioVolume=0.42\r\n[Card]\r\nEnabled=0\r\n', 'utf16le');
    fs.writeFileSync(path.join(newMods, 'TheBigRadVIo.ini'), localIni);
    const custom = await digest(path.join(newMods, 'TheBigRadVIo.ini'));
    const oldIni = path.join(oldMods, 'TheBigRadVIo.ini');
    fs.writeFileSync(oldIni, '; other settings');
    await assert.rejects(runSetup('update', installationLayout(root), fixture.game, {
        ...options, requestedLoader: 'vicehook',
        beforeCommit() { fs.appendFileSync(oldIni, ' modified concurrently'); },
    }), /TheBigRadVIo.ini changed while preparing/);
    assert.equal(fs.readFileSync(oldIni, 'utf8'), '; other settings modified concurrently');
    assert(!fs.readdirSync(oldMods).some(name => name.startsWith('TheBigRadVIo.ini.backup-')));
    assert.equal(tracked().loader, 'vise');
    await assert.rejects(runSetup('update', installationLayout(root), fixture.game, {...options, requestedLoader: 'auto'}), /explicitly/);
    const backups = new Map();
    const migrate = async (loader, target, previous, installed, retired, conflictingIni) => {
        const incoming = path.join(target, 'TheBigRadVIo.ini');
        fs.writeFileSync(incoming, conflictingIni);
        const retiredLogs = ['TheBigRadVIoDesktop.log','TheBigRadVIoAudio.log'].map(name => path.join(previous,name));
        for (const file of retiredLogs) fs.writeFileSync(file, 'TheBigRadVIo fixture');
        const report = await runSetup('update', installationLayout(root), fixture.game, {...options, requestedLoader: loader});
        for (const file of retiredLogs) assert(!fs.existsSync(file), file);
        if (conflictingIni.equals(localIni)) assert(!report.includes('Destination INI backup: '));
        else {
            const line = report.split('\n').find(line => line.startsWith('Destination INI backup: '));
            assert(line);
            const backup = line.slice('Destination INI backup: '.length);
            assert.equal(path.dirname(backup), target);
            assert.match(path.basename(backup), /^TheBigRadVIo\.ini\.backup-[0-9a-f-]{36}\.bak$/);
            assert(!backups.has(backup));
            backups.set(backup, conflictingIni);
        }
        for (const [backup, expected] of backups) assert.deepEqual(fs.readFileSync(backup), expected);
        assert.equal(tracked().loader, loader);
        assert.equal(installationLayout(root).mods, target);
        assert(fs.existsSync(path.join(target, installed)));
        for (const name of [retired, 'TheBigRadVIoAudio.exe', 'TheBigRadVIoMetadata.exe', 'TheBigRadVIo.ini'])
            assert(!fs.existsSync(path.join(previous, name)), name);
        assert.deepEqual(fs.readFileSync(incoming), localIni);
        assert.deepEqual(await Promise.all(unchanged.map(digest)), prior);
    };
    await migrate('vicehook', oldMods, newMods, 'zTheBigRadVIo.dll', 'TheBigRadVIoVise.asi', Buffer.from('; old ViceHook'));
    await migrate('vise', newMods, oldMods, 'TheBigRadVIoVise.asi', 'zTheBigRadVIo.dll', Buffer.from('; old VISE'));
    await migrate('vicehook', oldMods, newMods, 'zTheBigRadVIo.dll', 'TheBigRadVIoVise.asi', Buffer.from('; newer ViceHook'));
    await migrate('vise', newMods, oldMods, 'TheBigRadVIoVise.asi', 'zTheBigRadVIo.dll', localIni);
    await runSetup('update', installationLayout(root), fixture.game, options);
    assert.equal(tracked().loader, 'vise');
    fs.unlinkSync(core);
    await runSetup('uninstall', installationLayout(root), fixture.game, options);
    assert(!fs.existsSync(path.join(newMods, 'TheBigRadVIoVise.asi')));
    assert.equal(await digest(path.join(newMods, 'TheBigRadVIo.ini')), custom);
    for (const [backup, expected] of backups) assert.deepEqual(fs.readFileSync(backup), expected);
    for (const [index, file] of locals.slice(0, 4).entries()) assert.equal(await digest(file), prior[index]);
    await runSetup('uninstall', installationLayout(fixture.vise), fixture.game, options);
}

async function sourceArtwork(fixture) {
    const texture = path.join(fixture.game, resourceNames[1]);
    const stock = Buffer.alloc(0xc000, 0x73);
    const compressed = deflateSync(stock);
    const pad = (256 - compressed.length % 256) % 256;
    const first = 256, tileOffset = 169357312;
    const firstPage = Math.floor((tileOffset - 0x1000) / 0x4000);
    const inside = tileOffset - 0x1000 - firstPage * 0x4000;
    const prefix = Buffer.alloc(first);
    prefix.write('RDS5');
    prefix.writeUInt32LE(3, 4);
    prefix.writeUInt32LE(0x20000001, 24);
    prefix.writeUInt32LE(firstPage | (pad << 20), 28);
    prefix.writeUInt32LE(1 + (compressed.length + pad) / 256, 32);
    prefix.writeUInt32LE(firstPage + 3, 36);
    const trailer = Buffer.from('resource outside the texture chunk');
    fs.writeFileSync(texture, Buffer.concat([prefix, compressed, Buffer.alloc(pad), trailer]));
    const original = await digest(texture);
    const opts = await settings(fixture);
    const names = {app:'SpotifyStation.rgb',ytmdesktop:'YTMusicRadio.rgb',ytmrs:'YTMusicRadio.rgb',folder:'LocalMusicRadio.rgb'};
    opts.patchArtwork = (from, stage, mode) => prepareWkttLogo(from, path.join(project, 'assets', names[mode]), stage);
    const syntheticPatch = opts.patchResource;
    opts.patchResource = (item, stage) => item.name === resourceNames[1]
        ? opts.patchArtwork(item.file, stage, 'app')
        : syntheticPatch(item, stage);
    const firstRunner = () => installationLayout(fixture.vice);
    const secondRunner = () => installationLayout(fixture.vise);
    const ownerFile = path.join(fixture.game, 'TheBigRadVIo-game.json');
    const backup = texture + '.thebigradvio-original';
    const ini = () => path.join(firstRunner().mods, 'TheBigRadVIo.ini');
    const music = path.join(fixture.root, 'Música');
    fs.mkdirSync(music);
    fs.writeFileSync(path.join(fixture.payload, 'mods', 'TheBigRadVIo.ini'),
        '[Source]\r\nMode=app\r\n[Spatial]\r\nMaxDistance=35\r\n');
    const reports = [];
    const change = (mode, folder) => configureSource(firstRunner(), mode, folder, () => {},
        {...opts, reportArtwork: text => reports.push(text)});
    const check = async mode => {
        const bytes = fs.readFileSync(texture);
        const end = (bytes.readUInt32LE(32) & 0x03ffffff) * 256;
        const chunk = inflateSync(bytes.subarray(first, end - (bytes.readUInt32LE(28) >>> 20)));
        assert.deepEqual(chunk.subarray(0, inside), stock.subarray(0, inside));
        assert.deepEqual(chunk.subarray(inside + 32768), stock.subarray(inside + 32768));
        assert.deepEqual(bytes.subarray(end), trailer);
        const checksum = await digest(texture);
        const shared = JSON.parse(fs.readFileSync(ownerFile, 'utf8'));
        assert.equal(checksum, shared.patched[resourceNames[1]]);
        assert.equal(checksum, firstRunner().manifest.patched[resourceNames[1]]);
        assert.equal(shared.artworkMode, mode);
        assert.equal(firstRunner().manifest.artworkMode, mode);
        assert.equal(await digest(backup), original);
        return checksum;
    };
    await runSetup('install', firstRunner(), fixture.game, opts);
    const spotify = await check('app');
    await change('ytmdesktop');
    const youtube = await check('ytmdesktop');
    await change('ytmrs');
    assert.equal(await check('ytmrs'), youtube);
    await change('folder', music);
    const local = await check('folder');
    assert.equal(new Set([spotify, youtube, local]).size, 3);
    const priorIni = fs.readFileSync(ini());
    await runSetup('update', firstRunner(), fixture.game, opts);
    assert.deepEqual(fs.readFileSync(ini()), priorIni);
    assert.equal(await check('folder'), local);

    const installed = fs.readFileSync(texture);
    fs.appendFileSync(texture, 'foreign edit');
    await assert.rejects(change('app'), /changed after installation/);
    assert.deepEqual(fs.readFileSync(ini()), priorIni);
    fs.writeFileSync(texture, installed);
    const originalBackup = fs.readFileSync(backup);
    fs.appendFileSync(backup, 'changed backup');
    await assert.rejects(change('app'), /Original backup is missing or has changed/);
    assert.deepEqual(fs.readFileSync(ini()), priorIni);
    fs.writeFileSync(backup, originalBackup);

    // A recovered manifest has one known owner, but might be incomplete.
    const ownerReceipt = () => JSON.parse(fs.readFileSync(ownerFile, 'utf8'));
    fs.writeFileSync(ownerFile, JSON.stringify({...ownerReceipt(), version: 2}));
    const source = () => fs.readFileSync(ini(), 'utf16le');
    const optIn = {...opts, allowRecoveredArtwork: true};
    await change('ytmdesktop');
    assert.match(source(), /Mode=ytmdesktop/);
    assert.match(reports.at(-1), /game owner list was recovered/);
    assert.equal(await check('folder'), local);
    const status = spawnSync(process.execPath, ['Install.mjs', 'status', fixture.vice], {encoding: 'utf8'});
    assert.equal(status.status, 0, status.stderr);
    assert.equal(JSON.parse(status.stdout).artworkOwnershipIncomplete, true);
    const deferredUpdate = await runSetup('update', firstRunner(), fixture.game, opts);
    assert.match(deferredUpdate, /game owner list was recovered/);
    assert.equal(await check('folder'), local);
    const dataBackup = path.join(fixture.game, 'data.rpf.thebigradvio-original');
    const originalData = fs.readFileSync(dataBackup);
    fs.appendFileSync(dataBackup, 'damaged backup');
    await assert.rejects(runSetup('update', firstRunner(), fixture.game, optIn), /Original backup is missing or has changed/);
    assert.equal(await check('folder'), local);
    fs.writeFileSync(dataBackup, originalData);

    const ytmIni = fs.readFileSync(ini());
    const update = await runSetup('update', firstRunner(), fixture.game, optIn);
    assert.match(update, /Updated the station artwork/);
    assert.equal(await check('ytmdesktop'), youtube);
    assert.equal(ownerReceipt().version, 2);
    assert.deepEqual(fs.readFileSync(ini()), ytmIni);

    // The logo can also be repaired by selecting the already-configured source.
    await change('folder', music);
    assert.equal(await check('ytmdesktop'), youtube);
    const localIni = fs.readFileSync(ini()), iniTime = fs.statSync(ini()).mtimeMs;
    await configureSource(firstRunner(), 'folder', undefined, () => {}, optIn);
    assert.equal(await check('folder'), local);
    assert.equal(ownerReceipt().version, 2);
    assert.deepEqual(fs.readFileSync(ini()), localIni);
    assert.equal(fs.statSync(ini()).mtimeMs, iniTime);

    await runSetup('install', secondRunner(), fixture.game, opts);
    await configureSource(firstRunner(), 'ytmdesktop', undefined, () => {},
        {...optIn, reportArtwork: text => reports.push(text)});
    assert.match(reports.at(-1), /shared game artwork was kept/);
    assert.match(fs.readFileSync(ini(), 'utf16le'), /Mode=ytmdesktop/);
    assert.equal(await check('folder'), local);
    await runSetup('uninstall', secondRunner(), fixture.game, opts);
    assert.equal(ownerReceipt().version, 2);
    await runSetup('update', firstRunner(), fixture.game, optIn);
    assert.equal(await check('ytmdesktop'), youtube);
    // Restore the verified-owner fixture for the final interrupted-recovery and restoration cases.
    fs.writeFileSync(ownerFile, JSON.stringify({...ownerReceipt(), version: 1}));

    const rename = fs.renameSync;
    fs.renameSync = (from, to) => {
        const result = rename(from, to);
        if (from === texture) throw new Error('Artwork installation interrupted');
        return result;
    };
    try {
        await assert.rejects(change('app'), /Artwork installation interrupted/);
    } finally { fs.renameSync = rename; }
    const interrupted = firstRunner();
    await authorizeRecoveryGame(interrupted, fixture.game, opts.resourceList);
    assert.equal(await SetupTransaction.recover(interrupted.root, fixture.game,
        recoveryPolicy(interrupted, fixture.game, opts.resourceList)), true);
    assert.equal(await check('app'), spotify);
    assert.match(fs.readFileSync(ini(), 'utf16le'), /Folder=.*Música|Folder=.*M.sica/);
    await runSetup('uninstall', firstRunner(), fixture.game, opts);
    assert.equal(await digest(texture), original);
    assert(!fs.existsSync(backup));
    console.log('Source artwork passed: three textures, recovered ownership and consent, shared protection, foreign edits, update, interrupted recovery and exact restoration.');
}

// logo.png is applied by the metadata helper, which updates the shared record and its own runner's manifest only.
async function customLogo(fixture) {
    const options = await settings(fixture);
    const first = () => installationLayout(fixture.vice), second = () => installationLayout(fixture.vise);
    const name = resourceNames[1];
    const texture = path.join(fixture.game, name);
    const ownerFile = path.join(fixture.game, 'TheBigRadVIo-game.json');
    const pending = path.join(fixture.game, 'TheBigRadVIo-logo-pending.json');
    const recorded = () => JSON.parse(fs.readFileSync(ownerFile, 'utf8')).patched[name];
    await runSetup('install', first(), fixture.game, options);
    await runSetup('install', second(), fixture.game, options);
    const interrupt = async bytes => {
        const before = await digest(texture);
        fs.writeFileSync(texture, bytes);
        const after = await digest(texture);
        fs.writeFileSync(pending, JSON.stringify({before, after}));
        return after;
    };
    // Interrupted after the archive was replaced: setup completes the record, and the other runner is not blocked.
    const after = await interrupt('custom logo');
    await runSetup('update', second(), fixture.game, options);
    assert(!fs.existsSync(pending));
    assert.equal(recorded(), after);
    assert.equal(second().manifest.patched[name], after);
    assert.notEqual(first().manifest.patched[name], after);
    await runSetup('update', first(), fixture.game, options);
    assert.equal(first().manifest.patched[name], after);
    // A note that does not describe the archive changes nothing.
    fs.writeFileSync(texture, 'foreign edit');
    fs.writeFileSync(pending, JSON.stringify({before: after, after: '0'.repeat(64)}));
    await assert.rejects(runSetup('uninstall', first(), fixture.game, options), /changed after installation/);
    assert.equal(recorded(), after);
    fs.writeFileSync(texture, 'custom logo');
    await runSetup('uninstall', second(), fixture.game, options);
    await interrupt('second logo');
    await runSetup('uninstall', first(), fixture.game, options);
    for (const [filename, sha] of options.resourceList) assert.equal(await digest(path.join(fixture.game, filename)), sha);
}

// Installations from before 2.2.0 have other file names.
async function olderVersion(fixture) {
    const options = await settings(fixture);
    const names = {'zTheBigRadVIo.dll': 'zSpotifyRadioTrial.dll', 'TheBigRadVIoVise.asi': 'SpotifyRadioVise.asi',
        'TheBigRadVIoAudio.exe': 'SpotifySpatialAudio.exe', 'TheBigRadVIoMetadata.exe': 'SpotifyRadioMetadata.exe',
        'TheBigRadVIo.ini': 'SpotifyRadio.ini'};
    const texture = path.join(fixture.game, resourceNames[1]);
    const age = root => {
        const {mods, journal, manifest} = installationLayout(root);
        for (const [now, before] of Object.entries(names))
            if (fs.existsSync(path.join(mods, now))) fs.renameSync(path.join(mods, now), path.join(mods, before));
        fs.writeFileSync(path.join(path.dirname(journal), 'SpotifyRadio-install.json'), JSON.stringify({...manifest,
            mods: Object.fromEntries(Object.entries(manifest.mods).map(([name, sha]) => [names[name], sha]))}));
        fs.unlinkSync(journal);
        fs.writeFileSync(path.join(mods, 'SpotifySpatialAudio.log'), 'old');
    };
    const list = folder => fs.readdirSync(folder, {recursive: true}).map(String).sort();
    const old = folder => list(folder).filter(name => /spotify.?radio|SpotifySpatial/i.test(name));
    await runSetup('install', installationLayout(fixture.vice), fixture.game, options);
    await runSetup('install', installationLayout(fixture.vise), fixture.game, options);
    age(fixture.vice);
    age(fixture.vise);
    for (const name of resourceNames)
        fs.renameSync(path.join(fixture.game, name + '.thebigradvio-original'), path.join(fixture.game, name + '.spotify-radio-original'));
    fs.renameSync(path.join(fixture.game, 'TheBigRadVIo-game.json'), path.join(fixture.game, 'SpotifyRadio-game.json'));
    const ini = path.join(fixture.vice, 'mods/SpotifyRadio.ini');
    fs.appendFileSync(ini, '; mine');
    const mine = fs.readFileSync(ini);
    const layout = () => installationLayout(fixture.vice);
    assert.equal(layout().legacy, path.join(fixture.vice, 'SpotifyRadio-install.json'));
    const status = spawnSync(process.execPath, ['Install.mjs', 'status', fixture.vice], {encoding: 'utf8'});
    assert.equal(JSON.parse(status.stdout).legacy, true, status.stderr);
    assert.equal(JSON.parse(status.stdout).installed, true);
    // A failed update leaves the old version as it was.
    const before = [list(fixture.vice), list(fixture.game)];
    await assert.rejects(upgradeSetup('update', layout(), fixture.game, {...options, beforeCommit() { throw Error('Runner opened'); }}), /Runner opened/);
    assert.deepEqual([list(fixture.vice), list(fixture.game)], before);
    fs.writeFileSync(path.join(fixture.vice, 'SpotifyRadio-transaction.json'), '{}');
    await assert.rejects(upgradeSetup('update', layout(), fixture.game, options), /interrupted/);
    fs.unlinkSync(path.join(fixture.vice, 'SpotifyRadio-transaction.json'));
    fs.appendFileSync(path.join(fixture.payload, 'mods/TheBigRadVIoAudio.exe'), ' newer');
    await upgradeSetup('update', layout(), fixture.game, options);
    assert.deepEqual([old(fixture.vice), old(fixture.game)], [[], []]);
    assert.equal(layout().legacy, null);
    assert.deepEqual(fs.readFileSync(path.join(fixture.vice, 'mods/TheBigRadVIo.ini')), mine);
    assert.equal(await digest(path.join(fixture.vice, 'mods/TheBigRadVIoAudio.exe')), await digest(path.join(fixture.payload, 'mods/TheBigRadVIoAudio.exe')));
    // The other runner is still on the old version and shares the game folder; it can go straight to uninstall.
    await upgradeSetup('uninstall', installationLayout(fixture.vise), fixture.game, options);
    assert.deepEqual(old(fixture.vise), []);
    assert.equal(await digest(texture), layout().manifest.patched[resourceNames[1]]);
    await upgradeSetup('uninstall', layout(), fixture.game, options);
    for (const [name, sha] of options.resourceList) assert.equal(await digest(path.join(fixture.game, name)), sha);
    // Files copied by hand from an old version stop a new install.
    fs.writeFileSync(path.join(fixture.vice, 'mods/zSpotifyRadioTrial.dll'), 'by hand');
    await assert.rejects(upgradeSetup('install', layout(), fixture.game, options), /zSpotifyRadioTrial/);
}

function gameFolderHints(fixture) {
    const root = fixture.vice, game = fixture.game;
    assert.equal(readGamePath(root), '');
    fs.writeFileSync(path.join(root, 'lmb.toml'), '[meta]\ngame_dir = "' + game.replaceAll('\\', '\\\\') + '"\n');
    assert.equal(readGamePath(root), game);
    fs.writeFileSync(path.join(root, 'lmb.toml'), "[meta]\ngame_dir = '" + game + "'\n");
    assert.equal(readGamePath(root), game);
    fs.writeFileSync(path.join(root, 'lmb.toml'), "game_dir = 'C:\\missing'\n");
    assert.equal(readGamePath(root), '');
    fs.writeFileSync(path.join(root, 'launcher-config.json'), JSON.stringify({paths: {gameDir: game}}));
    assert.equal(readGamePath(root), game);
    fs.writeFileSync(path.join(root, 'launcher-config.json'), '{');
    assert.equal(readGamePath(root), '');
    fs.writeFileSync(path.join(root, 'game-dir.txt'), '\uFEFFD:\\Chosen\r\n');
    assert.equal(readGamePath(root), 'D:\\Chosen');
}

async function playerVolume(fixture) {
    const options = await settings(fixture);
    const runner = () => installationLayout(fixture.vice);
    const oldMods = path.join(fixture.vice, 'mods');
    const journal = path.join(oldMods, 'TheBigRadVIoMixerRecovery.ini');
    const calls = [];
    const helper = restored => (file, mods) => {
        calls.push([path.basename(file), mods]);
        if (restored) fs.unlinkSync(path.join(mods, 'TheBigRadVIoMixerRecovery.ini'));
    };
    await runSetup('install', runner(), fixture.game, options);
    fs.writeFileSync(journal, '[Lowered]\r\nCount=1\r\n');
    await runSetup('update', runner(), fixture.game, {...options, runHelper: helper(false)});
    assert.equal(calls.length, 0); // the same helper keeps the journal
    addVise(fixture.vice);
    for (const [action, extra] of [['uninstall', {}], ['update', {requestedLoader: 'vise'}]])
        await assert.rejects(runSetup(action, runner(), fixture.game, {...options, ...extra, runHelper: helper(false)}), /turned down/);
    assert(existsMod(runner(), 'zTheBigRadVIo.dll'));
    await runSetup('update', runner(), fixture.game, {...options, requestedLoader: 'vise', runHelper: helper(true)});
    assert(!fs.existsSync(journal));
    assert.deepEqual(calls.at(-1), ['TheBigRadVIoAudio.exe', oldMods]);
    await runSetup('uninstall', runner(), fixture.game, {...options, runHelper: helper(true)});
    assert.equal(calls.length, 3);
}

async function recoverySecurity(fixture) {
    const layout = installationLayout(fixture.vice);
    const transaction = new SetupTransaction(layout.root, null);
    const config = path.join(layout.mods, 'TheBigRadVIo.ini');
    const stage = transaction.stage(config);
    fs.writeFileSync(stage, 'staged preference');
    transaction.move(stage, config, await digest(stage));
    transaction.plan.ready = true;
    const original = structuredClone(transaction.plan);
    const policy = recoveryPolicy(layout, null);
    async function rejected(edit, expectedMessage) {
        const altered = structuredClone(original);
        edit(altered);
        fs.writeFileSync(transaction.journal, JSON.stringify(altered));
        await assert.rejects(SetupTransaction.recover(layout.root, null, policy), expectedMessage);
        assert(!fs.existsSync(config), 'Rejected plan applied a move before validation finished.');
        assert.equal(fs.readFileSync(stage, 'utf8'), 'staged preference');
        assert(fs.existsSync(transaction.journal), 'A rejected journal must be kept for inspection.');
    }
    const unrelated = path.join(fixture.vise, 'separate-fixture.txt');
    fs.writeFileSync(unrelated, 'independent data');
    await rejected(plan => { plan.runner = fixture.vise; }, /another runner/);
    assert(!fs.existsSync(path.join(fixture.vise, 'TheBigRadVIo-setup-lock.sqlite')));
    const sentinel = path.join(layout.mods, 'unmanaged.txt');
    fs.writeFileSync(sentinel, 'independent data');
    await rejected(plan => {
        const to = sentinel + '.thebigradvio-old-' + plan.id;
        plan.trash.push(to);
        plan.moves.push({from: sentinel, to, hash: original.moves[0].hash});
    }, /Unauthorized transaction cleanup/);
    await rejected(plan => { plan.moves[0].to = unrelated; }, /Unauthorized transaction move/);
    await rejected(plan => { plan.moves[0].to = path.join(layout.mods, 'TheBigRadVIoAudio.exe'); },
        /Unauthorized transaction move/);
    await rejected(plan => { plan.moves[0].to += ':unexpected'; }, /Invalid transaction path/);
    await rejected(plan => { plan.moves[0].to = layout.mods + path.sep + '..' + path.sep + 'TheBigRadVIo.ini'; },
        /Invalid transaction path/);
    await rejected(plan => { plan.trash.push(config + '.thebigradvio-old-' + plan.id); }, /Unpaired transaction cleanup/);
    await rejected(plan => { plan.moves.push({...plan.moves[0]}); }, /Duplicate transaction destination/);
    assert.equal(fs.readFileSync(unrelated, 'utf8'), 'independent data');
    assert.equal(fs.readFileSync(sentinel, 'utf8'), 'independent data');

    const gameTx = new SetupTransaction(layout.root, fixture.game);
    const options = await settings(fixture);
    const resource = path.join(fixture.game, options.resourceList[0][0]);
    gameTx.plan.ready = true;
    gameTx.move(resource, resource + '.thebigradvio-original', await digest(unrelated));
    gameTx.save();
    await assert.rejects(SetupTransaction.recover(layout.root, fixture.game,
        recoveryPolicy(layout, fixture.game, options.resourceList)), /Unauthorized transaction move/);
    assert.equal(await digest(resource), options.resourceList[0][1]);
    fs.unlinkSync(gameTx.journal);

    const unverified = path.join(fixture.root, 'unverified-game');
    fs.mkdirSync(path.join(unverified, 'data/ttdb/ui'), {recursive: true});
    for (const name of resourceNames) fs.writeFileSync(path.join(unverified, name), 'unrelated game resource');
    // Reuse the journal-free selected layout. Path provenance must be checked
    // even when a forged marker points to a folder with matching filenames.
    const pending = path.join(layout.root, 'TheBigRadVIo-pending-game.json');
    fs.writeFileSync(pending, JSON.stringify({game: unverified}));
    await assert.rejects(authorizeRecoveryGame(installationLayout(layout.root), unverified, options.resourceList),
        /Cannot verify the game folder/);
    assert(!fs.existsSync(path.join(unverified, 'TheBigRadVIo-setup-lock.sqlite')));
    fs.unlinkSync(pending);

    fs.writeFileSync(transaction.journal, JSON.stringify(original));
    const preserved = path.join(layout.root, 'preserved-fixture');
    fs.renameSync(layout.mods, preserved);
    const redirect = path.join(fixture.vise, 'redirect-target');
    fs.mkdirSync(redirect);
    try {
        fs.symlinkSync(redirect, layout.mods, process.platform === 'win32' ? 'junction' : 'dir');
        await assert.rejects(SetupTransaction.recover(layout.root, null, policy), /Redirected transaction path/);
        assert.deepEqual(fs.readdirSync(redirect), []);
    } finally {
        if (fs.lstatSync(layout.mods, {throwIfNoEntry: false})?.isSymbolicLink()) {
            if (process.platform === 'win32') fs.rmdirSync(layout.mods);
            else fs.unlinkSync(layout.mods);
        }
        fs.renameSync(preserved, layout.mods);
    }
    const journalLinkTest = transaction.journal + '.writing';
    try {
        fs.symlinkSync(path.join(redirect, 'missing-fixture'), journalLinkTest, 'file');
    } catch (error) {
        if (process.platform !== 'win32' || !['EPERM', 'EACCES'].includes(error.code)) throw error;
        // NTFS may restrict actual file symlinks even though it allows junctions.
        // Exercise the same leaf check with a synthetic lstat in that case.
        const lstat = fs.lstatSync;
        fs.lstatSync = (file, flags) => file === journalLinkTest ? {isSymbolicLink: () => true} : lstat(file, flags);
        try {
            await assert.rejects(SetupTransaction.recover(layout.root, null, policy), /Redirected transaction path/);
        } finally { fs.lstatSync = lstat; }
        console.log('File symlink rejection simulated (Windows denied creation). The directory junction was real.');
    }
    if (fs.lstatSync(journalLinkTest, {throwIfNoEntry: false})) {
        try {
            await assert.rejects(SetupTransaction.recover(layout.root, null, policy), /Redirected transaction path/);
            assert(!fs.existsSync(path.join(redirect, 'missing-fixture')));
        } finally { fs.unlinkSync(journalLinkTest); }
    }
    assert.equal(await SetupTransaction.recover(layout.root, null, policy), true);
    assert.equal(fs.readFileSync(config, 'utf8'), 'staged preference');
    assert(!fs.existsSync(transaction.journal));
    assert(!fs.existsSync(stage));
    console.log('Recovery security fixtures passed: authority, allowlisted pairs, original hashes, cleanup, junction and legitimate replay.');
}

async function recur(root) {
    const fixture = paths(root);
    const options = await settings(fixture);
    const rename = fs.renameSync;
    const phase = process.argv[4];
    const migration = phase.startsWith('migration');
    if (phase === 'prepare') options.patchResource = (_item, stage) => {
        fs.writeFileSync(stage, 'partially staged');
        process.exit(80);
    };
    else fs.renameSync = (from, to) => {
        rename(from, to);
        if (phase==='migration' && path.basename(from)==='zTheBigRadVIo.dll' ||
            (phase==='migration-ini' || phase==='migration-ini-back') && path.basename(to).startsWith('TheBigRadVIo.ini.backup-') ||
            (phase==='restore' ? from.endsWith('.thebigradvio-original') : to.endsWith('.thebigradvio-original'))) process.exit(80);
    };
    await withLock(fixture.vice, () => withLock(fixture.game,
        () => runSetup(migration?'update':phase==='restore'?'uninstall':'install', installationLayout(fixture.vice), fixture.game,
            {...options, requestedLoader:migration ? phase==='migration-ini-back' ? 'vicehook' : 'vise' : undefined})));
}

if (process.argv[2] === '--interrupt') await recur(process.argv[3]);
else {
    const root = fs.mkdtempSync(path.join(fixtures, 'setup-test-'));
    try {
        const legacy = await create(path.join(root, 'legacy-ytmdesktop'));
        const legacyBinary = path.join(legacy.vice, 'mods', 'zYTMusicRadioTrial.dll');
        fs.writeFileSync(legacyBinary, 'standalone YTMDesktop fixture');
        const legacyLayout = installationLayout(legacy.vice);
        assert.deepEqual(legacyLayout.legacyYtm, [legacyBinary]);
        await assert.rejects(runSetup('install', legacyLayout, legacy.game, await settings(legacy)), /standalone YTMDesktop Spotify Radio variant/);
        assert.equal(fs.readFileSync(legacyBinary, 'utf8'), 'standalone YTMDesktop fixture');
        assert(!fs.existsSync(path.join(legacy.vice, 'mods', 'zTheBigRadVIo.dll')));
        await test(await create(path.join(root, 'lifecycle')));
        await recoverySecurity(await create(path.join(root, 'recovery-security')));
        await artworkUpgrade(await create(path.join(root, 'artwork-upgrade')));
        await sourceArtwork(await create(path.join(root, 'source-artwork')));
        await selectionAndMigration(await create(path.join(root, 'loader-selection')));
        await missingOwnership(await create(path.join(root, 'missing-shared-manifest')), true);
        await missingOwnership(await create(path.join(root, 'missing-shared-owner')), false);
        await missingBackup(await create(path.join(root, 'missing-original-backup')));
        await customLogo(await create(path.join(root, 'custom-logo')));
        await olderVersion(await create(path.join(root, 'older-version')));
        console.log('Older version passed: status, failed and interrupted updates, new names, shared game folder and uninstall.');
        gameFolderHints(await create(path.join(root, 'game-folder')));
        await playerVolume(await create(path.join(root, 'player-volume')));
        console.log('Custom logo and player volume passed: interrupted change, stale runner record, foreign edits, uninstall and migration.');
        const music = await create(path.join(root, 'music-selection'));
        addVise(music.vice);
        const musicDir = path.join(root, 'Música de prueba');
        fs.mkdirSync(musicDir);
        const musicOptions = await settings(music);
        const selectSource = (layout, mode, folder, beforeCommit) =>
            configureSource(installationLayout(layout.root), mode, folder, beforeCommit, musicOptions);
        const selectFolder = (layout, folder, beforeCommit) =>
            configureMusicFolder(installationLayout(layout.root), folder, beforeCommit, musicOptions);
        await runSetup('install', installationLayout(music.vice), music.game,
            {...musicOptions, requestedLoader:'vicehook'});
        for (const loader of ['vicehook', 'vise']) {
            if (loader === 'vise') await runSetup('update', installationLayout(music.vice), music.game,
                {...musicOptions, requestedLoader:loader});
            const layout = installationLayout(music.vice);
            const ini = path.join(layout.mods, 'TheBigRadVIo.ini');
            await assert.rejects(selectFolder(layout, path.join(root, 'absent'), () => {}), /existing music folder/);
            fs.writeFileSync(ini, '[Source]\r\nMode=app\r\n');
            await assert.rejects(selectSource(layout, 'folder', undefined, () => {}), /existing music folder/);
            assert.equal(fs.readFileSync(ini, 'utf8'), '[Source]\r\nMode=app\r\n');
            const remaining = 'Shuffle=0\r\nSubfolders=1\r\nExecutablePath=C:\\Música\\app.exe\r\n' +
                '[Spatial]\r\nMaxDistance=35\r\nRadioVolume=0.42\r\n[Card]\r\nEnabled=1\r\n[Controls]\r\nNextKey=75\r\n' +
                '[AudioRouting]\r\nConfirmSilentEndpoint=1\r\n[Perfil]\r\nNombre=Configuración de José\r\n';
            const ytmPreferences = '[YTMDesktop]\r\nMasterVolume=135\r\nSilentEndpointId=ytm-route\r\n';
            const original = '; selección anterior\r\n[Source]\r\nMode=app\r\nFolder=C:\\antes\r\n' + remaining + ytmPreferences;
            const expected = original.replace('Mode=app\r\nFolder=C:\\antes', 'Mode=folder\r\nFolder=' + musicDir);
            const variants = [Buffer.from(original, 'utf8'), Buffer.from('\uFEFF' + original, 'utf8'),
                Buffer.from('\uFEFF' + original, 'utf16le'), Buffer.from('\uFEFF' + original, 'utf16le').swap16()];
            if (process.platform === 'win32') {
                const codePage = spawnSync('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command',
                    '[Text.Encoding]::Default.CodePage'], {encoding: 'utf8', windowsHide: true}).stdout?.trim();
                if (codePage === '1252') variants.push(Buffer.from(original, 'latin1'));
            }
            for (const bytes of variants) {
                fs.writeFileSync(ini, bytes);
                await withLock(layout.root, () => selectFolder(layout, musicDir, () => {}));
                assert.deepEqual(fs.readFileSync(ini), Buffer.from('\uFEFF' + expected, 'utf16le'));
            }
            const saved = fs.readFileSync(ini);
            await withLock(layout.root, () => selectSource(layout, 'app', undefined, () => {}));
            const spotify = Buffer.from('\uFEFF' + expected.replace('Mode=folder', 'Mode=app'), 'utf16le');
            assert.deepEqual(fs.readFileSync(ini), spotify);
            await withLock(layout.root, () => selectSource(layout, 'app', undefined, () => {}));
            assert.deepEqual(fs.readFileSync(ini), spotify);
            const report = spawnSync(process.execPath, ['Install.mjs', 'status', layout.root], {encoding:'utf8'});
            assert.equal(report.status, 0, report.stderr);
            const {sourceMode, musicFolder} = JSON.parse(report.stdout);
            assert.equal(sourceMode, 'app');
            assert.equal(musicFolder, fs.realpathSync(musicDir));
            await assert.rejects(configureYtmOptions(layout, '1,1,80', () => {}), /Select YTMDesktop/);
            await withLock(layout.root, () => selectSource(layout, 'ytmdesktop', undefined, () => {}));
            await withLock(layout.root, () => configureYtmPreferences(layout, true, true, () => {}));
            const ytmIni = fs.readFileSync(ini, 'utf16le');
            assert.match(ytmIni, /Mode=ytmdesktop/i);
            assert.match(ytmIni, /Folder=.*Música de prueba/);
            assert.match(ytmIni, /RadioVolume=0\.42/);
            assert.match(ytmIni, /ConfirmSilentEndpoint=1/);
            assert.match(ytmIni, /MasterVolume=135/);
            assert.match(ytmIni, /AutoPlayOnTune=1/);
            assert.match(ytmIni, /Popups=1/);
            const ytmStatus = JSON.parse(spawnSync(process.execPath,
                ['Install.mjs', 'status', layout.root], {encoding:'utf8'}).stdout);
            assert.equal(ytmStatus.sourceMode, 'ytmdesktop');
            assert.equal(ytmStatus.ytmAutoplay, true);
            assert.equal(ytmStatus.ytmPopups, true);
            assert.equal(ytmStatus.ytmMasterVolume, 135);
            fs.writeFileSync(ini, Buffer.from(ytmIni.replace('MasterVolume=135', 'MasterVolume=75.5 ; custom'), 'utf16le'));
            await withLock(layout.root, () => configureYtmPreferences(layout, false, true, () => {}));
            assert.match(fs.readFileSync(ini, 'utf16le'), /MasterVolume=75\.5 ; custom/);
            assert.equal(JSON.parse(spawnSync(process.execPath,
                ['Install.mjs', 'status', layout.root], {encoding:'utf8'}).stdout).ytmMasterVolume, 76);
            await withLock(layout.root, () => configureYtmOptions(layout, '1,0', () => {}));
            assert.match(fs.readFileSync(ini, 'utf16le'), /MasterVolume=75\.5 ; custom/);
            await assert.rejects(configureYtmOptions(layout, '1,1,201', () => {}), /Invalid YTMDesktop preference/);
            await withLock(layout.root, () => configureYtmOptions(layout, '1,1,140', () => {}));
            assert.match(fs.readFileSync(ini, 'utf16le'), /MasterVolume=140/);
            assert.match(fs.readFileSync(ini, 'utf16le'), /RadioVolume=0\.42/);
            await withLock(layout.root, () => configureYtmPreferences(layout, true, true, () => {}, 135));
            await withLock(layout.root, () => selectSource(layout, 'ytmrs', undefined, () => {}));
            assert.match(fs.readFileSync(ini, 'utf16le'), /Mode=ytmrs/i);
            await withLock(layout.root, () => configureYtmPreferences(layout, true, false, () => {}, 80));
            await withLock(layout.root, () => configureYtmOptions(layout, '0,1,65', () => {}));
            const ytmRsSaved = fs.readFileSync(ini, 'utf16le');
            assert.match(ytmRsSaved, /\[YTMRs\][\s\S]*?MasterVolume=65/);
            assert.match(ytmRsSaved, /\[YTMRs\][\s\S]*?AutoPlayOnTune=0/);
            assert.match(ytmRsSaved, /\[YTMRs\][\s\S]*?Popups=1/);
            assert.match(ytmRsSaved, /\[YTMDesktop\][\s\S]*?MasterVolume=135/);
            assert.match(ytmRsSaved, /RadioVolume=0\.42/);
            const ytmRsStatus = JSON.parse(spawnSync(process.execPath,
                ['Install.mjs', 'status', layout.root], {encoding:'utf8'}).stdout);
            assert.equal(ytmRsStatus.sourceMode, 'ytmrs');
            assert.equal(ytmRsStatus.ytmAutoplay, false);
            assert.equal(ytmRsStatus.ytmPopups, true);
            assert.equal(ytmRsStatus.ytmMasterVolume, 65);
            assert.equal(ytmRsStatus.artworkMode, 'ytmrs');
            await assert.rejects(configureYtmOptions(layout, '1,1,201', () => {}), /Invalid ytm-rs preference/);
            await withLock(layout.root, () => selectSource(layout, 'app', undefined, () => {}));
            const backToSpotify = fs.readFileSync(ini, 'utf16le');
            assert.match(backToSpotify, /Mode=app/i);
            assert.match(backToSpotify, /MasterVolume=135/);
            assert.match(backToSpotify, /\[YTMRs\][\s\S]*?MasterVolume=65/);
            assert.match(backToSpotify, /RadioVolume=0\.42/);
            await withLock(layout.root, () => selectSource(layout, 'folder', undefined, () => {}));
            const folderIni = fs.readFileSync(ini);
            const folderText = folderIni.toString('utf16le');
            assert.match(folderText, /Mode=folder/i);
            assert.match(folderText, /MasterVolume=135/);
            assert.match(folderText, /AutoPlayOnTune=1/);
            assert.match(folderText, /Popups=1/);
            assert.match(folderText, /\[YTMRs\][\s\S]*?MasterVolume=65/);
            fs.writeFileSync(ini, Buffer.from(folderText.replace('Mode=folder', 'Mode=ytm-rs'), 'utf16le'));
            const aliasStatus = JSON.parse(spawnSync(process.execPath,
                ['Install.mjs', 'status', layout.root], {encoding:'utf8'}).stdout);
            assert.equal(aliasStatus.sourceMode, 'ytmrs');
            assert.equal(aliasStatus.ytmMasterVolume, 65);
            fs.writeFileSync(ini, folderIni);
            await assert.rejects(withLock(layout.root, () => selectSource(layout, 'app', undefined, () => {
                throw new Error('Runner started while switching source');
            })), /Runner started/);
            assert.deepEqual(fs.readFileSync(ini), folderIni);
            await assert.rejects(withLock(layout.root, () => selectFolder(layout, musicDir, () => {
                throw new Error('Runner started while saving');
            })), /Runner started/);
            assert.deepEqual(fs.readFileSync(ini), folderIni);
        }
        const upgraded = installationLayout(music.vice);
        const helper = path.join(upgraded.mods, 'TheBigRadVIoAudio.exe');
        const ini = path.join(upgraded.mods, 'TheBigRadVIo.ini');
        const iniHash = await digest(ini);
        const previousAudio = process.env.BIGRADVIO_LEGACY_AUDIO_FIXTURE;
        const verifiedInstalledHash = upgraded.manifest.mods['TheBigRadVIoAudio.exe'];
        upgraded.manifest.mods['TheBigRadVIoAudio.exe'] =
            '3fa068b16e490aeb9b4044fc026cd302df7e833413dbe41b388f9034f9c855fd';
        fs.writeFileSync(upgraded.journal, JSON.stringify(upgraded.manifest));
        const updateMusic = () => runSetup('update', installationLayout(music.vice), music.game, {...musicOptions, requestedLoader:'vise'});
        await assert.rejects(updateMusic, /Installed file was changed: TheBigRadVIoAudio\.exe/);
        if (previousAudio) {
            assert.equal(await digest(previousAudio), 'ae5d76dd059899f5947237d845879bb20fd687ada3d1c4de6fb382c0b1d31520');
            fs.copyFileSync(previousAudio, helper);
            await assert.rejects(runSetup('uninstall', installationLayout(music.vice), music.game, musicOptions),
                /Installed file was changed: TheBigRadVIoAudio\.exe/);
            await updateMusic();
            assert.equal(await digest(helper), verifiedInstalledHash);
            assert.equal(installationLayout(music.vice).manifest.mods['TheBigRadVIoAudio.exe'], verifiedInstalledHash);
        }
        assert.equal(await digest(ini), iniHash);
        for (const phase of ['prepare', 'move', 'restore', 'migration', 'migration-ini', 'migration-ini-back']) {
            const fixture = await create(path.join(root, phase));
            const options = await settings(fixture);
            const migrating = phase.startsWith('migration');
            const reverse = phase === 'migration-ini-back';
            const conflicting = phase.startsWith('migration-ini');
            const vice = path.join(fixture.vice, 'mods');
            const vise = migrating ? addVise(fixture.vice) : null;
            if (phase === 'restore' || migrating)
                await runSetup('install', installationLayout(fixture.vice), fixture.game, {...options, requestedLoader:reverse?'vise':'vicehook'});
            const from = reverse ? vise : vice, to = reverse ? vice : vise;
            const originalSource = Buffer.from('\uFEFF[Source]\r\nMode=folder\r\nFolder=C:\\Música de prueba\\Noche\r\n', 'utf16le');
            const originalDestination = Buffer.from('[Source]\nMode=app\n');
            if (conflicting) {
                fs.writeFileSync(path.join(from, 'TheBigRadVIo.ini'), originalSource);
                fs.writeFileSync(path.join(to, 'TheBigRadVIo.ini'), originalDestination);
            }
            const child = spawnSync(process.execPath, [fileURLToPath(import.meta.url), '--interrupt', fixture.root, phase], {encoding: 'utf8'});
            assert.equal(child.status, 80, child.stderr);
            const recovering = installationLayout(fixture.vice);
            await authorizeRecoveryGame(recovering, fixture.game, options.resourceList);
            const policy = recoveryPolicy(recovering, fixture.game, options.resourceList);
            if (phase === 'migration-ini') {
                const journal = JSON.parse(fs.readFileSync(path.join(fixture.game, 'TheBigRadVIo-game-transaction.json'), 'utf8'));
                const backup = journal.moves.find(({to}) => path.basename(to).startsWith('TheBigRadVIo.ini.backup-')).to;
                fs.appendFileSync(backup, ' foreign edit');
                await assert.rejects(withLock(fixture.vice, () => withLock(fixture.game,
                    () => SetupTransaction.recover(fixture.vice, fixture.game, policy))), /Transaction file changed/);
                fs.writeFileSync(backup, originalDestination);
            }
            let recoveredPlan;
            await withLock(fixture.vice, () => withLock(fixture.game, async () => {
                assert.equal(await SetupTransaction.recover(fixture.vice, fixture.game, policy, plan => { recoveredPlan = plan; }), true);
            }));
            assert.equal(Boolean(installationLayout(fixture.vice).manifest), phase === 'move' || migrating);
            if (migrating) {
                assert.equal(installationLayout(fixture.vice).manifest.loader, reverse ? 'vicehook' : 'vise');
                assert(!fs.existsSync(path.join(from, reverse ? 'TheBigRadVIoVise.asi' : 'zTheBigRadVIo.dll')));
                assert(fs.existsSync(path.join(to, reverse ? 'zTheBigRadVIo.dll' : 'TheBigRadVIoVise.asi')));
            }
            if (conflicting) {
                const backup = recoveredPlan.moves.find(({to}) => path.basename(to).startsWith('TheBigRadVIo.ini.backup-')).to;
                assert.equal(path.dirname(backup), to);
                assert.deepEqual(fs.readFileSync(backup), originalDestination);
                assert.deepEqual(fs.readFileSync(path.join(to, 'TheBigRadVIo.ini')), originalSource);
                assert(!fs.existsSync(path.join(from, 'TheBigRadVIo.ini')));
            }
            assert(!fs.existsSync(path.join(fixture.game, 'TheBigRadVIo-game-transaction.json')));
            if (phase==='restore') {
                for (const [name, sha] of options.resourceList) assert.equal(await digest(path.join(fixture.game, name)), sha);
            }
        }
        console.log('Installer fixtures passed: shared install, update, uninstall, original hashes, foreign edits, Unicode/source/YTM settings, legacy YTM guard, two-way INI backup and interrupted migration recovery.');
    } finally {
        const resolved = fs.realpathSync(root);
        assert.equal(path.dirname(resolved), fs.realpathSync(fixtures));
        assert(path.basename(resolved).startsWith('setup-test-'));
        fs.rmSync(resolved, {recursive: true, force: true});
    }
}
