"""Loopback-only tests for the actual Windows service executable, no dependencies."""
from contextlib import contextmanager, ExitStack
from pathlib import Path
import argparse
import base64
import http.client
import json
import re
import secrets
import socket
import sqlite3
import ssl
import struct
import subprocess
import tempfile
import time

HOST = "127.0.0.1"
ROOM = "三楼301"
TEACHER = "王老师"
WEB = Path(__file__).resolve().parents[1] / "web"
APP_ORIGIN = "https://teacher.classwindow.local"
ROOM_ORIGIN = "https://room.classwindow.local"


def port(kind):
    with socket.socket(socket.AF_INET, kind) as sock:
        sock.bind((HOST, 0))
        number = sock.getsockname()[1]
    if kind == socket.SOCK_DGRAM and 50000 <= number <= 50049:
        return port(kind)
    return number


class WS:
    """Tiny test-only RFC 6455 client. WSS verifies the temporary CA and IP."""
    def __init__(self, instance, origin):
        raw = socket.create_connection((HOST, instance.port), 5)
        self.sock = instance.context.wrap_socket(raw, server_hostname=HOST)
        self.stream = self.sock.makefile("rb")
        key = base64.b64encode(secrets.token_bytes(16)).decode("ascii")
        self.sock.sendall((
            f"GET /ws HTTP/1.1\r\nHost: {HOST}:{instance.port}\r\n"
            "Upgrade: websocket\r\nConnection: Upgrade\r\n"
            f"Origin: {origin}\r\nSec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n"
        ).encode("ascii"))
        if b" 101 " not in self.stream.readline():
            self.close()
            raise AssertionError("WebSocket upgrade failed")
        while self.stream.readline() not in (b"\r\n", b""):
            pass

    def close(self):
        self.stream.close()
        self.sock.close()

    def send(self, kind, **fields):
        self.frame(1, json.dumps({"type": kind, **fields}).encode())

    def frame(self, opcode, payload):
        mask = secrets.token_bytes(4)
        n = len(payload)
        encoded = bytes([n | 128]) if n < 126 else b"\xfe" + struct.pack("!H", n)
        masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        self.sock.sendall(bytes([128 | opcode]) + encoded + mask + masked)

    def receive(self, wanted, **expected):
        for _ in range(16):
            hdr = self.stream.read(2)
            assert len(hdr) == 2, f"connection closed before {wanted}"
            opcode = hdr[0] & 15
            length = hdr[1] & 127
            if length == 126:
                length = struct.unpack("!H", self.stream.read(2))[0]
            elif length == 127:
                length = struct.unpack("!Q", self.stream.read(8))[0]
            payload = self.stream.read(length)
            if opcode == 9:
                self.frame(10, payload)
                continue
            assert opcode == 1, f"unexpected opcode {opcode} before {wanted}"
            msg = json.loads(payload)
            if msg["type"] == "status" and wanted != "status":
                continue
            assert msg["type"] == wanted, f"wanted {wanted}, got {msg['type']}"
            for k, value in expected.items():
                assert msg.get(k) == value, f"unexpected {k} in {wanted}"
            return msg
        raise AssertionError(f"no {wanted} response")


class TestServer:
    def __init__(self, exe, workdir, turn):
        self.exe = str(exe)
        self.port = port(socket.SOCK_STREAM)
        self.origin = f"https://{HOST}:{self.port}"
        self.config = str(workdir / "server.json")
        self.db = workdir / "data" / "classwindow.sqlite3"
        self.secret = secrets.token_urlsafe(18)
        out = self.cli("init", "--ip", HOST, "--port", str(self.port), "--room", ROOM,
                       "--name", TEACHER, "--web-root", str(WEB), "--turn" if turn else "--no-turn",
                       "--turn-port", str(port(socket.SOCK_DGRAM)), password=self.secret)
        self.pair = re.search(r"PAIR_CODE=([0-9a-f]{12})", out)[1]
        self.context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        self.context.load_verify_locations(cafile=str(workdir / "ClassWindow-CA.cer"))

    def cli(self, action, *options, password=""):
        cmd = [self.exe, action, "--config", self.config, *options]
        return subprocess.run(cmd, input=password + "\n", text=True, capture_output=True,
                              encoding="utf-8", check=True, timeout=10).stdout

    @contextmanager
    def serving(self):
        with subprocess.Popen([self.exe, "run", "--config", self.config], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE) as proc:
            try:
                assert proc.stdout.readline().startswith(b"READY"), proc.stderr.read().decode()
                with ExitStack() as self.stack:
                    yield
            finally:
                try:
                    _, errors = proc.communicate(b"stop\n", timeout=12)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
                    raise
                assert proc.returncode == 0, errors.decode("utf-8", errors="replace")

    def request(self, path, body=None, *, origin=None, status=200, method=None, raw=False):
        con = http.client.HTTPSConnection(HOST, self.port, context=self.context, timeout=6)
        try:
            headers = {"Content-Type": "application/json", "Origin": origin or self.origin}
            data = json.dumps(body).encode() if body is not None else None
            con.request(method or ("POST" if data else "GET"), path, body=data, headers=headers)
            resp = con.getresponse()
            payload = resp.read()
            assert resp.status == status, f"{path} returned {resp.status}, wanted {status}"
            if origin in (APP_ORIGIN, ROOM_ORIGIN):
                assert resp.headers["Access-Control-Allow-Origin"] == origin
            if status == 403:
                assert not resp.headers["Access-Control-Allow-Origin"]
            return payload if raw or not payload else json.loads(payload)
        finally:
            con.close()

    def login(self):
        result = self.request("/api/login", {"username": "teacher", "password": self.secret}, origin=APP_ORIGIN)
        assert result["room"] == ROOM and result["displayName"] == TEACHER
        return result["token"]

    def register(self, role, token, *, origin=None, error=None, **expected):
        ws = WS(self, origin or (ROOM_ORIGIN if role == "classroom" else self.origin))
        self.stack.callback(ws.close)
        ws.send("hello", role=role, room=ROOM, token=token)
        if error:
            ws.receive("error", code=error)
        else:
            ws.receive("welcome", room=ROOM, displayName=TEACHER, **expected)
        return ws


def exercise(server, turn):
    with server.serving():
        get = server.request
        assert get("/healthz") == {"ok": True}
        assert "班级电子窗口" in get("/", raw=True).decode()
        assert get("/assets/classroom.png", raw=True).startswith(b"\x89PNG")
        for path in ("/room/client.js", "/classroom.html", "/api/ice", "/server.json", "/server.pem"):
            get(path, status=404)
        get("/api/pair", origin=ROOM_ORIGIN, method="OPTIONS", status=204)
        get("/api/login", origin="https://untrusted.invalid", method="OPTIONS", status=403)
        get("/api/login", {"username": "teacher", "password": ""}, status=401)
        get("/api/login", {"username": "teacher", "password": False}, status=401)
        get("/api/login", {"username": "teacher", "password": "incorrect"}, status=401)
        pair_body = {"room": ROOM, "deviceName": "模拟白板", "pairCode": server.pair}
        get("/api/pair", {**pair_body, "room": "302"}, status=401)
        classroom_token = get("/api/pair", pair_body, origin=ROOM_ORIGIN)["token"]
        get("/api/pair", pair_body, status=401)
        teacher_token = server.login()
        server.register("teacher", classroom_token, error="auth")
        server.register("classroom", teacher_token, error="auth")
        teacher = server.register("teacher", teacher_token, online=False, busy=False)
        teacher.send("teacher_call", mode="view")
        teacher.receive("error", code="offline")
        room = server.register("classroom", classroom_token, online=True)
        teacher.receive("status", online=True, busy=False)
        server.register("classroom", classroom_token, error="busy")
        teacher.send("teacher_call", mode="view")
        invite = teacher.receive("start", mode="view", displayName=TEACHER)
        assert room.receive("start") == invite
        assert bool(invite["iceServers"]) is turn
        sid = invite["sessionId"]
        other_token = server.login()
        other = server.register("teacher", other_token, origin=APP_ORIGIN, busy=True)
        other.send("teacher_call", mode="view")
        other.receive("error", code="busy")
        other.send("hangup", sessionId=sid)
        other.receive("error", code="invalid")
        room.send("offer", sessionId=sid, sdp="bad direction")
        room.receive("error", code="invalid")
        for src, dst, kind, contents in (
            (teacher, room, "offer", {"sdp": "v=0\r\n" * 200}),
            (room, teacher, "answer", {"sdp": "v=0\r\n"}),
            (room, teacher, "ice", {"candidate": {"candidate": "test"}}),
            (teacher, room, "quality", {"quality": "360"}),
        ):
            src.send(kind, sessionId=sid, **contents)
            dst.receive(kind, sessionId=sid, **contents)
        teacher.send("heartbeat")
        teacher.receive("heartbeat")
        room.send("hangup", sessionId=sid, reason="本地结束")
        room.receive("hangup", sessionId=sid)
        teacher.receive("hangup", sessionId=sid, reason="本地结束")
        teacher.send("teacher_call", mode="audio")
        audio = teacher.receive("start", mode="audio")
        assert room.receive("start") == audio
        if turn:
            assert audio["iceServers"] != invite["iceServers"]
        assert audio["sessionId"] != sid
        teacher.send("hangup", sessionId=sid)
        teacher.receive("error", code="invalid")
        get("/api/logout", {"token": teacher_token})
        room.receive("hangup", sessionId=audio["sessionId"])
        server.register("teacher", teacher_token, error="auth")
        other.send("teacher_call", mode="view")
        sid = other.receive("start")["sessionId"]
        room.receive("start", sessionId=sid)
        other.close()
        room.receive("hangup", sessionId=sid)
        print("PASS HTTPS, origin checks, one-time pairing, session isolation, media signalling, logout and disconnect")

    with server.serving():
        teacher = server.register("teacher", other_token, online=False)
        room = server.register("classroom", classroom_token)
        teacher.receive("status", online=True)
        teacher.send("teacher_call", mode="audio")
        sid = teacher.receive("start")["sessionId"]
        room.receive("start", sessionId=sid)
        # Keep just the classroom alive. The silent teacher must be disconnected.
        for _ in range(3):
            time.sleep(4)
            room.send("heartbeat")
            room.receive("heartbeat")
        room.receive("hangup", sessionId=sid)
        print("PASS restart, standby registration and missed heartbeat expiration")

    server.cli("password", password=secrets.token_urlsafe(18))
    server.cli("pair")
    with server.serving():
        server.register("teacher", other_token, error="auth")
        server.register("classroom", classroom_token, error="auth")
        for i in range(7):
            server.request("/api/login", {"username":"teacher", "password":""}, status=401 if i < 6 else 429)
    with sqlite3.connect(server.db) as con:
        records = "\n".join(con.iterdump())
        assert "call_started" in records and "call_ended" in records and "pbkdf2-sha256" in records
        assert all(value not in records for value in (server.secret, server.pair, classroom_token, other_token, teacher_token))
    con.close()
    print("PASS credential rotation, throttling, audit records and secret storage")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("exe", type=Path)
    parser.add_argument("--turn", action="store_true", help="Also exercise TURN credentials and relay lifetime")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ClassWindow 回环测试 ") as root:
        exercise(TestServer(args.exe.resolve(), Path(root), args.turn), args.turn)
