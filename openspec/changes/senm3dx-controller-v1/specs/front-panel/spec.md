# Spec Delta

## Purpose

Defines the local operator interface of the controller: a 128x64 monochrome OLED showing field values, raw values, a single-axis trend plot and device information, and three push buttons for selecting the axis, cycling its gain (including off) and switching pages.

## ADDED Requirements

### Requirement: Display refresh rate
The display SHALL be refreshed at 10 Hz. Any change of gain, channel state, flags or EtherCAT state SHALL be visible within 200 ms.

#### Scenario: Gain set by PLC
- **WHEN** the PLC changes the X gain
- **THEN** the new X gain is shown on the display within 200 ms

### Requirement: Pages
The display SHALL provide four pages, cycled in the order FIELD, RAW, PLOT, INFO, FIELD. After power-up the FIELD page SHALL be shown with axis X selected.

#### Scenario: Power-up
- **WHEN** the controller starts
- **THEN** the FIELD page is shown and axis X is selected

### Requirement: Button actions
Three buttons SHALL act as follows: the axis button selects the next axis (X, Y, Z, X); the gain button cycles the selected axis through gain 3000, 1500, 150, 15, OFF, 3000; the page button shows the next page. Axis and gain buttons SHALL have no effect on the INFO page.

#### Scenario: Gain cycle into OFF
- **WHEN** the selected axis is at gain 15 and the gain button is pressed
- **THEN** the axis channel is disabled and the axis is shown as off

#### Scenario: Gain cycle out of OFF
- **WHEN** the selected axis is OFF and the gain button is pressed
- **THEN** the axis channel is enabled at gain 3000

#### Scenario: INFO page
- **WHEN** the INFO page is shown and the gain button is pressed
- **THEN** no gain changes

### Requirement: One action per press
Each button press SHALL trigger exactly one action when the press is detected. Holding a button SHALL NOT repeat the action, and contact bounce SHALL NOT trigger extra actions. Presses at least 200 ms apart SHALL each be registered.

#### Scenario: Two quick presses
- **WHEN** the page button is pressed twice, 200 ms apart
- **THEN** the display advances by two pages

#### Scenario: Long hold
- **WHEN** the gain button is held for 3 s
- **THEN** the gain changes exactly once

#### Scenario: Two quick gain presses
- **WHEN** axis X is at gain 3000 and the gain button is pressed twice, 200 ms apart
- **THEN** X ends at gain 150, regardless of whether the first gain switch had completed when the second press occurred

### Requirement: Panel commands follow last-writer-wins
Gain and channel changes from the panel SHALL be applied with the same authority as PLC commands and SHALL be reflected in the EtherCAT input image. A panel change that fails SHALL be indicated on the display.

#### Scenario: Panel overrides PLC setting
- **WHEN** the PLC has set GainX = 0 and the gain button is pressed with X selected
- **THEN** X switches to gain 1500 and the EtherCAT input GainX reads 1

### Requirement: Panel independent of EtherCAT
The display and buttons SHALL work regardless of EtherCAT link or state.

#### Scenario: No EtherCAT connection
- **WHEN** no EtherCAT master is connected
- **THEN** all pages and buttons work normally and the EtherCAT state is shown as not connected

### Requirement: FIELD page
The FIELD page SHALL show, for X, Y and Z, the field in mT, the active gain (G3000, G1500, G150, G15) and an overrange marker, plus the temperature, EtherCAT state and calibration status (valid, absent, corrupt), and SHALL mark the selected axis. Field resolution SHALL be 3 decimals at G3000, 2 at G1500 and G150, and 1 at G15.

#### Scenario: Axis at gain 15
- **WHEN** axis Z is at gain 15 and measures 1234.56 mT
- **THEN** the Z line shows +1234.6 mT and G15

#### Scenario: Overrange
- **WHEN** axis Y is flagged overrange
- **THEN** the Y line shows the overrange marker

### Requirement: RAW page
The RAW page SHALL show the raw ADC counts for X, Y, Z and temperature, with the active gain per axis and the selected-axis marker.

#### Scenario: Raw display
- **WHEN** the RAW page is shown
- **THEN** four raw count values and three gain labels are visible

### Requirement: PLOT page
The PLOT page SHALL show a trend of the selected axis over about 12 s, with a header stating axis, gain and current field value. Each pixel column SHALL show the minimum-to-maximum range of all valid samples from one 100 ms interval.

#### Scenario: Short spike
- **WHEN** a 2 ms field spike occurs on the plotted axis
- **THEN** the column for that 100 ms interval extends to include the spike

#### Scenario: Header
- **WHEN** the plot of axis Y at gain 150 is shown
- **THEN** the header shows Y, G150 and the current Y field value

### Requirement: Plot scaling
The plot's vertical scale SHALL be fixed to the nominal measurement range of the active gain (+/-20, +/-40, +/-400, +/-4000 mT) and SHALL NOT be adjustable. Values outside the range SHALL be drawn at the edge.

#### Scenario: Scale at gain 150
- **WHEN** the plotted axis is at gain 150
- **THEN** the plot spans -400 mT to +400 mT

### Requirement: Plot history reset
The plot history SHALL be cleared when the plotted axis changes or its gain changes. Intervals without valid samples SHALL be left empty. When the plotted axis is OFF the plot SHALL show that the axis is off.

#### Scenario: Gain change while plotting
- **WHEN** the gain of the plotted axis changes
- **THEN** the plot restarts empty at the new scale

### Requirement: INFO page
The INFO page SHALL show the sensor chip ID, calibration status and calibration date, ASIC EEPROM status, EtherCAT state, measured acquisition rate and firmware version.

#### Scenario: Valid calibration
- **WHEN** the sensor has a valid calibration block dated 2026-11-12
- **THEN** the INFO page shows the calibration as valid with date 2026-11-12

### Requirement: Timing diagnostics on INFO page
The INFO page SHALL show the number of acquisition cycle overruns since power-up, counted separately for cycles that start while the sensor is operational and for all other cycles (startup, probe and identification, when samples are not valid anyway), the maximum acquisition cycle execution time in microseconds, and the number of dropped panel commands since power-up. Only overruns while the sensor is operational count as a fault.

#### Scenario: Overrun occurs
- **WHEN** one acquisition cycle takes longer than 1 ms while the sensor is operational
- **THEN** the operational overrun count shown on the INFO page increases by at least one and the maximum cycle time shown exceeds 1000 us

#### Scenario: Overrun before the sensor is operational
- **WHEN** an acquisition cycle that probes or identifies the sensor takes longer than 1 ms
- **THEN** the overrun is counted in the separate count for non-operational cycles, and the operational overrun count does not change

#### Scenario: Normal operation
- **WHEN** the controller runs normally after power-up and no panel command is dropped
- **THEN** the INFO page shows 0 operational overruns and 0 dropped commands

### Requirement: Invalid and absent data
While data is not valid, field values SHALL be shown as dashes. While the sensor is not operational, all pages except INFO SHALL show that no sensor is available, and the axis and gain buttons SHALL have no effect.

#### Scenario: No sensor
- **WHEN** the sensor is absent and the FIELD page is shown
- **THEN** the display indicates that no sensor is available
