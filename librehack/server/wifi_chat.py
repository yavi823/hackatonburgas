#!/usr/bin/env python3
"""Loopback-only web chat backed by the local vLLM API."""

import hmac
import json
import os
import secrets
import threading
import time
import urllib.error
import urllib.request
from collections import OrderedDict, defaultdict, deque
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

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
<div id="messages" aria-live="polite"></div><div id="status"></div>
<form id="form"><textarea id="prompt" maxlength="2000" placeholder="Write a prompt…" required></textarea><button id="send" type="submit">Send</button></form>
</main><script>
const form=document.querySelector('#form'),promptBox=document.querySelector('#prompt'),messages=document.querySelector('#messages'),status=document.querySelector('#status'),send=document.querySelector('#send');
let shareKey=decodeURIComponent(location.hash.slice(1))||sessionStorage.getItem('qwenShareKey')||'';
if(shareKey){sessionStorage.setItem('qwenShareKey',shareKey);history.replaceState(null,'',location.pathname);}
let chatId=sessionStorage.getItem('qwenChatId')||'';
function add(role,text){const box=document.createElement('div');box.className='msg '+(role==='You'?'you':'bot');const label=document.createElement('div');label.className='label';label.textContent=role;const body=document.createElement('div');body.textContent=text;box.append(label,body);messages.append(box);messages.scrollTop=messages.scrollHeight;return body;}
async function post(path,data={}){const headers={'Content-Type':'application/json'};if(shareKey)headers['Authorization']='Bearer '+shareKey;const response=await fetch(path,{method:'POST',headers,body:JSON.stringify(data)});const text=await response.text();let result;try{result=JSON.parse(text);}catch{throw new Error(`Request failed (${response.status}): ${text.slice(0,180)}`);}if(!response.ok)throw new Error(result.error||(`HTTP ${response.status}`));return result;}
async function createChat(){const result=await post('/api/chat/new');chatId=result.chat_id;sessionStorage.setItem('qwenChatId',chatId);messages.replaceChildren();status.textContent='New chat ready.';}
form.addEventListener('submit',async e=>{e.preventDefault();const text=promptBox.value.trim();if(!text)return;add('You',text);promptBox.value='';send.disabled=true;status.textContent='Qwen is thinking…';try{if(!chatId)await createChat();const result=await post('/api/chat',{chat_id:chatId,prompt:text});add('Qwen',result.response);status.textContent='';}catch(error){status.textContent=error.message;}finally{send.disabled=false;promptBox.focus();}});
document.querySelector('#reset').addEventListener('click',async()=>{try{await createChat();}catch(error){status.textContent=error.message;}});
</script></body></html>'''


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
        except (urllib.error.URLError, TimeoutError):
            print(".", end="", flush=True)
            time.sleep(3)
    raise SystemExit("\nTimed out waiting for vLLM. Check Docker with: docker compose logs -f vllm")


def main():
    config = load_config()
    wait_for_model(config)
    histories = OrderedDict()
    requests_by_ip = defaultdict(deque)
    model_slots = threading.BoundedSemaphore(2)

    class Handler(BaseHTTPRequestHandler):
        server_version = "QwenLanChat/1.0"

        def log_message(self, fmt, *args):
            # Avoid logging prompt or response contents.
            print(f"{self.client_address[0]} - {fmt % args}")

        def send_json(self, status, payload):
            data = json.dumps(payload, ensure_ascii=False).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            if self.path not in {"/", "/index.html"}:
                self.send_error(404)
                return
            data = PAGE.encode("utf-8")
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

        def do_POST(self):
            if self.path not in {"/api/chat", "/api/chat/new", "/api/reset"}:
                self.send_json(404, {"error": "Not found"})
                return
            share_key = getattr(self.server, "share_key", None)
            if share_key:
                provided = self.headers.get("Authorization", "")
                authorized = provided.startswith("Bearer ") and hmac.compare_digest(provided[7:], share_key)
                if not authorized:
                    self.send_json(401, {"error": "This private share link is missing its access key. Open the full link from the terminal."})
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
    server.share_key = os.environ.get("QWEN_SHARE_KEY")
    print("Local Qwen chat server is running.")
    print(f"Local address: http://127.0.0.1:{config['port']}/")
    print("Keep this terminal open. Ctrl+C stops the server.")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nStopping Wi-Fi chat server.")
    finally:
        server.server_close()


if __name__ == "__main__":
    main()
