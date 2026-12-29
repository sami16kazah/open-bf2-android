// Which error a log shows, and whether its log is worth keeping: full logs of new errors only, each error once per
// sender, and no sender can fill the inbox. The app sends an error once by itself; this holds for people who do not use
// the app too.
const DAY = 24 * 3600 * 1000;
export const LIMITS = {
  logs: 3,              // full logs of one error in one build, each from another sender; the rest is only counted
  newPerSender: 5,      // errors one sender can report a day
  logsPerDay: 100,      // full logs of all senders a day
  days: 30,             // how long an error and its senders' marks are remembered after they came in
};

/** The apps' own libraries (the second row: the Battlefield 2142 port's): where the first of them stand in a crash tells one error from another. */
const OURS = new RegExp('^(libbf2_client(_pr)?|libaidll|libdice_py(27)?|libSDL3|libopenal'
  + '|libmain|libpython3\\.14|libbf2142import)\\.so$');

/**
 * The engine's own fatal message (BF2Log.cpp), on one line with its place in the source, or null. The game ends right
 * after it; in builds before v2026.12.29 a second crash that has nothing to do with it followed. As CrashLog.fatal.
 */
export function fatal(log) {
  const at = log.lastIndexOf('\nFATAL ERROR: ');
  if (at < 0) return null;
  const text = log.slice(at + 1, at + 6000).split('\nCurrent confile:', 1)[0];
  const says = /^(?:Text|Expression): *(\S.*)$/m.exec(text)?.[1] ?? text.slice(13).split('\n', 1)[0];
  const place = /^File: *(?:.*[/\\])?([^/\\\n]+)\nLine: *(\d+)/m.exec(text);
  const python = [...text.matchAll(/^stderr: (?!Traceback)(\S.*)$/gm)].pop();
  const one = (s) => s.replace(/\s+/g, ' ').trim().slice(0, 160) || '?';
  return one(says) + (python ? ' ... ' + one(python[1]) : '') + (place ? ` (${place[1]}:${place[2]})` : '');
}

/** The error a checked report shows ("signal 11: libaidll.so+0x1f9058 < ...") and the build it happened in. */
export function errorOf(text) {
  const start = text.indexOf('\n---- log ----\n');
  const head = text.slice(0, start), log = text.slice(start);
  const line = (name) => new RegExp(`^${name}: (.*)$`, 'm').exec(head)[1];
  const mod = line('mod');
  const build = (/^\[android\] build ([^,\n]{1,60}),/m.exec(log) || [0, line('launcher').slice(6, 66)])[1];
  const crash = log.slice(log.lastIndexOf('\n[crash] ') + 1).slice(0, 20000);
  let what = '';
  const signal = /^\[crash\] signal (\d+)/.exec(crash), message = fatal(log);
  if (message) {
    what = 'error: ' + message.replace(/0x[0-9a-fA-F]{9,}|\b\d{7,}\b/g, '#');       // not the addresses of one run
  } else if (signal) {
    let frames = [...crash.matchAll(/^ {2}#\d\d pc \S+ ([^\s+]{1,60})\+(0x[0-9a-f]{1,16})/gm)].map((f) => [f[1], f[2]]);
    // the first frames are the crash report itself, up to the kernel's jump into it
    const jump = frames.findIndex(([lib]) => lib.includes('vdso'));
    frames = frames.slice(jump >= 0 ? jump + 1 : 2);
    const ours = frames.filter(([lib]) => OURS.test(lib)).slice(0, 3).map((f) => f.join('+'));
    if (ours.length) what = `signal ${signal[1]}${OURS.test(frames[0][0]) ? '' : ' in ' + frames[0][0]}: ${ours.join(' < ')}`;
  } else if (crash.startsWith('[crash] Java')) {
    const kind = /([A-Za-z0-9_.$]+(?:Exception|Error))/.exec(crash), place = /^\tat (io\.github\.\S{1,120})/m.exec(crash);
    if (kind) what = `Java ${kind[1].slice(0, 80)}${place ? ' at ' + place[1] : ''}`;
  }
  // no place in the program (out of memory, frozen, quit with an error): one error per kind and mod
  if (!what) what = `${/^[A-Za-z ]+\d*/.exec(line('ended'))?.[0].trim() || 'unknown'}, mod ${mod}`;
  return { what: what.replace(/[^ -~]/g, '?').slice(0, 220), build, mod };
}

/** One home or phone connection: IPv6 gives each one a whole network of addresses, its first half names it. */
export function connection(address) {
  if (!address.includes(':')) return address;
  const [first, rest] = address.split('::');
  const a = first ? first.split(':') : [], b = rest ? rest.split(':') : [];
  const full = rest === undefined ? a : [...a, ...Array(Math.max(0, 8 - a.length - b.length)).fill('0'), ...b];
  return full.slice(0, 4).map((g) => g.toLowerCase().replace(/^0+(?=.)/, '')).join(':');
}

async function mark(...parts) {
  const sum = await crypto.subtle.digest('SHA-256', new TextEncoder().encode(parts.join('\n')));
  return [...new Uint8Array(sum).slice(0, 12)].map((b) => b.toString(16).padStart(2, '0')).join('');
}

export class Errors {
  constructor(storage, now = Date.now) {
    this.storage = storage;
    this.sql = storage.sql;
    this.now = now;
    this.sql.exec('CREATE TABLE IF NOT EXISTS errors (id TEXT PRIMARY KEY, what TEXT, build TEXT, mods TEXT, people INTEGER, first INTEGER, last INTEGER)');
    this.sql.exec('CREATE TABLE IF NOT EXISTS seen (error TEXT, sender TEXT, kept INTEGER, at INTEGER, PRIMARY KEY (error, sender))');
    this.sql.exec('CREATE TABLE IF NOT EXISTS days (who TEXT PRIMARY KEY, day INTEGER, count INTEGER)');
    this.sql.exec('CREATE TABLE IF NOT EXISTS settings (name TEXT PRIMARY KEY, value TEXT)');
    this.sql.exec("INSERT OR IGNORE INTO settings VALUES ('salt', ?)", crypto.randomUUID() + crypto.randomUUID());
  }

  setting(name) { return this.sql.exec('SELECT value FROM settings WHERE name = ?', name).toArray()[0]?.value; }

  count(who) { return this.sql.exec('SELECT count FROM days WHERE who = ?', who).toArray()[0]?.count || 0; }

  add(who, day, by) {
    this.sql.exec('INSERT INTO days VALUES (?, ?, MAX(0, ?)) ON CONFLICT (who) DO UPDATE SET count = MAX(0, count + ?)', who, day, by, by);
  }

  /**
   * answer: "keep" (a new error: keep the log), "known" (counted, or this sender reported it before), "often" (this
   * sender reported enough today), "full" (enough logs came in today).
   */
  async take({ what, build, mod, sender }) {
    const at = this.now(), day = Math.floor(at / DAY);
    const salt = this.setting('salt');
    const error = (await mark(build, what)).slice(0, 12);
    // marks in place of addresses: a secret goes into them, and they differ for each error and each day
    const who = await mark(salt, error, sender), today = await mark(salt, day, sender), all = 'all ' + day;
    return this.storage.transactionSync(() => {
      if (this.sql.exec('SELECT 1 FROM seen WHERE error = ? AND sender = ?', error, who).toArray().length) return { answer: 'known', error };
      if (this.count(today) >= LIMITS.newPerSender) return { answer: 'often', error };
      const logs = this.sql.exec('SELECT COUNT(*) AS n FROM seen WHERE error = ? AND kept = 1', error).toArray()[0].n;
      const keep = logs < LIMITS.logs;
      if (keep && this.count(all) >= LIMITS.logsPerDay) return { answer: 'full', error };
      this.sql.exec('INSERT INTO seen VALUES (?, ?, ?, ?)', error, who, keep ? 1 : 0, at);
      const known = this.sql.exec('SELECT mods FROM errors WHERE id = ?', error).toArray()[0];
      const mods = known ? known.mods.split(' ') : [];
      if (!mods.includes(mod) && mods.length < 12) mods.push(mod);
      this.sql.exec('INSERT INTO errors VALUES (?, ?, ?, ?, 1, ?, ?) ON CONFLICT (id) DO UPDATE SET people = people + 1, last = excluded.last, mods = excluded.mods',
        error, what, build, mods.join(' '), at, at);
      this.add(today, day, 1);
      if (keep) this.add(all, day, 1);
      this.sql.exec("INSERT OR REPLACE INTO settings VALUES ('changed', '1')");
      return { answer: keep ? 'keep' : 'known', error, ticket: { error, who, today, all, day } };
    });
  }

  /** The log could not be stored after all: as if it had not come, so that the app can send it again. */
  undo({ error, who, today, all, day }) {
    this.storage.transactionSync(() => {
      this.sql.exec('DELETE FROM seen WHERE error = ? AND sender = ?', error, who);
      this.sql.exec('UPDATE errors SET people = people - 1 WHERE id = ?', error);
      this.sql.exec('DELETE FROM errors WHERE people <= 0');
      this.add(today, day, -1);
      this.add(all, day, -1);
    });
  }

  /** Forgets what is old, and gives the list of errors when it changed since the last time (else null). */
  sweep() {
    const old = this.now() - LIMITS.days * DAY;
    this.sql.exec('DELETE FROM seen WHERE at < ?', old);
    this.sql.exec('DELETE FROM days WHERE day < ?', Math.floor(this.now() / DAY) - 1);
    this.sql.exec('DELETE FROM errors WHERE last < ?', old);
    if (this.setting('changed') !== '1') return null;
    this.sql.exec("INSERT OR REPLACE INTO settings VALUES ('changed', '0')");
    return this.sql.exec('SELECT id, what, build, mods, people, first, last FROM errors ORDER BY people DESC, last DESC LIMIT 1000').toArray();
  }
}
