# Design

## Context

Hardware (unchanged by this change): ESP32-WROOM, EasyCAT board (LAN9252) on VSPI with chip select GPIO5, SENM3Dx on HSPI (SCLK 14, MISO 12, MOSI 13, CS 15) through a bidirectional level shifter, SPI clock 2.8 MHz (7.27 MHz failed on the jumper-wire setup), SSD1306 128x64 on I2C (SDA 21, SCL 22), three active-low buttons on GPIO 4, 17, 2. No sensor-presence signal.

The existing sketch (`SENM3DX.ino`, `SenisM3Dx.*`) shows the intended functionality but is not a model for structure or style. It runs acquisition, EtherCAT and a blocking I2C display update in one loop, which cannot hold 1 kHz: a full SSD1306 frame takes ~25 ms at 400 kHz I2C. Known defects not to carry over: `Gain::OFF = 4` written to G_CTRL (sets bit 2, does not disable the channel), no busy-flag check before gain writes, a gain register read over SPI on every conversion.

The Senis Python reference (`threeDhall_sw`) confirms the SPI framing, the EEPROM 0xA5 acknowledge scan, the chip ID location (EEPROM 0x1F8-0x1FD, written by Senis tooling) and that Senis itself applies offset/sensitivity correction digitally on the host.

Requirements live in the five spec files; this document covers how.

## Goals / Non-Goals

**Goals:**
- Deterministic 1 kHz acquisition and EtherCAT update, isolated from UI work.
- One owner for the sensor SPI bus, so access is serialised and a future passthrough could be added as another client of that owner.
- Pure, hardware-free logic (calibration block parsing, conversion, command arbitration, plot envelope, PDO packing) so it can be unit-tested on the host.

**Non-Goals:**
- Power saving, Wi-Fi/Bluetooth, OTA updates.
- Synchronising acquisition to EtherCAT distributed clocks (free-running is sufficient for logging; the sample counter exposes beat effects).

## Decisions

### D1: Two tasks pinned to separate cores

```
 core 1: acq task (highest prio, 1 ms period)       core 0: ui task (10 Hz)
 +------------------------------------------+       +-----------------------------+
 | wait for 1 ms tick                       |       | poll buttons (every 10 ms)  |
 | SPI burst: STATUS + 8 ADC bytes          |       |   -> post PanelCommand      |
 | plausibility / loss detection            |       | every 100 ms:               |
 | convert -> Sample                        |       |   take Snapshot + envelopes |
 | update min/max envelopes (per axis)      |       |   render page, I2C transfer |
 | pack input PDO, EASYCAT.MainTask()       |       +-----------------------------+
 | read output PDO -> PlcCommand?           |                 ^        |
 | drain command queue -> arbiter -> SPI    |   Snapshot (queue len 1) | command queue
 | 10 Hz: re-read G_CTRL / CHANNEL_CTRL     |<-------------------------+ (FreeRTOS)
 | every 100 samples: close envelope        |                          |
 | publish Snapshot (xQueueOverwrite)       |-------------------------->
 +------------------------------------------+
```

- **Tick source**: a hardware timer interrupt, registered from the acquisition task so it is allocated on core 1, with an IRAM-resident handler that only calls `vTaskNotifyGiveFromISR`. Not `esp_timer`: its service task runs on core 0 at high priority, so ticks would originate on the UI core and inherit its jitter. Not `vTaskDelayUntil` on the 1 kHz FreeRTOS tick: jitter of up to one period.
- **Bus ownership**: the acquisition task is the only code touching HSPI and VSPI. EasyCAT is hard-wired to the global `SPI` (VSPI); the sensor uses its own `SPIClass(HSPI)`. Any future SPI user must go through the acquisition task.
- **UI -> acquisition**: a FreeRTOS queue of commands (depth 8; a full queue drops the newest panel command and counts the drop).
- **Acquisition -> UI**: a FreeRTOS queue of length 1. The acquisition task writes with `xQueueOverwrite`, the UI reads with `xQueuePeek`. Copying the ~100 B snapshot at 1 kHz is negligible, and the queue gives correct cross-core memory ordering by construction.
- Alternatives considered: single loop with incremental (row-by-row) display updates, rejected because it still couples timing while the second core sits idle; a hand-written seqlock, rejected because it needs explicit atomics with acquire/release ordering on the dual-core Xtensa and fails in rare, hard-to-reproduce ways when done wrong.

### D2: Command arbitration in the acquisition task

Panel and PLC commands are normalised to one form and executed strictly in arrival order by the acquisition task. This gives "last writer wins" without locks.

- PLC commands are absolute (`{gain mask, gains, channel-enable mask, enables}`), as carried by the PDO.
- Panel commands are relative (`CycleGain(axis)`): the acquisition task resolves "next step" against the sensor state actually in effect when the command is executed, including the OFF step and the return to G3000. If the UI computed the next gain from its last snapshot, two presses within one snapshot period (or during a busy gain switch) would both resolve to the same target and one press would be lost.
- A panel command that arrives while a gain switch on the same axis is still in progress is executed after that switch completes, against the resulting state. Gain changes are a small non-blocking state machine: `WaitBusyClear -> Write -> WaitBusySet/Clear -> FirstFreshSample`, advanced once per 1 ms cycle using the STATUS byte already read in each burst; a 50 ms timeout yields a command error. The EtherCAT `CmdAck` is written when the state machine finishes.

### D3: Write-access whitelist in the driver

The sensor driver exposes only `setGain(axis, code)` and `setChannelEnable(mask)`, both read-modify-write and followed by read-back. There is no generic register write and no EEPROM write function in the controller firmware at all, which enforces the spec's write restriction structurally. Reads (registers and single-byte EEPROM with 0xA5 scan) are general.

### D4: Calibration coefficients precomputed at load

On (re)identification the calibration block is read byte by byte (EEPROM reads are single-byte), validated, and turned into a table `offset_counts[axis][gain]` and `inv_sens[axis][gain]` as floats. Conversion per sample is then one subtraction and one multiplication per axis; no SPI or division in the hot path. Nominal fallbacks fill the same table.

Nominal temperature uses the datasheet (Table 11: 19913 counts at 0 degC, 168 counts/degC), not the Senis generic config (20663.1 / 168.48), since the datasheet value agrees with the measured calibration in the Senis `calibration.cfg` (19902 / 172.6).

### D5: Compact int16 calibration encoding

Chosen over float32 (112 B) to leave ~60 B spare in the 120 B region for later additions such as cross-axis terms. Resolution (1 count offset, 10 ppm sensitivity) is far finer than the accuracy target of 2 mT + 5 % of reading. Little-endian matches the ESP32 and the sensor's own LSB-first ADC registers. CRC-16/CCITT-FALSE is widely available in Python (`crcmod`, `binascii.crc_hqx` with init 0xFFFF) for the calibration project.

### D6: PDO ordering for natural alignment

REAL32 fields first, then UINT16, then bytes, so the Easy Configurator-generated C struct has no compiler padding and matches the byte offsets in the spec on both sides. `EtherCAT_interface.h` and the ESI XML are regenerated with Easy Configurator and both are committed (the ESI is what TwinCAT imports).

### D7: Overrange thresholds

Lower threshold raw <= 0x0100, upper threshold raw >= 0xFF00 (about 0.4 % of full scale from each rail). Constants in one place; to be tuned once real saturation behaviour is observed.

### D8: Plot envelope fed by the acquisition task

The acquisition task keeps a running min/max per axis and closes the envelope itself every 100 acquisition cycles, publishing the closed min/max triple (plus an envelope sequence number) in the snapshot. The UI appends a column for each new envelope sequence number it sees to a 120-column ring buffer (2 floats x 120 = ~1 KB); if it misses one (UI stalled), it appends an empty column for each skipped number, so the time axis stays correct.

- Every column covers exactly 100 samples, independent of UI scheduling jitter.
- No memory is written by both tasks; the UI only consumes.
- Envelope accumulators exclude non-valid samples; a closed envelope with no valid samples is flagged empty.
- Alternative considered: UI swapping the accumulators at its own 100 ms rate. Rejected: a cross-core data race, and column width would jitter with I2C timing.

### D9: Code structure

```
 src/main.cpp            task creation, wiring
 lib/senm3dx/            SPI driver (register/EEPROM reads, whitelisted writes, probe)
 lib/calblock/           parse/validate calibration block            [pure, host-tested]
 lib/conversion/         coefficient table, raw -> mT/degC, overrange [pure, host-tested]
 lib/arbiter/            command normalisation, gain state machine    [pure, host-tested]
 lib/ecat_pdo/           pack/unpack PDO, handshake/baseline logic    [pure, host-tested]
 lib/ui/                 pages, envelope ring buffer, button debounce (render logic pure)
 test/                   host unit tests
 esi/                    EasyCAT ESI + Easy Configurator project
```

Pure modules take plain data in and return data out, with no Arduino headers, so they compile on the host.

### D10: Toolchain - PlatformIO with Arduino framework

Decision: PlatformIO, Arduino-ESP32 framework. Two environments in a checked-in `platformio.ini`: the ESP32 target and `native` for host tests (Unity). Platform and library versions are pinned. `compile_commands.json` generated by PlatformIO replaces the hand-written `.clangd` include paths.

Rationale: reproducible builds, a first-class host-test runner (D11), and it keeps the Arduino libraries (EasyCAT, Adafruit SSD1306) with full FreeRTOS access.

Alternatives considered:
- **arduino-cli** (status quo): smallest change, but no first-class host-test story, library versions pinned only by convention, sketch layout constraints.
- **ESP-IDF directly**: best control over timers and task configuration, but EasyCAT and Adafruit libraries would need porting or Arduino-as-component, more setup for no requirement-driven gain.

### D11: Host-side unit tests for pure modules

Pure modules from D9 are tested on the PC (PlatformIO `native` environment) without hardware: calibration block encoding/CRC against vectors also used by the Python calibration project, conversion formulas and fallbacks, handshake/baseline/error cases, arbiter ordering and busy timeout, envelope ring buffer. Hardware-facing behaviour (1 kHz timing, SPI, display) is verified on the target with a checklist plus timing instrumentation.

### D12: Acquisition task rules, watchdog and instrumentation

Rules for all code running in the acquisition task (enforced by review; violations break the 1 ms budget through cross-core locks or cache stalls):

- No heap allocation (`malloc`/`new`, `String`), no `Serial`/`printf`, no float formatting. Debug output goes into a lock-free single-producer ring buffer drained by the UI task.
- No waiting on anything the UI task holds; the only blocking call is the wait for the timer notification. Multi-cycle operations (gain switch, re-probe) are state machines advanced once per cycle, never spin loops.
- No flash writes anywhere in the firmware (NVS, SPIFFS, OTA): they disable the flash cache on both cores and stall acquisition for milliseconds. A future persistence feature must revisit this decision.
- Timer ISR and anything it calls in IRAM; no floating point in the ISR.

Supervision:

- The acquisition task subscribes to the ESP32 task watchdog (timeout ~100 ms). If it hangs, the controller resets instead of leaving the LAN9252 serving a frozen input image with DataValid set.
- The PLC treats SampleCounter not advancing for more than ~20 cycles as a device fault (to be documented with the TwinCAT handshake notes). This covers the window before the watchdog fires and any failure that keeps the task alive but stops acquisition.

Instrumentation (shown on the INFO page, also useful during bring-up):

- Cycle overrun counters: incremented when a timer notification arrives while the previous cycle is still running (notifications are counted, so overruns are detected, not silently merged). Counted in two phases by the sensor link state at the start of the overrunning cycle: operational, and startup (absent, identifying, lost: samples are not valid in these states, so a missed slot costs no data). A missed tick noticed at the next cycle belongs to the cycle that ran long. Only operational overruns are a fault (requirement 0); startup overruns stay visible because they reveal timing problems early (identification overran on every cycle with 4 EEPROM reads per cycle at 800 kHz). The first cycle after power-up overruns: it runs the initial sensor probe (burst + 8 register reads) and the first `MainTask()` with cold caches, measured 1182-1438 us in v1 and 1866 us (2 counts: it ran past two ticks) once `Serial.begin()` moved to the UI task (serial-interface), which starts at the same time.
- Maximum and recent cycle execution time in microseconds.
- Command-queue drop counter.
- Stack high-water marks of both tasks; FreeRTOS stack overflow checking enabled. UI task stack sized at least 8 KB for float formatting.

Verification instrumentation (`esp32_debug` only, compiled out of the release build):

- The acquisition task only updates counters; the UI task formats and prints them on serial commands. Counters:
  - time for the burst read, each EEPROM read and `MainTask()` via `esp_timer_get_time()`: min/mean/max, kept separately for identifying and operational;
  - SPI write frames, counted in the driver's single write path;
  - invalid samples per gain change;
  - time from boot to EtherCAT OP;
  - the reset reason, read once at startup.
- Check commands print one line per verification item, `CHECK <id> PASS|FAIL key=value ...`, judged against the thresholds in `docs/verification.md`. A host script may drive them later.
- "No write without a sensor / before the first command" is shown by the write-frame counter plus the host tests, not by a bus trace.

## Risks / Trade-offs

- [Per-channel ADC rate is only ~1.125 kSPS with all four channels enabled (4.5 kSPS shared)] -> close to the 1 kHz read rate; occasional repeated raw values are possible. Mitigation: measure on hardware; the sample counter makes duplicates visible to the PLC.
- [Chip ID at EEPROM 0x1F8 is marked "legacy" in Senis code] -> verify on the actual sensor; if absent, display/report the raw bytes and record the finding.
- [Spare EEPROM region is "unused" in the datasheet but not explicitly released for user data] -> verify on one sensor that writing 0x180-0x1F7 plus ASIC checksum update leaves the sensor operational; the calibration project backs up the full EEPROM before writing.
- [EasyCAT `MainTask()` duration over SPI is unknown] -> measure early. Budget for the 1 ms cycle: burst read max <= 200 us and operational cycle max <= 800 us (20 % margin), checked with `esp32_debug` `s`. SPI frame time ~= 16 us fixed overhead (SPI transaction setup, chip select) + bytes x 8 / SPI clock; measured: burst (12 bytes) 136 us at 800 kHz and 50 us at 2.76 MHz (80 MHz / 29, set as 2.8 MHz), EEPROM read (19 bytes) 207 us and 71 us. Burst min/mean/max at 2.8 MHz: 49/50/74 us. Measured 2026-12-05 (`esp32_debug`, `s`, in OP, sensor SPI at 800 kHz): `MainTask()` min/mean/max 220/299/434 us over 73138 operational cycles, about 30-45 % of the 1 ms budget; burst 136 us (172 max); typical cycle ~460 us. During identification 4 EEPROM reads per cycle (207 us each at 800 kHz) pushed the cycle to ~1.29 ms, so every identification cycle overran (17 per identification). Changed to 1 EEPROM read per cycle (`SensorLink::kEepromReadsPerCycle`): ~650 us per identification cycle, identification takes ~66 ms (well inside the 1 s re-probe requirement).
- [GPIO 2, 12 and 15 are ESP32 strapping pins (button on 2; HSPI MISO on 12, CS on 15)] -> a level shifter or pull-up holding GPIO12 high at reset selects 1.8 V flash and prevents boot; GPIO2 must be low/floating to enter download mode. Verify boot and flashing with the sensor connected; if problematic, remap HSPI via GPIO matrix and move the button (spec unaffected).
- [NaN in REAL32 inputs] -> TwinCAT handles IEEE NaN, but downstream logging/analysis must tolerate it; DataValid is the authoritative indicator.
- [Free-running acquisition beats against the PLC cycle] -> PLC sees occasional duplicate or skipped counters; accepted for logging.
- [Cross-core data races between acquisition and UI] -> shared surface limited to two FreeRTOS queues (D1); no memory written by both tasks (D8); panel commands relative and resolved by the acquisition task (D2).
- [Acquisition task hangs while the LAN9252 keeps serving the last image] -> task watchdog reset plus PLC-side counter-stagnation check (D12).
- [Cycle overruns silently reduce the sample rate] -> counted notifications, overrun counter and max cycle time on INFO (D12).
- [Blocking resources shared across cores (UART, heap, newlib locks, flash cache)] -> acquisition task rules (D12).
- [Tick jitter from core 0 activity] -> timer interrupt allocated on core 1 (D1).
- [UI task stack overflow from float formatting] -> 8 KB stack, overflow checking, high-water marks on INFO (D12).
- [Future code bypasses SPI bus ownership] -> stated as a rule in D1; any new SPI user is a design change.

## Migration Plan

1. Regenerate EasyCAT configuration (Easy Configurator V4.3) for the new PDO layout; commit the project file, `.h`, `.bin` and ESI; load the `.bin` into the EasyCAT board's EEPROM (the LAN9252 reads its PDO configuration from there).
2. Replace the sketch with the new firmware structure; old files removed (history kept in git).
3. In TwinCAT: rescan or re-import the ESI, update PLC variable mapping and implement the command handshake.
4. Rollback: flash the previous firmware from git and re-import the previous ESI.

## Open Questions

- Firmware version string scheme shown on INFO (e.g. git describe at build time).
- Final overrange thresholds after observing real saturation behaviour (D7).
