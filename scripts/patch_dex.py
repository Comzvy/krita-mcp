#!/usr/bin/env python3
"""Surgically patch Krita's classes.dex so MainActivity.onStart() does not crash with
BackgroundServiceStartNotAllowedException when started behind the Android lockscreen."""

import hashlib
import sys
import zlib
from pathlib import Path

PATCHES = [
    (
        "MainActivity.onStart() startService(DocumentSaverService)",
        bytes.fromhex("220039001c01b6037030470130016e203b0103000e00"),
        bytes.fromhex("220039001c01b6037030470130010000000000000e00"),
    ),
    (
        "QtNative.runAction() bypass m_activityPaused",
        bytes.fromhex("70206002120063032907390311006203270738030d00"),
        bytes.fromhex("70206002120000000000000000006203270738030d00"),
    ),
    (
        "QtNative.runPendingCppRunnablesOnAndroidThread() bypass m_activityPaused",
        bytes.fromhex("62012707380114006302290739020a0062023f076e2060002100"),
        bytes.fromhex("6201270738011400000000000000000062023f076e2060002100"),
    ),
]


def patch_dex(src_path: Path, dst_path: Path) -> None:
    data = bytearray(src_path.read_bytes())
    for label, old_seq, new_seq in PATCHES:
        count = data.count(old_seq)
        if count != 1:
            raise RuntimeError(f"Expected exactly 1 match for {label} in {src_path}, found {count}")
        off = data.index(old_seq)
        data[off : off + len(old_seq)] = new_seq
        print(f"DEX patch OK: {label} at offset 0x{off:x}")

    # Recompute DEX SHA-1 signature (bytes 12..32 over 32..EOF) and Adler-32 checksum (bytes 8..12 over 12..EOF)
    sha1 = hashlib.sha1(data[32:]).digest()
    data[12:32] = sha1
    adler = zlib.adler32(data[12:]) & 0xFFFFFFFF
    data[8:12] = adler.to_bytes(4, "little")

    dst_path.write_bytes(bytes(data))
    print(f"DEX patch complete: adler32=0x{adler:08x}")


if __name__ == "__main__":
    scratch = Path("/data/user/0/com.agy/files/.gemini/antigravity-app/brain/a689c993-0da0-4f37-9c2e-1ebee9aad201/scratch/krita_inspect")
    src = Path(sys.argv[1]) if len(sys.argv) > 1 else scratch / "classes.dex"
    dst = Path(sys.argv[2]) if len(sys.argv) > 2 else scratch / "classes.patched.dex"
    patch_dex(src, dst)
