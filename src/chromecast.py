"""Beam's optional Chromecast driver. castserver.py has the protocol with Beam."""
import queue
import sys
import time
from uuid import UUID

from castserver import emit, media_type, read_commands, serve_media, unreachable


def await_receivers(devices):
    """Up to 8 s, but at least 4 and not once the answers have stopped coming."""
    seen = quiet = 0
    for step in range(1, 33):
        time.sleep(0.25)
        quiet = quiet + 1 if len(devices) == seen else 0
        seen = len(devices)
        if seen and step >= 16 and quiet >= 8:
            return


class CastSession:
    def __init__(self, library, events):
        self.library, self.events = library, events
        self.cast = self.browser = self.server = None
        self.url = self.item = None
        self.loading = 0
        self.seen = False
        self.submitted = False
        self.pending_launch = None
        self.fixed_volume = False

    def new_media_status(self, status):
        self.events.put(("status", status))

    def load_media_failed(self, *_args):
        # This legacy callback has no Cast request identity. The per-LOAD
        # callback below handles failures, including delayed ones, safely.
        pass

    def new_connection_status(self, status):
        if status.status in ("DISCONNECTED", "LOST", "FAILED"):
            self.events.put(("lost", None))

    def command(self, request):
        op = request["op"]
        if op == "discover":
            zconf = self.library.create_zeroconf()
            browser = self.library.CastBrowser(self.library.SimpleCastListener(lambda *_: None), zconf)
            browser.start_discovery()
            try:
                await_receivers(browser.devices)
                devices = [self.library.get_cast_type(d, zconf) if d.cast_type is None else d
                           for d in list(browser.devices.values())]
                emit("devices", devices=[dict(id=str(d.uuid), label=d.friendly_name or str(d.uuid))
                                         for d in devices if d.cast_type == "cast"])
            finally:
                browser.stop_discovery()
                zconf.close()
        elif op == "connect":
            casts, self.browser = self.library.get_listed_chromecasts(
                uuids=[UUID(request["id"])], discovery_timeout=8, tries=1, timeout=5)
            if not casts:
                raise RuntimeError("Receiver not found. Search again on the same local network.")
            self.cast = casts[0]
            self.cast.wait(timeout=10)
            self.cast.media_controller.register_status_listener(self)
            self.cast.register_connection_listener(self)
            import ifaddr  # Installed as a PyChromecast dependency.
            self.server = serve_media(self.cast.cast_info.host, ifaddr.get_adapters())
            # Fixed-volume receivers (TV over HDMI/CEC) answer volume requests with
            # an on-screen "use your remote" notice, so Beam leaves volume alone.
            status = self.cast.status
            self.fixed_volume = getattr(status, "volume_control_type", None) == "fixed"
            emit("connected", fixedVolume=self.fixed_volume)
        elif op == "play":
            self.item = request["id"]
            token = self.server.publish(request["path"])
            host, port = self.server.server_address
            self.url = f"http://{host}:{port}{token}"
            self.seen = False
            self.loading = time.monotonic()
            self.submitted = False
            item = self.item
            # Launch first, then submit LOAD on our main loop only if this cue
            # is still wanted. A late launch callback cannot undo Stop.
            self.cast.media_controller.launch(callback_function=lambda success, response:
                self.events.put(("launched", (item, request, success))))
        elif op == "stop":
            self.stop()
        elif op == "pause":
            (self.cast.media_controller.pause if request["paused"] else self.cast.media_controller.play)()
        elif op == "seek":
            controller = self.cast.media_controller
            # PyChromecast's seek() always resumes playback. Beam must preserve
            # a paused audience frame while changing its position.
            controller.send_message({"type": "SEEK",
                "mediaSessionId": controller.status.media_session_id,
                "currentTime": request["position"],
                "resumeState": "PLAYBACK_PAUSE" if request.get("paused", controller.status.player_state == "PAUSED") else "PLAYBACK_START"},
                inc_session_id=True)
        elif op == "volume":
            if self.fixed_volume:
                return
            self.cast.set_volume(request["volume"] / 100)
            self.cast.set_volume_muted(request["muted"])
        else:
            raise ValueError("Unknown output command")

    def failure(self, message):
        """The given message, unless the receiver never got as far as this computer."""
        if not self.submitted or self.server.reached:
            return message
        return unreachable("Chromecast", self.server.server_address[1])

    def stop(self):
        url, submitted = self.url, self.submitted
        self.url = self.item = None
        self.pending_launch = None
        self.submitted = False
        self.loading = 0
        if self.server:
            self.server.media = None
        if self.cast and url:
            if self.cast.media_controller.status.content_id == url:
                self.cast.media_controller.stop(timeout=2)
            elif submitted:
                # LOAD was sent, but no status has arrived yet. Closing our
                # receiver app cancels it even without a media session ID.
                self.cast.quit_app(timeout=2)

    def event(self, kind, value):
        if kind == "lost":
            raise ConnectionError("Chromecast disconnected. Reconnect explicitly to resume.")
        if kind == "launched":
            item, request, success = value
            if item != self.item:
                return
            if not success:
                self.event("load_result", (item, False, None))
                return
            if not self.cast.media_controller.is_active:
                # Some receivers acknowledge LAUNCH before advertising media
                # namespaces. Wait rather than launching a second time.
                self.pending_launch = value
                return
            self.pending_launch = None
            self.submitted = True
            self.cast.media_controller.play_media(
                self.url, media_type(request["path"]) or "video/mp4",
                title=request.get("title", "Beam"), current_time=request.get("start", 0),
                autoplay=not request.get("paused", False), stream_type="BUFFERED",
                callback_function=lambda ok, response:
                    self.events.put(("load_result", (item, ok, response))))
            return
        if kind == "load_result":
            item, success, response = value
            if item != self.item:
                return
            if not success or (response or {}).get("type") in ("LOAD_FAILED", "LOAD_CANCELLED", "INVALID_REQUEST"):
                emit("error", message=self.failure(
                    "Chromecast could not load this video. Check its format and network access."))
                emit("status", id=self.item, state="error")
                self.stop()
            return
        if kind != "status" or not self.item:
            return
        if value.content_id != self.url:
            if self.seen:
                raise ConnectionError("The receiver switched to other content. Reconnect to resume Beam.")
            return
        state = value.player_state
        if state in ("PLAYING", "PAUSED", "BUFFERING"):
            self.seen = True
            self.loading = 0
        if state == "IDLE":
            if not self.seen and value.idle_reason != "ERROR":
                return
            state = "finished" if value.idle_reason == "FINISHED" else "error" if value.idle_reason == "ERROR" else "stopped"
        emit("status", id=self.item, state=state,
             position=value.adjusted_current_time or 0, duration=value.duration or 0)
        if state in ("finished", "stopped", "error"):
            if state == "error":
                emit("error", message=self.failure(
                    "The receiver rejected this video. Try an MP4 with H.264 video and AAC audio."))
            self.item = self.url = None
            self.submitted = False
            self.server.media = None
            self.loading = 0

    def close(self):
        try:
            self.stop()
        except Exception:
            pass
        if self.server:
            self.server.shutdown()
            self.server.server_close()
        if self.cast:
            self.cast.disconnect(timeout=1)
        if self.browser:
            self.browser.stop_discovery()


def main():
    try:
        import pychromecast
    except ImportError:
        emit("error", message="Chromecast support is missing. Install PyChromecast (python-pychromecast).")
        return 1
    events = queue.Queue()
    read_commands(events)
    session = CastSession(pychromecast, events)
    tick = 0
    try:
        while True:
            try:
                kind, value = events.get(timeout=0.25)
            except queue.Empty:
                kind, value = "tick", None
            if kind == "command":
                if value.get("op") == "disconnect":
                    break
                try:
                    session.command(value)
                except Exception as error:
                    emit("error", message=str(error))
                    if value.get("op") == "connect":
                        break
                    if value.get("op") == "play":
                        emit("status", id=value.get("id"), state="error")
                        session.stop()
            else:
                session.event(kind, value)
            if session.pending_launch and session.cast.media_controller.is_active:
                session.event("launched", session.pending_launch)
            now = time.monotonic()
            if session.loading and now - session.loading > 20:
                emit("error", message=session.failure(
                    "Video loading timed out. Check the network and receiver format support."))
                emit("status", id=session.item, state="error")
                session.stop()
            if session.item and session.submitted and session.cast.media_controller.is_active and now - tick > 1:
                tick = now
                session.cast.media_controller.update_status()
    except Exception as error:
        emit("error", message=str(error))
    finally:
        session.close()
        emit("disconnected")
    return 0


if __name__ == "__main__":
    sys.exit(main())
