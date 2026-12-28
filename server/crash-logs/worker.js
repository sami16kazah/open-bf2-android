// The inbox for OpenBF2's crash logs: a Cloudflare Worker that takes a packed log from the app and keeps it for 30
// days in Workers KV. Everything is unpacked and checked first: only plain text in the app's report format is kept, no
// programs, archives, pictures, web pages or anything else, and only logs of errors it does not know yet (errors.js). It
// only takes logs in. There is no way to read one through it: the developer reads them with
// Cloudflare's own tool and login (tools/crash_logs.py). Nobody's network address is stored.
import { connection, errorOf } from './errors.js';

const MAX_BYTES = 300 * 1024;          // as CrashLog.MAX_BYTES
const MAX_TEXT = 1000 * 1000;           // unpacked; a report has at most about 800,000 characters
const MAX_LINE = 2000;
const DAYS = 30;

const answer = (status, text) => new Response(text + '\n', { status, headers: { 'content-type': 'text/plain', 'cache-control': 'no-store' } });

/** The body, or null as soon as it is larger than allowed (its announced length may be wrong). */
async function read(stream, most) {
  const parts = [];
  let size = 0;
  const reader = stream.getReader();
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    size += value.byteLength;
    if (size > most) {
      await reader.cancel();
      return null;
    }
    parts.push(value);
  }
  const all = new Uint8Array(size);
  let at = 0;
  for (const part of parts) {
    all.set(part, at);
    at += part.byteLength;
  }
  return all;
}

// What a report looks like (CrashLog.report): these lines in this order, the mod's files, then the game's log
const HEADER = [/^OpenBF2 log report 1$/, /^code: ([A-Z0-9]{6})$/, /^launcher: build \S.*$/, /^phone: .+, SoC .+, Android \S+$/, /^ended: .+$/,
  /^written: \d{4}-\d\d-\d\d \d\d:\d\d:\d\d UTC$/, /^mod: [A-Za-z0-9_.-]+$/, /^settings now: graphics .+$/, /^files of mods\/[A-Za-z0-9_.-]+:$/];
const FILE = /^  .+(\/| \d+)$/;
const LOG = '\n---- log ----\n[android] game folder ';
// control characters (programs, pictures and terminal commands have them) and invisible or direction-changing ones
const NOT_TEXT = /[\x00-\x08\x0b-\x1f\x7f-\x9f\u200b-\u200f\u202a-\u202e\u2060-\u206f\ufeff]/;

/** The text of a packed upload, or null when it is not one packed text of a sensible size. */
async function unpack(packed) {
  // no extra fields in the packed file's own header: they could carry something the check below does not see
  if (packed.length < 20 || packed[0] !== 0x1f || packed[1] !== 0x8b || packed[2] !== 8 || packed[3] !== 0) return null;
  try {
    const plain = await read(new Response(packed).body.pipeThrough(new DecompressionStream('gzip')), MAX_TEXT);
    return plain && new TextDecoder('utf-8', { fatal: true, ignoreBOM: true }).decode(plain);
  } catch (e) {
    return null;       // damaged, something behind its end, or not UTF-8
  }
}

/** Whether a text is a log report of the app with this code. */
function isReport(text, code) {
  if (NOT_TEXT.test(text)) return false;
  const end = text.indexOf(LOG);
  if (end < 0 || end > 40000) return false;
  const lines = text.slice(0, end).split('\n');
  if (lines.length < HEADER.length || !HEADER.every((form, i) => form.test(lines[i])) || lines[1] !== 'code: ' + code) return false;
  if (!lines.slice(HEADER.length).every((line) => FILE.test(line))) return false;
  for (let at = 0, next; at < text.length; at = next + 1) {
    next = text.indexOf('\n', at);
    if (next < 0) next = text.length;
    if (next - at > MAX_LINE) return false;
  }
  return true;
}

/** What the list shows of a log (KV allows 1024 bytes): its error and lines of its header, plain characters only. */
function about(text, error, what, build, mod) {
  const line = (name) => new RegExp(`^${name}: (.*)$`, 'm').exec(text)[1].replace(/[^ -~]/g, '?');
  return { error, what, build, mod: mod.slice(0, 40), phone: line('phone').split(', SoC ')[0].slice(0, 60), ended: line('ended').slice(0, 160) };
}

export default {
  async fetch(request, env) {
    if (new URL(request.url).pathname !== '/v1/log') return answer(404, 'not found');
    if (request.method !== 'POST') return answer(405, 'only POST');
    const code = request.headers.get('x-report') || '';
    if (!/^[A-HJ-NP-Z2-9]{6}$/.test(code)) return answer(400, 'no report code');
    if (request.headers.get('content-type') !== 'application/gzip') return answer(415, 'only packed logs');
    if (Number(request.headers.get('content-length') || 0) > MAX_BYTES) return answer(413, 'too large');
    // a few uploads a minute from one connection, whatever they hold
    const sender = connection(request.headers.get('cf-connecting-ip') || 'unknown');
    if (env.LIMIT) {
      const { success } = await env.LIMIT.limit({ key: sender });
      if (!success) return answer(429, 'too many');
    }
    if (!request.body) return answer(400, 'empty');
    const body = await read(request.body, MAX_BYTES);
    if (!body) return answer(413, 'too large');
    const text = await unpack(body);
    if (text === null || !isReport(text, code)) return answer(415, 'not a log of the app');
    // a new error, or one we have? The list of errors keeps scrambled marks of senders, never an address
    const { what, build, mod } = errorOf(text);
    const book = env.BOOK.get(env.BOOK.idFromName('errors'));
    try {
      const { answer: now, error, ticket } = await book.take({ what, build, mod, sender });
      if (now === 'often') return answer(429, 'enough for today');
      if (now === 'full') return answer(503, 'full, try later');
      if (now === 'known') return answer(200, 'known');
      const key = new Date().toISOString().slice(0, 19).replace(/:/g, '-') + '_' + code;
      try {
        await env.LOGS.put(key, body.buffer, {
          expirationTtl: DAYS * 24 * 3600,
          metadata: { ...about(text, error, what, build, mod), bytes: body.length },
        });
      } catch (e) {
        await book.undo(ticket);
        throw e;
      }
      return answer(200, 'kept');
    } catch (e) {
      return answer(503, 'full, try later');       // the free plan's daily or storage limit
    }
  },

  /** Every hour: old entries go, and the list of errors is written beside the logs for tools/crash_logs.py. */
  async scheduled(controller, env) {
    const errors = await env.BOOK.get(env.BOOK.idFromName('errors')).sweep();
    if (errors) await env.LOGS.put('errors', JSON.stringify(errors));
  },
};
