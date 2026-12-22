# SPDX-License-Identifier: MPL-2.0
"""Run the host renderer under Manager's test worker with a loopback cluster."""
import os
from pathlib import Path
import struct
import time
import unittest
from unittest import mock

import test_app_host


class Renderer(test_app_host.AppHostTests):
    def test_renderer(self):
        cluster = test_app_host.FakeKombi()
        self.addCleanup(cluster.close)
        self.enterContext(mock.patch.dict(os.environ, {"NBT_SOMEIP_KOMBI": f"127.0.0.1:{cluster.port}"}))
        binary = Path(os.environ["HUD_HOST"]).resolve()
        self.script_app("os.environ['NBT_SETTING_profile']='j29'\n"
                        f"os.execv({str(binary)!r}, sys.argv)\n")
        path = self.root / "state/test/installed"
        path.write_text(path.read_text().replace("NBTSTATE1\n", "NBTSTATE8\n") +
                        "bridge=1.25\nbridge-uses=hud,car-data\nbridge-optional=status,someip\n"
                        "bridge-cds=navigation.guidanceStatus\n"
                        "bridge-someip=kombi:b006:0002-0004+0009-000c+000e+0010\n")
        _, command = self.worker()
        self.assertEqual(command("START test"), "OK")
        route = self.root / "nbt-bridge1-cds-navigation.guidanceStatus"
        features = self.root / "nbt-bridge1-display.features"
        self.wait_for(lambda: features.exists())
        self.assertEqual(features.read_bytes()[2], 0)
        route.write_text('1 {"guidanceStatus":0}\n')
        self.wait_for(lambda: features.read_bytes()[2] == 7)
        slot = self.root / "nbt-bridge1-example.hud"
        slot.write_bytes(struct.pack("<BBBBQI97s", 1, 2, 6, 0, time.monotonic_ns()//1000000, 3200, b""))
        self.wait_for(lambda: len(cluster.messages) >= 90)
        self.assertTrue(any("3200 RPM".encode("utf-16-be") in m[4] for m in cluster.messages))
        self.wait_for(lambda: cluster.connections >= 2)
        route.write_text('2 {"guidanceStatus":1}\n')
        self.wait_for(lambda: features.read_bytes()[2] == 0)
        before = len(cluster.messages)
        slot.write_bytes(struct.pack("<BBBBQI97s", 1, 3, 7, 0, time.monotonic_ns()//1000000, 150, b"Oak"))
        time.sleep(0.65)
        self.assertEqual(len(cluster.messages), before)
        self.assertEqual(command("STOP test"), "OK")
        self.wait_for(lambda: not features.exists())


if __name__ == "__main__":
    result = unittest.TextTestRunner(verbosity=2).run(Renderer("test_renderer"))
    raise SystemExit(not result.wasSuccessful())
