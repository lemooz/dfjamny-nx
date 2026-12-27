#!/usr/bin/env python3
"""
install_langpack_ptbr.py -- Applies a DefJamFFNY-recomp DJDELTA1 language pack
(e.g. JJalesTeam-Portuguese_Translation-1.0.0/pt-br-sanvg) onto a copy of the
user's own Xbox game dump, producing sdmc:/switch/defjamx_re/mods/<pack>/game/
with 100% SHA-256 verification of every patched file.

Never modifies the original game/ directory.
"""
import argparse
import configparser
import hashlib
import os
import shutil
import struct
import sys


def refpack_decompress(data: bytes) -> bytes:
    if len(data) < 5 or (data[0] & 0x3E) != 0x10 or data[1] != 0xFB:
        return data
    pos = 2
    if data[0] & 0x80:
        pos += 4
    else:
        pos += 3
    out = bytearray()
    n = len(data)
    while pos < n:
        b0 = data[pos]
        pos += 1
        if b0 < 0x80:
            b1 = data[pos]
            pos += 1
            plain = b0 & 3
            copy_len = ((b0 & 0x1C) >> 2) + 3
            offset = ((b0 & 0x60) << 3) + b1 + 1
        elif b0 < 0xC0:
            b1, b2 = data[pos], data[pos + 1]
            pos += 2
            plain = (b1 >> 6) & 3
            copy_len = (b0 & 0x3F) + 4
            offset = ((b1 & 0x3F) << 8) + b2 + 1
        elif b0 < 0xE0:
            b1, b2, b3 = data[pos], data[pos + 1], data[pos + 2]
            pos += 3
            plain = b0 & 3
            copy_len = ((b0 & 0x0C) << 6) + b3 + 5
            offset = ((b0 & 0x10) << 12) + (b1 << 8) + b2 + 1
        elif b0 < 0xFC:
            plain = ((b0 & 0x1F) + 1) * 4
            copy_len = 0
            offset = 0
        else:
            plain = b0 & 3
            out.extend(data[pos:pos + plain])
            break
        if plain:
            out.extend(data[pos:pos + plain])
            pos += plain
        if copy_len:
            for _ in range(copy_len):
                out.append(out[-offset])
    return bytes(out)


def parse_big(buf: bytes):
    magic = buf[:4]
    if magic not in (b"BIGF", b"BIG4"):
        raise ValueError(f"Not a BIGF/BIG4 archive: {magic!r}")
    count = struct.unpack(">I", buf[8:12])[0]
    entries = []
    pos = 16
    for _ in range(count):
        off, sz = struct.unpack(">II", buf[pos:pos + 8])
        pos += 8
        end = buf.index(b"\x00", pos)
        name = buf[pos:end].decode("latin1")
        pos = end + 1
        entries.append([name, buf[off:off + sz]])
    return magic, entries


def build_big(magic: bytes, entries, align: int = 16) -> bytes:
    header_sz = 16
    dir_sz = sum(8 + len(name.encode("latin1")) + 1 for name, _ in entries)
    # Match EA BIGF layout: header + directory + 8-byte "L256" / zero padding
    data_start = ((header_sz + dir_sz + 8 + align - 1) // align) * align
    out = bytearray(data_start)
    offsets = []
    cur = data_start
    for name, payload in entries:
        cur = ((cur + align - 1) // align) * align
        offsets.append((cur, len(payload)))
        if cur > len(out):
            out.extend(b"\x00" * (cur - len(out)))
        out.extend(payload)
        cur += len(payload)
    total_sz = len(out)
    struct.pack_into("<4sI", out, 0, magic, total_sz)
    struct.pack_into(">II", out, 8, len(entries), data_start)
    pos = 16
    for (name, _), (off, sz) in zip(entries, offsets):
        struct.pack_into(">II", out, pos, off, sz)
        pos += 8
        nb = name.encode("latin1") + b"\x00"
        out[pos:pos + len(nb)] = nb
        pos += len(nb)
    return bytes(out)


def apply_djdelta1(src: bytes, djd_path: str) -> bytes:
    d = open(djd_path, "rb").read()
    if len(d) < 80 or d[:8] != b"DJDELTA1":
        raise ValueError(f"Invalid DJDELTA1 header in {djd_path}")
    src_sz, dst_sz = struct.unpack("<II", d[8:16])
    src_sha, dst_sha = d[16:48], d[48:80]
    if len(src) != src_sz or hashlib.sha256(src).digest() != src_sha:
        raise ValueError(
            f"Source mismatch for {os.path.basename(djd_path)}: "
            f"got len={len(src)} sha={hashlib.sha256(src).hexdigest()[:12]}, "
            f"expected len={src_sz} sha={src_sha.hex()[:12]}"
        )
    out = bytearray()
    p = 80
    n = len(d)
    while p < n:
        op = d[p]
        p += 1
        if op == 0:
            break
        elif op == 1:
            off, ln = struct.unpack("<II", d[p:p + 8])
            p += 8
            out.extend(src[off:off + ln])
        elif op == 2:
            ln = struct.unpack("<I", d[p:p + 4])[0]
            p += 4
            out.extend(d[p:p + ln])
            p += ln
        else:
            raise ValueError(f"Unknown DJDELTA1 opcode {op} in {djd_path}")
    res = bytes(out)
    if len(res) != dst_sz or hashlib.sha256(res).digest() != dst_sha:
        raise ValueError(f"Target SHA-256 mismatch after patching {djd_path}")
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game-dir", required=True, help="Original unmodified Xbox game/ dir")
    ap.add_argument("--pack-dir", required=True, help="Source language pack dir (containing language.ini)")
    ap.add_argument("--out-mod-dir", required=True, help="Destination mod dir (e.g. .../mods/pt-br-sanvg)")
    args = ap.parse_args()

    lang_ini = os.path.join(args.pack_dir, "language.ini")
    if not os.path.isfile(lang_ini):
        sys.exit(f"Missing {lang_ini}")

    # Parse [files] section preserving case of keys
    files_map = {}
    in_files = False
    with open(lang_ini, "r", encoding="utf-8") as f:
        for raw_line in f:
            line = raw_line.strip()
            if not line or line.startswith(";") or line.startswith("#"):
                continue
            if line.startswith("["):
                in_files = (line.lower() == "[files]")
                continue
            if in_files and "=" in line:
                k, v = line.split("=", 1)
                files_map[k.strip()] = v.strip()

    print(f"Loaded {len(files_map)} patch entries from {lang_ini}")

    # Group patches by top-level game file
    by_top = {}
    for target, rel_djd in files_map.items():
        parts = [p.strip() for p in target.split("|")]
        by_top.setdefault(parts[0], []).append((parts[1:], os.path.join(args.pack_dir, rel_djd)))

    out_game = os.path.join(args.out_mod_dir, "game")
    os.makedirs(out_game, exist_ok=True)

    patched_count = 0
    for top_rel, plist in by_top.items():
        src_path = os.path.join(args.game_dir, top_rel.replace("/", os.sep))
        dst_path = os.path.join(out_game, top_rel.replace("/", os.sep))
        os.makedirs(os.path.dirname(dst_path), exist_ok=True)

        if len(plist) == 1 and len(plist[0][0]) == 0:
            # Direct file patch (e.g. default.xbe)
            src_bytes = open(src_path, "rb").read()
            patched = apply_djdelta1(src_bytes, plist[0][1])
            with open(dst_path, "wb") as f:
                f.write(patched)
            patched_count += 1
            print(f"  [OK] {top_rel} ({len(src_bytes)} -> {len(patched)} bytes)")
            continue

        # Archive patch (.viv -> entry or .viv -> .big -> entry)
        viv_bytes = open(src_path, "rb").read()
        viv_magic, viv_entries = parse_big(viv_bytes)
        idx_by_lower = {e[0].lower(): i for i, e in enumerate(viv_entries)}

        # Group nested .big patches
        nested_bigs = {}
        for subparts, djd_path in plist:
            if len(subparts) == 1:
                key = subparts[0].lower()
                if key not in idx_by_lower:
                    raise KeyError(f"Entry {subparts[0]} not found in {top_rel}")
                ei = idx_by_lower[key]
                raw = refpack_decompress(viv_entries[ei][1])
                patched = apply_djdelta1(raw, djd_path)
                viv_entries[ei][1] = patched
                patched_count += 1
                print(f"  [OK] {top_rel}|{subparts[0]} ({len(patched)} bytes)")
            elif len(subparts) == 2:
                nested_bigs.setdefault(subparts[0].lower(), []).append((subparts[0], subparts[1], djd_path))
            else:
                raise ValueError(f"Unsupported nesting depth: {subparts}")

        for big_key, inner_list in nested_bigs.items():
            if big_key not in idx_by_lower:
                raise KeyError(f"Nested BIG {inner_list[0][0]} not found in {top_rel}")
            ei = idx_by_lower[big_key]
            big_raw = refpack_decompress(viv_entries[ei][1])
            big_magic, big_entries = parse_big(big_raw)
            inner_idx = {e[0].lower(): i for i, e in enumerate(big_entries)}
            for big_name, inner_name, djd_path in inner_list:
                ik = inner_name.lower()
                if ik not in inner_idx:
                    raise KeyError(f"Inner entry {inner_name} not found in {top_rel}|{big_name}")
                ii = inner_idx[ik]
                inner_raw = refpack_decompress(big_entries[ii][1])
                patched_inner = apply_djdelta1(inner_raw, djd_path)
                big_entries[ii][1] = patched_inner
                patched_count += 1
                print(f"  [OK] {top_rel}|{big_name}|{inner_name} ({len(patched_inner)} bytes)")
            viv_entries[ei][1] = build_big(big_magic, big_entries, align=16)

        rebuilt = build_big(viv_magic, viv_entries, align=64)
        with open(dst_path, "wb") as f:
            f.write(rebuilt)
        print(f"  [WROTE] {dst_path} ({len(rebuilt):,} bytes)")

    # Copy manifest.ini, speech_subtitles.txt, language.ini, textures/, wide/
    for fname in ("manifest.ini", "speech_subtitles.txt", "language.ini", "CREDITS.md", "LICENSE.md"):
        sp = os.path.join(args.pack_dir, fname)
        if os.path.isfile(sp):
            shutil.copy2(sp, os.path.join(args.out_mod_dir, fname))
    for dname in ("textures", "wide"):
        sd = os.path.join(args.pack_dir, dname)
        dd = os.path.join(args.out_mod_dir, dname)
        if os.path.isdir(sd):
            if os.path.isdir(dd):
                shutil.rmtree(dd)
            shutil.copytree(sd, dd)

    print(f"\nDONE: {patched_count}/{len(files_map)} patches applied & SHA-256 verified -> {args.out_mod_dir}")


if __name__ == "__main__":
    main()
