// Save-file logic for the installer: parsing, verification and the checksum.
//
// It lives in its own file for ONE reason -- it has no browser dependencies, so
// `node` can import it and tools/check_savefile.mjs can test it. Everything that
// needs a DOM, a serial port or IndexedDB stays in installer.js. Nothing here
// may reach for `window`, `document` or `navigator`.
//
// The format is produced by save.cpp on the board:
//
//   # TamaPoke save, N bytes. Paste this whole block back.
//   # board <efuse MAC>  added by the installer, so a restore can tell boards apart
//   IMPORT <hex>      one chunk, repeated
//   IMPORT            the commit line, exactly once, last
//
// and the decoded blob is:
//
//   off 0   'T','K','P','S'
//   off 4   version
//   off 5   u16  field count
//   off 7   0
//   off 8   the fields
//   end-2   u16  CRC-16/CCITT-FALSE over everything before it
//
// A field is [namespace in v2/v3], key length, key, kind, value length, value.
// The length is u16 in v1/v2 and u32 in v3. Namespace 0 is the original game;
// 1 is the dedicated collection. v1 implicitly uses namespace 0.
//
// The same verifyBackup() runs on BOTH directions on purpose: the block we hand
// a player is checked by the identical function that checks the block they hand
// back. A backup is only worth having if it was verified at the moment it was
// taken -- the firmware validates on restore, but by then the save it was meant
// to protect may be long gone.

export const SAVE_MAGIC = 'TKPS';
export const SAVE_VERSION = 3;
export const SAVE_TRANSFER_MAX = 262144;
export const SAVE_HEADER_BYTES = 8;
export const SAVE_CRC_BYTES = 2;

// CRC-16/CCITT-FALSE: init 0xFFFF, poly 0x1021, MSB first, no reflection and no
// final xor. Byte-for-byte the crc16() in save.cpp. Its standard check value --
// "123456789" gives 0x29B1 -- is asserted in the tests, so this is pinned
// against the published definition rather than against a copy of itself.
export function crc16(bytes) {
  let c = 0xffff;
  for (const b of bytes) {
    c ^= b << 8;
    for (let i = 0; i < 8; i++) c = (c & 0x8000) ? ((c << 1) ^ 0x1021) & 0xffff : (c << 1) & 0xffff;
  }
  return c & 0xffff;
}

export function hexToBytes(hex) {
  if (hex.length % 2) throw new Error('hex has an odd number of digits');
  if (!/^[0-9a-f]*$/i.test(hex)) throw new Error('hex contains a non-hex digit');
  const out = new Uint8Array(hex.length / 2);
  for (let i = 0; i < out.length; i++) {
    const byte = Number.parseInt(hex.slice(i * 2, i * 2 + 2), 16);
    if (Number.isNaN(byte)) throw new Error('hex contains a non-hex digit');
    out[i] = byte;
  }
  return out;
}

const HEADER_RE = /^#\s*TamaPoke save,\s*(\d+)\s*bytes/i;
const BOARD_RE = /^#\s*board\s+([0-9A-Fa-f]{6,16})\s*$/i;

// Splits the text into console commands and pulls out the byte count the board
// declared. Format only -- verifyBackup() is what decides whether it is sound.
export function parseBackup(text) {
  const lines = String(text).split(/\r?\n/).map((line) => line.trim()).filter(Boolean);
  const commands = [];
  let declared = null;
  let board = null;
  let sawCommit = false;
  let bytes = 0;
  for (const line of lines) {
    if (line.startsWith('#')) {
      const match = HEADER_RE.exec(line);
      if (match) declared = Number.parseInt(match[1], 10);
      const from = BOARD_RE.exec(line);
      if (from) board = from[1].toUpperCase();
      continue;
    }
    if (sawCommit) throw new Error('there is content after the final IMPORT line');
    if (line === 'IMPORT') {
      sawCommit = true;
      commands.push(line);
      continue;
    }
    if (!/^IMPORT [0-9a-fA-F]+$/.test(line)) {
      throw new Error(`unrecognised backup line: ${line.slice(0, 32)}`);
    }
    const hex = line.slice(7);
    if (hex.length % 2) throw new Error('a data line has an odd number of hex digits');
    bytes += hex.length / 2;
    if (bytes > SAVE_TRANSFER_MAX) throw new Error('backup exceeds the transfer limit');
    commands.push(line);
  }
  if (!sawCommit) throw new Error('backup is missing its final IMPORT commit line');
  if (commands.length < 2) throw new Error('backup has no data, only a commit line');
  const hex = commands.slice(0, -1).map((line) => line.slice(7)).join('');
  return { commands, declared, board, blob: hexToBytes(hex) };
}

// Everything parseBackup() checks, plus the parts that decide whether the bytes
// are actually a sound save: the declared length, the magic, the version and the
// checksum. Throws with a specific reason; returns what a caller needs.
export function verifyBackup(text) {
  const parsed = parseBackup(text);
  const { blob, declared } = parsed;

  // The board says how many bytes it produced. Comparing against it is what
  // catches a TRUNCATED capture -- a serial read that stopped early still ends
  // with a plausible commit line, and without this the result was accepted and
  // handed over as a backup. A quietly partial backup is worse than none.
  if (declared !== null && blob.length !== declared) {
    throw new Error(`backup is ${blob.length} bytes but declares ${declared}`);
  }
  if (blob.length < SAVE_HEADER_BYTES + SAVE_CRC_BYTES) {
    throw new Error(`backup is too short to be a save (${blob.length} bytes)`);
  }
  const magic = String.fromCharCode(...blob.slice(0, 4));
  if (magic !== SAVE_MAGIC) throw new Error('this is not a TamaPoke save');
  if (blob.length > SAVE_TRANSFER_MAX) throw new Error('backup exceeds the transfer limit');
  if (blob[4] < 1 || blob[4] > SAVE_VERSION) {
    throw new Error(`save format version ${blob[4]}, this page understands ${SAVE_VERSION}`);
  }
  const body = blob.subarray(0, blob.length - SAVE_CRC_BYTES);
  const want = blob[blob.length - 2] | (blob[blob.length - 1] << 8);
  const got = crc16(body);
  if (got !== want) {
    throw new Error(`checksum mismatch: the data says ${hex4(want)}, the bytes give ${hex4(got)}`);
  }
  const entries = readEntries(blob);
  return { ...parsed, fields: entries.length, version: blob[4] };
}

const GAME_FIELDS = new Map([
  ['init', 3], ['petA', 7], ['petB', 7], ['plyA', 7], ['plyB', 7],
  ['pbA', 7], ['pbB', 7], ['fxA', 7], ['fxB', 7], ['bag', 7],
  ['lang', 1], ['snd', 3], ['vol', 1], ['brt', 1],
  ['lvspd', 1], ['fwlv', 1], ['eggnew', 1], ['stepen', 1], ['pknen', 1], ['colv', 1],
]);
// Old keys are retained by firmware upgrades and are backed up when present.
for (const key of ['full', 'joy', 'ene', 'hyg', 'poop', 'wgt', 'crack', 'mist', 'lend',
  'bond', 'ivat', 'ivdf', 'ivsp', 'ivhp', 'gatk', 'gdef', 'gspe', 'tatk', 'tdef', 'tspe',
  'mvlv', 'evop', 'slpa', 'avtr', 'reg', 'regn']) GAME_FIELDS.set(key, 1);
for (const key of ['spec', 'eggT']) GAME_FIELDS.set(key, 2);
for (const key of ['sleep', 'froz', 'bk', 'shy', 'eshy', 'stpk', 'rtpn']) GAME_FIELDS.set(key, 3);
for (const key of ['badg', 'badh', 'strk', 'bstrk', 'medal', 'tmedal', 'mstone',
  'ghi', 'shi', 'qhi', 'mhi']) GAME_FIELDS.set(key, 4);
for (const key of ['dexn', 'eggT2']) GAME_FIELDS.set(key, 5);
for (const key of ['age', 'seen', 'cday']) GAME_FIELDS.set(key, 6);
for (const key of ['mvs', 'eggR', 'badgX', 'badhX', 'dexreg', 'dexsh', 'party', 'box']) GAME_FIELDS.set(key, 7);
for (const key of ['nick', 'tnam']) GAME_FIELDS.set(key, 8);
const u16 = (bytes, at) => bytes[at] | (bytes[at + 1] << 8);
const u32 = (bytes, at) => u16(bytes, at) + u16(bytes, at + 2) * 0x10000;
const COLLECTION_MAX_BYTES = 96 * 1024;

function collectionValid(bytes) {
  const n = bytes.length;
  if (n < 20 || n > COLLECTION_MAX_BYTES) return false;
  const magic = String.fromCharCode(...bytes.subarray(0, 4));
  let dims;
  if (magic === 'KBC3') {
    if (n < 24 || u32(bytes, 8) !== n) return false;
    dims = u16(bytes, 6);
    if (dims < 16 || dims > n - 8) return false;
  } else if (magic === 'KBC2') {
    if (u16(bytes, 6) !== n) return false;
    dims = 12;
  } else return false;
  if (crc16(bytes.subarray(0, n - 2)) !== u16(bytes, n - 2)) return false;
  const stride = u16(bytes, dims);
  const party = u16(bytes, dims + 2), box = u16(bytes, dims + 4);
  const offset = dims + 6, records = party + box;
  if (stride < 2 || !party || party > 6 || !box || box > 1200
      || stride > Math.floor((n - offset - 2) / records)) return false;
  for (let i = 0; i < records; i++) {
    // The board checks species support; the browser must not freeze its dex ceiling.
    if (u16(bytes, offset + i * stride) > 0x7fff) return false;
  }
  return true;
}

// v1 has no namespace byte. v2/v3 distinguish the original game from the
// collection partition. Unknown namespaces/keys cannot be skipped in v2/v3.
function readEntries(blob) {
  if (blob.length < SAVE_HEADER_BYTES + SAVE_CRC_BYTES || blob[7]
      || blob[4] < 1 || blob[4] > SAVE_VERSION) throw new Error('unsupported save header');
  let at = SAVE_HEADER_BYTES;
  const end = blob.length - SAVE_CRC_BYTES;
  const lengthBytes = blob[4] >= 3 ? 4 : 2;
  const entries = [];
  const seen = new Set();
  while (at < end) {
    const space = blob[4] >= 2 ? blob[at++] : 0;
    if (space !== 0 && space !== 1) throw new Error('unknown save namespace');
    const klen = blob[at++];
    if (!klen || klen > 15 || klen + 1 + lengthBytes > end - at) throw new Error('invalid field key length');
    const keyBytes = blob.subarray(at, at + klen);
    if (keyBytes.some((b) => b < 33 || b > 126)) throw new Error('invalid field key');
    const key = String.fromCharCode(...keyBytes);
    at += klen;
    const kind = blob[at++];
    const length = lengthBytes === 4 ? u32(blob, at) : u16(blob, at);
    at += lengthBytes;
    const width = [0, 1, 1, 1, 2, 2, 4][kind] || 0;
    if (kind < 1 || kind > 8 || length > COLLECTION_MAX_BYTES || length > end - at
        || (width && length !== width) || (kind === 7 && !length)
        || (kind === 8 && (length >= 63 || blob.subarray(at, at + length).includes(0)))
        || (kind === 3 && blob[at] > 1)) throw new Error('invalid field value length or kind');
    const id = `${space}/${key}`;
    if (seen.has(id)) throw new Error('duplicate save field');
    seen.add(id);
    if (blob[4] >= 2 && (space === 0 ? GAME_FIELDS.get(key) !== kind
      : !((key === 'active' && kind === 3) || (['cbA', 'cbB'].includes(key) && kind === 7)))) {
      throw new Error('unknown save field or namespace');
    }
    entries.push({ space, key, kind, value: blob.subarray(at, at + length) });
    at += length;
  }
  if (at !== end || entries.length !== u16(blob, 5)) throw new Error('save field count or length mismatch');
  const active = entries.some((e) => e.space === 1 && e.key === 'active' && e.value[0]);
  if (blob[4] >= 2 && (!active || !entries.some((e) => e.space === 1 && ['cbA', 'cbB'].includes(e.key)
    && collectionValid(e.value)))) throw new Error('active collection has no valid checkpoint');
  return entries;
}

function hex4(v) {
  return `0x${v.toString(16).toUpperCase().padStart(4, '0')}`;
}

function ckptPayload(value, magic, minSize) {
  if (value.length < minSize + SAVE_CRC_BYTES) return null;
  if (value[0] !== magic[0] || value[1] !== magic[1] ||
      value[2] !== magic[2] || value[3] !== magic[3]) return null;
  const total = u16(value, 6);
  const bodyEnd = total - SAVE_CRC_BYTES;
  if (bodyEnd < minSize || total > value.length) return null;
  if (crc16(value.subarray(0, bodyEnd)) !== u16(value, bodyEnd)) return null;
  return { size: bodyEnd, gen: u32(value, 8), view: value.subarray(0, bodyEnd) };
}

// Reads the few fields worth showing a player, so a stored backup can be
// labelled with something recognisable instead of only a timestamp. Prefers the
// newest intact TKP1/TKY1 checkpoints (modern v4+/v5+ saves no longer mirror
// legacy keys), falling back to legacy tnam/dexn/age for older v1 backups.
//
// Deliberately TOLERANT: it is only used for a label, so anything it cannot make
// sense of comes back undefined rather than throwing and losing the backup a
// player is trying to keep.
export function describeBackup(blob) {
  const out = {};
  try {
    let bestPet = null;
    let bestPly = null;
    let legacyTrainer;
    let legacyDex;
    let legacyAge;
    for (const { space, key, value } of readEntries(blob)) {
      if (space !== 0) continue;
      const len = value.length;
      if (key === 'petA' || key === 'petB') {
        const c = ckptPayload(value, [0x54, 0x4b, 0x50, 0x31], 70); // "TKP1"
        if (c && (!bestPet || c.gen > bestPet.gen)) bestPet = c;
      } else if (key === 'plyA' || key === 'plyB') {
        const c = ckptPayload(value, [0x54, 0x4b, 0x59, 0x31], 42); // "TKY1"
        if (c && (!bestPly || c.gen > bestPly.gen)) bestPly = c;
      } else if (key === 'tnam' && len) legacyTrainer = trimText(value);
      else if (key === 'dexn' && len >= 2) legacyDex = (value[0] | (value[1] << 8)) << 16 >> 16;
      else if (key === 'age' && len >= 4) legacyAge = u32(value, 0);
    }
    if (bestPet) {
      const v = bestPet.view;
      out.ageMinutes = u32(v, 12);
      out.dex = (v[20] | (v[21] << 8)) << 16 >> 16;
    } else {
      if (legacyDex !== undefined) out.dex = legacyDex;
      if (legacyAge !== undefined) out.ageMinutes = legacyAge;
    }
    if (bestPly) {
      const v = bestPly.view;
      const dexBytes = u16(v, 12);
      const regions = v[14];
      const extraGyms = v[15];
      const trainerLen = v[16];
      const scalarLen = v[19] || 42;
      const trainerOff = scalarLen + 2 * dexBytes + 4 * extraGyms + 2 * regions;
      if (trainerLen > 0 && trainerOff + trainerLen <= bestPly.size) {
        const name = trimText(v.subarray(trainerOff, trainerOff + trainerLen));
        if (name) out.trainer = name;
      }
    }
    if (!out.trainer && legacyTrainer) out.trainer = legacyTrainer;
  } catch {
    // a label is never worth failing a backup over
  }
  return out;
}

// "ASH · CHARIZARD Lv.30" from describeBackup(). `dex` is web/dex.json -- the names
// and the level rule, generated from the firmware -- and may be null, in which
// case the species is only a number.
export function saveSummary(described, dex) {
  const bits = [];
  if (described?.trainer) bits.push(described.trainer);
  const n = described?.dex;
  if (Number.isInteger(n) && n > 0) {
    const name = dex?.names?.[n] || `dex ${n}`;
    const age = described.ageMinutes;
    if (dex?.minutesPerLevel && Number.isFinite(age) && age >= 0) {
      bits.push(`${name} Lv.${Math.min(dex.maxLevel, 1 + Math.floor(age / dex.minutesPerLevel))}`);
    } else {
      bits.push(name);
    }
  } else if (Number.isInteger(n) && n < 0) {
    bits.push('an egg');
  }
  return bits.join(' \u00b7 ') || 'no details';
}

// Local time, the same clock the history list shows.
export function backupFileName(trainer, date = new Date()) {
  const two = (value) => String(value).padStart(2, '0');
  const stamp = `${date.getFullYear()}-${two(date.getMonth() + 1)}-${two(date.getDate())}-`
    + `${two(date.getHours())}-${two(date.getMinutes())}-${two(date.getSeconds())}`;
  const who = String(trainer || '').replace(/[^A-Za-z0-9]/g, '') || 'save';
  return `tamapoke-${who}-${stamp}.tpsave`;
}

// How long to wait between chunks when the board cannot acknowledge them.
export const UNACKED_CHUNK_PACE_MS = 125;

// Uploads the chunks of an already-verified backup and commits it.
//
// It takes its I/O as arguments rather than reaching for the module-level serial
// port, which is the arrangement link.cpp uses for its transport and for exactly
// the same reason: a test can then drive the protocol without a board or a
// browser. `io` needs { writeLine, waitForAny, pause } and may provide
// { resetQueue, log }.
//
// The acknowledgement is DETECTED, not assumed. `IMPORT` arrived in 2e835611 but
// the `IMPORT MORE` reply only in e7fc43c5, first shipped in v3.15 -- so v2.5,
// v3.3 and v3.4 accept a restore and never answer, and a player on one of those
// is exactly who most needs to get their save off. An earlier version of this
// waited unconditionally and broke them; the one before that always guessed at a
// delay, which drops chunks on a slow board and is only caught by the checksum
// after the entire upload. Probing the first chunk pays the timeout once and is
// right either way.
export async function sendBackup(commands, io) {
  if (!Array.isArray(commands) || commands.length < 2 || commands.at(-1) !== 'IMPORT') {
    throw new Error('sendBackup needs the command list from verifyBackup()');
  }
  const errors = ['IMPORT ODD', 'IMPORT BAD', 'IMPORT FULL'];
  let acknowledges = true;
  let first = true;
  for (const command of commands.slice(0, -1)) {
    await io.writeLine(command);
    if (!acknowledges) {
      await io.pause(UNACKED_CHUNK_PACE_MS);
      continue;
    }
    const reply = await io.waitForAny(['IMPORT MORE', ...errors], first ? 4000 : 8000);
    if (reply && reply !== 'IMPORT MORE') throw new Error(reply);
    if (!reply) {
      // Silence after the FIRST chunk means this firmware cannot acknowledge.
      // Silence later means it stopped, which is a failure.
      if (!first) throw new Error('the board stopped acknowledging save data');
      acknowledges = false;
      io.log?.('This firmware does not acknowledge save chunks (pre-v3.15), so the upload '
               + 'is paced instead. The checksum is still verified before anything is replaced.');
      await io.pause(UNACKED_CHUNK_PACE_MS);
    }
    first = false;
  }
  // A late reply to the probe above must not be read as the commit's answer.
  io.resetQueue?.();
  await io.writeLine('IMPORT');
  const result = await io.waitForAny(['IMPORT OK', 'IMPORT REJECTED', 'IMPORT EMPTY'], 60000);
  if (result !== 'IMPORT OK') throw new Error(result || 'the board did not answer');
  return { acknowledged: acknowledges };
}

function trimText(bytes) {
  let text = '';
  for (const b of bytes) {
    if (!b) break;
    text += String.fromCharCode(b);
  }
  return text.trim();
}
