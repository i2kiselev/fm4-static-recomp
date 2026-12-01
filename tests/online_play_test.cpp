// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_test_macros.hpp>

#include <rex/cvar.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "online/backend.h"
#include "online/meeting_points.h"
#include "config/host_config.h"
#include "online_play.h"
#include "ui/hostui/menu.h"
#include "ui/online_page.h"

namespace {

namespace config = fm4_static_recomp::config;
namespace online = fm4_static_recomp::online;
namespace ui = fm4_static_recomp::ui;
using fm4_static_recomp::hostui::MenuScreen;
using fm4_static_recomp::hostui::NavCommand;

const std::vector<online::NetworkAdapter> kAdapters = {{"Ethernet", "192.168.1.2"}, {"Hamachi", "25.1.2.3"}};

std::string ReadAll(const std::filesystem::path& path) {
  std::ifstream in(path);
  std::stringstream text;
  text << in.rdbuf();
  return text.str();
}

void TypeText(MenuScreen& page, const std::string& text) {
  for (const char c : text) page.text_entry().type(char32_t(c));
}

}  // namespace

TEST_CASE("NETWORK resolves to that network's address", "[online]") {
  CHECK(online::ResolveNetworkAddress("auto", kAdapters).empty());
  CHECK(online::ResolveNetworkAddress("", kAdapters).empty());
  CHECK(online::ResolveNetworkAddress("Hamachi", kAdapters) == "25.1.2.3");
  CHECK(online::ResolveNetworkAddress("Gone", kAdapters).empty());
}

TEST_CASE("A friend's address is checked", "[online]") {
  CHECK(online::ParseAddress("25.1.2.3") == "25.1.2.3");
  CHECK(online::ParseAddress("  25.1.2.3\n") == "25.1.2.3");
  CHECK(online::ParseAddress("25.1.2").empty());
  CHECK(online::ParseAddress("25.1.2.3.4").empty());
  CHECK(online::ParseAddress("256.1.2.3").empty());
  CHECK(online::ParseAddress("hello").empty());
  CHECK(online::ParseAddress("").empty());
}

TEST_CASE("Friends survive the setting's text", "[online]") {
  const auto friends = online::ParseFriends("Sam=25.1.1.1, 25.2.2.2,Bad=nope");
  REQUIRE(friends.size() == 2);
  CHECK(friends[0].name == "Sam");
  CHECK(friends[0].address == "25.1.1.1");
  CHECK(friends[1].name == "25.2.2.2");
  CHECK(online::FriendAddresses(friends) == "25.1.1.1,25.2.2.2");
  CHECK(online::ParseFriends(online::FriendsSetting(friends)).size() == 2);
}

TEST_CASE("A join code carries the host and catches typing mistakes", "[online]") {
  const std::string code = online::MakeJoinCode("203.0.113.7", 47624, "CAFE1234DEADBEEF0042");
  REQUIRE(code.size() == 32);  // 28 letters in groups of six
  CHECK(code[6] == '-');
  CHECK(code[13] == '-');
  const auto target = online::ReadJoinCode(code);
  REQUIRE(target);
  REQUIRE(target->addresses.size() == 1);
  CHECK(target->addresses[0] == "203.0.113.7");
  CHECK(target->port == 47624);
  CHECK(target->secret == "CAFE1234DEADBEEF0042");

  // Lower case, no dashes, spaces around it, and the letters people mix up with digits.
  std::string loose;
  for (const char c : code) {
    if (c != '-') loose += char(std::tolower(static_cast<unsigned char>(c)));
  }
  CHECK(online::ReadJoinCode(" " + loose + "\n"));
  std::string mixed = code;
  for (char& c : mixed) {
    if (c == '0') c = 'O';
    if (c == '1') c = 'I';
  }
  CHECK(online::ReadJoinCode(mixed));

  // Every single wrong character is caught.
  const std::string alphabet = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
  for (size_t i = 0; i < code.size(); ++i) {
    if (code[i] == '-') continue;
    std::string wrong = code;
    wrong[i] = alphabet[(alphabet.find(code[i]) + 1) % alphabet.size()];
    CHECK_FALSE(online::ReadJoinCode(wrong));
  }
  CHECK_FALSE(online::ReadJoinCode(""));
  CHECK_FALSE(online::ReadJoinCode("hello"));
  CHECK_FALSE(online::ReadJoinCode(code + "A"));

  // With IPv6 as well: longer, and the joiner tries IPv6 first.
  const std::string both = online::MakeJoinCode("192.168.1.2", 47624, "CAFE1234DEADBEEF0042", "2001:db8::1234");
  const auto two = online::ReadJoinCode(both);
  REQUIRE(two);
  REQUIRE(two->addresses.size() == 2);
  CHECK(two->addresses[0] == "2001:db8::1234");
  CHECK(two->addresses[1] == "192.168.1.2");
  CHECK(two->secret == "CAFE1234DEADBEEF0042");
  for (size_t i = 0; i < both.size(); ++i) {
    if (both[i] == '-') continue;
    std::string wrong = both;
    wrong[i] = alphabet[(alphabet.find(both[i]) + 1) % alphabet.size()];
    CHECK_FALSE(online::ReadJoinCode(wrong));
  }
}

TEST_CASE("A public address has to be one", "[online]") {
  CHECK(online::ParsePublicAddress(" 203.0.113.7\n") == "203.0.113.7");
  CHECK(online::ParsePublicAddress("2001:db8::1") == "2001:db8::1");
  CHECK(online::ParsePublicAddress("192.168.1.2").empty());
  CHECK(online::ParsePublicAddress("10.0.0.1").empty());
  CHECK(online::ParsePublicAddress("100.72.1.2").empty());
  CHECK(online::ParsePublicAddress("127.0.0.1").empty());
  CHECK(online::ParsePublicAddress("fe80::1").empty());
  CHECK(online::ParsePublicAddress("hello").empty());
}

// The main page's last row, ADVANCED, opened: its rows replace the main page's.
void OpenAdvanced(MenuScreen& page) {
  REQUIRE(page.rows().back().label == "ADVANCED");
  REQUIRE(page.SetFocus(page.rows().size() - 1));
  page.Handle(NavCommand::kAccept);
  page.Update(false);
  REQUIRE(page.rows()[0].slots()[0] == "BACK");
}

TEST_CASE("The ONLINE page: off by default, friends added and removed", "[online]") {
  const auto dir = std::filesystem::temp_directory_path() / "fm4_online_page_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  config::HostConfig file(dir / "online.toml");
  REQUIRE(file.Load());
  rex::cvar::SetFlagByName("fm4_online_play", "false");  // tests run in random order: start from off
  rex::cvar::SetFlagByName("fm4_online_who", "friends");
  std::string pasted = " 25.9.8.7\r\n";
  auto page = ui::CreateOnlinePage(file, [] { return kAdapters; }, [&pasted] { return pasted; });
  // the main page: ONLINE PLAY, MY FRIEND CODE, MY TAG, FRIENDS, ADD FRIEND, PUBLIC BOARD, ADVANCED
  REQUIRE(page->rows().size() == 7);
  CHECK(page->rows()[0].value() == "OFF");
  page->rows()[0].adjust(1);
  CHECK(page->rows()[0].value() == "ON");
  page->rows()[0].adjust(-1);

  // ADVANCED: BACK, CONNECTION, NETWORK, NETWORK FRIENDS, YOUR ADDRESS, ADD FRIEND, CONNECTION AND PRIVACY (+7),
  // PUBLIC RACES, MEETING POINTS
  OpenAdvanced(*page);
  REQUIRE(page->rows().size() == 16);
  CHECK_FALSE(page->rows()[1].is_enabled());
  CHECK_FALSE(page->rows()[2].is_enabled());
  CHECK_FALSE(page->rows()[5].is_enabled());
  // BACK (as B does) shows the main page again, ADVANCED focused
  REQUIRE(page->SetFocus(0));
  page->Handle(NavCommand::kAccept);
  page->Update(false);
  REQUIRE(page->rows().size() == 7);
  CHECK(page->focus() == 6);
  page->rows()[0].adjust(1);
  OpenAdvanced(*page);
  CHECK(page->rows()[1].value() == "HOME / VPN");
  page->rows()[2].adjust(1);
  page->rows()[2].adjust(1);
  CHECK(page->rows()[2].value() == "HAMACHI");
  page->Handle(NavCommand::kApply);
  CHECK(page->status().text != "UNSAVED CHANGES");  // applied
  CHECK(page->rows()[4].label == "YOUR ADDRESS");
  CHECK(page->rows()[4].slots()[0] == "25.1.2.3");  // the chosen network's

  // ADD FRIEND opens the two fields in its place.
  REQUIRE(page->rows()[5].label == "ADD FRIEND");
  REQUIRE(page->SetFocus(5));
  page->Handle(NavCommand::kAccept);
  page->Update(false);
  REQUIRE(page->typing());
  REQUIRE(page->rows().size() == 17);
  CHECK(page->focus() == 5);
  TypeText(*page, "Sam=,");
  CHECK(page->rows()[5].slots()[0] == "Sam_");
  page->Handle(NavCommand::kAccept);
  CHECK(page->focus() == 6);

  // A bad address stays in the field.
  TypeText(*page, "25.1x");
  CHECK(page->rows()[6].slots()[0] == "25.1_");
  page->Handle(NavCommand::kAccept);
  CHECK(page->typing());
  CHECK(page->status().warning);
  for (int i = 0; i < 4; ++i) page->text_entry().erase();
  page->text_entry().paste();
  page->Handle(NavCommand::kAccept);
  page->Update(false);

  // Saved at once; the friend's row is there and ADD FRIEND is under it.
  CHECK_FALSE(page->typing());
  REQUIRE(page->rows().size() == 17);
  CHECK(page->rows()[5].label == "SAM");
  CHECK(page->rows()[5].slots()[0] == "25.9.8.7");
  CHECK(page->rows()[6].label == "ADD FRIEND");
  CHECK(page->focus() == 6);
  std::string saved = ReadAll(dir / "online.toml");
  CHECK(saved.find("fm4_online_play = true") != std::string::npos);
  CHECK(saved.find("fm4_online_network = \"Hamachi\"") != std::string::npos);
  CHECK(saved.find("fm4_online_friends = \"Sam=25.9.8.7\"") != std::string::npos);

  // As many as you like; the same address twice is refused; back cancels.
  for (int i = 0; i < 12; ++i) {
    REQUIRE(page->SetFocus(page->rows().size() - 11));  // NETWORK FRIENDS' ADD FRIEND (the 10 privacy / race rows follow)
    page->Handle(NavCommand::kAccept);
    page->Update(false);
    page->Handle(NavCommand::kAccept);
    TypeText(*page, "25.0.0." + std::to_string(i + 1));
    page->Handle(NavCommand::kAccept);
    page->Update(false);
  }
  CHECK(page->rows().size() == 29);
  REQUIRE(page->SetFocus(18));
  page->Handle(NavCommand::kAccept);
  page->Update(false);
  page->Handle(NavCommand::kAccept);
  TypeText(*page, "25.9.8.7");
  page->Handle(NavCommand::kAccept);
  CHECK(page->typing());
  page->Handle(NavCommand::kBack);
  page->Update(false);
  CHECK_FALSE(page->typing());
  CHECK(page->rows().size() == 29);

  // X removes a friend.
  REQUIRE(page->SetFocus(5));
  page->Handle(NavCommand::kClear);
  page->Update(false);
  CHECK(page->rows().size() == 28);
  CHECK(ReadAll(dir / "online.toml").find("Sam=") == std::string::npos);
  std::filesystem::remove_all(dir);
}

TEST_CASE("The ONLINE page: HOST shows a code row, JOIN takes a code", "[online]") {
  const auto dir = std::filesystem::temp_directory_path() / "fm4_online_page_code_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  config::HostConfig file(dir / "online.toml");
  REQUIRE(file.Load());
  rex::cvar::SetFlagByName("fm4_online_play", "false");  // tests run in random order: start from off
  rex::cvar::SetFlagByName("fm4_online_who", "friends");
  const std::string good = online::MakeJoinCode("203.0.113.7", 47624, "12345678123456781234");
  std::string pasted = good;
  auto page = ui::CreateOnlinePage(file, [] { return kAdapters; }, [&pasted] { return pasted; });
  page->rows()[0].adjust(1);
  OpenAdvanced(*page);

  page->rows()[1].adjust(1);
  page->Update(false);
  CHECK(page->rows()[1].value() == "HOST");
  REQUIRE(page->rows().size() == 16);  // BACK, CONNECTION, code, WHO CAN JOIN, PUBLIC ADDRESS, privacy (8), races (3)
  CHECK(page->rows()[2].label == "YOUR JOIN CODE");
  CHECK(page->rows()[2].slots()[0] == "SAVE & APPLY FOR A CODE");
  CHECK(page->rows()[3].label == "WHO CAN JOIN");
  CHECK(page->rows()[3].value() == "FRIENDS");  // the default (an on/off value row: a pad's LEFT/RIGHT/A reach it)
  CHECK(page->rows()[4].label == "PUBLIC ADDRESS");
  CHECK(page->rows()[4].slots()[0] == "NOT SET");
  REQUIRE(page->SetFocus(4));
  page->Handle(NavCommand::kAccept);
  REQUIRE(page->typing());
  TypeText(*page, "192.168.1.2");
  page->Handle(NavCommand::kAccept);
  CHECK(page->typing());  // a private address is refused
  CHECK(page->status().warning);
  for (int i = 0; i < 11; ++i) page->text_entry().erase();
  TypeText(*page, "203.0.113.9");
  page->Handle(NavCommand::kAccept);
  CHECK_FALSE(page->typing());
  CHECK(page->rows()[4].slots()[0] == "203.0.113.9");
  CHECK(ReadAll(dir / "online.toml").find("fm4_online_public_address = \"203.0.113.9\"") != std::string::npos);
  page->Handle(NavCommand::kClear);
  CHECK(page->rows()[4].slots()[0] == "NOT SET");

  page->rows()[1].adjust(1);
  page->Update(false);
  CHECK(page->rows()[1].value() == "JOIN");
  REQUIRE(page->rows().size() == 13);  // BACK, CONNECTION, JOIN CODE, privacy (8), races (2)
  CHECK(page->rows()[2].label == "JOIN CODE");
  CHECK(page->rows()[2].slots()[0] == "ENTER CODE");
  page->Handle(NavCommand::kApply);
  CHECK(ReadAll(dir / "online.toml").find("fm4_online_mode = \"join\"") != std::string::npos);

  // A wrong code stays in the field; a good one, pasted, is saved.
  REQUIRE(page->SetFocus(2));
  page->Handle(NavCommand::kAccept);
  REQUIRE(page->typing());
  TypeText(*page, "abc");
  CHECK(page->rows()[2].slots()[0] == "ABC_");
  page->Handle(NavCommand::kAccept);
  CHECK(page->typing());
  CHECK(page->status().warning);
  for (int i = 0; i < 3; ++i) page->text_entry().erase();
  page->text_entry().paste();
  page->Handle(NavCommand::kAccept);
  CHECK_FALSE(page->typing());
  CHECK(page->rows()[2].slots()[0] == good);
  CHECK(ReadAll(dir / "online.toml").find("fm4_online_join_code = \"" + good + "\"") != std::string::npos);

  page->rows()[1].adjust(-1);
  page->rows()[1].adjust(-1);
  page->Update(false);
  CHECK(page->rows()[1].value() == "HOME / VPN");
  CHECK(page->rows().size() == 16);
  std::filesystem::remove_all(dir);
}

TEST_CASE("The ONLINE page: FRIENDS rows, a mistyped friend code is refused", "[online]") {
  const auto dir = std::filesystem::temp_directory_path() / "fm4_online_friends_rows_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  config::HostConfig file(dir / "online.toml");
  REQUIRE(file.Load());
  rex::cvar::SetFlagByName("fm4_online_play", "false");  // tests run in random order: start from off
  rex::cvar::SetFlagByName("fm4_online_who", "friends");
  auto page = ui::CreateOnlinePage(file, [] { return kAdapters; }, [] { return std::string(); });
  const auto& rows = page->rows();
  REQUIRE(rows.size() == 7);
  CHECK(rows[1].label == "MY FRIEND CODE");
  CHECK_FALSE(rows[1].slots()[0].empty());  // TURN ONLINE PLAY ON, STARTING... or the code
  CHECK(rows[2].label == "MY TAG");
  CHECK(rows[3].label == "FRIENDS");
  CHECK(rows[4].label == "ADD FRIEND");
  CHECK(rows[5].label == "PUBLIC BOARD");
  CHECK(rows[6].label == "ADVANCED");
  page->rows()[0].adjust(1);  // ONLINE PLAY on, so the rows take input
  REQUIRE(page->SetFocus(4));
  page->Handle(NavCommand::kAccept);
  REQUIRE(page->typing());
  TypeText(*page, "ABCD-EFGH-JKMX");  // the check characters are wrong
  page->text_entry().submit();
  CHECK(page->status().warning);
  CHECK(page->status().text == "THAT FRIEND CODE ISN'T RIGHT");
}

TEST_CASE("Meeting points: the setting, listings and the race list", "[online]") {
  CHECK(online::ReadMeetingPoints(" meet.example.org:47700, 203.0.113.5:1 ,bad, x:0, a!b:9, [2001:db8::1]:47700") ==
        std::vector<std::string>{"meet.example.org:47700", "203.0.113.5:1", "[2001:db8::1]:47700"});
  CHECK(online::ReadMeetingPoints("a:1,b:2,c:3,d:4,e:5").size() == 4);
  const std::string code = online::MakeJoinCode("203.0.113.7", 47624, "12345678123456781234");
  CHECK(online::MakeListing("Sam Smith|x", 3, 16, code) == "SamSmithx|3|16|" + code);
  CHECK(online::MakeListing("", 1, 16, code).rfind("PLAYER|", 0) == 0);
  const auto races = online::ParseRaces("MP1 RACES\n203.0.113.7:47624 Sam|3|16|" + code +
                                        "\nbad line\n1.2.3.4:5 x|1|16|NOTACODE\n");
  REQUIRE(races.size() == 1);
  CHECK(races[0].host == "203.0.113.7:47624");
  CHECK(races[0].name == "Sam");
  CHECK(races[0].players == 3);
  CHECK(races[0].code == code);
  CHECK(online::ParseRaces("nope").empty());
}

TEST_CASE("The ONLINE page: a pad's RIGHT and A flip the on/off rows", "[online]") {
  const auto dir = std::filesystem::temp_directory_path() / "fm4_online_page_toggle_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  config::HostConfig file(dir / "online.toml");
  REQUIRE(file.Load());
  rex::cvar::SetFlagByName("fm4_online_play", "false");
  rex::cvar::SetFlagByName("fm4_online_public_board", "true");
  auto page = ui::CreateOnlinePage(file, [] { return kAdapters; }, [] { return std::string(); });
  page->rows()[0].adjust(1);  // ONLINE PLAY on
  page->Update(false);
  size_t board = page->rows().size();
  for (size_t i = 0; i < page->rows().size(); ++i)
    if (page->rows()[i].label == "PUBLIC BOARD") board = i;
  REQUIRE(board < page->rows().size());
  CHECK_FALSE(page->rows()[board].slots);  // a value row: key-slot rows never pass LEFT/RIGHT/A to adjust
  REQUIRE(page->SetFocus(board));
  page->Handle(NavCommand::kRight);
  page->Update(false);
  CHECK(page->rows()[board].value() == "OFF");
  CHECK(ReadAll(dir / "online.toml").find("fm4_online_public_board = false") != std::string::npos);
  page->Handle(NavCommand::kAccept);
  page->Update(false);
  CHECK(page->rows()[board].value() == "ON");
  CHECK(ReadAll(dir / "online.toml").find("fm4_online_public_board") == std::string::npos);
  rex::cvar::SetFlagByName("fm4_online_play", "false");
  std::filesystem::remove_all(dir);
}

TEST_CASE("The online backend setting: dht is the default and the only one; an unknown name falls back to it",
          "[online]") {
  using fm4_static_recomp::online::BackendKind;
  using fm4_static_recomp::online::ChosenBackend;
  using fm4_static_recomp::online::ParseBackend;
  CHECK(ParseBackend("") == BackendKind::kDht);
  CHECK(ParseBackend("dht") == BackendKind::kDht);
  CHECK(ParseBackend(" DHT ") == BackendKind::kDht);
  CHECK_FALSE(ParseBackend("relay").has_value());
  CHECK_FALSE(ParseBackend("server").has_value());
  REQUIRE(rex::cvar::SetFlagByName("fm4_online_backend", "relay"));
  CHECK(ChosenBackend() == BackendKind::kDht);
  REQUIRE(rex::cvar::SetFlagByName("fm4_online_backend", "dht"));
  CHECK(ChosenBackend() == BackendKind::kDht);
}
