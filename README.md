# NeuroVision

A Windows app that watches monitors, windows, screen areas, cameras and video files, follows visual changes and remembers text that appears only briefly.

## Using NeuroVision

In an installation next to earlier versions, open **NeuroVision Directo.exe** to reach the cameras and the connections panel.

Open **NeuroVision.exe**, choose a monitor and select **Start watching**. Keep **Read text locally** checked so NeuroVision tries to recognize text in the areas that change. In **Timeline**, **Text only** shows the readings and **Markers only** shows abrupt changes, dark or nearly still intervals and possible global shifts. Select a row to see its evidence and timing.

On first start, the interface uses the Windows language when it is Spanish, English or French; other languages show the interface in English. The **Language** selector picks a translation or returns to **System language**. A manual choice is saved in `NeuroVision.ini`, next to the executable when that folder is writable and in `%LOCALAPPDATA%\NeuroVision` otherwise. Text recognition follows the Windows language settings.

## Watching a single window or screen area

- **Window…** → **Choose window…**. Pick a window from the list to start watching it. Capture follows the window when it moves or resizes, even behind other windows. Minimizing it pauses the session, which resumes when the window is restored. On Windows 11, NeuroVision asks to capture without the yellow border; Windows 10 keeps the border. A separate dialog window may need its own selection or an area that contains it.
- **Screen area…** → **Select area…**. Drag a rectangle inside one monitor and release to start. **Esc** cancels. The area stays fixed on that monitor and shows whatever appears inside it. If the monitor layout changes, select the area again.

You can choose a provider in **AI alerts** and enable automatic alerts for any source. Local reading, visual details and MCP use the image of the selected source. Area cropping happens on the GPU before analysis. Window and area capture require Windows 10 1903 or later and Windows Graphics Capture. [Windows window capture](https://learn.microsoft.com/windows/win32/api/windows.graphics.capture.interop/nf-windows-graphics-capture-interop-igraphicscaptureiteminterop-createforwindow)

## Watching a live camera

In **Video source**, choose **Camera…** and **Choose camera…**. Pick a built-in, USB or virtual camera from the list Windows provides; watching starts when you confirm. Automatic alerts, the timeline and local reading work as with other sources. If a camera is missing, check that Windows detects it and allows desktop apps to use it. [Video capture with Media Foundation](https://learn.microsoft.com/en-us/windows/win32/medfound/audio-video-capture-in-media-foundation)

## Analyzing a video and reviewing camera markers

In **Video source**, choose **Video file…** and select **Open video…**. NeuroVision decodes the file locally and analyzes frames at their presentation times. When the GPU supports it, decoding runs on the GPU and analysis with `--fast` is much faster; otherwise Media Foundation decodes on the CPU. Start with an **H.264 MP4**; other formats depend on the Media Foundation codecs installed in Windows. This source analyzes the image and can read text when that option is on.

You can also open a file directly with `NeuroVision.exe --video "C:\Videos\match.mp4"`.

In **Timeline**, the **Markers only** filter shows camera and scene markers. A **Possible camera jump** means several parts of the frame showed a consistent abrupt shift after a few stable frames. **Jump and return** means the image came back close to the previous framing within 300 ms. The details show the moment, the apparent X and Y displacement and the match improvement gained by aligning the images. Markers also appear in **Memory** and through the local connector.

The same scene detector runs on live screens. It marks abrupt changes that last long enough to rule out some flashes, nearly dark images lasting at least 0.5 s and nearly still images lasting at least 2 s. Markers come from image measurements and do not depend on the game or app on screen; a still menu can produce a nearly still marker.

Markers are timed from the first decoded video frame. The match improvement is a measure of visual alignment. Candidates can also be intentional fast movements. The detector focuses on global shifts and can miss perspective turns, large occlusions and scenes with little detail. Check the marked moment in your player to confirm a glitch.

To write markers as NDJSON from the console, use the command below. A later record with the same `camera_id` adds the return time to the original marker.

```powershell
E:\neurovision\cli\neurovision.exe --video "C:\Videos\match.mp4" > camera-events.ndjson
```

Add `--fast` to process the file as fast as the computer allows. Markers keep the video timing and are also written as `scene_mark` records.

[Reading video with Media Foundation](https://learn.microsoft.com/en-us/windows/win32/medfound/processing-media-data-with-the-source-reader)

## Querying the memory

In **Memory**, choose a range of 30 seconds, 60 seconds or two minutes and select **Show summary**, during or after a session. The summary lists text in the order it appeared and links connection loss, retry and recovery notices recognized in the three languages. The time shown is measured between the observed notices; when evidence is missing, the summary says which notices were seen.

**Stop watching** keeps the timeline so you can review it. Starting another session or closing the app clears that history. The window tries to exclude itself from capture; if Windows does not allow it, move it to another monitor.

Text recognition uses a supported language from your Windows profile; Spanish (Spain) was verified on the test machine. If the OCR engine is unavailable, the app keeps detecting changes and explains why. Crops are processed in memory: the app creates no image files and needs no network connection to watch or read text.

## Connecting an AI client

Open **Advanced connections** in NeuroVision. Turn on **Share events via MCP** to let the connector read the status, activity regions and recognized text. Turn on **Share live image via MCP** to give access to the image of the chosen source. Both options are off when the app starts; automatic alerts work with both off.

`cli\neurovision_mcp.py` uses the MCP stdio transport. It needs Python 3 and runs as the same user, in the same Windows session as NeuroVision; both processes exchange data in memory. If your client uses a cloud provider, that client can include the results it requests in the context it sends to the provider.

You can register the same connector in **Codex** (app and CLI) and **Claude Code**. If a session is already open, reload its MCP configuration or start a new session. Adjust the Python path if yours differs.

```powershell
codex mcp add neurovision -- C:\Python313\python.exe E:\neurovision\cli\neurovision_mcp.py
claude mcp add --transport stdio --scope user neurovision -- C:\Python313\python.exe E:\neurovision\cli\neurovision_mcp.py
```

In **OpenCode v2**, the following command makes it available in all your projects. Check it with `opencode mcp list` and select a model that accepts images in MCP results. In OpenCode v1, add a local server under `mcp.neurovision` with `type` set to `local` and `command` set to a list of two paths: Python and the connector.

```powershell
opencode mcp add neurovision --global -- C:\Python313\python.exe E:\neurovision\cli\neurovision_mcp.py
```

In a client that accepts `mcpServers` and local servers, such as Claude Desktop or Gemini CLI, add the `neurovision` entry to its existing configuration.

```json
{
  "mcpServers": {
    "neurovision": {
      "command": "C:\\Python313\\python.exe",
      "args": ["E:\\neurovision\\cli\\neurovision_mcp.py"]
    }
  }
}
```

The client can call `neurovision_status` or `neurovision_recent` with a range of 1 to 120 seconds and a result limit; `neurovision_look`, `neurovision_focus`, `neurovision_read`, `neurovision_wait`, `neurovision_recall` and `neurovision_structure` are described in the next sections. You can ask it, for example, "Check NeuroVision and tell me when the video jumped and came back." Markers appear in `camera_marks` with `time_ms`, `return_time_ms`, `x_per_mille`, `y_per_mille` and `match_improvement_percent`. Web chats need a connector that can reach the local process. Your own integration can read the same JSON output and offer it as a tool to the model it uses.

```powershell
python E:\neurovision\cli\neurovision_mcp.py --json
```

The `--json` output reports `available: false` when local sharing is off. While sharing, `schema_version` is `1`, `*_ms` times are relative to the session and `truncated` tells whether the snapshot reached its event or reading limit. The connector presents what it observed as evidence; capture is started and stopped from NeuroVision.

[MCP in Codex](https://learn.chatgpt.com/docs/extend/mcp) · [MCP in Claude Code](https://code.claude.com/docs/en/mcp) · [MCP in OpenCode](https://opencode.ai/docs/mcp-servers/) · [Local servers in Claude Desktop](https://modelcontextprotocol.io/docs/develop/connect-local-servers) · [MCP in Gemini CLI](https://github.com/google-gemini/gemini-cli/blob/main/docs/tools/mcp-server.md)

## Sharing the live image

Check **Share live image via MCP** in **Advanced connections** and start watching a source. In the client you can ask, for example, "Use NeuroVision to see what just changed on my screen." The app reduces the texture on the GPU and keeps up to twelve consecutive frames in memory, at up to 384 × 216 pixels and about 15 frames per second. The memory is shared only within the Windows session and with the same user.

An MCP client that accepts images can call `neurovision_look` with `frames` between 1 and 6. It receives the images in order with their times, sequence numbers and a `live` flag that tells an active capture from its last frames. A consumer that needs a continuous subscription can use the commands below: the NDJSON stream keeps timestamps and the PPM stream can feed a local video reader without writing files.

```powershell
python E:\neurovision\cli\neurovision_mcp.py --stream
python E:\neurovision\cli\neurovision_mcp.py --video-pipe
```

For capture without the window, run `E:\neurovision\cli\neurovision.exe --monitor 0 --share-visual`; the stream closes when the process stops, and the console also answers `neurovision_focus`. In the window, the last frames of a stopped session stay available until you turn image sharing off or start another session. Turning it off deletes its local buffer.

The MCP connector provides visual evidence when the client calls a tool. To receive alerts without opening a chat, turn on the observer described in [Automatic alerts](#automatic-alerts-from-the-ai-of-your-choice). How well objects and scenes are described depends on the vision model you connect. The stream carries the image of the source you chose; Windows may leave out the hardware pointer and protected video.

## Looking closer and waiting for changes

`neurovision_look` shows the whole source reduced to 384 × 216 pixels: enough to follow motion, not to read small text. `neurovision_focus` gives the client a closer look at any part of the source, at full resolution when it fits, like moving your eyes to it.

- Pass `region` as `[left, top, right, bottom]` in source pixels, the same coordinates `neurovision_recent` uses.
- Or pass the `event_id` of a change to see that change with 48 pixels of context around it.
- Without either, it returns the whole source.

Areas whose longest side exceeds `max_size` (1280 by default, up to 1920) are reduced, so zoom into a smaller region to read details. The reply gives the region, the image size and its `scale` against the source. It needs **Share live image via MCP** and a running session; NeuroVision answers from the newest image it has, so a paused window or a finished video cannot be focused.

Windows leaves the mouse pointer out of captures, so `neurovision_focus` draws a white ring inside a black one where the pointer is; `pointer: false` leaves the image untouched. Replies from `neurovision_status`, `neurovision_recent` and `neurovision_focus` include `pointer`: whether it is visible and inside the source, its position in source pixels and its shape, such as `arrow`, `text`, `link`, `busy` or `working_in_background`. Cameras and video files have no pointer, and rotated monitors report only whether it is inside.

`neurovision_read` reads the text an area shows right now with Windows OCR, on a full-resolution image, and returns each line with its region. Pass a `region` or the `event_id` of a change. Unlike the automatic reading, it does not share a budget with the rest of the screen, so it reads areas a busy screen would leave unread.

`neurovision_wait` lets the client keep watching instead of asking for images over and over. It returns as soon as its condition is met:

| `until` | Returns when |
| --- | --- |
| `change` | A new visual change starts. Changes smaller than `min_area` source pixels, such as a blinking caret, are ignored. |
| `text` | `text` appears, ignoring case. With a region, the connector reads that region now and again after each change; without one, it waits for the automatic reading, which needs **Read text locally**. |
| `quiet` | The area has had no visual change for `quiet_ms` (1500 ms by default), for example once a page finishes loading. |
| `scene` | A new scene marker appears. |

- `region` limits the wait to an area.
- `timeout_seconds` bounds it: 1 to 55 seconds, 20 by default. Some clients stop tool calls after 60 seconds.
- `lookback_seconds` also accepts events from up to 30 seconds before the call.
- With `focus` set to `true`, the reply includes a full-resolution image of what triggered it.

With a `region` and **Share live image via MCP** on, `change` and `quiet` watch the region's own pixels: the connector compares reduced views of it about ten times a second, like keeping your eyes on that spot. This stays precise on a busy screen, where the change detector can merge distant changes into one large rectangle. `min_area` defaults to 1% of the region, up to 2048 pixels. Without a region, or without image sharing, the wait follows the shared change events, readings and markers; it then needs **Share events via MCP**, which only the window offers, and `min_area` defaults to 2048 pixels.

The reply says how it watched (`pixels` or `events`), whether it matched and why it stopped: `matched`, `timeout`, `observation_stopped`, `new_session` or `sharing_stopped`.

The automatic reading has a budget of eight crops per second and reads areas up to 896 × 448 pixels, so on a busy screen a `text` wait without a region can miss words a person would see. Give the wait a region to have the connector read it directly. You can ask, for example, "Use NeuroVision to wait until the build window at the bottom left says Build succeeded."

`neurovision_read` and region text waits run `neurovision.exe` from the connector's folder, which `cmake --install` puts in `cli`.

## Remembering and understanding the screen

NeuroVision keeps a visual memory of each session while **Share live image via MCP** is on: a picture of the whole source, up to 1280 pixels wide, whenever the image changes noticeably, at most one per second, and one every half minute while anything changes at all. Pictures are JPEG files held in shared memory, never on disk, and the oldest leave once about 24 MB are used, typically after one or two hundred pictures. Starting a session clears the memory; stopping one keeps it until you share images again or start another.

`neurovision_recall` without arguments lists the kept pictures and their times. With `at_ms` (session time) or `seconds_ago`, it returns the picture that was showing at that moment and, with `frames` up to 4, the ones after it. You can ask, for example, "What did the screen look like when the error appeared?"

`neurovision_structure` lists what Windows UI Automation reports in the watched window or screen area: buttons, fields, links, menus, lists and other elements with their names, values, whether they are enabled or focused, and their regions in source pixels. It gives exact names and positions without guessing from pixels. Password fields never include their value. With a window source it describes that window; with a monitor or screen area, the topmost windows over the area. Some apps expose few elements, and cameras and video files have none.

## Listening to the system audio

Turn on **Listen to system audio** under **Advanced connections** to transcribe what your computer plays, such as a video, a call or a game, on this computer. NeuroVision captures the default playback device, finds stretches that sound like speech and sends each one to a local whisper.cpp server. Nothing leaves the computer and no audio files are written.

- The **Timeline** shows what was said as **Speech** rows; **Text only** includes them.
- `neurovision_recent` returns it in `speech`, with start and end times and the detected language, and `neurovision_status` reports `hearing`: `off`, `loading`, `listening` or `failed`.
- `neurovision_wait` with `until: "speech"` returns when words are heard; add `text` to wait for particular words.
- With the **Local · Qwen** provider, automatic alerts receive recent speech as context.

The language is detected for each stretch. Words appear a second or two after they are spoken. The base model makes mistakes, more so with music or several voices at once; NeuroVision drops what Whisper marks as probably not speech and sound labels such as [Music]. Video files that NeuroVision analyzes are not heard, because they are not played; only audio playing on the system is. The console listens too: `cli\neurovision.exe --monitor 0 --listen` prints `speech` records.

The hearing engine is not part of the repository. Put these files in a `hearing-engine` folder next to `NeuroVision.exe`:

| File | Where it comes from | Put it in |
| --- | --- | --- |
| `whisper-server.exe` and the DLLs of `whisper-bin-x64.zip` | [whisper.cpp release b5454](https://github.com/ggml-org/whisper.cpp/releases/tag/b5454) (8.9 MB, SHA-256 `6ba69e34…6ccb`) | `hearing-engine\runtime` |
| `ggml-base.bin`, the multilingual base model | [ggerganov/whisper.cpp on Hugging Face](https://huggingface.co/ggerganov/whisper.cpp/blob/main/ggml-base.bin) (148 MB, SHA-256 `60ed5bc3…2efe`) | `hearing-engine\models` |

Listening also needs Python 3, like the observer.

## Automatic alerts from the AI of your choice

1. Choose the source to watch and open **AI alerts**.
2. Pick a **Provider** and the **Narrate changes** or **Important changes** mode.
3. Check **Enable automatic alerts** and select **Start watching**. If a source is already being watched, alerts start when you check the box.

The observer needs Python 3. NeuroVision looks for it in its own folder and in the `PATH` folders, never in the folder it was started from, and reports when it cannot find it.

You can select **Test connection** before enabling alerts. NeuroVision sends a color image generated in memory to the chosen provider and checks that the model recognizes the color. The test works while nothing is being watched and sends only that image. With an external provider, the request may use quota.

**Narrate changes** describes the initial scene and the visible changes it identifies, such as navigation or activity changes. **Important changes** focuses on notices, transitions and clear outcomes. Both modes show their observations in the tab and as Windows notifications, subject to your system settings.

| Provider | How to connect |
| --- | --- |
| Local · Qwen | Uses the engine installed in `vision-engine`. Includes recent OCR when local reading is on. |
| Codex · OpenAI | Uses Codex CLI or the Codex app engine installed in Windows with your account signed in. Runs a short-lived analysis with the model configured in Codex. |
| Claude · Anthropic API | Enter an Anthropic API key and a vision model ID. `ANTHROPIC_API_KEY` also works when it is set in NeuroVision's environment. |
| Other AI · Compatible API | Enter the full Chat Completions URL, a vision model and the key that provider requires. For OpenAI, for example, use `https://api.openai.com/v1/chat/completions`. Local compatible services over HTTP on the same computer also work. |

To use Gemini, choose **Other AI**, enter `https://generativelanguage.googleapis.com/v1beta/openai/chat/completions` and a vision model enabled for your account. With OpenCode you can enter the API and vision model configured there, as long as that API supports Chat Completions with images. [Gemini compatibility](https://ai.google.dev/gemini-api/docs/openai)

The screen is watched on your computer while the model reasons over sequences of frames from the in-memory buffer; the program saves no capture files. With external providers, enabling alerts sends frames to the selected service and may use quota or incur charges. Keys typed in the form stay in memory while the app runs. The two MCP options are independent of the automatic observer.

When it sees a small, isolated change, the observer can send the overall context plus a before-and-after pair of the same area at full resolution. If the area is replaced quickly, it keeps the last view before it disappeared. This helps read indicators, labels and small notices on high-resolution screens. Detection depends on the change appearing in the buffered frames with enough visual evidence.

The observer keeps pending changes in order and groups up to three scenes in one request with compatible external providers. Each scene gets its own decision. Grouped requests send the before and after views and can reuse identical images. If a reply leaves out a scene, that scene is checked on its own, as are brief scenes and details the model dismissed in a group. Local Qwen compares one scene per request and skips identical intermediate images.

The queue holds up to 12 pending scenes and favors brief scenes and details when it is full. The observer leaves at least two seconds between the starts of external requests and waits longer when a provider is busy. Alerts stay as individual entries in **AI alerts** and can be grouped into one Windows notification. Notifications are silent, at least 15 seconds apart, and skipped while **AI alerts** is on screen. Uncheck the box or select **Stop watching** to stop sending frames and notifications.

The observer remembers recent alerts and incidents such as errors and disconnections for up to 30 minutes, so it can relate a visible recovery to an earlier failure. This context stays in memory for the session, even if you pause alerts or minimize the watched window, and resets when a new session starts or the AI connection changes.

[Codex App Server](https://learn.chatgpt.com/docs/app-server) · [Vision with Claude](https://platform.claude.com/docs/en/build-with-claude/vision) · [Images in Chat Completions](https://developers.openai.com/api/docs/guides/images-vision?api-mode=chat)

The local observer uses the Qwen3‑VL 2B Instruct GGUF weights and llama.cpp for Vulkan. You can start it directly on a monitor by its zero-based index.

```powershell
& 'E:\neurovision\NeuroVision Directo.exe' --watch-ai 0
```

[Official Qwen3‑VL weights](https://huggingface.co/Qwen/Qwen3-VL-2B-Instruct-GGUF) · [Local multimodal processing with llama.cpp](https://github.com/ggml-org/llama.cpp/blob/master/docs/multimodal.md)

## Building and testing

| Folder | Responsibility |
| --- | --- |
| `src/desktop/app/` | Main window: receives Windows messages and coordinates views and services. |
| `src/desktop/views/` | One class per part of the window: header, sidebar, tabs, timeline, memory, AI alerts and connections. |
| `src/desktop/services/` | Capture session, AI observer, MCP sharing, notifications and the message queue between threads. |
| `src/desktop/model/` | Session data (timeline rows and text memory), tested without a window. |
| `src/desktop/ui/` | Shared Win32 building blocks: style, DPI scaling, fonts, control creation and drawing. |
| `src/desktop/text/`, `dialogs/`, `resources/` | Translations and preferences, source pickers and the icon. |
| `src/audio/` | System audio capture and the speech it carries. |
| `src/capture/` | Screen, window, video and camera capture. |
| `src/session/` | Coordinates capture, analysis and publishing for each session. |
| `src/vision/` | Change and motion detection, OCR and local memory. |
| `src/integrations/` | AI observer, hearing helper, providers, MCP, local communication, reading and window structure. |
| `src/cli/` | Console executable entry point. |
| `tests/` | Tests for languages, alerts, timeline, keyboard handling, reading and MCP communication. |
| `assets/` | Logo as a transparent PNG and a Windows icon in several sizes. |
| `samples/` | Sample video and analysis; the video is not stored in git. |

You need Windows 10 (1703 or later) or Windows 11, CMake 3.21 or later, the Visual Studio C++ tools, the Windows SDK and a Direct3D 11 GPU. Run the following in PowerShell from the project folder.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix .
.\NeuroVision.exe
```

The window can also be opened from `build\Release\NeuroVisionApp.exe`. To record events or consume them from another process, use the console executable. Console indexes start at zero.

```powershell
.\build\Release\neurovision.exe --list
.\build\Release\neurovision.exe --monitor 0 --seconds 15 --ocr > events.ndjson
```

You can also watch a window by part of its title or a camera by its index; `--list-windows` and `--list-cameras` show what is available.

```powershell
.\build\Release\neurovision.exe --window "Notepad" --seconds 30 --ocr > window.ndjson
.\build\Release\neurovision.exe --camera 0 --seconds 30 > camera.ndjson
```

`--list` lists the monitors in the session. After choosing an index you can omit `--seconds` to watch until `Ctrl+C`. Redirect the output to a file or a consumer. If you show the events on the monitor being watched, the console text itself creates visual activity.

The self-tests live in a separate executable, `build\Release\neurovision_selftest.exe`, which is not installed. `ctest` runs them all; for example, `--gpu` draws textures on the GPU and checks a one-frame flash, a moving region, a static scene and that both events are kept, without watching the desktop.

## What the engine produces

DXGI delivers monitor updates as textures. Direct3D 11 keeps two textures in VRAM and an HLSL shader counts the pixels that change in each 32 × 32 block, across all three color channels. The CPU reads that compact count, groups active blocks and links nearby regions between observations. Grouping tolerates one inactive block between horizontal or vertical edges.

With reading enabled, the engine copies the selected regions before the next frame arrives. A bounded queue keeps those crops and a separate thread passes them to Windows OCR. Each result keeps the id and time of the frame where the text was seen. The **Notice** and **Possible error** labels come from words such as "warning", "advertencia", "error" or "fallo".

The output is NDJSON, one JSON object per line. `source` gives the geometry when the stream starts or resumes. `first_region` and `latest_region` are `[left, top, right, bottom]` rectangles in texture pixels, with the origin at the top left and exclusive right and bottom edges. `dxgi_rotation` is the `DXGI_MODE_ROTATION` value needed to map those coordinates to the monitor orientation.

A `visual_activity` event keeps its `id` for its whole lifetime. `started` reports new activity, `updated` moves it at most every 100 ms, `ended` means at least 250 ms passed without related changes and `interrupted` means watching was interrupted. `first_seen_ms`, `last_seen_ms` and `time_ms` are milliseconds since the session started. The process keeps up to 128 closed events in memory; when you redirect the output, the full history of the session is in the file.

With `--ocr`, `reader_status` tells whether reading is available. Each `reading` includes the `id` of its source event, the crop's `time_ms`, its `region`, the text and a `text`, `notice` or `possible_error` category. A reading can arrive after its visual event has ended.

In `session_end`, `frames_processed` includes the initial reference frame and `frames_coalesced` counts the intermediate updates DXGI reported as accumulated. During a game or video, a change can go unnoticed if it happens entirely between available updates.

## Current scope

Tracking describes regions of **visual change**. Two nearby regions can merge, and a region stops producing activity once it is static. A flash below its block's threshold can go unnoticed. Throughput depends on the GPU, on the synchronous read of the change count and on the consumer reading the output. A display mode change invalidates the DXGI session and the engine tries to reopen the same monitor. If Windows denies access to the desktop during a session, for example on the lock screen or a UAC prompt, watching pauses with a single `source_disconnected` record and resumes when access returns. With the output piped to another process, the console stops when that process stops reading.

Reading analyzes regions up to 896 × 448 pixels, at most eight crops per second; small text gets a second, enlarged pass. Very small text, areas that change too much and notices without text can go unnoticed. The "Possible error" category is a hint to review the recognized text. The memory identifies connection sequences from recognized phrases and shows the text as evidence; its summary covers the selected range and is rebuilt on every query.

Windows documentation: [Desktop Duplication](https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/desktop-dup-api) · [OCR engine](https://learn.microsoft.com/en-us/uwp/api/windows.media.ocr.ocrengine)
