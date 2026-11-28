"""Check how the hearing helper finds voice, reads its ring and cleans Whisper's replies, without a model."""

import array
import io
import math
from pathlib import Path
import sys
import wave

if not __debug__:
    raise SystemExit("These checks use assert; run them without -O.")

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src" / "integrations"))
import neurovision_ear as ear  # noqa: E402

RATE = ear.SAMPLE_RATE


def tone(seconds, amplitude, frequency=220):
    return array.array("h", (int(amplitude * math.sin(2 * math.pi * frequency * index / RATE))
                             for index in range(int(seconds * RATE))))


def hiss(seconds, amplitude=40):
    # A faint, steady background like a quiet room.
    return array.array("h", ((index * 7919) % (2 * amplitude) - amplitude for index in range(int(seconds * RATE))))


def syllables(seconds):
    """Loud 210 ms sounds with 90 ms pauses, like continuous speech. A steady tone that long would rightly
    become background, the way a fan does."""
    samples = array.array("h")
    while len(samples) < seconds * RATE:
        samples.extend(tone(.21, 8000))
        samples.extend(hiss(.09))
    return samples[:int(seconds * RATE)]


def stretches_of(*parts, chunk=4000):
    """Feed the parts in chunks of any size, as the ring delivers them, then a second of quiet to close."""
    samples = array.array("h")
    for part in parts:
        samples.extend(part)
    samples.extend(hiss(1))
    finder, found = ear.SpeechFinder(), []
    for start in range(0, len(samples), chunk):
        found += finder.push(start, samples[start:start + chunk])
    return found


def finds_one_phrase():
    found = stretches_of(hiss(1), tone(1.2, 8000), hiss(1))
    (start, samples), = found
    # The stretch begins up to 300 ms before the voice and lasts at least as long as it.
    assert RATE - 0.4 * RATE <= start <= RATE, start
    assert 1.2 * RATE <= len(samples) <= 2.3 * RATE, len(samples) / RATE


def ignores_short_noises_and_silence():
    assert stretches_of(hiss(2)) == []
    assert stretches_of(hiss(1), tone(.15, 8000), hiss(1)) == [], "A click is not speech"
    hum = stretches_of(hiss(1), tone(30, 8000))
    assert len(hum) == 1 and len(hum[0][1]) < 10 * RATE, "A steady hum must become background"


def splits_long_speech():
    found = stretches_of(hiss(1), syllables(40))
    assert [round(len(samples) / RATE) for _, samples in found] == [15, 15, 11], [len(s) / RATE for _, s in found]
    starts = [start for start, _ in found]
    assert starts[1] - starts[0] == ear.LONGEST_STRETCH and starts[2] - starts[1] == ear.LONGEST_STRETCH


def restarts_after_missed_samples():
    finder = ear.SpeechFinder()
    finder.push(0, hiss(1))
    finder.push(RATE, tone(1, 8000))
    # Samples went missing: what was gathered is returned, and the next ones start fresh.
    closed = finder.push(5 * RATE, hiss(.5))
    assert len(closed) == 1 and closed[0][0] < RATE


def ring_slices():
    assert ear.ring_slices(10, 10, 100) == []
    assert ear.ring_slices(10, 30, 100) == [(10, 30)]
    assert ear.ring_slices(90, 130, 100) == [(90, 100), (0, 30)]
    assert ear.ring_slices(200, 300, 100) == [(0, 100)]


def wav_and_form():
    samples = tone(.5, 1000)
    with wave.open(io.BytesIO(ear.wav_bytes(samples))) as reader:
        assert (reader.getnchannels(), reader.getsampwidth(), reader.getframerate()) == (1, 2, RATE)
        assert array.array("h", reader.readframes(reader.getnframes())) == samples
    body, content_type = ear.multipart({"temperature": "0.0"}, "speech.wav", b"RIFF")
    boundary = content_type.split("boundary=")[1]
    assert body.startswith(f"--{boundary}\r\n".encode()) and body.endswith(f"--{boundary}--\r\n".encode())
    assert b'name="file"; filename="speech.wav"' in body and b"\r\nRIFF\r\n" in body


def cleans_replies():
    reply = {"language": "spanish", "segments": [
        {"text": " Hola,  ¿qué tal?", "no_speech_prob": .1},
        {"text": " [Música]", "no_speech_prob": .2},
        {"text": " Gracias por ver el vídeo.", "no_speech_prob": .9},
        {"text": " ...", "no_speech_prob": .1},
        {"text": " Todo bien.", "no_speech_prob": .3},
    ]}
    assert ear.spoken_text(reply) == "Hola, ¿qué tal? Todo bien."
    assert ear.spoken_language(reply) == "es"
    assert ear.spoken_language({"detected_language": "en"}) == "en"
    assert ear.spoken_text({"text": " (aplausos) "}) == ""


def says_one_line():
    # The app reads UTF-8 whatever the console code page is, and one message per line.
    output = io.BytesIO()
    console = io.TextIOWrapper(output, encoding="cp1252")
    previous, sys.stdout = sys.stdout, console
    try:
        ear.say("speech", 10, 20, "es", "una\tfrase\ncortada en la misión")
    finally:
        sys.stdout = previous
    written = output.getvalue()
    console.detach()  # Keeps the wrapper from closing the buffer it does not own.
    assert written.decode("utf-8") == "speech\t10\t20\tes\tuna frase cortada en la misión\n"


def main():
    finds_one_phrase()
    ignores_short_noises_and_silence()
    splits_long_speech()
    restarts_after_missed_samples()
    ring_slices()
    wav_and_form()
    cleans_replies()
    says_one_line()
    print("The hearing helper finds voice, reads its ring and cleans Whisper replies.")


if __name__ == "__main__":
    main()
