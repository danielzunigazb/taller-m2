"""Run against an isolated loopback: unshare -Urn sh -c 'ip link set lo up && python3 tests/test_web_instance.py'."""

from contextlib import contextmanager
import json
import subprocess
import time
from urllib.error import HTTPError, URLError
from urllib.request import ProxyHandler, Request, build_opener


ORIGIN = "http://127.0.0.1:8173"
HTTP = build_opener(ProxyHandler({}))


def request(path, expected, intent=None, headers=None, body=b""):
    values = {"Origin": ORIGIN, **(headers or {})}
    if intent:
        values["X-Mesa"] = intent
    req = Request(ORIGIN + path, data=body if intent else None, headers=values)
    try:
        response = HTTP.open(req, timeout=10)
    except HTTPError as error:
        response = error
    with response:
        data = response.read()
        assert response.status == expected, (path, response.status, data[:300])
        return response.headers, data


def status():
    return json.loads(request("/api/laser", 200)[1])


@contextmanager
def simulator():
    # Refuse to run if another server already owns the port.
    try:
        HTTP.open(ORIGIN, timeout=1).close()
    except URLError as error:
        if not isinstance(error.reason, ConnectionRefusedError):
            raise
    else:
        raise RuntimeError("Port 8173 is already in use")

    process = subprocess.Popen(["./build/xtool-web-sim", "--connect", "simulated"])
    try:
        for _ in range(100):
            assert process.poll() is None, "Simulator exited"
            try:
                instance = status()["instance"]
                break
            except URLError:
                time.sleep(0.03)
        else:
            raise RuntimeError("Simulator did not start")
        yield instance
    finally:
        process.terminate()
        process.wait(timeout=8)


def preview(instance):
    photo, _ = request("/api/capture", 200, "foto")
    capture = {"X-Mesa-Captura": photo["X-Mesa-Captura"]}
    headers, _ = request("/api/design/preview", 200, "design", {
        **capture, "X-Mesa-Format": "svg", "X-Mesa-Operation": "engrave",
        "X-Mesa-X": "180", "X-Mesa-Y": "150.2", "X-Mesa-Width": "40",
        "X-Mesa-Rotation": "0", "X-Mesa-Thickness": "0",
        "X-Mesa-Power": "17", "X-Mesa-Speed": "30", "X-Mesa-Passes": "1",
    }, b'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 40 20">'
       b'<path d="M0 0 L40 20" stroke="black" fill="none"/></svg>')
    assert headers["X-Mesa-Instance"] == instance
    return {**capture, "X-Mesa-Plan": headers["X-Mesa-Plan"]}


if __name__ == "__main__":
    with simulator() as old:
        original = preview(old)
    with simulator() as current:
        assert current != old
        review = preview(current)
        assert review["X-Mesa-Plan"] == original["X-Mesa-Plan"]
        assert review["X-Mesa-Captura"] != original["X-Mesa-Captura"]
        request("/api/review", 409, "foto", {**original, "X-Mesa-Instance": current})
        request("/api/review", 409, "foto", {**review, "X-Mesa-Instance": old})
        request("/api/review", 409, "foto", review)
        request("/api/review", 200, "foto", {**review, "X-Mesa-Instance": current})
        stage = {**review, "X-Mesa-Action": "stage", "X-Mesa-Present": "yes"}
        request("/api/laser", 409, "laser", {**stage, "X-Mesa-Instance": old})
        request("/api/laser", 409, "laser", stage)
        assert status()["phase"] == "idle"
        request("/api/laser", 202, "laser", {**stage, "X-Mesa-Instance": current})
        for _ in range(50):
            phase = status()["phase"]
            if phase == "ready":
                break
            assert phase in {"idle", "preparing"}, phase
            time.sleep(0.05)
        else:
            raise AssertionError("Current plan was not prepared")
    print("test_web_instance: old and missing instances rejected, current instance accepted")
