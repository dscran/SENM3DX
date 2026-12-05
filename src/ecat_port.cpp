// The only translation unit that includes EasyCAT.h (the library is header-only
// and is configured through macros defined before the include).
#include <stddef.h>
#include <stdint.h>  // IWYU pragma: keep - the Easy Configurator header uses these types without including them

#define CUSTOM
#include "SENM3DX.h"  // IWYU pragma: keep - defines PROCBUFFER_IN/OUT used inside EasyCAT.h
#include <EasyCAT.h>

#include "ecat_port.h"

#include <string.h>

// The Easy Configurator layout must match the spec offsets used by ecat_pdo.
#define CHECK_IN(field, size, offset)                                                \
    static_assert(sizeof(PROCBUFFER_IN::Cust.field) == (size), #field " size");      \
    static_assert(offsetof(PROCBUFFER_IN, Cust.field) == (offset), #field " offset")
#define CHECK_OUT(field, size, offset)                                               \
    static_assert(sizeof(PROCBUFFER_OUT::Cust.field) == (size), #field " size");     \
    static_assert(offsetof(PROCBUFFER_OUT, Cust.field) == (offset), #field " offset")

static_assert(CUST_BYTE_NUM_IN == ecat_pdo::kInputSize, "input PDO size");
static_assert(CUST_BYTE_NUM_OUT == ecat_pdo::kOutputSize, "output PDO size");
CHECK_IN(FieldX, 4, ecat_pdo::kOffFieldX);
CHECK_IN(FieldY, 4, ecat_pdo::kOffFieldY);
CHECK_IN(FieldZ, 4, ecat_pdo::kOffFieldZ);
CHECK_IN(Temperature, 4, ecat_pdo::kOffTemperature);
CHECK_IN(SampleCounter, 2, ecat_pdo::kOffSampleCounter);
CHECK_IN(RawX, 2, ecat_pdo::kOffRawX);
CHECK_IN(RawY, 2, ecat_pdo::kOffRawY);
CHECK_IN(RawZ, 2, ecat_pdo::kOffRawZ);
CHECK_IN(RawT, 2, ecat_pdo::kOffRawT);
CHECK_IN(GainX, 1, ecat_pdo::kOffGainX);
CHECK_IN(GainY, 1, ecat_pdo::kOffGainY);
CHECK_IN(GainZ, 1, ecat_pdo::kOffGainZ);
CHECK_IN(ChannelEnable, 1, ecat_pdo::kOffChannelEnable);
CHECK_IN(ChipStatus, 1, ecat_pdo::kOffChipStatus);
CHECK_IN(DeviceFlags, 1, ecat_pdo::kOffDeviceFlags);
CHECK_IN(CmdAck, 1, ecat_pdo::kOffCmdAck);
CHECK_OUT(GainX, 1, ecat_pdo::kOffOutGainX);
CHECK_OUT(GainY, 1, ecat_pdo::kOffOutGainY);
CHECK_OUT(GainZ, 1, ecat_pdo::kOffOutGainZ);
CHECK_OUT(ChannelEnable, 1, ecat_pdo::kOffOutChannelEnable);
CHECK_OUT(CmdMask, 1, ecat_pdo::kOffOutCmdMask);
CHECK_OUT(CmdCounter, 1, ecat_pdo::kOffOutCmdCounter);

namespace {

constexpr unsigned char kChipSelectPin = 5;  // VSPI; EasyCAT always uses the global SPI object
EasyCAT easycat(kChipSelectPin);

}  // namespace

namespace ecat_port {

bool init() {
    return easycat.Init();
}

void writeInputs(const uint8_t (&image)[ecat_pdo::kInputSize]) {
    memcpy(easycat.BufferIn.Byte, image, sizeof(image));
}

uint8_t mainTask() {
    return easycat.MainTask();
}

void readOutputs(uint8_t (&image)[ecat_pdo::kOutputSize]) {
    memcpy(image, easycat.BufferOut.Byte, sizeof(image));
}

}  // namespace ecat_port
