"""Beam's DLNA driver, for smart TVs and for receiver apps on a Fire TV.

castserver.py has the protocol with Beam. The TV is a UPnP MediaRenderer: it is found
with SSDP, told what to do with SOAP, and asked once a second how it is doing. This
needs nothing but Python itself.
"""
import fcntl
import http.client
import os
import queue
import re
import shutil
import socket
import struct
import sys
import threading
import time
from types import SimpleNamespace
from urllib.parse import urljoin, urlsplit
from xml.etree import ElementTree
from xml.sax.saxutils import escape, quoteattr

from castserver import emit, media_port, media_type, read_commands, serve_media, unreachable

SSDP = ("239.255.255.250", 1900)
# Some devices answer only for the device, some only for the service.
TARGETS = ("urn:schemas-upnp-org:device:MediaRenderer:1", "urn:schemas-upnp-org:service:AVTransport:1")
SEARCH_TIME = 4
ANSWER_LIMIT = 512 * 1024
# A TV may ask its viewers first whether this computer is allowed.
LOAD_TIME = 30
# "Not now": the video is not open yet, or the TV is busy with the previous one.
NOT_YET = (701, 705)
STATES = {"PLAYING": "PLAYING", "PAUSED_PLAYBACK": "PAUSED", "TRANSITIONING": "BUFFERING"}
# Streaming, background transfer, DLNA 1.5 and no stalling limit.
FLAGS = "DLNA.ORG_CI=0;DLNA.ORG_FLAGS=01700000000000000000000000000000"
TROUBLE = (OSError, http.client.HTTPException)


class UpnpError(Exception):
    """The TV understood the question and said no."""

    def __init__(self, code, text):
        super().__init__(f"{text or 'error'} ({code})")
        self.code = code


class Gone(Exception):
    """The TV is off, or busy with somebody else's video."""


def network_adapters():
    """This computer's IPv4 networks, in the shape of the ifaddr package."""
    adapters = []
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        def ask(request, name):
            answer = fcntl.ioctl(probe, request, struct.pack("256s", name.encode()[:15]))
            return socket.inet_ntoa(answer[20:24])

        for _, name in socket.if_nameindex():
            try:
                address, mask = ask(0x8915, name), ask(0x891B, name)  # SIOCGIFADDR, SIOCGIFNETMASK
            except OSError:
                continue  # Without an IPv4 address.
            prefix = bin(int.from_bytes(socket.inet_aton(mask), "big")).count("1")
            adapters.append(SimpleNamespace(name=name, ips=[SimpleNamespace(ip=address, network_prefix=prefix)]))
    return adapters


def fetch(url, timeout=4, method="GET", body=None, headers=None):
    """Status and content. Never through a proxy, elsewhere by redirect, or without end."""
    parts = urlsplit(url)
    connection = http.client.HTTPConnection(parts.hostname, parts.port or 80, timeout=timeout)
    try:
        connection.request(method, (parts.path or "/") + ("?" + parts.query if parts.query else ""),
                           body, headers or {})
        response = connection.getresponse()
        content = response.read(ANSWER_LIMIT + 1)
        if len(content) > ANSWER_LIMIT:
            raise ValueError("The answer is too long.")
        return response.status, content
    finally:
        connection.close()


def parse(content):
    if b"<!DOCTYPE" in content:
        raise ValueError("Unexpected document type.")
    return ElementTree.fromstring(content.strip(b"\0 \t\r\n"))


def text(element, name):
    return (element.findtext("{*}" + name) or "").strip()


class Renderer:
    """A device that can show a video, as its description says."""

    def __init__(self, location):
        self.location = location
        self.host = urlsplit(location).hostname
        status, content = fetch(location)
        if status != 200:
            raise ValueError(f"No description ({status}).")
        root = parse(content)
        base = text(root, "URLBase") or location
        for device in root.findall(".//{*}device"):
            self.services = {}
            for service in device.findall("{*}serviceList/{*}service"):
                kind = text(service, "serviceType")
                self.services[kind.split(":")[-2] if kind.count(":") > 1 else kind] = SimpleNamespace(
                    type=kind, control=self.url(base, text(service, "controlURL")),
                    description=self.url(base, text(service, "SCPDURL")))
            if "AVTransport" in self.services:
                self.id = text(device, "UDN") or location
                self.label = text(device, "friendlyName") or self.host
                return
        raise ValueError("Not a renderer.")

    def url(self, base, path):
        url = urljoin(base, path)
        if urlsplit(url).scheme != "http" or urlsplit(url).hostname != self.host:
            url = urljoin(self.location, urlsplit(url).path)  # Nothing but the device itself.
        return url

    def call(self, service, action, timeout=4, **arguments):
        """The answer's values by name."""
        if service not in self.services:
            raise UpnpError(401, "Not supported")
        service = self.services[service]
        if service.type.split(":")[-2] != "ConnectionManager":
            arguments = {"InstanceID": 0, **arguments}
        values = "".join(f"<{name}>{escape(str(value))}</{name}>" for name, value in arguments.items())
        status, content = fetch(
            service.control, timeout, "POST",
            ('<?xml version="1.0" encoding="utf-8"?>'
             '<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
             's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body>'
             f'<u:{action} xmlns:u="{service.type}">{values}</u:{action}></s:Body></s:Envelope>').encode(),
            {"Content-Type": 'text/xml; charset="utf-8"', "SOAPACTION": f'"{service.type}#{action}"',
             "User-Agent": "Linux UPnP/1.0 Beam/1.0"})
        try:
            root = parse(content)
        except (ElementTree.ParseError, ValueError):
            root = ElementTree.Element("empty")
        if status != 200:
            code = root.findtext(".//{*}errorCode") or ""
            raise UpnpError(int(code) if code.strip().isdigit() else status,
                            (root.findtext(".//{*}errorDescription") or "").strip())
        answer = root.find(f".//{{*}}{action}Response")
        return {} if answer is None else {value.tag.rpartition("}")[2]: (value.text or "").strip() for value in answer}

    def highest_volume(self):
        """TVs count to 100, or to something else."""
        try:
            for variable in parse(fetch(self.services["RenderingControl"].description)[1]).findall(".//{*}stateVariable"):
                if text(variable, "name") == "Volume":
                    return int(variable.findtext("{*}allowedValueRange/{*}maximum") or 0) or 100
        except (*TROUBLE, ElementTree.ParseError, ValueError):
            pass
        return 100

    def plays_streams(self):
        """Whether it knows HLS, and so a video that is still being converted.

        Those that say "audio/mpegurl" mean a list of songs: Rygel plays nothing of it, and
        Kodi can neither pause it nor go to another place.
        """
        try:
            sink = self.call("ConnectionManager", "GetProtocolInfo").get("Sink", "")
            return bool(re.search(r"application/[\w.+-]*mpegurl", sink, re.I))
        except (*TROUBLE, UpnpError):
            return False


def search(wanted=None):
    """The renderers that answer on the local networks, by id."""
    addresses = [ip.ip for adapter in network_adapters() for ip in adapter.ips if not ip.ip.startswith("127.")]
    found, asked, described = {}, set(), queue.Queue()

    def describe(location):
        try:
            described.put(Renderer(location))
        except Exception:
            described.put(None)  # Not a renderer, or a broken one.

    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as ssdp:
        ssdp.settimeout(0.1)
        ssdp.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 2)
        try:
            # Answers come from an address that was not asked, so a firewall drops
            # them unless their port is open. It is the one the media needs too.
            ssdp.bind(("", media_port()))
        except OSError:
            ssdp.bind(("", 0))
        started, sent, answers = time.monotonic(), 0, 0
        while (elapsed := time.monotonic() - started) < SEARCH_TIME or (answers < len(asked) and elapsed < SEARCH_TIME + 4):
            if sent < 3 and elapsed >= sent:  # Three times: it may get lost.
                sent += 1
                for address in addresses:
                    for target in TARGETS:
                        try:
                            ssdp.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(address))
                            ssdp.sendto(("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n"
                                         f'MAN: "ssdp:discover"\r\nMX: 2\r\nST: {target}\r\n\r\n').encode(), SSDP)
                        except OSError:
                            pass  # This network has no multicast.
            try:
                answer, sender = ssdp.recvfrom(4096)
                location = re.search(rb"^location:[ \t]*(http://\S+)", answer, re.I | re.M)
                location = location and location[1].decode("ascii", "ignore")
                if (location and location not in asked and len(asked) < 64
                        and urlsplit(location).hostname == sender[0]):
                    asked.add(location)
                    threading.Thread(target=describe, args=(location,), daemon=True).start()
            except (OSError, ValueError):
                pass
            while not described.empty():
                device = described.get()
                answers += 1
                if device:
                    found[device.id] = device
            if wanted in found:
                break
    return found


def nothing_found():
    message = ("No TV found. Check that it is on and on the same network. A Fire TV needs a DLNA "
               "receiver app, which has to be open.")
    if shutil.which("ufw"):
        message += f" The firewall may be hiding it. In a terminal, run: sudo ufw allow {media_port()}"
    return message


def clock(seconds):
    seconds = max(0, int(seconds))
    return f"{seconds // 3600}:{seconds // 60 % 60:02}:{seconds % 60:02}"


def seconds(value):
    """From H:MM:SS and its variants; None if the TV does not know."""
    match = re.fullmatch(r"(\d+):(\d+):(\d+(?:\.\d+)?)(?:\.?\d*/\d+)?", value or "")
    return int(match[1]) * 3600 + int(match[2]) * 60 + float(match[3]) if match else None


def metadata(request, url):
    """What the TV wants to know about a video before it opens it."""
    kind = media_type(request["path"]) or "video/mp4"
    stream = request["path"].endswith(".m3u8")
    title = re.sub(r"[^\t\n\r\x20-\ud7ff\ue000-\ufffd\U00010000-\U0010ffff]", "", request.get("title") or "Beam")
    size = "" if stream else f' size="{os.path.getsize(request["path"])}"'
    length = f' duration="{clock(request["duration"])}.000"' if request.get("duration", 0) > 0 else ""
    protocol = quoteattr(f"http-get:*:{kind}:DLNA.ORG_OP={'00' if stream else '01'};{FLAGS}")
    return ('<DIDL-Lite xmlns="urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/" '
            'xmlns:dc="http://purl.org/dc/elements/1.1/" xmlns:upnp="urn:schemas-upnp-org:metadata-1-0/upnp/">'
            f'<item id="0" parentID="-1" restricted="1"><dc:title>{escape(title)}</dc:title><upnp:class>'
            f'{"object.item.audioItem.musicTrack" if kind.startswith("audio/") else "object.item.videoItem.movie"}'
            f"</upnp:class><res protocolInfo={protocol}{size}{length}>{escape(url)}</res></item></DIDL-Lite>")


class DlnaSession:
    def __init__(self):
        self.known = {}
        self.device = self.server = None
        self.volume = None  # What the TV was last known or told to use, 0-100.
        self.wanted = 0  # The same without counting that it is muted.
        self.highest = 100
        self.muted = self.silenced = False
        self.failures = 0
        self.asked = 0
        self.forget()

    def forget(self):
        """No video of Beam's is on the TV."""
        self.item = self.url = None
        self.loading = 0  # Since when, until it plays.
        self.starting = False  # Play has still to be accepted.
        self.start = None  # Where to go once it plays, if it is not there.
        self.trying = 0  # Since when the TV refuses to go there.
        self.sought = 0  # When it went to another place.
        self.hold = 0  # Until when it has to be paused if it plays.
        self.held = 0  # When it was told so.
        self.stopped = 0
        self.length = 0  # As the TV says, or else Beam.
        self.position, self.positioned, self.moving = 0, 0, False

    def transport(self, action, timeout=4, **arguments):
        return self.device.call("AVTransport", action, timeout, **arguments)

    def command(self, request):
        op = request["op"]
        if op == "discover":
            self.known = search()
            labels = [device.label for device in self.known.values()]
            emit("devices", devices=sorted(
                (dict(id=device.id, label=device.label if labels.count(device.label) == 1
                      else f"{device.label} ({device.host})") for device in self.known.values()),
                key=lambda device: device["label"].casefold()))
            if not self.known:
                emit("error", message=nothing_found())
        elif op == "connect":
            self.connect(request["id"])
        elif op == "play":
            self.play(request)
        elif op == "stop":
            self.stop()
        elif op == "pause":
            if self.item:
                self.hold = 0
                if self.loading or self.start is not None:  # Later, when there is a picture to hold.
                    self.hold = float("inf") if request["paused"] else 0
                elif request["paused"]:
                    self.transport("Pause")
                else:
                    self.transport("Play", Speed=1)
                self.asked = 0
        elif op == "seek":
            if self.item:
                self.seek(request["position"], request.get("paused"))
        elif op == "volume":
            self.set_volume(request["volume"], request["muted"])
        else:
            raise ValueError("Unknown output command")

    def connect(self, wanted):
        device = self.known.get(wanted)
        if device:
            try:
                device = Renderer(device.location)  # It may have moved since.
            except Exception:
                device = None
        if not device:
            device = search(wanted).get(wanted)
        if not device:
            raise RuntimeError("Receiver not found. Search again on the same local network.")
        self.device = device
        self.server = serve_media(device.host, network_adapters())
        self.server.extra_headers = {"transferMode.dlna.org": "Streaming",
                                     "contentFeatures.dlna.org": "DLNA.ORG_OP=01;" + FLAGS}
        # Players join a growing stream near its end. This tells them not to; those
        # that do it all the same are sent back once they play.
        self.server.from_start = True
        answer = dict(fixedVolume=True)
        try:
            volume = int(device.call("RenderingControl", "GetVolume", Channel="Master")["CurrentVolume"])
            self.highest = device.highest_volume()
            self.volume = self.wanted = max(0, min(100, round(volume * 100 / self.highest)))
            answer = dict(fixedVolume=False, volume=self.volume)
        except (*TROUBLE, UpnpError, KeyError, ValueError):
            pass  # It is set on the TV itself.
        emit("connected", streams=device.plays_streams(), **answer)

    def play(self, request):
        if self.url and not self.moving:
            self.halt()  # Some resume a paused video instead of opening the next one.
        token = self.server.publish(request["path"])
        host, port = self.server.server_address
        self.forget()
        self.item, self.url = request["id"], f"http://{host}:{port}{token}"
        self.start = max(0, request.get("start", 0))
        self.hold = float("inf") if request.get("paused") else 0
        self.length = max(0, request.get("duration", 0))
        self.loading, self.starting = time.monotonic(), True
        media = dict(CurrentURI=self.url, CurrentURIMetaData=metadata(request, self.url))
        try:
            self.transport("SetAVTransportURI", 10, **media)
        except UpnpError:
            # Some TVs take the next video only after the present one was stopped.
            self.halt()
            self.transport("SetAVTransportURI", 10, **media)
        self.begin()

    def begin(self):
        try:
            self.transport("Play", 10, Speed=1)
            self.starting = False
        except UpnpError as error:
            if error.code not in NOT_YET:
                raise

    def halt(self, timeout=4):
        try:
            self.transport("Stop", timeout)
        except UpnpError:
            pass  # It had stopped already.

    def seek(self, position, paused):
        now = time.monotonic()
        if self.loading or self.start is not None:
            self.start = position  # It is still on its way to another place.
        else:
            try:
                self.go(position)
            except UpnpError:
                if not paused:
                    raise
                # Kodi and others move only while they play.
                self.transport("Play", Speed=1)
                self.start = position
                self.moved(position)
        # Many TVs go on playing after they were moved.
        self.hold = 0 if not paused else now + 5 if self.start is None else float("inf")

    def go(self, position):
        self.transport("Seek", Unit="REL_TIME", Target=clock(position))
        self.moved(position)
        self.sought = time.monotonic()

    def arrive(self):
        """Goes where the video has to be. False if it is too early for this TV."""
        now = time.monotonic()
        self.trying = self.trying or now
        try:
            self.go(self.start)
        except UpnpError:
            if now - self.trying < 10:
                return False
            if self.start > 0:
                emit("error", message="The TV cannot go to another place in this video.")
        self.start, self.trying = None, 0
        if self.hold:
            self.hold = now + 5
        return True

    def set_volume(self, volume, muted):
        # Only what the operator changed. Beam repeats its volume with every video,
        # and somebody may have used the TV's remote since.
        if self.volume is None:
            return
        if muted != self.muted:
            # Some cannot be muted, and Kodi says yes without doing it.
            self.silenced = not self.mute(muted) and muted
            self.muted = muted
        self.wanted = volume
        level = 0 if self.silenced else volume
        if level != self.volume:
            self.device.call("RenderingControl", "SetVolume", Channel="Master",
                             DesiredVolume=round(level * self.highest / 100))
            self.volume = level

    def mute(self, muted):
        """Whether the TV did it."""
        try:
            self.device.call("RenderingControl", "SetMute", Channel="Master", DesiredMute=int(muted))
            answer = self.device.call("RenderingControl", "GetMute", Channel="Master").get("CurrentMute", "")
            return (answer.lower() in ("1", "true", "yes")) == muted
        except UpnpError:
            return False

    def stop(self, timeout=4):
        url = self.url
        self.forget()
        if self.server:
            self.server.media = None
        if url:
            self.halt(timeout)

    def moved(self, position):
        self.position, self.positioned = position, time.monotonic()

    def fail(self, message):
        emit("error", message=message)
        emit("status", id=self.item, state="error")
        self.stop()

    def tick(self):
        """Asks the TV how it is doing: often while it opens a video, now and then without one."""
        now = time.monotonic()
        if not self.device or now - self.asked < (5 if not self.item else 0.5 if self.loading or self.hold else 1):
            return
        self.asked = now
        if self.loading and now - self.loading > LOAD_TIME:
            self.fail("The TV did not start this video. It may not know its format, or be waiting for "
                      "somebody to allow this computer." if self.server.reached
                      else unreachable("The TV", self.server.server_address[1]))
            return
        try:
            if self.starting:
                self.begin()
            state = self.transport("GetTransportInfo")
            if self.item:
                self.follow(state, self.transport("GetPositionInfo"))
            self.failures = 0
        except UpnpError as error:
            if self.starting:
                self.fail(f"The TV refused this video: {error}.")
        except TROUBLE:
            self.failures += 1
            if self.failures >= 3:
                self.url = None  # There is nobody to stop it.
                raise Gone("The TV does not answer any more. Connect again to resume.") from None

    def follow(self, info, place):
        now = time.monotonic()
        state = info.get("CurrentTransportState", "")
        broken = info.get("CurrentTransportStatus") == "ERROR_OCCURRED"
        if self.loading:
            # Until the TV has fetched this video, it still talks about the previous one.
            if not self.server.reached or now - self.loading < 0.5:
                return
            if broken:
                self.fail("The TV cannot play this video. Try an MP4 with H.264 video and AAC audio.")
                return
            if state not in ("PLAYING", "PAUSED_PLAYBACK"):
                return
            if self.start == 0 and (seconds(place.get("RelTime")) or 0) <= 3:
                self.start = None  # It is there.
                self.hold = now + 5 if self.hold else 0
            elif self.arrive():
                place = {}  # From before.
            else:
                return
            self.loading = 0
        elif self.start is not None and state == "PLAYING" and self.arrive():
            place = {}
        uri = place.get("TrackURI", "")
        if uri.startswith("http") and self.url not in uri:
            self.url = None  # Somebody else's video is not stopped.
            raise Gone("The TV switched to other content. Connect again to resume Beam.")
        self.length = seconds(place.get("TrackDuration")) or self.length
        position = seconds(place.get("RelTime"))
        if now >= self.hold:
            self.hold = 0
        if state in STATES and self.hold:
            # To Beam it is paused all the time. A TV that is told so while it moves may
            # forget it, or believe that it is paused and play.
            there = (self.start is None and (now - self.sought > 2 or
                     position is not None and self.position - 2 < position < self.position + 5))
            if there and state == "PLAYING" and now - self.held > 0.8:
                try:
                    self.transport("Pause")
                    self.held = now
                except UpnpError:
                    pass  # Once more, next time.
            if there and position is not None:
                self.moved(position)
            self.moving, self.stopped = False, 0
            emit("status", id=self.item, state="PAUSED", position=self.position, duration=self.length)
            return
        if state in STATES:
            self.stopped = 0
            if position is not None:
                self.moved(position)
            elif self.moving:  # The TV does not say; time goes by all the same.
                self.moved(self.position + now - self.positioned)
            else:
                self.positioned = now
            self.moving = state == "PLAYING"
            emit("status", id=self.item, state=STATES[state], position=self.position, duration=self.length)
            return
        # It has stopped: at the end, or because somebody used the TV's remote.
        reached = self.position + (now - self.positioned if self.moving else 0)
        if broken:
            self.fail("The TV stopped because of an error.")
            return
        ended = not self.length or reached >= self.length - 3
        self.stopped += 1
        if not ended and self.stopped < 2:
            return  # It may only be between two states.
        emit("status", id=self.item, state="finished" if ended else "stopped", position=reached, duration=self.length)
        self.server.media = None
        self.forget()

    def close(self):
        try:
            self.stop(timeout=2)
            if self.muted:
                self.set_volume(self.wanted, False)  # As it was found.
        except Exception:
            pass
        if self.server:
            self.server.shutdown()
            self.server.server_close()


def main():
    events = queue.Queue()
    read_commands(events)
    session = DlnaSession()
    try:
        while True:
            try:
                _, request = events.get(timeout=0.25)
            except queue.Empty:
                request = None
            if request:
                op = request.get("op")
                if op == "disconnect":
                    break
                try:
                    session.command(request)
                except Exception as error:
                    silent = isinstance(error, TROUBLE) and not getattr(error, "filename", None)
                    message = ("The TV did not answer. Check the network and try again." if silent
                               else f"The TV refused: {error}." if isinstance(error, UpnpError) else str(error))
                    emit("error", message=message)
                    if op == "connect":
                        break
                    if op == "play":
                        emit("status", id=request.get("id"), state="error")
                        try:
                            session.stop()
                        except TROUBLE:
                            pass
            session.tick()
    except Exception as error:
        emit("error", message=str(error))
    finally:
        session.close()
        emit("disconnected")
    return 0


if __name__ == "__main__":
    sys.exit(main())
