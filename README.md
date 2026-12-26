# `victron-vedirect` — NUT driver for Victron SmartShunt


**Version 0.6.0** adds [optional load-based runtime](#load-based-runtime).
Native SmartShunt time-to-go (TTG) remains the default. See the
[upgrade and rollback instructions](#upgrading-and-rolling-back) before enabling it.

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
| `TTG` or load model | `battery.runtime` | seconds available to NUT |
| `TTG` | `experimental.battery.runtime.native` | fresh native TTG in seconds |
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


## Load-based runtime

On utility power the shunt may see a few watts while the AC equipment draws
hundreds. Native TTG can then show ten days. Enable the model only if the
plug measures the entire protected AC load and the bank settings are correct.
Keep the existing `ignorelb`, charge and runtime thresholds, current deadband
and shutdown policy. For a 12.8 V, 400 Ah bank with an existing 60% server
threshold and about 500 W of switchable load, add these settings under
`[victron]`. The 10% reserve here is an example for planning.

    runtime_mode = load
    inverter_efficiency = 0.90
    runtime_shed_watts = 500
    runtime_reserve_soc = 10

Verify the existing `default.battery.voltage.nominal = 12.8`,
`battery_capacity_ah = 400` and `tapo_power_file`. Set
`battery_actual_capacity_ah` to the measured full capacity if known.
The driver uses the effective NUT `battery.charge.low` automatically.
An existing 60% threshold stays at 60%. Do not replace your configuration
with the generic sample, which illustrates a different threshold.

### Standard runtime and low battery

* `runtime_mode = native` (default) publishes the SmartShunt TTG in seconds.
  The diagnostic `experimental.battery.runtime.native` reports fresh TTG
  in either mode. Negative TTG means unknown. Zero is a valid low reading.
* In `load` mode, usable energy for the **constant-load** model is
  actual Ah × nominal volts × SOC / 100. On inferred `OL` the projected
  battery draw is fresh positive Tapo AC watts divided by inverter efficiency.
  The idle shunt reading is never substituted for a missing AC measurement.
  On inferred `OB`, use the magnitude of negative shunt `P`, otherwise
  same-block positive voltage × discharge current. DC draw already includes
  inverter losses. The plug can still supply `ups.realpower` on battery.
* `battery.runtime` is the **shorter** of the modeled seconds to 0% at
  unchanged load and a valid native TTG. Use the only available value if
  one is missing. With neither, remove the variable. Read
  `experimental.battery.runtime.source` for `tapo-ac`, `victron-dc`,
  `native` or `unavailable`. Native fallback on mains may again reflect
  the idle shunt. With `status_mode = none` there is no inferred source
  for modeling, so only native TTG is used.
* Model inputs expire after five seconds. A live block needs valid current
  and SOC together. History blocks do not extend their age. Serial loss
  invalidates the samples. Zero, negative, missing or expired plug watts
  disable AC estimates. All calculated seconds round down.
* NUT still compares charge and standard runtime against their own low
  thresholds. A shorter load estimate can reach `battery.runtime.low`
  earlier than native TTG. Longer estimates cannot override a shorter TTG.
  Only NUT decides when to assert `LB`. The driver neither changes OL/OB
  inference nor shuts servers down. Do not override `battery.runtime` if
  you want the driver to supply it.

### Planning values in seconds

These values require a valid load estimate and a whole-number charge threshold
in (0, 100]. They model the SOC boundary, not the exact time of a shutdown.
Runtime-low, other protection or actual load changes can intervene earlier.

| NUT variable | Meaning |
|---|---|
| `experimental.battery.runtime.to_low` | Time at present load from current SOC to `battery.charge.low`. Zero at or below that SOC. |
| `experimental.battery.runtime.core` | Above the threshold, duration from the threshold to reserve after removing the configured AC watts. At or below the threshold, duration from current SOC to reserve using the observed load without subtracting the servers again. Zero at or below reserve. |

For core runtime, subtract shed AC watts / efficiency from the modeled or
measured DC draw only above the threshold. The result is a duration for the
second stage alone. Neither stage is added to standard runtime or used as a
shutdown trigger. No server state is sensed. If the measured load already
excludes the servers above the threshold, disable shedding in the model.
Inverter idle draw, battery aging, temperature and cutoff voltage can reduce
actual runtime. Use a measured, conservative efficiency and capacity.

For example, 400 Ah × 12.8 V at 100% gives 5,120 Wh. With 720 W AC and 90%
efficiency the projected draw is 800 W DC. If native TTG is 864,000 s, NUT
reports 23,040 s (6 h 24 min), with 9,216 s to 60%. The remaining 220 W AC
would run for about 37,701 s (10 h 28 min) from 60% to a 10% reserve.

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

## Upgrading and rolling back

For a 0.5.1 installation, save the running driver binary and `ups.conf`
with permissions intact. Record `upsc victron@localhost` before the change.
In the **existing configured NUT build tree**, preserve the original paths,
user, group and build options. From the updated driver checkout run the
following with `NUT_SRC` set to that tree.

    ./run-parser-tests.sh
    ./install-into-nut-source.sh "$NUT_SRC"
    make -C "$NUT_SRC/drivers" victron-vedirect
    "$NUT_SRC/drivers/victron-vedirect" -V

Use the existing deployment process to replace only the native driver binary.
The P115 helper is unchanged from 0.5.1. Add the four runtime settings above,
then restart only the Victron driver instance during a maintenance window.
Check the running version, effective thresholds, selected sources and runtimes.

    upsc victron@localhost | grep -E '^(driver.version.internal|ups.status|ups.realpower|battery.charge|battery.runtime|experimental.power.source|experimental.battery.runtime)'

Expect 0.6.0 and unchanged thresholds. To disable the model, set
`runtime_mode = native` and restart the instance. For a binary rollback,
restore **both** the saved 0.5.1 configuration and the matching driver
before restarting. The older driver rejects the new options. Recheck the
version, thresholds, status and native TTG. No service or outlet switching
is needed on the Tapo side.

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
- `runtime_mode=native|load` — defaults to native. Load mode requires a
  positive nominal battery voltage and positive capacity.
- `inverter_efficiency` — finite AC/DC ratio above 0 and at most 1, default 0.90.
- `runtime_shed_watts` — nonnegative AC watts. Default 0 disables the core
  estimate. Nonpositive remaining load also suppresses it.
- `runtime_reserve_soc` — core-only reserve percentage in [0, 100), default 0.
  A reserve at or above the charge threshold suppresses the core estimate.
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

CI builds NUT 2.8.5 and runs `python3 tests/nut-integration.py /path/to/nut`
as an unprivileged user. It feeds a pseudo-terminal and checks the built
driver through an isolated loopback `upsd` and `upsc`. It never starts
`upsmon` or contacts a physical UPS.

## Power-off behavior

The SmartShunt cannot disconnect the AC load or command the inverter to power
off. `upsdrv_shutdown()` therefore reports shutdown control as unsupported.
Use `sdorder = -1` in this UPS section if your NUT shutdown sequence should
exclude the SmartShunt driver from late UPS power-off handling.

## Status

Experimental. Test it against the actual SmartShunt and your NUT build before
relying on it for unattended shutdowns. In particular, validate the inferred
`OL`/`OB` behavior during a real utility outage and restoration.
