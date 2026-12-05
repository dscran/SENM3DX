#include "format.h"

#include <math.h>
#include <stdio.h>

namespace ui {
namespace {

constexpr uint8_t kDecimals[] = {3, 2, 2, 1};
constexpr const char* kGainLabels[] = {"G3000", "G1500", "G150", "G15"};
constexpr const char* kFieldDashes = "-------";

constexpr uint8_t kEsmInit = 0x01;
constexpr uint8_t kEsmPreOp = 0x02;
constexpr uint8_t kEsmBoot = 0x03;
constexpr uint8_t kEsmSafeOp = 0x04;
constexpr uint8_t kEsmOp = 0x08;
constexpr uint8_t kEsmMask = 0x0F;

struct CivilDate {
    int32_t year;
    uint32_t month;
    uint32_t day;
};

// Howard Hinnant's days_from_civil inverse (proleptic Gregorian calendar).
CivilDate civilFromDays(int32_t days) {
    days += 719468;
    const int32_t era = (days >= 0 ? days : days - 146096) / 146097;
    const uint32_t dayOfEra = static_cast<uint32_t>(days - era * 146097);
    const uint32_t yearOfEra = (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
    const uint32_t dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
    const uint32_t monthIndex = (5 * dayOfYear + 2) / 153;  // March = 0
    const uint32_t day = dayOfYear - (153 * monthIndex + 2) / 5 + 1;
    const uint32_t month = monthIndex < 10 ? monthIndex + 3 : monthIndex - 9;
    const int32_t year = static_cast<int32_t>(yearOfEra) + era * 400 + (month <= 2 ? 1 : 0);
    return {year, month, day};
}

}  // namespace

uint8_t fieldDecimals(uint8_t gainCode) {
    return kDecimals[gainCode & 0x03];
}

const char* gainLabel(uint8_t gainCode) {
    return kGainLabels[gainCode & 0x03];
}

const char* calStatusLabel(calblock::Status status) {
    switch (status) {
        case calblock::Status::kValid: return "valid";
        case calblock::Status::kCorrupt: return "corrupt";
        case calblock::Status::kAbsent: break;
    }
    return "absent";
}

const char* linkStateLabel(senm3dx::LinkState state) {
    switch (state) {
        case senm3dx::LinkState::kIdentifying: return "identifying";
        case senm3dx::LinkState::kOperational: return "ok";
        case senm3dx::LinkState::kLost: return "lost";
        case senm3dx::LinkState::kAbsent: break;
    }
    return "absent";
}

const char* linkFailureLabel(senm3dx::LinkFailure failure) {
    switch (failure) {
        case senm3dx::LinkFailure::kProbeImplausibleBurst: return "probe: implausible burst";
        case senm3dx::LinkFailure::kProbeInconsistentConfig: return "probe: inconsistent config reads";
        case senm3dx::LinkFailure::kImplausibleBurst: return "implausible burst";
        case senm3dx::LinkFailure::kNoEepromAck: return "no EEPROM acknowledge";
        case senm3dx::LinkFailure::kIdentifyTimeout: return "busy timeout while identifying";
        case senm3dx::LinkFailure::kNone: break;
    }
    return "-";
}

const char* ecatStateLabel(bool isEcatPresent, uint8_t ecatStatus) {
    if (!isEcatPresent) {
        return "no EasyCAT";
    }
    switch (ecatStatus & kEsmMask) {
        case kEsmPreOp: return "PREOP";
        case kEsmBoot: return "BOOT";
        case kEsmSafeOp: return "SAFEOP";
        case kEsmOp: return "OP";
        case kEsmInit: break;
        default: break;
    }
    return "not conn.";
}

void formatField(char* out, size_t size, float mT, uint8_t gainCode) {
    if (isnan(mT)) {
        snprintf(out, size, "%s", kFieldDashes);
        return;
    }
    snprintf(out, size, "%+.*f", fieldDecimals(gainCode), static_cast<double>(mT));
}

void formatAxisLine(char* out, size_t size, const AxisLine& line) {
    const char marker = line.isSelected ? '>' : ' ';
    if (!line.isEnabled) {
        snprintf(out, size, "%c%c %10s", marker, line.axisName, "off");
        return;
    }
    char value[16];
    formatField(value, sizeof(value), line.mT, line.gainCode);
    snprintf(out, size, "%c%c %8smT %-5s%c", marker, line.axisName, value, gainLabel(line.gainCode),
             line.isOverrange ? '!' : ' ');
}

void formatDate(char* out, size_t size, uint32_t daysSinceEpoch) {
    const CivilDate date = civilFromDays(static_cast<int32_t>(daysSinceEpoch));
    snprintf(out, size, "%04ld-%02lu-%02lu", static_cast<long>(date.year), static_cast<unsigned long>(date.month),
             static_cast<unsigned long>(date.day));
}

void formatChipId(char* out, size_t size, const uint8_t* chipId, size_t length) {
    size_t used = 0;
    out[0] = '\0';
    for (size_t i = 0; i < length && used + 3 <= size; ++i) {
        used += static_cast<size_t>(snprintf(out + used, size - used, "%02X", chipId[i]));
    }
}

}  // namespace ui
