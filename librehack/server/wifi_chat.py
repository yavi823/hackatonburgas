#!/usr/bin/env python3
"""Loopback-only web chat backed by the local vLLM API."""

import base64
import binascii
import hashlib
import hmac
import json
import math
import os
import select
import secrets
import socket
import struct
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from collections import OrderedDict, defaultdict, deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from emergency_agent import EmergencyCoordinator
from fridge_metrics import FridgeMetrics

HERE = Path(__file__).resolve().parent
CONFIG_PATH = HERE / "network_config.json"
EXAMPLE_PATH = HERE / "network_config.example.json"
SYSTEM_MESSAGE = (
    "You are a helpful assistant. Give clear, practical answers. "
    "You have no access to a shell, computer, or tools; never claim to run commands."
)
PAGE = r'''<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Local Qwen Chat</title><style>
*{box-sizing:border-box}body{margin:0;background:#10131b;color:#edf0f7;font:16px system-ui,sans-serif}
main{max-width:760px;margin:auto;min-height:100vh;display:flex;flex-direction:column;padding:20px}
h1{font-size:1.35rem;margin:4px 0}.sub{color:#aab2c5;font-size:.9rem;margin-bottom:16px}
#messages{flex:1;min-height:45vh;overflow:auto;padding:12px 0}.msg{white-space:pre-wrap;overflow-wrap:anywhere;padding:12px 14px;margin:10px 0;border-radius:12px;line-height:1.45}
.you{background:#26334b;margin-left:10%}.bot{background:#1b2630;margin-right:10%}.label{color:#9eabc3;font-size:.75rem;margin-bottom:4px}
form{display:flex;gap:8px;position:sticky;bottom:0;background:#10131b;padding:10px 0}textarea{flex:1;min-height:54px;max-height:180px;resize:vertical;padding:12px;border:1px solid #46506a;border-radius:10px;background:#1a2030;color:#fff;font:inherit}
button{border:0;border-radius:10px;padding:0 16px;background:#6c8cff;color:#10131b;font-weight:700;font-size:1rem}button:disabled{opacity:.5}
.row{display:flex;gap:8px;align-items:center;margin:8px 0;color:#aab2c5;font-size:.85rem}.secondary{background:#30394d;color:#edf0f7;padding:8px 12px}
#status{min-height:1.4em;color:#aab2c5;font-size:.85rem}
</style></head><body><main><h1>Local Qwen Chat</h1>
<div class="sub">Your prompts go to the Qwen model running on your PC.</div>
<div class="row"><button id="reset" class="secondary" type="button">New chat</button><span>Conversation stays in memory until the share stops.</span></div>
<div class="row"><a id="demo-link" href="/demo" style="color:#9bb1ff">Open fridge temperature demo</a></div>
<div id="messages" aria-live="polite"></div><div id="status"></div>
<form id="form"><textarea id="prompt" maxlength="2000" placeholder="Write a prompt…" required></textarea><button id="send" type="submit">Send</button></form>
</main><script>
const form=document.querySelector('#form'),promptBox=document.querySelector('#prompt'),messages=document.querySelector('#messages'),status=document.querySelector('#status'),send=document.querySelector('#send');
let shareKey=decodeURIComponent(location.hash.slice(1))||sessionStorage.getItem('qwenShareKey')||'';
if(shareKey){sessionStorage.setItem('qwenShareKey',shareKey);history.replaceState(null,'',location.pathname);}
if(shareKey)document.querySelector('#demo-link').href='/demo#'+encodeURIComponent(shareKey);
let chatId=sessionStorage.getItem('qwenChatId')||'';
function add(role,text){const box=document.createElement('div');box.className='msg '+(role==='You'?'you':'bot');const label=document.createElement('div');label.className='label';label.textContent=role;const body=document.createElement('div');body.textContent=text;box.append(label,body);messages.append(box);messages.scrollTop=messages.scrollHeight;return body;}
async function post(path,data={}){const headers={'Content-Type':'application/json'};if(shareKey)headers['Authorization']='Bearer '+shareKey;const response=await fetch(path,{method:'POST',headers,body:JSON.stringify(data)});const text=await response.text();let result;try{result=JSON.parse(text);}catch{throw new Error(`Request failed (${response.status}): ${text.slice(0,180)}`);}if(!response.ok)throw new Error(result.error||(`HTTP ${response.status}`));return result;}
async function createChat(){const result=await post('/api/chat/new');chatId=result.chat_id;sessionStorage.setItem('qwenChatId',chatId);messages.replaceChildren();status.textContent='New chat ready.';}
form.addEventListener('submit',async e=>{e.preventDefault();const text=promptBox.value.trim();if(!text)return;add('You',text);promptBox.value='';send.disabled=true;status.textContent='Qwen is thinking…';try{if(!chatId)await createChat();const result=await post('/api/chat',{chat_id:chatId,prompt:text});add('Qwen',result.response);status.textContent='';}catch(error){status.textContent=error.message;}finally{send.disabled=false;promptBox.focus();}});
document.querySelector('#reset').addEventListener('click',async()=>{try{await createChat();}catch(error){status.textContent=error.message;}});
</script></body></html>'''

DEMO_PAGE = r'''<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Fridge temperature demo</title><style>
*{box-sizing:border-box}body{margin:0;background:#10131b;color:#edf0f7;font:16px system-ui,sans-serif}
main{max-width:1000px;margin:auto;min-height:100vh;padding:22px}h1{font-size:1.4rem;margin:4px 0 8px}.muted{color:#aab2c5;font-size:.9rem}
.panel{background:#182130;border:1px solid #34435b;border-radius:14px;padding:18px;margin:18px 0}
button{border:0;border-radius:9px;padding:12px 18px;background:#6c8cff;color:#10131b;font-weight:700;font-size:1rem;cursor:pointer}
button:disabled{opacity:.5;cursor:wait}#status{margin-left:12px;color:#cbd5e8}#readout{font-size:1.05rem;margin-top:14px}
canvas{width:100%;height:420px;display:block}.row{display:flex;align-items:center;gap:12px;flex-wrap:wrap}
a{color:#9bb1ff}
</style></head><body><main>
<a href="/">← Local Qwen Chat</a><h1>Fridge temperature demo</h1>
<div class="muted">The simulator starts at 25°C. Press the button to send SET_TEMP 31°C directly to the fridge simulator. The graph shows the higher of the two actual guardian sensor readings and refreshes from Prometheus every second.</div>
<section class="panel"><div class="row"><button id="start">Initiate temperature sequence</button><span id="status">Connecting to local demo…</span></div>
<div id="readout">Latest Prometheus reading: waiting…</div></section>
<section class="panel"><canvas id="chart" aria-label="Maximum guardian sensor temperature from Prometheus"></canvas></section>
</main><script>
const shareKey=decodeURIComponent(location.hash.slice(1))||sessionStorage.getItem('qwenShareKey')||'';
if(shareKey){sessionStorage.setItem('qwenShareKey',shareKey);history.replaceState(null,'',location.pathname);}
const startButton=document.querySelector('#start'),statusBox=document.querySelector('#status'),readout=document.querySelector('#readout'),canvas=document.querySelector('#chart'),ctx=canvas.getContext('2d');
let lastData=null,refreshPending=false;
async function api(path,options={}){const headers={...(options.headers||{})};if(shareKey)headers.Authorization='Bearer '+shareKey;if(options.body)headers['Content-Type']='application/json';const response=await fetch(path,{...options,headers});const data=await response.json().catch(()=>({error:'Invalid server response'}));if(!response.ok)throw new Error(data.error||`HTTP ${response.status}`);return data;}
function render(points){lastData=points;const rect=canvas.getBoundingClientRect(),dpr=window.devicePixelRatio||1;canvas.width=Math.max(1,Math.round(rect.width*dpr));canvas.height=Math.max(1,Math.round(rect.height*dpr));ctx.setTransform(dpr,0,0,dpr,0,0);const w=rect.width,h=rect.height;ctx.clearRect(0,0,w,h);const pad={l:52,r:18,t:20,b:34},pw=w-pad.l-pad.r,ph=h-pad.t-pad.b;ctx.font='12px system-ui';ctx.fillStyle='#b8c4d6';ctx.strokeStyle='#46556b';ctx.lineWidth=1;
if(!points.length){ctx.fillText('Waiting for Prometheus samples…',pad.l+12,pad.t+24);return;}
const now=Date.now()/1000,xmin=now-180,xmax=now;const vals=points.map(p=>p.value),low=Math.min(24,Math.floor(Math.min(...vals)-1)),high=Math.max(32,Math.ceil(Math.max(...vals)+1));
const x=t=>pad.l+(t-xmin)/(xmax-xmin)*pw,y=v=>pad.t+(high-v)/(high-low)*ph;
for(let v=Math.ceil(low);v<=high;v++){const yy=y(v);ctx.beginPath();ctx.moveTo(pad.l,yy);ctx.lineTo(w-pad.r,yy);ctx.stroke();ctx.fillText(`${v}°C`,8,yy+4);}
const thresholdY=y(30);ctx.save();ctx.setLineDash([6,5]);ctx.strokeStyle='#f0aa58';ctx.lineWidth=1.5;ctx.beginPath();ctx.moveTo(pad.l,thresholdY);ctx.lineTo(w-pad.r,thresholdY);ctx.stroke();ctx.restore();ctx.fillStyle='#f0aa58';ctx.fillText('30°C threshold',w-pad.r-92,thresholdY-6);
for(let minute=3;minute>=0;minute--){const xx=x(now-minute*60);ctx.fillStyle='#9eabc0';ctx.fillText(minute===0?'now':`-${minute}m`,xx-12,h-19);}
ctx.fillStyle='#9eabc0';ctx.fillText('Last 3 minutes · Prometheus · 1 s refresh',pad.l,h-8);
ctx.beginPath();ctx.strokeStyle='#55b9ff';ctx.lineWidth=3;let begun=false;for(const p of points){if(p.time<xmin)continue;const xx=x(p.time),yy=y(p.value);if(!begun){ctx.moveTo(xx,yy);begun=true;}else ctx.lineTo(xx,yy);}if(begun)ctx.stroke();
if(points.length){const p=points[points.length-1];ctx.fillStyle='#55b9ff';ctx.beginPath();ctx.arc(x(p.time),y(p.value),4,0,Math.PI*2);ctx.fill();}
}
function updateLabels(d){const states={idle:'Ready — fridge starts at 25°C.',starting:'Sending SET_TEMP 31°C…',verifying:'SET_TEMP sent; waiting for 31°C telemetry…',complete:'Sequence complete: simulated fridge reports 31°C.',failed:`Sequence stopped: ${d.demo.error||'unknown error'}`};statusBox.textContent=states[d.demo.state]||d.demo.state;if(d.demo.state==='starting'||d.demo.state==='verifying')startButton.disabled=true;else startButton.disabled=false;const value=d.points.length?`${d.points[d.points.length-1].value.toFixed(2)}°C`:'no Prometheus sample yet';readout.textContent=`Latest guardian temperature (higher sensor): ${value} · simulated fridge target ${d.demo.target_temperature_c.toFixed(1)}°C`;}
async function refresh(){if(refreshPending)return;refreshPending=true;try{const data=await api('/api/demo/data');updateLabels(data);render(data.points);if(data.prometheus_error&&!data.points.length)statusBox.textContent+=' Prometheus: '+data.prometheus_error;}catch(error){statusBox.textContent=error.message;}finally{refreshPending=false;}}
startButton.addEventListener('click',async()=>{startButton.disabled=true;statusBox.textContent='Starting sequence…';try{await api('/api/demo/start',{method:'POST',body:'{}'});await refresh();}catch(error){statusBox.textContent=error.message;startButton.disabled=false;}});
window.addEventListener('resize',()=>render(lastData||[]));refresh();setInterval(refresh,1000);
</script></body></html>'''


class DeviceWebSocket:
    """Small bounded RFC 6455 text-frame peer for the authenticated ESP32 stream."""

    def __init__(self, connection):
        self.connection = connection
        self.connection.settimeout(None)
        self.send_lock = threading.Lock()
        self.buffer = bytearray()
        self.closed = False

    def send_frame(self, opcode, payload=b""):
        if isinstance(payload, str):
            payload = payload.encode("utf-8")
        length = len(payload)
        if length > 16_384:
            raise OSError("WebSocket message exceeds limit")
        head = bytearray([0x80 | opcode])
        if length < 126:
            head.append(length)
        elif length <= 0xFFFF:
            head.append(126)
            head.extend(struct.pack("!H", length))
        else:
            head.append(127)
            head.extend(struct.pack("!Q", length))
        with self.send_lock:
            self.connection.sendall(head + payload)

    def send_json(self, payload):
        self.send_frame(0x1, json.dumps(payload, ensure_ascii=False, separators=(",", ":")))

    def close(self):
        self.closed = True
        try:
            self.connection.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        try:
            self.connection.close()
        except OSError:
            pass

    def _parse_one(self):
        if len(self.buffer) < 2:
            return None
        first, second = self.buffer[0], self.buffer[1]
        if first & 0x70 or not (first & 0x80):
            self.send_frame(0x8, struct.pack("!H", 1002))
            self.closed = True
            return None
        opcode = first & 0x0F
        masked = bool(second & 0x80)
        length = second & 0x7F
        offset = 2
        if length == 126:
            if len(self.buffer) < 4:
                return None
            length = struct.unpack("!H", self.buffer[2:4])[0]
            offset = 4
        elif length == 127:
            if len(self.buffer) < 10:
                return None
            length = struct.unpack("!Q", self.buffer[2:10])[0]
            offset = 10
        if not masked or length > 16_384 or (opcode >= 0x8 and length > 125):
            self.send_frame(0x8, struct.pack("!H", 1002 if not masked else 1009))
            self.closed = True
            return None
        if len(self.buffer) < offset + 4 + length:
            return None
        mask = self.buffer[offset:offset + 4]
        start = offset + 4
        payload = bytearray(self.buffer[start:start + length])
        del self.buffer[:start + length]
        for index in range(length):
            payload[index] ^= mask[index & 3]
        if opcode == 0x8:
            self.send_frame(0x8, payload[:125])
            self.closed = True
            return None
        if opcode == 0x9:
            self.send_frame(0xA, payload)
            return None
        if opcode == 0xA:
            return None
        if opcode != 0x1:
            self.send_frame(0x8, struct.pack("!H", 1003))
            self.closed = True
            return None
        try:
            return payload.decode("utf-8")
        except UnicodeDecodeError:
            self.send_frame(0x8, struct.pack("!H", 1007))
            self.closed = True
            return None

    def receive(self, timeout=1.0):
        message = self._parse_one()
        if message is not None or self.closed:
            return message
        readable, _, _ = select.select([self.connection], [], [], timeout)
        if not readable:
            return None
        chunk = self.connection.recv(4096)
        if not chunk:
            self.closed = True
            return None
        self.buffer.extend(chunk)
        if len(self.buffer) > 16_400:
            self.send_frame(0x8, struct.pack("!H", 1009))
            self.closed = True
            return None
        return self._parse_one()


def load_config():
    if not CONFIG_PATH.exists():
        config = json.loads(EXAMPLE_PATH.read_text(encoding="utf-8"))
    else:
        config = json.loads(CONFIG_PATH.read_text(encoding="utf-8"))
    config.setdefault("host", "127.0.0.1")
    config.setdefault("port", 8765)
    config.setdefault("api_base", "http://127.0.0.1:8000/v1")
    config.setdefault("model", "Qwen3-8B-NVFP4")
    config.setdefault("max_prompt_chars", 2000)
    config.setdefault("requests_per_minute", 6)
    emergency_config = config.setdefault("emergency", {})
    emergency_config.setdefault("enabled", True)
    email_report = emergency_config.setdefault("email_report", {})
    for key, value in {
        "enabled": False,
        "to_email": "",
        "from_email": "",
        "smtp_host": "smtp.gmail.com",
        "smtp_port": 587,
        "smtp_username": "",
        "smtp_password": "",
    }.items():
        email_report.setdefault(key, value)
    return config


def wait_for_model(config):
    url = config["api_base"].rstrip("/") + "/models"
    deadline = time.monotonic() + 600
    print("Waiting for the local model", end="", flush=True)
    while time.monotonic() < deadline:
        try:
            with urllib.request.urlopen(url, timeout=3):
                print(" ready.")
                return
        except (urllib.error.URLError, TimeoutError, OSError):
            # During vLLM startup/restart the HTTP socket may accept and then
            # close without sending a response (http.client.RemoteDisconnected).
            # Treat that exactly like a not-ready response and keep polling.
            print(".", end="", flush=True)
            time.sleep(3)
    raise SystemExit("\nTimed out waiting for vLLM. Check Docker with: docker compose logs -f vllm")


def main():
    config = load_config()
    wait_for_model(config)
    emergency_config = config.get("emergency", {})
    emergency = None
    metrics = FridgeMetrics() if emergency_config.get("enabled", False) else None
    if emergency_config.get("enabled", False):
        guardian_key = emergency_config.get("guardian_key", "")
        fridge_key = emergency_config.get("fridge_key", "")
        if not guardian_key:
            raise SystemExit("Emergency mode is enabled by default. Set guardian_key in network_config.json and copy the same value to TempTriggerQwen/config.h")
        if fridge_key and hmac.compare_digest(guardian_key, fridge_key):
            raise SystemExit("If configured, fridge_key must be different from guardian_key")
        if emergency_config.get("dispatch_enabled", False) and emergency_config.get("command_profile") != "ledcontroller_sim_v1":
            raise SystemExit("Automatic tasks are restricted to the checked-in LedController simulator profile")
        emergency = EmergencyCoordinator(emergency_config, config["api_base"], config["model"], metrics=metrics)
    histories = OrderedDict()
    requests_by_ip = defaultdict(deque)
    emergency_requests = defaultdict(deque)
    # Keep one vLLM sequence available for the serialized emergency planner.
    model_slots = threading.BoundedSemaphore(1 if emergency else 2)

    class Handler(BaseHTTPRequestHandler):
        server_version = "QwenLanChat/1.0"
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt, *args):
            # Prometheus scrapes every few seconds; hiding them keeps the live
            # emergency decision transcript visible during demonstrations.
            request_line = fmt % args
            if request_line.startswith('"GET /metrics '):
                return
            # Avoid logging prompt or response contents.
            print(f"[HTTP] {self.client_address[0]} {request_line}", flush=True)

        def send_json(self, status, payload):
            data = json.dumps(payload, ensure_ascii=False).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.end_headers()
            self.wfile.write(data)

        def share_authorized(self):
            share_key = getattr(self.server, "share_key", None)
            if not share_key:
                return True
            provided = self.headers.get("Authorization", "")
            if provided.startswith("Bearer ") and hmac.compare_digest(provided[7:], share_key):
                return True
            self.send_json(401, {"error": "Open the full private share link from the server terminal first."})
            return False

        def do_GET(self):
            if self.path == "/metrics":
                if metrics is None:
                    self.send_error(503, "Emergency metrics are disabled")
                    return
                metrics_token = os.environ.get("QWEN_METRICS_TOKEN", "")
                if metrics_token:
                    provided = self.headers.get("Authorization", "")
                    if not provided.startswith("Bearer ") or not hmac.compare_digest(provided[7:], metrics_token):
                        self.send_json(401, {"error": "Invalid metrics credential"})
                        return
                elif self.client_address[0] not in {"127.0.0.1", "::1"}:
                    self.send_json(403, {"error": "Metrics are local-only"})
                    return
                body, content_type = metrics.render()
                self.send_response(200)
                self.send_header("Content-Type", content_type)
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Cache-Control", "no-store")
                self.send_header("X-Content-Type-Options", "nosniff")
                self.end_headers()
                self.wfile.write(body)
                return
            if self.path == "/api/demo/data":
                if not self.share_authorized():
                    return
                if emergency is None:
                    self.send_json(503, {"error": "Emergency simulator is disabled"})
                    return
                points = []
                metrics_error = None
                try:
                    end = time.time()
                    query = urllib.parse.urlencode({
                        "query": "max(guardian_sensor_temperature_c)",
                        "start": max(0, end - 180), "end": end, "step": "1",
                    })
                    headers = {"Accept": "application/json"}
                    metrics_token = os.environ.get("QWEN_METRICS_TOKEN", "")
                    if metrics_token:
                        headers["Authorization"] = "Bearer " + metrics_token
                    request = urllib.request.Request(
                        f"{os.environ.get('QWEN_PROMETHEUS_URL', 'http://127.0.0.1:9090').rstrip('/')}/api/v1/query_range?{query}",
                        headers=headers,
                    )
                    with urllib.request.urlopen(request, timeout=2.5) as response:
                        payload = json.loads(response.read(1_000_000))
                    if payload.get("status") == "success":
                        for series in payload.get("data", {}).get("result", []):
                            for stamp, value in series.get("values", []):
                                value = float(value)
                                if math.isfinite(value):
                                    points.append({"time": float(stamp), "value": value})
                        points.sort(key=lambda point: point["time"])
                        points = points[-240:]
                    else:
                        metrics_error = "Prometheus query did not succeed"
                except (OSError, ValueError, KeyError, TypeError, json.JSONDecodeError) as error:
                    metrics_error = str(error)[:160]
                self.send_json(200, {"demo": emergency.demo_status(), "points": points,
                                     "prometheus_error": metrics_error})
                return
            if self.path == "/api/emergency/stream":
                self.handle_emergency_stream()
                return
            if self.path not in {"/", "/index.html", "/demo"}:
                self.send_error(404)
                return
            data = (DEMO_PAGE if self.path == "/demo" else PAGE).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.send_header("X-Frame-Options", "DENY")
            self.send_header("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'")
            self.send_header("Referrer-Policy", "no-referrer")
            self.end_headers()
            self.wfile.write(data)

        def handle_emergency_stream(self):
            if emergency is None:
                self.send_json(503, {"error": "Emergency API is disabled"})
                return
            provided = self.headers.get("Authorization", "")
            guardian_key = emergency_config.get("guardian_key", "")
            if not guardian_key or not provided.startswith("Bearer ") or not hmac.compare_digest(provided[7:], guardian_key):
                self.send_json(401, {"error": "Invalid device credential"})
                return
            if self.headers.get("Origin"):
                self.send_json(403, {"error": "Browser-originated stream connections are not allowed"})
                return
            if self.headers.get("Upgrade", "").lower() != "websocket" or "upgrade" not in self.headers.get("Connection", "").lower():
                self.send_json(400, {"error": "WebSocket upgrade required"})
                return
            key = self.headers.get("Sec-WebSocket-Key", "")
            try:
                decoded_key = base64.b64decode(key, validate=True)
            except (ValueError, binascii.Error):
                decoded_key = b""
            if len(decoded_key) != 16 or self.headers.get("Sec-WebSocket-Version") != "13":
                self.send_json(400, {"error": "Invalid WebSocket handshake"})
                return

            accept = base64.b64encode(hashlib.sha1(
                (key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode("ascii")
            ).digest()).decode("ascii")
            self.send_response(101, "Switching Protocols")
            self.send_header("Upgrade", "websocket")
            self.send_header("Connection", "Upgrade")
            self.send_header("Sec-WebSocket-Accept", accept)
            self.end_headers()
            self.wfile.flush()
            self.close_connection = True

            peer = DeviceWebSocket(self.connection)
            stream_messages = deque()
            try:
                emergency.attach_device_stream(peer)
                print(f"{self.client_address[0]} - emergency WebSocket connected")
                while not peer.closed:
                    raw = peer.receive(timeout=1.0)
                    if raw is None:
                        continue
                    if len(raw) > 16_384:
                        peer.send_json({"type": "error", "error": "Message too large"})
                        continue
                    try:
                        message = json.loads(raw)
                        if not isinstance(message, dict):
                            raise ValueError("WebSocket message must be a JSON object")
                        now = time.monotonic()
                        while stream_messages and now - stream_messages[0] > 60:
                            stream_messages.popleft()
                        if len(stream_messages) >= 60:
                            peer.send_json({"type": "error", "error": "Emergency stream rate limit reached"})
                            continue
                        stream_messages.append(now)
                        kind = message.get("type")
                        if kind == "telemetry":
                            data = message.get("data")
                            if not isinstance(data, dict):
                                raise ValueError("telemetry data must be a JSON object")
                            result = emergency.combined_telemetry(data)
                            peer.send_json({"type": "telemetry_ack", **result})
                        elif kind == "fridge_telemetry":
                            data = message.get("data")
                            if not isinstance(data, dict):
                                raise ValueError("fridge telemetry data must be a JSON object")
                            result = emergency.fridge_only_telemetry(data)
                            peer.send_json({"type": "telemetry_ack", **result})
                        elif kind == "ack":
                            result = emergency.acknowledge_task(message)
                            peer.send_json({"type": "ack_ack", **result})
                        else:
                            raise ValueError("unknown emergency stream message type")
                    except (ValueError, KeyError, TypeError, UnicodeError, json.JSONDecodeError) as error:
                        peer.send_json({"type": "error", "error": str(error)[:200]})
            except (OSError, ConnectionError):
                pass
            finally:
                emergency.detach_device_stream(peer)
                print(f"{self.client_address[0]} - emergency WebSocket disconnected")

        def client_allowed(self):
            ip = self.client_address[0]
            now = time.monotonic()
            times = requests_by_ip[ip]
            while times and now - times[0] > 60:
                times.popleft()
            if len(times) >= int(config["requests_per_minute"]):
                return False
            times.append(now)
            return True

        def emergency_authorized(self, role):
            if emergency is None:
                self.send_json(503, {"error": "Emergency API is disabled"})
                return False
            expected = emergency_config.get(role + "_key", "")
            provided = self.headers.get("Authorization", "")
            if not expected or not provided.startswith("Bearer ") or not hmac.compare_digest(provided[7:], expected):
                self.send_json(401, {"error": "Invalid device credential"})
                return False
            return True

        def read_json_body(self, limit=16_384):
            length = int(self.headers.get("Content-Length", "0"))
            if length < 0 or length > limit:
                raise OverflowError("Request is too large")
            body = json.loads(self.rfile.read(length) or b"{}")
            if not isinstance(body, dict):
                raise ValueError("JSON body must be an object")
            return body

        def emergency_client_allowed(self, role):
            key = (self.client_address[0], role)
            now = time.monotonic()
            times = emergency_requests[key]
            while times and now - times[0] > 60:
                times.popleft()
            if len(times) >= 60:
                self.send_json(429, {"error": "Emergency API rate limit reached"})
                return False
            times.append(now)
            return True

        def do_POST(self):
            if self.path == "/api/demo/start":
                if not self.share_authorized():
                    return
                if emergency is None:
                    self.send_json(503, {"error": "Emergency simulator is disabled"})
                    return
                if not self.client_allowed():
                    self.send_json(429, {"error": "Request rate limit reached"})
                    return
                try:
                    self.read_json_body(limit=1024)
                    result = emergency.start_demo_sequence()
                    self.send_json(202, result)
                except RuntimeError as error:
                    self.send_json(409, {"error": str(error)})
                except (OverflowError, ValueError, json.JSONDecodeError) as error:
                    self.send_json(400, {"error": str(error)[:200]})
                return
            emergency_routes = {
                "/api/emergency/guardian": ("guardian", "guardian_report"),
                "/api/emergency/telemetry": ("guardian", "combined_telemetry"),
                "/api/emergency/fridge-events": ("fridge", "fridge_report"),
                "/api/emergency/next": ("guardian", "next_task"),
                "/api/emergency/ack": ("guardian", "acknowledge_task"),
                "/api/emergency/status": ("guardian", "status"),
            }
            if self.path in emergency_routes:
                role, method = emergency_routes[self.path]
                if not self.emergency_authorized(role):
                    return
                if not self.emergency_client_allowed(role):
                    return
                try:
                    body = self.read_json_body()
                    if method == "status":
                        result = getattr(emergency, method)()
                    else:
                        result = getattr(emergency, method)(body)
                    self.send_json(200, result)
                except OverflowError as error:
                    self.send_json(413, {"error": str(error)})
                except (ValueError, KeyError, TypeError, UnicodeError, json.JSONDecodeError) as error:
                    self.send_json(400, {"error": str(error)[:240]})
                return
            if self.path not in {"/api/chat", "/api/chat/new", "/api/reset"}:
                self.send_json(404, {"error": "Not found"})
                return
            if not self.share_authorized():
                return
            if not self.client_allowed():
                self.send_json(429, {"error": "Rate limit reached; try again in a minute"})
                return
            try:
                length = int(self.headers.get("Content-Length", "0"))
                if length < 0 or length > 16_384:
                    self.send_json(413, {"error": "Request is too large"})
                    return
                body = json.loads(self.rfile.read(length) or b"{}")
            except (ValueError, json.JSONDecodeError):
                self.send_json(400, {"error": "Invalid JSON request"})
                return

            if self.path == "/api/chat/new":
                while len(histories) >= 8:
                    histories.popitem(last=False)
                chat_id = secrets.token_urlsafe(12)
                histories[chat_id] = []
                self.send_json(200, {"chat_id": chat_id})
                return

            chat_id = body.get("chat_id", "")
            if not isinstance(chat_id, str) or chat_id not in histories:
                self.send_json(404, {"error": "Chat not found. Create a new chat first."})
                return
            histories.move_to_end(chat_id)
            if self.path == "/api/reset":
                histories[chat_id].clear()
                self.send_json(200, {"ok": True})
                return

            prompt = body.get("prompt", "")
            if not isinstance(prompt, str) or not prompt.strip():
                self.send_json(400, {"error": "Prompt must be a non-empty string"})
                return
            prompt = prompt.strip()
            if len(prompt) > int(config["max_prompt_chars"]):
                self.send_json(413, {"error": f"Prompt limit is {config['max_prompt_chars']} characters"})
                return
            if not model_slots.acquire(blocking=False):
                self.send_json(429, {"error": "The model is busy; retry shortly"})
                return

            try:
                ip = self.client_address[0]
                max_tokens = int(body.get("max_tokens", 512))
                max_tokens = max(32, min(512, max_tokens))
                messages = [{"role": "system", "content": SYSTEM_MESSAGE}]
                messages.extend(histories[chat_id][-8:])
                messages.append({"role": "user", "content": prompt})
                payload = {
                    "model": config["model"],
                    "messages": messages,
                    "temperature": 0.7,
                    "max_tokens": max_tokens,
                    "chat_template_kwargs": {"enable_thinking": False},
                }
                request = urllib.request.Request(
                    config["api_base"].rstrip("/") + "/chat/completions",
                    data=json.dumps(payload).encode("utf-8"),
                    headers={"Content-Type": "application/json"},
                    method="POST",
                )
                with urllib.request.urlopen(request, timeout=180) as response:
                    result = json.loads(response.read())
                answer = result["choices"][0]["message"].get("content") or ""
                histories[chat_id].extend([
                    {"role": "user", "content": prompt},
                    {"role": "assistant", "content": answer},
                ])
                del histories[chat_id][:-8]
                self.send_json(200, {"response": answer})
            except (urllib.error.URLError, TimeoutError, json.JSONDecodeError, KeyError, IndexError, TypeError, ValueError) as error:
                print(f"Model request failed for {ip}: {error}")
                self.send_json(502, {"error": "The local model could not answer. Check vLLM and retry."})
            finally:
                model_slots.release()

    server = ThreadingHTTPServer((config["host"], int(config["port"])), Handler)
    server.daemon_threads = True
    server.share_key = os.environ.get("QWEN_SHARE_KEY")
    print("Local Qwen chat server is running.")
    if emergency:
        emergency.start()
        mode = "task dispatch to LedController simulator" if emergency.dispatch_enabled else "proposal-only"
        print("Emergency planner is enabled (%s; guardian threshold %.1f C; telemetry target %s s)." % (
            mode, emergency.threshold, emergency_config.get("telemetry_period_seconds", 10)))
    print(f"Local address: http://127.0.0.1:{config['port']}/")
    print("Keep this terminal open. Ctrl+C stops the server.")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nStopping Wi-Fi chat server.")
    finally:
        if emergency:
            emergency.stop()
        server.server_close()


if __name__ == "__main__":
    main()
