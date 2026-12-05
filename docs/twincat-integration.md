# TwinCAT integration

How a TwinCAT 3 PLC uses the SENM3Dx controller: device description, process data, the
command handshake for gain and channel enable, and fault detection. The normative definition
is the `ethercat-interface` spec (`openspec/specs/ethercat-interface/spec.md`, until archived
`openspec/changes/senm3dx-controller-v1/specs/ethercat-interface/spec.md`).

## Device description (ESI)

1. Copy `esi/SENM3DX.xml` to the TwinCAT ESI folder:
   `C:\TwinCAT\3.1\Config\Io\EtherCAT\` (TwinCAT 3.1.4024).
2. In XAE: **TwinCAT > EtherCAT Devices > Reload Device Descriptions**.
3. Scan the I/O devices, or add the box manually under the EtherCAT master.
4. The EasyCAT board must carry the matching EEPROM (`esi/SENM3DX.bin`, written with Easy
   Configurator). A board with an old EEPROM reports different PDO sizes and will not reach OP
   with this ESI.

Process data only: there is no CoE/SDO mailbox.

## Variables

### Inputs (device -> PLC, 33 bytes)

| Offset | Type | Name | Meaning |
|---|---|---|---|
| 0 | REAL | FieldX | mT; NaN if not valid or X off |
| 4 | REAL | FieldY | mT; NaN if not valid or Y off |
| 8 | REAL | FieldZ | mT; NaN if not valid or Z off |
| 12 | REAL | Temperature | degC; NaN if not valid |
| 16 | UINT | SampleCounter | +1 per acquisition cycle (1 kHz), wraps at 65535 |
| 18 | UINT | RawX | ADC counts (0 when X off) |
| 20 | UINT | RawY | ADC counts |
| 22 | UINT | RawZ | ADC counts |
| 24 | UINT | RawT | ADC counts |
| 26 | USINT | GainX | gain code in effect, 0-3 |
| 27 | USINT | GainY | gain code in effect |
| 28 | USINT | GainZ | gain code in effect |
| 29 | USINT | ChannelEnable | in effect: bit0 X, bit1 Y, bit2 Z |
| 30 | USINT | ChipStatus | sensor STATUS register (bit0 EEPROM checksum error, bit1 key invalid, bit5 busy) |
| 31 | USINT | DeviceFlags | see below |
| 32 | USINT | CmdAck | see handshake |

Gain codes: 0 = G3000 (+/-20 mT), 1 = G1500 (+/-40 mT), 2 = G150 (+/-400 mT), 3 = G15
(+/-4000 mT).

DeviceFlags:

| Bit | Name | Meaning |
|---|---|---|
| 0 | DataValid | this sample is a valid measurement |
| 1 | SensorOperational | sensor present and identified |
| 2 | CalValid | calibration block valid, calibrated coefficients in use |
| 3 | CalCorrupt | calibration block present but corrupt; nominal coefficients in use |
| 4 | AsicEepromInvalid | the sensor's own EEPROM checksum/key is invalid |
| 5 | Overrange | an enabled axis is at a saturation threshold (value still computed) |
| 6 | CmdError | the last completed command failed |
| 7 | - | reserved, 0 |

CalValid = CalCorrupt = 0 means the sensor has no calibration block (nominal coefficients).

### Outputs (PLC -> device, 6 bytes)

| Offset | Type | Name | Meaning |
|---|---|---|---|
| 0 | USINT | GainX | requested gain code 0-3 |
| 1 | USINT | GainY | requested gain code 0-3 |
| 2 | USINT | GainZ | requested gain code 0-3 |
| 3 | USINT | ChannelEnable | requested: bit0 X, bit1 Y, bit2 Z |
| 4 | USINT | CmdMask | bit0-2 apply GainX/Y/Z, bit3-5 apply ChannelEnable X/Y/Z |
| 5 | USINT | CmdCounter | command trigger, see handshake |

## Command handshake

Outputs have no effect by themselves. A command is triggered by a change of CmdCounter and
applied exactly once; sending the same outputs again does nothing. This is what lets the front
panel change settings without the PLC overwriting them every cycle.

Procedure:

1. Wait until `CmdAck = CmdCounter` (no command outstanding).
2. Write the requested values (GainX/Y/Z, ChannelEnable) and CmdMask selecting the fields to
   apply. Unselected fields are ignored.
3. Increment CmdCounter (wraps 255 -> 0) in the same cycle or later.
4. Wait until `CmdAck = CmdCounter`. A gain change takes a few ms (the sensor's busy time).
5. Check CmdError: 0 = applied, 1 = failed. Read the state actually in effect from the inputs
   GainX/Y/Z and ChannelEnable.

A command fails as a whole, changing nothing, if a selected gain code is greater than 3 or the
sensor is not operational. It also fails if the sensor stays busy for more than 50 ms or the
register read-back differs from the request; in that case the inputs show what is in effect.
CmdError stays set until the next successful command.

The panel and the PLC have equal authority: commands are applied in arrival order, last writer
wins. The inputs always report the state in effect, whoever set it.

Behaviour around OP:

- Outputs are ignored outside OP (and while the SM watchdog is active).
- When the device enters OP it sets CmdAck to the current CmdCounter without applying anything.
  A PLC restart therefore never re-applies an old command; to apply settings after a restart,
  increment CmdCounter.
- While not in OP the device keeps acquiring and keeps its gain and channel state.

Example (structured text):

```iecst
// Request GainY = G150 (code 2)
IF NOT bBusy AND bRequest THEN
    stOut.GainY := 2;
    stOut.CmdMask := 16#02;          // apply GainY only
    stOut.CmdCounter := stOut.CmdCounter + 1;
    bBusy := TRUE;
    bRequest := FALSE;
ELSIF bBusy AND stIn.CmdAck = stOut.CmdCounter THEN
    bBusy := FALSE;
    bFailed := (stIn.DeviceFlags AND 16#40) <> 0;   // CmdError
END_IF
```

## Fault detection

- **Counter stagnation.** SampleCounter advances only when the device actually acquires. If it
  is unchanged for **20 consecutive 1 ms PLC cycles**, treat the device as faulted, even if
  DataValid still reads 1: the EtherCAT chip keeps serving the last input image when the
  firmware stops. The firmware resets itself within 1 s in that case (task watchdog).
- **Counter steps.** The device is free-running at 1 kHz and not synchronised to the PLC, so
  consecutive PLC reads normally differ by 1, occasionally by 0 or 2.
- **DataValid** is the authoritative validity indicator. It is 0 while the sensor is absent or
  lost, during a gain switch (a few samples, SampleCounter keeps counting) and for samples that
  fail the plausibility checks.

## NaN handling

Field values are IEEE NaN when the sample is not valid or the axis is off; Temperature is NaN
when the sample is not valid. Comparisons with NaN are always FALSE, so test DataValid (or the
channel bit) before using a value, and make loggers and downstream analysis tolerate NaN.
