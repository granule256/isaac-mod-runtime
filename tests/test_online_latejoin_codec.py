from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "runtime/source"


HARNESS = r'''
#include "online_latejoin_codec.hpp"

#include <cassert>
#include <cstdint>
#include <vector>

namespace codec = isaac::runtime::online_latejoin_codec;

namespace {

codec::Frame MakeFrame() {
    codec::Frame frame{};
    frame.flags = codec::kFlagNativeSnapshot;
    for (std::uint32_t value = 0; value < 4096; ++value) {
        frame.payload.push_back(static_cast<std::uint8_t>(value));
    }
    return frame;
}

void TestCapabilityNegotiation() {
    assert(codec::IsCapabilityRequest("IJOINCAPS"));
    assert(!codec::IsCapabilityRequest("CAPS LATEJOIN1"));
    assert(!codec::IsCapabilityRequest("IJOINCAP"));
    assert(codec::ObserveCapability("CAPS LOBBY4") ==
           codec::CapabilityObservation::Ignored);
    assert(codec::ObserveCapability("CAPS LATEJOIN1") ==
           codec::CapabilityObservation::Available);
    assert(codec::ObserveCapabilityToken("LATEJOIN1") ==
           codec::CapabilityObservation::Available);
    assert(codec::ObserveCapabilityToken("LOBBY4") ==
           codec::CapabilityObservation::Ignored);
    assert(codec::ObserveCapability("CAPS LATEJOIN") ==
           codec::CapabilityObservation::Ignored);
}

void TestRoundTripAndStableEncoding() {
    const auto input = MakeFrame();
    std::vector<std::uint8_t> wire;
    assert(codec::Encode(input, wire) == codec::Result::Ok);
    assert(wire.size() == codec::kFixedHeaderBytes + input.payload.size());

    codec::Frame output{};
    assert(codec::Decode(wire.data(), wire.size(), output) == codec::Result::Ok);
    assert(output.flags == input.flags);
    assert(output.payload == input.payload);

    std::vector<std::uint8_t> reencoded;
    assert(codec::Encode(output, reencoded) == codec::Result::Ok);
    assert(reencoded == wire);
}

codec::Frame Sentinel() {
    codec::Frame frame{};
    frame.flags = 0xEEEE;
    frame.payload = {0xAA, 0xBB};
    return frame;
}

void ExpectUnchangedFailure(
    const std::vector<std::uint8_t>& wire,
    codec::Result expected) {
    auto output = Sentinel();
    assert(codec::Decode(wire.data(), wire.size(), output) == expected);
    assert(output.flags == 0xEEEE);
    assert((output.payload == std::vector<std::uint8_t>{0xAA, 0xBB}));
}

void TestRejectsCorruptionWithoutChangingOutput() {
    std::vector<std::uint8_t> wire;
    assert(codec::Encode(MakeFrame(), wire) == codec::Result::Ok);

    auto badMagic = wire;
    badMagic[0] ^= 0x80;
    ExpectUnchangedFailure(badMagic, codec::Result::BadMagic);

    auto badVersion = wire;
    badVersion[8] ^= 1;
    ExpectUnchangedFailure(badVersion, codec::Result::UnsupportedVersion);

    auto badFlags = wire;
    badFlags[10] |= 2;
    ExpectUnchangedFailure(badFlags, codec::Result::InvalidFlags);

    auto trailing = wire;
    trailing.push_back(0);
    ExpectUnchangedFailure(trailing, codec::Result::TrailingBytes);

    auto truncated = wire;
    truncated.pop_back();
    ExpectUnchangedFailure(truncated, codec::Result::Truncated);

    auto badPayload = wire;
    badPayload[codec::kFixedHeaderBytes + 7] ^= 0x40;
    ExpectUnchangedFailure(badPayload, codec::Result::BindingMismatch);
}

void TestLimits() {
    codec::Frame empty{};
    std::vector<std::uint8_t> wire;
    assert(codec::Encode(empty, wire) == codec::Result::InvalidLengths);

    codec::Frame oversized{};
    oversized.payload.resize(codec::kMaxPayloadBytes + 1);
    assert(codec::Encode(oversized, wire) == codec::Result::TooLarge);
}

} // namespace

int main() {
    TestCapabilityNegotiation();
    TestRoundTripAndStableEncoding();
    TestRejectsCorruptionWithoutChangingOutput();
    TestLimits();
}
'''


class OnlineLateJoinCodecTests(unittest.TestCase):
    def test_capability_and_bounded_envelope(self):
        with tempfile.TemporaryDirectory(prefix="online-latejoin-codec-") as temp:
            root = Path(temp)
            source = root / "test.cpp"
            binary = root / "test"
            source.write_text(HARNESS, encoding="utf-8")
            build = subprocess.run(
                [
                    "c++",
                    "-std=c++20",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-fno-exceptions",
                    "-fno-rtti",
                    f"-I{SOURCE}",
                    str(source),
                    "-o",
                    str(binary),
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            ran = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)


if __name__ == "__main__":
    unittest.main()
