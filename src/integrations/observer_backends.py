"""Send ordered frames in memory to a read-only visual observer."""

import base64
import json
import os
from pathlib import Path
import shutil
import subprocess
from threading import Timer
from http.client import HTTPException
from urllib.error import HTTPError, URLError
from urllib.parse import urlsplit
from urllib.request import HTTPRedirectHandler, ProxyHandler, Request, build_opener

from neurovision_mcp import png_image


ALERT_SCHEMA = {
    'type': 'object', 'properties': {'alert': {'type': 'boolean'}, 'message': {'type': 'string'}},
    'required': ['alert', 'message'], 'additionalProperties': False,
}
BATCH_SCHEMA = {
    'type': 'object',
    'properties': {'results': {'type': 'array', 'items': {
        'type': 'object',
        'properties': {**ALERT_SCHEMA['properties'], 'scene': {'type': 'integer'}},
        'required': ['scene', 'alert', 'message'], 'additionalProperties': False,
    }}},
    'required': ['results'], 'additionalProperties': False,
}
ANTHROPIC_URL = 'https://api.anthropic.com/v1/messages'
claude_max_tokens = 2048
request_timeout = 60


class ObserverError(RuntimeError):
    pass


class TemporaryError(ObserverError):
    pass


class NoRedirect(HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None


def image_parts(images, image_block):
    content = []
    labels = {'detail_before': 'Same detail before the change', 'detail_after': 'Same detail after the change',
              'overview': 'Full-screen context after the change'}
    for frame, rgb in images:
        label = labels.get(frame.get('view'), 'Frame')
        content.append({'type': 'text', 'text': f'{label} at {frame["time_ms"]} ms.'})
        content.append(image_block(base64.b64encode(png_image(frame, rgb)).decode('ascii')))
    return content


def batch_parts(scenes, image_block):
    content = []
    seen = {}
    for number, (images, prompt) in enumerate(scenes, 1):
        content.append({'type': 'text', 'text': f'BEGIN SCENE {number}\n{prompt}'})
        if len(images) > 2:
            images = images[-2:] if images[-1][0].get('view') == 'detail_after' else [images[0], images[-1]]
        for label, (frame, rgb) in zip(('Before', 'After') if len(images) > 1 else ('View',), images):
            key = (frame['width'], frame['height'], bytes(rgb))
            reference = seen.get(key)
            caption = f'{label} at {frame["time_ms"]} ms'
            if reference is not None:
                content.append({'type': 'text', 'text': f'{caption}. Use previously shown image {reference}.'})
            else:
                index = len(seen) + 1
                seen[key] = index
                content.append({'type': 'text', 'text': f'{caption} (image {index}).'})
                content.append(image_block(base64.b64encode(png_image(frame, rgb)).decode('ascii')))
        content.append({'type': 'text', 'text': f'END SCENE {number}'})
    return content


def image_url(encoded):
    return 'data:image/png;base64,' + encoded


def chat_image(encoded):
    return {'type': 'image_url', 'image_url': {'url': image_url(encoded)}}


def claude_image(encoded):
    return {'type': 'image', 'source': {'type': 'base64', 'media_type': 'image/png', 'data': encoded}}


class HttpObserver:
    def __init__(self, provider, endpoint, model, key):
        self.claude = provider == 'claude'
        self.model = model.strip()
        self.key = key.strip() or (os.getenv('ANTHROPIC_API_KEY', '') if self.claude else '')
        self.endpoint = ANTHROPIC_URL if self.claude else endpoint.strip()
        try:
            url = urlsplit(self.endpoint)
            local = url.hostname in ('localhost', '127.0.0.1', '::1')
            url.port  # A malformed or out-of-range port is a configuration error, not a network failure.
            if (not url.hostname or url.username or url.password or url.query or url.fragment
                    or not (url.scheme == 'https' or (local and url.scheme == 'http'))):
                raise ValueError
        except ValueError:
            raise ObserverError('invalid_endpoint') from None
        self.opener = build_opener(ProxyHandler({}), NoRedirect()) if local else build_opener(NoRedirect())
        if not self.model:
            raise ObserverError('missing_model')
        if self.claude and not self.key:
            raise ObserverError('missing_key')
        if self.key and (not self.key.isascii() or not self.key.isprintable()):
            raise ObserverError('invalid_key')

    def explain(self, images, system, prompt):
        content = [{'type': 'text', 'text': prompt}]
        content.extend(image_parts(images, claude_image if self.claude else chat_image))
        return self.complete(content, system, 1)

    def explain_batch(self, scenes, system):
        return self.complete(batch_parts(scenes, claude_image if self.claude else chat_image), system, len(scenes))

    def complete(self, content, system, count):
        headers = {'Content-Type': 'application/json'}
        body = {'model': self.model, 'messages': [{'role': 'user', 'content': content}]}
        if self.claude:
            headers.update({'x-api-key': self.key, 'anthropic-version': '2023-06-01'})
            # Current Claude models reason before answering and those tokens count against max_tokens.
            body.update(system=system, max_tokens=claude_max_tokens + 1024 * count)
        else:
            if self.key:
                headers['Authorization'] = 'Bearer ' + self.key
            body['messages'].insert(0, {'role': 'system', 'content': system})
        try:
            with self.opener.open(Request(self.endpoint, json.dumps(body).encode('utf-8'), headers),
                                  timeout=request_timeout) as reply:
                result = json.loads(reply.read(1024 * 1024))
        except HTTPError as error:
            code = str(error.code)
            error.close()
            if error.code in (408, 429) or 500 <= error.code < 600:
                raise TemporaryError('http|' + code) from None
            raise ObserverError('http|' + code) from None
        except (URLError, TimeoutError, ConnectionError, HTTPException):
            raise TemporaryError('connection') from None
        except (ValueError, RecursionError):
            # A proxy or captive portal can answer 200 with a page instead of JSON.
            raise TemporaryError('invalid_reply') from None
        try:
            if self.claude:
                if result.get('stop_reason') == 'refusal':
                    return ''
                return ''.join(block['text'] for block in result['content'] if block['type'] == 'text')
            return result['choices'][0]['message']['content']
        except (KeyError, TypeError, IndexError, AttributeError):
            raise ObserverError('invalid_reply') from None


class CodexObserver:
    def __init__(self, working_dir):
        candidates = (os.environ.get('CODEX_APP_RUNTIME_CLI_PATH'), shutil.which('codex.exe'))
        self.binary = next((p for p in candidates if p and Path(p).is_file()), None)
        if not self.binary and os.getenv('LOCALAPPDATA'):
            versions = Path(os.environ['LOCALAPPDATA']) / 'OpenAI' / 'Codex' / 'bin'
            candidate = max(versions.glob('*/codex.exe'), key=lambda path: path.stat().st_mtime, default=None)
            self.binary = str(candidate) if candidate else None
        if not self.binary:
            raise ObserverError('missing_codex')
        self.working_dir = working_dir

    def explain(self, images, system, prompt):
        content = [{'type': 'text', 'text': prompt}]
        content.extend(image_parts(images, self.image))
        return self.complete(system, content, ALERT_SCHEMA)

    def explain_batch(self, scenes, system):
        return self.complete(system, batch_parts(scenes, self.image), BATCH_SCHEMA)

    @staticmethod
    def image(encoded):
        return {'type': 'image', 'url': image_url(encoded)}

    def complete(self, system, content, schema):
        command = [self.binary, 'app-server', '--stdio', '-c', 'mcp_servers={}', '-c', 'web_search="disabled"']
        for feature in ('shell_tool', 'shell_snapshot', 'view_image', 'hooks', 'apps', 'plugins',
                        'browser_use', 'browser_use_external', 'in_app_browser', 'image_generation', 'memories', 'goals'):
            command.extend(('--disable', feature))
        with subprocess.Popen(command, cwd=self.working_dir, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.DEVNULL, encoding='utf-8', creationflags=subprocess.CREATE_NO_WINDOW) as child:
            timer = Timer(45, child.kill)
            timer.start()
            try:
                return self.turn(child, system, content, schema)
            finally:
                timer.cancel()
                child.kill()

    @staticmethod
    def turn(child, system, content, schema):
        def send(method, params=None, request_id=None):
            msg = {'jsonrpc': '2.0', 'method': method}
            if params is not None:
                msg['params'] = params
            if request_id is not None:
                msg['id'] = request_id
            child.stdin.write(json.dumps(msg) + '\n')
            child.stdin.flush()

        def messages():
            for line in child.stdout:
                event = json.loads(line)
                if 'id' in event and 'method' in event:
                    denial = {'jsonrpc': '2.0', 'id': event['id'],
                              'error': {'code': -32601, 'message': 'Observation only.'}}
                    child.stdin.write(json.dumps(denial) + '\n')
                    child.stdin.flush()
                    continue
                yield event
            raise TemporaryError('codex_ended')

        stream = messages()

        def request(method, params, request_id):
            send(method, params, request_id)
            for msg in stream:
                if msg.get('id') == request_id:
                    if 'error' in msg:
                        raise ObserverError('codex_failed')
                    return msg['result']

        request('initialize', {'clientInfo': {'name': 'neurovision', 'version': '1'}}, 1)
        send('initialized')
        thread = request('thread/start', {'ephemeral': True, 'sandbox': 'read-only',
                         'approvalPolicy': 'never', 'baseInstructions': system}, 2)['thread']['id']
        turn = request('turn/start', {'threadId': thread, 'input': content, 'outputSchema': schema}, 3)
        turn_id = turn['turn']['id']
        final = None
        for msg in stream:
            params = msg.get('params', {})
            if msg.get('method') == 'item/completed' and params.get('turnId') == turn_id:
                item = params['item']
                if item['type'] == 'agentMessage':
                    final = item.get('text')
            if msg.get('method') == 'turn/completed' and params['turn']['id'] == turn_id:
                if params['turn']['status'] != 'completed':
                    raise ObserverError('codex_failed')
                return final
