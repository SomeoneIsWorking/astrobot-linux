"""One live game session served over a local control channel.

The game starts once; a client sends steps (the step format of scenario.py) one at a time and gets
back what each produced: the log lines it caused, report lines and files. Steps run one at a time.

  POST /step   {"press": "cross"}  -> {"frame", "lines", "report", "files"}
  GET  /status                     -> {"pid", "running", "frame", "fps", "line_count", "out"}
  GET  /log?since=N&grep=RE&last=N -> {"lines": [[index, text], ...], "line_count"}
  POST /stop                       -> {"exit"}
"""

from __future__ import annotations

import json
import re
import threading
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

from .game import GameRun
from .scenario import StepRunner

# Per-draw and per-file chatter the renderer prints; left out of step replies, kept in game.log.
NOISE = re.compile(r"^(CB\(\d+\)|\[src/Thread\.cpp)")
REPLY_LINES = 200


class Session:
    def __init__(self, game: GameRun, runner: StepRunner, out: Path) -> None:
        self.game = game
        self.runner = runner
        self.out = out
        self._step_lock = threading.Lock()
        # Separate from the step lock: stop must not wait behind a step waiting on a stuck game.
        self._stop_lock = threading.Lock()
        self.ending = threading.Event()
        self.stopped = threading.Event()
        self.exit_code: int | None = None

    def step(self, step: dict) -> dict:
        with self._step_lock:
            self.game.allow_waits()
            first_line = self.game.line_count
            first_report = len(self.runner.report)
            first_file = len(self.runner.files)
            error = None
            try:
                self.runner.step(step)
            except (TimeoutError, RuntimeError, ValueError, OSError) as caught:
                error = str(caught)
            (self.out / "report.txt").write_text("\n".join(self.runner.report) + "\n", encoding="utf-8")
            lines = [line.rstrip() for line in self.game.lines(first_line) if not NOISE.match(line)]
            return {"frame": self.game.frame, "error": error, "lines": lines[-REPLY_LINES:],
                    "report": self.runner.report[first_report:],
                    "files": [str(path) for path in self.runner.files[first_file:]]}

    def cancel(self) -> dict:
        """Ends the step in progress (its waits and its pad command); not behind the step lock."""
        self.game.cancel_waits()
        if self.runner.pad is not None:
            self.runner.pad.cancel()
        return {"cancelled": True}

    def status(self) -> dict:
        rates = self.game.rates()
        return {"pid": self.game.pid, "running": self.game.running(), "frame": self.game.frame,
                "fps": rates[-1][2] if rates else None, "line_count": self.game.line_count,
                "out": str(self.out)}

    def log(self, since: int, grep: str | None, last: int) -> dict:
        pattern = re.compile(grep) if grep else None
        found = [[since + offset, line.rstrip()] for offset, line in enumerate(self.game.lines(since))
                 if not NOISE.match(line) and (pattern is None or pattern.search(line))]
        return {"lines": found[-last:], "line_count": self.game.line_count}

    def request_stop(self) -> None:
        """Asks `serve` to end the session; safe from a signal handler."""
        self.ending.set()

    def stop(self) -> dict:
        self.ending.set()
        self.cancel()
        with self._stop_lock:
            if self.exit_code is None:
                self.exit_code = self.game.stop()
        self.stopped.set()
        return {"exit": self.exit_code}


class _Handler(BaseHTTPRequestHandler):
    session: Session

    def _reply(self, body: dict, status: HTTPStatus = HTTPStatus.OK) -> None:
        data = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self) -> None:
        url = urlparse(self.path)
        query = {key: values[-1] for key, values in parse_qs(url.query).items()}
        if url.path == "/status":
            self._reply(self.session.status())
        elif url.path == "/log":
            self._reply(self.session.log(int(query.get("since", 0)), query.get("grep"),
                                         int(query.get("last", REPLY_LINES))))
        else:
            self._reply({"error": f"unknown path {url.path}"}, HTTPStatus.NOT_FOUND)

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", 0))
        body = json.loads(self.rfile.read(length) or b"{}")
        if self.path == "/step":
            self._reply(self.session.step(body))
        elif self.path == "/cancel":
            self._reply(self.session.cancel())
        elif self.path == "/stop":
            self._reply(self.session.stop())
        else:
            self._reply({"error": f"unknown path {self.path}"}, HTTPStatus.NOT_FOUND)

    def log_message(self, format: str, *args) -> None:
        pass


def serve(session: Session, session_file: Path) -> None:
    """Serves until /stop or the game exits; the port and run folder go in `session_file`."""
    handler = type("Handler", (_Handler,), {"session": session})
    server = ThreadingHTTPServer(("127.0.0.1", 0), handler)
    # server_close joins requests in flight, so a /stop reply is written before we exit.
    server.daemon_threads = False
    threading.Thread(target=server.serve_forever, name="control", daemon=True).start()
    session_file.write_text(json.dumps({"port": server.server_address[1], "pid": session.game.pid,
                                        "out": str(session.out)}) + "\n", encoding="utf-8")
    try:
        while not session.ending.wait(1.0) and session.game.running():
            pass
    finally:
        # The file goes before the game is stopped: a launcher may kill us while the game exits.
        session_file.unlink(missing_ok=True)
        server.shutdown()
        session.stop()
        server.server_close()
