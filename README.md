# Krita Smartphone Mod & Krita MCP for Antigravity

Modifikasi `krita-arm64-v8a-5.3.1.1-release-signed.apk` agar nyaman digunakan di layar smartphone dan dilengkapi **Krita MCP Server** yang terhubung langsung ke Antigravity (mirip arsitektur Blender MCP).

## Fitur Modifikasi Smartphone
1. **Manifest Smartphone Support (`AndroidManifest.xml`)**:
   - Mengaktifkan `android:smallScreens="true"` dan `android:normalScreens="true"`.
   - Mengaktifkan `android:name="android.app.background_running" android:value="true"` dan `QT_BLOCK_EVENT_LOOPS_WHEN_SUSPENDED=0` agar event loop Krita tetap hidup saat Antigravity mengirim perintah MCP di latar belakang.
   - Menambahkan **Android Foreground Service (`org.krita.android.McpForegroundService`, `specialUse`)** di `classes2.dex` yang otomatis aktif dengan notifikasi *"Krita MCP Active"* sehingga Android tidak membekukan proses Krita di background (berjalan penuh tanpa Shizuku setelah Krita dibuka).
   - `save_document` mengaktifkan `batchmode(true)` dan menyimpan gambar raster (`.png`, `.jpg`, `.webp`) langsung dari proyeksi kanvas tanpa dialog UI yang dapat memblokir background.
2. **Fractional HiDPI Scaling (`PassThrough`, default `1.55x`)**:
   - Mengatasi pembulatan `QT_SCALE_FACTOR` Qt5 di Android yang memaksa skala `3x` pada layar 1080x2400 (`360x800` logical px). Dengan `1.55x`, ruang kerja menjadi `~696x1548` (portrait) / `~1548x696` (landscape).
   - Dapat diubah lewat `control_ui_and_view` (`phone_scale`) atau `/sdcard/Android/data/org.krita/files/krita_phone_scale.txt`.
3. **Responsive Smartphone UI & Dialog Clamping**:
   - Semua `QDialog` otomatis di-clamp agar tidak pernah terpotong di luar layar smartphone.
   - Docker otomatis di-tabify ke bawah (Portrait) atau ke kanan (Landscape) dengan ikon toolbar ringkas (`18x18`).
   - **Smartphone Quick-Bar** di atas layar: `Dockers`, `Canvas`, `PhoneFit`, `Undo`, `Redo`, `FitZoom`, `MCP:9876`.

## Arsitektur Krita MCP
- **Native Bridge (`native/krita_phone_mcp_bridge.cpp` -> `libdummytrivialinterface_arm64-v8a.so`)**: Berjalan di dalam proses Krita, membuka TCP server di `127.0.0.1:9876` dengan `std::shared_ptr<McpRequest>` (bebas *use-after-free*), `ping` lock-free `<1ms`, `batch_commands`, dukungan `path` Bezier & `blend_mode` di `draw_shapes`, serta tombol **Save** + indikator FGS di Smartphone Quick-Bar.
- **MCP Server (`krita_mcp_server.py` / `krita-mcp`)**: Server MCP JSON-RPC 2.0 (`stdio`, 19 tool) dengan koneksi TCP *keep-alive*, timeout adaptif per tool (20s–120s), dan auto-launch opsional via `rish`.

## Struktur Proyek
- `android/org/krita/android/McpForegroundService.java`: Foreground Service (`specialUse`) + timed `PARTIAL_WAKE_LOCK` untuk menjaga koneksi MCP tetap hidup di background.
- `native/krita_phone_mcp_bridge.cpp`: Native C++ bridge (`libdummytrivialinterface_arm64-v8a.so`) untuk scaling smartphone, Quick-Bar, dialog clamping, dan TCP MCP server (`127.0.0.1:9876`).
- `scripts/patch_manifest.py`: Patcher binary `AndroidManifest.xml` (`smallScreens`, `normalScreens`, `background_running`, izin & service FGS + `WAKE_LOCK`).
- `scripts/build_apk.py`: Repackage, `zipalign`, dan sign APK (`classes2.dex`, `AndroidManifest.xml`, `libdummytrivialinterface_arm64-v8a.so`).
- `scripts/build_all.py`: Build pipeline satu perintah (manifest + `classes2.dex` + native C++ + verifikasi simbol + sign APK).
- `scripts/draw_jojo_vs_dio.py`: Contoh script demo menggambar adegan manga JoJo vs DIO via Krita MCP.
- `krita_mcp_server.py`: Server MCP JSON-RPC 2.0 (`stdio` + `--cli`) dengan 19 tool untuk Antigravity.

## Cara Build Ulang
```bash
python3 scripts/build_all.py
```
