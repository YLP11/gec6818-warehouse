import json
import os
import urllib.request
from http.server import ThreadingHTTPServer, SimpleHTTPRequestHandler

BASE = os.path.dirname(os.path.abspath(__file__))

PRODUCT_ID = "7i10ninl9g"
DEVICE_NAME = "dev1"
API_TOKEN = "version=2022-05-01&res=userid%2F501254&et=1796700424&method=sha1&sign=sraWrhDv%2FxU8LE%2B3c%2BU3LQa5I3M%3D"

API_URL = ("https://iot-api.heclouds.com/thingmodel/query-device-property"
           "?product_id=" + PRODUCT_ID + "&device_name=" + DEVICE_NAME)


class Handler(SimpleHTTPRequestHandler):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, directory=BASE, **kwargs)

    def do_GET(self):
        if self.path.startswith("/api/device"):
            self.device_api()
        else:
            super().do_GET()

    def device_api(self):
        if "PASTE" in API_TOKEN:
            self.reply({"ok": False, "error": "API_TOKEN 未配置，请从 OneNET API 调试页复制"})
            return
        try:
            req = urllib.request.Request(API_URL, headers={"Authorization": API_TOKEN})
            with urllib.request.urlopen(req, timeout=10) as resp:
                result = json.loads(resp.read().decode("utf-8"))
            if result.get("code") == 0:
                self.reply({"ok": True, "props": result.get("data")})
            else:
                self.reply({"ok": False, "error": result.get("msg", "未知错误"),
                            "code": result.get("code")})
        except Exception as e:
            self.reply({"ok": False, "error": str(e)})

    def reply(self, obj):
        body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


if __name__ == "__main__":
    print("云端看板: http://127.0.0.1:8000")
    ThreadingHTTPServer(("127.0.0.1", 8000), Handler).serve_forever()
