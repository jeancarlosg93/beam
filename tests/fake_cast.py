#!/usr/bin/env python3
"""Deterministic receiver protocol fixture, never touches the network."""
import json
import os
import sys
import time


def emit(event, **data):
    print(json.dumps(dict(event=event, **data)), flush=True)


# Beam runs one script for each protocol; this stands in for both.
dlna = any(name.endswith("dlna.py") for name in sys.argv)
item = None
position = 0
slow = False
for line in sys.stdin:
    request = json.loads(line)
    op = request["op"]
    if op == "discover":
        emit("devices", devices=[dict(id="test-tv", label="Synthetic TV") if dlna else
                                 dict(id="test-receiver", label="Synthetic receiver")])
    elif op == "connect":
        if request["id"] == "error":
            emit("error", message="Synthetic connection failure")
            sys.exit(1)
        elif request["id"] == "crash":
            sys.exit(1)
        else:
            slow = request["id"] == "slow-goodbye"
            emit("connected", fixedVolume=request["id"] == "fixed-volume" or bool(os.environ.get("BEAM_FAKE_FIXED_VOLUME")),
                 **(dict(volume=12, streams=bool(os.environ.get("BEAM_FAKE_STREAMS"))) if dlna else {}))
    elif op == "fragmented_status":
        # A pipe read need not line up with JSON message boundaries.
        sys.stdout.write('{"event":"sta')
        sys.stdout.flush()
        time.sleep(0.05)
        sys.stdout.write('tus","id":"fragment","state":"PAUSED"}\n'
                         '{"event":"status","id":"next","state":"PLAYING"}\n')
        sys.stdout.flush()
    elif op == "play":
        item = request["id"]
        position = request["start"]
        emit("status", id=item, state="PAUSED" if request["paused"] else "PLAYING", position=position, duration=60,
             path=request["path"])
    elif op == "pause":
        emit("status", id=item, state="PAUSED" if request["paused"] else "PLAYING", position=position, duration=60)
    elif op == "seek":
        position = request["position"]
        emit("status", id=item, state="PAUSED", position=position, duration=60)
    elif op == "volume":
        # Lets tests see that a volume command reached the receiver.
        emit("status", id="volume-sent", state="PLAYING", position=0, duration=0, volume=request["volume"])
    elif op == "stop":
        item = None
    elif op in ("disconnect", "drop"):
        if slow:
            time.sleep(0.8)
        emit("disconnected")
        break
