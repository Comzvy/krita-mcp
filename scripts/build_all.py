#!/usr/bin/env python3
"""One-command end-to-end builder for Krita Smartphone Mod + Krita MCP APK."""

import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path("/storage/emulated/0/Documents/Mod/krita-mcp")
SCRATCH = Path("/data/user/0/com.agy/files/.gemini/antigravity-app/brain/a689c993-0da0-4f37-9c2e-1ebee9aad201/scratch/krita_inspect")
LIBDIR = SCRATCH / "lib" / "arm64-v8a"
ANDROID_JAR = Path("/data/user/0/com.agy/files/.android-sdk/platforms/android-35/android.jar")


def run(cmd: list[str], desc: str) -> None:
    print(f"=== {desc} ===")
    subprocess.run(cmd, check=True)


def verify_symbols(so_path: Path) -> None:
    print("=== Verifying 0 unresolved Qt/Krita symbols ===")
    out = subprocess.check_output(["nm", "-u", str(so_path)], text=True)
    undef = {line.strip().split()[-1] for line in out.splitlines() if line.strip()}
    # Check against all bundled .so libraries in LIBDIR
    defined: set[str] = set()
    for lib in LIBDIR.glob("*.so"):
        try:
            nout = subprocess.check_output(["nm", "-D", "--defined-only", str(lib)], text=True)
            for l in nout.splitlines():
                parts = l.strip().split()
                if parts:
                    defined.add(parts[-1])
        except Exception:
            pass
    qt_krita_prefixes = ("_ZN", "_ZNK", "_ZTV", "_ZTI", "_ZTS", "_Z23qt_qFindChildren")
    missing = [s for s in sorted(undef) if s.startswith(qt_krita_prefixes) and s not in defined]
    if missing:
        raise RuntimeError(f"Unresolved Qt/Krita symbols ({len(missing)}): {missing[:10]}")
    print(f"Symbol check OK: 0 unresolved Qt/Krita symbols ({len(undef)} total externs)")


def main() -> None:
    SCRATCH.mkdir(parents=True, exist_ok=True)

    # 1. Patch AndroidManifest.xml and verify with aapt
    run(["python3", str(ROOT / "scripts/patch_manifest.py")], "Patching AndroidManifest.xml")
    tz = SCRATCH / "manifest_check.zip"
    with zipfile.ZipFile(tz, "w") as z:
        z.write(SCRATCH / "AndroidManifest.patched.xml", "AndroidManifest.xml")
    xml_out = subprocess.check_output(["aapt", "dump", "xmltree", str(tz), "AndroidManifest.xml"], text=True)
    for req in (
        "FOREGROUND_SERVICE_SPECIAL_USE",
        "POST_NOTIFICATIONS",
        "WAKE_LOCK",
        "REQUEST_IGNORE_BATTERY_OPTIMIZATIONS",
        "android.permission.DUMP",
        "McpForegroundService",
    ):
        if req not in xml_out:
            raise RuntimeError(f"Manifest check failed: missing {req}")
    print("Manifest XMLTree check OK")

    # 1b. Patch classes.dex to prevent BackgroundServiceStartNotAllowedException behind lockscreen
    run(["python3", str(ROOT / "scripts/patch_dex.py")], "Patching classes.dex")

    # 2. Compile McpForegroundService.java -> classes2.dex
    fgs_classes = SCRATCH / "fgs_classes"
    fgs_dex = SCRATCH / "fgs_dex"
    shutil.rmtree(fgs_classes, ignore_errors=True)
    fgs_classes.mkdir(parents=True, exist_ok=True)
    fgs_dex.mkdir(parents=True, exist_ok=True)
    run(
        [
            "javac", "--release", "8", "-cp", str(ANDROID_JAR), "-d", str(fgs_classes),
            str(ROOT / "android/org/krita/android/McpForegroundService.java"),
        ],
        "Compiling McpForegroundService.java",
    )
    class_files = sorted(str(p) for p in fgs_classes.rglob("*.class"))
    print(f"Dexing {len(class_files)} class file(s): {[Path(p).name for p in class_files]}")
    run(
        [
            "d8", "--min-api", "24", "--lib", str(ANDROID_JAR), "--output", str(fgs_dex),
            *class_files,
        ],
        "Dexing classes2.dex",
    )
    (fgs_dex / "classes.dex").replace(SCRATCH / "classes2.dex")

    # 3. Compile native C++ bridge
    so_out = SCRATCH / "libdummytrivialinterface_arm64-v8a.so"
    run(
        [
            "clang++", "-shared", "-fPIC", "-O2", "-std=c++17", "-march=armv8-a",
            "-Wl,-soname,libdummytrivialinterface_arm64-v8a.so",
            "-Wl,--allow-shlib-undefined",
            str(ROOT / "native/krita_phone_mcp_bridge.cpp"),
            "-L", str(LIBDIR),
            "-l:libkritalibkis_arm64-v8a.so",
            "-l:libkritaui_arm64-v8a.so",
            "-l:libQt5Widgets_arm64-v8a.so",
            "-l:libQt5Gui_arm64-v8a.so",
            "-l:libQt5Qml_arm64-v8a.so",
            "-l:libQt5Core_arm64-v8a.so",
            "-l:libc++_shared.so",
            "-llog", "-pthread",
            "-o", str(so_out),
        ],
        "Compiling krita_phone_mcp_bridge.cpp",
    )
    verify_symbols(so_out)

    # 4. Repackage, zipalign, and sign APK
    run(["python3", str(ROOT / "scripts/build_apk.py")], "Repackaging & signing APK")


if __name__ == "__main__":
    main()
