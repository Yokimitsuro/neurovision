"""Transcribe the system audio NeuroVision shares, on this computer, with whisper.cpp.

NeuroVision writes 16 kHz mono samples into a shared ring. This helper finds stretches that sound like
voice, sends each one to a local whisper-server and prints one line per result for the app:

    state<TAB>loading | state<TAB>ready | error<TAB>CODE
    speech<TAB>START_MS<TAB>END_MS<TAB>LANGUAGE<TAB>TEXT

Times are session times. Error codes are translated by the app: missing_engine, engine_exited,
engine_timeout.
"""

import argparse
import array
import ctypes
import io
import json
import math
import os
from pathlib import Path
import queue
import socket
import struct
import subprocess
import sys
import threading
import time
from urllib.error import URLError
from urllib.request import ProxyHandler, Request, build_opener
import uuid
import wave

sys.path.insert(0, str(Path(__file__).resolve().parent))
from neurovision_mcp import HEADER, locked_view  # noqa: E402

# Shared ring written by AudioFeed in src/integrations/local_feed.cpp.
AUDIO_MAPPING = r"Local\NeuroVisionAudioV1"
AUDIO_SIZE = 2 * 1024 * 1024
AUDIO_HEADER = struct.Struct("<QIIQq")  # session, sample rate, capacity in samples, samples written, origin ms
SAMPLE_RATE = 16000

FRAME = SAMPLE_RATE * 30 // 1000         # Loudness is measured every 30 ms.
VOICE_ABOVE_NOISE_DB = 12               # A frame sounds like voice this far above the background...
QUIETEST_VOICE_DB = -50                 # ...and never below this level (dB of full scale).
START_FRAMES = 3                        # Voice for 90 ms opens a stretch.
END_SILENCE_FRAMES = 23                 # 700 ms without voice closes it.
LEAD_FRAMES = 10                        # 300 ms before the voice is kept, so first syllables are not cut.
SHORTEST_VOICE_FRAMES = 8               # Under 240 ms of voice is a click or a knock, not words.
LONGEST_STRETCH = SAMPLE_RATE * 15      # Longer speech is sent in 15-second parts.
NO_SPEECH_LIMIT = .6                    # Whisper segments more likely silence than speech are dropped.
PENDING_STRETCHES = 6                   # Older ones are dropped when transcription falls behind.

ENGINE_START_SECONDS = 90
TRANSCRIBE_TIMEOUT_SECONDS = 120
POLL_SECONDS = .25
MISSING_FEED_SECONDS = 5


class HearingError(Exception):
    """An error code the app translates."""


_output = threading.Lock()


def say(*fields):
    """Print one UTF-8 line for the app, whatever the console code page is. Tabs and line breaks inside fields
    would split it, so they become spaces."""
    line = "\t".join(" ".join(str(field).split()) for field in fields)
    with _output:
        sys.stdout.buffer.write((line + "\n").encode("utf-8", errors="replace"))
        sys.stdout.buffer.flush()


# ---- Shared audio ring -----------------------------------------------------------------------------

class AudioRing:
    """Reads what NeuroVision wrote into the ring since the last read."""

    def __init__(self, name):
        self.name = name
        self.session = None
        self.position = 0

    def read(self):
        """Return (session, origin_ms, first_sample, samples) with the new samples, or None when the ring is
        closed or busy. A new session starts from the oldest sample the ring still holds."""
        with locked_view(self.name, AUDIO_SIZE) as view:
            if view is None:
                return None
            magic, length, active = HEADER.unpack(ctypes.string_at(view, HEADER.size))
            if magic != b"NVF1" or active != 1 or length < AUDIO_HEADER.size:
                return None
            session, rate, capacity, written, origin = AUDIO_HEADER.unpack(
                ctypes.string_at(view + HEADER.size, AUDIO_HEADER.size))
            if rate != SAMPLE_RATE or not capacity or length != AUDIO_HEADER.size + capacity * 2:
                return None
            if session != self.session or written < self.position:
                self.session, self.position = session, 0
            first = max(self.position, written - capacity)
            ring = view + HEADER.size + AUDIO_HEADER.size
            samples = array.array("h")
            for start, end in ring_slices(first, written, capacity):
                samples.frombytes(ctypes.string_at(ring + start * 2, (end - start) * 2))
            self.position = written
            return session, origin, first, samples


def ring_slices(first, written, capacity):
    """Ring positions holding samples first..written-1, as one or two [start, end) slices."""
    count = written - first
    if count <= 0:
        return []
    start = first % capacity
    if start + count <= capacity:
        return [(start, start + count)]
    return [(start, capacity), (0, count - (capacity - start))]


# ---- Finding voice ---------------------------------------------------------------------------------

def loudness(frame):
    """Root-mean-square level of 16-bit samples in dB of full scale."""
    energy = sum(sample * sample for sample in frame) / max(1, len(frame))
    return 10 * math.log10(energy / (32768 * 32768) + 1e-12)


class SpeechFinder:
    """Splits samples, given in order, into stretches that sound like voice. A stretch opens when frames stay
    well above the background level, keeps a short lead-in, and closes after a pause or at its longest."""

    def __init__(self):
        self.noise = None
        self.next_sample = None   # Index the next pushed samples should start at.
        self.partial = array.array("h")  # Samples not yet in a whole frame; they end at next_sample.
        self.lead = []            # Recent quiet frames, as (first_sample, frame).
        self.stretch = None       # [first_sample, samples] while voice lasts.
        self.voiced = 0           # Voiced frames in a row before a stretch opens.
        self.spoken = 0           # Voiced frames inside the open stretch.
        self.silent = 0

    def push(self, first, samples):
        """Add samples starting at index `first` and return the stretches they completed."""
        finished = []
        if self.next_sample is not None and first != self.next_sample:
            finished += self._close()  # Samples were missed; what was gathered ends here.
            self.partial = array.array("h")
            self.lead = []
        start = first - len(self.partial)  # Index of self.partial[0].
        self.partial.extend(samples)
        frames = len(self.partial) // FRAME
        for index in range(frames):
            finished += self._frame(start + index * FRAME, self.partial[index * FRAME:(index + 1) * FRAME])
        self.partial = self.partial[frames * FRAME:]
        self.next_sample = first + len(samples)
        return finished

    def _frame(self, start, frame):
        level = loudness(frame)
        if self.noise is None:
            self.noise = level
        # The background follows quiet moments quickly and loud ones slowly, so voice does not raise it.
        self.noise += (level - self.noise) * (.3 if level < self.noise else .01)
        voiced = level > max(self.noise + VOICE_ABOVE_NOISE_DB, QUIETEST_VOICE_DB)
        finished = []
        if self.stretch is None:
            self.voiced = self.voiced + 1 if voiced else 0
            self.lead.append((start, frame))
            if self.voiced >= START_FRAMES:
                kept = self.lead[-(LEAD_FRAMES + START_FRAMES):]
                samples = array.array("h")
                for _, part in kept:
                    samples.extend(part)
                self.stretch = [kept[0][0], samples]
                self.spoken, self.silent = START_FRAMES, 0
                self.lead = []
            elif len(self.lead) > LEAD_FRAMES + START_FRAMES:
                self.lead.pop(0)
            return finished
        self.stretch[1].extend(frame)
        self.spoken += voiced
        self.silent = 0 if voiced else self.silent + 1
        if self.silent >= END_SILENCE_FRAMES or len(self.stretch[1]) >= LONGEST_STRETCH:
            finished += self._close()
        return finished

    def _close(self):
        stretch, spoken = self.stretch, self.spoken
        self.stretch, self.voiced, self.spoken, self.silent = None, 0, 0, 0
        if stretch is None or spoken < SHORTEST_VOICE_FRAMES:
            return []
        return [(stretch[0], stretch[1])]


# ---- whisper.cpp ------------------------------------------------------------------------------------

def wav_bytes(samples):
    """A 16 kHz mono 16-bit WAV file in memory."""
    buffer = io.BytesIO()
    with wave.open(buffer, "wb") as output:
        output.setnchannels(1)
        output.setsampwidth(2)
        output.setframerate(SAMPLE_RATE)
        output.writeframes(samples.tobytes())
    return buffer.getvalue()


def multipart(fields, file_name, file_bytes):
    boundary = uuid.uuid4().hex
    parts = []
    for name, value in fields.items():
        parts.append(f'--{boundary}\r\nContent-Disposition: form-data; name="{name}"\r\n\r\n{value}\r\n'.encode())
    parts.append(f'--{boundary}\r\nContent-Disposition: form-data; name="file"; filename="{file_name}"\r\n'
                 f"Content-Type: audio/wav\r\n\r\n".encode() + file_bytes + b"\r\n")
    parts.append(f"--{boundary}--\r\n".encode())
    return b"".join(parts), f"multipart/form-data; boundary={boundary}"


def spoken_text(reply):
    """The text of a verbose_json reply, without segments Whisper judged silent and without sound labels
    such as [Music] or (applause)."""
    segments = reply.get("segments")
    if segments is None:
        pieces = [reply.get("text", "")]
    else:
        pieces = [segment.get("text", "") for segment in segments
                  if float(segment.get("no_speech_prob", 0)) <= NO_SPEECH_LIMIT]
    words = []
    for piece in pieces:
        piece = " ".join(piece.split())
        if not piece or (piece[0] in "[(*♪" and piece[-1] in "])*♪"):
            continue
        if any(character.isalnum() for character in piece):
            words.append(piece)
    return " ".join(words).strip()


def spoken_language(reply):
    language = reply.get("detected_language") or reply.get("language") or ""
    return language if len(language) <= 3 else LANGUAGE_CODES.get(language.lower(), language)


LANGUAGE_CODES = {"spanish": "es", "english": "en", "french": "fr", "german": "de", "italian": "it",
                  "portuguese": "pt", "catalan": "ca", "japanese": "ja", "chinese": "zh", "russian": "ru"}


class Whisper:
    """A whisper-server on a free local port, started from the hearing engine folder."""

    def __init__(self, root):
        self.root = Path(root)
        self.process = None
        self.opener = build_opener(ProxyHandler({}))

    def __enter__(self):
        binary = self.root / "runtime" / "whisper-server.exe"
        model = self.root / "models" / "ggml-base.bin"
        if not binary.is_file() or not model.is_file():
            raise HearingError("missing_engine")
        with socket.socket() as reservation:
            reservation.bind(("127.0.0.1", 0))
            port = reservation.getsockname()[1]
        self.url = f"http://127.0.0.1:{port}"
        threads = max(2, min(8, (os.cpu_count() or 4) // 2))
        self.process = subprocess.Popen(
            [str(binary), "--host", "127.0.0.1", "--port", str(port), "--model", str(model), "--language", "auto",
             "--threads", str(threads), "--suppress-nst"],
            cwd=binary.parent, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        try:
            deadline = time.monotonic() + ENGINE_START_SECONDS
            while time.monotonic() < deadline:
                if self.process.poll() is not None:
                    raise HearingError("engine_exited")
                if self.answers():
                    return self
                time.sleep(.5)
            raise HearingError("engine_timeout")
        except BaseException:
            self.close()
            raise

    def answers(self):
        """The server listens once its model is loaded; any HTTP reply means it is ready."""
        try:
            with socket.create_connection(("127.0.0.1", int(self.url.rsplit(":", 1)[1])), timeout=1):
                pass
        except OSError:
            return False
        try:
            with self.opener.open(Request(self.url + "/"), timeout=2):
                return True
        except URLError as error:
            return hasattr(error, "code")  # An HTTP error status still means the server replied.
        except (OSError, ValueError):
            return False

    def transcribe(self, samples):
        """Return (language, text) for 16 kHz mono samples."""
        body, content_type = multipart({"temperature": "0.0", "response_format": "verbose_json"}, "speech.wav",
                                       wav_bytes(samples))
        request = Request(self.url + "/inference", data=body, headers={"Content-Type": content_type})
        with self.opener.open(request, timeout=TRANSCRIBE_TIMEOUT_SECONDS) as reply:
            data = json.load(reply)
        return spoken_language(data), spoken_text(data)

    def close(self):
        if self.process and self.process.poll() is None:
            self.process.terminate()
            try:
                self.process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.process.kill()

    def __exit__(self, *_):
        self.close()


def milliseconds(origin, sample):
    return origin + sample * 1000 // SAMPLE_RATE


def transcribe_forever(whisper, stretches):
    while (job := stretches.get()) is not None:
        start, end, samples = job
        try:
            language, text = whisper.transcribe(samples)
        except (OSError, ValueError):
            continue  # One failed request must not end listening; the next stretch tries again.
        if text:
            say("speech", start, end, language, text)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--private", default="", help="Suffix of the private audio ring.")
    parser.add_argument("--engine-root", type=Path, default=Path(__file__).resolve().parents[1] / "hearing-engine")
    args = parser.parse_args()
    ring = AudioRing(AUDIO_MAPPING + (f".{args.private}" if args.private else ""))
    say("state", "loading")
    try:
        whisper = Whisper(args.engine_root).__enter__()
    except HearingError as error:
        say("error", error)
        return 1
    stretches = queue.Queue()
    worker = threading.Thread(target=transcribe_forever, args=(whisper, stretches), daemon=True)
    worker.start()
    say("state", "ready")
    finder, session, missing_since = SpeechFinder(), None, None
    try:
        while True:
            chunk = ring.read()
            if chunk is None:
                missing_since = missing_since or time.monotonic()
                if time.monotonic() - missing_since > MISSING_FEED_SECONDS:
                    return 0  # NeuroVision stopped listening.
                time.sleep(POLL_SECONDS)
                continue
            missing_since = None
            current, origin, first, samples = chunk
            if current != session:
                finder, session = SpeechFinder(), current
            for start, stretch in finder.push(first, samples):
                while stretches.qsize() >= PENDING_STRETCHES:
                    try:
                        stretches.get_nowait()  # Falling behind: the oldest speech is the least useful.
                    except queue.Empty:
                        break
                stretches.put((milliseconds(origin, start), milliseconds(origin, start + len(stretch)), stretch))
            time.sleep(POLL_SECONDS)
    except KeyboardInterrupt:
        return 0
    finally:
        stretches.put(None)
        whisper.close()


if __name__ == "__main__":
    raise SystemExit(main())
