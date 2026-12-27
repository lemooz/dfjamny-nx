// Pure-JS ZIP / ZIP64 reader using native DecompressionStream('deflate-raw').
// Zero external dependencies; reads central directory through Blob.slice().

const dec = new TextDecoder('utf-8');

async function readSlice(blob, start, length) {
  return new Uint8Array(await blob.slice(start, start + length).arrayBuffer());
}

async function inflateRaw(blob, start, compSize) {
  if (typeof DecompressionStream === 'undefined') {
    throw new Error('This browser lacks DecompressionStream support for deflated ZIP entries.');
  }
  const stream = blob.slice(start, start + compSize).stream().pipeThrough(new DecompressionStream('deflate-raw'));
  const reader = stream.getReader();
  const chunks = [];
  let total = 0;
  while (true) {
    const { done, value } = await reader.read();
    if (done) break;
    chunks.push(value);
    total += value.byteLength;
  }
  const out = new Uint8Array(total);
  let off = 0;
  for (const c of chunks) {
    out.set(c, off);
    off += c.byteLength;
  }
  return out;
}

/**
 * Parses central directory of a ZIP or ZIP64 archive (Blob/File).
 * Returns [{ path, size, compSize, method, readBlob(), readBytes() }].
 */
export async function readZipEntries(blob) {
  const maxTail = Math.min(blob.size, 65557);
  const tailStart = blob.size - maxTail;
  const tail = await readSlice(blob, tailStart, maxTail);
  const tv = new DataView(tail.buffer, tail.byteOffset, tail.byteLength);

  let eocdPos = -1;
  for (let i = tail.length - 22; i >= 0; i--) {
    if (tv.getUint32(i, true) === 0x06054b50) {
      eocdPos = i;
      break;
    }
  }
  if (eocdPos < 0) {
    throw new Error('Not a valid ZIP archive (EOCD record not found).');
  }

  let totalEntries = tv.getUint16(eocdPos + 10, true);
  let cdSize = tv.getUint32(eocdPos + 12, true);
  let cdOffset = tv.getUint32(eocdPos + 16, true);

  // Check for ZIP64 End of Central Directory Locator right before EOCD
  if (eocdPos >= 20 && tv.getUint32(eocdPos - 20, true) === 0x07064b50) {
    const z64EocdOff = Number(tv.getBigUint64(eocdPos - 12, true));
    if (z64EocdOff + 56 <= blob.size) {
      const z64 = await readSlice(blob, z64EocdOff, 56);
      const zv = new DataView(z64.buffer, z64.byteOffset, z64.byteLength);
      if (zv.getUint32(0, true) === 0x06064b50) {
        totalEntries = Number(zv.getBigUint64(32, true));
        cdSize = Number(zv.getBigUint64(40, true));
        cdOffset = Number(zv.getBigUint64(48, true));
      }
    }
  }

  const cd = await readSlice(blob, cdOffset, cdSize);
  const cv = new DataView(cd.buffer, cd.byteOffset, cd.byteLength);
  const entries = [];
  let pos = 0;

  for (let i = 0; i < totalEntries && pos + 46 <= cd.length; i++) {
    if (cv.getUint32(pos, true) !== 0x02014b50) break;
    const method = cv.getUint16(pos + 10, true);
    let compSize = cv.getUint32(pos + 20, true);
    let size = cv.getUint32(pos + 24, true);
    const nameLen = cv.getUint16(pos + 28, true);
    const extraLen = cv.getUint16(pos + 30, true);
    const commentLen = cv.getUint16(pos + 32, true);
    let localOff = cv.getUint32(pos + 42, true);

    const name = dec.decode(cd.subarray(pos + 46, pos + 46 + nameLen)).replace(/\\/g, '/');
    const extraStart = pos + 46 + nameLen;
    const extraEnd = extraStart + extraLen;

    // Parse ZIP64 extra field (0x0001)
    let ep = extraStart;
    while (ep + 4 <= extraEnd) {
      const hdrId = cv.getUint16(ep, true);
      const hdrSz = cv.getUint16(ep + 2, true);
      ep += 4;
      if (hdrId === 0x0001) {
        let zp = ep;
        if (size === 0xffffffff && zp + 8 <= ep + hdrSz) {
          size = Number(cv.getBigUint64(zp, true));
          zp += 8;
        }
        if (compSize === 0xffffffff && zp + 8 <= ep + hdrSz) {
          compSize = Number(cv.getBigUint64(zp, true));
          zp += 8;
        }
        if (localOff === 0xffffffff && zp + 8 <= ep + hdrSz) {
          localOff = Number(cv.getBigUint64(zp, true));
          zp += 8;
        }
      }
      ep += hdrSz;
    }

    pos = extraEnd + commentLen;
    if (name.endsWith('/')) continue;

    const getDataStart = async () => {
      const lh = await readSlice(blob, localOff, 30);
      const lv = new DataView(lh.buffer, lh.byteOffset, lh.byteLength);
      if (lv.getUint32(0, true) !== 0x04034b50) {
        throw new Error(`Corrupt local header for ${name}`);
      }
      const lNameLen = lv.getUint16(26, true);
      const lExtraLen = lv.getUint16(28, true);
      return localOff + 30 + lNameLen + lExtraLen;
    };

    entries.push({
      path: name,
      size,
      compSize,
      method,
      async readBytes() {
        const start = await getDataStart();
        if (method === 0) return readSlice(blob, start, size);
        if (method === 8) return inflateRaw(blob, start, compSize);
        throw new Error(`Unsupported ZIP compression method ${method} in ${name}`);
      },
      async readBlob() {
        const start = await getDataStart();
        if (method === 0) return blob.slice(start, start + size);
        if (method === 8) {
          const bytes = await inflateRaw(blob, start, compSize);
          return new Blob([bytes]);
        }
        throw new Error(`Unsupported ZIP compression method ${method} in ${name}`);
      },
      async *chunks(chunkSize = 16 * 1024 * 1024) {
        const start = await getDataStart();
        if (method === 0) {
          for (let off = 0; off < size; off += chunkSize) {
            yield await readSlice(blob, start + off, Math.min(chunkSize, size - off));
          }
          return;
        }
        if (method === 8) {
          const stream = blob
            .slice(start, start + compSize)
            .stream()
            .pipeThrough(new DecompressionStream('deflate-raw'));
          const reader = stream.getReader();
          while (true) {
            const { done, value } = await reader.read();
            if (done) break;
            yield value;
          }
          return;
        }
        throw new Error(`Unsupported ZIP compression method ${method} in ${name}`);
      },
    });
  }

  return entries;
}
