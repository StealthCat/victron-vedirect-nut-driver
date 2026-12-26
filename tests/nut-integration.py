"""Exercise a local, isolated NUT build over a pseudo-terminal and loopback."""

import os
import pty
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def block(fields):
    data = ("\r\n" + fields + "\r\nChecksum\t").encode("ascii")
    return data + bytes([-sum(data) % 256])


def exercise(nut, root, master, slave):
    env = dict(os.environ, NUT_CONFPATH=str(root), NUT_STATEPATH=str(root),
               NUT_PIDPATH=str(root), NUT_ALTPIDPATH=str(root))
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    meter = root / "power_mw"
    (root / "upsd.conf").write_text(f"LISTEN 127.0.0.1 {port}\n")
    (root / "upsd.users").touch()
    (root / "ups.conf").write_text(f"""[victron]
driver = victron-vedirect
port = {os.ttyname(slave)}
ignorelb
override.battery.charge.low = 60
override.battery.runtime.low = 300
default.battery.voltage.nominal = 12.8
battery_capacity_ah = 400
runtime_mode = load
runtime_shed_watts = 500
runtime_reserve_soc = 10
tapo_power_file = {meter}
""")
    processes = []

    def check(label, fields, expected, plug=True):
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            for process in processes:
                if process.poll() is not None:
                    raise RuntimeError(f"{process.args} exited with {process.returncode}")
            if plug:
                temp = root / "sample"
                temp.write_text("720000\n")
                temp.replace(meter)
            else:
                meter.unlink(missing_ok=True)
            os.write(master, block(fields) + block("H1\t-1000"))
            time.sleep(0.3)
            result = subprocess.run([nut / "clients/upsc", f"victron@127.0.0.1:{port}"],
                                    capture_output=True, text=True, timeout=4, env=env)
            state = dict(line.split(": ", 1) for line in result.stdout.splitlines() if ": " in line)
            if result.returncode == 0 and all(state.get(k) == v for k, v in expected.items()):
                print(label, {k: state.get(k) for k in expected}, flush=True)
                return
        raise AssertionError((label, expected, state, result.stderr))

    try:
        processes.append(subprocess.Popen([nut / "drivers/victron-vedirect", "-F", "-a", "victron"], env=env))
        processes.append(subprocess.Popen([nut / "server/upsd", "-F"], env=env))
        ol = "I\t-182\r\nP\t-2\r\nSOC\t1000\r\nTTG\t14400"
        ob = "I\t-80000\r\nP\t-1000\r\nSOC\t800\r\nTTG\t14400"
        check("OL with idle shunt", ol, {
            "ups.status": "OL", "battery.runtime": "23040", "battery.charge.low": "60",
            "experimental.battery.runtime.native": "864000",
            "experimental.battery.runtime.source": "tapo-ac",
            "experimental.battery.runtime.to_low": "9216",
            "experimental.battery.runtime.core": "37701",
        })
        check("OL plug loss", ol, {"ups.status": "OL", "battery.runtime": "864000",
              "experimental.battery.runtime.core": None, "experimental.power.source": "victron"}, False)
        check("OB uses shunt", ob, {"ups.status": "OB", "battery.runtime": "14745",
              "ups.realpower": "720.0", "experimental.battery.runtime.source": "victron-dc"})
        check("native low runtime wins", ob.replace("14400", "2"),
              {"ups.status": "OB LB", "battery.runtime": "120"})
        check("short projection alone must not set LB", ob.replace("800\r\nTTG", "601\r\nTTG"),
              {"ups.status": "OB", "battery.runtime.low": "300", "battery.charge": "60.1",
               "experimental.battery.runtime.to_low": "18"})
        check("at threshold", ob.replace("800\r\nTTG", "600\r\nTTG"),
              {"ups.status": "OB", "battery.charge": "60.0", "experimental.battery.runtime.to_low": "0"})
        check("below threshold", "I\t-20000\r\nP\t-250\r\nSOC\t590\r\nTTG\t14400",
              {"ups.status": "OB LB", "battery.runtime": "43499",
               "experimental.battery.runtime.core": "36126"})
        check("restore utility and Tapo", ol, {"ups.status": "OL", "battery.runtime": "23040",
              "experimental.battery.runtime.source": "tapo-ac"})
    finally:
        for process in reversed(processes):
            process.terminate()
            process.wait(timeout=10)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        exercise(Path(sys.argv[1]).resolve(), Path(directory), *pty.openpty())
