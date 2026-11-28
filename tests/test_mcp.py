"""Exercise MCP against the same Windows shared memory used by the desktop app."""

import base64
import json
from pathlib import Path
import subprocess
import sys
import uuid

if not __debug__:
    raise SystemExit("These checks use assert; run them without -O.")

SERVER = Path(__file__).resolve().parents[1] / 'src' / 'integrations' / 'neurovision_mcp.py'
sys.path.insert(0, str(SERVER.parent))
import neurovision_mcp
from neurovision_mcp import read_details, visual_tip

IDENTIFIER = uuid.uuid4().hex


def server_command(*arguments):
    bootstrap = (
        "import sys; sys.path.insert(0, sys.argv[1]); import neurovision_mcp as server; "
        "suffix='.'+sys.argv[2]; server.MAPPING+=suffix; server.VISUAL_MAPPING+=suffix; "
        "del sys.argv[1:3]; raise SystemExit(server.main())"
    )
    return [sys.executable, "-B", "-c", bootstrap, str(SERVER.parent), IDENTIFIER, *arguments]


def exchange(requests):
    payload = "".join(json.dumps({"jsonrpc": "2.0", **request}) + "\n" for request in requests)
    completed = subprocess.run(server_command(), input=payload, capture_output=True,
                               encoding="utf-8", check=True, timeout=5)
    return {item["id"]: item for item in map(json.loads, completed.stdout.splitlines())}


def survives_malformed_input():
    lines = [
        b"\n",
        b"{not json\n",
        b"[" * 200000 + b"\n",
        b'{"jsonrpc":"2.0","id":' + b"9" * 5000 + b',"method":"ping"}\n',
        b'{"jsonrpc":"2.0","id":"\\ud800","method":"ping"}\n',
        b'{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25"}}\n',
        b'{"jsonrpc":"2.0","id":2,"method":"ping"}\n',
    ]
    completed = subprocess.run(server_command(), input=b"".join(lines), capture_output=True, check=True, timeout=10)
    replies = [json.loads(line) for line in completed.stdout.decode("utf-8").splitlines()]
    # Invalid JSON, extreme nesting and an oversized number are parse errors; the blank line is ignored.
    assert [reply.get("error", {}).get("code") for reply in replies[:3]] == [-32700] * 3, replies[:3]
    assert replies[3]["id"] == "\ud800" and replies[-1] == {"jsonrpc": "2.0", "id": 2, "result": {}}, replies[3:]


def status():
    responses = exchange([
        {"id": 1, "method": "initialize", "params": {"protocolVersion": "2025-11-25"}},
        {"method": "notifications/initialized"},
        {"id": 2, "method": "tools/list"},
        {"id": 3, "method": "tools/call", "params": {"name": "neurovision_status"}},
    ])
    assert responses[1]["result"]["protocolVersion"] == "2025-11-25"
    assert [tool["name"] for tool in responses[2]["result"]["tools"]] == [
        "neurovision_status", "neurovision_recent", "neurovision_look",
    ]
    assert all(tool["annotations"]["readOnlyHint"] for tool in responses[2]["result"]["tools"])
    return responses[3]["result"]["structuredContent"]


def layout_matches():
    # The C++ writer and this reader are maintained separately; their shared constants must agree.
    layout = json.loads(subprocess.check_output([sys.argv[1], "--layout"], encoding="utf-8", timeout=5))
    assert (layout["events"]["name"], layout["events"]["size"]) == (neurovision_mcp.MAPPING, neurovision_mcp.MAPPING_SIZE)
    assert (layout["visual"]["name"], layout["visual"]["size"]) == (
        neurovision_mcp.VISUAL_MAPPING, neurovision_mcp.VISUAL_MAPPING_SIZE)
    assert (layout["detail"]["name"], layout["detail"]["size"]) == (
        neurovision_mcp.DETAIL_RING_MAPPING, neurovision_mcp.DETAIL_RING_SIZE)
    assert (layout["frames"], layout["details"], layout["width"], layout["height"]) == (
        neurovision_mcp.MAX_FRAMES, neurovision_mcp.MAX_DETAILS, neurovision_mcp.MAX_WIDTH, neurovision_mcp.MAX_HEIGHT)


def main():
    layout_matches()
    survives_malformed_input()
    assert not status()["available"], "The private test feed must start closed"
    process = subprocess.Popen([sys.argv[1], "--feed", IDENTIFIER], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, encoding="utf-8")
    try:
        assert process.stdout.readline().strip() == "Synthetic feed ready", "Test publisher did not start"
        current = status()
        assert current["available"] and current["state"] == "observing" and current["session_id"] == 1
        meta = {"io.modelcontextprotocol/protocolVersion": "2026-07-28"}
        modern = exchange([
            {"id": 1, "method": "server/discover", "params": {"_meta": meta}},
            {"id": 5, "method": "tools/list", "params": {"_meta": meta}},
            {"id": 2, "method": "tools/call", "params": {"_meta": meta, "name": "neurovision_recent"}},
            {"id": 3, "method": "tools/call", "params": {"_meta": meta, "name": "neurovision_recent",
                                                        "arguments": {"seconds": 0}}},
            {"id": 4, "method": "tools/call", "params": {"_meta": meta, "name": "neurovision_look",
                                                        "arguments": {"frames": 2}}},
        ])
        assert "2026-07-28" in modern[1]["result"]["supportedVersions"]
        for request_id in (1, 5):
            discovery = modern[request_id]["result"]
            assert discovery["ttlMs"] == 0 and discovery["cacheScope"] == "private"
        assert any(tool["name"] == "neurovision_look" for tool in modern[5]["result"]["tools"])
        assert modern[2]["result"]["resultType"] == "complete" and modern[3]["error"]["code"] == -32602
        result = modern[2]["result"]["structuredContent"]
        assert result["activity"][0]["phase"] == "ended"
        sequence, = result["connection_sequences"]
        assert [sequence[stage]["text"] for stage in ("loss", "retry", "recovery")] == [
            "CONEXIÓN PERDIDA", "RECONECTANDO", "CONEXIÓN RESTABLECIDA",
        ]
        assert sequence["time_between_notices_ms"] == 3000
        camera, = result["camera_marks"]
        assert camera["time_ms"] == 2800 and camera["return_time_ms"] == 2900
        assert camera["kind"] == "rapid_return" and camera["x_per_mille"] == 125
        scene, = result["scene_marks"]
        assert scene["kind"] == "near_dark" and scene["time_ms"] == 3200 and scene["end_time_ms"] == 3850
        visual = modern[4]["result"]
        assert visual["structuredContent"]["live"] is True
        images = [base64.b64decode(block["data"]) for block in visual["content"] if block["type"] == "image"]
        assert [frame["time_ms"] for frame in visual["structuredContent"]["frames"]] == [2600, 2700]
        assert len(images) == 2 and images[0] != images[1]
        assert all(image.startswith(b"\x89PNG\r\n\x1a\n") for image in images)
        assert visual_tip("." + IDENTIFIER) == (current["session_id"], True, 2)
        detail_session, history = read_details("." + IDENTIFIER)
        (sequence, detail, brief), (next_sequence, replacement, next_brief) = history
        assert detail_session == current["session_id"] and sequence == 1
        assert next_sequence == 2 and not brief and next_brief
        assert next_sequence == history[-1][0] and replacement == history[-1][1]
        assert [frame["time_ms"] for frame, _ in replacement] == [2700, 2800]
        assert [frame["view"] for frame, _ in detail] == ["detail_before", "detail_after"]
        assert [frame["time_ms"] for frame, _ in detail] == [2600, 2700]
        assert all(frame["region"] == (10, 20, 12, 21) for frame, _ in detail)
        assert detail[0][1] == bytes([255, 0, 0, 0, 255, 0]) and detail[1][1] == bytes([0, 255, 0, 0, 0, 255])
        standalone = subprocess.check_output(server_command("--json"), encoding="utf-8", timeout=5)
        assert json.loads(standalone)["session_id"] == current["session_id"]
    finally:
        _, errors = process.communicate(input="\n", timeout=5)
        assert process.returncode == 0, errors
    assert not status()["available"], "The feed must be unavailable when the publisher closes"
    assert read_details("." + IDENTIFIER) is None
    print("MCP and JSON received and released the local NeuroVision feed.")


if __name__ == "__main__":
    main()
