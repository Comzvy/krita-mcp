#!/usr/bin/env python3
"""Repackage, zipalign, and sign Krita APK with smartphone UI & MCP bridge."""

import os
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

SRC_APK = Path("/storage/emulated/0/Download/1DMP/Programs/krita-arm64-v8a-5.3.1.1-release-signed.apk")
SCRATCH = Path("/data/user/0/com.agy/files/.gemini/antigravity-app/brain/a689c993-0da0-4f37-9c2e-1ebee9aad201/scratch/krita_inspect")
PATCHED_MANIFEST = SCRATCH / "AndroidManifest.patched.xml"
PATCHED_DEX = SCRATCH / "classes.patched.dex"
PATCHED_SO = SCRATCH / "libdummytrivialinterface_arm64-v8a.so"
CLASSES2_DEX = SCRATCH / "classes2.dex"

UNSIGNED_APK = SCRATCH / "krita-unsigned.apk"
ALIGNED_APK = SCRATCH / "krita-aligned.apk"
SIGNED_DOWNLOAD_APK = Path("/storage/emulated/0/Download/1DMP/Programs/krita-arm64-v8a-5.3.1.1-smartphone-mcp-signed.apk")
SIGNED_MOD_APK = Path("/storage/emulated/0/Documents/Mod/krita-arm64-v8a-5.3.1.1-smartphone-mcp-signed.apk")
KEYSTORE = Path("/data/user/0/com.agy/files/.config/.android/debug.keystore")


def main() -> None:
    for p in (SRC_APK, PATCHED_MANIFEST, PATCHED_DEX, PATCHED_SO, CLASSES2_DEX, KEYSTORE):
        if not p.exists():
            raise FileNotFoundError(f"Missing required file: {p}")

    manifest_bytes = PATCHED_MANIFEST.read_bytes()
    dex_bytes = PATCHED_DEX.read_bytes()
    so_bytes = PATCHED_SO.read_bytes()

    classes_compress_type = zipfile.ZIP_DEFLATED
    print(f"Repackaging {SRC_APK.name} -> {UNSIGNED_APK} ...")
    with zipfile.ZipFile(SRC_APK, "r") as zin, zipfile.ZipFile(UNSIGNED_APK, "w") as zout:
        for info in zin.infolist():
            name = info.filename
            # Strip old APK v1 signature files
            if name.startswith("META-INF/") and (
                name.endswith(".SF") or name.endswith(".RSA") or name.endswith(".DSA") or name.endswith(".EC") or name == "META-INF/MANIFEST.MF"
            ):
                continue
            if name == "classes2.dex":
                continue
            if name == "classes.dex":
                classes_compress_type = info.compress_type

            new_info = zipfile.ZipInfo(filename=name, date_time=info.date_time)
            new_info.compress_type = info.compress_type
            new_info.external_attr = info.external_attr
            new_info.create_system = info.create_system

            if name == "AndroidManifest.xml":
                zout.writestr(new_info, manifest_bytes, compress_type=info.compress_type)
            elif name == "classes.dex":
                zout.writestr(new_info, dex_bytes, compress_type=info.compress_type)
            elif name == "lib/arm64-v8a/libdummytrivialinterface_arm64-v8a.so":
                zout.writestr(new_info, so_bytes, compress_type=info.compress_type)
            else:
                zout.writestr(new_info, zin.read(name), compress_type=info.compress_type)

        dex2_info = zipfile.ZipInfo(filename="classes2.dex", date_time=(1981, 1, 1, 1, 1, 0))
        dex2_info.compress_type = classes_compress_type
        zout.writestr(dex2_info, CLASSES2_DEX.read_bytes(), compress_type=classes_compress_type)

    print("Running zipalign -p -f 4 ...")
    subprocess.run(["zipalign", "-p", "-f", "4", str(UNSIGNED_APK), str(ALIGNED_APK)], check=True)

    print("Signing APK with apksigner ...")
    SIGNED_DOWNLOAD_APK.parent.mkdir(parents=True, exist_ok=True)
    SIGNED_MOD_APK.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(
        [
            "apksigner",
            "sign",
            "--ks",
            str(KEYSTORE),
            "--ks-pass",
            "pass:android",
            "--key-pass",
            "pass:android",
            "--out",
            str(SIGNED_MOD_APK),
            str(ALIGNED_APK),
        ],
        check=True,
    )
    shutil.copy2(SIGNED_MOD_APK, SIGNED_DOWNLOAD_APK)

    print("Verifying signature ...")
    subprocess.run(["apksigner", "verify", "--verbose", str(SIGNED_MOD_APK)], check=True)
    print(f"SUCCESS:\n  {SIGNED_MOD_APK}\n  {SIGNED_DOWNLOAD_APK}")


if __name__ == "__main__":
    main()
