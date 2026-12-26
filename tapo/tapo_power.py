#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Read a Tapo P115 locally and publish a short-lived sample for NUT."""

import asyncio
import logging
import math
import os
from pathlib import Path
from tempfile import NamedTemporaryFile

from kasa import AuthenticationError, Credentials, Discover, Module, UnsupportedEncryptionError


def publish(path, watts):
    if watts is None or not math.isfinite(watts) or watts < 0:
        raise ValueError("Invalid power reading")
    data = f"{round(watts * 1000)}\n".encode("ascii")
    # Keep the temporary file on the same filesystem for atomic replacement.
    sample = NamedTemporaryFile(dir=path.parent, delete=False)
    temp = Path(sample.name)
    try:
        with sample:
            sample.write(data)
        temp.replace(path)
    except OSError:
        temp.unlink(missing_ok=True)
        raise


async def monitor(host, credentials, path):
    path.unlink(missing_ok=True)
    last_error = None
    while True:
        plug = None
        try:
            async with asyncio.timeout(8):
                plug = await Discover.discover_single(
                    host, credentials=credentials, discovery_timeout=3
                )
                if plug is None:
                    raise ConnectionError("Plug not found")
                await plug.update()
                if plug.model != "P115":
                    raise ValueError("Expected a P115")
                energy = plug.modules[Module.Energy]

            while True:
                # Query the meter directly instead of reusing a cached value.
                async with asyncio.timeout(2):
                    status = await energy.get_status()
                publish(path, status.power)
                last_error = None
                await asyncio.sleep(1)
        except Exception as exc:
            # Do not include account details or raw device responses in logs.
            if type(exc) is not last_error:
                if isinstance(exc, UnsupportedEncryptionError):
                    scheme = exc.encryption_type
                    if not (isinstance(scheme, str) and len(scheme) <= 16
                            and scheme.isascii() and scheme.isalnum()):
                        scheme = "unknown"
                    logging.warning(
                        "P115 unavailable (UnsupportedEncryptionError, %s). "
                        "Check Me > Third-Party Services > Third-Party Compatibility "
                        "in the Tapo app. Retrying discovery.", scheme
                    )
                else:
                    logging.warning("P115 unavailable (%s), retrying", type(exc).__name__)
                last_error = type(exc)
            delay = 60 if isinstance(exc, AuthenticationError) else 3
        finally:
            path.unlink(missing_ok=True)
            if plug is not None:
                await plug.disconnect()
        await asyncio.sleep(delay)


if __name__ == "__main__":
    asyncio.run(monitor(
        os.environ["TAPO_HOST"],
        Credentials(os.environ["TAPO_USERNAME"], os.environ["TAPO_PASSWORD"]),
        Path("/run/victron-tapo/power_mw"),
    ))
