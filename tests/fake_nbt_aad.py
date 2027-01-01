#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""A stand-in for NBT-AAD's daemon in host tests: the parts of its interface
the adapter uses (src/protocol.hpp), driven by the environment.

- `--license`: prints a line and exits 0 (1 with NF_AA_FAKE=broken).
- Otherwise it claims the control port (NBT_CTL_PORT, default 52790) and
  answers "ping" with "pong"; writes its state and status records in
  NF_AA_SHMEM_DIR; appends each word it receives, and once its environment
  and the files in NBT_DATA_DIR, to NF_AA_FAKE_LOG as JSON lines; ends on
  "quit" or SIGTERM.
- NF_AA_FAKE modes: silent (never answers), crash (exits 3 after 1 s), hang
  (stops answering after 1 s), late (answers after 6 s only), stubborn (ignores "quit" and SIGTERM),
  connected (reports a Wi-Fi session), taken (at its first start in
  NF_AA_SHMEM_DIR: leaves a child process behind, as one holding its old
  listener, and logs that the Android Auto port is taken).
- Its own log, nbt-aad.log in NF_AA_SHMEM_DIR, fresh at each start: a start
  line, each word received, a stop line.
- "fake-overlay <overlay> <preview>" from a test rewrites its state record as
  the daemon does when Android Auto comes and goes.
"""
import json
import os
import signal
import socket
import subprocess
import sys
import time

MODE = os.environ.get("NF_AA_FAKE", "")
LOG = os.environ.get("NF_AA_FAKE_LOG")
SHMEM = os.environ.get("NF_AA_SHMEM_DIR", "/dev/shm")


def log(**record):
    if LOG:
        with open(LOG, "a") as f:
            f.write(json.dumps(record) + "\n")


def daemon_log(line, fresh=False):
    with open(os.path.join(SHMEM, "nbt-aad.log"), "w" if fresh else "a") as f:
        f.write(line + "\n")


def write_state(state, overlay=0, preview=0):
    with open(os.path.join(SHMEM, "nbt-aad-state"), "w") as f:
        f.write("%-11.11s %10d %d %d %u\n" % (state, os.getpid(), overlay, preview, 0))


def write_records(state, status):
    write_state(state)
    with open(os.path.join(SHMEM, "nbt-aad-status"), "w") as f:
        f.write(status)


def main():
    # Started by its shell line (Makefile, HOST_DAEMON): "--copy <its path>" first.
    if len(sys.argv) > 2 and sys.argv[1] == "--copy":
        sys.argv = [sys.argv[2]] + sys.argv[3:]
    if len(sys.argv) > 1 and sys.argv[1] == "--license":
        print("fake licence")
        log(event="license", argv0=sys.argv[0])
        return 1 if MODE == "broken" else 0
    running = [True]

    def on_term(signum, frame):
        if MODE != "stubborn":
            running[0] = False

    signal.signal(signal.SIGTERM, on_term)
    if MODE == "stubborn":
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
    port = int(os.environ.get("NBT_CTL_PORT", "52790"))
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", port))
    sock.settimeout(0.1)
    data_dir = os.environ.get("NBT_DATA_DIR", "")
    files = sorted(os.listdir(data_dir)) if os.path.isdir(data_dir) else []
    most_fd = int(os.environ["NBT_MOST_FD"]) if os.environ.get("NBT_MOST_FD", "").isdigit() else -1
    try:
        os.fstat(most_fd)
        most_open = most_fd >= 0
    except OSError:
        most_open = False
    controller_open = False  # the manager's controller states, at the daemon's own descriptor
    if os.environ.get("NBT_CONTROLLER_FD", "").isdigit():
        try:
            os.fstat(int(os.environ["NBT_CONTROLLER_FD"]))
            controller_open = True
        except OSError:
            pass
    mic_open = False  # the manager's microphone, at the daemon's own descriptor
    if os.environ.get("NBT_MIC_FD", "").isdigit():
        try:
            os.fstat(int(os.environ["NBT_MIC_FD"]))
            mic_open = True
        except OSError:
            pass
    someip_open = False  # the manager's SOME/IP channel, at the daemon's own descriptor
    if os.environ.get("NBT_SOMEIP_FD", "").isdigit():
        try:
            os.fstat(int(os.environ["NBT_SOMEIP_FD"]))
            someip_open = True
        except OSError:
            pass
    accessory_open = False  # the manager's phones on USB, at the daemon's own descriptor
    if os.environ.get("NBT_ACCESSORY_FD", "").isdigit():
        try:
            os.fstat(int(os.environ["NBT_ACCESSORY_FD"]))
            accessory_open = True
        except OSError:
            pass
    links_open = {}  # the manager's Wi-Fi, SPP, tap and capture channels, at the daemon's own descriptors
    for name in ("NBT_WIFI_FD", "NBT_SPP_FD", "NBT_TAP_FD", "NBT_CAPTURE_FD"):
        links_open[name] = False
        if os.environ.get(name, "").isdigit():
            try:
                os.fstat(int(os.environ[name]))
                links_open[name] = True
            except OSError:
                pass
    if most_open:  # the manager's MOST socket: a datagram the test reads on its end
        with socket.socket(fileno=os.dup(most_fd)) as most:
            most.send(b"fake most")
    touch = None  # the port the adapter relays the manager's touch frames to
    if os.environ.get("NBT_TOUCH_PORT", "").isdigit():
        touch = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        touch.bind(("0.0.0.0", int(os.environ["NBT_TOUCH_PORT"])))
        touch.setblocking(False)
    log(event="start", pid=os.getpid(), argv0=sys.argv[0], files=files, most_fd_open=most_open,
        controller_fd_open=controller_open, mic_fd_open=mic_open, someip_fd_open=someip_open,
        accessory_fd_open=accessory_open, links_open=links_open,
        env={k: v for k, v in os.environ.items() if k.startswith(("NBT_", "LD_"))})
    daemon_log("[Main] fake daemon started, pid %d" % os.getpid(), fresh=True)
    state = "connected" if MODE == "connected" else "idle"
    if MODE == "connected":
        write_records(state, "connected|1|0|1|wifi")
    else:
        write_records(state, "waiting-phone|1|0|1|-")
    taken_marker = os.path.join(SHMEM, "fake-taken")
    if MODE == "taken" and not os.path.exists(taken_marker):
        open(taken_marker, "w").close()
        child = subprocess.Popen(["sleep", "300"])  # in the daemon's process group
        log(event="orphan", pid=child.pid)
        daemon_log("[TcpServer] could not bind 172.16.222.1:5277 (Address already in use) nor wfd0; "
                   "listening on all interfaces")
    started = time.monotonic()
    while running[0]:
        if MODE == "crash" and time.monotonic() - started > 1.0:
            return 3
        while touch is not None:
            try:
                log(event="touch", data=touch.recv(512).hex())
            except BlockingIOError:
                break
        try:
            word, peer = sock.recvfrom(512)
        except socket.timeout:
            continue
        word = word.decode(errors="replace")
        log(event="word", word=word)
        daemon_log("[Main] word %s" % word)
        if word == "ping":
            age = time.monotonic() - started
            silent = MODE == "silent" or (MODE == "hang" and age > 1.0) or (MODE == "late" and age < 6.0)
            if not silent:
                sock.sendto(b"pong", peer)
        elif word.startswith("fake-overlay "):
            overlay, preview = (int(v) for v in word.split()[1:3])
            write_state(state, overlay, preview)
        elif word == "quit" and MODE != "stubborn":
            running[0] = False
    log(event="stop")
    daemon_log("[Main] fake daemon stopped")
    return 0


if __name__ == "__main__":
    sys.exit(main())
