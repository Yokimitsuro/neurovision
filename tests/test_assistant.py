"""Check the change gate independently of model latency or desktop contents."""
import json
from io import BytesIO, StringIO
from pathlib import Path
from queue import Empty, Queue
import sys
from threading import Event
from unittest.mock import patch

if not __debug__:
    raise SystemExit('These checks use assert; run them without -O.')

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'src' / 'integrations'))
from http.client import IncompleteRead
from urllib.error import HTTPError
import neurovision_ai
from neurovision_ai import (Alerts, ChangeGate, LocalModel, MISSING, ObservationMemory, PendingFrames, Scene,
                            batch_alerts, emit, json_reply, observe, parse_alert, reason, scene_prompt, test_vision)
from observer_backends import (ANTHROPIC_URL, CodexObserver, HttpObserver, ObserverError, TemporaryError,
                               batch_parts)


def image(milliseconds, alert=False, cursor=False, recovered=False):
    rgb = bytearray(b'\x22\x35\x45' * (64 * 36))
    if alert or recovered:
        for y in range(8, 25):
            for x in range(15, 51):
                offset = 3 * (y * 64 + x)
                rgb[offset:offset + 3] = b'\x28\xda\x38' if recovered else b'\xda\x28\x38'
    if cursor:
        rgb[:3] = b'\xff\xff\xff'
    return {'width': 64, 'height': 36, 'time_ms': milliseconds}, rgb


gate = ChangeGate()
assert gate.observe(image(0)) is None
assert gate.observe(image(200, cursor=True)) is None
assert gate.observe(image(400, alert=True)) is None
assert gate.observe(image(600)) is None
assert gate.observe(image(1000, alert=True)) is None
assert gate.observe(image(1250, alert=True)) is None
assert gate.observe(image(1500, alert=True)).before[0]['time_ms'] == 0
assert all(gate.observe(image(ts, alert=True)) is None for ts in range(1800, 9500, 300))

alerts = Alerts()
assert alerts.new('Apareció un aviso de conexión perdida.', 1500)
assert not alerts.new('Apareció un aviso de conexión perdida', 8000)
assert alerts.new('Se abrió una ventana de ajustes.', 9000)
assert alerts.new('Estado de copia: OPERACIÓN FALLIDA.', 10000)
assert alerts.new('Estado de copia: OPERACIÓN FINALIZADA.', 11000)
assert alerts.new('Estado de copia: OPERACIÓN FALLIDA.', 12000)
assert parse_alert('{"alert": true, "message":"Apareció una ventana."}') == 'Apareció una ventana.'
assert parse_alert('{"alert": true, "message":"Aviso de NeuroVision."}') is None
assert parse_alert('{"alert": false, "message":"Cambió el cursor."}') is None

memory = ObservationMemory()
earlier_error = 'Error al copiar el archivo.'
memory.remember(250, earlier_error)
for index in range(25):
    memory.remember(1000 + index * 1000, f'Cambió la pestaña {index}.')
memory.remember(150000, 'Aviso posterior.')
recovery = Scene(1, [image(120000, recovered=True)], [])
prompt = scene_prompt(recovery, 'es', memory)
assert earlier_error in prompt and 'Cambió la pestaña 24.' in prompt and 'Aviso posterior.' not in prompt
assert earlier_error not in scene_prompt(Scene(1, [image(1800251)], []), 'es', memory)
assert earlier_error not in scene_prompt(recovery, 'es', ObservationMemory())

pending = PendingFrames(limit=3)
pending.begin(1)
intro = Scene(1, [], [], 'initial')
brief = Scene(1, [image(100, alert=True)], [], 'brief')
new_view = Scene(1, [image(300, recovered=True)], [])
later_view = Scene(1, [image(1800)], [])
for item in (intro, brief, new_view, later_view):
    pending.put(item)
assert pending.take(2, timeout=0) == [brief, new_view]
assert pending.take(1, timeout=0) == [later_view]
pending.begin(2)
pending.put(brief)
try:
    pending.take(1, timeout=0)
except Empty:
    pass
else:
    raise AssertionError('The scene queue must be empty after one dequeue.')

# Several frames can arrive between polls while a previous turn is still running.
# Keep a short error and its replacement even though only the recovery is now on-screen.
batch = [image(0), *(image(t, alert=True) for t in (70, 135, 205)),
         *(image(t, recovered=True) for t in (270, 420, 550, 700))]
for sequence, (metadata, _) in enumerate(batch, 1):
    metadata['sequence'] = sequence
with patch('neurovision_ai.read_visual', side_effect=[(8, True, batch), (8, False, [])]), \
        patch('neurovision_ai.visual_tip', return_value=None), \
        patch('neurovision_ai.read_details', return_value=None), patch('neurovision_ai.time.sleep'):
    observe('.fixture', False, True, pending, Event())
first, second = pending.take(2, timeout=0)
assert first.kind == 'brief' and first.images[-1] == batch[3]
assert second.kind == 'scene' and second.images[0] == batch[3] and second.images[-1] == batch[-1]

assert batch_alerts('{"results":[{"scene":2,"alert":true,"message":"Copia completa."}]}', 2) == [
    MISSING, 'Copia completa.',
]
assert batch_alerts('{"results":[{"scene":1,"alert":false,"message":""},'
                    '{"scene":1,"alert":true,"message":"Copia completa."}]}', 1) == [MISSING]


class IncompleteObserver:
    def explain_batch(self, scenes, system):
        assert [images[-1][0]['time_ms'] for images, _ in scenes] == [205, 700]
        assert 'independently' in system
        assert all('Error previo de sincronización.' in prompt for _, prompt in scenes)
        return '{"results":[{"scene":2,"alert":true,"message":"Copia completa."}]}'

    def explain(self, images, system, prompt):
        assert images[-1][0]['time_ms'] == 205
        assert 'briefly visible' in prompt
        assert 'Error previo de sincronización.' in prompt
        return '{"alert":true,"message":"No se pudo copiar."}'


done, errors, delivered = Event(), Queue(), []
pending.put(first)
pending.put(second)


def receive(kind, timestamp, message):
    assert kind == 'alert'
    delivered.append((timestamp, message))
    if len(delivered) == 2:
        done.set()


with patch('neurovision_ai.visual_tip', return_value=(8, True, 0)), patch('neurovision_ai.emit', receive):
    reason(IncompleteObserver(), 'es', '.fixture', False, pending, done, errors, False,
           [(50, 'Error previo de sincronización.')])
assert errors.empty()
assert delivered == [(205, 'No se pudo copiar.'), (700, 'Copia completa.')]

pack = batch_parts([(first.images, 'Error evidence.'), (second.images, 'Recovery evidence.')],
                   lambda _payload: {'type': 'image'})
assert sum(part['type'] == 'image' for part in pack) == 3
assert any(part.get('text') == 'Before at 205 ms. Use previously shown image 2.' for part in pack)

frames = [image(0), image(1500, alert=True)]
answer = '{"alert": true, "message":"Apareció un aviso."}'

local = LocalModel('.')
with patch.object(local, 'request', return_value={'choices': [{'message': {'content': answer}}]}) as request:
    local.explain([frames[0], image(1000, alert=True), frames[1]], 'Observe.', 'Compare the scene.')
    assert sum(part['type'] == 'image_url' for part in request.call_args.args[1]['messages'][1]['content']) == 2


class StubEndpoint:
    def __init__(self, endpoint, claude, grouped=False):
        self.endpoint, self.claude, self.grouped = endpoint, claude, grouped

    def open(self, request, timeout):
        assert request.full_url == self.endpoint and request.get_method() == 'POST'
        data = json.loads(request.data)
        content = data['messages'][-1]['content']
        captions = [part['text'] for part in content if part['type'] == 'text']
        if self.grouped:
            assert captions == ['BEGIN SCENE 1\nError evidence.', 'View at 0 ms (image 1).', 'END SCENE 1',
                                'BEGIN SCENE 2\nRecovery evidence.', 'View at 1500 ms (image 2).', 'END SCENE 2']
        else:
            assert captions == ['Compare the scene.', 'Frame at 0 ms.', 'Frame at 1500 ms.']
        if self.claude:
            assert request.get_header('X-api-key') == 'test-key'
            assert all(part['source']['data'].startswith('iVBOR') for part in content if part['type'] == 'image')
            response = {'content': [{'type': 'text', 'text': answer}]}
        else:
            assert request.get_header('Authorization') == 'Bearer test-key'
            assert all(part['image_url']['url'].startswith('data:image/png;base64,iVBOR')
                       for part in content if part['type'] == 'image_url')
            response = {'choices': [{'message': {'content': answer}}]}
        return BytesIO(json.dumps(response).encode())


for provider, endpoint in [('claude', ANTHROPIC_URL), ('compatible', 'http://127.0.0.1/v1/chat/completions')]:
    client = HttpObserver(provider, endpoint, 'test-model', 'test-key')
    client.opener = StubEndpoint(endpoint, provider == 'claude')
    assert parse_alert(client.explain(frames, 'Observe.', 'Compare the scene.')) == 'Apareció un aviso.'
    client.opener = StubEndpoint(endpoint, provider == 'claude', grouped=True)
    client.explain_batch([([frames[0]], 'Error evidence.'), ([frames[1]], 'Recovery evidence.')], 'Observe.')

with patch('neurovision_ai.secrets.choice', return_value='green'), patch.object(local, 'explain') as explain:
    explain.return_value = '{"alert": true, "message": "green"}'
    test_vision(local)
    probe_frames, _, prompt = explain.call_args.args
    assert len(probe_frames) == 1 and probe_frames[0][1][:3] == bytes((37, 220, 54))
    assert prompt.count('green') == 1
    explain.return_value = '{"alert": true, "message": "red"}'
    try:
        test_vision(local)
    except ObserverError as error:
        assert str(error) == 'vision_probe_failed'
    else:
        raise AssertionError('The wrong color must fail the connection test.')
    explain.return_value = '{"alert": true, "message": "Green."}'
    test_vision(local)
    explain.return_value = '{"alert": true, "message": "green or red"}'
    try:
        test_vision(local)
    except ObserverError as error:
        assert str(error) == 'vision_probe_failed'
    else:
        raise AssertionError('An ambiguous color must fail the connection test.')


def expect_error(kind, code, action):
    try:
        action()
    except kind as error:
        assert str(error) == code, error
    else:
        raise AssertionError(f'Expected {kind.__name__}({code})')


assert json_reply('Here is the result: {"alert": true, "message": "Hola"} done') == {'alert': True, 'message': 'Hola'}
assert json_reply(None) is None and json_reply(['not', 'text']) is None

# Unreadable answers are skipped and reported once; a readable one restores the ready state.
garbled = iter(['Sorry, no JSON.', '', None, 'Result: {"alert": true, "message": "Se abrió un diálogo."}'])
model = type('Garbled', (), {'explain': lambda self, images, system, prompt: next(garbled)})()
signals, done, errors = [], Event(), Queue()
pending = PendingFrames()
pending.begin(9)
for milliseconds in (100, 200, 300, 400):
    pending.put(Scene(9, [image(milliseconds)], []))


def record(kind, *values):
    signals.append((kind, *values))
    if kind == 'alert':
        done.set()


with patch('neurovision_ai.visual_tip', return_value=(9, True, 0)), patch('neurovision_ai.emit', record):
    reason(model, 'es', '.fixture', False, pending, done, errors, False)
assert errors.empty()
assert signals == [('retry', 'invalid_reply'), ('state', 'ready'), ('alert', 400, 'Se abrió un diálogo.')], signals

# An unexpected failure must stop the worker visibly instead of leaving the app in the ready state.
broken = type('Broken', (), {'explain': lambda self, *args: (_ for _ in ()).throw(IncompleteRead(b''))})()
done, errors = Event(), Queue()
pending.put(Scene(9, [image(500)], []))
with patch('neurovision_ai.visual_tip', return_value=(9, True, 0)), patch('neurovision_ai.emit', record):
    reason(broken, 'es', '.fixture', False, pending, done, errors, False)
assert done.is_set() and isinstance(errors.get_nowait(), IncompleteRead)

# A busy provider is retried with the same scene; the app sees the retry and then the ready state again.
attempts = iter([TemporaryError('http|503'), '{"alert": true, "message": "Copia terminada."}'])


def flaky_explain(self, images, system, prompt):
    outcome = next(attempts)
    if isinstance(outcome, Exception):
        raise outcome
    return outcome


signals, done, errors = [], Event(), Queue()
pending.put(Scene(9, [image(600)], []))
with patch('neurovision_ai.visual_tip', return_value=(9, True, 0)), patch('neurovision_ai.emit', record), \
        patch.object(neurovision_ai, 'first_retry_s', .01):
    reason(type('Flaky', (), {'explain': flaky_explain})(), 'es', '.fixture', False, pending, done, errors, False)
assert errors.empty()
assert signals == [('retry', 'http|503'), ('state', 'ready'), ('alert', 600, 'Copia terminada.')], signals


class CodexChild:
    """Replays app-server output and records what the observer sends."""
    def __init__(self, lines):
        self.stdin = StringIO()
        self.stdout = iter(json.dumps(line) + '\n' for line in lines)

    def sent(self):
        return [json.loads(line) for line in self.stdin.getvalue().splitlines()]


answer_text = '{"alert": true, "message": "Hola"}'
child = CodexChild([
    {'id': 1, 'result': {}},
    {'id': 2, 'result': {'thread': {'id': 'thread-1'}}},
    {'id': 99, 'method': 'item/commandExecution/requestApproval', 'params': {}},
    {'id': 3, 'result': {'turn': {'id': 'turn-1'}}},
    {'method': 'item/completed', 'params': {'turnId': 'turn-1', 'item': {'type': 'agentMessage', 'text': answer_text}}},
    {'method': 'turn/completed', 'params': {'turn': {'id': 'turn-1', 'status': 'completed'}}},
])
assert CodexObserver.turn(child, 'Observe.', [{'type': 'text', 'text': 'Compare.'}], {'type': 'object'}) == answer_text
sent = child.sent()
assert [message.get('method') for message in sent] == ['initialize', 'initialized', 'thread/start', 'turn/start', None]
assert sent[2]['params']['sandbox'] == 'read-only' and sent[2]['params']['approvalPolicy'] == 'never'
assert sent[3]['params']['outputSchema'] == {'type': 'object'}
assert sent[4] == {'jsonrpc': '2.0', 'id': 99, 'error': {'code': -32601, 'message': 'Observation only.'}}
failed = CodexChild([{'id': 1, 'result': {}}, {'id': 2, 'error': {'code': -32000, 'message': 'usage limit'}}])
expect_error(ObserverError, 'codex_failed', lambda: CodexObserver.turn(failed, 'Observe.', [], {}))
ended = CodexChild([{'id': 1, 'result': {}}])
expect_error(TemporaryError, 'codex_ended', lambda: CodexObserver.turn(ended, 'Observe.', [], {}))

output = type('Output', (), {'buffer': BytesIO()})()
with patch('neurovision_ai.sys.stdout', output):
    emit('alert', 1, 'texto \ud83d roto')
assert output.buffer.getvalue() == b'alert\t1\ttexto ? roto\n'

with patch.object(local, 'request', side_effect=HTTPError('http://127.0.0.1', 503, 'busy', {}, None)):
    expect_error(TemporaryError, 'http|503', lambda: local.explain(frames, 'Observe.', 'Compare the scene.'))
with patch.object(local, 'request', side_effect=TimeoutError()):
    expect_error(TemporaryError, 'connection', lambda: local.explain(frames, 'Observe.', 'Compare the scene.'))

expect_error(ObserverError, 'invalid_endpoint', lambda: HttpObserver('compatible', 'http://localhost:abc/v1', 'm', ''))
expect_error(ObserverError, 'invalid_endpoint', lambda: HttpObserver('compatible', 'http://127.0.0.1:99999/v1', 'm', ''))


class RawEndpoint:
    def __init__(self, body):
        self.body, self.sent = body, None

    def open(self, request, timeout):
        self.sent = json.loads(request.data)
        if isinstance(self.body, Exception):
            raise self.body
        return BytesIO(self.body)


portal = HttpObserver('compatible', 'http://127.0.0.1/v1/chat/completions', 'test-model', '')
portal.opener = RawEndpoint(b'<html>Sign in to the network</html>')
expect_error(TemporaryError, 'invalid_reply', lambda: portal.explain(frames, 'Observe.', 'Compare the scene.'))
portal.opener = RawEndpoint(IncompleteRead(b''))
expect_error(TemporaryError, 'connection', lambda: portal.explain(frames, 'Observe.', 'Compare the scene.'))
claude = HttpObserver('claude', '', 'test-model', 'test-key')
claude.opener = RawEndpoint(json.dumps({'stop_reason': 'refusal', 'content': []}).encode())
assert claude.explain(frames, 'Observe.', 'Compare the scene.') == ''
assert claude.opener.sent['max_tokens'] >= 2048

print('Grouped scenes, individual fallback, ordered alerts, provider failures and visual API payloads passed.')
