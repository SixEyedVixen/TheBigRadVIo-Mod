import fs from 'node:fs';
import path from 'node:path';
import { createHash, randomUUID } from 'node:crypto';
import { spawnSync } from 'node:child_process';
import { DatabaseSync } from 'node:sqlite';

export const exists = filename => fs.existsSync(filename);
export function check(condition, message) {
    if (!condition) throw new Error(message);
}
export const readJson = filename => JSON.parse(fs.readFileSync(filename, 'utf8').replace(/^\uFEFF/, ''));
const entryAt = filename => fs.lstatSync(filename, {throwIfNoEntry: false});
const uuid = /^[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}$/i;
const sha256 = /^[a-f0-9]{64}$/;
const fileKey = filename => process.platform === 'win32' ? filename.toLowerCase() : filename;

function absoluteFile(filename) {
    check(typeof filename === 'string' && path.isAbsolute(filename) && path.resolve(filename) === filename &&
        !filename.startsWith('\\\\?\\') && !filename.startsWith('\\\\.\\') &&
        !/[:\0]/.test(filename.slice(path.parse(filename).root.length)), 'Invalid transaction path.');
    return filename;
}

// lstat recognizes symbolic links and junctions. Windows can expose other
// reparse tags as ordinary files, so check the native attribute as well.
export function assertUnredirectedPaths(files) {
    const candidates = new Set();
    for (const file of files) {
        let candidate = absoluteFile(file);
        while (!candidates.has(candidate)) {
            candidates.add(candidate);
            check(!entryAt(candidate)?.isSymbolicLink(), 'Redirected transaction path: ' + candidate);
            const parent = path.dirname(candidate);
            if (parent === candidate) break;
            candidate = parent;
        }
    }
    if (process.platform !== 'win32') return;
    const script = [
        "$ErrorActionPreference = 'Stop'",
        '[Console]::InputEncoding = New-Object Text.UTF8Encoding($false)',
        '$paths = ConvertFrom-Json -InputObject ([Console]::In.ReadToEnd())',
        'foreach ($path in $paths) {',
        '  try { $attributes = [IO.File]::GetAttributes($path) }',
        '  catch [IO.FileNotFoundException] { continue }',
        '  catch [IO.DirectoryNotFoundException] { continue }',
        '  if ($attributes -band [IO.FileAttributes]::ReparsePoint) { exit 2 }',
        '}',
        'exit 0',
    ].join('\n');
    const powershell = path.join(process.env.SystemRoot, 'System32', 'WindowsPowerShell', 'v1.0', 'powershell.exe');
    const result = spawnSync(powershell, ['-NoProfile', '-NonInteractive', '-Command', script], {
        input: JSON.stringify([...candidates]), windowsHide: true, timeout: 20000,
    });
    check(result.status !== 2, 'Redirected transaction path (Windows reparse point).');
    check(result.status === 0, 'Unable to verify Windows transaction path attributes: ' + (result.error?.code ?? result.status));
}

export async function digest(filename) {
    const hash = createHash('sha256');
    for await (const chunk of fs.createReadStream(filename)) hash.update(chunk);
    return hash.digest('hex');
}

export function syncFile(filename) {
    const fd = fs.openSync(filename, 'r+');
    try { fs.fsyncSync(fd); }
    finally { fs.closeSync(fd); }
}

export function writeJson(filename, value) {
    const temporary = filename + '.writing';
    const entry = entryAt(temporary);
    check(!entry || (entry.isFile() && !entry.isSymbolicLink()), 'Unsafe transaction staging file: ' + temporary);
    if (entry) fs.unlinkSync(temporary);
    fs.writeFileSync(temporary, JSON.stringify(value, null, 2) + '\n', {flag: 'wx', flush: true});
    fs.renameSync(temporary, filename);
}

export async function withLock(root, fn) {
    const filename = path.join(root, 'TheBigRadVIo-setup-lock.sqlite');
    const sqliteFiles = ['', '-journal', '-wal', '-shm'].map(suffix => filename + suffix);
    assertUnredirectedPaths(sqliteFiles);
    for (const file of sqliteFiles) {
        const entry = entryAt(file);
        check(!entry || (entry.isFile() && entry.nlink === 1), 'Unsafe setup lock path: ' + file);
    }
    const db = new DatabaseSync(filename);
    try {
        db.exec('PRAGMA busy_timeout = 0; CREATE TABLE IF NOT EXISTS setup_lock (active INTEGER); BEGIN IMMEDIATE');
        return await fn();
    } catch (error) {
        if (error.errcode === 5) throw new Error('Another TheBigRadVIo setup operation is using ' + root);
        throw error;
    } finally { db.close(); }
}

function canonicalFile(scope, filename) {
    const relative = path.relative(scope, filename);
    check(relative && !relative.startsWith('..') && !path.isAbsolute(relative), 'Invalid transaction path: ' + filename);
    const parent = path.dirname(filename);
    check(fileKey(fs.realpathSync(parent)) === fileKey(parent), 'Redirected transaction directory: ' + parent);
    const entry = entryAt(filename);
    check(!entry || (entry.isFile() && !entry.isSymbolicLink()), 'Unsafe transaction file: ' + filename);
    return filename;
}

function validatePlan(operation, policy) {
    const {plan} = operation;
    check(plan?.version === 1 && typeof plan.id === 'string' && uuid.test(plan.id) &&
        typeof plan.ready === 'boolean' &&
        [plan.stages, plan.moves, plan.trash].every(group => Array.isArray(group) && group.length <= 128) &&
        Number.isInteger(plan.cursor) && plan.cursor >= 0 && plan.cursor <= plan.moves.length &&
        (plan.ready || plan.cursor === 0), 'Invalid setup transaction.');
    check(operation.game ? fileKey(absoluteFile(plan.game)) === fileKey(operation.game) : plan.game === null,
        'The transaction does not belong to the selected game.');
    check(fileKey(absoluteFile(plan.runner)) === fileKey(operation.root),
        'This transaction belongs to another runner. Open that runner to recover it.');

    const paths = new Set([operation.journal, operation.journal + '.writing']);
    if (operation.marker) paths.add(operation.marker);
    const inis = new Set(policy.inis.map(fileKey));
    const stages = new Map(policy.managed.map(file => [fileKey(file + '.thebigradvio-new-' + plan.id), fileKey(file)]));
    const holds = new Map(policy.managed.map(file => [fileKey(file + '.thebigradvio-old-' + plan.id), fileKey(file)]));
    const originals = new Map(policy.originals.map(({file, original}) => [fileKey(file), original]));
    const track = filename => {
        paths.add(absoluteFile(filename));
        return fileKey(filename);
    };
    function entries(list, allowed) {
        const names = list.map(track);
        const unique = new Set(names);
        check(unique.size === names.length && names.every(name => allowed.has(name)), 'Unauthorized transaction cleanup path.');
        return unique;
    }
    const staged = entries(plan.stages, stages);
    const trash = entries(plan.trash, holds);
    const destinations = new Set();
    for (const move of plan.moves) {
        check(move && typeof move.hash === 'string' && sha256.test(move.hash), 'Invalid transaction move hash.');
        const from = track(move.from), to = track(move.to);
        check(!destinations.has(to), 'Duplicate transaction destination.');
        destinations.add(to);
        const iniBackup = inis.has(from) && to.startsWith(from + '.backup-') && to.endsWith('.bak') &&
            uuid.test(to.slice(from.length + '.backup-'.length, -'.bak'.length));
        const originalPair = (originals.has(from) && to === from + '.thebigradvio-original' && originals.get(from) === move.hash) ||
            (originals.has(to) && from === to + '.thebigradvio-original' && originals.get(to) === move.hash);
        check(from !== to && ((staged.has(from) && stages.get(from) === to) ||
            (trash.has(to) && holds.get(to) === from) || (inis.has(from) && inis.has(to)) ||
            iniBackup || originalPair), 'Unauthorized transaction move.');
    }
    check(!plan.ready || [...trash].every(file => destinations.has(file)), 'Unpaired transaction cleanup path.');
    assertUnredirectedPaths(paths);
    for (const file of paths) operation.file(file);
}

export class SetupTransaction {
    constructor(root, game) {
        this.root = root;
        this.game = game;
        this.journal = path.join(game ?? root, game ? 'TheBigRadVIo-game-transaction.json' : 'TheBigRadVIo-transaction.json');
        this.marker = game && path.join(root, 'TheBigRadVIo-pending-game.json');
        this.plan = {version: 1, id: randomUUID(), runner: root, game, cursor: 0, ready: false,
            stages: [], moves: [], trash: []};
    }

    file(filename) {
        const location = path.resolve(filename);
        for (const base of [this.game, this.root]) {
            if (base && fileKey(location).startsWith(fileKey(base + path.sep))) return canonicalFile(base, location);
        }
        throw new Error('Unsafe transaction path: ' + location);
    }

    stage(destination) {
        const filename = destination + '.thebigradvio-new-' + this.plan.id;
        this.plan.stages.push(this.file(filename));
        return filename;
    }

    hold(filename) {
        const destination = filename + '.thebigradvio-old-' + this.plan.id;
        this.plan.trash.push(this.file(destination));
        return destination;
    }

    move(from, to, hash) {
        check(sha256.test(hash), 'Missing or invalid SHA-256 for ' + from);
        this.plan.moves.push({from: this.file(from), to: this.file(to), hash});
    }

    save() { writeJson(this.file(this.journal), this.plan); }

    async execute(prepare, beforeCommit) {
        if (this.marker) writeJson(this.file(this.marker), {game: this.game});
        this.save();
        try {
            await prepare();
            for (const file of this.plan.stages) syncFile(file);
            beforeCommit();
            this.plan.ready = true;
            this.save();
        } catch (error) {
            if (!this.plan.ready) this.discard();
            throw error;
        }
        await this.finish(false);
    }

    discard(recovering = false) {
        if (recovering) assertUnredirectedPaths([this.journal, ...this.plan.stages, ...(this.marker ? [this.marker] : [])]);
        for (const stage of this.plan.stages) {
            check(stage.endsWith('.thebigradvio-new-' + this.plan.id), 'Invalid transaction staging entry.');
            const filename = this.file(stage);
            if (exists(filename)) fs.unlinkSync(filename);
        }
        fs.unlinkSync(this.file(this.journal));
        if (this.marker && exists(this.marker)) fs.unlinkSync(this.file(this.marker));
    }

    async finish(recovering) {
        const {moves} = this.plan;
        for (; this.plan.cursor < moves.length;) {
            const step = moves[this.plan.cursor];
            const from = this.file(step.from), to = this.file(step.to);
            const moveNeeded = exists(from);
            check(moveNeeded !== exists(to), 'Transaction conflict. Inspect these paths: ' + from + ' and ' + to);
            if (recovering) {
                check(await digest(moveNeeded ? from : to) === step.hash, 'Transaction file changed: ' + (moveNeeded ? from : to));
                assertUnredirectedPaths([from, to, this.journal, this.journal + '.writing']);
                this.file(from);
                this.file(to);
                check(exists(from) === moveNeeded && exists(to) !== moveNeeded, 'Transaction changed during recovery.');
            } else {
                check(moveNeeded, 'Transaction source disappeared: ' + from);
            }
            if (moveNeeded) fs.renameSync(from, to);
            ++this.plan.cursor;
            this.save();
        }
        if (recovering) {
            const confirmed = new Map();
            for (const move of moves) {
                confirmed.delete(move.from);
                confirmed.set(move.to, move.hash);
            }
            for (const [filename, hash] of confirmed) {
                if (!this.plan.trash.includes(filename))
                    check(await digest(this.file(filename)) === hash, 'Recovered file was changed: ' + filename);
            }
        }
        for (const trash of this.plan.trash) {
            check(trash.endsWith('.thebigradvio-old-' + this.plan.id), 'Invalid transaction cleanup entry.');
            const filename = this.file(trash);
            if (!exists(filename)) continue;
            if (recovering) {
                const move = moves.find(step => step.to === trash);
                check(move && await digest(filename) === move.hash, 'Transaction backup changed: ' + filename);
                assertUnredirectedPaths([filename]);
                this.file(filename);
            }
            fs.unlinkSync(filename);
        }
        this.discard(recovering);
    }

    static async recover(root, game, policy, onCommitted = () => {}) {
        const operation = new SetupTransaction(root, game);
        const entry = entryAt(operation.journal);
        if (!entry) return false;
        check(entry.isFile() && !entry.isSymbolicLink() && entry.nlink === 1 && entry.size <= 128 * 1024,
            'Unsafe setup transaction journal.');
        assertUnredirectedPaths([operation.journal]);
        operation.plan = readJson(operation.journal);
        validatePlan(operation, policy);
        if (operation.plan.ready) {
            await operation.finish(true);
            onCommitted(operation.plan);
        } else operation.discard(true);
        return true;
    }
}
