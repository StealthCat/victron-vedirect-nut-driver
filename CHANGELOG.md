# Changelog

## 0.6.0

- Added opt-in load-based runtime with native TTG fallback and ceiling.
- Added diagnostics for native seconds, runtime source, time to the existing
  charge threshold and separate core-network runtime to a planning reserve.
- Added regression tests and CI with a NUT 2.8.5 pseudo-terminal and upsc.

## 0.5.1

- Fixed Victron failover when a history block follows a live power block.
  Retain the latest Victron watts for up to five seconds, including while
  the P115 is online. Clear the saved reading on serial loss.
- Report the unsupported encryption type and Tapo app setting in the helper log.

## 0.5.0

- Added optional read-only TP-Link Tapo P115 metering for `ups.realpower` and `ups.load`.
- Added automatic Victron fallback and recovery, with the active source in `experimental.power.source`.
- Added a separate polling service and tests for timeouts, stale samples, recovery and serial status.

## 0.4.0

- Fixed serial-buffer data loss after the first valid VE.Direct frame in a read.
- The driver now processes all bytes and all complete frames returned by `ser_get_buf()`.
- Partial trailing frames persist across subsequent reads/polls.
- After receiving a valid frame, the driver drains bytes already queued with zero-timeout reads so the newest available frame wins.
- Reduced the fresh-frame wait window from about 2.0 seconds to about 1.2 seconds.
- Added regression coverage for back-to-back charging/discharging frames and split frames across poll boundaries.

## 0.3.0

- Corrected NUT battery-capacity semantics and added remaining-Ah telemetry.

## 0.2.0

- Added `ups.load`, `ups.realpower`, and configurable `max_load_watts`.

## 0.1.0

- Initial SmartShunt VE.Direct native NUT driver.
