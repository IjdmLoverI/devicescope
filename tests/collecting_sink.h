#pragma once

#include "core/stream_parser.h"

#include <vector>

/// Keeps everything the parser reports.
class CollectingSink final : public ds::PacketSink {
public:
    void onPacket(ds::ByteView packet, ds::ByteView payload) override {
        packets.emplace_back(packet.begin(), packet.end());
        payloads.emplace_back(payload.begin(), payload.end());
        append(packet);
    }
    void onBroken(ds::ByteView bytes, ds::BrokenReason reason) override {
        broken.emplace_back(bytes.begin(), bytes.end());
        reasons.push_back(reason);
        append(bytes);
    }
    void onLoose(ds::ByteView bytes) override {
        loose.insert(loose.end(), bytes.begin(), bytes.end());
        append(bytes);
    }

    std::vector<ds::Bytes> packets;
    std::vector<ds::Bytes> payloads;
    std::vector<ds::Bytes> broken;
    std::vector<ds::BrokenReason> reasons;
    ds::Bytes loose;
    /// All bytes in the order they were reported.
    ds::Bytes all;

private:
    void append(ds::ByteView bytes) { all.insert(all.end(), bytes.begin(), bytes.end()); }
};
