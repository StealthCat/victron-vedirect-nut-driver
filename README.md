# `victron-vedirect` — NUT driver for Victron SmartShunt


**Version 0.5.1** fixes missing SmartShunt watts during
[optional TP-Link Tapo P115](#optional-tp-link-tapo-p115) failover.
Existing installations keep their Victron-only behavior unless configured
to use the plug.

**Version 0.3.0:** fixed battery-capacity semantics: `battery.capacity.nominal` is rated/design Ah, `battery.capacity` is actual full-charge Ah, and live remaining Ah is published separately as `experimental.battery.capacity.remaining`.
This is an experimental native Network UPS Tools (NUT) serial driver for
Victron SmartShunt/BMV devices using the VE.Direct **Text** protocol.

It was written to fill the gap between NUT's generic `ve-direct` driver and a
battery-bank-centric NUT deployment: it maps the SmartShunt's native fields to
standard NUT battery variables that `upsc`, `upsd`, and `upsmon` can consume.

## Target

- NUT 2.8.5 (and likely nearby 2.8.x source trees)
- Victron SmartShunt/BMV with VE.Direct Text telemetry
- Linux/Unix serial device via VE.Direct-to-USB or VE.Direct-to-RS232
- 19200 baud, 8N1, no flow control

## NUT variables published

| Source | NUT variable | Conversion |
|---|---|---|
| `V` | `battery.voltage` | mV -> V |
| `I` | `battery.current` | mA -> A, signed |
| Optional P115, then `P` or `V` x `I` | `ups.realpower` | AC load or battery discharge in W |
| Same source as `ups.realpower` | `ups.load` | selected W / `max_load_watts` x 100 |
| With P115 configured | `experimental.power.source` | `tapo`, `victron` or `unavailable` |
| configured rating | `ups.realpower.nominal` | defaults to 2000 W |
| `SOC` | `battery.charge` | per-mille -> percent |
| configured design capacity | `battery.capacity.nominal` | Ah |
| configured actual capacity | `battery.capacity` | Ah; defaults to design capacity |
| `SOC` × actual capacity | `experimental.battery.capacity.remaining` | live remaining Ah |
| `CE` | `experimental.battery.consumed_ah` | mAh -> signed Ah |
| `TTG` | `battery.runtime` | minutes -> seconds |
| `T` | `battery.temperature` | degrees C |
| `BMV` | `device.model`, `ups.model` | text |
| `SER#` | `device.serial`, `ups.serial` | text |
| `FW`/`FWE` | `ups.firmware` | text |
| `PID` | `ups.productid` | text |

`battery.charger.status` is derived from signed battery current as
`charging`, `discharging`, or `resting`.

### UPS load calculation

`ups.load` represents a percentage of the inverter's configured full-load
rating. The default rating is 2000 W.

    ups.load = ups.realpower / max_load_watts * 100

When using the Victron reading, the driver prefers the SmartShunt's `P` field. If `P` is unavailable, it
calculates watts from `V * I`. Only discharge power counts as UPS load; when
the bank is charging or current is zero, `ups.load` is `0.0`. It also publishes
that discharge power as `ups.realpower` and the configured rating as
`ups.realpower.nominal`.

For example, a 1000 W battery-side draw with `max_load_watts = 2000` produces:

    ups.realpower: 1000.0
    ups.realpower.nominal: 2000
    ups.load: 50.0

The shunt measures battery power before inverter losses. A P115 measures
the AC load connected to that plug. Values above the configured
rating are intentionally allowed to exceed 100%, which makes overloads visible.

If `publish_raw` is enabled, the driver additionally exposes received fields
under `experimental.ve-direct.*` (characters unsuitable for a variable name
are replaced with `_`).


## Serial freshness / outage-latency behavior

Version 0.4.0 fixes a receive-loop bug present in earlier builds. NUT's
`ser_get_buf()` may return many serial bytes in one call. Older versions of
this driver returned immediately after the first checksum-valid VE.Direct
frame, which discarded any later bytes already present in that same read.
That could leave the driver one or more SmartShunt telemetry frames behind.

The receive path now:

1. parses every byte returned by each serial read;
2. applies every complete checksum-valid VE.Direct frame in order;
3. preserves an incomplete trailing frame in parser state for the next call;
4. once a valid frame is obtained, performs zero-timeout reads to drain all
   bytes already queued by the kernel; and
5. leaves the last/newest valid frame as the state visible through NUT.

With `pollinterval = 1`, normal outage detection should therefore be limited
primarily by the SmartShunt's roughly 1 Hz Text telemetry cadence plus the
phase of the NUT poll, rather than by accumulated stale frames in the serial
receive path.

## Checksum handling

The parser consumes complete VE.Direct Text blocks and accepts a block only
when the modulo-256 sum of every byte in the block, including the single raw
`Checksum` byte, equals zero. Corrupt frames are ignored.

## OL / OB caveat

A SmartShunt measures DC battery current; it does **not** directly report
whether utility AC is present. NUT, however, normally uses:

- `OL` = input line present
- `OB` = operating on battery

For a battery-backed inverter system, this driver defaults to
`status_mode=inferred`:

- battery current below `-current_deadband` -> `OB`
- charging/resting -> `OL`

This is useful for `upsmon`, but it is an inference. If another data source
will provide the real AC-input state, set:

    status_mode = none

and combine the data at a higher layer instead.

## Low-battery shutdown

Use NUT's common `ignorelb` handling so the standard values published by this
driver determine `LB`:

    ignorelb
    override.battery.charge.low = 15
    override.battery.runtime.low = 300

With inferred `OB`, a discharging bank that falls below the configured SOC or
runtime threshold can therefore become `OB LB`, allowing `upsmon` to perform
normal coordinated shutdown.

## Install into NUT 2.8.5 source

Install build prerequisites for your distribution, obtain a NUT 2.8.5 source
or Git tree, then run:

    ./install-into-nut-source.sh /path/to/nut-2.8.5

The script copies the three driver source files into `drivers/` and adds
`victron-vedirect` to `drivers/Makefile.am`. It does not overwrite the stock
`ve-direct` driver.

Then, from the NUT source tree:

    ./autogen.sh
    ./configure --with-drivers=victron-vedirect
    make -j"$(nproc)"
    sudo make install

If building a release archive and you do not otherwise have the autotools
prerequisites, install autoconf, automake, and libtool first because changing
`Makefile.am` requires regenerating the generated build files.

## Configure

Copy/adapt `ups.conf.example`. Prefer a stable path under
`/dev/serial/by-id/` rather than `/dev/ttyUSB0`.

The NUT service account must be able to open the serial device. On many
Debian/Ubuntu systems that means membership in the `dialout` group.

Example:

    [victron]
        driver = victron-vedirect
        port = /dev/serial/by-id/usb-VictronEnergy_...
        ignorelb
        override.battery.charge.low = 15
        override.battery.runtime.low = 300
        battery_capacity_ah = 400
        # battery_actual_capacity_ah = 380
        default.battery.voltage.nominal = 12.8
        default.battery.type = LiFePO4
        status_mode = inferred
        current_deadband = 0.5
        max_load_watts = 2000

## Optional TP-Link Tapo P115

Set up the plug in the Tapo app first. Reserve its LAN address and use a
plug that measures the AC load you want NUT to report. The helper contacts
that address directly using [python-kasa](https://python-kasa.readthedocs.io/en/stable/SUPPORTED.html).
It only reads the meter and never switches the outlet.

On a systemd host with Python 3.11+ and the rebuilt driver, run these
commands from this repository. The example assumes NUT runs as `nut`.
If your driver runs as a different user, change `User=` in the unit to match.

    sudo python3 -m venv /opt/victron-tapo
    sudo /opt/victron-tapo/bin/pip install 'python-kasa==0.13.0'
    sudo install -m 0644 tapo/tapo_power.py /opt/victron-tapo/
    sudo install -m 0644 tapo/victron-tapo.service /etc/systemd/system/
    sudo touch /etc/nut/victron-tapo.env
    sudo chmod 0600 /etc/nut/victron-tapo.env
    sudoedit /etc/nut/victron-tapo.env

Enter the plug address and your Tapo account credentials in that root-owned
file. Keep credentials out of `ups.conf`, command lines and the repository.

    TAPO_HOST=192.0.2.10
    TAPO_USERNAME='your-email@example.com'
    TAPO_PASSWORD='your-password'

Add this line inside the Victron section of `ups.conf`.

    tapo_power_file = /run/victron-tapo/power_mw

Start the helper, then restart the Victron NUT driver using your system's
usual service manager. Check the selected source and load with `upsc`.

    sudo systemctl daemon-reload
    sudo systemctl enable --now victron-tapo.service
    # Restart the NUT driver here to load the new ups.conf option.
    upsc victron@localhost experimental.power.source
    upsc victron@localhost ups.realpower
    upsc victron@localhost ups.load

### How failover works

The helper polls roughly once per second and atomically replaces a local
file containing integer milliwatts. Each valid VE.Direct frame uses a fresh
P115 reading, including **0 W**, even when the battery is charging. Wi-Fi
requests run separately from the serial driver.

* On a failed meter request (two-second timeout), the helper removes the
  sample. The next valid block uses the SmartShunt. A missing, malformed,
  future-dated or five-second-old sample also triggers fallback.
* Separate VE.Direct history blocks can omit live power fields. While the
  plug is configured, the driver tracks the latest usable Victron watts
  even when the plug is online. History blocks do not reset the five-second
  expiry. A stale serial connection discards the saved measurement.
* The helper reconnects automatically. The next valid frame with a fresh
  sample switches back to `tapo`. If neither source provides a usable load,
  the driver clears both load values and reports `unavailable`.
* Expect a change in watts during failover. Battery discharge can be zero
  on mains even while the AC load draws power. Battery data, inferred
  `OL`/`OB` and the serial stale flag always come from the Victron.

To test failover without interrupting the load, stop `victron-tapo.service`
and check for `victron` with `upsc`. Start the service again and check for
`tapo`. If it stays on `victron`, check `journalctl -u victron-tapo.service`,
LAN reachability, credentials and file access from the NUT service account.

### Troubleshooting P115 discovery

`UnsupportedEncryptionError` happens during discovery, before the helper
can check your password. Version 0.5.1 logs the reported protocol.
[python-kasa 0.13.0](https://github.com/python-kasa/python-kasa/blob/0.13.0/SUPPORTED.md)
does not support TPAP. Some firmware can offer a compatible protocol
through **Me → Third-Party Services → Third-Party Compatibility** in the
Tapo app. Review [TP-Link's security considerations](https://www.tp-link.com/us/support/faq/4416/)
before enabling it. Compatibility varies by firmware.

The helper retries automatically. Check `journalctl -u victron-tapo.service -n 20`
and `upsc victron@localhost experimental.power.source`. If the plug still
reports an unsupported protocol, leave the driver on Victron fallback.

### Upgrading from 0.5.0

Update this repository and repeat the [driver installation](#install-into-nut-285-source)
using the same configured NUT source tree and installation paths. Rebuild
and install the native driver, then restart the Victron driver instance.
Updating the Python helper alone cannot fix the missing watts.

Refresh the helper and check both the running driver version and the load.

    sudo install -m 0644 tapo/tapo_power.py /opt/victron-tapo/
    sudo systemctl restart victron-tapo.service
    upsc victron@localhost driver.version.internal
    upsc victron@localhost experimental.power.source
    upsc victron@localhost ups.realpower

## Driver-specific options

- `status_mode=inferred` — default; infer `OL`/`OB` from battery current.
- `status_mode=none` — do not publish an inferred `OL`/`OB` state.
- `current_deadband=<A>` — charging/discharging deadband and OB threshold;
  default `0.5` A.
- `battery_capacity_ah=<Ah>` — rated/design bank capacity, published as `battery.capacity.nominal`. Default: 400 Ah.
- `battery_actual_capacity_ah=<Ah>` — measured full-charge capacity after aging, published as `battery.capacity`. Defaults to `battery_capacity_ah`. Live remaining Ah is calculated as actual capacity × SOC and published as `experimental.battery.capacity.remaining`.
- `max_load_watts=<W>` — full-load inverter rating used to calculate
  `ups.load`; default `2000` W.
- `tapo_power_file=<path>` — optional local P115 sample file. Omit for Victron only.
- `publish_raw` — expose raw VE.Direct fields as experimental NUT variables.
- `rs232_power` — assert DTR and RTS for the isolated Victron RS-232 adapter.
  Normally unnecessary for VE.Direct-to-USB.

## Test

Run the parser and simulated NUT driver tests without NUT or hardware.

    ./run-parser-tests.sh

The driver tests cover source selection, failover, recovery, load calculations
and the independence of serial status. To test the optional helper with
python-kasa installed, run the following from the repository root.

    python3 -B -m unittest discover -s tests -v

## Power-off behavior

The SmartShunt cannot disconnect the AC load or command the inverter to power
off. `upsdrv_shutdown()` therefore reports shutdown control as unsupported.
Use `sdorder = -1` in this UPS section if your NUT shutdown sequence should
exclude the SmartShunt driver from late UPS power-off handling.

## Status

Experimental. Test it against the actual SmartShunt and your NUT build before
relying on it for unattended shutdowns. In particular, validate the inferred
`OL`/`OB` behavior during a real utility outage and restoration.
