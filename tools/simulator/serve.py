"""tools/simulator/serve.py —— 网页预览服务(仅标准库)。

与 badge_sim --ctl <dir> 配合:
  GET /frame        读取 frame.txt 指向的当前帧 BMP(双缓冲,写完才切换指针)
  GET /api/press    写入 press_<N> 文件,由模拟器主循环消费(虚拟按键)
  GET /             预览页(自动刷新帧 + 虚拟按键)

用法: python3 serve.py <ctl目录> [端口,默认 8321]
"""

import http.server
import pathlib
import sys
import urllib.parse

CTL = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else pathlib.Path("/tmp/badge_ctl")
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 8321

KEY_IDS = {"up": 0, "down": 1, "ok": 2, "batt": 3, "ip": 4, "theme": 5}
_press_counter = [0]  # 单调递增:模拟器按序号去重,文件删除失败也不会重复触发

PAGE = """<!DOCTYPE html><html lang="zh-CN"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>祥鹏工牌 · 预览</title><style>
body{margin:0;background:#141414;color:#EDEAE3;font:14px/1.5 -apple-system,'PingFang SC',sans-serif;
display:flex;flex-direction:column;align-items:center;padding:12px}
h1{font-size:15px;margin:4px 0 10px;color:#E8A33D;font-weight:600}
.screen{border:6px solid #2a2a2a;border-radius:18px;overflow:hidden;background:#000}
img{display:block;width:240px;height:320px;image-rendering:pixelated}
.keys{display:grid;grid-template-columns:repeat(2,110px);gap:8px;margin-top:12px}
button{background:#C8102E;color:#fff;border:0;border-radius:8px;padding:10px 0;font-size:14px;cursor:pointer}
button.ghost{background:#2a2a2a;color:#EDEAE3}
.tip{color:#888;font-size:12px;margin-top:10px;text-align:center}
</style></head><body>
<h1>祥鹏工牌 · 实时预览</h1>
<div class="screen"><img id="f" src="/frame"></div>
<div class="keys">
<button onclick="pk('up')">▲ 形象</button>
<button onclick="pk('down')">▼ 形象</button>
<button onclick="pk('ok')">长按OK 妙记</button>
<button onclick="pk('batt')">电量演示</button>
<button onclick="pk('theme')">配色主题</button>
<button class="ghost" onclick="pk('ip')">IP 提示条</button>
</div>
<div class="tip">改代码后由助手重启模拟器,本页自动恢复刷新</div>
<script>
setInterval(()=>{const i=document.getElementById('f');
i.src='/frame?t='+Date.now();},300);
function pk(k){fetch('/api/press?key='+k).catch(()=>{});}
</script></body></html>"""


class Handler(http.server.BaseHTTPRequestHandler):
    def _send(self, ctype, body):
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        if parsed.path == "/":
            self._send("text/html; charset=utf-8", PAGE.encode("utf-8"))
            return
        if parsed.path == "/frame":
            try:
                slot = (CTL / "frame.txt").read_text().strip()
                body = (CTL / f"frame_{slot}.bmp").read_bytes()
                self._send("image/bmp", body)
            except OSError:
                self.send_error(503, "frame not ready")
            return
        if parsed.path == "/api/press":
            query = urllib.parse.parse_qs(parsed.query)
            key = (query.get("key") or [""])[0]
            if key in KEY_IDS:
                n = KEY_IDS[key]
                _press_counter[0] += 1
                target = CTL / f"press_{_press_counter[0]}"
                target.write_text(str(n), encoding="ascii")
                self._send("text/plain", b"ok")
            else:
                self.send_error(400, "bad key")
            return
        self.send_error(404)

    def log_message(self, fmt, *args):
        pass  # 静默访问日志


if __name__ == "__main__":
    with http.server.ThreadingHTTPServer(("0.0.0.0", PORT), Handler) as httpd:
        print(f"[serve] 预览页: http://127.0.0.1:{PORT}")
        httpd.serve_forever()
