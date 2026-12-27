// Streaming XDVDFS Xbox disc image parser + folder/drag-and-drop readers.
// Reads through Blob.slice() so multi-GB images are never loaded into RAM.

const SECTOR = 2048;
const MAGIC = 'MICROSOFT*XBOX*MEDIA';
const KNOWN_BASES = [0x00000000, 0x0fd90000, 0x02080000, 0x18300000];

async function readBytes(blob, offset, length) {
  if (length <= 0) return new Uint8Array(0);
  return new Uint8Array(await blob.slice(offset, offset + length).arrayBuffer());
}

function ascii(bytes, start, length) {
  let s = '';
  for (let i = 0; i < length; i++) s += String.fromCharCode(bytes[start + i]);
  return s;
}

async function hasMagic(blob, base) {
  if (base + 32 * SECTOR + MAGIC.length > blob.size) return false;
  const sig = await readBytes(blob, base + 32 * SECTOR, MAGIC.length);
  return ascii(sig, 0, MAGIC.length) === MAGIC;
}

async function findBase(blob) {
  for (const base of KNOWN_BASES) {
    if (await hasMagic(blob, base)) return base;
  }
  const err = new Error('No Xbox XDVDFS file system found in this image.');
  err.code = 'notIso';
  throw err;
}

function* walkBst(table) {
  const seen = new Set();
  const stack = [0];
  const view = new DataView(table.buffer, table.byteOffset, table.byteLength);
  while (stack.length) {
    const off = stack.pop();
    if (seen.has(off) || off + 14 > table.length) continue;
    seen.add(off);
    const left = view.getUint16(off, true);
    const right = view.getUint16(off + 2, true);
    const sector = view.getUint32(off + 4, true);
    const size = view.getUint32(off + 8, true);
    const attrs = table[off + 12];
    const len = table[off + 13];
    if (right !== 0 && right !== 0xffff) stack.push(right * 4);
    if (left !== 0 && left !== 0xffff) stack.push(left * 4);
    if (!len || off + 14 + len > table.length) continue;
    yield {
      name: ascii(table, off + 14, len),
      sector,
      size,
      directory: (attrs & 0x10) !== 0,
    };
  }
}

/**
 * Returns [{ path, size, read(offset, length) }] for every file in an Xbox ISO/XISO.
 */
export async function listIsoFiles(blob) {
  const base = await findBase(blob);
  const desc = await readBytes(blob, base + 32 * SECTOR, SECTOR);
  const view = new DataView(desc.buffer, desc.byteOffset, desc.byteLength);
  const rootSector = view.getUint32(0x14, true);
  const rootSize = view.getUint32(0x18, true);
  const files = [];

  async function walk(sector, size, prefix) {
    if (!size || size > 256 * 1024 * 1024) return;
    const table = await readBytes(blob, base + sector * SECTOR, size);
    const children = [...walkBst(table)].sort((a, b) =>
      a.name.toLowerCase().localeCompare(b.name.toLowerCase())
    );
    for (const child of children) {
      const path = prefix ? `${prefix}/${child.name}` : child.name;
      if (child.directory) {
        await walk(child.sector, child.size, path);
      } else {
        const start = base + child.sector * SECTOR;
        if (start + child.size > blob.size) {
          const err = new Error(`Truncated ISO image: ${path} extends past EOF.`);
          err.code = 'notIso';
          throw err;
        }
        files.push({
          path,
          size: child.size,
          read: (offset, length) =>
            readBytes(blob, start + offset, Math.min(length, Math.max(0, child.size - offset))),
        });
      }
    }
  }

  await walk(rootSector, rootSize, '');
  return files;
}

/**
 * Converts a FileList from <input webkitdirectory> into [{ path, size, file, read }].
 */
export function listFolderFiles(fileList) {
  const all = [...fileList];
  if (!all.length) return [];
  const firstRel = (all[0].webkitRelativePath || all[0].name).replace(/\\/g, '/');
  const slash = firstRel.indexOf('/');
  const strip = slash > 0 ? firstRel.slice(0, slash + 1) : '';
  return all.map((file) => {
    const rel = (file.webkitRelativePath || file.name).replace(/\\/g, '/');
    const path = strip && rel.startsWith(strip) ? rel.slice(strip.length) : rel;
    return {
      path,
      size: file.size,
      file,
      read: (offset, length) =>
        readBytes(file, offset, Math.min(length, Math.max(0, file.size - offset))),
    };
  });
}

/**
 * Recursively collects files from a DataTransfer drop event (supports folders & files).
 */
export async function readDataTransferFiles(dataTransfer) {
  const items = dataTransfer?.items ? [...dataTransfer.items] : [];
  const entries = items
    .map((it) => (it.webkitGetAsEntry ? it.webkitGetAsEntry() : null))
    .filter(Boolean);

  if (!entries.length) {
    return [...(dataTransfer?.files || [])].map((file) => ({
      path: (file.webkitRelativePath || file.name).replace(/\\/g, '/'),
      size: file.size,
      file,
      read: (offset, length) =>
        readBytes(file, offset, Math.min(length, Math.max(0, file.size - offset))),
    }));
  }

  const out = [];
  async function visit(entry, prefix) {
    if (entry.isFile) {
      const file = await new Promise((resolve, reject) => entry.file(resolve, reject));
      const path = prefix ? `${prefix}/${entry.name}` : entry.name;
      out.push({
        path,
        size: file.size,
        file,
        read: (offset, length) =>
          readBytes(file, offset, Math.min(length, Math.max(0, file.size - offset))),
      });
    } else if (entry.isDirectory) {
      const reader = entry.createReader();
      const nextPrefix = prefix ? `${prefix}/${entry.name}` : entry.name;
      while (true) {
        const batch = await new Promise((resolve, reject) => reader.readEntries(resolve, reject));
        if (!batch.length) break;
        for (const child of batch) {
          await visit(child, nextPrefix);
        }
      }
    }
  }

  for (const entry of entries) {
    await visit(entry, '');
  }

  // Strip a single common top-level directory when present
  if (out.length > 0 && out.every((f) => f.path.includes('/'))) {
    const firstTop = out[0].path.slice(0, out[0].path.indexOf('/') + 1);
    if (out.every((f) => f.path.startsWith(firstTop))) {
      for (const f of out) f.path = f.path.slice(firstTop.length);
    }
  }
  return out;
}
