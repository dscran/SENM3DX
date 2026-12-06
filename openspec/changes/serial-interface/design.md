# Design

## Context

See proposal.md for motivation and `specs/serial-interface/spec.md` for the protocol. State after `senm3dx-controller-v1`:

- Two tasks (design D1 of v1): acquisition on core 1 (1 kHz, owns both SPI buses, never touches `Serial`), UI on core 0 (buttons every 10 ms, display at 10 Hz, ~30 ms per frame, debug ring drain). Shared surface: command queue (UI -> acq, `arbiter::Command`), snapshot queue (length 1, overwritten every cycle), debug ring, and debug-build atomics.
- The debug console (`src/debug_console.cpp`) reads single keystrokes in the UI task and runs the checks as non-blocking state machines advanced at every 10 ms poll. Verification counters travel in the snapshot (`debug::Counters`).
- `Serial.begin()` runs in `setup()`, i.e. in the Arduino loop task on core 1. The UART driver allocates its interrupt on the calling core, so UART interrupts are currently serviced on the acquisition core. EasyCAT's `Init()` prints its configuration via `Serial` during `setup()`.
- v1 task 9.8 adds a read-only EEPROM dump state machine (one busy-aware byte read per acquisition cycle), which this change generalises.

## Goals / Non-Goals

**Goals:**
- All protocol logic that can be pure (tokenising, argument parsing, statistics, response formatting) lives in `lib/` and is host-tested.
- No new kind of cross-core sharing: requests and results travel through FreeRTOS queues, as in v1 D1.
- The acquisition task stays integer-only and printing-free (v1 D12); the measurement adds per-cycle sums only.

**Non-Goals:**
- Host-side client (Python package, Tango device server).
- Binary framing, checksums on lines, baud rates above 115200.
- Any sensor EEPROM write (`calibration-via-controller`).

## Decisions

### S1: Module structure

```
 lib/serial_proto/   tokenizer, request parser -> Request, response formatters   [pure, host-tested]
 lib/conversion/     MeasureAccumulator (sums per cycle), MeasureResult -> stats  [pure, host-tested]
 lib/senm3dx/        EepromReader: (addr, len) busy-aware, 1 byte/cycle (from 9.8) [pure, host-tested]
 src/serial_port.*   UI task: line assembly, dispatch, running-request state machine, output policy
 src/debug_verbs.*   debug build only: DBG: verbs, checks, suite (replaces debug_console.*)
```

The parser maps a line to a tagged `Request` (kind + arguments) or an error code; the UI task never parses ad hoc. Alternative considered: keep parsing inside `src/` like the current console. Rejected: the grammar (case-insensitivity, number formats, ranges) is exactly what host tests catch cheaply.

### S2: Request flow between the tasks

```
 UI task (core 0)                                   acquisition task (core 1)
 +--------------------------+  command queue      +-----------------------------+
 | GAIN / CHEN -> Command   | ------------------> | arbiter (Source::kSerial,   |
 |   (source kSerial, tag)  |                     |   last writer wins)         |
 | MEAS? / EEPROM? / CAL?   |  service queue (2)  | MeasureAccumulator          |
 |   -> ServiceRequest      | ------------------> | EepromReader                |
 |   ABORT -> kCancel       |                     |                             |
 | wait, format, print      |  result queue (1)   |                             |
 |                          | <------------------ | ServiceResult (tagged)      |
 +--------------------------+                     +-----------------------------+
           ^  snapshot (STAT?, *IDN?, checks) ------------+
```

- Two new queues: service requests (depth 2, so a `kCancel` fits behind a running request) and service results (depth 1). Results carry the request tag, so a late result for an aborted request is discarded.
- Serial `GAIN`/`CHEN` are normal `arbiter::Command`s with `Source::kSerial`; the arbiter reports their outcome as a `ServiceResult` (tag, error, read-back state) instead of `panelErrors`.
- `STAT?` and `*IDN?` are answered from the latest snapshot without involving the acquisition task.
- Why not results in the snapshot: they are one-shot events, and an EEPROM result (256 bytes) would be copied 1000 times per second for nothing.

### S3: Measurement in integers, statistics in the UI task

`MeasureAccumulator` (per cycle, acquisition task): for X, Y, Z and T it adds the raw value to an `int64` sum and its square to a `uint64` sum, counts valid samples and per-axis overrange samples, and remembers the gain/enable state at the start. It ends with `state_changed` when the state differs, `sensor_lost` (with the number of samples so far) when the link leaves operational, and otherwise after n cycles; `not_operational` is only the answer to a `MEAS?` that starts without an operational sensor. Short glitches (fewer than 10 implausible bursts) only lower `valid`; the host judges it. Range check: 10000 x 65535^2 = 4.3e13, n x sum of squares <= 4.3e17 < 2^64.

The result also carries the conversion coefficients in use (offset and 1/sensitivity per axis at the active gain, temperature zero and sensitivity), copied from the acquisition task's table. The UI task computes mean = sum / valid, std from the sums (in `double`), and mT = (mean - offset) * invSens, std_mT = std * |invSens|, so raw and mT values are consistent by construction (spec: converted mean matches raw mean). Alternative: accumulate floats in mT. Rejected: float work in the 1 ms cycle and two sets of numbers that could disagree.

### S4: EEPROM reads

`EepromReader` generalises the v1 9.8 dump: one single-byte read per acquisition cycle, skipped while STATUS busy is set, only while the sensor is operational. `EEPROM? <addr> <len>` takes `len` ms; `CAL?` is a 60-byte read at 0x180 combined with the calibration status from the snapshot, so it shows what the EEPROM holds now, not what was read at identification. `DBG:EEPROM` is a 256-byte read printed as a formatted table.

### S5: Protocol rules

- Keywords as specified (`*IDN?`, `HELP?`, `STAT?`, `MEAS?`, `GAIN`, `CHEN`, `EEPROM?`, `CAL?`, `ABORT`, `DBG:...`); `?` marks a query as in SCPI.
- One request at a time; the UI task holds a "running request" state machine. Lines received while it runs are parsed only far enough to recognise `ABORT`; everything else gets `ERR busy`.
- Error codes: `unknown_command`, `invalid_argument`, `line_too_long`, `busy`, `aborted`, `not_operational`, `sensor_lost`, `state_changed`, `command_failed`, `queue_full`.
- `ABORT` is available in the release build too (a 10 s `MEAS?` should be abortable). It sends `kCancel` to the acquisition task; a running gain switch still completes in the arbiter, only the response is replaced by `ERR aborted`.

### S6: Serial port on core 0, output never blocks

- `Serial.setTxBufferSize(2048)` and `Serial.begin()` move from `setup()` to the start of the UI task, so the UART interrupt is allocated on core 0. The startup banner is printed there, as a `#` line. EasyCAT's `Init()` output in `setup()` happens before `Serial.begin()` and is lost; its content (PDO sizes, sync mode, chip detection) is covered by `DBG:INFO`, and setup failures are logged after `Serial.begin()`.
- Responses are always written: under the one-request rule a response is at most ~700 bytes (EEPROM dump: 512 hex digits plus keys) and the 2048-byte buffer drains at 115200 baud whether or not a host reads, so a write can wait for at most a few ms.
- `#` lines (debug ring, button logs) are written only if `availableForWrite()` leaves at least 768 bytes free afterwards; otherwise they are dropped and counted (`dropped_log=` in `STAT?`). Long multi-line outputs (`DBG:STATS`, suite) are written line by line across UI polls.
- Alternative: keep `Serial.begin()` in `setup()`. The interrupt load at 10 Hz request rate is small, but it lands on the acquisition core and adds tick jitter; moving it costs only the EasyCAT startup lines.

### S7: Debug verbs replace the key console

| Old key | New verb |
|---|---|
| `i` / `s` | `DBG:INFO` / `DBG:STATS` |
| `a` | `DBG:CHECK A1` (also reports A3) |
| `l` / `q` / `w` | `DBG:CHECK A7` / `DBG:CHECK A5` / `DBG:CHECK B6` |
| - | `DBG:CHECK B3`, `DBG:CHECK A4` (new judged checks from the counters) |
| `t` | `TIGHT` argument per check or suite (no global toggle) |
| `f` / `h` | `DBG:FAULT FRAMES ON|OFF` / `DBG:FAULT HANG` |
| `r` / `b` / `e` | `DBG:RAW` / `DBG:BUTTONS` / `DBG:EEPROM` |
| `?` | `HELP?` (all builds) |

Thresholds stay in one table in the debug module, documented in `docs/verification.md`:

| Check | Normal | `TIGHT` |
|---|---|---|
| B3 operational burst max | <= 200 us | <= 30 us |
| A4 operational cycle max | <= 800 us | <= 100 us |
| A1 samples vs window | +/- 10 | +/- 0 |
| A3 render rate | 9.5-10.5 Hz | unchanged |
| A5 drops after flood | > before | unchanged |
| A7 implausible samples until lost | 10 | 9 |
| B6 write frames | = writes asked for by gain/channel commands (0 without commands) | unchanged |

`DBG:SUITE` is a sequence over the same check state machines: IDN/INFO lines, B6, B3, A4, A1/A3 (10 s), A5, A7 (fault injection, PLC sees DataValid 0 for ~0.6 s), STATS, `OK pass= fail=`. B3 and A4 come before A7 so that loss and re-identification cannot disturb the timing figures; A7 runs last because it disturbs the PLC data. `ABORT` (and an abort on error) switches fault injection off and restores the panel page.

## Risks / Trade-offs

- [Opening the port resets the ESP32] This board's auto-reset circuit resets the ESP32 while RTS alone is asserted. Linux asserts DTR and RTS together on open; a client that then deasserts them (pyserial with `dtr`/`rts` set to `False` before `open()` clears DTR first) passes through that state (bench 2026-12-06: every such open reset the board). -> Document for host clients: leave DTR/RTS asserted (pyserial default), then resync.
- [Garbled bytes on the USB-serial line (seen on the jumper-wire bench)] -> No line checksum: a garbled request fails to parse (`ERR unknown_command`/`invalid_argument`) and nothing in this change writes the sensor EEPROM; a garbled response fails to parse on the host, which retries. The calibration write change adds its own CRC-checked two-phase commit.
- [Startup output is not `#`-prefixed] Boot ROM lines and anything before `Serial.begin()`. -> Host resync rule: send an empty line, discard input, then `*IDN?`.
- [Losing the EasyCAT startup lines] -> Reported by `DBG:INFO` and logged on failure.
- [A slow host fills the TX buffer] -> Responses bounded by the one-request rule; log lines dropped and counted instead of blocking.
- [Snapshot grows] No: requests and results use their own queues (S2).
- [Plausible but wrong frames (e.g. a burst shifted by one bit) enter the means unnoticed] -> Accepted: negligible for large n against the 2 mT + 5 % budget; frame hardening is a separate change.
- [Debug-build users lose one-key commands] -> Accepted (decided in explore); `HELP?` lists the verbs.

## Migration Plan

1. Implement after `senm3dx-controller-v1` task 9.8 (EEPROM dump) and archive v1 first, so `openspec/specs/` holds its capabilities.
2. Replace the key console; update `README.md`, `docs/verification.md` (keys -> verbs, suite as the main procedure for B3, B6, A1, A3, A4, A5, A7) and the `platformio.ini` comment in the same change.
3. Rollback: flash the previous firmware; no persistent state is involved.
