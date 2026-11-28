"""Exercise MCP against the same Windows shared memory used by the desktop app."""

import base64
import json
from pathlib import Path
import struct
import subprocess
import sys
import threading
import uuid
import zlib

if not __debug__:
    raise SystemExit("These checks use assert; run them without -O.")

SERVER = Path(__file__).resolve().parents[1] / 'src' / 'integrations' / 'neurovision_mcp.py'
sys.path.insert(0, str(SERVER.parent))
import neurovision_ear
import neurovision_mcp
from neurovision_mcp import read_details, visual_tip

IDENTIFIER = uuid.uuid4().hex
CLI = Path(sys.argv[1]).resolve().with_name("neurovision.exe")  # Built next to the self-test executable.
BANNER = [80, 400, 560, 480]  # Where the synthetic source shows the text NEUROVISION 42.


def server_command(*arguments):
    # The server reads private test feeds and uses the freshly built console helper.
    bootstrap = (
        "import pathlib, sys; sys.path.insert(0, sys.argv[1]); import neurovision_mcp as server; "
        "suffix='.'+sys.argv[2]; server.MAPPING+=suffix; server.VISUAL_MAPPING+=suffix; "
        "server.FOCUS_REQUEST_MAPPING+=suffix; server.FOCUS_MAPPING+=suffix; server.MEMORY_MAPPING+=suffix; "
        "server.CLI_PATH=pathlib.Path(sys.argv[3]); del sys.argv[1:4]; raise SystemExit(server.main())"
    )
    return [sys.executable, "-B", "-c", bootstrap, str(SERVER.parent), IDENTIFIER, str(CLI), *arguments]


def exchange(requests):
    payload = "".join(json.dumps({"jsonrpc": "2.0", **request}) + "\n" for request in requests)
    completed = subprocess.run(server_command(), input=payload, capture_output=True,
                               encoding="utf-8", check=True, timeout=10)
    return {item["id"]: item for item in map(json.loads, completed.stdout.splitlines())}


def call(request_id, name, arguments=None):
    return {"id": request_id, "method": "tools/call", "params": {"name": name, "arguments": arguments or {}}}


def calls(*requests):
    """Run tool calls on one initialized connection."""
    return exchange([{"id": 0, "method": "initialize", "params": {"protocolVersion": "2025-11-25"}}, *requests])


def png_pixel(block, x, y):
    """Read one RGB pixel of a PNG written by the connector (8-bit RGB, filter 0 on every row)."""
    data = base64.b64decode(block["data"])
    width, height = struct.unpack(">II", data[16:24])
    position, compressed = 8, b""
    while position < len(data):
        length, kind = struct.unpack(">I4s", data[position:position + 8])
        if kind == b"IDAT":
            compressed += data[position + 8:position + 8 + length]
        position += 12 + length
    rows = zlib.decompress(compressed)
    start = y * (width * 3 + 1) + 1 + x * 3
    return (width, height), tuple(rows[start:start + 3])


def focus_and_wait():
    """Ask the synthetic publisher for closer looks and wait for what its snapshot already holds."""
    replies = calls(
        call(1, "neurovision_focus", {"region": [100, 50, 300, 150]}),
        call(2, "neurovision_focus", {"max_size": 320}),
        call(3, "neurovision_focus", {"event_id": 1}),
        call(4, "neurovision_focus", {"region": [700, 0, 800, 10]}),
        call(5, "neurovision_focus", {"region": [1, 1, 2, 2], "event_id": 1}),
        call(6, "neurovision_wait", {"until": "text", "text": "restablecida", "lookback_seconds": 2, "focus": True}),
        call(7, "neurovision_wait", {"until": "quiet"}),
        call(8, "neurovision_wait", {"until": "scene", "lookback_seconds": 2}),
        call(9, "neurovision_wait", {"until": "text", "text": "restablecida", "lookback_seconds": 5,
                                     "region": [0, 200, 100, 300], "timeout_seconds": 1}),
        call(10, "neurovision_wait", {"until": "text"}),
    )
    native = replies[1]["result"]
    assert not native["isError"], native
    assert native["structuredContent"]["region"] == [100, 50, 300, 150]
    assert native["structuredContent"]["scale"] == 1.0
    image = native["content"][1]
    # The publisher paints each pixel with its source column and row, so the corners prove the crop.
    assert png_pixel(image, 0, 0) == ((200, 100), (100, 50, 128))
    assert png_pixel(image, 199, 99) == ((200, 100), (299 % 256, 149, 128))
    whole = replies[2]["result"]["structuredContent"]
    assert (whole["region"], whole["width"], whole["height"], whole["scale"]) == ([0, 0, 640, 480], 320, 240, .5)
    around = replies[3]["result"]["structuredContent"]
    assert around["region"] == [16, 0, 568, 144] and around["width"] == 552, around
    outside = replies[4]["result"]
    assert outside["isError"] and "640 x 480" in outside["content"][0]["text"], outside
    assert replies[5]["error"]["code"] == -32602 and replies[10]["error"]["code"] == -32602

    text = replies[6]["result"]["structuredContent"]
    assert text["matched"] and text["trigger"]["reading"]["text"] == "CONEXIÓN RESTABLECIDA", text
    assert text["focus"]["region"] == [16, 0, 568, 144]
    assert [block["type"] for block in replies[6]["result"]["content"]] == ["text", "text", "image"]
    quiet = replies[7]["result"]["structuredContent"]
    assert quiet["matched"] and quiet["trigger"] == {"quiet_since_ms": 1100}, quiet
    scene = replies[8]["result"]["structuredContent"]
    assert scene["matched"] and scene["trigger"]["scene_mark"]["kind"] == "near_dark", scene
    elsewhere = replies[9]["result"]["structuredContent"]
    assert not elsewhere["matched"] and elsewhere["reason"] == "timeout" and elsewhere["waited_ms"] >= 1000, elsewhere
    # Without a region a wait follows the events; with one and image sharing, it reads the region itself.
    assert (text["method"], quiet["method"], elsewhere["method"]) == ("events", "events", "pixels")


def pointer_memory_and_reading():
    """The pointer, the visual memory, reading on demand and a text wait that reads the region itself."""
    replies = calls(
        call(1, "neurovision_status"),
        call(2, "neurovision_recall"),
        call(3, "neurovision_recall", {"at_ms": 2000}),
        call(4, "neurovision_recall", {"seconds_ago": 0}),
        call(5, "neurovision_recall", {"at_ms": 0, "frames": 2}),
        call(6, "neurovision_read", {"region": BANNER}),
        call(7, "neurovision_wait", {"until": "text", "text": "neurovision 42", "region": BANNER, "timeout_seconds": 5}),
        call(8, "neurovision_focus", {"region": [0, 0, 64, 64]}),
        call(9, "neurovision_recall", {"at_ms": 1, "seconds_ago": 1}),
    )
    # The synthetic source sits far outside every monitor, so the pointer is never inside it.
    position = replies[1]["result"]["structuredContent"]["pointer"]
    assert position["inside"] is False and position["shape"] and "visible" in position, position
    listed = replies[2]["result"]["structuredContent"]
    assert [frame["time_ms"] for frame in listed["keyframes"]] == [1000, 3000] and listed["session_time_ms"] == 5000
    for request_id, times in ((3, [1000]), (4, [3000]), (5, [1000, 3000])):
        result = replies[request_id]["result"]
        assert [frame["time_ms"] for frame in result["structuredContent"]["keyframes"]] == times, result
        images = [block for block in result["content"] if block["type"] == "image"]
        assert all(block["mimeType"] == "image/jpeg" and base64.b64decode(block["data"])[:2] == b"\xff\xd8"
                   for block in images) and len(images) == len(times)
    reading = replies[6]["result"]["structuredContent"]
    assert "NEUROVISION 42" in reading["text"].upper().replace("\n", " "), reading
    line = next(line for line in reading["lines"] if "42" in line["text"])
    assert BANNER[0] <= line["region"][0] < line["region"][2] <= BANNER[2], line
    assert BANNER[1] <= line["region"][1] < line["region"][3] <= BANNER[3], line
    text = replies[7]["result"]["structuredContent"]
    assert text["matched"] and text["method"] == "pixels" and "42" in text["trigger"]["reading"]["text"], text
    looked = replies[8]["result"]["structuredContent"]
    assert looked["pointer"]["inside"] is False and looked["pointer"]["in_image"] is None, looked
    assert replies[9]["error"]["code"] == -32602


def hearing():
    """Speech in the shared snapshot, a wait for it, and the audio ring the hearing helper reads."""
    replies = calls(
        call(1, "neurovision_status"),
        call(2, "neurovision_recent", {"seconds": 5}),
        call(3, "neurovision_wait", {"until": "speech", "text": "DESCARGA", "lookback_seconds": 2, "timeout_seconds": 2}),
        call(4, "neurovision_wait", {"until": "speech", "text": "nada", "lookback_seconds": 2, "timeout_seconds": 1}),
        call(5, "neurovision_wait", {"until": "change", "text": "x"}),
    )
    assert replies[1]["result"]["structuredContent"]["hearing"] == "listening"
    heard, = replies[2]["result"]["structuredContent"]["speech"]
    assert (heard["start_ms"], heard["end_ms"], heard["language"]) == (4100, 4900, "es"), heard
    matched = replies[3]["result"]["structuredContent"]
    assert matched["matched"] and matched["trigger"]["speech"]["text"] == "La descarga ha terminado", matched
    assert not replies[4]["result"]["structuredContent"]["matched"]
    assert replies[5]["error"]["code"] == -32602

    ring = neurovision_ear.AudioRing(neurovision_ear.AUDIO_MAPPING + "." + IDENTIFIER)
    session, origin, first, samples = ring.read()
    # The ring wrapped once by 500 samples, so it starts at sample 500 and keeps the newest minute in order.
    assert (session, origin, first, len(samples)) == (1, 2000, 500, 16000 * 60)
    assert all(value == (first + index) % 1000 for index, value in enumerate(samples[:2000]))
    assert all(value == (first + index) % 1000 for index, value in enumerate(samples[-2000:], len(samples) - 2000))
    assert ring.read()[3] == neurovision_ear.array.array("h"), "A second read must only return new samples"


def watch_pixels(publisher):
    """With a region, change and quiet compare the region's own pixels through focus requests."""
    region = [100, 50, 300, 150]
    flip = threading.Timer(.6, lambda: (publisher.stdin.write("flip\n"), publisher.stdin.flush()))
    flip.start()
    try:
        replies = calls(
            call(1, "neurovision_wait", {"until": "change", "region": region, "timeout_seconds": 5}),
            call(2, "neurovision_wait", {"until": "quiet", "region": region, "quiet_ms": 300}),
            call(3, "neurovision_wait", {"until": "change", "region": region, "timeout_seconds": 1}),
        )
    finally:
        flip.join()
    change = replies[1]["result"]["structuredContent"]
    assert change["matched"] and change["method"] == "pixels" and change["waited_ms"] >= 500, change
    # The whole 200 x 100 region turned bluer, measured on a reduced view and scaled back to source pixels.
    assert change["trigger"]["visual_change"]["changed_pixels"] == 200 * 100, change
    quiet = replies[2]["result"]["structuredContent"]
    assert quiet["matched"] and quiet["method"] == "pixels" and 300 <= quiet["waited_ms"] < 2000, quiet
    assert quiet["trigger"] == {"quiet_since_ms": None}
    still = replies[3]["result"]["structuredContent"]
    assert not still["matched"] and still["reason"] == "timeout" and still["method"] == "pixels", still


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
        "neurovision_status", "neurovision_recent", "neurovision_look", "neurovision_focus", "neurovision_read",
        "neurovision_recall", "neurovision_structure", "neurovision_wait",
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
    assert (layout["focus_request"]["name"], layout["focus_request"]["size"]) == (
        neurovision_mcp.FOCUS_REQUEST_MAPPING, neurovision_mcp.FOCUS_REQUEST_SIZE)
    assert (layout["focus"]["name"], layout["focus"]["size"]) == (neurovision_mcp.FOCUS_MAPPING, neurovision_mcp.FOCUS_SIZE)
    assert (layout["memory"]["name"], layout["memory"]["size"]) == (neurovision_mcp.MEMORY_MAPPING, neurovision_mcp.MEMORY_SIZE)
    assert (layout["audio"]["name"], layout["audio"]["size"]) == (neurovision_ear.AUDIO_MAPPING, neurovision_ear.AUDIO_SIZE)
    assert neurovision_ear.AUDIO_HEADER.size + layout["audio_capacity"] * 2 <= neurovision_ear.AUDIO_SIZE - neurovision_mcp.HEADER.size
    assert (layout["frames"], layout["details"], layout["width"], layout["height"]) == (
        neurovision_mcp.MAX_FRAMES, neurovision_mcp.MAX_DETAILS, neurovision_mcp.MAX_WIDTH, neurovision_mcp.MAX_HEIGHT)
    assert (layout["focus_edge"], layout["focus_pixels"]) == (neurovision_mcp.FOCUS_MAX_EDGE, neurovision_mcp.FOCUS_MAX_PIXELS)
    assert neurovision_mcp.FOCUS_HEADER.size + neurovision_mcp.FOCUS_MAX_PIXELS * 3 <= (
        neurovision_mcp.FOCUS_SIZE - neurovision_mcp.HEADER.size), "The largest focus must fit its feed"


def closed_feeds_explain_themselves():
    replies = calls(call(1, "neurovision_focus"), call(2, "neurovision_wait"))
    assert replies[1]["result"]["isError"] and "Share live image" in replies[1]["result"]["content"][0]["text"]
    assert replies[2]["result"]["isError"] and "Share events" in replies[2]["result"]["content"][0]["text"]


def main():
    layout_matches()
    survives_malformed_input()
    assert not status()["available"], "The private test feed must start closed"
    closed_feeds_explain_themselves()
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
        focus_and_wait()
        pointer_memory_and_reading()
        hearing()
        watch_pixels(process)
    finally:
        _, errors = process.communicate(input="\n", timeout=5)
        assert process.returncode == 0, errors
    assert not status()["available"], "The feed must be unavailable when the publisher closes"
    assert read_details("." + IDENTIFIER) is None
    print("MCP and JSON received and released the local NeuroVision feed, closer looks and waits.")


if __name__ == "__main__":
    main()
