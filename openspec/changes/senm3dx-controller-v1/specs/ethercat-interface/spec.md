# Spec Delta

## Purpose

Defines the EtherCAT process data the controller exchanges with the PLC: the 1 kHz measurement image with validity and status information, and the edge-triggered command handshake by which the PLC sets gain and channel enable.

## ADDED Requirements

### Requirement: Input process data layout
The device-to-master process data SHALL be 33 bytes, little-endian, with REAL32 values first, then UINT16, then USINT, at the exact offsets given in the layout scenario.

#### Scenario: Input layout
- **WHEN** the input process data is read by the master
- **THEN** it contains these variables at these byte offsets:

| Off | Type | Name | Meaning |
|---|---|---|---|
| 0 | REAL32 | FieldX | mT |
| 4 | REAL32 | FieldY | mT |
| 8 | REAL32 | FieldZ | mT |
| 12 | REAL32 | Temperature | degC |
| 16 | UINT16 | SampleCounter | see counter requirement |
| 18 | UINT16 | RawX | ADC counts |
| 20 | UINT16 | RawY | ADC counts |
| 22 | UINT16 | RawZ | ADC counts |
| 24 | UINT16 | RawT | ADC counts |
| 26 | USINT | GainX | gain code 0-3 |
| 27 | USINT | GainY | gain code 0-3 |
| 28 | USINT | GainZ | gain code 0-3 |
| 29 | USINT | ChannelEnable | bit0 X, bit1 Y, bit2 Z |
| 30 | USINT | ChipStatus | sensor status register |
| 31 | USINT | DeviceFlags | see flags requirement |
| 32 | USINT | CmdAck | see handshake |

#### Scenario: Image matches device description
- **WHEN** the device description (ESI) shipped with the firmware is imported into TwinCAT
- **THEN** the input variables appear with exactly the names, types and offsets above

### Requirement: Device flags
DeviceFlags SHALL contain: bit0 DataValid, bit1 SensorOperational, bit2 CalValid, bit3 CalCorrupt, bit4 AsicEepromInvalid, bit5 Overrange (any enabled axis), bit6 CmdError, bit7 reserved (0). CalValid and CalCorrupt both 0 means no calibration block is present.

#### Scenario: Sensor without calibration
- **WHEN** an operational sensor has no calibration block
- **THEN** SensorOperational is 1, CalValid is 0 and CalCorrupt is 0

#### Scenario: Sensor lost
- **WHEN** the sensor is lost
- **THEN** SensorOperational and DataValid are 0 and field values are NaN

### Requirement: Output process data layout
The master-to-device process data SHALL have this layout (6 bytes):

| Off | Type | Name | Meaning |
|---|---|---|---|
| 0 | USINT | GainX | requested gain code 0-3 |
| 1 | USINT | GainY | requested gain code 0-3 |
| 2 | USINT | GainZ | requested gain code 0-3 |
| 3 | USINT | ChannelEnable | requested bit0 X, bit1 Y, bit2 Z |
| 4 | USINT | CmdMask | bit0-2 apply GainX/Y/Z, bit3-5 apply ChannelEnable X/Y/Z |
| 5 | USINT | CmdCounter | see handshake |

#### Scenario: Output variables
- **WHEN** the ESI is imported into TwinCAT
- **THEN** the output variables appear with exactly the names, types and offsets above

### Requirement: Fresh data every cycle
The input image SHALL be updated with every acquired sample, so that each EtherCAT cycle reads the newest sample available.

#### Scenario: PLC at 1 kHz
- **WHEN** the PLC reads the input image once per 1 ms cycle for 10 s
- **THEN** SampleCounter advances by 10000 +/- 10 in total, and consecutive reads differ by 0, 1 or 2

### Requirement: Sample counter
SampleCounter SHALL increment by one per acquisition cycle, wrap from 65535 to 0, and keep counting while data is not valid or the sensor is lost.

#### Scenario: Gap during gain change
- **WHEN** a gain change makes 5 samples not valid
- **THEN** SampleCounter still advances by one for each of those samples

### Requirement: Counter stops when acquisition stops
SampleCounter SHALL advance only as a result of acquisition cycles actually executed. If acquisition stops, SampleCounter SHALL stop advancing, so that the master can detect the fault from an unchanged counter. If acquisition does not resume, the device SHALL reset itself within 1 s.

#### Scenario: Acquisition hangs
- **WHEN** the acquisition stops executing while the EtherCAT link stays in OP
- **THEN** SampleCounter in the input image stops changing, and the device resets within 1 s

#### Scenario: Master-side detection
- **WHEN** the master observes SampleCounter unchanged for 20 consecutive 1 ms cycles
- **THEN** it can conclude the device is faulted, even though DataValid may still read 1 in the frozen image

### Requirement: Command handshake
When in OP and CmdCounter differs from CmdAck, the device SHALL apply the fields selected by CmdMask once, then set CmdAck to CmdCounter after the outcome is known. Outputs SHALL otherwise have no effect; repeating the same values with an unchanged CmdCounter SHALL NOT re-apply them.

#### Scenario: Set gain on one axis
- **WHEN** the PLC writes GainY = 3, CmdMask = 0x02 and increments CmdCounter
- **THEN** only the Y gain is changed, GainY in the inputs reads 3, and CmdAck equals CmdCounter

#### Scenario: Unchanged counter
- **WHEN** the panel changes the X gain and the PLC keeps sending its previous outputs with an unchanged CmdCounter
- **THEN** the X gain set from the panel remains in effect

### Requirement: Baseline on entering OP
On entering OP the device SHALL set CmdAck to the current CmdCounter without applying any command.

#### Scenario: PLC restart
- **WHEN** the EtherCAT link re-enters OP with CmdCounter = 17 left over from a previous session
- **THEN** CmdAck becomes 17 and no gain or channel change occurs

### Requirement: Command errors
A command SHALL be rejected as a whole, applying nothing, if any selected gain value is greater than 3 or the sensor is not operational. A selected change that fails while being applied (busy timeout, read-back mismatch) SHALL also count as an error. CmdError SHALL be set after an erroneous command and cleared after the next successful one. CmdAck SHALL be updated in both cases.

#### Scenario: Invalid gain code
- **WHEN** the PLC sends GainX = 5 with CmdMask bit0 set
- **THEN** no change is applied, CmdError is 1 and CmdAck equals CmdCounter

#### Scenario: Next good command
- **WHEN** a valid command follows an erroneous one
- **THEN** it is applied and CmdError is 0

### Requirement: Last writer wins
Commands from the PLC and from the front panel SHALL be applied in the order they are received, with equal authority. The input image SHALL always report the state actually in effect.

#### Scenario: Panel after PLC
- **WHEN** the PLC sets GainZ = 2 and afterwards the panel cycles the Z gain to 3
- **THEN** GainZ in the inputs reads 3

### Requirement: Behaviour outside OP
When the EtherCAT state machine is not in OP or the link is down, the device SHALL keep acquiring and keep the current gain and channel state; output data SHALL be ignored.

#### Scenario: Cable unplugged
- **WHEN** the EtherCAT cable is removed during operation
- **THEN** gain and channel settings are unchanged and the front panel keeps working
