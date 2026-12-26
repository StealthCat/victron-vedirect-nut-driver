# SPDX-License-Identifier: GPL-2.0-or-later
import asyncio
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import AsyncMock, patch

from kasa import Credentials, Module, UnsupportedEncryptionError
from kasa.emeterstatus import EmeterStatus

from tapo.tapo_power import monitor, publish


class TapoTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.path = Path(directory.name) / "power_mw"

    def test_bad_readings(self):
        for watts in (None, float("nan"), float("inf"), -1):
            with self.assertRaises(ValueError):
                publish(self.path, watts)
            self.assertFalse(self.path.exists())

    async def test_unsupported_encryption(self):
        publish(self.path, 350)
        error = UnsupportedEncryptionError("private response", encryption_type="TPAP")
        with (
            patch("tapo.tapo_power.Discover.discover_single", side_effect=error),
            patch("tapo.tapo_power.asyncio.sleep", side_effect=asyncio.CancelledError),
            self.assertLogs(level="WARNING") as logs,
            self.assertRaises(asyncio.CancelledError),
        ):
            await monitor("192.0.2.10", Credentials("test", "test"), self.path)
        self.assertFalse(self.path.exists())
        self.assertIn("TPAP", logs.output[0])
        self.assertIn("Third-Party Compatibility", logs.output[0])
        self.assertNotIn("private response", logs.output[0])

    async def test_offline_and_reconnect(self):
        energy = AsyncMock()
        energy.get_status.side_effect = [
            EmeterStatus(power_mw=123456), TimeoutError(), EmeterStatus(power_mw=0)
        ]
        plug = SimpleNamespace(
            model="P115", modules={Module.Energy: energy},
            update=AsyncMock(), disconnect=AsyncMock()
        )
        observed = []

        async def observe(delay):
            observed.append(self.path.read_bytes() if self.path.exists() else None)
            if len(observed) == 3:
                raise asyncio.CancelledError

        credentials = Credentials("test", "test")
        with (
            patch("tapo.tapo_power.Discover.discover_single", return_value=plug) as discover,
            patch("tapo.tapo_power.asyncio.sleep", side_effect=observe),
            self.assertLogs(level="WARNING"),
            self.assertRaises(asyncio.CancelledError),
        ):
            await monitor("192.0.2.10", credentials, self.path)
        self.assertEqual(observed, [b"123456\n", None, b"0\n"])
        self.assertEqual(discover.await_count, 2)
        self.assertEqual(plug.disconnect.await_count, 2)
        self.assertFalse(self.path.exists())
