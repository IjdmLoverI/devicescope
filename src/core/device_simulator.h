#pragma once

#include "core/packet_format.h"

#include <chrono>
#include <deque>
#include <random>
#include <string>
#include <vector>

namespace ds {

/// Faults of a bad line. The numbers are chances from 0 to 1.
struct SimulatorFaults {
    /// Random bytes between two packets.
    double noise = 0;
    /// The end of a packet is missing.
    double cut = 0;
    /// One byte inside a packet is changed, so its checksum is wrong.
    double badChecksum = 0;
    /// Packets are cut into pieces and glued together at random places. Nothing is lost.
    bool shuffledReads = false;
};

struct SimulatorConfig {
    double packetsPerSecond = 20;
    std::uint32_t seed = 1;
    SimulatorFaults faults{};
    /// Now and then the first field with a limit leaves its range, to show limit events.
    bool leaveLimits = false;
};

/// An imaginary device: it speaks any packet description and answers a few text commands.
/// It has no clock and no thread; the caller tells how much time has passed. The same seed gives
/// the same bytes.
class DeviceSimulator {
public:
    using Duration = std::chrono::microseconds;

    /// What was really sent, to compare with what the receiver counted.
    struct Truth {
        std::uint64_t good = 0;
        std::uint64_t cut = 0;
        std::uint64_t damaged = 0;
        std::uint64_t noiseBytes = 0;
    };

    DeviceSimulator(PacketFormat format, SimulatorConfig config);

    /// Moves the time forward and returns the pieces of data to deliver, in order.
    [[nodiscard]] std::vector<Bytes> advance(Duration elapsed);

    /// Takes bytes written to the device. A line ends with CR or LF. The answers come out of
    /// advance(). Commands: PING, INFO, RATE [n], SLOW (answers after 3 s). A line may start with
    /// "@number "; the answer then starts with the same mark.
    void write(ByteView bytes);

    [[nodiscard]] const Truth& truth() const noexcept { return m_truth; }
    [[nodiscard]] double packetsPerSecond() const noexcept { return m_config.packetsPerSecond; }

private:
    struct Reply {
        Duration due;
        std::string text;
    };

    [[nodiscard]] Bytes nextPacket(double seconds);
    [[nodiscard]] double fieldValue(std::size_t index, double seconds);
    [[nodiscard]] std::string answer(std::string_view command, Duration& delay);
    void runCommand(std::string_view line);
    void appendPacket(Bytes& out, double seconds);
    [[nodiscard]] std::vector<Bytes> split(Bytes data);
    [[nodiscard]] bool chance(double probability);
    [[nodiscard]] std::size_t pick(std::size_t least, std::size_t most);

    PacketFormat m_format;
    SimulatorConfig m_config;
    std::mt19937 m_random;
    Truth m_truth;
    Duration m_now{0};
    /// Packets that are due but not yet a whole one.
    double m_debt = 0;
    std::uint64_t m_number = 0;
    Bytes m_carry;
    std::string m_line;
    std::deque<Reply> m_replies;
};

} // namespace ds
