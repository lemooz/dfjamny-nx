// Pure-JS port of DefJamFFNY-recomp scripts/langpack.py
// Rebuilds ZARF's Spanish translation files (assets/misc.viv, assets/subtitle.viv,
// fonts/befonts.viv, screens/screens.viv, default.xbe) directly in the browser
// from the player's own Xbox copy + legal DJDELTA1 (.djd) binary deltas.

const DELTA_MAGIC = 'DJDELTA1';
const OP_END = 0;
const OP_COPY = 1;
const OP_ADD = 2;
const XBE_DATA_SECTIONS = new Set(['.rdata', '.data']);

const decLatin1 = new TextDecoder('latin1');
const encAscii = new TextEncoder();

async function sha256Bytes(u8) {
  return new Uint8Array(await crypto.subtle.digest('SHA-256', u8));
}

function bytesEqual(a, b) {
  if (a.length !== b.length) return false;
  for (let i = 0; i < a.length; i++) {
    if (a[i] !== b[i]) return false;
  }
  return true;
}

function readU32BE(u8, off) {
  return ((u8[off] << 24) | (u8[off + 1] << 16) | (u8[off + 2] << 8) | u8[off + 3]) >>> 0;
}

function readU32LE(u8, off) {
  return (u8[off] | (u8[off + 1] << 8) | (u8[off + 2] << 16) | (u8[off + 3] << 24)) >>> 0;
}

function readU16BE(u8, off) {
  return ((u8[off] << 8) | u8[off + 1]) >>> 0;
}

function writeU32BE(u8, off, val) {
  u8[off] = (val >>> 24) & 0xff;
  u8[off + 1] = (val >>> 16) & 0xff;
  u8[off + 2] = (val >>> 8) & 0xff;
  u8[off + 3] = val & 0xff;
}

function writeU32LE(u8, off, val) {
  u8[off] = val & 0xff;
  u8[off + 1] = (val >>> 8) & 0xff;
  u8[off + 2] = (val >>> 16) & 0xff;
  u8[off + 3] = (val >>> 24) & 0xff;
}

// --- EA RefPack (0x10FB / 0x90FB) --------------------------------------------

export function isRefpack(blob) {
  return blob.length >= 5 && (readU16BE(blob, 0) & 0x3eff) === 0x10fb;
}

function readIntBE(u8, off, len) {
  let v = 0;
  for (let i = 0; i < len; i++) v = (v * 256) + u8[off + i];
  return v;
}

export function refpackDecompress(src) {
  const sig = readU16BE(src, 0);
  let pos = 2;
  const step = sig & 0x8000 ? 4 : 3;
  if (sig & 0x0100) pos += step;
  const size = readIntBE(src, pos, step);
  pos += step;

  // Allow up to 3 padding bytes as produced by ZARF's encoder
  const out = new Uint8Array(size + 3);
  let wp = 0;

  while (pos < src.length) {
    const b0 = src[pos++];
    let run = 0;
    let length = 0;
    let dist = 0;
    if (b0 < 0x80) {
      const b1 = src[pos++];
      run = b0 & 3;
      length = ((b0 & 0x1c) >> 2) + 3;
      dist = ((b0 & 0x60) << 3) + b1 + 1;
    } else if (b0 < 0xc0) {
      const b1 = src[pos++];
      const b2 = src[pos++];
      run = (b1 >> 6) & 3;
      length = (b0 & 0x3f) + 4;
      dist = ((b1 & 0x3f) << 8) + b2 + 1;
    } else if (b0 < 0xe0) {
      const b1 = src[pos++];
      const b2 = src[pos++];
      const b3 = src[pos++];
      run = b0 & 3;
      length = ((b0 & 0x0c) << 6) + b3 + 5;
      dist = ((b0 & 0x10) << 12) + (b1 << 8) + b2 + 1;
    } else if (b0 < 0xfc) {
      run = ((b0 & 0x1f) << 2) + 4;
    } else {
      run = b0 & 3;
    }

    if (wp + run > out.length) {
      throw new Error('RefPack literal run overflow');
    }
    out.set(src.subarray(pos, pos + run), wp);
    pos += run;
    wp += run;

    if (length) {
      if (dist > wp || wp + length > out.length) {
        throw new Error('Corrupt RefPack back-reference');
      }
      for (let i = 0; i < length; i++) {
        out[wp] = out[wp - dist];
        wp++;
      }
    }
    if (b0 >= 0xfc) break;
  }

  if (wp < size || wp > size + 3) {
    throw new Error(`RefPack size mismatch: got ${wp}, header ${size}`);
  }
  return out.slice(0, size);
}

export function refpackStore(data) {
  const n = data.length;
  const isLong = n >= (1 << 24);
  const hdrLen = isLong ? 6 : 5;
  const fullBlocks = Math.floor(n / 112);
  const remAfterFull = n - fullBlocks * 112;
  const midRun = remAfterFull & ~3;
  const tailRun = remAfterFull - midRun;
  const totalLen = hdrLen + n + fullBlocks + (midRun ? 1 : 0) + 1;
  const out = new Uint8Array(totalLen);
  let wp = 0;

  if (!isLong) {
    out[wp++] = 0x10;
    out[wp++] = 0xfb;
    out[wp++] = (n >>> 16) & 0xff;
    out[wp++] = (n >>> 8) & 0xff;
    out[wp++] = n & 0xff;
  } else {
    out[wp++] = 0x90;
    out[wp++] = 0xfb;
    out[wp++] = (n >>> 24) & 0xff;
    out[wp++] = (n >>> 16) & 0xff;
    out[wp++] = (n >>> 8) & 0xff;
    out[wp++] = n & 0xff;
  }

  let pos = 0;
  while (n - pos >= 4) {
    const run = Math.min(112, (n - pos) & ~3);
    out[wp++] = 0xe0 + ((run - 4) >> 2);
    out.set(data.subarray(pos, pos + run), wp);
    wp += run;
    pos += run;
  }
  out[wp++] = 0xfc + tailRun;
  if (tailRun) {
    out.set(data.subarray(pos, pos + tailRun), wp);
    wp += tailRun;
  }
  return out;
}

// --- EA BIGF / BIG4 archives -------------------------------------------------

export function isBig(blob) {
  if (blob.length < 16) return false;
  const sig = decLatin1.decode(blob.subarray(0, 4));
  return sig === 'BIGF' || sig === 'BIG4';
}

export function bigEntries(blob) {
  const count = readU32BE(blob, 8);
  let pos = 16;
  const out = [];
  for (let i = 0; i < count; i++) {
    const off = readU32BE(blob, pos);
    const size = readU32BE(blob, pos + 4);
    let end = pos + 8;
    while (end < blob.length && blob[end] !== 0) end++;
    if (end >= blob.length) throw new Error('Corrupt BIG directory entry');
    const name = decLatin1.decode(blob.subarray(pos + 8, end));
    if (off + size > blob.length) {
      throw new Error(`Archive entry '${name}' runs past end of file`);
    }
    out.push({ name, off, size, dirPos: pos });
    pos = end + 1;
  }
  return out;
}

export function bigAlignment(entries) {
  let align = 4096;
  while (align > 1 && entries.some((e) => e.off % align !== 0)) {
    align = Math.floor(align / 2);
  }
  return align;
}

export function bigFind(entries, name) {
  const low = name.toLowerCase();
  const hit = entries.find((e) => e.name.toLowerCase() === low);
  if (!hit) throw new Error(`Archive entry not found: '${name}'`);
  return hit;
}

export function bigReplace(blob, replacements) {
  const entries = bigEntries(blob);
  const align = bigAlignment(entries);
  let totalLen = blob.length;
  const appends = [];
  for (const e of entries) {
    if (!replacements.has(e.name)) continue;
    const data = replacements.get(e.name);
    const pad = (align - (totalLen % align)) % align;
    const start = totalLen + pad;
    appends.push({ dirPos: e.dirPos, pad, start, data });
    totalLen = start + data.length;
  }

  const out = new Uint8Array(totalLen);
  out.set(blob, 0);
  let wp = blob.length;
  for (const a of appends) {
    wp += a.pad;
    writeU32BE(out, a.dirPos, a.start);
    writeU32BE(out, a.dirPos + 4, a.data.length);
    out.set(a.data, wp);
    wp += a.data.length;
  }
  // EA BIG stores total archive size as little-endian u32 at offset 4
  writeU32LE(out, 4, totalLen);
  return out;
}

function unpackEntry(raw) {
  return isRefpack(raw) ? refpackDecompress(raw) : raw;
}

function repackEntry(originalRaw, data) {
  return isRefpack(originalRaw) ? refpackStore(data) : data;
}

// --- DJDELTA1 binary deltas --------------------------------------------------

export async function deltaApply(delta, source) {
  if (delta.length < 81 || decLatin1.decode(delta.subarray(0, 8)) !== DELTA_MAGIC) {
    throw new Error('Invalid language pack delta header');
  }
  const srcSize = readU32LE(delta, 8);
  const dstSize = readU32LE(delta, 12);
  const srcHash = delta.subarray(16, 48);
  const dstHash = delta.subarray(48, 80);

  if (source.length !== srcSize) {
    throw new Error(`Delta source size mismatch (${source.length} vs ${srcSize})`);
  }
  const actualSrcHash = await sha256Bytes(source);
  if (!bytesEqual(actualSrcHash, srcHash)) {
    throw new Error('Delta was made for a different original file (SHA-256 mismatch)');
  }

  const out = new Uint8Array(dstSize);
  let pos = 80;
  let wp = 0;

  while (true) {
    if (pos >= delta.length) throw new Error('Delta truncated (missing OP_END)');
    const op = delta[pos++];
    if (op === OP_END) break;
    if (op === OP_COPY) {
      if (pos + 8 > delta.length) throw new Error('Delta OP_COPY truncated');
      const off = readU32LE(delta, pos);
      const len = readU32LE(delta, pos + 4);
      pos += 8;
      if (off + len > source.length || wp + len > dstSize) {
        throw new Error('Delta OP_COPY out of bounds');
      }
      out.set(source.subarray(off, off + len), wp);
      wp += len;
    } else if (op === OP_ADD) {
      if (pos + 4 > delta.length) throw new Error('Delta OP_ADD truncated');
      const len = readU32LE(delta, pos);
      pos += 4;
      if (pos + len > delta.length || wp + len > dstSize) {
        throw new Error('Delta OP_ADD out of bounds');
      }
      out.set(delta.subarray(pos, pos + len), wp);
      pos += len;
      wp += len;
    } else {
      throw new Error(`Unknown delta opcode ${op}`);
    }
  }

  if (wp !== dstSize) {
    throw new Error(`Delta output size mismatch (${wp} vs ${dstSize})`);
  }
  const actualDstHash = await sha256Bytes(out);
  if (!bytesEqual(actualDstHash, dstHash)) {
    throw new Error('Delta output SHA-256 verification failed');
  }
  return out;
}

// --- XBE data-section safety check -------------------------------------------

export function xbeCheckDataOnly(original, patched) {
  if (original.length !== patched.length) {
    throw new Error('default.xbe must keep its exact size');
  }
  const base = readU32LE(original, 0x104);
  const count = readU32LE(original, 0x11c);
  const headers = readU32LE(original, 0x120) - base;
  const allowed = [];
  for (let i = 0; i < count; i++) {
    const pos = headers + i * 56;
    const raw = readU32LE(original, pos + 12);
    const rawSize = readU32LE(original, pos + 16);
    const nameVa = readU32LE(original, pos + 20);
    const nameAt = nameVa - base;
    let end = nameAt;
    while (end < original.length && original[end] !== 0) end++;
    const name = decLatin1.decode(original.subarray(nameAt, end));
    if (XBE_DATA_SECTIONS.has(name)) {
      allowed.push([raw, raw + rawSize]);
    }
  }
  for (let i = 0; i < original.length; i++) {
    if (original[i] !== patched[i]) {
      if (!allowed.some(([lo, hi]) => i >= lo && i < hi)) {
        throw new Error(`default.xbe modified byte 0x${i.toString(16)} outside .rdata/.data`);
      }
    }
  }
}

// --- language.ini parser & recursive pack applier ----------------------------

export function parseLanguageIni(text) {
  const clean = text.replace(/^\uFEFF/, '');
  let section = '';
  const meta = {};
  const files = [];

  for (const rawLine of clean.split(/\r?\n/)) {
    const line = rawLine.trim();
    if (!line || line.startsWith(';') || line.startsWith('#')) continue;
    const secMatch = line.match(/^\[([^\]]+)\]$/);
    if (secMatch) {
      section = secMatch[1].trim().toLowerCase();
      continue;
    }
    const eq = line.indexOf('=');
    if (eq < 0) continue;
    const key = line.slice(0, eq).trim();
    const val = line.slice(eq + 1).trim();
    if (section === 'language') {
      meta[key] = val;
    } else if (section === 'files') {
      const parts = key.split('|').map((p) => p.trim());
      if (!parts.length || parts.some((p) => !p || p.includes('..'))) {
        throw new Error(`Invalid target path in language.ini: ${key}`);
      }
      if (!val.endsWith('.djd') || val.includes('..')) {
        throw new Error(`Invalid delta path in language.ini: ${val}`);
      }
      files.push({ parts, patch: val });
    }
  }

  if (meta.schema !== '1') {
    throw new Error(`Unsupported language.ini schema (expected 1, got ${meta.schema})`);
  }
  if (!files.length) {
    throw new Error('language.ini [files] section is empty');
  }
  return { meta, files };
}

async function rebuildBlob(blob, edits) {
  const whole = edits.filter((e) => e.parts.length === 0);
  if (whole.length > 0) {
    if (edits.length !== 1) throw new Error('Conflicting whole-file and sub-entry edits');
    return deltaApply(whole[0].delta, blob);
  }
  if (!isBig(blob)) throw new Error('Expected EA BIG archive for nested language patch');
  const entries = bigEntries(blob);
  const grouped = new Map();
  for (const ed of edits) {
    const hit = bigFind(entries, ed.parts[0]);
    if (!grouped.has(hit.name)) grouped.set(hit.name, []);
    grouped.get(hit.name).push({ parts: ed.parts.slice(1), delta: ed.delta });
  }
  const replacements = new Map();
  for (const [name, subEdits] of grouped.entries()) {
    const hit = bigFind(entries, name);
    const raw = blob.subarray(hit.off, hit.off + hit.size);
    const rebuilt = await rebuildBlob(unpackEntry(raw), subEdits);
    replacements.set(name, repackEntry(raw, rebuilt));
  }
  return bigReplace(blob, replacements);
}

/**
 * Applies a language pack entirely in memory and returns Map<relativePath, Uint8Array>.
 *
 * @param {object} opts
 * @param {string} opts.iniText - contents of language.ini
 * @param {(patchPath: string) => Promise<Uint8Array>} opts.readPatch
 * @param {(relPath: string) => Promise<Uint8Array>} opts.readGameFile
 * @param {(done: number, total: number, relPath: string) => void} [opts.onProgress]
 */
export async function applyLanguagePack({ iniText, readPatch, readGameFile, onProgress = null }) {
  const { meta, files } = parseLanguageIni(iniText);
  const byFile = new Map();
  for (const item of files) {
    const key = item.parts[0].toLowerCase();
    const delta = await readPatch(item.patch);
    if (!byFile.has(key)) {
      byFile.set(key, { relPath: item.parts[0], edits: [] });
    }
    byFile.get(key).edits.push({ parts: item.parts.slice(1), delta });
  }

  const ordered = [...byFile.values()].sort((a, b) =>
    a.relPath.toLowerCase().localeCompare(b.relPath.toLowerCase())
  );
  const out = new Map();
  let done = 0;
  for (const group of ordered) {
    if (onProgress) onProgress(done, ordered.length, group.relPath);
    const orig = await readGameFile(group.relPath);
    const rebuilt = await rebuildBlob(orig, group.edits);
    if (group.relPath.toLowerCase() === 'default.xbe') {
      xbeCheckDataOnly(orig, rebuilt);
    }
    out.set(group.relPath, rebuilt);
    done++;
    if (onProgress) onProgress(done, ordered.length, group.relPath);
  }
  return { meta, files: out };
}
