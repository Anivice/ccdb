"""Exercise the CLI against a local controller and subscription service."""

import argparse
import base64
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
from threading import Thread


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def handle_request(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        self.server.requests.append((self.command, self.path, self.headers, body))
        if self.command == "HEAD":
            self.send_response(200)
            self.send_header("subscription-userinfo", "upload=10; download=20; total=100; expire=2000000000")
            self.end_headers()
            return
        responses = {
            "/": {"hello": "controller"},
            "/configs": {"mode": "rule"},
            "/proxies": {"proxies": {
                "Group": {"name": "Group", "all": ["Endpoint"], "now": "Endpoint"},
                "Endpoint": {"name": "Endpoint", "type": "Direct", "udp": True, "extra": {}},
            }},
            "/rules": {"rules": [{"index": 0, "type": "DOMAIN", "payload": "example.test",
                                  "proxy": "DIRECT", "extra": {"disabled": False, "hitCount": 1, "missCount": 2}}]},
            "/providers/rules": {"providers": {"local-test": {"updatedAt": "today"}}},
            "/storage/blob": {"data": base64.b64encode(PAYLOAD).decode()},
        }
        if self.command == "GET" and self.path in responses:
            data = json.dumps(responses[self.path]).encode()
            self.send_response(200)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
        else:
            self.send_response(204)
            self.end_headers()

    do_GET = do_HEAD = do_PUT = do_PATCH = do_DELETE = do_POST = handle_request


PAYLOAD = b"binary\x00data\xff"


def check(build, home, server):
    origin = f"http://127.0.0.1:{server.server_port}"
    env = dict(os.environ, HOME=home, TERM="xterm-256color", PAGER='touch "$HOME/pager-called"; cat')
    env.pop("http_proxy", None)
    cli = [build / "ccdb", "-Q", "--token", "test-token"]

    def run(command, method, path, expected=None, stdin=b""):
        server.requests.clear()
        output = subprocess.check_output(cli + ["--url", origin, "-x", command], input=stdin, env=env, timeout=5)
        assert [(m, p) for m, p, _, _ in server.requests] == [("GET", "/"), (method, path)], command
        for _, _, headers, _ in server.requests:
            assert headers.get("Authorization") == "Bearer test-token"
        if expected is not None:
            _, _, headers, body = server.requests[-1]
            assert headers.get_content_type() == "application/json"
            assert json.loads(body) == expected, body
        return output

    # Live commands must fail before any subscriber, display or input thread starts.
    with (Path(home) / ".ccdbrc").open("a") as config:
        config.write("\n[Alias]\nshowconn = get connection\n")
    for command in ("get connection", "get connections hide 1,2", "showconn", "get log",
                    "nload", "nload logcat", "restartContinuousUpdates", "get connection | cat"):
        server.requests.clear()
        result = subprocess.run(cli + ["--url", origin, "-x", command], env=env,
                                input=b"", capture_output=True, timeout=5)
        assert result.returncode == 1, (command, result)
        assert result.stderr.count(b"requires an interactive terminal") == 1, (command, result)
        assert not result.stdout and b"FATAL" not in result.stderr, (command, result)
        assert [path for _, path, _, _ in server.requests] == ["/"], command

    run("set mode direct", "PATCH", "/configs", {"mode": "direct"})
    run("setRuleAffinity 1,enable 2,disable", "PATCH", "/rules/disable", {"1": False, "2": True})
    run("reload", "PUT", "/configs?force=true", {"path": "", "payload": ""})
    run("restart", "POST", "/restart")
    run("closeConnections", "DELETE", "/connections")
    run("storage store blob", "PUT", "/storage/blob", {"data": base64.b64encode(PAYLOAD).decode()}, PAYLOAD)
    assert run("storage retrieve blob", "GET", "/storage/blob") == PAYLOAD
    run("storage delete blob", "DELETE", "/storage/blob")
    assert json.loads(run("get config", "GET", "/configs")) == {"mode": "rule"}
    for command in ("get proxy", "get vecGroupProxy"):
        assert b"Endpoint" in run(command, "GET", "/proxies")
    assert b"example.test" in run("get rules", "GET", "/rules")
    assert b"local-test" in run("get providerRules", "GET", "/providers/rules")

    assert not (Path(home) / "pager-called").exists()

    server.requests.clear()
    output = subprocess.check_output(cli + ["--subinfo", "--subinfo_url", origin + "/sub",
                                           "--subinfo_user-agent", "test-agent"], env=env, timeout=5)
    assert b"30%" in output, output
    [(method, path, headers, _)] = server.requests
    assert (method, path) == ("HEAD", "/sub")
    assert headers["User-Agent"] == "test-agent"
    assert "Authorization" not in headers


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build_dir", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory() as home, ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        server.requests = []
        thread = Thread(target=server.serve_forever)
        thread.start()
        try:
            check(args.build_dir.resolve(), home, server)
        finally:
            server.shutdown()
            thread.join()
