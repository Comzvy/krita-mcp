#!/usr/bin/env python3
"""Patch Krita's binary AndroidManifest.xml for smartphone screens, background event loop, and McpForegroundService."""

import struct
import sys
from pathlib import Path

NO_STR = 0xFFFFFFFF


def _encode_utf16_str(s: str) -> bytes:
    raw = s.encode("utf-16le")
    return struct.pack("<H", len(s)) + raw + b"\x00\x00"


def _build_string_pool(strs: list[str]) -> bytes:
    offsets: list[int] = []
    blob = bytearray()
    for s in strs:
        offsets.append(len(blob))
        blob.extend(_encode_utf16_str(s))
    while len(blob) % 4 != 0:
        blob.append(0)
    scount = len(strs)
    hsz = 28
    sstart = hsz + scount * 4
    csz = sstart + len(blob)
    header = struct.pack("<HHI5I", 0x0001, hsz, csz, scount, 0, 0, sstart, 0)
    off_bytes = struct.pack(f"<{scount}I", *offsets)
    return header + off_bytes + bytes(blob)


def _make_start_element(name_idx: int, attrs: list[tuple[int, int, int, int, int]]) -> bytes:
    # attrs: list of (ns_idx, name_idx, raw_idx, data_type, data)
    attr_count = len(attrs)
    csz = 16 + 20 + attr_count * 20
    out = bytearray()
    out.extend(struct.pack("<HHIIII", 0x0102, 16, csz, 0, NO_STR, NO_STR))
    out.extend(struct.pack("<IHHHHHH", name_idx, 20, 20, attr_count, 0, 0, 0))
    for ns_idx, aname_idx, raw_idx, dtype, data_val in attrs:
        out.extend(struct.pack("<IIIHBBI", ns_idx, aname_idx, raw_idx, 8, 0, dtype, data_val))
    return bytes(out)


def _make_end_element(name_idx: int) -> bytes:
    return struct.pack("<HHIIII", 0x0103, 16, 24, 0, NO_STR, NO_STR) + struct.pack("<I", name_idx)


def parse_and_patch_manifest(src_path: Path, dst_path: Path) -> None:
    data = bytearray(src_path.read_bytes())
    if len(data) < 8 or struct.unpack_from("<H", data, 0)[0] != 0x0003:
        raise ValueError("Not a valid binary AndroidManifest.xml (AXML)")

    # 1. Read chunks
    pos = 8
    sp_pos = sp_csz = 0
    strs: list[str] = []
    patches_applied: list[str] = []

    while pos < len(data):
        ctype, hsz, csz = struct.unpack_from("<HHI", data, pos)
        if ctype == 0x0001:  # RES_STRING_POOL_TYPE
            sp_pos, sp_csz = pos, csz
            scount, _stcount, flags, sstart, _ststart = struct.unpack_from("<5I", data, pos + 8)
            is_utf8 = bool(flags & (1 << 8))
            for i in range(scount):
                (soff,) = struct.unpack_from("<I", data, pos + 28 + i * 4)
                p = pos + sstart + soff
                if is_utf8:
                    p += 2 if (data[p] & 0x80) else 1
                    p += 2 if (data[p] & 0x80) else 1
                    end = data.find(b"\x00", p)
                    strs.append(data[p:end].decode("utf-8", "replace"))
                else:
                    slen = struct.unpack_from("<H", data, p)[0]
                    strs.append(data[p + 2 : p + 2 + slen * 2].decode("utf-16le", "replace"))
            break
        pos += csz

    def ensure_str(val: str) -> int:
        if val in strs:
            return strs.index(val)
        strs.append(val)
        return len(strs) - 1

    # Existing strings we reuse
    android_ns_idx = ensure_str("http://schemas.android.com/apk/res/android")
    uses_perm_idx = ensure_str("uses-permission")
    service_idx = ensure_str("service")
    name_attr_idx = ensure_str("name")
    perm_attr_idx = ensure_str("permission")
    exported_attr_idx = ensure_str("exported")
    value_attr_idx = ensure_str("value")
    fgs_type_attr_idx = ensure_str("foregroundServiceType")

    # New strings for Foreground Service & Battery Optimization Exemption
    perm_fgs_special_idx = ensure_str("android.permission.FOREGROUND_SERVICE_SPECIAL_USE")
    perm_post_notif_idx = ensure_str("android.permission.POST_NOTIFICATIONS")
    perm_wake_lock_idx = ensure_str("android.permission.WAKE_LOCK")
    perm_ignore_batt_idx = ensure_str("android.permission.REQUEST_IGNORE_BATTERY_OPTIMIZATIONS")
    perm_dump_idx = ensure_str("android.permission.DUMP")
    mcp_service_name_idx = ensure_str("org.krita.android.McpForegroundService")
    property_idx = ensure_str("property")
    prop_subtype_name_idx = ensure_str("android.app.PROPERTY_SPECIAL_USE_FGS_SUBTYPE")
    prop_subtype_val_idx = ensure_str("Local Krita MCP TCP bridge for Antigravity")

    # 2. Apply in-place attribute patches & locate insertion points
    insert_perm_pos = None
    insert_service_pos = None
    in_first_uses_perm = False
    in_doc_saver_service = False
    has_mcp_service = False

    pos = 8
    while pos < len(data):
        ctype, hsz, csz = struct.unpack_from("<HHI", data, pos)
        if ctype == 0x0102:  # RES_XML_START_ELEMENT_TYPE
            _line, _comment, _ns, name, attr_start, attr_size, attr_count = struct.unpack_from(
                "<IIIIHHH", data, pos + 8
            )
            el_name = strs[name]
            abase = pos + 16 + attr_start

            if el_name == "supports-screens":
                for i in range(attr_count):
                    aoff = abase + i * attr_size
                    _ans, aname, _araw, _tsize, _tres0, ttype, tdata = struct.unpack_from("<IIIHBBI", data, aoff)
                    aname_s = strs[aname]
                    if aname_s in ("smallScreens", "normalScreens") and ttype == 18:
                        struct.pack_into("<I", data, aoff + 16, 0xFFFFFFFF)
                        patches_applied.append(f"supports-screens.{aname_s}: {hex(tdata)} -> 0xffffffff")

            elif el_name == "meta-data":
                meta_name = None
                value_aoff = None
                value_type = None
                value_data = None
                for i in range(attr_count):
                    aoff = abase + i * attr_size
                    _ans, aname, araw, _tsize, _tres0, ttype, tdata = struct.unpack_from("<IIIHBBI", data, aoff)
                    aname_s = strs[aname]
                    if aname_s == "name":
                        meta_name = strs[araw] if araw != NO_STR else (strs[tdata] if ttype == 3 else None)
                    elif aname_s == "value":
                        value_aoff = aoff
                        value_type = ttype
                        value_data = tdata
                if meta_name == "android.app.background_running" and value_aoff is not None and value_type == 18:
                    struct.pack_into("<I", data, value_aoff + 16, 0xFFFFFFFF)
                    patches_applied.append(
                        f"meta-data[android.app.background_running].value: {hex(value_data)} -> 0xffffffff"
                    )

            elif el_name == "uses-permission" and insert_perm_pos is None:
                in_first_uses_perm = True

            elif el_name == "service":
                for i in range(attr_count):
                    aoff = abase + i * attr_size
                    _ans, aname, araw, _tsize, _tres0, ttype, tdata = struct.unpack_from("<IIIHBBI", data, aoff)
                    if strs[aname] == "name":
                        sname = strs[araw] if araw != NO_STR else (strs[tdata] if ttype == 3 else None)
                        if sname == "org.krita.android.DocumentSaverService":
                            in_doc_saver_service = True
                        elif sname == "org.krita.android.McpForegroundService":
                            has_mcp_service = True

        elif ctype == 0x0103:  # RES_XML_END_ELEMENT_TYPE
            (_line, _comment, _ns, name) = struct.unpack_from("<IIII", data, pos + 8)
            el_name = strs[name]
            if el_name == "uses-permission" and in_first_uses_perm:
                insert_perm_pos = pos + csz
                in_first_uses_perm = False
            elif el_name == "service" and in_doc_saver_service:
                insert_service_pos = pos + csz
                in_doc_saver_service = False

        pos += csz

    if len(patches_applied) != 3:
        raise RuntimeError(f"Expected 3 in-place patches, applied {len(patches_applied)}: {patches_applied}")
    if insert_perm_pos is None or insert_service_pos is None:
        raise RuntimeError(f"Missing insertion points: perm={insert_perm_pos}, svc={insert_service_pos}")

    # 3. Build new AXML chunks for permissions and McpForegroundService
    perm_chunks = b""
    if not has_mcp_service:
        perm_chunks = (
            _make_start_element(uses_perm_idx, [(android_ns_idx, name_attr_idx, perm_fgs_special_idx, 3, perm_fgs_special_idx)])
            + _make_end_element(uses_perm_idx)
            + _make_start_element(uses_perm_idx, [(android_ns_idx, name_attr_idx, perm_post_notif_idx, 3, perm_post_notif_idx)])
            + _make_end_element(uses_perm_idx)
            + _make_start_element(uses_perm_idx, [(android_ns_idx, name_attr_idx, perm_wake_lock_idx, 3, perm_wake_lock_idx)])
            + _make_end_element(uses_perm_idx)
            + _make_start_element(uses_perm_idx, [(android_ns_idx, name_attr_idx, perm_ignore_batt_idx, 3, perm_ignore_batt_idx)])
            + _make_end_element(uses_perm_idx)
        )
        # Attribute order inside <service> sorted by Android resource ID (name 0x01010003, permission 0x01010006, exported 0x01010010, foregroundServiceType 0x01010599)
        service_chunks = (
            _make_start_element(
                service_idx,
                [
                    (android_ns_idx, name_attr_idx, mcp_service_name_idx, 3, mcp_service_name_idx),
                    (android_ns_idx, perm_attr_idx, perm_dump_idx, 3, perm_dump_idx),
                    (android_ns_idx, exported_attr_idx, NO_STR, 0x12, 0xFFFFFFFF),
                    (android_ns_idx, fgs_type_attr_idx, NO_STR, 0x11, 0x40000000),
                ],
            )
            + _make_start_element(
                property_idx,
                [
                    (android_ns_idx, name_attr_idx, prop_subtype_name_idx, 3, prop_subtype_name_idx),
                    (android_ns_idx, value_attr_idx, prop_subtype_val_idx, 3, prop_subtype_val_idx),
                ],
            )
            + _make_end_element(property_idx)
            + _make_end_element(service_idx)
        )
        # Insert back-to-front so earlier offsets remain valid
        data[insert_service_pos:insert_service_pos] = service_chunks
        data[insert_perm_pos:insert_perm_pos] = perm_chunks
        patches_applied.append("uses-permission: FOREGROUND_SERVICE_SPECIAL_USE + POST_NOTIFICATIONS + WAKE_LOCK + REQUEST_IGNORE_BATTERY_OPTIMIZATIONS")
        patches_applied.append("service: org.krita.android.McpForegroundService (exported=true, permission=DUMP, foregroundServiceType=0x40000000)")

    # 4. Rebuild string pool & update root file size
    new_sp = _build_string_pool(strs)
    data[sp_pos : sp_pos + sp_csz] = new_sp
    struct.pack_into("<I", data, 4, len(data))

    dst_path.write_bytes(bytes(data))
    for p in patches_applied:
        print("PATCHED:", p)


if __name__ == "__main__":
    src = Path(
        sys.argv[1]
        if len(sys.argv) > 1
        else "/data/user/0/com.agy/files/.gemini/antigravity-app/brain/a689c993-0da0-4f37-9c2e-1ebee9aad201/scratch/krita_inspect/AndroidManifest.xml"
    )
    dst = Path(
        sys.argv[2]
        if len(sys.argv) > 2
        else "/data/user/0/com.agy/files/.gemini/antigravity-app/brain/a689c993-0da0-4f37-9c2e-1ebee9aad201/scratch/krita_inspect/AndroidManifest.patched.xml"
    )
    parse_and_patch_manifest(src, dst)
