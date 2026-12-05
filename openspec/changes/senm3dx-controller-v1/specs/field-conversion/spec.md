# Spec Delta

## Purpose

Converts raw SENM3Dx ADC counts into magnetic field in mT and temperature in degC, using the sensor's own calibration block when available and nominal datasheet values otherwise, and marks readings that are disabled or clipped.

## ADDED Requirements

### Requirement: Field conversion formula
For each axis, the field SHALL be computed as B [mT] = (raw - (32768 + offset)) / S, where offset and S are the calibration offset and effective sensitivity for that axis at its currently active gain.

#### Scenario: Calibrated conversion
- **WHEN** axis X is at gain code 0 with offset -40 and effective sensitivity 1083 counts/mT, and raw is 33811
- **THEN** the X field is (33811 - 32728) / 1083 = 1.000 mT

### Requirement: Coefficients from calibration block
When the sensor's calibration block is valid, the controller SHALL use its offset and sensitivity values for field conversion and its temperature values for temperature conversion.

#### Scenario: Valid block present
- **WHEN** the calibration block is valid
- **THEN** all conversions use the block's coefficients and calibration status is reported as valid

### Requirement: Nominal fallback
When the calibration block is absent or corrupt, the controller SHALL use offset 0 and the nominal sensitivities (1000, 550, 60, 6 counts/mT for gain codes 0-3) for all axes, and a temperature of 19913 counts at 0 degC with 168 counts/degC. Calibration status SHALL be reported as absent or corrupt respectively.

#### Scenario: Block absent
- **WHEN** no calibration block is present and axis Z at gain code 3 reads raw 32774
- **THEN** the Z field is 1.0 mT and calibration status is reported as absent

#### Scenario: Block corrupt
- **WHEN** the calibration block fails its CRC
- **THEN** nominal coefficients are used and calibration status is reported as corrupt

### Requirement: Temperature conversion
Temperature SHALL be computed as T [degC] = (raw_T - temp_zero) / temp_sens, using the calibration block or nominal values.

#### Scenario: Nominal temperature
- **WHEN** no calibration block is present and the temperature raw value is 23777
- **THEN** the temperature is (23777 - 19913) / 168 = 23.0 degC

### Requirement: Disabled axis
For an axis whose channel is disabled, the field value SHALL be NaN and the raw value SHALL be reported as read from the sensor (0).

#### Scenario: Axis switched OFF
- **WHEN** axis Y is disabled
- **THEN** the Y field is NaN

### Requirement: Invalid data
While samples are marked not valid (sensor absent or lost, gain switch in progress), all field values and the temperature SHALL be NaN.

#### Scenario: During gain switch
- **WHEN** a gain switch is in progress
- **THEN** X, Y, Z and temperature values are NaN

### Requirement: Overrange detection
An axis SHALL be flagged overrange when its raw value is at or below the lower saturation threshold or at or above the upper saturation threshold. Overrange SHALL NOT change the gain and SHALL NOT mark the sample not valid.

#### Scenario: Saturated high
- **WHEN** axis X reads raw 65535
- **THEN** X is flagged overrange, its field value is still computed, and the sample stays valid

#### Scenario: Mid-scale
- **WHEN** all axes read raw values near 32768
- **THEN** no axis is flagged overrange
