"""Offline Cast tests: media HTTP, discovery, receiver commands and lifecycle.

PyChromecast, interface discovery and receiver callbacks are mocked; no receiver
or optional Python dependencies are needed. HTTP tests use loopback only.
"""
import contextlib
import http.client
import importlib.util
import io
import json
from pathlib import Path
import queue
import sys
import tempfile
import threading
from types import SimpleNamespace
from unittest.mock import Mock, patch
from uuid import UUID
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))
import castserver
spec = importlib.util.spec_from_file_location("cast_driver", Path(__file__).resolve().parents[1] / "src/chromecast.py")
driver = importlib.util.module_from_spec(spec)
spec.loader.exec_module(driver)


class MediaTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.path = Path(self.temp.name) / "private video.mp4"
        self.path.write_bytes(b"0123456789")
        self.server = castserver.MediaServer(("127.0.0.1", 0))
        self.thread = threading.Thread(target=self.server.serve_forever)
        self.thread.start()
        self.token = self.server.publish(str(self.path))

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()
        self.temp.cleanup()

    def request(self, path=None, method="GET", **headers):
        connection = http.client.HTTPConnection(*self.server.server_address)
        connection.request(method, path or self.token, headers=headers)
        response = connection.getresponse()
        result = response.status, dict(response.getheaders()), response.read()
        connection.close()
        return result

    def test_only_played_token_accessible(self):
        for path in ("/", "/private video.mp4", "/../etc/passwd", self.token + "?path=/etc/passwd"):
            self.assertEqual(self.request(path.replace(" ", "%20"))[0], 404)
        self.assertEqual(self.request()[2], b"0123456789")
        self.server.publish(str(self.path))
        self.assertEqual(self.request(self.token)[0], 404)

    def test_ranges_and_head(self):
        for value, expected in (("bytes=2-5", b"2345"), ("bytes=8-", b"89"), ("bytes=-3", b"789"), ("bytes=8-99", b"89")):
            status, headers, data = self.request(Range=value)
            self.assertEqual(status, 206)
            self.assertEqual(data, expected)
            self.assertEqual(int(headers["Content-Length"]), len(expected))
        status, headers, data = self.request(method="HEAD")
        self.assertEqual((status, data, headers["Content-Length"]), (200, b"", "10"))
        for invalid in ("bytes=12-", "bytes=5-2", "bytes=-0", "bytes=1-2,4-5", "garbage"):
            self.assertEqual(self.request(Range=invalid)[0], 416)

    def test_server_knows_whether_the_receiver_came(self):
        self.assertFalse(self.server.reached)
        self.request("/elsewhere")
        self.assertFalse(self.server.reached)
        self.request()
        self.assertTrue(self.server.reached)
        self.server.publish(str(self.path))
        self.assertFalse(self.server.reached)

    def test_stopped_server_revokes_access(self):
        self.server.media = None
        self.assertEqual(self.request()[0], 404)


class StreamTests(MediaTests):
    """A video still being converted: a playlist that grows, and its segments."""

    def setUp(self):
        super().setUp()
        self.folder = Path(self.temp.name) / "copy.stream"
        self.folder.mkdir()
        self.playlist = self.folder / "index.m3u8"
        self.playlist.write_text("#EXTM3U\n")
        (self.folder / "index0.ts").write_bytes(b"segment")
        (self.folder / "notes.txt").write_bytes(b"private")
        self.file_token = self.token
        self.token = self.server.publish(str(self.playlist))
        self.base = self.token.rpartition("/")[0]

    # The parent's checks concern a single file.
    test_only_played_token_accessible = test_ranges_and_head = None

    def test_playlist_and_segments(self):
        status, headers, data = self.request()
        self.assertEqual((status, data), (200, b"#EXTM3U\n"))
        self.assertEqual(headers["Content-Type"], "application/vnd.apple.mpegurl")
        self.assertEqual(headers["Cache-Control"], "no-cache")
        self.assertEqual(headers["Access-Control-Allow-Origin"], "*")
        self.playlist.write_text("#EXTM3U\n#EXT-X-ENDLIST\n")
        self.assertIn(b"ENDLIST", self.request()[2])
        status, headers, data = self.request(self.base + "/index0.ts")
        self.assertEqual((status, headers["Content-Type"], data), (200, "video/mp2t", b"segment"))

    def test_nothing_else_beside_the_playlist(self):
        for path in (self.base, self.base + "/", self.base + "/notes.txt", self.base + "/index9.ts",
                     self.base + "/../private%20video.mp4", self.base + "/../private video.mp4".replace(" ", "%20"),
                     self.base + "/index0.ts?x", self.base + "/index0.ts%00", "/index0.ts", "/wrong/index0.ts",
                     self.file_token, self.file_token + "/index0.ts"):
            with self.subTest(path):
                self.assertEqual(self.request(path)[0], 404)

    def test_stopping_revokes_segments(self):
        self.server.media = None
        self.assertEqual(self.request(self.base + "/index0.ts")[0], 404)

    def test_a_plain_file_has_no_segments(self):
        token = self.server.publish(str(self.path))
        self.assertEqual(self.request(token + "/index0.ts")[0], 404)


class AddressTests(unittest.TestCase):
    def test_lan_address_wins_over_vpn(self):
        adapters = [SimpleNamespace(ips=[SimpleNamespace(ip="100.101.109.47", network_prefix=32)]),
                    SimpleNamespace(ips=[SimpleNamespace(ip="10.0.0.100", network_prefix=24)])]
        self.assertEqual(castserver.local_address("10.0.0.30", adapters), ("10.0.0.100", True))


    def test_most_specific_lan_subnet_wins(self):
        adapters = [SimpleNamespace(ips=[SimpleNamespace(ip="10.0.1.2", network_prefix=16)]),
                    SimpleNamespace(ips=[SimpleNamespace(ip="10.0.0.100", network_prefix=24)])]
        self.assertEqual(castserver.local_address("10.0.0.30", adapters), ("10.0.0.100", True))

    def test_off_link_receiver_uses_route_without_binding_to_interface(self):
        adapters = [SimpleNamespace(ips=[SimpleNamespace(ip=("::1", 0, 0), network_prefix=128),
                                         SimpleNamespace(ip="127.0.0.1", network_prefix=8)])]
        with patch.object(castserver.socket, "socket") as socket:
            route = socket.return_value.__enter__.return_value
            route.getsockname.return_value = ("192.168.1.2", 12345)
            self.assertEqual(castserver.local_address("10.0.0.30", adapters), ("192.168.1.2", False))
        route.connect.assert_called_once_with(("10.0.0.30", 8009))


class SessionTests(unittest.TestCase):
    def setUp(self):
        self.session = driver.CastSession(None, queue.Queue())
        self.session.item = "load-1"
        self.session.url = "http://local/secret"
        self.session.server = SimpleNamespace(media=True, reached=True, server_address=("10.0.0.100", 45001))

    def status(self, state, url=None, reason=None):
        return SimpleNamespace(content_id=url or self.session.url, player_state=state,
                               idle_reason=reason, adjusted_current_time=12, duration=60)

    def test_stale_status_does_not_complete_new_cue(self):
        with contextlib.redirect_stdout(io.StringIO()) as output:
            self.session.event("status", self.status("IDLE", "http://local/old", "FINISHED"))
        self.assertEqual(output.getvalue(), "")
        self.assertEqual(self.session.item, "load-1")

    def test_finish_reported_once(self):
        with contextlib.redirect_stdout(io.StringIO()) as output:
            self.session.event("status", self.status("PLAYING"))
            finished = self.status("IDLE", reason="FINISHED")
            self.session.event("status", finished)
            self.session.event("status", finished)
        messages = [json.loads(line) for line in output.getvalue().splitlines()]
        self.assertEqual([m["state"] for m in messages], ["PLAYING", "finished"])
        self.assertIsNone(self.session.server.media)

    def test_external_takeover_disconnects(self):
        self.session.seen = True
        with self.assertRaises(ConnectionError):
            self.session.event("status", self.status("PLAYING", "http://other/video"))

    def test_stop_before_launch_never_submits_video(self):
        controller = Mock()
        controller.status.content_id = None
        self.session.cast = Mock(media_controller=controller)
        self.session.stop()
        self.session.event("launched", ("load-1", {"path": "private.mp4"}, True))
        controller.play_media.assert_not_called()
        self.session.cast.quit_app.assert_not_called()

    def test_stop_after_load_sent_before_status_cancels_receiver(self):
        controller = Mock()
        controller.status.content_id = "old-content"
        self.session.cast = Mock(media_controller=controller)
        self.session.submitted = True
        self.session.stop()
        self.session.cast.quit_app.assert_called_once_with(timeout=2)
        self.assertIsNone(self.session.item)
        self.assertIsNone(self.session.server.media)

    def test_late_failure_cannot_stop_new_cue(self):
        with contextlib.redirect_stdout(io.StringIO()) as output:
            self.session.item = "load-2"
            self.session.event("load_result", ("load-1", False, {"type": "LOAD_FAILED"}))
        self.assertEqual(output.getvalue(), "")
        self.assertEqual(self.session.item, "load-2")

    def test_seek_preserves_pause(self):
        controller = Mock()
        controller.status.media_session_id = 42
        controller.status.player_state = "PAUSED"
        self.session.cast = Mock(media_controller=controller)
        self.session.command({"op": "seek", "position": 12, "paused": True})
        payload = controller.send_message.call_args.args[0]
        self.assertEqual(payload["resumeState"], "PLAYBACK_PAUSE")
        self.assertEqual(payload["currentTime"], 12)
        self.assertEqual(payload["mediaSessionId"], 42)

    def test_launch_ack_waits_for_media_namespace(self):
        controller = Mock(is_active=False)
        self.session.cast = Mock(media_controller=controller)
        event = ("load-1", {"path": "demo.mp4"}, True)
        self.session.event("launched", event)
        controller.play_media.assert_not_called()
        self.assertEqual(self.session.pending_launch, event)
        self.session.stop()
        controller.is_active = True
        self.session.event("launched", event)
        controller.play_media.assert_not_called()

    def test_load_command_preserves_start_and_pause(self):
        controller = Mock()
        self.session.cast = Mock(media_controller=controller)
        self.session.event("launched", ("load-1", {"path": "demo.mp4", "start": 12, "paused": True}, True))
        args, kwargs = controller.play_media.call_args
        self.assertEqual(args, ("http://local/secret", "video/mp4"))
        self.assertEqual(kwargs["current_time"], 12)
        self.assertFalse(kwargs["autoplay"])
        # The callback captures load-1 even after a newer cue is selected.
        self.session.item = "load-2"
        kwargs["callback_function"](False, {"type": "LOAD_FAILED"})
        kind, value = self.session.events.get_nowait()
        self.assertEqual((kind, value[0]), ("load_result", "load-1"))

    def test_initial_idle_does_not_finish_loading(self):
        with patch.object(driver, "emit") as emit:
            self.session.event("status", self.status("IDLE", reason="FINISHED"))
        emit.assert_not_called()
        self.assertEqual(self.session.item, "load-1")

    def test_terminal_status_clears_media_and_reports_receiver_rejection(self):
        for reason, state, seen in (("ERROR", "error", False), ("CANCELLED", "stopped", True)):
            with self.subTest(reason=reason):
                self.session.item = "load-1"
                self.session.url = "http://local/secret"
                self.session.server.media = True
                self.session.seen = seen
                self.session.loading = 123
                self.session.submitted = True
                with patch.object(driver, "emit") as emit:
                    self.session.event("status", self.status("IDLE", reason=reason))
                    self.session.event("status", self.status("IDLE", reason=reason))
                self.assertEqual(emit.call_args_list[0].kwargs["state"], state)
                self.assertEqual(emit.call_count, 2 if state == "error" else 1)
                self.assertIsNone(self.session.item)
                self.assertIsNone(self.session.server.media)
                self.assertFalse(self.session.submitted)
                self.assertEqual(self.session.loading, 0)

    def test_blocked_receiver_is_told_from_a_rejected_video(self):
        def failure(**state):
            self.session.item, self.session.url = "load-1", "http://local/secret"
            self.session.submitted = state.get("submitted", True)
            self.session.server.reached = state.get("reached", False)
            messages = []
            with patch.object(driver, "emit") as emit, \
                    patch.object(castserver.shutil, "which", return_value=state.get("ufw")):
                if state.get("status"):
                    self.session.event("status", self.status("IDLE", reason="ERROR"))
                else:
                    self.session.event("load_result", ("load-1", False, {"type": "LOAD_FAILED"}))
                messages = [call.kwargs["message"] for call in emit.call_args_list if call.args[0] == "error"]
            self.assertEqual(len(messages), 1)
            return messages[0]

        self.session.cast = Mock()
        for status in (False, True):
            with self.subTest(status=status):
                self.assertIn("sudo ufw allow 45001/tcp", failure(status=status, ufw="/usr/bin/ufw"))
                self.assertIn("Allow incoming TCP port 45001.", failure(status=status))
                # It came for the video, so the video is what it could not play.
                self.assertNotIn("firewall", failure(status=status, reached=True, ufw="/usr/bin/ufw"))
        # The receiver app never opened: it had nothing to fetch yet.
        self.assertNotIn("firewall", failure(submitted=False, ufw="/usr/bin/ufw"))

    def test_connection_loss_does_not_resume_automatically(self):
        with self.assertRaises(ConnectionError):
            self.session.event("lost", None)


class DiscoveryTests(unittest.TestCase):
    def setUp(self):
        self.library = Mock()
        self.browser = self.library.CastBrowser.return_value
        self.session = driver.CastSession(self.library, queue.Queue())

    def test_only_video_receivers_are_advertised(self):
        video = SimpleNamespace(uuid=UUID(int=1), friendly_name="Living room", cast_type="cast")
        unnamed = SimpleNamespace(uuid=UUID(int=2), friendly_name=None, cast_type="cast")
        audio = SimpleNamespace(uuid=UUID(int=3), friendly_name="Speaker", cast_type="audio")
        unknown = SimpleNamespace(uuid=UUID(int=4), cast_type=None)
        self.browser.devices = dict(enumerate([video, unnamed, audio, unknown]))
        self.library.get_cast_type.return_value = SimpleNamespace(
            uuid=unknown.uuid, friendly_name="Group", cast_type="group")
        with patch.object(driver.time, "sleep"), patch.object(driver, "emit") as emit:
            self.session.command({"op": "discover"})
        emit.assert_called_once_with("devices", devices=[
            {"id": str(video.uuid), "label": "Living room"},
            {"id": str(unnamed.uuid), "label": str(unnamed.uuid)}])
        self.library.get_cast_type.assert_called_once_with(unknown, self.library.create_zeroconf.return_value)
        self.browser.start_discovery.assert_called_once_with()
        self.browser.stop_discovery.assert_called_once_with()
        self.library.create_zeroconf.return_value.close.assert_called_once_with()

    def test_empty_discovery_is_successful(self):
        self.browser.devices = {}
        with patch.object(driver.time, "sleep"), patch.object(driver, "emit") as emit:
            self.session.command({"op": "discover"})
        emit.assert_called_once_with("devices", devices=[])

    def test_discovery_failure_releases_resources(self):
        self.browser.devices = {1: SimpleNamespace(cast_type=None)}
        self.library.get_cast_type.side_effect = RuntimeError("lookup failed")
        with patch.object(driver.time, "sleep"), self.assertRaisesRegex(RuntimeError, "lookup failed"):
            self.session.command({"op": "discover"})
        self.browser.stop_discovery.assert_called_once_with()
        self.library.create_zeroconf.return_value.close.assert_called_once_with()


class ConnectionTests(unittest.TestCase):
    def test_connect_registers_listeners_and_serves_on_lan_interface(self):
        library, cast, browser = Mock(), Mock(), Mock()
        cast.cast_info.host = "10.0.0.30"
        library.get_listed_chromecasts.return_value = ([cast], browser)
        session = driver.CastSession(library, queue.Queue())
        adapters = [SimpleNamespace(name="eth0", ips=[SimpleNamespace(ip="10.0.0.100", network_prefix=24)])]
        ifaddr = SimpleNamespace(get_adapters=lambda: adapters)
        with patch.dict("sys.modules", ifaddr=ifaddr), patch.dict("os.environ", BEAM_CAST_PORT="45001"), \
                patch.object(castserver, "MediaServer") as server, patch.object(castserver.threading, "Thread") as thread, \
                patch.object(driver, "emit") as emit:
            session.command({"op": "connect", "id": str(UUID(int=1))})
        library.get_listed_chromecasts.assert_called_once_with(
            uuids=[UUID(int=1)], discovery_timeout=8, tries=1, timeout=5)
        cast.wait.assert_called_once_with(timeout=10)
        cast.media_controller.register_status_listener.assert_called_once_with(session)
        cast.register_connection_listener.assert_called_once_with(session)
        server.assert_called_once_with(("10.0.0.100", 45001), on_link=True, interface="eth0")
        thread.assert_called_once_with(target=server.return_value.serve_forever, daemon=True)
        thread.return_value.start.assert_called_once_with()
        emit.assert_called_once_with("connected", fixedVolume=False)
        session.close()
        server.return_value.shutdown.assert_called_once_with()
        server.return_value.server_close.assert_called_once_with()
        cast.disconnect.assert_called_once_with(timeout=1)
        browser.stop_discovery.assert_called_once_with()

    def test_fixed_volume_receiver_is_reported_and_never_adjusted(self):
        library, cast = Mock(), Mock()
        cast.cast_info.host = "10.0.0.30"
        cast.status.volume_control_type = "fixed"
        library.get_listed_chromecasts.return_value = ([cast], Mock())
        session = driver.CastSession(library, queue.Queue())
        ifaddr = SimpleNamespace(get_adapters=lambda: [])
        with patch.dict("sys.modules", ifaddr=ifaddr), patch.object(castserver, "MediaServer"), \
                patch.object(castserver.threading, "Thread"), patch.object(driver, "emit") as emit, \
                patch.object(castserver, "local_address", return_value=("10.0.0.100", False)):
            session.command({"op": "connect", "id": str(UUID(int=1))})
            session.command({"op": "volume", "volume": 35, "muted": True})
        emit.assert_called_once_with("connected", fixedVolume=True)
        cast.set_volume.assert_not_called()
        cast.set_volume_muted.assert_not_called()

    def test_missing_receiver_does_not_connect(self):
        library = Mock()
        library.get_listed_chromecasts.return_value = ([], Mock())
        session = driver.CastSession(library, queue.Queue())
        with patch.object(driver, "emit") as emit, self.assertRaisesRegex(RuntimeError, "Receiver not found"):
            session.command({"op": "connect", "id": str(UUID(int=1))})
        emit.assert_not_called()
        self.assertIsNone(session.cast)
        session.close()
        session.browser.stop_discovery.assert_called_once_with()


class PlaybackTests(unittest.TestCase):
    def setUp(self):
        self.session = driver.CastSession(None, queue.Queue())
        self.session.cast = Mock()
        self.controller = self.session.cast.media_controller
        self.session.server = Mock(server_address=("10.0.0.100", 45000))
        self.session.server.publish.return_value = "/private-token"

    def play(self, **values):
        request = dict(op="play", id="load-1", path="/private/movie.mp4", **values)
        self.session.command(request)
        return request

    def test_play_publishes_only_requested_file_and_defers_load_until_launch(self):
        request = self.play(start=15, paused=True, title="Movie")
        self.session.server.publish.assert_called_once_with("/private/movie.mp4")
        self.assertEqual(self.session.url, "http://10.0.0.100:45000/private-token")
        self.controller.play_media.assert_not_called()
        self.controller.launch.call_args.kwargs["callback_function"](True, {})
        kind, value = self.session.events.get_nowait()
        self.assertEqual((kind, value), ("launched", ("load-1", request, True)))
        self.session.event(kind, value)
        self.controller.play_media.assert_called_once()
        kwargs = self.controller.play_media.call_args.kwargs
        self.assertEqual((kwargs["title"], kwargs["current_time"], kwargs["autoplay"]), ("Movie", 15, False))
        self.assertEqual(kwargs["stream_type"], "BUFFERED")

    def test_stream_is_loaded_as_hls(self):
        request = dict(op="play", id="load-1", path="/cache/copy.stream/index.m3u8")
        self.session.command(request)
        self.session.event("launched", ("load-1", request, True))
        self.assertEqual(self.controller.play_media.call_args.args[1], "application/vnd.apple.mpegurl")
        self.assertEqual(self.controller.play_media.call_args.kwargs["current_time"], 0)

    def test_failed_load_revokes_media_and_reports_error_for_current_item(self):
        for success, response in ((False, None), (True, {"type": "LOAD_FAILED"}),
                                  (True, {"type": "LOAD_CANCELLED"}), (True, {"type": "INVALID_REQUEST"})):
            with self.subTest(success=success, response=response):
                self.play()
                with patch.object(driver, "emit") as emit:
                    self.session.event("load_result", ("load-1", success, response))
                self.assertEqual(emit.call_args_list[0].args, ("error",))
                self.assertEqual(emit.call_args_list[1].kwargs, {"id": "load-1", "state": "error"})
                self.assertIsNone(self.session.item)
                self.assertIsNone(self.session.url)
                self.assertIsNone(self.session.server.media)
                self.assertFalse(self.session.loading)

    def test_failed_launch_never_loads_media(self):
        request = self.play()
        with patch.object(driver, "emit"):
            self.session.event("launched", ("load-1", request, False))
        self.controller.play_media.assert_not_called()
        self.assertIsNone(self.session.item)

    def test_successful_load_ack_does_not_claim_playback_before_status(self):
        self.play()
        with patch.object(driver, "emit") as emit:
            self.session.event("load_result", ("load-1", True, {}))
        emit.assert_not_called()
        self.assertEqual(self.session.item, "load-1")
        self.assertTrue(self.session.loading)

    def test_pause_resume_and_volume(self):
        self.session.command({"op": "pause", "paused": True})
        self.controller.pause.assert_called_once_with()
        self.controller.play.assert_not_called()
        self.session.command({"op": "pause", "paused": False})
        self.controller.play.assert_called_once_with()
        self.session.command({"op": "volume", "volume": 35, "muted": True})
        self.session.cast.set_volume.assert_called_once_with(0.35)
        self.session.cast.set_volume_muted.assert_called_once_with(True)

    def test_seek_uses_explicit_intent_or_current_receiver_state(self):
        self.controller.status.media_session_id = 42
        for state, override, expected in (("PAUSED", {}, "PLAYBACK_PAUSE"),
                                          ("PLAYING", {}, "PLAYBACK_START"),
                                          ("PAUSED", {"paused": False}, "PLAYBACK_START"),
                                          ("PLAYING", {"paused": True}, "PLAYBACK_PAUSE")):
            with self.subTest(state=state, override=override):
                self.controller.status.player_state = state
                self.session.command(dict(op="seek", position=9, **override))
                self.controller.send_message.assert_called_with(
                    {"type": "SEEK", "mediaSessionId": 42, "currentTime": 9, "resumeState": expected},
                    inc_session_id=True)

    def test_stop_owns_only_our_receiver_content_and_is_idempotent(self):
        self.play()
        self.controller.status.content_id = self.session.url
        self.session.stop()
        self.session.stop()
        self.controller.stop.assert_called_once_with(timeout=2)
        self.session.cast.quit_app.assert_not_called()
        self.assertIsNone(self.session.server.media)

    def test_close_releases_resources_even_if_receiver_stop_fails(self):
        self.play()
        self.controller.status.content_id = self.session.url
        self.controller.stop.side_effect = ConnectionError("receiver gone")
        self.session.browser = Mock()
        self.session.close()
        self.session.server.shutdown.assert_called_once_with()
        self.session.server.server_close.assert_called_once_with()
        self.session.cast.disconnect.assert_called_once_with(timeout=1)
        self.session.browser.stop_discovery.assert_called_once_with()

    def test_connection_callbacks_queue_only_terminal_states(self):
        for state in ("CONNECTED", "CONNECTING", "DISCONNECTED", "LOST", "FAILED"):
            with self.subTest(state=state):
                self.session.new_connection_status(SimpleNamespace(status=state))
                if state in ("DISCONNECTED", "LOST", "FAILED"):
                    self.assertEqual(self.session.events.get_nowait(), ("lost", None))
                else:
                    self.assertTrue(self.session.events.empty())


if __name__ == "__main__":
    unittest.main()
