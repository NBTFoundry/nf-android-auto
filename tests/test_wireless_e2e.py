# SPDX-License-Identifier: MPL-2.0
"""Android Auto's wireless start on the original NBT, end to end on the host
(make test-wireless, docs/original-nbt.md): NBT Manager's real worker (its
host build, as a qnx6.5-x86 unit: Bluetooth GAP 23.1 through its fake DSI
services, iDrive's access point through a fake uaputl) starts the real
adapter with the real NBT-AAD daemon (the Makefile's host build as the
original NBT), the Connection setting on the car's Wi-Fi (an explicit
choice there). A fake phone then does what a phone does:

- the daemon registers Android Auto's SPP record; the phone's ServiceRequest
  comes back; the manager answers with ServiceConnect, which makes
  /dev/btspp0 (here: a pseudo-terminal appears in the manager's SPP folder
  once the fake services saw ServiceConnect);
- over that link the daemon sends the start (172.16.222.1:5277) and the
  access point (SSID, passphrase, BSSID, WPA2) as the manager read them; the
  phone accepts;
- the phone connects to 172.16.222.1:5277 from 172.16.222.100 and gets the
  daemon's Android Auto VersionRequest; it answers VersionResponse and gets
  the TLS ClientHello. No phone TLS here: the test stops there.

The phone's ServiceRequest names the service the daemon registered
("AndroidAuto"): the manager's fake services are built here with that name
(NF_AA_GAP_SERVICE, e.g. SPP, to try another).

It runs in unprivileged network and mount namespaces (unshare -rnm): uap0 is
a dummy interface there, so the daemon binds and filters as on the car and
nothing listens outside, and /dev is the namespace's own (/dev/shmem for the
daemon's RAM log and state files, its own pseudo-terminals). Needs
NF_AA_WIRELESS_APP (the adapter with the daemon), NBT_MGR_BUILD (the
manager's managerd-test) and NBT_MGR_DIR (its tests' fakes)."""

import hashlib
import os
import select
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import tty
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
APP = os.environ.get("NF_AA_WIRELESS_APP", "")
MGR_BUILD = Path(os.environ.get("NBT_MGR_BUILD", "/nonexistent"))
MGR_DIR = Path(os.environ.get("NBT_MGR_DIR", HERE.parent.parent / "manager"))

AP_IP, PHONE_IP, AP_MAC = "172.16.222.1", "172.16.222.100", "02:00:00:00:22:01"
SSID, PASSPHRASE = "NBT test AP", "nbt-e2e-passphrase"
AA_UUID = "4DE17A00-52CB-11E6-BDF4-0800200C9A66"
GAP_SERVICE = os.environ.get("NF_AA_GAP_SERVICE", "AndroidAuto")

# The namespace's /dev: a tmpfs with the host's character devices, its own
# pseudo-terminals and /dev/shmem (/dev/shm, which the host adapter reads,
# the same folder).
PRIVATE_DEV = """set -e
host=$(mktemp -d)
mount --rbind /dev "$host"
mount -t tmpfs -o mode=755 nbt-dev /dev
for n in null zero full random urandom tty; do touch /dev/$n; mount --bind "$host/$n" /dev/$n; done
mkdir /dev/shmem /dev/pts
chmod 1777 /dev/shmem
ln -s shmem /dev/shm
mount -t devpts -o newinstance,ptmxmode=0666,mode=620 devpts /dev/pts
ln -s pts/ptmx /dev/ptmx
ln -s /proc/self/fd /dev/fd
exec "$@"
"""


def x86_package_lines():
    with open(HERE.parent / "release" / "package-x86.args") as f:
        return [line.rstrip("\n") for line in f if not line.startswith("#")]


def arg(lines, name):
    return lines[lines.index(name) + 1]


def varint(value):
    out = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        out.append(byte | (0x80 if value else 0))
        if not value:
            return bytes(out)


def fields(payload):
    """A protobuf message's fields: {number: value}, strings decoded."""
    out, at = {}, 0
    while at < len(payload):
        key, at = read_varint(payload, at)
        number, wire = key >> 3, key & 7
        if wire == 0:
            out[number], at = read_varint(payload, at)
        elif wire == 2:
            size, at = read_varint(payload, at)
            out[number] = payload[at:at + size].decode()
            at += size
        else:
            raise ValueError("wire type %d" % wire)
    return out


def read_varint(data, at):
    value = shift = 0
    while True:
        byte = data[at]
        at += 1
        value |= (byte & 0x7F) << shift
        shift += 7
        if not byte & 0x80:
            return value, at


def wpp(message_id, payload=b""):
    """A wireless start message: length, id, payload (wireless_setup.cpp)."""
    return len(payload).to_bytes(2, "big") + message_id.to_bytes(2, "big") + payload


class Link:
    """The phone's end of the Bluetooth serial link."""

    def __init__(self, fd):
        self.fd, self.buffer = fd, b""

    def message(self, timeout):
        deadline = time.monotonic() + timeout
        while True:
            if len(self.buffer) >= 4:
                size = int.from_bytes(self.buffer[:2], "big")
                if len(self.buffer) >= 4 + size:
                    ident = int.from_bytes(self.buffer[2:4], "big")
                    body, self.buffer = self.buffer[4:4 + size], self.buffer[4 + size:]
                    return ident, body
            left = deadline - time.monotonic()
            if left <= 0 or not select.select([self.fd], [], [], left)[0]:
                return None, None
            self.buffer += os.read(self.fd, 4096)

    def send(self, message_id, payload=b""):
        os.write(self.fd, wpp(message_id, payload))


def recv_exact(sock, size):
    data = b""
    while len(data) < size:
        part = sock.recv(size - len(data))
        if not part:
            raise ConnectionError("closed after %d bytes" % len(data))
        data += part
    return data


def aa_frame(sock):
    """One Android Auto frame: channel, flags, payload (single frames only)."""
    header = recv_exact(sock, 4)
    return header[0], header[1], recv_exact(sock, int.from_bytes(header[2:4], "big"))


@unittest.skipUnless(APP and (MGR_BUILD / "managerd-test").exists(),
                     "make test-wireless (NF_AA_WIRELESS_APP and NBT_MGR_BUILD)")
class WirelessEndToEnd(unittest.TestCase):
    def test_original_nbt_car_wifi_start_reaches_the_android_auto_session(self):
        if os.environ.get("NF_AA_NETNS") != "1":
            if not shutil.which("unshare") or not shutil.which("ip"):
                self.skipTest("needs unshare and ip")
            unshare = ["unshare", "-rnm", "--propagation", "private", "sh", "-c", PRIVATE_DEV, "sh"]
            probe = subprocess.run(unshare + ["true"], capture_output=True)
            if probe.returncode:
                self.skipTest("no unprivileged namespaces: %s" % probe.stderr.decode().strip())
            child = subprocess.run(
                unshare + [sys.executable, "-m", "unittest", "-v",
                           "test_wireless_e2e.WirelessEndToEnd"],
                cwd=HERE, env=dict(os.environ, NF_AA_NETNS="1"), capture_output=True, text=True,
                timeout=240)
            self.assertEqual(child.returncode, 0, child.stdout + child.stderr)
            self.assertNotIn("skipped", child.stderr)
            return
        self.run_in_namespace()

    # ---- inside the namespace ----

    def run_in_namespace(self):
        for command in (["ip", "link", "set", "lo", "up"],
                        ["ip", "link", "add", "uap0", "type", "dummy"],
                        ["ip", "link", "set", "uap0", "address", AP_MAC],
                        ["ip", "addr", "add", AP_IP + "/24", "dev", "uap0"],
                        ["ip", "addr", "add", PHONE_IP + "/24", "dev", "uap0"],
                        ["ip", "link", "set", "uap0", "up"]):
            subprocess.run(command, check=True)
        self.tmp = tempfile.mkdtemp(prefix="nf-aa-e2e-")
        self.addCleanup(shutil.rmtree, self.tmp, True)
        self.root = Path(self.tmp) / "root"
        self.prepare_manager()
        self.prepare_link()
        worker, command = self.worker()
        try:
            self.assertEqual(command("START test"), "OK")
            self.phone()
        except BaseException:
            sys.stderr.write(self.diagnostics())
            raise
        finally:
            try:
                command("STOP test")
                self.wait_for(lambda: "daemon: stopped" in self.app_log() or
                              "nbt-aad shutdown complete" in self.daemon_log(), 15, fail=False)
                command("QUIT")
            except (OSError, ValueError):
                pass
            if worker.poll() is None:
                worker.kill()
            worker.communicate()
            keep = os.environ.get("NF_AA_E2E_LOGS")  # a folder for the parts' logs
            if keep:
                Path(keep, "e2e-logs.txt").write_text(self.diagnostics(whole=True))
        log = self.daemon_log()
        # The manager's hotspot facts, never Wi-Fi Direct's, and the start on uap0.
        self.assertIn("[Wireless] Wi-Fi source: CARPLAY", log)
        self.assertIn("[Wireless] NBT Manager: CarPlay hotspot up on uap0, name known, 1 passphrase(s)", log)
        self.assertIn("[TcpServer] listening on %s:5277" % AP_IP, log)
        self.assertIn("[Wireless] handshake done", log)
        self.assertIn("[TcpServer] Incoming Android Auto connection from %s" % PHONE_IP, log)
        self.assertIn("[AASession] >>> VersionResponse: Major=1, Minor=7, Status=0 (SUCCESS", log)
        self.assertNotIn(PASSPHRASE, self.app_log())

    def prepare_manager(self):
        root = self.root
        for part in ("data/test", "apps/test/bin", "state/test", "state/manager", "trust/apps",
                     "trust/keys", "manager", "dev", "conn"):
            (root / part).mkdir(parents=True, mode=0o700)
        for path in [root, *root.rglob("*")]:
            path.chmod(0o700)
        app = root / "apps/test/bin/app"
        shutil.copyfile(APP, app)
        app.chmod(0o700)
        lines = x86_package_lines()
        digest = hashlib.sha256(app.read_bytes()).hexdigest()
        # The x86 package's bridge, without what this test does not grant
        # (car data, MOST, SOME/IP, taps, USB, touch, the phone page).
        optional = [c for c in arg(lines, "--bridge-optional").split(",")
                    if c in ("status", "panel", "dsi", "wifi", "spp")]
        dsi = [d for d in arg(lines, "--bridge-dsi").split(",") if d.startswith("BSS_GAP.")]
        self.private("state/test/installed",
                     "NBTSTATE9\nsequence=00000000000000000001\nhighwater=00000000000000000001\n"
                     f"version=v1\nsha256={digest}\n"
                     f"bridge={arg(lines, '--bridge')}\nbridge-uses={arg(lines, '--bridge-uses')}\n"
                     f"bridge-optional={','.join(optional)}\n"
                     f"bridge-net={arg(lines, '--bridge-net')}\nbridge-dsi={','.join(dsi)}\n")
        self.private("trust/apps/test.conf", "NBTAPP1\ncompat=demo-1\n")
        self.private("manager/debug.log", "")
        settings = [lines[i + 1] for i, line in enumerate(lines) if line == "--setting"]
        self.assertIn("connection|Connection|auto|auto,wifi-hotspot,usb", settings)
        self.private("state/test/settings.schema",
                     "NBTSETTINGS1\n" + "".join("setting=%s\n" % s for s in settings))
        self.private("state/test/settings", "NBTVALUES1\nconnection=wifi-hotspot\n")
        self.daemon_log_path = Path("/dev/shmem/nbt-aad.log")  # its RAM log
        tool = root / "uaputl"
        tool.write_text("#!/bin/sh\n"
                        f"[ \"$1\" = sys_cfg_ssid ] && printf 'SSID = {SSID}\\n' && exit 0\n"
                        f"[ \"$1\" = sys_cfg_wpa_passphrase ] && printf 'WPA passphrase = {PASSPHRASE}\\n'"
                        " && exit 0\nexit 2\n")
        tool.chmod(0o700)
        sys.path.insert(0, str(MGR_DIR / "tests"))
        from test_car_screen import TABLE, fake_wal  # noqa: E402 (the manager's fakes)
        picture = 0x1282
        env = fake_wal(root, TABLE + [(picture, picture, False)])
        self.dsi_log = Path(self.tmp) / "fake-dsi.log"
        env.update({
            "NBT_TEST_PLATFORM": "qnx6.5-x86",
            "NBT_TEST_AP_TOOL": str(tool),
            "NBT_TEST_CONN_ROOT": str(root / "conn"),
            "NBT_TEST_WFD_LIVE": str(root / "no-wfd-live"),
            "NBT_TEST_WIFI_DIRECT_IF": "wfd0",
            "NBT_TEST_SPP_DIR": str(root / "dev"),
            "NBT_TEST_DSI_SERVICES_LIBRARY": self.fake_services(),
            "NBT_FAKE_DSI_SERVICES_LOG": str(self.dsi_log),
            "NBT_FAKE_DSI_GAP_TRIGGER": "1",
            "NBT_TEST_FIREWALL_LOG": str(Path(self.tmp) / "firewall.log"),
        })
        self.worker_env = dict(os.environ, **env)

    def fake_services(self):
        """The manager's fake DSI services, the phone's ServiceRequest naming
        GAP_SERVICE (the source names "AA", the manager's own tests' name)."""
        source = (MGR_DIR / "tests/fake_dsi_services.c").read_text()
        tail = 'append_dsi_str(req, sizeof(req), n, "AA", 0);'
        self.assertEqual(source.count(tail), 1, "the fake's ServiceRequest moved: adapt this test")
        c_file = Path(self.tmp) / "fake_dsi_services.c"
        c_file.write_text(source.replace(tail, tail.replace('"AA"', '"%s"' % GAP_SERVICE)))
        library = Path(self.tmp) / "libfake_dsi_services.so"
        subprocess.run([os.environ.get("CC", "cc"), "-O1", "-fPIC", "-shared", "-pthread",
                        c_file, "-o", library], check=True)
        return str(library)

    def private(self, relative, text):
        path = self.root / relative
        path.write_text(text)
        path.chmod(0o600)

    def prepare_link(self):
        """The phone's pseudo-terminal, behind a link that resolves only once
        the fake services saw ServiceConnect (as /dev/btspp0 appears then)."""
        self.master, self.slave = os.openpty()
        tty.setraw(self.slave)
        self.addCleanup(os.close, self.master)
        self.addCleanup(os.close, self.slave)
        self.pending = Path(self.tmp) / "pending"
        (self.root / "dev/btspp0").symlink_to(self.pending / "pty")

    def open_link(self):
        ready = Path(self.tmp) / "pending.new"
        ready.mkdir()
        (ready / "pty").symlink_to(os.ttyname(self.slave))
        ready.rename(self.pending)

    def worker(self):
        parent, child = socket.socketpair()
        parent.settimeout(10)
        worker = subprocess.Popen([MGR_BUILD / "managerd-test", "--control-fd", str(child.fileno()),
                                   "--root", self.root], pass_fds=(child.fileno(),),
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=self.worker_env)
        child.close()
        self.addCleanup(parent.close)
        stream = parent.makefile("rb")

        def command(line):
            parent.sendall(line.encode() + b"\n")
            return stream.readline().decode().rstrip("\n")

        self.assertEqual(command("HELLO 1"), "HELLO\t1")
        return worker, command

    def phone(self):
        # Bluetooth: the SPP record, the phone's request, the manager's ServiceConnect.
        self.wait_for(lambda: self.dsi_calls("REQUEST BSS_GAP.SGBluetoothGap 18 "), 30)
        registered = self.dsi_calls("REQUEST BSS_GAP.SGBluetoothGap 2c ")
        self.assertTrue(registered)
        self.assertIn(AA_UUID.encode().hex(), registered[0].split()[3])
        connect = bytes.fromhex(self.dsi_calls("REQUEST BSS_GAP.SGBluetoothGap 18 ")[0].split()[3])
        self.assertIn(b"btspp0\x00", connect)
        self.open_link()
        # The wireless start on that link.
        link = Link(self.master)
        start = info = None
        deadline = time.monotonic() + 30
        while (start is None or info is None) and time.monotonic() < deadline:
            ident, body = link.message(2 if start is None else 1.5)
            if ident == 1:
                start = fields(body)
            elif ident == 3:
                info = fields(body)
            elif ident is None and start is not None:
                link.send(2)  # WifiInfoRequest: a daemon not sending it unasked
        self.assertEqual(start, {1: AP_IP, 2: 5277})
        self.assertEqual(info, {1: SSID, 2: PASSPHRASE, 3: AP_MAC.upper(), 4: 8, 5: 1})
        link.send(7, b"\x10" + varint(5277) + b"\x20\x00")  # WifiStartResponse, status 0
        link.send(6, b"\x08\x00")  # WifiConnectStatus 0
        self.wait_for(lambda: "[Wireless] handshake done" in self.daemon_log(), 15)
        # Wi-Fi: the phone joins and connects where it was told.
        sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.addCleanup(sock.close)
        sock.settimeout(10)
        sock.bind((PHONE_IP, 0))
        sock.connect((start[1], start[2]))
        channel, flags, payload = aa_frame(sock)
        self.assertEqual((channel, flags), (0, 3))
        self.assertEqual(payload[:6], b"\x00\x01\x00\x01\x00\x06")  # VersionRequest 1.6
        sock.sendall(b"\x00\x03\x00\x08" + b"\x00\x02\x00\x01\x00\x07\x00\x00")  # VersionResponse 1.7
        channel, flags, payload = aa_frame(sock)
        self.assertEqual((channel, payload[:2]), (0, b"\x00\x03"))  # SSL handshake
        self.assertEqual(payload[2:4], b"\x16\x03")  # a TLS handshake record: the ClientHello
        self.wait_for(lambda: "Sent TLS ClientHello" in self.daemon_log(), 10)

    # ---- what the parts said ----

    def dsi_calls(self, prefix):
        if not self.dsi_log.exists():
            return []
        return [line for line in self.dsi_log.read_text().splitlines() if line.startswith(prefix)]

    def daemon_log(self):
        path = self.daemon_log_path
        return path.read_text(errors="replace") if path.exists() else ""

    def app_log(self):
        path = self.root / "state/test/output.log"
        return path.read_text(errors="replace") if path.exists() else ""

    def diagnostics(self, whole=False):
        def end(text, size):
            return text if whole else text[-size:]
        out = "\n---- application log ----\n" + end(self.app_log(), 4000)
        out += "\n---- daemon log ----\n" + end(self.daemon_log(), 8000)
        if self.dsi_log.exists():
            out += "\n---- DSI calls ----\n" + end(self.dsi_log.read_text(), 3000)
        debug = self.root / "manager/debug.log"
        if debug.exists():
            out += "\n---- manager log ----\n" + end(debug.read_text(), 3000)
        return out

    def wait_for(self, predicate, seconds, fail=True):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            if predicate():
                return True
            time.sleep(0.05)
        if fail and not predicate():
            self.fail("timed out")
        return False


if __name__ == "__main__":
    unittest.main()
