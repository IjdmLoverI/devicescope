#include "core/device_simulator.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>

namespace ds {

namespace {

constexpr std::size_t kMaxLine = 256;
constexpr std::size_t kMaxReplies = 32;
constexpr double kMaxRate = 200'000;
constexpr auto kSlowDelay = std::chrono::seconds(3);
/// The field stays outside its limit for the last part of every period.
constexpr double kExcursionPeriod = 20;
constexpr double kExcursionStart = 17;

struct Range {
    double low;
    double high;
};

/// A believable range for a field: its limits when it has them, otherwise what fits its type.
Range rangeOf(const Field& field) {
    if (field.min && field.max) {
        return {*field.min, *field.max};
    }
    const double low = field.min.value_or(0);
    const double span = 100 * std::abs(field.scale);
    return field.max ? Range{*field.max - span, *field.max} : Range{low, low + span};
}

} // namespace

DeviceSimulator::DeviceSimulator(PacketFormat format, SimulatorConfig config)
    : m_format(std::move(format)), m_config(config), m_random(config.seed) {
    m_config.packetsPerSecond = std::clamp(m_config.packetsPerSecond, 0.0, kMaxRate);
}

bool DeviceSimulator::chance(double probability) {
    return probability > 0 && std::uniform_real_distribution<>(0, 1)(m_random) < probability;
}

std::size_t DeviceSimulator::pick(std::size_t least, std::size_t most) {
    return std::uniform_int_distribution<std::size_t>(least, most)(m_random);
}

double DeviceSimulator::fieldValue(std::size_t index, double seconds) {
    const Field& field = m_format.fields[index];
    if (field.role == FieldRole::Sequence) {
        const auto raw = static_cast<double>(m_number & ((std::uint64_t{1} << 32U) - 1));
        // Keep the number inside its type; the encoder would otherwise stop at the maximum.
        const double size = std::exp2(static_cast<double>(8 * fieldSize(field.type)));
        return std::fmod(raw, size) * field.scale + field.offset;
    }
    // Every field gets its own slow wave, so the lines on the graph differ.
    const auto place = static_cast<double>(index);
    const double period = 6 + 5 * place;
    const double wave = std::sin(2 * std::numbers::pi * seconds / period + place);
    if (field.type == FieldType::Bool) {
        return wave > 0 ? 1 : 0;
    }
    const auto [low, high] = rangeOf(field);
    const double middle = (low + high) / 2;
    const double half = (high - low) / 2;
    const double jitter = std::uniform_real_distribution<>(-0.02, 0.02)(m_random);
    if (m_config.leaveLimits && field.max &&
        std::fmod(seconds, kExcursionPeriod) >= kExcursionStart) {
        const auto first = std::ranges::find_if(
            m_format.fields, [](const Field& item) { return item.max.has_value(); });
        if (first != m_format.fields.end() && &*first == &field) {
            return high + half * (0.15 + jitter);
        }
    }
    return middle + half * (0.6 * wave + jitter);
}

Bytes DeviceSimulator::nextPacket(double seconds) {
    std::vector<double> values(m_format.fields.size());
    for (std::size_t i = 0; i < values.size(); ++i) {
        values[i] = fieldValue(i, seconds);
    }
    ++m_number;
    return encodePacket(m_format, values);
}

void DeviceSimulator::appendPacket(Bytes& out, double seconds) {
    if (chance(m_config.faults.noise)) {
        const std::size_t count = pick(1, 12);
        for (std::size_t i = 0; i < count; ++i) {
            out.push_back(static_cast<std::uint8_t>(pick(0, 0xFF)));
        }
        m_truth.noiseBytes += count;
    }
    Bytes packet = nextPacket(seconds);
    if (chance(m_config.faults.cut)) {
        packet.resize(pick(1, packet.size() - 1));
        ++m_truth.cut;
    } else if (chance(m_config.faults.badChecksum) && packet.size() > m_format.headerSize()) {
        // The header stays, so the receiver sees a packet with a wrong checksum.
        const std::size_t at = pick(m_format.headerSize(), packet.size() - 1);
        packet[at] ^= static_cast<std::uint8_t>(pick(1, 0xFF));
        ++m_truth.damaged;
    } else {
        ++m_truth.good;
    }
    out.insert(out.end(), packet.begin(), packet.end());
}

std::vector<Bytes> DeviceSimulator::split(Bytes data) {
    std::vector<Bytes> pieces;
    if (!m_config.faults.shuffledReads) {
        if (!data.empty()) {
            pieces.push_back(std::move(data));
        }
        return pieces;
    }
    // The last piece may wait for the next call, so packets are also cut between calls.
    m_carry.insert(m_carry.end(), data.begin(), data.end());
    const std::size_t longest = 2 * m_format.maxPacketSize();
    std::size_t at = 0;
    while (at < m_carry.size()) {
        const std::size_t length = pick(1, longest);
        if (at + length > m_carry.size()) {
            break;
        }
        const auto begin = m_carry.begin() + static_cast<std::ptrdiff_t>(at);
        pieces.emplace_back(begin, begin + static_cast<std::ptrdiff_t>(length));
        at += length;
    }
    m_carry.erase(m_carry.begin(), m_carry.begin() + static_cast<std::ptrdiff_t>(at));
    return pieces;
}

std::vector<Bytes> DeviceSimulator::advance(Duration elapsed) {
    const double before = std::chrono::duration<double>(m_now).count();
    const double passed = std::chrono::duration<double>(elapsed).count();
    m_now += elapsed;

    m_debt += passed * m_config.packetsPerSecond;
    const auto count = static_cast<std::size_t>(m_debt);
    m_debt -= static_cast<double>(count);

    Bytes data;
    for (std::size_t i = 0; i < count; ++i) {
        const double part = static_cast<double>(i) / static_cast<double>(count);
        appendPacket(data, before + passed * part);
    }
    while (!m_replies.empty() && m_replies.front().due <= m_now) {
        const ByteView text = asBytes(m_replies.front().text);
        data.insert(data.end(), text.begin(), text.end());
        m_replies.pop_front();
    }
    return split(std::move(data));
}

void DeviceSimulator::write(ByteView bytes) {
    for (const std::uint8_t byte : bytes) {
        const char c = static_cast<char>(byte);
        if (c != '\r' && c != '\n') {
            if (m_line.size() < kMaxLine) {
                m_line += c;
            }
            continue;
        }
        if (!m_line.empty()) {
            runCommand(m_line);
            m_line.clear();
        }
    }
}

void DeviceSimulator::runCommand(std::string_view line) {
    std::string mark;
    if (line.starts_with('@')) {
        const std::size_t space = std::min(line.find(' '), line.size());
        mark = std::string(line.substr(0, space)) + " ";
        line.remove_prefix(std::min(space + 1, line.size()));
    }
    Duration delay{0};
    const std::string text = mark + answer(line, delay) + "\r\n";
    if (m_replies.size() >= kMaxReplies) {
        return;
    }
    // Answers leave in the order they are due, so a slow one does not hold the others.
    const Duration due = m_now + delay;
    const auto place = std::ranges::upper_bound(m_replies, due, {}, &Reply::due);
    m_replies.insert(place, Reply{due, text});
}

std::string DeviceSimulator::answer(std::string_view command, Duration& delay) {
    if (command == "PING") {
        return "PONG";
    }
    if (command == "INFO") {
        return "DeviceScope simulator, " + m_format.name;
    }
    if (command == "SLOW") {
        delay = kSlowDelay;
        return "SLOW DONE";
    }
    if (command == "RATE" || command.starts_with("RATE ")) {
        if (command.size() > 5) {
            unsigned rate = 0;
            const char* const end = command.data() + command.size();
            const auto [last, error] = std::from_chars(command.data() + 5, end, rate);
            if (error != std::errc() || last != end || rate < 1 || rate > 1000) {
                return "ERR rate must be 1..1000";
            }
            m_config.packetsPerSecond = rate;
        }
        return "RATE " + std::to_string(std::lround(m_config.packetsPerSecond));
    }
    return "ERR unknown command";
}

} // namespace ds
