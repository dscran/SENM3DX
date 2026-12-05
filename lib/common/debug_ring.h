// Lock-free single-producer/single-consumer ring of fixed-size debug records (design D12).
// The acquisition task (producer) stores raw numbers only; the UI task (consumer) formats
// and prints them. When full, new records are dropped and counted.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <atomic>

namespace debug {

enum class Event : uint16_t {
    kLinkState = 1,      // a = LinkState, b = LinkFailure
    kCommandDone = 2,    // a = arbiter::Source (0 panel, 1 PLC, 2 serial), b = tag, c = error
    kOverrun = 3,        // a = operational overruns, b = cycle time in us, c = startup overruns
    kEcatState = 4,      // a = EasyCAT MainTask status
    kCalibration = 5,    // a = calblock::Status
    kRawFrame = 6,       // a = frameHeader(), b/c = 8 frame bytes from packBytes()
};

// Short description for log lines, naming the meaning of a, b, c.
inline const char* eventDescription(Event event) {
    switch (event) {
        case Event::kLinkState: return "sensor link: state (0 absent, 1 identifying, 2 ok, 3 lost), failure";
        case Event::kCommandDone: return "command done: source (0 panel, 1 PLC, 2 serial), tag, error";
        case Event::kOverrun: return "cycle overrun: operational overruns, cycle us, startup overruns";
        case Event::kEcatState: return "EtherCAT status: ESM state (1 init, 2 preop, 4 safeop, 8 op), +128 SM watchdog";
        case Event::kCalibration: return "calibration block: 0 absent, 1 valid, 2 corrupt";
        case Event::kRawFrame: return "raw SPI frame";
    }
    return "?";
}

// Raw SPI frames for DBG:RAW, 8 bytes per record.
enum class RawFrame : uint8_t { kBurst = 1, kEeprom = 2, kEepromSkippedBusy = 3 };
constexpr size_t kRawBytesPerRecord = 8;

constexpr int32_t frameHeader(RawFrame kind, size_t length, size_t offset) {
    return static_cast<int32_t>((static_cast<uint32_t>(kind) << 16) | ((length & 0xFF) << 8) | (offset & 0xFF));
}
constexpr RawFrame frameKind(int32_t header) { return static_cast<RawFrame>((header >> 16) & 0xFF); }
constexpr size_t frameLength(int32_t header) { return (static_cast<uint32_t>(header) >> 8) & 0xFF; }
constexpr size_t frameOffset(int32_t header) { return static_cast<uint32_t>(header) & 0xFF; }

// Up to 4 bytes from `bytes[0..count)` into one int32, first byte in the lowest bits.
inline int32_t packBytes(const uint8_t* bytes, size_t count) {
    uint32_t packed = 0;
    for (size_t i = 0; i < count && i < 4; ++i) {
        packed |= static_cast<uint32_t>(bytes[i]) << (8 * i);
    }
    return static_cast<int32_t>(packed);
}

inline uint8_t unpackByte(int32_t packed, size_t index) {
    return static_cast<uint8_t>(static_cast<uint32_t>(packed) >> (8 * index));
}

struct Record {
    uint32_t sampleCounter;
    Event event;
    int32_t a;
    int32_t b;
    int32_t c;
};

template <size_t Capacity>
class Ring {
    static_assert((Capacity & (Capacity - 1)) == 0, "capacity must be a power of two");

public:
    // Producer side. Returns false (and counts the drop) if the ring is full.
    bool push(const Record& record) {
        const uint32_t head = head_.load(std::memory_order_relaxed);
        const uint32_t tail = tail_.load(std::memory_order_acquire);
        if (head - tail == Capacity) {
            dropped_.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        records_[head & (Capacity - 1)] = record;
        head_.store(head + 1, std::memory_order_release);
        return true;
    }

    // Consumer side. Returns false if the ring is empty.
    bool pop(Record& record) {
        const uint32_t tail = tail_.load(std::memory_order_relaxed);
        const uint32_t head = head_.load(std::memory_order_acquire);
        if (head == tail) {
            return false;
        }
        record = records_[tail & (Capacity - 1)];
        tail_.store(tail + 1, std::memory_order_release);
        return true;
    }

    uint32_t dropped() const { return dropped_.load(std::memory_order_relaxed); }

private:
    Record records_[Capacity] = {};
    std::atomic<uint32_t> head_{0};  // written by the producer only
    std::atomic<uint32_t> tail_{0};  // written by the consumer only
    std::atomic<uint32_t> dropped_{0};
};

}  // namespace debug
