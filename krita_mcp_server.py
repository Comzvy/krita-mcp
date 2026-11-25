#!/usr/bin/env python3
"""
Krita MCP Server for Antigravity (Blender-MCP Architecture)

Bridges Antigravity (MCP over stdio JSON-RPC 2.0) to Krita Android's
embedded TCP MCP Bridge at 127.0.0.1:9876.
"""

import argparse
import base64
import json
import os
import shutil
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

KRITA_HOST = os.environ.get("KRITA_MCP_HOST", "127.0.0.1")
KRITA_PORT = int(os.environ.get("KRITA_MCP_PORT", "9876"))
AUTO_LAUNCH = os.environ.get("KRITA_MCP_AUTO_LAUNCH", "1") != "0"

HEAVY_COMMANDS = {"save_document", "export_image", "open_document", "apply_filter", "execute_krita_code", "batch_commands"}
QUICK_COMMANDS = {"ping", "get_krita_info", "get_document_info", "get_layer_info"}


def _default_timeout_for(command: str) -> float:
    if command in HEAVY_COMMANDS:
        return 120.0
    if command in QUICK_COMMANDS:
        return 20.0
    return 45.0


# ============================================================================
# Persistent Keep-Alive TCP Client to Krita Native Bridge (127.0.0.1:9876)
# ============================================================================

class KritaBridgeClient:
    def __init__(self, host: str, port: int) -> None:
        self.host = host
        self.port = port
        self._lock = threading.Lock()
        self._sock: Optional[socket.socket] = None
        self._rx_buf = bytearray()

    def _close_locked(self) -> None:
        if self._sock is not None:
            try:
                self._sock.close()
            except Exception:
                pass
            self._sock = None
        self._rx_buf.clear()

    def _connect_locked(self, timeout: float) -> socket.socket:
        if self._sock is not None:
            return self._sock
        sock = socket.create_connection((self.host, self.port), timeout=timeout)
        try:
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
        except Exception:
            pass
        self._sock = sock
        self._rx_buf.clear()
        return sock

    def exchange(self, payload: Dict[str, Any], timeout: float = 45.0, retry_on_eof: bool = True) -> Dict[str, Any]:
        raw = (json.dumps(payload, ensure_ascii=False) + "\n").encode("utf-8")
        with self._lock:
            attempts = 2 if retry_on_eof else 1
            last_err: Optional[Exception] = None
            for attempt in range(attempts):
                try:
                    sock = self._connect_locked(min(timeout, 5.0))
                    sock.settimeout(timeout)
                    sock.sendall(raw)
                    while True:
                        nl = self._rx_buf.find(b"\n")
                        if nl != -1:
                            line = bytes(self._rx_buf[:nl]).decode("utf-8", errors="replace").strip()
                            del self._rx_buf[: nl + 1]
                            if not line:
                                continue
                            return json.loads(line)
                        chunk = sock.recv(65536)
                        if not chunk:
                            if self._rx_buf:
                                line = bytes(self._rx_buf).decode("utf-8", errors="replace").strip()
                                self._close_locked()
                                if line:
                                    return json.loads(line)
                            raise ConnectionResetError("Krita bridge closed connection")
                        self._rx_buf.extend(chunk)
                except (BrokenPipeError, ConnectionResetError, EOFError) as e:
                    last_err = e
                    self._close_locked()
                    if attempt + 1 < attempts:
                        continue
                    raise
                except Exception:
                    self._close_locked()
                    raise
            raise RuntimeError(str(last_err))


_CLIENT = KritaBridgeClient(KRITA_HOST, KRITA_PORT)


def _tcp_exchange(payload: Dict[str, Any], timeout: float = 45.0) -> Dict[str, Any]:
    cmd = str(payload.get("command", ""))
    return _CLIENT.exchange(payload, timeout=timeout, retry_on_eof=(cmd in QUICK_COMMANDS))


_POWER_EXEMPT_DONE = False


def _ensure_krita_power_exemptions(rish_bin: Optional[str]) -> None:
    global _POWER_EXEMPT_DONE
    if _POWER_EXEMPT_DONE or not rish_bin:
        return
    _POWER_EXEMPT_DONE = True
    try:
        subprocess.run(
            [
                rish_bin,
                "-c",
                (
                    "dumpsys deviceidle whitelist +org.krita >/dev/null 2>&1 || true; "
                    "cmd appops set org.krita RUN_IN_BACKGROUND allow >/dev/null 2>&1 || true; "
                    "cmd appops set org.krita RUN_ANY_IN_BACKGROUND allow >/dev/null 2>&1 || true; "
                    "cmd appops set org.krita WAKE_LOCK allow >/dev/null 2>&1 || true; "
                    "am set-standby-bucket org.krita active >/dev/null 2>&1 || true"
                ),
            ],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            timeout=8,
        )
    except Exception:
        pass


def _ensure_krita_running() -> None:
    rish_bin = shutil.which("rish")
    # 1. Fast non-blocking ping (<1ms on Krita TCP thread)
    try:
        resp = _tcp_exchange({"command": "ping"}, timeout=1.5)
        if resp.get("status") == "success" and resp.get("result", {}).get("ui_ready"):
            _ensure_krita_power_exemptions(rish_bin)
            return
        # TCP reachable but UI still starting -> wait without redundant am start
        if resp.get("status") == "success":
            _ensure_krita_power_exemptions(rish_bin)
            deadline = time.time() + 45.0
            while time.time() < deadline:
                time.sleep(0.4)
                try:
                    r2 = _tcp_exchange({"command": "ping"}, timeout=1.5)
                    if r2.get("status") == "success" and r2.get("result", {}).get("ui_ready"):
                        return
                except Exception:
                    pass
            raise RuntimeError("Krita is still initializing its main window; please try again in a few seconds.")
    except ConnectionRefusedError:
        pass
    except OSError:
        pass

    if not AUTO_LAUNCH:
        raise RuntimeError(
            f"Cannot connect to Krita MCP bridge at {KRITA_HOST}:{KRITA_PORT}. "
            "Please open Krita on your device."
        )

    if rish_bin:
        _ensure_krita_power_exemptions(rish_bin)
        existing_pid = ""
        try:
            pid_res = subprocess.run(
                [rish_bin, "-c", "pidof org.krita"],
                capture_output=True, text=True, timeout=4,
            )
            existing_pid = pid_res.stdout.strip()
        except Exception:
            pass
        try:
            subprocess.run(
                [
                    rish_bin,
                    "-c",
                    "am start-foreground-service -n org.krita/org.krita.android.McpForegroundService -a org.krita.android.action.START_MCP_FGS --ei port 9876",
                ],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                timeout=6,
            )
            time.sleep(0.4)
        except Exception:
            pass
        need_activity = not bool(existing_pid)
        if existing_pid:
            boot_wait = time.time() + 6.0
            while time.time() < boot_wait:
                try:
                    r_boot = _tcp_exchange({"command": "ping"}, timeout=1.5)
                    if r_boot.get("status") == "success":
                        need_activity = False
                        break
                except Exception:
                    pass
                time.sleep(0.4)
            else:
                need_activity = True
        if need_activity:
            try:
                subprocess.run(
                    [
                        rish_bin,
                        "-c",
                        "am start --activity-single-top --activity-clear-top -n org.krita/org.krita.android.MainActivity",
                    ],
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                    timeout=6,
                )
            except Exception:
                pass
    else:
        raise RuntimeError(
            f"Krita is not running (connection refused on {KRITA_HOST}:{KRITA_PORT}) and 'rish' is unavailable. "
            "Please open Krita manually once on your device."
        )

    deadline = time.time() + 45.0
    last_err: Optional[Exception] = None
    while time.time() < deadline:
        try:
            resp = _tcp_exchange({"command": "ping"}, timeout=2.0)
            if resp.get("status") == "success" and resp.get("result", {}).get("ui_ready"):
                return
            if resp.get("status") == "success":
                last_err = RuntimeError(f"TCP connected, waiting for ui_ready=true (ping={resp.get('result')})")
        except Exception as e:
            last_err = e
        time.sleep(0.5)

    raise RuntimeError(
        f"Timed out waiting for Krita MCP bridge at {KRITA_HOST}:{KRITA_PORT} "
        f"(last error: {last_err})"
    )


def send_krita_command(command: str, params: Optional[Dict[str, Any]] = None, timeout: Optional[float] = None) -> Dict[str, Any]:
    _ensure_krita_running()
    eff_timeout = timeout if timeout is not None else _default_timeout_for(command)
    payload: Dict[str, Any] = {
        "command": command,
        "params": params or {},
        "timeout_ms": int(eff_timeout * 1000),
    }
    resp = _tcp_exchange(payload, timeout=eff_timeout + 5.0)
    if resp.get("status") != "success":
        raise RuntimeError(resp.get("error", "Unknown error from Krita"))
    return resp.get("result", {})


# ============================================================================
# MCP Tool Definitions (Blender-MCP Style)
# ============================================================================

TOOLS: List[Dict[str, Any]] = [
    {
        "name": "get_krita_info",
        "description": (
            "Get Krita application status, version, smartphone screen/scaling info, "
            "open documents count, active document summary, and current brush/color settings."
        ),
        "inputSchema": {"type": "object", "properties": {}, "required": []},
    },
    {
        "name": "get_document_info",
        "description": (
            "Get detailed information about the active Krita document, including dimensions, "
            "resolution, color space, background color, and the full recursive layer/mask hierarchy "
            "(analogous to Blender MCP's get_scene_info)."
        ),
        "inputSchema": {"type": "object", "properties": {}, "required": []},
    },
    {
        "name": "get_layer_info",
        "description": (
            "Get detailed properties of a specific layer or mask by name (or active layer if omitted), "
            "including bounds, opacity, blending mode, and SVG content for vector layers "
            "(analogous to Blender MCP's get_object_info)."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "layer_name": {"type": "string", "description": "Name of the layer to inspect. Defaults to active layer."},
                "include_svg": {"type": "boolean", "default": False, "description": "Include serialized SVG XML for vector layers."},
            },
        },
    },
    {
        "name": "get_canvas_screenshot",
        "description": (
            "Capture a live PNG screenshot of the Krita canvas projection or the full Krita window "
            "so you can visually inspect the artwork or UI (analogous to Blender MCP's get_viewport_screenshot)."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "target": {
                    "type": "string",
                    "enum": ["canvas", "window"],
                    "default": "canvas",
                    "description": "'canvas' captures the rendered document projection; 'window' captures the Krita app window.",
                },
                "max_dimension": {
                    "type": "integer",
                    "default": 1024,
                    "description": "Maximum width/height in pixels for the returned PNG.",
                },
                "output_path": {
                    "type": "string",
                    "default": "/data/user/0/com.agy/files/.gemini/krita_screenshot.png",
                    "description": "Path to save the screenshot file.",
                },
                "format": {
                    "type": "string",
                    "enum": ["png", "jpeg"],
                    "default": "png",
                    "description": "Image encoding format ('png' or 'jpeg').",
                },
                "quality": {
                    "type": "integer",
                    "description": "Compression quality (1-100, default 85 for JPEG).",
                },
            },
        },
    },
    {
        "name": "execute_krita_code",
        "description": (
            "Execute arbitrary JavaScript/QtScript automation code inside Krita on the main thread. "
            "Globals pre-bound: Krita (Krita.instance()), activeDocument, activeWindow, activeView, activeNode. "
            "(Analogous to Blender MCP's execute_blender_code.)"
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "code": {"type": "string", "description": "JavaScript code to evaluate in Krita's QJSEngine."}
            },
            "required": ["code"],
        },
    },
    {
        "name": "create_document",
        "description": "Create and open a new Krita canvas document with specified dimensions, resolution, and color space.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "width": {"type": "integer", "default": 1080},
                "height": {"type": "integer", "default": 1920},
                "name": {"type": "string", "default": "Untitled"},
                "resolution": {"type": "number", "default": 300.0},
                "color_model": {"type": "string", "default": "RGBA"},
                "color_depth": {"type": "string", "default": "U8"},
                "profile": {"type": "string", "default": "sRGB-elle-V2-srgbtrc.icc"},
                "background_color": {"type": "string", "description": "Optional hex color e.g. '#ffffff'."},
            },
        },
    },
    {
        "name": "open_document",
        "description": "Open an existing image or Krita document (.kra, .png, .jpg, .psd, .webp, .svg).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file_path": {"type": "string", "description": "Absolute path to the file."}
            },
            "required": ["file_path"],
        },
    },
    {
        "name": "save_document",
        "description": "Save or export the active document to .kra, .krz, .png, .jpg, or .webp.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file_path": {"type": "string", "description": "Output file path. Omit to save in-place."}
            },
        },
    },
    {
        "name": "close_document",
        "description": "Safely close the active document (or all open/deferred documents) without triggering unsaved-changes dialogs or dangling references.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "force": {"type": "boolean", "default": True, "description": "Discard unsaved modified state before closing."},
                "close_all": {"type": "boolean", "default": False, "description": "Close all open and deferred documents."},
            },
        },
    },
    {
        "name": "create_layer",
        "description": "Create a new layer or mask in the active document and make it active.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": {"type": "string", "default": "Layer"},
                "type": {
                    "type": "string",
                    "enum": [
                        "paintlayer",
                        "vectorlayer",
                        "grouplayer",
                        "filterlayer",
                        "filllayer",
                        "clonelayer",
                        "filtermask",
                        "transparencymask",
                        "selectionmask",
                    ],
                    "default": "paintlayer",
                },
                "parent_name": {"type": "string", "description": "Optional parent group layer name."},
                "above_layer": {"type": "string", "description": "Optional sibling layer name to insert above."},
                "opacity": {"type": "integer", "default": 255, "description": "Layer opacity (0-255)."},
                "blending_mode": {"type": "string", "default": "normal"},
                "visible": {"type": "boolean", "default": True},
            },
        },
    },
    {
        "name": "modify_layer",
        "description": "Modify layer properties (name, visibility, opacity, blending_mode, lock, position) or delete/duplicate/merge_down.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "layer_name": {"type": "string", "description": "Target layer name (defaults to active layer)."},
                "operation": {
                    "type": "string",
                    "enum": ["update", "delete", "duplicate", "merge_down"],
                    "default": "update",
                },
                "new_name": {"type": "string"},
                "visible": {"type": "boolean"},
                "opacity": {"type": "integer", "description": "0-255"},
                "blending_mode": {"type": "string"},
                "locked": {"type": "boolean"},
                "alpha_locked": {"type": "boolean"},
                "inherit_alpha": {"type": "boolean"},
                "x": {"type": "integer"},
                "y": {"type": "integer"},
                "set_active": {"type": "boolean"},
            },
        },
    },
    {
        "name": "set_brush_and_colors",
        "description": "Set foreground/background colors, active brush preset, brush size, opacity, flow, rotation, blending mode, or eraser mode.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "foreground_color": {"type": "string", "description": "Hex color e.g. '#ff3366'."},
                "background_color": {"type": "string", "description": "Hex color e.g. '#ffffff'."},
                "brush_preset": {"type": "string", "description": "Preset name or partial match."},
                "brush_size": {"type": "number"},
                "opacity": {"type": "number", "description": "0.0 to 1.0"},
                "flow": {"type": "number", "description": "0.0 to 1.0"},
                "rotation": {"type": "number"},
                "blending_mode": {"type": "string"},
                "eraser_mode": {"type": "boolean"},
            },
        },
    },
    {
        "name": "paint_strokes",
        "description": "Paint real Krita brush strokes (lines, rects, ellipses, polygons, paths) onto a paint layer using the active brush preset.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "layer_name": {"type": "string"},
                "stroke_style": {"type": "string", "enum": ["ForegroundColor", "BackgroundColor", "None"], "default": "ForegroundColor"},
                "fill_style": {"type": "string", "enum": ["ForegroundColor", "BackgroundColor", "Pattern", "None"], "default": "None"},
                "strokes": {
                    "type": "array",
                    "items": {
                        "type": "object",
                        "properties": {
                            "kind": {"type": "string", "enum": ["line", "rect", "ellipse", "polygon", "path"]},
                            "x1": {"type": "number"}, "y1": {"type": "number"},
                            "x2": {"type": "number"}, "y2": {"type": "number"},
                            "pressure1": {"type": "number"}, "pressure2": {"type": "number"},
                            "x": {"type": "number"}, "y": {"type": "number"},
                            "width": {"type": "number"}, "height": {"type": "number"},
                            "points": {"type": "array", "items": {"type": "object"}},
                            "closed": {"type": "boolean"},
                        },
                    },
                },
            },
            "required": ["strokes"],
        },
    },
    {
        "name": "draw_shapes",
        "description": (
            "Render anti-aliased 2D graphics (solid/gradient fills, rects, rounded rects, ellipses, "
            "lines, polygons, polylines, styled text) directly onto a paint layer via QPainter."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "layer_name": {"type": "string"},
                "region_x": {"type": "integer", "default": 0},
                "region_y": {"type": "integer", "default": 0},
                "region_width": {"type": "integer", "description": "Defaults to document width."},
                "region_height": {"type": "integer", "description": "Defaults to document height."},
                "shapes": {
                    "type": "array",
                    "items": {
                        "type": "object",
                        "properties": {
                            "kind": {"type": "string", "enum": ["fill", "rect", "ellipse", "circle", "line", "polygon", "polyline", "path", "text"]},
                            "d": {"type": "string", "description": "SVG path data (M/L/H/V/Q/C/Z) when kind is 'path'."},
                            "blend_mode": {"type": "string", "description": "Optional QPainter blend mode (source_over, multiply, screen, overlay, darken, lighten, difference)."},
                            "fill_color": {"type": "string"},
                            "stroke_color": {"type": "string"},
                            "stroke_width": {"type": "number"},
                            "opacity": {"type": "number"},
                            "x": {"type": "number"}, "y": {"type": "number"},
                            "width": {"type": "number"}, "height": {"type": "number"},
                            "radius": {"type": "number"},
                            "x1": {"type": "number"}, "y1": {"type": "number"},
                            "x2": {"type": "number"}, "y2": {"type": "number"},
                            "points": {"type": "array", "items": {"type": "object"}},
                            "text": {"type": "string"},
                            "font_family": {"type": "string"},
                            "font_size": {"type": "integer"},
                            "bold": {"type": "boolean"},
                            "italic": {"type": "boolean"},
                            "align": {"type": "string", "enum": ["left", "center", "right"]},
                            "valign": {"type": "string", "enum": ["top", "center", "bottom"]},
                            "word_wrap": {"type": "boolean", "default": True},
                            "color": {"type": "string"},
                            "gradient": {"type": "object"},
                        },
                    },
                },
            },
            "required": ["shapes"],
        },
    },
    {
        "name": "add_vector_svg",
        "description": "Add scalable vector shapes/paths/text from an SVG string to a Krita VectorLayer.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "layer_name": {"type": "string", "description": "Target VectorLayer name (auto-creates one if omitted or not a VectorLayer)."},
                "svg": {"type": "string", "description": "Valid SVG XML string."},
            },
            "required": ["svg"],
        },
    },
    {
        "name": "apply_filter",
        "description": "Apply a Krita filter (e.g. 'blur', 'gaussian blur', 'levels', 'invert', 'pixelize', 'oilpaint', 'halftone') to a layer.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "filter_name": {"type": "string"},
                "layer_name": {"type": "string"},
                "config": {"type": "object", "description": "Optional filter configuration properties."},
                "x": {"type": "integer", "default": 0},
                "y": {"type": "integer", "default": 0},
                "width": {"type": "integer"},
                "height": {"type": "integer"},
            },
            "required": ["filter_name"],
        },
    },
    {
        "name": "manage_selection",
        "description": "Create or modify the active document's pixel selection.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "operation": {
                    "type": "string",
                    "enum": ["select_rect", "select_all", "clear", "invert", "feather", "grow", "shrink", "smooth", "cut", "copy", "paste"],
                    "default": "select_rect",
                },
                "x": {"type": "integer", "default": 0},
                "y": {"type": "integer", "default": 0},
                "width": {"type": "integer", "default": 100},
                "height": {"type": "integer", "default": 100},
                "value": {"type": "integer", "default": 255},
                "radius": {"type": "integer", "default": 5},
                "x_radius": {"type": "integer", "default": 2},
                "y_radius": {"type": "integer", "default": 2},
            },
        },
    },
    {
        "name": "list_resources",
        "description": "List available Krita resources (preset, filter, action, palette, gradient, pattern, workspace).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "resource_type": {
                    "type": "string",
                    "enum": ["preset", "filter", "action", "palette", "gradient", "pattern", "workspace"],
                    "default": "preset",
                },
                "query": {"type": "string", "description": "Optional case-insensitive substring filter."},
            },
        },
    },
    {
        "name": "control_ui_and_view",
        "description": "Trigger Krita actions (e.g. 'edit_undo', 'view_toggledockers'), adjust canvas zoom/rotation/mirror, or configure Smartphone UI scale & layout.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "action_id": {"type": "string"},
                "foreground_service": {
                    "type": "boolean",
                    "description": "Start (true) or stop (false) Krita's persistent MCP Foreground Service.",
                },
                "request_battery_exemption": {
                    "type": "boolean",
                    "description": "Prompt Android to ignore battery optimizations (Doze) for Krita if not already exempted.",
                },
                "zoom_level": {"type": "number"},
                "reset_zoom": {"type": "boolean"},
                "rotation": {"type": "number"},
                "mirror": {"type": "boolean"},
                "wrap_around": {"type": "boolean"},
                "apply_phone_layout": {"type": "boolean"},
                "phone_scale": {"type": "number", "description": "Smartphone UI scale factor (0.75 to 4.0, default 1.55)."},
                "message": {"type": "string", "description": "Optional floating toast message on Krita canvas."},
            },
        },
    },
    {
        "name": "batch_commands",
        "description": (
            "Execute multiple Krita MCP commands sequentially in one round-trip on Krita's Qt main thread, "
            "deferring projection refreshes until the end for fast multi-layer rendering."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "commands": {
                    "type": "array",
                    "items": {
                        "type": "object",
                        "properties": {
                            "command": {"type": "string"},
                            "params": {"type": "object"},
                        },
                        "required": ["command"],
                    },
                },
                "refresh_once": {"type": "boolean", "default": True},
                "continue_on_error": {"type": "boolean", "default": False},
            },
            "required": ["commands"],
        },
    },
]


def handle_tool_call(name: str, args: Dict[str, Any]) -> Dict[str, Any]:
    res = send_krita_command(name, args)
    if name == "get_canvas_screenshot" and "image_base64" in res:
        b64 = res.pop("image_base64")
        mime = res.pop("mime_type", "image/png")
        out_path = res.get("file_path")
        if out_path:
            try:
                p = Path(out_path)
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(base64.b64decode(b64))
                res["saved_to_disk"] = True
            except Exception as e:
                res["saved_to_disk"] = False
                res["save_error"] = str(e)
        return {
            "content": [
                {"type": "text", "text": json.dumps(res, indent=2, ensure_ascii=False)},
                {"type": "image", "data": b64, "mimeType": mime},
            ]
        }
    return {
        "content": [
            {"type": "text", "text": json.dumps(res, indent=2, ensure_ascii=False)}
        ]
    }


# ============================================================================
# MCP Stdio Transport (supports both Content-Length & newline-delimited JSON)
# ============================================================================

def _read_mcp_message() -> Tuple[Optional[Dict[str, Any]], bool]:
    """Returns (message_dict, used_content_length_framing)."""
    while True:
        line = sys.stdin.buffer.readline()
        if not line:
            return None, False
        stripped = line.strip()
        if not stripped:
            continue
        if stripped.lower().startswith(b"content-length:"):
            length = int(stripped.split(b":", 1)[1].strip())
            while True:
                hdr = sys.stdin.buffer.readline()
                if not hdr or hdr.strip() == b"":
                    break
            body = sys.stdin.buffer.read(length)
            return json.loads(body.decode("utf-8")), True
        return json.loads(stripped.decode("utf-8")), False


def _write_mcp_message(msg: Dict[str, Any], use_content_length: bool) -> None:
    raw = json.dumps(msg, ensure_ascii=False).encode("utf-8")
    if use_content_length:
        header = f"Content-Length: {len(raw)}\r\n\r\n".encode("ascii")
        sys.stdout.buffer.write(header + raw)
    else:
        sys.stdout.buffer.write(raw + b"\n")
    sys.stdout.buffer.flush()


def serve_stdio() -> None:
    while True:
        try:
            msg, framed = _read_mcp_message()
        except Exception as e:
            err = {"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": str(e)}}
            _write_mcp_message(err, False)
            continue

        if msg is None:
            break

        req_id = msg.get("id")
        method = msg.get("method", "")
        params = msg.get("params") or {}

        # Notifications have no id
        if req_id is None:
            continue

        try:
            if method == "initialize":
                result = {
                    "protocolVersion": params.get("protocolVersion", "2024-11-05"),
                    "capabilities": {"tools": {}},
                    "serverInfo": {"name": "krita-mcp", "version": "1.0.0"},
                }
                _write_mcp_message({"jsonrpc": "2.0", "id": req_id, "result": result}, framed)
            elif method == "ping":
                _write_mcp_message({"jsonrpc": "2.0", "id": req_id, "result": {}}, framed)
            elif method == "tools/list":
                _write_mcp_message({"jsonrpc": "2.0", "id": req_id, "result": {"tools": TOOLS}}, framed)
            elif method == "tools/call":
                tname = params.get("name", "")
                targs = params.get("arguments") or {}
                res = handle_tool_call(tname, targs)
                _write_mcp_message({"jsonrpc": "2.0", "id": req_id, "result": res}, framed)
            else:
                _write_mcp_message(
                    {
                        "jsonrpc": "2.0",
                        "id": req_id,
                        "error": {"code": -32601, "message": f"Method not found: {method}"},
                    },
                    framed,
                )
        except Exception as e:
            _write_mcp_message(
                {
                    "jsonrpc": "2.0",
                    "id": req_id,
                    "result": {
                        "content": [{"type": "text", "text": f"Error: {e}"}],
                        "isError": True,
                    },
                },
                framed,
            )


def main() -> None:
    parser = argparse.ArgumentParser(description="Krita MCP Server for Antigravity")
    parser.add_argument("--cli", nargs=2, metavar=("TOOL", "JSON_ARGS"), help="Run a single tool via CLI")
    args = parser.parse_args()

    if args.cli:
        tname, raw_args = args.cli
        parsed_args = json.loads(raw_args) if raw_args else {}
        res = handle_tool_call(tname, parsed_args)
        print(json.dumps(res, indent=2, ensure_ascii=False))
        return

    serve_stdio()


if __name__ == "__main__":
    main()
