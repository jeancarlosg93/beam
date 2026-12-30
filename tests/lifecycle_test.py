#!/usr/bin/env python3
"""The real program as a process: startup, one Beam per session, and leaving
nothing behind. Runs offscreen in its own home; needs a session bus."""
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import tempfile
import time
import unittest

BEAM = str(Path(__file__).resolve().parents[1] / "build/beam")
BUS = "org.mpris.MediaPlayer2.beam"


def until(condition, seconds=8):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if value := condition():
            return value
        time.sleep(0.05)
    return condition()


class LifecycleTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.media = tempfile.TemporaryDirectory(prefix="beam-m")
        cls.videos = [f"{cls.media.name}/{name}.mp4" for name in ("One", "Two")]
        subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=320x180:rate=24",
                        "-t", "30", "-c:v", "mpeg4", cls.videos[0]], check=True)
        shutil.copy(*cls.videos)

    @classmethod
    def tearDownClass(cls):
        cls.media.cleanup()

    def setUp(self):
        self.home = tempfile.TemporaryDirectory(prefix="beam-h")
        self.addCleanup(self.home.cleanup)
        self.env = {k: v for k, v in os.environ.items()
                    if not k.startswith(("BEAM_", "HYPRLAND_", "WAYLAND_", "XDG_"))}
        self.env.update(HOME=self.home.name, XDG_RUNTIME_DIR=self.home.name, BEAM_HEADLESS_MPV="1",
                        QT_QPA_PLATFORM="offscreen", QT_QPA_PLATFORMTHEME="", QT_QUICK_BACKEND="software")
        self.session = Path(self.home.name, ".local/share/beam/session.json")
        self.addCleanup(self.stop_everything)

    def ours(self, name=None):
        """Processes started in this test's home, which every child inherits."""
        found = []
        for entry in Path("/proc").iterdir():
            try:
                if (entry.name.isdigit() and f"HOME={self.home.name}".encode() in (entry / "environ").read_bytes().split(b"\0")
                        and (name is None or (entry / "comm").read_text().strip() == name)):
                    found.append(int(entry.name))
            except OSError:
                pass
        return found

    def described(self):
        found = []
        for pid in self.ours():
            try:
                found.append(Path(f"/proc/{pid}/cmdline").read_bytes().replace(b"\0", b" ").decode().strip())
            except OSError:
                pass
        return found

    def stop_everything(self):
        for pid in self.ours():
            try:
                os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass

    def beam(self, *arguments):
        process = subprocess.Popen([BEAM, *arguments], env=self.env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        self.addCleanup(process.stderr.close)
        self.addCleanup(process.wait)
        self.addCleanup(process.kill)
        return process

    def call(self, method, *arguments):
        return subprocess.run(["dbus-send", "--session", "--print-reply", f"--dest={BUS}", "/org/mpris/MediaPlayer2",
                               method, *arguments], env=self.env, capture_output=True, text=True, timeout=10)

    def running(self):
        return until(lambda: self.call("org.freedesktop.DBus.Peer.Ping").returncode == 0)

    def items(self):
        try:
            return [Path(item["path"]).name for item in json.loads(self.session.read_text())["items"]]
        except (OSError, ValueError, KeyError):
            return []

    def test_answers_without_a_display(self):
        env = {**self.env, "QT_QPA_PLATFORM": "nonexistent"}
        run = lambda *a: subprocess.run([BEAM, *a], env=env, capture_output=True, text=True, timeout=5)
        self.assertRegex(run("--version").stdout, r"^beam \d+\.\d+\.\d+\n$")
        self.assertIn("beam check", run("--help").stdout)
        unknown = run("--nonsense")
        self.assertEqual((unknown.returncode, unknown.stdout), (2, ""))
        self.assertFalse(self.session.exists())

    def test_nothing_outlives_beam(self):
        for ending in (signal.SIGTERM, signal.SIGKILL):
            with self.subTest(ending.name):
                process = self.beam(self.videos[0])
                self.assertTrue(self.running())
                self.call("org.mpris.MediaPlayer2.Player.Play")
                self.assertTrue(until(lambda: self.ours("mpv")), "the audience player did not start")
                process.send_signal(ending)
                process.wait(5)
                self.assertTrue(until(lambda: not self.ours()), f"outlived Beam: {self.described()}")
                if ending == signal.SIGTERM:
                    self.assertEqual(process.returncode, 0)
                    self.assertEqual(self.items(), ["One.mp4"])

    def test_one_beam_per_session(self):
        first = self.beam(self.videos[0])
        self.assertTrue(self.running())
        second = self.beam(self.videos[1])
        self.assertEqual(second.wait(6), 0)
        self.assertIsNone(first.poll())
        self.assertTrue(until(lambda: self.items() == ["One.mp4", "Two.mp4"]), self.items())
        # Without a bus to ask on, the lock still protects the saved playlist.
        lonely = subprocess.Popen([BEAM, self.videos[0]], env={**self.env, "DBUS_SESSION_BUS_ADDRESS": "unix:path=/nonexistent"},
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(6.5)
        lonely.terminate()
        self.assertEqual(lonely.wait(5), 0)
        self.assertEqual(self.items(), ["One.mp4", "Two.mp4"])

    def test_two_launches_at_once(self):
        both = [self.beam(video) for video in self.videos]
        self.assertTrue(until(lambda: sorted(self.items()) == ["One.mp4", "Two.mp4"]), self.items())
        self.assertTrue(until(lambda: [p.poll() for p in both].count(0) == 1))

    def test_starts_after_a_crash(self):
        self.beam(self.videos[0])
        self.assertTrue(until(lambda: self.items() == ["One.mp4"]))
        self.stop_everything()
        self.assertTrue(until(lambda: self.call("org.freedesktop.DBus.Peer.Ping").returncode != 0))
        started = time.monotonic()
        self.beam()
        self.assertTrue(self.running())
        self.assertLess(time.monotonic() - started, 4, "a lock left by the crash held up the next start")


if __name__ == "__main__":
    unittest.main()
