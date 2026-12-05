# Spec Delta

## Purpose

Defines how the controller talks to the SENM3Dx 3D Hall sensor: acquiring field and temperature samples at 1 kHz, changing gain and channel enable safely, and detecting, identifying and recovering the sensor without ever altering its non-volatile configuration.

## ADDED Requirements

### Requirement: Periodic acquisition at 1 kHz
The controller SHALL acquire one sample every 1 ms (1000 Hz nominal, free-running) while a sensor is operational. Each sample SHALL consist of the status register and the X, Y, Z and temperature ADC values, read together in a single burst so that all values belong to the same instant.

#### Scenario: Steady-state rate
- **WHEN** the sensor is operational for 10 s with no commands issued
- **THEN** the controller acquires 10000 +/- 10 samples

#### Scenario: Consistent sample
- **WHEN** a sample is acquired
- **THEN** status, X, Y, Z and temperature values in that sample originate from one contiguous read of the status and ADC registers

### Requirement: Acquisition independent of display and buttons
Display refresh and button handling SHALL NOT delay or interrupt acquisition.

#### Scenario: Display refresh in progress
- **WHEN** a full display frame is being transferred to the OLED
- **THEN** acquisition continues at 1 kHz without missed samples

### Requirement: Write access limited to gain and channel enable
The controller SHALL write only the gain-selection bits (1:0) of the three gain control registers and the X/Y/Z enable bits (0-2) of the channel control register, preserving all other bits. It SHALL NOT write any other register and SHALL NOT write the sensor EEPROM.

#### Scenario: Gain write preserves other bits
- **WHEN** the gain of axis X is changed and the X gain control register holds additional set bits outside 1:0
- **THEN** after the write those other bits are unchanged

#### Scenario: No EEPROM writes
- **WHEN** the controller runs through startup, normal operation, gain and channel changes, sensor loss and recovery
- **THEN** no EEPROM write command is ever issued to the sensor

### Requirement: Temperature channel always enabled
The controller SHALL keep the temperature channel enabled whenever it writes the channel control register.

#### Scenario: Disabling a field axis
- **WHEN** axis Y is switched OFF
- **THEN** the temperature channel remains enabled

### Requirement: Gain change respects device busy
Before writing a gain control register the controller SHALL wait until the sensor's busy flag is clear. If busy does not clear within 50 ms, the gain change SHALL fail and be reported as a command error. Acquisition SHALL continue while waiting.

#### Scenario: Busy clears
- **WHEN** a gain change is requested while the busy flag is set and the flag clears 5 ms later
- **THEN** the gain is written after the flag clears

#### Scenario: Busy stuck
- **WHEN** a gain change is requested and the busy flag stays set for more than 50 ms
- **THEN** the gain is not written and a command error is reported

### Requirement: Data invalid during gain switch
From the moment a gain write is issued until the first sample acquired after the busy flag has cleared again, all samples SHALL be marked not valid. The sample count SHALL keep advancing during this gap.

#### Scenario: Gap around gain change
- **WHEN** the gain of any axis is changed
- **THEN** samples are marked not valid from the write until busy clears, and the first sample after that is valid

### Requirement: Reported state mirrors the sensor
The gain and channel-enable state reported to other parts of the system SHALL be read back from the sensor registers, at startup, after every write, and at least every 100 ms.

#### Scenario: Write verified by read-back
- **WHEN** a gain or channel write completes but the read-back value differs from the requested one
- **THEN** a command error is reported and the read-back value is what is reported as current state

#### Scenario: State changed outside the controller
- **WHEN** the sensor's gain register changes without a controller write (e.g. sensor reset)
- **THEN** the reported gain reflects the new value within 100 ms

### Requirement: Initial state taken from the sensor
At startup and after recovery the controller SHALL adopt the gain and channel-enable state the sensor powers up with, and SHALL NOT impose stored or default settings.

#### Scenario: Power-up
- **WHEN** the controller starts with a sensor whose EEPROM defaults select gain 150 on all axes
- **THEN** the reported gain is 150 on all axes and no gain write is issued

### Requirement: Read-only sensor probe
Before any write, the controller SHALL establish that a sensor is present using reads only. The probe SHALL fail if the status register reserved bits (7:6) are not zero, if reads return all 0x00 or all 0xFF, or if repeated reads of the configuration registers are inconsistent.

#### Scenario: No sensor connected
- **WHEN** the controller starts with no sensor attached
- **THEN** the probe fails, no write is issued, and the sensor is reported absent

#### Scenario: Sensor connected
- **WHEN** the controller starts with a working sensor attached
- **THEN** the probe succeeds without issuing any write

### Requirement: Sensor identification at startup
After a successful probe the controller SHALL read the chip ID (EEPROM 0x1F8-0x1FD), the ASIC EEPROM validity flags (status bits 0 and 1), and the calibration block, before reporting the sensor operational.

#### Scenario: ASIC EEPROM invalid
- **WHEN** the status register reports an EEPROM checksum error or invalid key
- **THEN** the sensor is still operated and an "ASIC EEPROM invalid" condition is reported

### Requirement: Sensor loss detection and recovery
During operation the controller SHALL apply the probe's plausibility rules to every sample. After 10 consecutive implausible samples it SHALL report the sensor lost, mark data not valid, and re-probe at least once per second. On a successful re-probe it SHALL repeat the full identification sequence, including reloading the calibration block.

#### Scenario: Cable disconnected
- **WHEN** reads become implausible for 10 consecutive samples
- **THEN** the sensor is reported lost and data is marked not valid

#### Scenario: Different sensor reconnected
- **WHEN** a sensor becomes plausible again after having been lost
- **THEN** chip ID and calibration block are read anew before data is marked valid

### Requirement: No hot-plug support
The controller's documented operating conditions SHALL exclude connecting or disconnecting the sensor while the controller is powered. Loss detection and recovery exist to avoid applying stale identity or calibration, not to make hot-plugging safe.

#### Scenario: Documentation of operating conditions
- **WHEN** the controller's operating conditions are documented
- **THEN** they state that the sensor must only be connected or disconnected with the controller unpowered
