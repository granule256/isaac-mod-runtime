"""The native Poll GOT hook publishes input only after original Poll returns."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
HOOK = ROOT / "runtime/src/infrastructure/gotslot/input_poll_pointer_hook.cpp"
DRIVER = r'''
#include "input_poll_pointer_hook.cpp"
#include <cassert>
#include <vector>
using namespace isaac::runtime;
namespace poll=input_poll;
int phase{};
void* expectedManager{};
void Original(void* manager) {assert(manager==expectedManager && phase==0);phase=1;}
namespace isaac::runtime {
void NativeFrameClock::CompleteInputPoll() noexcept {assert(phase==1);phase=2;}
}
int main() {
    static_assert(IsRequired(HookId::NativeInputPoll));
    static_assert(BackendOf(HookId::NativeInputPoll)==HookBackend::GotSlot);
    std::vector<unsigned char> image(0xab0000);
    auto base=reinterpret_cast<std::uintptr_t>(image.data());
    std::memcpy(image.data()+poll::kPollOffset,poll::kPollBytes.data(),poll::kPollBytes.size());
    std::memcpy(image.data()+poll::kPltOffset,poll::kPltBytes.data(),poll::kPltBytes.size());
    auto put=[&](std::uintptr_t address){std::memcpy(image.data()+poll::kGotOffset,&address,8);};
    auto got=[&](){std::uintptr_t address{};std::memcpy(&address,image.data()+poll::kGotOffset,8);return address;};
    HookTarget target{};target.base=base;target.codeSize=0x68d000;
    target.imageSize=image.size();target.buildId=kTargetBuildId;
    put(base+kPltResolverOffset);
    for(auto offset:{poll::kPollOffset,poll::kPltOffset})for(unsigned byte=0;byte<16;++byte) {
        image[offset+byte]^=1;
        assert(!InstallNativeInputPollHook(target).ok());
        assert(got()==base+kPltResolverOffset);
        image[offset+byte]^=1;
    }
    auto bad=target;bad.buildId[0]^=1;assert(!InstallNativeInputPollHook(bad).ok());
    bad=target;bad.imageSize=poll::kGotOffset+7;assert(!InstallNativeInputPollHook(bad).ok());
    put(123);assert(!InstallNativeInputPollHook(target).ok());
    put(base+poll::kPollOffset);assert(InstallNativeInputPollHook(target).ok());
    assert(got()==engine_call::AddressOfFunction(&IsaacModRuntime_NativeInputPollIntercept));
    assert(s_InputPollOriginal.load(std::memory_order_acquire)==base+poll::kPollOffset);
    assert(!InstallNativeInputPollHook(target).ok());
    expectedManager=image.data();
    s_InputPollOriginal.store(engine_call::AddressOfFunction(&Original),std::memory_order_release);
    engine_call::AsFunction<NativeInputPollFn>(got())(expectedManager);
    assert(phase==2);
    s_InputPollOriginal.store(base+poll::kPollOffset,std::memory_order_release);
    put(base+kPltResolverOffset);assert(InstallNativeInputPollHook(target).ok());
    assert(got()==engine_call::AddressOfFunction(&IsaacModRuntime_NativeInputPollIntercept));
}
'''

ONLINE_DRIVER = r'''
#include "input_poll_pointer_hook.cpp"
#include <cassert>
#include <cstring>
#include <vector>
using namespace isaac::runtime;
namespace poll=input_poll;
namespace isaac::runtime {
void NativeFrameClock::CompleteInputPoll() noexcept {}
}
int main() {
    constexpr std::uintptr_t disconnectEntry=0x432024;
    constexpr std::uintptr_t disconnectPlt=0x67E1A0;
    constexpr std::uintptr_t disconnectGot=0xAA5038;
    constexpr std::array<std::uint8_t,16> disconnectEntryBytes{
        0xff,0x83,0x02,0xd1,0xfd,0x7b,0x04,0xa9,
        0xfd,0x03,0x01,0x91,0xfc,0x6f,0x05,0xa9};
    constexpr std::array<std::uint8_t,16> disconnectPltBytes{
        0x30,0x21,0x00,0xf0,0x11,0x1e,0x40,0xf9,
        0x10,0xe2,0x00,0x91,0x20,0x02,0x1f,0xd6};
    std::vector<unsigned char> image(0xab0000);
    auto base=reinterpret_cast<std::uintptr_t>(image.data());
    auto copy=[&](std::uintptr_t offset,const auto& bytes) {
        std::memcpy(image.data()+offset,bytes.data(),bytes.size());
    };
    auto put=[&](std::uintptr_t offset,std::uintptr_t value) {
        std::memcpy(image.data()+offset,&value,sizeof(value));
    };
    auto get=[&](std::uintptr_t offset) {
        std::uintptr_t value{};
        std::memcpy(&value,image.data()+offset,sizeof(value));
        return value;
    };
    copy(poll::kPollOffset,poll::kPollBytes);
    copy(poll::kPltOffset,poll::kPltBytes);
    copy(disconnectEntry,disconnectEntryBytes);
    copy(disconnectPlt,disconnectPltBytes);
    put(poll::kGotOffset,base+poll::kPollOffset);
    put(disconnectGot,base+disconnectEntry);
    HookTarget target{};
    target.base=base;
    target.codeSize=0x68d000;
    target.imageSize=image.size();
    target.buildId=kTargetBuildId;

    // Poll and disconnect are published before engine binding. If the last
    // validation fails, both earlier GOT writes must be rolled back and the
    // installer must report failure rather than marking the route installed.
    const auto failed=InstallNativeInputPollHookWith(
        target,
        InstallControllerDisconnect,
        +[](std::uintptr_t){return false;},
        RollbackInputPoll,
        RollbackControllerDisconnect);
    assert(!failed.ok());
    assert(get(poll::kGotOffset)==base+poll::kPollOffset);
    assert(get(disconnectGot)==base+disconnectEntry);
    assert(s_InputPollOriginal.load(std::memory_order_acquire)==0);
    assert(s_ControllerDisconnectOriginal.load(std::memory_order_acquire)==0);

    // If rollback itself cannot restore one wrapper, the original callable
    // context must remain published so the residual wrapper forwards safely.
    const auto brokenRollback=InstallNativeInputPollHookWith(
        target,
        InstallControllerDisconnect,
        +[](std::uintptr_t){return false;},
        RollbackInputPoll,
        +[](const PointerPatch&){return false;});
    assert(!brokenRollback.ok());
    assert(get(poll::kGotOffset)==base+poll::kPollOffset);
    assert(get(disconnectGot)==
        engine_call::AddressOfFunction(&HandleControllerDisconnect));
    assert(s_InputPollOriginal.load(std::memory_order_acquire)==0);
    assert(s_ControllerDisconnectOriginal.load(std::memory_order_acquire)==
        base+disconnectEntry);
    put(disconnectGot,base+disconnectEntry);
    s_ControllerDisconnectOriginal.store(0,std::memory_order_release);

    const auto success=InstallNativeInputPollHookWith(
        target,
        InstallControllerDisconnect,
        +[](std::uintptr_t){return true;},
        RollbackInputPoll,
        RollbackControllerDisconnect);
    assert(success.ok());
    assert(get(poll::kGotOffset)==
        engine_call::AddressOfFunction(&IsaacModRuntime_NativeInputPollIntercept));
    assert(get(disconnectGot)==
        engine_call::AddressOfFunction(&HandleControllerDisconnect));
    assert(s_InputPollOriginal.load(std::memory_order_acquire)==
        base+poll::kPollOffset);
    assert(s_ControllerDisconnectOriginal.load(std::memory_order_acquire)==
        base+disconnectEntry);
}
'''


class NativeInputPollHookTests(unittest.TestCase):
    def test_required_route(self):
        catalog = (ROOT / "runtime/src/domain/runtime/hook_catalog.hpp").read_text()
        self.assertRegex(catalog, r'HookId::NativeInputPoll,\s*"NativeInputPoll",\s*HookBackend::GotSlot,\s*true')
        adapter = (ROOT / "runtime/src/infrastructure/gotslot/got_slot_hook_adapter.cpp").read_text()
        self.assertIn("HookId::NativeInputPoll", adapter)
        self.assertIn("InstallNativeInputPollHook(target)", adapter)

    def test_real_callback_order_and_guarded_got_install(self):
        self.assertTrue(HOOK.is_file(), "native Poll return hook must exist")
        with tempfile.TemporaryDirectory(prefix="isaac-native-poll-") as directory:
            path = Path(directory)
            shim = path / "lib/util/sys/rw_pages.hpp"
            shim.parent.mkdir(parents=True)
            shim.write_text("""#pragma once
#include <cstdint>
#include <cstddef>
namespace exl::util {struct RwPages {std::uintptr_t address;
RwPages(std::uintptr_t p,std::size_t):address(p){}
std::uintptr_t GetRw()const{return address;}void Flush(){}};}
""")
            (path / "test.cpp").write_text(DRIVER)
            binary = path / "test"
            result = subprocess.run([
                "c++", "-std=c++20", "-Wall", "-Wextra", "-Werror",
                "-I" + str(path), "-I" + str(HOOK.parent),
                "-I" + str(ROOT / "runtime/source"), "-I" + str(ROOT / "runtime/src"),
                str(path / "test.cpp"), "-o", str(binary),
            ], text=True, capture_output=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], text=True, capture_output=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_online_install_is_transactional_and_rolls_back_child_failure(self):
        with tempfile.TemporaryDirectory(prefix="isaac-native-poll-online-") as directory:
            path = Path(directory)
            shim = path / "lib/util/sys/rw_pages.hpp"
            shim.parent.mkdir(parents=True)
            shim.write_text("""#pragma once
#include <cstdint>
#include <cstddef>
namespace exl::util {struct RwPages {std::uintptr_t address;
RwPages(std::uintptr_t p,std::size_t):address(p){}
std::uintptr_t GetRw()const{return address;}void Flush(){}};}
""")
            (path / "test.cpp").write_text(ONLINE_DRIVER)
            binary = path / "test"
            result = subprocess.run([
                "c++", "-std=c++20", "-Wall", "-Wextra", "-Werror",
                "-DISAAC_RUNTIME_ONLINE_INPUT=1",
                "-I" + str(path), "-I" + str(HOOK.parent),
                "-I" + str(ROOT / "runtime/source"), "-I" + str(ROOT / "runtime/src"),
                str(path / "test.cpp"), "-o", str(binary),
            ], text=True, capture_output=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(binary)], text=True, capture_output=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
