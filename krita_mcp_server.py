#!/usr/bin/env python3
"""
Krita MCP Server for Antigravity (Blender-MCP Architecture)

Bridges Antigravity (MCP over stdio JSON-RPC 2.0) to Krita Android's
embedded TCP MCP Bridge at 127.0.0.1:9876.
"""

import argparse
import json
import os
import socket
import subprocess
import sys
import time
from typing import Any, Dict, List, Optional, Tuple

KRITA_HOST = os.environ.get("KRITA_MCP_HOST", "127.0.0.1")
KRITA_PORT = int(os.environ.get("KRITA_MCP_PORT", "9876"))
AUTO_LAUNCH = os.environ.get("KRITA_MCP_AUTO_LAUNCH", "1") != "0"

# ============================================================================
# TCP Client to Krita Native Bridge (127.0.0.1:9876)
# ============================================================================

def _tcp_exchange(payload: Dict[str, Any], timeout: float = 30.0) -> Dict[str, Any]:
    raw = (json.dumps(payload, ensure_ascii=False) + "\n").encode("utf-8")
    with socket.create_connection((KRITA_HOST, KRITA_PORT), timeout=timeout) as sock:
        sock.settimeout(timeout)
        sock.sendall(raw)
        chunks: List[bytes] = []
        while True:
            data = sock.recv(65536)
            if not data:
                break
            chunks.append(data)
            if b"\n" in data:
                break
        text = b"".join(chunks).decode("utf-8", errors="replace").strip()
        if not text:
            raise RuntimeError("Empty response from Krita bridge")
        first_line = text.splitlines()[0]
        return json.loads(first_line)


def _ensure_krita_running() -> None:
    try:
        resp = _tcp_exchange({"command": "ping"}, timeout=1.5)
        if resp.get("status") == "success" and resp.get("result", {}).get("ui_ready"):
            return
    except Exception:
        pass

    if not AUTO_LAUNCH:
        raise RuntimeError(
            f"Cannot connect to Krita MCP bridge at {KRITA_HOST}:{KRITA_PORT}. "
            "Please open Krita on your device."
        )

    # Auto-launch Krita via Shizuku (rish) if available
    try:
        subprocess.run(
            ["rish", "-c", "am start -n org.krita/org.krita.android.MainActivity"],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            timeout=5,
        )
    except Exception:
        pass

    deadline = time.time() + 18.0
    last_err: Optional[Exception] = None
    while time.time() < deadline:
        try:
            resp = _tcp_exchange({"command": "ping"}, timeout=2.0)
            if resp.get("status") == "success" and resp.get("result", {}).get("ui_ready"):
                return
        except Exception as e:
            last_err = e
        time.sleep(0.5)

    raise RuntimeError(
        f"Timed out waiting for Krita MCP bridge at {KRITA_HOST}:{KRITA_PORT} "
        f"(last error: {last_err})"
    )


def send_krita_command(command: str, params: Optional[Dict[str, Any]] = None, timeout: float = 30.0) -> Dict[str, Any]:
    _ensure_krita_running()
    resp = _tcp_exchange({"command": command, "params": params or {}}, timeout=timeout)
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
                "layer_name": {"type": "string", "description": "Name of the layer to inspect. Defaults to active layer."}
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
                    "description": "Path to save the PNG screenshot.",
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
                            "kind": {"type": "string", "enum": ["fill", "rect", "ellipse", "circle", "line", "polygon", "polyline", "text"]},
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
]


def handle_tool_call(name: str, args: Dict[str, Any]) -> Dict[str, Any]:
    res = send_krita_command(name, args)
    if name == "get_canvas_screenshot" and "image_base64" in res:
        b64 = res.pop("image_base64")
        return {
            "content": [
                {"type": "text", "text": json.dumps(res, indent=2, ensure_ascii=False)},
                {"type": "image", "data": b64, "mimeType": "image/png"},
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
