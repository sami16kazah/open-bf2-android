# The crash log inbox

After a crash the app can send the game's log by itself, if the player agreed. This folder is the receiving side: a
[Cloudflare Worker](https://developers.cloudflare.com/workers/) (`worker.js`) that keeps each packed log for 30 days in
Workers KV. It only takes logs in; nobody can read one through its address. The app's side is `CrashLog.java` (takes private
words out, packs, sends) and `CrashSender.java` (finds the crash, asks the player).

The Battlefield 2142 port (open-bf2142-adnroid) sends its logs here too, in the same format; its builds are named
"OpenBF2142 <date> <commit>".

## What it accepts

Every upload is unpacked and checked before anything is kept: at most 300 KB packed and 1 MB unpacked, only plain text (no
control, invisible or direction-changing characters), and the report format line by line (`HEADER` in `worker.js`, made by
`CrashLog.report`). Programs, scripts, archives, pictures, web pages, damaged files, files that unpack to something huge and
anything hidden around the text are refused, and one connection gets about 6 uploads a minute. A person can still write a text
that looks like a log. Nothing ever runs or opens it: it stays text.

## New errors only

`errors.js` works out which error a report shows, from the report itself: the build and the engine's own fatal
message, or the first places in the app's libraries where it crashed, or how the game ended and the mod. A Durable Object with a small database counts them (`LIMITS`):

- The app sends an error once per phone, and at most 5 reports a day.
- From one sender the inbox takes each error once, and at most 5 different errors a day.
- Of one error in one build it keeps 3 full logs, each from another sender. Further people are only counted.
- All senders together get 100 full logs a day.
- The same place in a newer build is a new error: then a fix did not work.

A sender is a network address (for IPv6 its first half). The database holds only hashes made with a secret, different for each
error and each day, and forgets them after 30 days. People who change their address can still send invented errors, up to the
daily limit; they show as single reports, below the errors many people have.

It runs on Cloudflare's free plan, which refuses past its limits instead of charging; the app then tries again later.

## Read the logs

```bash
tools/crash_logs.py            # fetches new logs to out/crash-logs and lists the errors, the most common first
tools/crash_logs.py K7F3QX     # one report, by the code the launcher showed the player
```

Treat what arrives as text by strangers. The tool only writes it to text files.

## Set it up (once, or for a fork)

Needs a Cloudflare account and Node 22.13 or later. From the repository's folder:

```bash
npm install --prefix out/wrangler wrangler@4.177.0
cd server/crash-logs
../../out/wrangler/node_modules/.bin/wrangler login --scopes account:read user:read workers_scripts:write workers_kv:write
../../out/wrangler/node_modules/.bin/wrangler kv namespace create LOGS     # its id goes into wrangler.toml
../../out/wrangler/node_modules/.bin/wrangler deploy                       # prints the address
```

The address plus `/v1/log` goes into `INBOX` in `CrashLog.java`. A fork needs its own inbox, or an empty `INBOX`: then the app
does not offer to send logs.

## Test

`tools/test_crash_log.sh` tests the inbox, the app's cleaning and sending, and the reading tool on one PC, without Cloudflare.
