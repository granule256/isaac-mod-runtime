"""UTF-8 display identity stays separate from ASCII login credentials."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class DisplayNameTests(unittest.TestCase):
    def run_cpp(self, code):
        with tempfile.TemporaryDirectory() as tmp:
            source, binary = Path(tmp) / "test.cpp", Path(tmp) / "test"
            source.write_text(code)
            subprocess.run(["c++", "-std=c++20", "-fno-char8_t", "-Wall", "-Wextra", "-Werror",
                            "-I" + str(ROOT / "runtime/source"),
                            "-I" + str(ROOT / "runtime/src"), str(source),
                            "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_session_decodes_names_in_members_listings_and_chat(self):
        self.run_cpp(r'''
#include "online_session.hpp"
#include <cassert>
#include <cstring>
#include <string>
using isaac::runtime::online::Session;
std::string last;
unsigned sent{};
bool Send(void*, std::string_view line) noexcept { last = line; ++sent; return true; }
int main() {
    Session session(Send, nullptr);
    assert(session.Handshake("switch-179b-input-v4"));
    session.Receive("CAPS LOBBY4"); session.Receive("OK");
    assert(!session.NicknameCapabilityKnown());
    assert(session.RequestNicknameCapability() && last == "NICKCAPS");
    session.Receive("NICKCAPS 1");
    assert(session.NicknameAvailable());
    session.Receive("ROOMINFO ABC123 0 4 0 1 0 0 0 ~e69bb2e584bf");
    session.Receive("ROOMOWNER ABC123 LoginId");
    session.Receive("ROOMINFOEND");
    assert(session.PublicRoomCount() == 1);
    assert(std::strcmp(session.Listing(0).host.data(), u8"曲儿") == 0);
    assert(std::strcmp(session.Listing(0).host_account.data(), "LoginId") == 0);
    assert(isaac::runtime::online::HostMatchesAccount(session.Listing(0), "LoginId"));
    assert(!isaac::runtime::online::HostMatchesAccount(session.Listing(0), u8"曲儿"));
    assert(!isaac::runtime::online::HostMatchesAccount(session.Listing(0), "OtherId"));
    auto legacy = session.Listing(0);
    legacy.host_account = {};
    std::strcpy(legacy.host.data(), "OldFriend");
    assert(isaac::runtime::online::HostMatchesAccount(legacy, "OldFriend"));
    session.Receive("ROOM ABC123 0");
    session.Receive("ROOMCFG 0 4 0 0 0 0");
    session.Receive("MEMBER 0 0 ~e69bb2e584bf");
    session.Receive("MEMBER 1 0 LegacyGuest");
    assert(std::strcmp(session.Member(0).name.data(), u8"曲儿") == 0);
    assert(std::strcmp(session.Member(1).name.data(), "LegacyGuest") == 0);
    for (auto* bad : {"~c080", "~eda080", "~e69bb", "~0a", "~00", "~ff", "~20"}) {
        session.Receive(std::string("MEMBER 0 0 ") + bad);
        assert(std::strcmp(session.Member(0).name.data(), u8"曲儿") == 0);
    }
    session.Receive("CHAT 1 0 e4bda0e5a5bd");
    assert(session.ChatCount() == 1);
    assert(std::strcmp(session.Chat(0).name.data(), u8"曲儿") == 0);
    Session old(Send, nullptr);
    assert(old.Handshake("switch-179b-input-v4"));
    old.Receive("CAPS LOBBY4"); old.Receive("OK");
    assert(old.RequestNicknameCapability());
    const auto once = sent;
    assert(old.RequestNicknameCapability() && sent == once);
    old.Receive("ERR BAD_REQUEST");
    assert(old.NicknameCapabilityKnown() && !old.NicknameAvailable());
    assert(old.Status().state == Session::State::Lobby && old.LastError().empty());
}
''')

    def test_nickname_store_is_bounded_profile_account_scoped_and_fail_safe(self):
        self.run_cpp(r'''
#include "online_nickname_store.hpp"
#include <cassert>
#include <cstring>
#include <map>
#include <string>
namespace names = isaac::runtime::online;
using namespace isaac::runtime;
struct Files : ISaveFilePort {
    std::map<std::string, std::string> data;
    bool fail{};
    Status Read(std::string_view name, char* out, std::size_t cap, std::size_t* size) noexcept override {
        auto it=data.find(std::string(name));
        if(it==data.end()) return Status{StatusCode::NotFound};
        *size=it->second.size();
        if(*size>cap) return Status{StatusCode::CapacityExceeded};
        std::memcpy(out,it->second.data(),*size); return Status::Ok();
    }
    Status Write(std::string_view name, std::string_view value) noexcept override {
        if(fail) return Status{StatusCode::IoFailure};
        data[std::string(name)]=std::string(value); return Status::Ok();
    }
    Status Remove(std::string_view name) noexcept override {data.erase(std::string(name));return Status::Ok();}
    Status Exists(const char*,bool*) noexcept override {return Status{StatusCode::Unsupported};}
};
int main() {
    Files files;
    std::array<char,33> name{};
    assert(!names::LoadNickname(&files,1,123,&name));
    assert(names::SaveNickname(&files,1,123,u8"曲儿").ok());
    assert(names::LoadNickname(&files,1,123,&name));
    assert(std::strcmp(name.data(),u8"曲儿")==0);
    assert(!names::LoadNickname(&files,2,123,&name));
    assert(!names::LoadNickname(&files,1,124,&name));
    std::array<char,66> wire{};
    assert(names::EncodeDisplayName(u8"曲儿",&wire));
    assert(std::strcmp(wire.data(),"~e69bb2e584bf")==0);
    assert(names::DecodeDisplayName(wire.data(),&name));
    assert(std::strcmp(name.data(),u8"曲儿")==0);
    assert(names::EncodeDisplayName("Guest Two",&wire));
    assert(names::DecodeDisplayName(wire.data(),&name));
    assert(std::strcmp(name.data(),"Guest Two")==0);
    std::string max(32,'a');
    assert(names::ValidDisplayName(max));
    assert(!names::ValidDisplayName(max+'a'));
    assert(!names::ValidDisplayName("\n"));
    assert(!names::ValidDisplayName(" leading"));
    assert(!names::ValidDisplayName(u8"全角　"));
    assert(!names::ValidDisplayName(std::string("a\0b",3)));
    assert(!names::ValidDisplayName("\xf0\x80\x80\x80"));
    assert(!names::ValidDisplayName(u8"a\u202eb"));
    assert(names::SaveNickname(&files,1,123,max).ok());
    assert(names::LoadNickname(&files,1,123,&name) && std::strlen(name.data())==32);
    assert(!names::SaveNickname(&files,0,123,"Test").ok());
    assert(!names::SaveNickname(&files,1,0,"Test").ok());
    assert(!names::SaveNickname(&files,1,123,max+'a').ok());
    files.fail=true;
    assert(!names::SaveNickname(&files,1,123,"New").ok());
    assert(names::LoadNickname(&files,1,123,&name) && std::strlen(name.data())==32);
    files.fail=false;
    files.data.begin()->second.back()^=1;
    assert(!names::LoadNickname(&files,1,123,&name));
    assert(name[0]==0);
    assert(names::SaveNickname(&files,1,123,u8"曲儿").ok());
    assert(names::SaveNickname(&files,1,123,{}).ok());
    assert(!names::LoadNickname(&files,1,123,&name));
}
''')


if __name__ == "__main__":
    unittest.main()
