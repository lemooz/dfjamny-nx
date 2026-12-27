#!/usr/bin/env python3
"""Sync docs/release/ binary payload and manifest.json after a new Switch build.

Optionally exports a clean upload folder (--export-hdpacks <dir>) containing the
4 HD texture packs ready to upload to a HuggingFace Dataset or Cloudflare R2 bucket.
"""

import argparse
import hashlib
import json
import os
import shutil

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DOCS_REL = os.path.join(ROOT, "docs", "release")
SWITCH_OUT = os.path.join(ROOT, "switch_sd", "switch", "defjamx_re")
MODS_DIR = os.path.join(SWITCH_OUT, "mods")


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    p = argparse.ArgumentParser(description="Sync docs/release/ with latest defjamx.nro")
    p.add_argument("--nro", default=os.path.join(SWITCH_OUT, "defjamx.nro"))
    p.add_argument("--remote-base", default=None, help="Set hdpacks_remote_base URL in manifest.json")
    p.add_argument("--version", default=None, help="Update version string in manifest.json")
    p.add_argument("--export-hdpacks", default=None, help="Copy clean 4 HD pack dirs here for upload")
    args = p.parse_args()

    manifest_path = os.path.join(DOCS_REL, "manifest.json")
    with open(manifest_path, "r", encoding="utf-8") as f:
        manifest = json.load(f)

    dst_nro = os.path.join(DOCS_REL, "defjamx.nro")
    shutil.copy2(args.nro, dst_nro)
    lic_src = os.path.join(SWITCH_OUT, "LICENSES.txt")
    dst_lic = os.path.join(DOCS_REL, "LICENSES.txt")
    if os.path.isfile(lic_src):
        shutil.copy2(lic_src, dst_lic)

    build = manifest["builds"][0]
    build["nro_size"] = os.path.getsize(dst_nro)
    build["nro_sha256"] = sha256_file(dst_nro)
    build["licenses_size"] = os.path.getsize(dst_lic)

    if args.version:
        manifest["version"] = args.version
    if args.remote_base is not None:
        manifest["hdpacks_remote_base"] = args.remote_base.rstrip("/")

    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2, ensure_ascii=False)
        f.write("\n")

    print(f"[ok] synced defjamx.nro ({build['nro_size']} bytes, sha256={build['nro_sha256'][:16]}...)")
    if args.remote_base is not None:
        print(f"[ok] hdpacks_remote_base = {manifest['hdpacks_remote_base']}")

    if args.export_hdpacks:
        out_root = os.path.abspath(args.export_hdpacks)
        os.makedirs(out_root, exist_ok=True)
        for pack in manifest["hd_packs"]:
            pid = pack["id"]
            src_dir = os.path.join(MODS_DIR, pid)
            dst_dir = os.path.join(out_root, pid)
            os.makedirs(dst_dir, exist_ok=True)
            for fmeta in pack["files"]:
                fn = fmeta["path"]
                shutil.copy2(os.path.join(src_dir, fn), os.path.join(dst_dir, fn))
            print(f"[export] {pid} -> {dst_dir}")
        print(f"[done] upload the 4 folders inside {out_root} to HuggingFace Dataset or Cloudflare R2.")


if __name__ == "__main__":
    main()
