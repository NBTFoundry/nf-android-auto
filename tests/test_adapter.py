# SPDX-License-Identifier: MPL-2.0
"""Drives the adapter as NBT Manager does (ready and lease descriptors,
status descriptor, settings, SIGUSR1, SIGTERM) with the fake daemon of
tests/fake_nbt_aad.py appended to it in place of NBT-AAD's."""

import fcntl
import json
import os
import re
import select
import shutil
import signal
import socket
import subprocess
import tempfile
import time
import unittest

APP = os.environ.get("NF_AA_APP", os.path.join(os.path.dirname(__file__), "..", "build",
                                               "nbt-android-auto-host"))


def free_udp_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def fd_open(fd):
    try:
        os.fstat(fd)
        return True
    except OSError:
        return False


def read_byte(fd, timeout):
    ready, _, _ = select.select([fd], [], [], timeout)
    return os.read(fd, 1) if ready else b""


class AdapterTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="nf-aa-")
        self.data = os.path.join(self.tmp, "data")
        self.shmem = os.path.join(self.tmp, "shmem")
        os.mkdir(self.data, 0o700)
        os.mkdir(self.shmem)
        self.log = os.path.join(self.tmp, "fake.log")
        self.lease_path = os.path.join(self.tmp, "lease")
        open(self.lease_path, "wb").close()
        self.port = free_udp_port()
        self.fds = []
        self.procs = []

    def tearDown(self):
        for proc in self.procs:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
        for fd in self.fds:
            try:
                os.close(fd)
            except OSError:
                pass
        # A daemon the test left behind (the stubborn one, a leftover), a child of one.
        for record in self.records("start") + self.records("orphan"):
            try:
                os.kill(record["pid"], signal.SIGKILL)
            except OSError:
                pass
        shutil.rmtree(self.tmp)

    def track(self, *fds):
        self.fds.extend(fds)
        return fds if len(fds) > 1 else fds[0]

    def records(self, event=None):
        if not os.path.exists(self.log):
            return []
        with open(self.log) as f:
            out = [json.loads(line) for line in f if line.strip()]
        return [r for r in out if event is None or r["event"] == event]

    def wait_for(self, predicate, timeout=5.0):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if predicate():
                return True
            time.sleep(0.05)
        return predicate()

    def launch(self, mode="", launch="user", settings=None, extra_env=None, extra_fds=(),
               page=False, net=True):
        ready_r, ready_w = self.track(*os.pipe())
        # The status channel is a file the application rewrites in place.
        self.status_path = os.path.join(self.tmp, "status")
        status_w = self.track(os.open(self.status_path, os.O_RDWR | os.O_CREAT | os.O_TRUNC, 0o600))
        lease = self.track(os.open(self.lease_path, os.O_RDWR))
        env = {k: v for k, v in os.environ.items() if not k.startswith(("NBT_", "NF_AA_"))}
        env.update({
            "NBT_LAUNCH": launch, "NBT_DATA_DIR": self.data, "NBT_BRIDGE": "1.0",
            "NBT_BRIDGE_CAPS": "status", "NBT_STATUS_FD": str(status_w),
            "NBT_CTL_PORT": str(self.port), "NF_AA_SHMEM_DIR": self.shmem,
            "NF_AA_FAKE": mode, "NF_AA_FAKE_LOG": self.log, "LD_PRELOAD": "",
        })
        for key, value in (settings or {}).items():
            env["NBT_SETTING_" + key.upper()] = value
        env.update(extra_env or {})
        command = [APP, "--ready-fd", str(ready_w), "--lease-fd", str(lease)]
        if page:  # the phone page as descriptor 11, as the host gives it
            self.page_path = os.path.join(self.tmp, "page")
            self.events_path = os.path.join(self.tmp, "events")
            self.sequence, self.event_lines = 0, []
            open(self.page_path, "wb").close()
            env.update({"NBT_BRIDGE": "1.9", "NBT_BRIDGE_CAPS": "status,companion",
                        "NBT_COMPANION_FD": "11", "NBT_COMPANION_EVENTS": self.events_path,
                        "NF_AA_TEST_PAGE": self.page_path})
            command = ["bash", "-c", 'exec "$0" "$@" 11<>"$NF_AA_TEST_PAGE"', *command]
        # `net` is required (seam S17): every start has the manager's port.
        if net and "net" not in env["NBT_BRIDGE_CAPS"].split(","):
            env["NBT_BRIDGE_CAPS"] += ",net"
        if net:
            env.setdefault("NBT_NET", "tcp:5277@uap0+wfd0")
        # In a process group of its own, as NBT Manager starts each application.
        proc = subprocess.Popen(
            command,
            env=env, pass_fds=(ready_w, lease, status_w) + tuple(extra_fds),
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, start_new_session=True)
        self.procs.append(proc)
        os.close(ready_w)
        os.close(status_w)
        os.close(lease)
        self.fds = [fd for fd in self.fds if fd not in (ready_w, status_w, lease)]
        return proc, ready_r

    def status(self):
        with open(self.status_path) as f:
            return f.read()

    def finish(self, proc, timeout=15.0):
        out, _ = proc.communicate(timeout=timeout)
        return proc.returncode, out.decode(errors="replace")

    def test_check_mode_runs_the_licence_only(self):
        proc, ready_r = self.launch(launch="check")
        self.assertEqual(read_byte(ready_r, 5), b"R")
        self.assertEqual(read_byte(ready_r, 3), b"R")  # heartbeat
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertEqual([r["event"] for r in self.records()], ["license"])
        self.assertEqual(self.records()[0]["argv0"], os.path.join(self.data, "nbt-aad"))

    def test_check_mode_fails_when_the_daemon_does_not_load(self):
        proc, ready_r = self.launch(mode="broken", launch="check")
        code, out = self.finish(proc)
        self.assertEqual(code, 1, out)
        self.assertEqual(read_byte(ready_r, 0.1), b"")

    def test_start_settings_show_status_and_stop(self):
        proc, ready_r = self.launch(
            mode="connected", settings={"audio": "native", "vehicle": "mini", "drive_mode": "on"})
        self.assertEqual(read_byte(ready_r, 5), b"R")
        start = self.records("start")[0]
        self.assertEqual(start["argv0"], os.path.join(self.data, "nbt-aad"))
        self.assertEqual(start["env"]["NBT_AUDIO_MODE"], "browser")
        self.assertEqual(start["env"]["NBT_VEHICLE"], "mini")
        self.assertEqual(start["env"]["NBT_DATA_DIR"], self.data)
        self.assertIn("LD_PRELOAD", start["env"])  # iDrive's preloads reach the daemon
        self.assertIn("show-drivemode", start["files"])
        self.assertTrue(self.wait_for(lambda: "Connected (Wi-Fi)" in self.status(), 4), self.status())
        proc.send_signal(signal.SIGUSR1)
        self.assertTrue(self.wait_for(lambda: {"event": "word", "word": "show"} in self.records()))
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertIn({"event": "word", "word": "quit"}, self.records())
        self.assertEqual(self.records()[-1]["event"], "stop")
        # Its own log, copied into the application log once it ended.
        log = out[out.index("nbt-aad.log ("):]
        self.assertIn("[Main] fake daemon started", log)
        self.assertIn("[Main] word show", log)
        self.assertIn("[Main] fake daemon stopped", log)
        self.assertIn("---- end of", log)

    def test_daemon_gets_no_bridge_descriptors(self):
        proc, ready_r = self.launch()
        self.assertEqual(read_byte(ready_r, 5), b"R")
        pid = self.records("start")[0]["pid"]
        fds = sorted(int(fd) for fd in os.listdir("/proc/%d/fd" % pid))
        # stdin, stdout, stderr and the fake's own socket: nothing of the bridge.
        self.assertEqual(fds[:3], [0, 1, 2])
        self.assertLessEqual(len(fds), 4, fds)
        for fd in (0, 1, 2):  # it keeps its own log
            self.assertEqual(os.readlink("/proc/%d/fd/%d" % (pid, fd)), "/dev/null")
        proc.send_signal(signal.SIGTERM)
        self.finish(proc)

    def test_daemon_crash_ends_the_adapter(self):
        proc, ready_r = self.launch(mode="crash")
        self.assertEqual(read_byte(ready_r, 5), b"R")
        code, out = self.finish(proc)
        self.assertEqual(code, 1, out)
        self.assertIn("daemon ended", out)
        self.assertIn("[Main] fake daemon started", out[out.index("daemon ended"):])

    def test_hung_daemon_is_stopped(self):
        proc, ready_r = self.launch(mode="hang")
        self.assertEqual(read_byte(ready_r, 5), b"R")
        code, out = self.finish(proc, timeout=30)
        self.assertEqual(code, 1, out)
        self.assertIn("stopped answering", out)

    def test_a_daemon_that_pauses_keeps_android_auto(self):
        # A busy unit: the manager ends an application silent for 3 s, and a daemon that stood
        # still for 2.6 s was enough.
        proc, ready_r = self.launch()
        self.assertEqual(read_byte(ready_r, 5), b"R")
        pid = self.records("start")[0]["pid"]
        silences = []
        for pause in (3.0, 6.0):
            self.beats(ready_r, 0.5)
            os.kill(pid, signal.SIGSTOP)
            silences.append(self.beats(ready_r, pause))
            os.kill(pid, signal.SIGCONT)
            silences.append(self.beats(ready_r, 2.5))
        self.assertLess(max(silences), 2.0, silences)
        self.assertIsNone(proc.poll())
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertEqual(out.count("daemon answers again"), 2, out)

    def beats(self, fd, seconds):
        """The longest time without a heartbeat in the next `seconds`."""
        last, end, longest = time.monotonic(), time.monotonic() + seconds, 0.0
        while time.monotonic() < end:
            if select.select([fd], [], [], max(0.0, end - time.monotonic()))[0]:
                if not os.read(fd, 256):
                    return seconds
                longest, last = max(longest, time.monotonic() - last), time.monotonic()
        return max(longest, time.monotonic() - last)

    def test_a_daemon_that_answers_late_still_starts(self):
        # A slow disk: 15 s to be ready since NBT Manager 0.60.9.
        proc, ready_r = self.launch(mode="late")
        self.assertEqual(read_byte(ready_r, 9), b"R")
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)

    def test_silent_daemon_never_becomes_ready(self):
        proc, ready_r = self.launch(mode="silent")
        code, out = self.finish(proc, timeout=30)
        self.assertEqual(code, 1, out)
        self.assertEqual(read_byte(ready_r, 0.1), b"")
        self.assertIn("did not answer", out)

    def test_stubborn_daemon_is_killed(self):
        proc, ready_r = self.launch(mode="stubborn")
        self.assertEqual(read_byte(ready_r, 5), b"R")
        pid = self.records("start")[0]["pid"]
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc, timeout=30)
        self.assertEqual(code, 0, out)
        self.assertFalse(os.path.exists("/proc/%d" % pid) and
                         open("/proc/%d/stat" % pid).read().split()[2] != "Z")

    def test_another_install_is_left_alone(self):
        other = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        other.bind(("127.0.0.1", self.port))
        self.addCleanup(other.close)
        proc, ready_r = self.launch()
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline and proc.poll() is None:
            ready, _, _ = select.select([other], [], [], 0.1)
            if ready:
                word, peer = other.recvfrom(64)
                if word == b"ping":
                    other.sendto(b"pong", peer)
        code, out = self.finish(proc)
        self.assertEqual(code, 1, out)
        self.assertIn("another NBT-AAD daemon", out)
        self.assertEqual(self.records("start"), [])

    def test_leftover_daemon_of_ours_is_stopped(self):
        first, ready_r = self.launch()
        self.assertEqual(read_byte(ready_r, 5), b"R")
        first.kill()  # the adapter dies; its daemon stays
        first.wait()
        old_pid = self.records("start")[0]["pid"]
        second, ready_r = self.launch()
        self.assertEqual(read_byte(ready_r, 8), b"R")
        self.assertTrue(self.wait_for(lambda: len(self.records("start")) == 2))
        self.assertNotEqual(self.records("start")[1]["pid"], old_pid)
        second.send_signal(signal.SIGTERM)
        code, out = self.finish(second)
        self.assertEqual(code, 0, out)
        self.assertIn("from an earlier start", out)

    # ---- bridge 1.6 (src/daemon_bridge.cpp) ----

    def hold_request(self):
        """The adapter's last hold request: (sequence, word), or None."""
        with open(self.hold_path) as f:
            text = f.read()
        if not text:
            return None
        sequence, word = text.split()
        return int(sequence), word

    def car(self, name, sequence, value):
        with open(os.path.join(self.shmem, "nbt-bridge1-cds-" + name), "w") as f:
            f.write("%d %s\n" % (sequence, value))

    def answer(self, sequence, word):
        with open(self.answer_path, "w") as f:
            f.write("%d %s\n" % (sequence, word))

    def fake(self, overlay, preview=0):
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.sendto(b"fake-overlay %d %d" % (overlay, preview), ("127.0.0.1", self.port))

    def words(self, prefix=""):
        return [r["word"] for r in self.records("word")
                if r["word"].startswith(prefix) and not r["word"].startswith(("ping", "fake-"))]

    def test_bridge_16_hold_car_data_and_network(self):
        self.hold_path = os.path.join(self.shmem, "nbt-bridge1-android-auto.hold")
        self.answer_path = os.path.join(self.shmem, "nbt-bridge1-android-auto.hmi")
        hold_fd = self.track(os.open(self.hold_path, os.O_RDWR | os.O_CREAT | os.O_TRUNC, 0o600))
        proc, ready_r = self.launch(mode="connected", extra_fds=(hold_fd,), extra_env={
            "NBT_BRIDGE": "1.6", "NBT_BRIDGE_CAPS": "status,hold,car-data,net",
            "NBT_HOLD_FD": str(hold_fd), "NBT_HOLD_STATE": self.answer_path,
            "NBT_CDS_DIR": self.shmem, "NBT_NET": "tcp:5277@uap0+wfd0"})
        os.close(hold_fd)
        self.fds.remove(hold_fd)
        self.assertEqual(read_byte(ready_r, 5), b"R")
        # The manager opened the port: the daemon leaves the packet filter on.
        self.assertEqual(self.records("start")[0]["env"]["NBT_KEEP_PF"], "1")

        # Car data as the plugin sent it, and the start values for a daemon.
        self.car("driving.gear", 1, '{"gear":2}')
        self.car("vehicle.dayNightChangeOver", 1, '{"dayNightChangeOver":2}')
        self.assertTrue(self.wait_for(lambda: "gear 2" in self.words() and "daynight 2" in self.words()))
        with open(os.path.join(self.shmem, "nbt-aad-gear")) as f:
            self.assertEqual(f.read(), "gear 2\n")
        self.car("driving.gear", 2, '{"gear":1}')
        self.car("hmi.graphicalContext", 1, '{"graphicalContext":{"visibleContext":692}}')
        self.assertTrue(self.wait_for(lambda: "gear 1" in self.words() and "camera 692" in self.words()))
        self.car("hmi.graphicalContext", 2, '{"graphicalContext":{"visibleContext":13}}')
        self.car("driving.mode35up", 1, '{"mode":4}')
        self.assertTrue(self.wait_for(lambda: "camera 0" in self.words()
                                      and "drivemode 1 4 -1" in self.words()))

        # The hold follows Android Auto on screen, the favourites bar, and leaving.
        self.assertIsNone(self.hold_request())
        self.fake(1)
        self.assertTrue(self.wait_for(lambda: (self.hold_request() or (0, ""))[1] == "hold"))
        self.fake(1, preview=1)
        self.assertTrue(self.wait_for(lambda: self.hold_request()[1] == "peek"))
        self.fake(1)
        self.assertTrue(self.wait_for(lambda: self.hold_request()[1] == "hold"))
        # iDrive opened a screen of its own: the daemon steps aside.
        self.answer(100, "aside")
        self.assertTrue(self.wait_for(lambda: "hide" in self.words()))
        # A key that went to the phone: iDrive is held again instead.
        before = self.hold_request()[0]
        self.fake(3)
        time.sleep(0.3)
        self.answer(101, "aside")
        self.assertTrue(self.wait_for(lambda: self.hold_request()[0] > before))
        self.assertEqual(self.hold_request()[1], "hold")
        self.assertEqual(self.words("hide"), ["hide"])
        # A call shows in Android Auto: iDrive's call screen is held off at
        # once, three times; after that NBT Manager brings Android Auto back
        # once the call ends (its app_return.hpp): the adapter asks nothing.
        self.fake(1)
        self.car("communication.callStatus0", 1, '{"callStatus":{"id":0,"state":1}}')
        time.sleep(0.5)
        for answer in (110, 111, 112):
            before = self.hold_request()[0]
            self.answer(answer, "aside")
            self.assertTrue(self.wait_for(lambda: self.hold_request()[0] > before))
            self.assertEqual(self.hold_request()[1], "hold")
        before = self.hold_request()[0]
        self.answer(102, "aside")
        time.sleep(0.5)
        self.assertEqual(self.hold_request()[0], before)
        self.car("communication.callStatus0", 2, '{"callStatus":{"id":0,"state":0}}')
        time.sleep(0.5)
        self.assertEqual(self.hold_request(), (before, "hold"))
        self.assertEqual(self.words("hide"), ["hide"])
        # BACK down when iDrive left (car 2026-12-03): the adapter waits for
        # how it ends. A short press went to the phone: held again.
        self.fake(2)
        time.sleep(0.3)
        before = self.hold_request()[0]
        self.answer(104, "aside")
        time.sleep(0.5)
        self.assertEqual(self.hold_request()[0], before)
        self.fake(3)
        self.assertTrue(self.wait_for(lambda: self.hold_request()[0] > before))
        self.assertEqual(self.hold_request()[1], "hold")
        # The manager's controller went quiet first, BACK dropped: hidden.
        self.fake(2)
        time.sleep(0.3)
        before = self.hold_request()[0]
        self.answer(105, "aside")
        time.sleep(0.5)
        self.assertEqual(self.words("hide"), ["hide"])
        self.fake(1)
        self.assertTrue(self.wait_for(lambda: self.words("hide") == ["hide", "hide"]))
        self.assertEqual(self.hold_request()[0], before)
        # iDrive's driving-mode screen comes before the new mode (dev122): the
        # adapter waits for the car data, then holds iDrive again.
        self.fake(1)
        time.sleep(0.3)
        before = self.hold_request()[0]
        self.answer(103, "aside")
        time.sleep(0.4)
        self.car("driving.mode35up", 2, '{"mode":9}')
        self.assertTrue(self.wait_for(lambda: self.hold_request()[0] > before))
        self.assertEqual(self.hold_request()[1], "hold")
        self.assertIn("drivemode 1 9 4", self.words())
        time.sleep(1.5)
        self.assertEqual(self.words("hide"), ["hide", "hide"])
        # Android Auto left the screen.
        self.fake(0)
        self.assertTrue(self.wait_for(lambda: self.hold_request()[1] == "release"))

        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertIn("bridge: focus hold on, car data on, network rules tcp:5277@uap0+wfd0", out)

    def test_native_audio_plays_through_the_sdk_library(self):
        """The daemon loads the SDK's nbt-asound.so it carries, copied next to
        it, and builds no connection itself: the library's output does, from
        the manager's variables, which the daemon's environment keeps. Its
        Entertainment output stays off, and nothing goes into the car's own
        firewall rules."""
        proc, ready_r = self.launch(mode="connected", settings={"audio": "native"},
                                    extra_env={"NBT_AUDIO_CONN": "0x1d0",
                                               "NBT_AUDIO_A2I": "input_stereo_0",
                                               "NBT_AUDIO_MIXER": "127.0.0.1:42863",
                                               "NBT_AUDIO_ROUTE_NOTE": "/dev/shmem/nbt-audio-route"})
        self.assertEqual(read_byte(ready_r, 5), b"R")
        env = self.records("start")[0]["env"]
        library = os.path.join(self.data, "nbt-asound.so")
        self.assertEqual(env["NBT_BROWSER_ASOUND"], library)
        with open(library) as f:
            self.assertEqual(f.read(), "fake nbt-asound.so\n")
        self.assertEqual(env["NBT_BROWSER_CONN"], "0")
        self.assertEqual(env["NBT_BROWSER_ENT"], "0")
        self.assertEqual(env["NBT_PF_AUTO"], "0")
        for name in ("NBT_AUDIO_CONN", "NBT_AUDIO_A2I", "NBT_AUDIO_MIXER", "NBT_AUDIO_ROUTE_NOTE"):
            self.assertIn(name, env)
        self.assertNotIn("NBT_LCI_MEDIA", env)  # NBT-AAD's own default: on with native audio
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertIn("native audio: through %s, the manager's mixer" % library, out)

    def test_most_socket_reaches_the_daemon(self):
        """Granted `most`, the manager's MOST socket reaches the daemon at its
        number (seam S6); without the grant the daemon gets neither the socket
        nor the variable, and keeps its own DSI client."""
        ours, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.addCleanup(ours.close)
        fd = next(n for n in range(3, 8) if not fd_open(n))
        os.dup2(theirs.fileno(), fd)
        theirs.close()
        self.track(fd)
        proc, ready_r = self.launch(mode="connected", extra_fds=(fd,), extra_env={
            "NBT_BRIDGE": "1.9", "NBT_BRIDGE_CAPS": "status,most", "NBT_MOST_FD": str(fd)})
        os.close(fd)
        self.fds.remove(fd)
        self.assertEqual(read_byte(ready_r, 5), b"R")
        start = self.records("start")[0]
        self.assertEqual(start["env"]["NBT_MOST_FD"], str(fd))
        self.assertTrue(start["most_fd_open"])
        ours.settimeout(5)
        self.assertEqual(ours.recv(64), b"fake most")
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertIn("MOST: through the manager (fd %d)" % fd, out)

        proc, ready_r = self.launch(mode="connected", extra_env={"NBT_MOST_FD": "6"})
        self.assertEqual(read_byte(ready_r, 5), b"R")
        start = self.records("start")[-1]
        self.assertEqual(start["env"]["NBT_MOST_FD"], "")
        self.assertFalse(start["most_fd_open"])
        proc.send_signal(signal.SIGTERM)
        self.assertEqual(self.finish(proc)[0], 0)

    def test_microphone_from_the_manager_reaches_the_daemon(self):
        """Granted `mic`, the daemon gets the manager's microphone as its
        descriptor 5 (NBT_MIC_FD=5) and asks for it there instead of opening
        the car's (seam S10). Not granted, NBT_MIC_FD= instead."""
        ours, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.addCleanup(ours.close)
        mic_fd = next(n for n in range(8, 64) if not fd_open(n))
        os.dup2(theirs.fileno(), mic_fd)
        theirs.close()
        self.track(mic_fd)
        proc, ready_r = self.launch(mode="connected", extra_fds=(mic_fd,), extra_env={
            "NBT_BRIDGE": "1.16", "NBT_BRIDGE_CAPS": "status,hold,mic", "NBT_MIC_FD": str(mic_fd)})
        os.close(mic_fd)
        self.fds.remove(mic_fd)
        self.assertEqual(read_byte(ready_r, 5), b"R")
        start = self.records("start")[0]
        self.assertEqual(start["env"]["NBT_MIC_FD"], "5")
        self.assertTrue(start["mic_fd_open"])
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertIn("microphone: through the manager (daemon fd 5)", out)

        proc, ready_r = self.launch(mode="connected", extra_env={
            "NBT_BRIDGE": "1.16", "NBT_BRIDGE_CAPS": "status,hold", "NBT_MIC_FD": "13"})
        self.assertEqual(read_byte(ready_r, 5), b"R")
        start = self.records("start")[-1]
        self.assertEqual(start["env"]["NBT_MIC_FD"], "")
        self.assertFalse(start["mic_fd_open"])
        proc.send_signal(signal.SIGTERM)
        self.assertEqual(self.finish(proc)[0], 0)

    def test_someip_from_the_manager_reaches_the_daemon(self):
        """Granted `someip`, the daemon gets the manager's SOME/IP channel as
        its descriptor 4 (NBT_SOMEIP_FD=4) and opens its KOMBI connections
        through it (seam S12). Not granted, NBT_SOMEIP_FD= instead."""
        ours, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.addCleanup(ours.close)
        someip_fd = next(n for n in range(8, 64) if not fd_open(n))
        os.dup2(theirs.fileno(), someip_fd)
        theirs.close()
        self.track(someip_fd)
        proc, ready_r = self.launch(mode="connected", extra_fds=(someip_fd,), extra_env={
            "NBT_BRIDGE": "1.18", "NBT_BRIDGE_CAPS": "status,someip", "NBT_SOMEIP_FD": str(someip_fd)})
        os.close(someip_fd)
        self.fds.remove(someip_fd)
        self.assertEqual(read_byte(ready_r, 5), b"R")
        start = self.records("start")[0]
        self.assertEqual(start["env"]["NBT_SOMEIP_FD"], "4")
        self.assertTrue(start["someip_fd_open"])
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertIn("SOME/IP: through the manager (daemon fd 4)", out)

        proc, ready_r = self.launch(mode="connected", extra_env={
            "NBT_BRIDGE": "1.18", "NBT_BRIDGE_CAPS": "status", "NBT_SOMEIP_FD": "14"})
        self.assertEqual(read_byte(ready_r, 5), b"R")
        start = self.records("start")[-1]
        self.assertEqual(start["env"]["NBT_SOMEIP_FD"], "")
        self.assertFalse(start["someip_fd_open"])
        proc.send_signal(signal.SIGTERM)
        self.assertEqual(self.finish(proc)[0], 0)

    def test_wifi_spp_tap_and_capture_from_the_manager_reach_the_daemon(self):
        """Granted `wifi`, `spp`, `tap` and `capture`, the daemon gets the
        manager's channels as its descriptors 9 to 12 (seams S18-S20, S24).
        Not granted, each variable is emptied: that part stays off."""
        names = ("NBT_WIFI_FD", "NBT_SPP_FD", "NBT_TAP_FD", "NBT_CAPTURE_FD")
        fds, extra = [], {"NBT_BRIDGE": "1.22", "NBT_BRIDGE_CAPS": "status,wifi,spp,tap,capture"}
        for name in names:
            ours, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM)
            self.addCleanup(ours.close)
            fd = next(n for n in range(13, 64) if not fd_open(n))
            os.dup2(theirs.fileno(), fd)
            theirs.close()
            self.track(fd)
            fds.append(fd)
            extra[name] = str(fd)
        proc, ready_r = self.launch(mode="connected", extra_fds=tuple(fds), extra_env=extra)
        for fd in fds:
            os.close(fd)
            self.fds.remove(fd)
        self.assertEqual(read_byte(ready_r, 5), b"R")
        start = self.records("start")[0]
        for name, daemon_fd in zip(names, ("9", "10", "11", "12")):
            self.assertEqual(start["env"][name], daemon_fd)
            self.assertTrue(start["links_open"][name])
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertIn("Wi-Fi: through the manager (daemon fd 9)", out)
        self.assertIn("Bluetooth serial links: through the manager (daemon fd 10)", out)
        self.assertIn("traffic copies: through the manager (daemon fd 11)", out)
        self.assertIn("favourites bar: through the manager (daemon fd 12)", out)

        proc, ready_r = self.launch(mode="connected", extra_env={
            "NBT_BRIDGE": "1.22", "NBT_BRIDGE_CAPS": "status", "NBT_WIFI_FD": "17", "NBT_SPP_FD": "18",
            "NBT_TAP_FD": "19", "NBT_CAPTURE_FD": "20"})
        self.assertEqual(read_byte(ready_r, 5), b"R")
        start = self.records("start")[-1]
        for name in names:
            self.assertEqual(start["env"][name], "")
            self.assertFalse(start["links_open"][name])
        proc.send_signal(signal.SIGTERM)
        self.assertEqual(self.finish(proc)[0], 0)

    def test_usb_from_the_manager_reaches_the_daemon(self):
        """Granted `accessory`, the daemon gets the manager's USB channel as
        its descriptor 8 (NBT_ACCESSORY_FD=8): phones on USB go through it
        (seam S16). Not granted, NBT_ACCESSORY_FD= instead."""
        ours, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_STREAM)
        self.addCleanup(ours.close)
        accessory_fd = next(n for n in range(9, 64) if not fd_open(n))
        os.dup2(theirs.fileno(), accessory_fd)
        theirs.close()
        self.track(accessory_fd)
        proc, ready_r = self.launch(mode="connected", extra_fds=(accessory_fd,), extra_env={
            "NBT_BRIDGE": "1.19", "NBT_BRIDGE_CAPS": "status,accessory",
            "NBT_ACCESSORY_FD": str(accessory_fd)})
        os.close(accessory_fd)
        self.fds.remove(accessory_fd)
        self.assertEqual(read_byte(ready_r, 5), b"R")
        start = self.records("start")[0]
        self.assertEqual(start["env"]["NBT_ACCESSORY_FD"], "8")
        self.assertTrue(start["accessory_fd_open"])
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertIn("USB: through the manager (daemon fd 8)", out)

        proc, ready_r = self.launch(mode="connected", extra_env={
            "NBT_BRIDGE": "1.19", "NBT_BRIDGE_CAPS": "status", "NBT_ACCESSORY_FD": "15"})
        self.assertEqual(read_byte(ready_r, 5), b"R")
        start = self.records("start")[-1]
        self.assertEqual(start["env"]["NBT_ACCESSORY_FD"], "")
        self.assertFalse(start["accessory_fd_open"])
        proc.send_signal(signal.SIGTERM)
        self.assertEqual(self.finish(proc)[0], 0)

    def test_panel_from_the_manager_reaches_the_daemon(self):
        """Granted `hold` and `panel` with the daemon's own surfaces, the daemon
        gets NBT_PANEL and its picture's surface, and runs no
        LayerManagerControl for them (seam S11). Other surfaces, or no grant:
        NBT_PANEL= instead, and it places them itself."""
        hold_path = os.path.join(self.shmem, "nbt-bridge1-android-auto.hold")
        answer_path = os.path.join(self.shmem, "nbt-bridge1-android-auto.hmi")
        for caps, panel, passed in (("status,hold,panel", "1282,1281,1283", "1282,1281,1283"),
                                    ("status,hold,panel", "1290,1281,1283", ""),
                                    ("status,hold", "1282,1281,1283", "")):
            hold_fd = self.track(os.open(hold_path, os.O_RDWR | os.O_CREAT | os.O_TRUNC, 0o600))
            proc, ready_r = self.launch(mode="connected", extra_fds=(hold_fd,), extra_env={
                "NBT_BRIDGE": "1.17", "NBT_BRIDGE_CAPS": caps, "NBT_HOLD_FD": str(hold_fd),
                "NBT_HOLD_STATE": answer_path, "NBT_PANEL": panel})
            os.close(hold_fd)
            self.fds.remove(hold_fd)
            self.assertEqual(read_byte(ready_r, 5), b"R")
            start = self.records("start")[-1]
            self.assertEqual(start["env"]["NBT_PANEL"], passed, caps + " " + panel)
            if passed:
                self.assertEqual(start["env"]["NBT_AA_SURFACE"], "1282")
            proc.send_signal(signal.SIGTERM)
            code, out = self.finish(proc)
            self.assertEqual(code, 0, out)
            self.assertEqual("panel: composed by the manager (surfaces 1282,1281,1283)" in out,
                             bool(passed))

    def test_controller_from_the_manager_reaches_the_daemon_with_its_most_socket(self):
        """Granted `controller` with `hold` and `most`, the daemon gets the
        manager's controller states as its descriptor 7 (NBT_CONTROLLER_FD=7)
        next to the MOST socket, and reads them instead of the controller's
        MOST messages (seam S8). Without `most`, NBT_CONTROLLER_FD= instead."""
        def high(sock):  # off the low numbers the MOST descriptor must take
            moved = socket.socket(fileno=fcntl.fcntl(sock.fileno(), fcntl.F_DUPFD, 100))
            sock.close()
            return moved
        most_ours, most_theirs = map(high, socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM))
        ctl_ours, ctl_theirs = map(high, socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM))
        self.addCleanup(most_ours.close)
        self.addCleanup(ctl_ours.close)
        most_fd = next(n for n in range(3, 7) if not fd_open(n))
        ctl_fd = next(n for n in range(8, 64) if not fd_open(n))
        for fd, end in ((most_fd, most_theirs), (ctl_fd, ctl_theirs)):
            os.dup2(end.fileno(), fd)
            end.close()
            self.track(fd)
        proc, ready_r = self.launch(mode="connected", extra_fds=(most_fd, ctl_fd), extra_env={
            "NBT_BRIDGE": "1.15", "NBT_BRIDGE_CAPS": "status,hold,most,controller",
            "NBT_MOST_FD": str(most_fd), "NBT_CONTROLLER_FD": str(ctl_fd)})
        for fd in (most_fd, ctl_fd):
            os.close(fd)
            self.fds.remove(fd)
        self.assertEqual(read_byte(ready_r, 5), b"R")
        start = self.records("start")[0]
        self.assertEqual(start["env"]["NBT_MOST_FD"], str(most_fd))
        self.assertEqual(start["env"]["NBT_CONTROLLER_FD"], "7")
        self.assertTrue(start["most_fd_open"])
        self.assertTrue(start["controller_fd_open"])
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertIn("controller: through the manager (daemon fd 7)", out)

        proc, ready_r = self.launch(mode="connected", extra_env={
            "NBT_BRIDGE": "1.15", "NBT_BRIDGE_CAPS": "status,hold", "NBT_CONTROLLER_FD": "8"})
        self.assertEqual(read_byte(ready_r, 5), b"R")
        start = self.records("start")[-1]
        self.assertEqual(start["env"]["NBT_CONTROLLER_FD"], "")
        self.assertFalse(start["controller_fd_open"])
        proc.send_signal(signal.SIGTERM)
        self.assertEqual(self.finish(proc)[0], 0)

    def test_touch_from_the_manager_reaches_the_daemon_as_the_car_sends_it(self):
        """Granted `hold` and `touch`, the manager's frames on NBT_TOUCH_FD go to
        the daemon's touch forwarder on a loopback port (NBT_TOUCH_PORT, not the
        car's), as the touch controller's 12-record messages; a lost frame
        lifts every finger first."""
        ours, theirs = socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM)
        self.addCleanup(ours.close)
        fd = next(n for n in range(12, 64) if not fd_open(n))
        os.dup2(theirs.fileno(), fd)
        theirs.close()
        self.track(fd)
        proc, ready_r = self.launch(mode="connected", extra_fds=(fd,), extra_env={
            "NBT_BRIDGE": "1.14", "NBT_BRIDGE_CAPS": "status,hold,touch", "NBT_TOUCH_FD": str(fd)})
        os.close(fd)
        self.fds.remove(fd)
        self.assertEqual(read_byte(ready_r, 5), b"R")
        env = self.records("start")[0]["env"]
        self.assertNotEqual(env["NBT_TOUCH_PORT"], "30567")
        self.assertEqual(env["NBT_TOUCH_CONNECT"], "0")

        def frame(sequence, *contacts):  # NBT Manager's frame: 'T', 1, count, 0, ...
            head = b"T\x01" + bytes([len(contacts), 0]) + sequence.to_bytes(4, "little")
            head += (1440).to_bytes(2, "little") + (540).to_bytes(2, "little")
            return head + b"".join(bytes([i, st]) + x.to_bytes(2, "little") + y.to_bytes(2, "little")
                                   for i, st, x, y in contacts)

        ours.send(frame(1, (0, 1, 100, 200)))
        ours.send(frame(3, (0, 2, 110, 210)))  # frame 2 lost
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline and len(self.records("touch")) < 3:
            time.sleep(0.05)
        got = [bytes.fromhex(r["data"]) for r in self.records("touch")]
        self.assertEqual(len(got), 3)
        for message in got:
            self.assertEqual(len(message), 112)
            self.assertEqual(message[:8], b"\xB0\x04\x80\x02\x00\x00\x00\x68")
            self.assertEqual([message[16 + 8 * r + 1] for r in range(12)],
                             [0xC5] + [0xC1] * 10 + [0xC3])
        # Record numbers run on across messages; the stream is records 4..11's data.
        seqs = [m[16 + 8 * r + 3] for m in got for r in range(12)]
        self.assertEqual(seqs, list(range(36)))
        stream = lambda m: b"".join(m[16 + 8 * r + 4:16 + 8 * r + 8] for r in range(4, 12))
        self.assertEqual(stream(got[0])[1:8], b"\x01\x00\x64\x00\xc8\x08\x10")
        self.assertEqual(stream(got[1])[1], 0)  # every finger lifted
        self.assertEqual(stream(got[2])[1:8], b"\x01\x00\x6e\x00\xd2\x08\x20")
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertIn("touch: through the manager (loopback port %s)" % env["NBT_TOUCH_PORT"], out)

        proc, ready_r = self.launch(mode="connected")  # no grant: the car's port, as before
        self.assertEqual(read_byte(ready_r, 5), b"R")
        self.assertNotIn("NBT_TOUCH_PORT", self.records("start")[-1]["env"])
        proc.send_signal(signal.SIGTERM)
        self.assertEqual(self.finish(proc)[0], 0)

    def test_net_only_gets_nothing_new(self):
        proc, ready_r = self.launch(mode="connected", extra_env={"NBT_AUDIO_CONN": "0",
                                                                 "NBT_AUDIO_A2I": "../x"})
        self.assertEqual(read_byte(ready_r, 5), b"R")
        env = self.records("start")[0]["env"]
        self.assertEqual((env["NBT_KEEP_PF"], env["NBT_PF_AUTO"]), ("1", "0"))
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertIn("bridge: focus hold off, car data off, network rules tcp:5277@uap0+wfd0", out)

    def test_no_port_from_the_manager_no_start(self):
        """Without `net` the daemon would need the car's firewall off: not started (seam S17)."""
        proc, ready_r = self.launch(mode="connected", net=False)
        code, out = self.finish(proc)
        self.assertNotEqual(code, 0, out)
        self.assertIn("NBT Manager opened no port for the phone (net): not started", out)
        self.assertEqual(self.records("start"), [])

    def test_package_declares_the_car_data_it_reads(self):
        root = os.path.join(os.path.dirname(__file__), "..")
        with open(os.path.join(root, "src", "protocol.hpp")) as f:
            names = re.findall(r'^const char kCds\w+\[\] = "([^"]+)";', f.read(), re.M)
        with open(os.path.join(root, "release", "package.args")) as f:
            lines = f.read().split("\n")
        self.assertEqual(lines[lines.index("--bridge-cds") + 1], ",".join(names))
        self.assertEqual(lines[lines.index("--bridge-net") + 1], "tcp:5277@uap0+wfd0")

    # ---- the phone page (src/phone_page.cpp) ----

    def page(self):
        """The page, as NBT Manager's worker reads it: until two reads agree. The
        application rewrites it in place, so one read may catch it halfway."""
        last = None
        while True:
            with open(self.page_path, "rb") as f:
                now = f.read()
            if now == last:
                return now.decode()
            last = now

    def tap(self, widget, value=""):
        """The phone's tap, as NBT Manager's worker writes it."""
        self.sequence += 1
        self.event_lines = (self.event_lines + ["%d\t%s\t%s\n" % (self.sequence, widget, value)])[-16:]
        with open(self.events_path + ".new", "w") as f:
            f.write("".join(self.event_lines))
        os.rename(self.events_path + ".new", self.events_path)

    def heartbeats_through(self, ready_r, predicate, timeout):
        """Reads heartbeats (at most 3 s apart) until `predicate` holds."""
        deadline = time.monotonic() + timeout
        while not predicate():
            self.assertLess(time.monotonic(), deadline)
            self.assertEqual(read_byte(ready_r, 3), b"R", "a heartbeat was missed")

    def test_phone_page_shows_the_connection_and_restarts_android_auto(self):
        proc, ready_r = self.launch(mode="connected", settings={"connection": "wifi-hotspot"},
                                    page=True)
        self.assertEqual(read_byte(ready_r, 5), b"R")
        self.assertTrue(self.wait_for(lambda: "Connected (Wi-Fi)" in self.page()), self.page())
        page = self.page()
        self.assertIn("title\tAndroid Auto\n", page)
        self.assertIn("text\tConnected (Wi-Fi)\n", page)
        self.assertIn("text\tConnection: Wi-Fi hotspot (CarPlay)\n", page)
        self.assertNotIn("USB", page)
        self.assertRegex(page, r"text\tNBT-AAD \d+\.\d+")
        self.assertIn("button\trestart\tRestart Android Auto\n", page)
        old_pid = self.records("start")[0]["pid"]
        # The daemon never sees the page's descriptor.
        self.assertNotIn(self.page_path, [os.readlink("/proc/%d/fd/%s" % (old_pid, fd))
                                          for fd in os.listdir("/proc/%d/fd" % old_pid)])

        self.tap("restart")
        self.heartbeats_through(ready_r, lambda: len(self.records("start")) == 2, 10)
        self.assertIn({"event": "word", "word": "quit"}, self.records())
        new = self.records("start")[1]
        self.assertNotEqual(new["pid"], old_pid)
        self.assertEqual(new["env"], self.records("start")[0]["env"])  # the same settings
        self.assertTrue(self.wait_for(lambda: "button\trestart\t" in self.page()), self.page())
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertIn("phone: restarting Android Auto", out)
        self.assertIn("restart: daemon answers", out)

    def test_phone_page_in_the_managers_language(self):
        proc, ready_r = self.launch(mode="connected", settings={"connection": "wifi-hotspot"},
                                    extra_env={"NBT_LANGUAGE": "fr"}, page=True)
        self.assertEqual(read_byte(ready_r, 5), b"R")
        self.assertTrue(self.wait_for(lambda: "Connecté (Wi-Fi)" in self.page()), self.page())
        page = self.page()
        self.assertIn("text\tConnexion : Point d'accès Wi-Fi (CarPlay)\n", page)
        self.assertIn("button\trestart\tRedémarrer Android Auto\n", page)
        # The car's status line stays English: NBT Manager shows ASCII there.
        self.heartbeats_through(ready_r, lambda: "Connected (Wi-Fi)" in self.status(), 10)
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)

    def test_restart_kills_a_daemon_that_ignores_quit(self):
        proc, ready_r = self.launch(mode="stubborn", page=True)
        self.assertEqual(read_byte(ready_r, 5), b"R")
        old_pid = self.records("start")[0]["pid"]
        self.tap("restart")
        self.assertTrue(self.wait_for(lambda: "Restarting Android Auto" in self.page()))
        self.assertNotIn("button\trestart", self.page())
        self.heartbeats_through(ready_r, lambda: len(self.records("start")) == 2, 15)
        self.assertNotEqual(self.records("start")[1]["pid"], old_pid)
        self.assertFalse(os.path.exists("/proc/%d" % old_pid) and
                         open("/proc/%d/stat" % old_pid).read().split()[2] != "Z")
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc, timeout=30)
        self.assertEqual(code, 0, out)

    def test_taken_port_restarts_the_daemon_and_stops_what_it_left(self):
        proc, ready_r = self.launch(mode="taken")
        self.assertEqual(read_byte(ready_r, 5), b"R")
        self.assertTrue(self.wait_for(lambda: self.records("orphan")))
        orphan = self.records("orphan")[0]["pid"]
        old_pid = self.records("start")[0]["pid"]
        self.heartbeats_through(ready_r, lambda: len(self.records("start")) == 2, 10)
        self.assertNotEqual(self.records("start")[1]["pid"], old_pid)
        self.assertIn({"event": "word", "word": "quit"}, self.records())

        def gone(pid):
            try:
                with open("/proc/%d/stat" % pid) as f:
                    return f.read().rsplit(")", 1)[1].split()[0] == "Z"
            except OSError:
                return True
        self.assertTrue(self.wait_for(lambda: gone(orphan)))
        # The new daemon's log has no such line: no second restart.
        until = time.monotonic() + 2.5
        self.heartbeats_through(ready_r, lambda: time.monotonic() >= until, 6)
        self.assertEqual(len(self.records("start")), 2)
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertIn("restarting it (1 of 3)", out)
        self.assertIn("restart: 1 process(es) the daemon left stopped", out)
        self.assertIn("restart: daemon answers", out)

    def test_no_page_without_companion(self):
        proc, ready_r = self.launch(mode="connected")
        self.assertEqual(read_byte(ready_r, 5), b"R")
        proc.send_signal(signal.SIGTERM)
        code, out = self.finish(proc)
        self.assertEqual(code, 0, out)
        self.assertIn("phone page off", out)

    def test_package_declares_bridge_122_and_its_page(self):
        root = os.path.join(os.path.dirname(__file__), "..")
        with open(os.path.join(root, "release", "package.args")) as f:
            lines = f.read().split("\n")
        self.assertEqual(lines[lines.index("--bridge") + 1], "1.22")  # capture
        # Only through the manager (seam S17): its hold and its port required.
        self.assertEqual(lines[lines.index("--bridge-uses") + 1], "hold,net")
        self.assertEqual(lines[lines.index("--bridge-optional") + 1],
                         "status,car-data,companion,most,touch,controller,mic,panel,someip,dsi,accessory,wifi,spp,tap,"
                         "capture")
        # Tap: the gesture camera (UDP) and iDrive's requests to the KOMBI (TCP), on vlan73 only.
        self.assertEqual(lines[lines.index("--bridge-tap") + 1], "udp:30567@vlan73,tcp:30502@vlan73")
        # DSI: Bluetooth GAP and the hands-free audio service only.
        self.assertEqual([r.split(":")[0] for r in lines[lines.index("--bridge-dsi") + 1].split(",")],
                         ["BSS_GAP.SGBluetoothGap", "Nuance_ATP_Audio_Service.DSCPSpeechHandsfreeAudio"])
        # SOME/IP: the KOMBI's route guidance and media list, never b006.0001.
        self.assertEqual(lines[lines.index("--bridge-someip") + 1],
                         "kombi:b006:0002-0004+0009-000c+000e+0010,kombi:b00e:0001-0005+0007-000b")
        # The MOST policy: NBT-AAD's functions, sends only to the HUD/cluster
        # navigation terminal, the steering wheel's device control (the
        # controller's come with `controller`); the manager's limits.
        policy = lines[lines.index("--bridge-most") + 1].split(",")
        self.assertEqual([r for r in policy if r.startswith("tx:")], ["tx:82.00.*"])
        self.assertTrue(len(policy) <= 48 and len(",".join(policy)) <= 640)
        self.assertEqual([r for r in policy if r.startswith("ctl:")], ["ctl:15.02"])
        self.assertFalse([r for r in policy if r[3:5] == "E5"])


if __name__ == "__main__":
    unittest.main()
