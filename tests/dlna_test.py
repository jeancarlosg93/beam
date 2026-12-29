"""Offline DLNA tests: a TV made of a small HTTP server, on loopback only.

It can be as awkward as real ones are: refuse what comes too early, count its
volume to 30, keep quiet about its position, or play somebody else's video.
"""
import http.client
import io
import json
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from socketserver import BaseServer
from pathlib import Path
import re
import socket
import sys
import tempfile
import threading
import time
from types import SimpleNamespace
import unittest
from unittest.mock import patch
from xml.etree import ElementTree

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))
import castserver
import dlna

SERVICE = "urn:schemas-upnp-org:service:%s:1"


class Tv(ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self):
        super().__init__(("127.0.0.1", 0), TvHandler)
        self.location = "http://127.0.0.1:%d/tv/description.xml" % self.server_address[1]
        self.name, self.base, self.maximum = "Living &amp; room", "", 30
        self.services = ["AVTransport", "RenderingControl", "ConnectionManager"]
        self.sink = "http-get:*:video/mp4:*,http-get:*:application/vnd.apple.mpegurl:*"
        self.calls, self.refuse = [], {}
        self.state, self.status, self.uri, self.metadata = "NO_MEDIA_PRESENT", "OK", "", ""
        self.position, self.duration, self.volume = "0:00:00", "0:01:00", 9
        self.muted, self.mutes = "0", True
        threading.Thread(target=self.serve_forever, args=(0.01,), daemon=True).start()

    def close(self):
        self.shutdown()
        self.server_close()

    def names(self):
        return [name for name, _ in self.calls if not name.startswith("Get")]

    def fetch(self):
        """What a TV does before it plays."""
        parts = dlna.urlsplit(self.uri)
        connection = http.client.HTTPConnection(parts.hostname, parts.port)
        connection.request("GET", parts.path, headers={"Range": "bytes=0-3"})
        response = connection.getresponse()
        result = response.status, dict(response.getheaders()), response.read()
        connection.close()
        return result

    def do(self, action, values):
        self.calls.append((action, values))
        refusals = self.refuse.get(action)
        if refusals:
            return refusals.pop(0)
        if action == "SetAVTransportURI":
            self.uri, self.metadata = values["CurrentURI"], values["CurrentURIMetaData"]
        elif action in ("Play", "Pause", "Stop"):
            self.state = {"Play": "PLAYING", "Pause": "PAUSED_PLAYBACK", "Stop": "STOPPED"}[action]
        elif action == "Seek":
            self.position = values["Target"]
        elif action == "GetTransportInfo":
            return {"CurrentTransportState": self.state, "CurrentTransportStatus": self.status}
        elif action == "GetPositionInfo":
            return {"TrackURI": self.uri, "RelTime": self.position, "TrackDuration": self.duration}
        elif action == "GetVolume":
            return {"CurrentVolume": self.volume}
        elif action == "SetVolume":
            self.volume = int(values["DesiredVolume"])
        elif action == "SetMute":
            self.muted = values["DesiredMute"] if self.mutes else "0"
        elif action == "GetMute":
            return {"CurrentMute": self.muted}
        elif action == "GetProtocolInfo":
            return {"Sink": self.sink}
        return {}


class TvHandler(BaseHTTPRequestHandler):
    def log_message(self, *_args):
        pass

    def answer(self, status, content):
        self.send_response(status)
        self.send_header("Content-Length", str(len(content.encode())))
        self.end_headers()
        self.wfile.write(content.encode())

    def do_GET(self):
        tv = self.server
        if self.path == "/tv/volume.xml":
            self.answer(200, '<scpd xmlns="urn:schemas-upnp-org:service-1-0"><serviceStateTable><stateVariable>'
                             "<name>Volume</name><allowedValueRange><minimum>0</minimum>"
                             f"<maximum>{tv.maximum}</maximum></allowedValueRange></stateVariable></serviceStateTable></scpd>")
            return
        services = "".join(f"<service><serviceType>{SERVICE % name}</serviceType><SCPDURL>volume.xml</SCPDURL>"
                           f"<controlURL>/control/{name}</controlURL></service>" for name in tv.services)
        # The renderer may be a part of a larger device.
        self.answer(200, f'<?xml version="1.0"?><root xmlns="urn:schemas-upnp-org:device-1-0">{tv.base}<device>'
                         "<UDN>uuid:tv</UDN><friendlyName>Box</friendlyName><deviceList><device><UDN>uuid:renderer</UDN>"
                         f"<friendlyName>{tv.name}</friendlyName><serviceList>{services}</serviceList>"
                         "</device></deviceList></device></root>")

    def do_POST(self):
        body = ElementTree.fromstring(self.rfile.read(int(self.headers["Content-Length"])))
        call = body[0][0]
        service, action = call.tag[1:].split("}")
        assert self.headers["SOAPACTION"] == f'"{service}#{action}"'
        assert self.path == "/control/" + service.split(":")[-2]
        result = self.server.do(action, {value.tag: value.text or "" for value in call})
        if isinstance(result, int):
            self.answer(500, '<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body><s:Fault><detail>'
                             '<UPnPError xmlns="urn:schemas-upnp-org:control-1-0">'
                             f"<errorCode>{result}</errorCode><errorDescription>No</errorDescription></UPnPError></detail>"
                             "</s:Fault></s:Body></s:Envelope>")
            return
        values = "".join(f"<{name}>{dlna.escape(str(value))}</{name}>" for name, value in result.items())
        self.answer(200, '<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body>'
                         f'<u:{action}Response xmlns:u="{service}">{values}</u:{action}Response></s:Body></s:Envelope>')


class TvTests(unittest.TestCase):
    def setUp(self):
        self.tv = Tv()
        self.addCleanup(self.tv.close)
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "film.mp4"
        self.path.write_bytes(b"0123456789")
        self.said = []
        for module in (dlna, castserver):
            patched = patch.object(module, "emit", lambda event, **values: self.said.append(dict(event=event, **values)))
            patched.start()
            self.addCleanup(patched.stop)
        for patched in (patch.dict("os.environ", BEAM_CAST_PORT="0"),
                        patch.object(castserver.MediaServer, "serve_forever",
                                     lambda server: BaseServer.serve_forever(server, 0.01))):  # Closes at once.
            patched.start()
            self.addCleanup(patched.stop)


class DescriptionTests(TvTests):
    def test_renderer_inside_another_device(self):
        device = dlna.Renderer(self.tv.location)
        self.assertEqual((device.id, device.label, device.host), ("uuid:renderer", "Living & room", "127.0.0.1"))
        self.assertEqual(device.highest_volume(), 30)
        self.assertTrue(device.plays_streams())
        for sink in ("http-get:*:video/mp4:*", "http-get:*:audio/mpegurl:*,http-get:*:audio/x-mpegurl:*"):
            self.tv.sink = sink
            self.assertFalse(device.plays_streams())
        self.tv.sink = "http-get:*:application/x-mpegURL:*"
        self.assertTrue(device.plays_streams())

    def test_only_the_device_itself_is_spoken_to(self):
        self.tv.base = "<URLBase>http://192.0.2.1:9/</URLBase>"
        device = dlna.Renderer(self.tv.location)
        self.assertEqual(device.services["AVTransport"].control,
                         "http://127.0.0.1:%d/control/AVTransport" % self.tv.server_address[1])

    def test_what_cannot_play_video_is_no_renderer(self):
        self.tv.services = ["RenderingControl", "ConnectionManager"]
        with self.assertRaisesRegex(ValueError, "Not a renderer"):
            dlna.Renderer(self.tv.location)

    def test_suspicious_answers_are_refused(self):
        with self.assertRaisesRegex(ValueError, "document type"):
            dlna.parse(b'<!DOCTYPE x [<!ENTITY a "b">]><x>&a;</x>')
        self.tv.name = "x" * dlna.ANSWER_LIMIT
        with self.assertRaisesRegex(ValueError, "too long"):
            dlna.Renderer(self.tv.location)


class SearchTests(TvTests):
    def setUp(self):
        super().setUp()
        self.ssdp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.addCleanup(self.ssdp.close)
        self.ssdp.bind(("127.0.0.1", 0))
        self.locations = [self.tv.location]
        threading.Thread(target=self.respond, daemon=True).start()
        adapters = [SimpleNamespace(name="any", ips=[SimpleNamespace(ip="0.0.0.0", network_prefix=32)])]
        for patched in (patch.object(dlna, "SSDP", self.ssdp.getsockname()), patch.object(dlna, "SEARCH_TIME", 0.4),
                        patch.object(dlna, "network_adapters", lambda: adapters)):
            patched.start()
            self.addCleanup(patched.stop)

    def respond(self):
        while True:
            try:
                question, sender = self.ssdp.recvfrom(4096)
            except OSError:
                return
            assert question.startswith(b"M-SEARCH * HTTP/1.1\r\n") and question.endswith(b"\r\n\r\n")
            self.ssdp.sendto(b"HTTP/1.1 200 OK\r\nEXT:\r\n\r\n", sender)
            for location in self.locations:
                self.ssdp.sendto(f"HTTP/1.1 200 OK\r\nLocation: {location}\r\nST: x\r\n\r\n".encode(), sender)

    def test_finds_each_tv_once(self):
        self.locations += [self.tv.location, "http://192.0.2.1/elsewhere.xml", "http://127.0.0.1:9/gone.xml"]
        dlna.DlnaSession().command({"op": "discover"})
        self.assertEqual(self.said, [dict(event="devices", devices=[dict(id="uuid:renderer", label="Living & room")])])

    def test_equal_names_are_told_apart(self):
        devices = {i: SimpleNamespace(id=i, label=label, host=f"10.0.0.{i}")
                   for i, label in enumerate(("TV", "attic", "TV"))}
        with patch.object(dlna, "search", lambda: devices):
            dlna.DlnaSession().command({"op": "discover"})
        self.assertEqual([d["label"] for d in self.said[0]["devices"]], ["attic", "TV (10.0.0.0)", "TV (10.0.0.2)"])

    def test_nothing_found_says_what_to_do(self):
        self.locations = []
        for ufw, remedy in (("/usr/bin/ufw", True), (None, False)):
            self.said.clear()
            with patch.object(dlna.shutil, "which", return_value=ufw):
                dlna.DlnaSession().command({"op": "discover"})
            self.assertEqual(self.said[0], dict(event="devices", devices=[]))
            self.assertIn("No TV found", self.said[1]["message"])
            self.assertEqual("sudo ufw allow" in self.said[1]["message"], remedy)

    def test_connects_without_a_search_before(self):
        session = dlna.DlnaSession()
        self.addCleanup(session.close)
        session.command({"op": "connect", "id": "uuid:renderer"})
        self.assertEqual(self.said, [dict(event="connected", streams=True, fixedVolume=False, volume=30)])
        with self.assertRaisesRegex(RuntimeError, "Receiver not found"):
            dlna.DlnaSession().command({"op": "connect", "id": "uuid:other"})


class PlaybackTests(TvTests):
    def setUp(self):
        super().setUp()
        self.session = self.connect()

    def connect(self):
        session = dlna.DlnaSession()
        self.addCleanup(session.close)
        device = dlna.Renderer(self.tv.location)
        session.known = {device.id: device}
        session.command({"op": "connect", "id": device.id})
        self.connected = self.said.pop()
        self.tv.calls.clear()
        return session

    def play(self, fetch=True, **values):
        self.session.command({"op": "play", "id": "1", "path": str(self.path), "title": "Film", "start": 0,
                              "duration": 60, "paused": False, **values})
        if fetch:
            self.assertEqual(self.tv.fetch()[0], 206)

    def look(self, later=1.0):
        """The next question to the TV, as if this many seconds had passed."""
        s = self.session
        s.asked = 0
        s.loading -= later if s.loading else 0
        s.positioned -= later
        for name in ("hold", "held", "sought", "trying"):
            setattr(s, name, getattr(s, name) - later if getattr(s, name) else 0)
        self.said.clear()
        s.tick()
        return [event for event in self.said if event["event"] == "status"]

    def states(self):
        return [event["state"] for event in self.look()]

    def test_play_describes_and_serves_only_this_video(self):
        self.play(title="Café <1> & \x00“2”")
        self.assertEqual(self.tv.names(), ["SetAVTransportURI", "Play"])
        item = ElementTree.fromstring(self.tv.metadata)[0]
        self.assertEqual(item.findtext("{*}title"), "Café <1> & “2”")
        res = item.find("{*}res")
        self.assertEqual((res.text, res.get("size"), res.get("duration")), (self.tv.uri, "10", "0:01:00.000"))
        self.assertTrue(res.get("protocolInfo").startswith("http-get:*:video/mp4:DLNA.ORG_OP=01;"))
        status, headers, content = self.tv.fetch()
        self.assertEqual((status, content), (206, b"0123"))
        self.assertEqual(headers["transferMode.dlna.org"], "Streaming")
        self.assertIn("DLNA.ORG_OP=01", headers["contentFeatures.dlna.org"])
        self.assertEqual(self.look(), [dict(event="status", id="1", state="PLAYING", position=0, duration=60)])
        self.session.command({"op": "stop"})
        self.assertEqual(self.tv.names()[-1], "Stop")
        self.assertEqual(self.tv.fetch()[0], 404)

    def test_the_previous_video_is_not_taken_for_this_one(self):
        self.play(fetch=False)
        self.assertEqual(self.states(), [])  # It says PLAYING, but has not come for the file.
        self.tv.state = "STOPPED"
        self.assertEqual(self.states(), [])
        self.tv.state = "TRANSITIONING"
        self.tv.fetch()
        self.assertEqual(self.states(), [])
        self.tv.state = "PLAYING"
        self.assertEqual(self.states(), ["PLAYING"])

    def test_tv_that_has_to_be_stopped_first(self):
        self.tv.refuse["SetAVTransportURI"] = [705]
        self.play()
        self.assertEqual(self.tv.names(), ["SetAVTransportURI", "Stop", "SetAVTransportURI", "Play"])

    def test_tv_that_is_not_ready_to_play_at_once(self):
        self.tv.refuse["Play"] = [701, 701]
        self.play()
        self.tv.state = "STOPPED"
        self.assertEqual(self.states(), [])
        self.assertEqual(self.states(), ["PLAYING"])
        self.assertEqual(self.tv.names().count("Play"), 3)

    def test_refused_video(self):
        self.tv.refuse["Play"] = [714]
        with self.assertRaisesRegex(dlna.UpnpError, r"No \(714\)"):
            self.play()
        self.tv.refuse["Play"] = [701, 714]
        self.play()
        self.assertEqual(self.states(), ["error"])
        self.assertIn("refused", self.said[0]["message"])
        self.assertIsNone(self.session.item)

    def test_video_the_tv_cannot_play(self):
        self.play()
        self.tv.state, self.tv.status = "STOPPED", "ERROR_OCCURRED"
        self.assertEqual(self.states(), ["error"])
        self.assertIn("cannot play", self.said[0]["message"])

    def test_loading_gives_up(self):
        for fetch, reason in ((False, "could not reach this computer"), (True, "did not start")):
            self.play(fetch=fetch)
            self.tv.state = "TRANSITIONING"
            self.assertEqual([event["state"] for event in self.look(dlna.LOAD_TIME + 1)], ["error"])
            self.assertIn(reason, self.said[0]["message"])

    def test_starts_later_and_held(self):
        self.tv.refuse["Seek"] = [710]
        self.play(start=20.7, paused=True)
        self.assertEqual(self.states(), [])  # Too early for this TV.
        self.assertEqual(self.look()[0], dict(event="status", id="1", state="PAUSED", position=20.7, duration=60))
        # Only what has arrived is held: a pause in between may get lost.
        self.assertEqual(self.tv.names()[-3:], ["Play", "Seek", "Seek"])
        self.assertEqual(self.tv.position, "0:00:20")
        self.tv.position = "0:00:03"
        self.assertEqual(self.look()[0]["position"], 20.7)
        self.assertEqual(self.tv.state, "PLAYING")
        self.tv.position = "0:00:21"
        self.assertEqual(self.look()[0], dict(event="status", id="1", state="PAUSED", position=21, duration=60))
        self.assertEqual(self.tv.calls[-1], ("Pause", {"InstanceID": "0"}))
        self.tv.state = "PLAYING"  # It forgot.
        self.assertEqual(self.states(), ["PAUSED"])
        self.assertEqual(self.tv.state, "PAUSED_PLAYBACK")

    def test_tv_that_cannot_start_later_plays_all_the_same(self):
        self.tv.refuse["Seek"] = [710] * 9
        self.play(start=20)
        self.assertEqual(self.states(), [])
        self.assertEqual([event["state"] for event in self.look(10)], ["PLAYING"])
        self.assertIn("cannot go to another place", self.said[0]["message"])

    def test_growing_stream_starts_at_its_beginning(self):
        folder = Path(self.temp.name) / "copy.stream"
        folder.mkdir()
        (folder / "index.m3u8").write_text("#EXTM3U\n#EXTINF:4,\nindex0.ts\n")
        self.play(path=str(folder / "index.m3u8"))
        self.assertTrue(self.tv.uri.endswith("/index.m3u8"))
        self.assertIn("application/vnd.apple.mpegurl", self.tv.metadata)
        self.assertNotIn("size=", self.tv.metadata)
        connection = http.client.HTTPConnection(*self.session.server.server_address)
        connection.request("GET", dlna.urlsplit(self.tv.uri).path)
        self.assertEqual(connection.getresponse().read(),
                         b"#EXTM3U\n#EXT-X-START:TIME-OFFSET=0\n#EXTINF:4,\nindex0.ts\n")
        connection.close()
        self.tv.position = "0:00:12"  # It went for the live end nevertheless.
        self.assertEqual(self.look()[0]["position"], 0)
        self.assertEqual(self.tv.position, "0:00:00")

    def test_pause_resume_and_seek(self):
        self.play()
        self.look()
        self.session.command({"op": "pause", "paused": True})
        self.assertEqual(self.states(), ["PAUSED"])
        self.session.command({"op": "seek", "position": 3725.9, "paused": True})
        self.assertEqual(self.tv.calls[-1], ("Seek", {"InstanceID": "0", "Unit": "REL_TIME", "Target": "1:02:05"}))
        self.tv.state = "PLAYING"  # As many TVs do after a seek.
        self.assertEqual(self.states(), ["PAUSED"])
        self.assertEqual(self.tv.state, "PAUSED_PLAYBACK")
        self.session.command({"op": "pause", "paused": False})
        self.assertEqual(self.states(), ["PLAYING"])
        self.assertEqual(self.states(), ["PLAYING"])

    def test_tv_that_moves_only_while_it_plays(self):
        """Kodi refuses this while it is paused."""
        self.play()
        self.look()
        self.session.command({"op": "pause", "paused": True})
        self.tv.position = "0:00:30"
        self.look()
        self.tv.refuse["Seek"] = [501]
        self.session.command({"op": "seek", "position": 10, "paused": True})
        self.assertEqual(self.tv.state, "PLAYING")
        self.session.command({"op": "seek", "position": 12, "paused": True})  # Changed their mind.
        self.assertEqual(self.look(), [dict(event="status", id="1", state="PAUSED", position=12, duration=60)])
        self.assertEqual(self.tv.position, "0:00:12")
        self.assertEqual(self.states(), ["PAUSED"])
        self.assertEqual(self.tv.names()[-3:], ["Play", "Seek", "Pause"])
        self.look(6)
        self.assertEqual((self.states(), self.tv.state), (["PAUSED"], "PAUSED_PLAYBACK"))
        self.session.command({"op": "pause", "paused": False})
        self.assertEqual(self.states(), ["PLAYING"])
        self.tv.refuse["Seek"] = [501]
        with self.assertRaises(dlna.UpnpError):
            self.session.command({"op": "seek", "position": 10, "paused": False})

    def test_paused_video_is_stopped_before_the_next(self):
        """gmediarender would resume it."""
        self.play()
        self.look()
        self.play()
        self.assertNotIn("Stop", self.tv.names())  # Another one replaces it without a gap.
        self.look()
        self.session.command({"op": "pause", "paused": True})
        self.look()
        self.play()
        self.assertEqual(self.tv.names()[-3:], ["Stop", "SetAVTransportURI", "Play"])

    def test_someone_resuming_with_the_remote_is_left_alone(self):
        self.play(paused=True)
        self.assertEqual(self.states(), ["PAUSED"])
        self.look(6)
        self.tv.state = "PLAYING"
        self.assertEqual(self.states(), ["PLAYING"])
        self.assertEqual(self.tv.state, "PLAYING")

    def test_pausing_while_it_loads(self):
        self.play()
        self.session.command({"op": "pause", "paused": True})
        self.assertNotIn("Pause", self.tv.names())
        self.assertEqual(self.states(), ["PAUSED"])

    def test_end_and_remote_control(self):
        for position, expected in (("0:00:58", ["finished"]), ("0:00:30", ["stopped"])):
            with self.subTest(position):
                self.tv.position, self.tv.duration = "0:00:00", "0:01:00"
                self.play()
                self.look()
                self.tv.position = position
                self.assertEqual(self.states(), ["PLAYING"])
                self.tv.state, self.tv.duration, self.tv.uri = "STOPPED", "0:00:00", ""
                self.assertEqual(self.states() or self.states(), expected)
                self.assertIsNone(self.session.server.media)
                self.assertEqual(self.states(), [])  # Said once.

    def test_a_short_stop_is_not_the_end(self):
        self.play()
        self.look()
        self.tv.state = "STOPPED"
        self.assertEqual(self.states(), [])
        self.tv.state = "PLAYING"
        self.assertEqual(self.states(), ["PLAYING"])
        self.tv.state = "STOPPED"
        self.assertEqual(self.states(), [])

    def test_tv_that_does_not_know_its_position(self):
        self.tv.position = self.tv.duration = "NOT_IMPLEMENTED"
        self.play()
        self.look()
        self.assertAlmostEqual(self.look(10)[0]["position"], 10, delta=0.5)
        self.assertEqual(self.said[0]["duration"], 60)
        self.session.command({"op": "pause", "paused": True})
        self.look(0)
        self.assertAlmostEqual(self.look(10)[0]["position"], 10, delta=0.5)

    def test_somebody_elses_video_is_left_alone(self):
        self.play()
        self.look()
        self.tv.uri = "http://10.0.0.9/theirs.mp4"
        self.session.asked = 0
        with self.assertRaisesRegex(dlna.Gone, "switched"):
            self.session.tick()
        self.session.close()
        self.assertNotIn("Stop", self.tv.names())

    def test_lost_tv(self):
        self.play()
        self.look()
        with patch.object(dlna, "fetch", side_effect=TimeoutError):
            self.assertEqual(self.states() + self.states(), [])
        self.assertEqual(self.states(), ["PLAYING"])  # It was only slow.
        with patch.object(dlna, "fetch", side_effect=TimeoutError):
            self.assertEqual(self.states() + self.states(), [])
            with self.assertRaisesRegex(dlna.Gone, "does not answer"):
                self.states()

    def test_volume_is_the_tvs_until_the_operator_changes_it(self):
        self.assertEqual((self.connected["volume"], self.connected["fixedVolume"]), (30, False))  # 9 of 30.
        self.session.command({"op": "volume", "volume": 30, "muted": False})
        self.assertEqual(self.tv.calls, [])
        self.session.command({"op": "volume", "volume": 50, "muted": True})
        self.assertEqual([call for call in self.tv.calls if call[0].startswith("Set")], [
            ("SetMute", {"InstanceID": "0", "Channel": "Master", "DesiredMute": "1"}),
            ("SetVolume", {"InstanceID": "0", "Channel": "Master", "DesiredVolume": "15"})])
        self.tv.calls.clear()
        self.session.command({"op": "volume", "volume": 50, "muted": True})
        self.assertEqual(self.tv.calls, [])
        self.session.close()
        self.assertEqual((self.tv.muted, self.tv.volume), ("0", 15))  # Not left without sound.

    def test_tv_that_cannot_be_muted_is_turned_down(self):
        """Kodi says yes to it, and goes on."""
        for refusals in ([], [401, 401]):
            with self.subTest(refusals):
                self.tv.mutes, self.tv.refuse["SetMute"] = False, refusals
                self.session.command({"op": "volume", "volume": 50, "muted": True})
                self.assertEqual(self.tv.volume, 0)
                self.session.command({"op": "volume", "volume": 40, "muted": True})
                self.assertEqual(self.tv.volume, 0)
                self.session.command({"op": "volume", "volume": 40, "muted": False})
                self.assertEqual(self.tv.volume, 12)

    def test_tv_without_volume_control(self):
        self.tv.services.remove("RenderingControl")
        self.session = self.connect()
        self.assertEqual(self.connected, dict(event="connected", streams=True, fixedVolume=True))
        self.session.command({"op": "volume", "volume": 80, "muted": True})
        self.assertEqual(self.tv.calls, [])


class HelperTests(unittest.TestCase):
    def test_times(self):
        for text, expected in (("0:01:02", 62), ("01:00:00.500", 3600.5), ("0:00:05.1/2", 5.1), ("12:34:56", 45296),
                               ("NOT_IMPLEMENTED", None), ("", None), (None, None)):
            self.assertEqual(dlna.seconds(text), expected)
        self.assertEqual([dlna.clock(s) for s in (0, 59.9, 3725, -1)], ["0:00:00", "0:00:59", "1:02:05", "0:00:00"])

    def test_own_networks(self):
        adapters = {ip.ip: ip.network_prefix for adapter in dlna.network_adapters() for ip in adapter.ips}
        self.assertEqual(adapters.get("127.0.0.1"), 8)

    def test_protocol_with_beam(self):
        lines = ['{"op":"nonsense"}', "garbage", '{"op":"play","id":"7","path":"/x"}', '{"op":"disconnect"}']
        output = io.StringIO()
        with patch.object(sys, "stdin", io.StringIO("\n".join(lines) + "\n")), patch.object(sys, "stdout", output):
            self.assertEqual(dlna.main(), 0)
        said = [json.loads(line) for line in output.getvalue().splitlines()]
        self.assertEqual([event["event"] for event in said], ["error", "error", "status", "disconnected"])
        self.assertEqual((said[2]["id"], said[2]["state"]), ("7", "error"))


if __name__ == "__main__":
    unittest.main()
