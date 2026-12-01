#!/usr/bin/env python3
"""Deterministic receiver protocol fixture, never touches the network."""
import json
import sys


def emit(event, **data):
    print(json.dumps(dict(event=event, **data)), flush=True)


item = None
position = 0
for line in sys.stdin:
    request = json.loads(line)
    op = request["op"]
    if op == "discover":
        emit("devices", devices=[dict(id="test-receiver", label="Synthetic receiver")])
    elif op == "connect":
        if request["id"] == "error":
            emit("error", message="Synthetic connection failure")
            sys.exit(1)
        elif request["id"] == "crash":
            sys.exit(1)
        else:
            emit("connected")
    elif op == "fragmented_status":
        # A pipe read need not line up with JSON message boundaries.
        sys.stdout.write('{"event":"sta')
        sys.stdout.flush()
        import time
        time.sleep(0.05)
        sys.stdout.write('tus","id":"fragment","state":"PAUSED"}\n'
                         '{"event":"status","id":"next","state":"PLAYING"}\n')
        sys.stdout.flush()
    elif op == "play":
        item = request["id"]
        position = request["start"]
        emit("status", id=item, state="PAUSED" if request["paused"] else "PLAYING", position=position, duration=60)
    elif op == "pause":
        emit("status", id=item, state="PAUSED" if request["paused"] else "PLAYING", position=position, duration=60)
    elif op == "seek":
        position = request["position"]
        emit("status", id=item, state="PAUSED", position=position, duration=60)
    elif op == "stop":
        item = None
    elif op in ("disconnect", "drop"):
        emit("disconnected")
        break
