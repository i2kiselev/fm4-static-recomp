// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ui/online_page.h"

#include "online/board.h"
#include "online/friend_notes.h"
#include "online/presence_service.h"
#include "online/meeting_points.h"
#include "online/key_store.h"

#include <algorithm>
#include <optional>
#include <chrono>
#include <cctype>
#include <string>
#include <string_view>
#include <utility>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/xnet_tunnel.h>

namespace fm4_static_recomp::ui {
namespace {

using hostui::MenuRow;
using hostui::MenuScreen;

constexpr const char* kPlay = "fm4_online_play";
constexpr const char* kMode = "fm4_online_mode";
constexpr const char* kJoinCode = "fm4_online_join_code";
constexpr const char* kNetwork = "fm4_online_network";
constexpr const char* kFriends = "fm4_online_friends";
constexpr size_t kNameMax = 16;
constexpr size_t kAddressMax = 15;
constexpr size_t kCodeMax = 54;
constexpr size_t kPublicMax = 39;
constexpr const char* kPublic = "fm4_online_public_address";
constexpr const char* kTag = "fm4_online_tag";
constexpr size_t kTagMax = 4;

const std::vector<std::string> kModes = {"network", "host", "join"};

std::string LaunchOptionBadge(const char* name) {
  return rex::cvar::GetFlagSource(name) == rex::cvar::Source::kCommandLine
             ? std::string("Set by a launch option for this session.")
             : std::string();
}

std::string Upper(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::toupper(c)); });
  return text;
}

// A code as the game shows it: capitals, in groups of six, O and I/L read as 0 and 1.
std::string NormalisedCode(std::string_view text) {
  std::string letters;
  for (const char raw : text) {
    if (raw == '-' || std::isspace(static_cast<unsigned char>(raw))) continue;
    char c = char(std::toupper(static_cast<unsigned char>(raw)));
    if (c == 'O') c = '0';
    if (c == 'I' || c == 'L') c = '1';
    letters += c;
  }
  std::string code;
  for (size_t i = 0; i < letters.size(); i += 6) {
    if (i) code += '-';
    code += letters.substr(i, 6);
  }
  return code;
}

enum class Adding { kNo, kName, kAddress, kJoinCode, kPublic, kFriendCode, kBackup, kRestore, kMeeting, kTag };

// focus_after for the main page's ADVANCED row, wherever the new rows put it
constexpr size_t kFocusAdvanced = static_cast<size_t>(-1);

struct Draft {
  config::HostConfig& config;
  std::vector<online::NetworkAdapter> adapters;
  std::function<std::string()> clipboard;
  bool saved_play;
  std::string saved_mode;
  std::string saved_network;
  bool play;
  std::string mode;
  std::string network;
  std::string join_code;
  std::vector<online::Friend> friends;
  Adding adding = Adding::kNo;
  std::string name;
  std::string address;
  std::string code_text;
  std::string public_address;
  std::string public_text;
  std::string tag_text;      // MY TAG being typed
  std::string friend_text;   // ADD FRIEND: a friend code or link being typed
  std::string password;      // BACK UP / RESTORE MY KEY: the password being typed (shown as stars)
  size_t dht_add_row = 0;     // where ADD FRIEND is, for the focus
  size_t dht_count = 0;       // friends shown, to rebuild the rows when it changes
  size_t public_count = 0;    // public races shown, likewise
  size_t meeting_row = 0;     // MEETING POINTS, for the focus after adding one
  std::string meeting_text;   // a meeting point being typed
  std::string error;
  std::string notice;
  bool rows_stale = false;
  size_t focus_after = 0;
  bool advanced = false;
  // INVITE pressed while not hosting: HOST applied, the invite sent once the join code is ready
  std::optional<online::Key32> invite_after;
  std::string invite_name;
  std::chrono::steady_clock::time_point invite_since;      // the ADVANCED page is shown (connection modes, network friends, privacy, keys, races)
  size_t advanced_row = 0;    // where ADVANCED is on the main page, for the focus when coming back
  bool leave_warned = false;
  bool applied = false;
  bool save_failed = false;

  Draft(config::HostConfig& config, std::vector<online::NetworkAdapter> adapters,
        std::function<std::string()> clipboard)
      : config(config),
        adapters(std::move(adapters)),
        clipboard(std::move(clipboard)),
        saved_play(rex::cvar::GetFlagByName(kPlay) == "true"),
        saved_mode(config.Get(kMode).value_or("network")),
        saved_network(config.Get(kNetwork).value_or("auto")),
        play(saved_play),
        mode(saved_mode),
        network(saved_network),
        join_code(config.Get(kJoinCode).value_or("")),
        public_address(config.Get(kPublic).value_or("")),
        friends(online::ParseFriends(config.Get(kFriends).value_or(""))) {}

  // On ADVANCED (HOME / VPN), the rows before the network friends: BACK, CONNECTION, NETWORK, the heading, YOUR ADDRESS.
  static constexpr size_t kFirstFriendRow = 5;
  static constexpr size_t kCodeRow = 2;  // HOST and JOIN: the code's row
  size_t AddRow() const { return kFirstFriendRow + friends.size(); }

  bool Pending() const { return play != saved_play || mode != saved_mode || network != saved_network; }

  void Changed() {
    leave_warned = false;
    applied = false;
    save_failed = false;
    error.clear();
    notice.clear();
  }

  std::vector<std::string> Choices() const {
    std::vector<std::string> choices = {"auto"};
    for (const online::NetworkAdapter& adapter : adapters) choices.push_back(adapter.name);
    if (std::find(choices.begin(), choices.end(), network) == choices.end()) choices.push_back(network);
    return choices;
  }

  void SaveAndApply() {
    if (!Pending()) return;
    if (rex::system::tunnel::InSession()) {
      error = "LEAVE THE RACE LOBBY FIRST";
      return;
    }
    if (play) {
      config.Set(kPlay, "true");
    } else {
      config.Remove(kPlay);
    }
    if (mode != "network") {
      config.Set(kMode, config::Quote(mode));
    } else {
      config.Remove(kMode);
    }
    if (network != "auto") {
      config.Set(kNetwork, config::Quote(network));
    } else {
      config.Remove(kNetwork);
    }
    if (!config.Save()) {
      REXLOG_ERROR("Online page: could not write {}", config.path().string());
      save_failed = true;
      return;
    }
    REXLOG_INFO("Online page: ONLINE PLAY {}, CONNECTION {}, NETWORK {}", play ? "on" : "off", mode, network);
    saved_play = play;
    saved_mode = mode;
    saved_network = network;
    leave_warned = false;
    applied = true;
    online::ApplySavedOnlineSettings(config);
  }

  // Friends are kept as they change, and FIND RACE asks them from its next search.
  void SaveFriends() {
    if (friends.empty()) {
      config.Remove(kFriends);
    } else {
      config.Set(kFriends, config::Quote(online::FriendsSetting(friends)));
    }
    if (!config.Save()) {
      REXLOG_ERROR("Online page: could not write {}", config.path().string());
      save_failed = true;
      return;
    }
    if (rex::cvar::GetFlagSource("xnet_peers") != rex::cvar::Source::kCommandLine) {
      rex::cvar::SetFlagByName("xnet_peers", online::FriendAddresses(friends));
    }
  }

  void StartAdding() {
    Changed();
    adding = Adding::kName;
    name.clear();
    address.clear();
    rows_stale = true;
    focus_after = AddRow();
  }

  void StartCode() {
    Changed();
    adding = Adding::kJoinCode;
    code_text = join_code;
  }

  void StartTag() {
    Changed();
    adding = Adding::kTag;
    tag_text = rex::cvar::GetFlagByName(kTag);
  }

  void SetTag(const std::string& value) {
    if (value.empty()) {
      config.Remove(kTag);
    } else {
      config.Set(kTag, config::Quote(value));
    }
    if (!config.Save()) save_failed = true;
    if (rex::cvar::GetFlagSource(kTag) != rex::cvar::Source::kCommandLine) rex::cvar::SetFlagByName(kTag, value);
    notice = value.empty() ? "TAG CLEARED." : "TAG SAVED: FRIENDS SEE IT BESIDE YOUR NAME.";
  }

  void StartPublic() {
    Changed();
    adding = Adding::kPublic;
    public_text = public_address;
  }

  void SetPublic(const std::string& value) {
    public_address = value;
    if (value.empty()) {
      config.Remove(kPublic);
    } else {
      config.Set(kPublic, config::Quote(value));
    }
    if (!config.Save()) save_failed = true;
    if (rex::cvar::GetFlagSource(kPublic) != rex::cvar::Source::kCommandLine) rex::cvar::SetFlagByName(kPublic, value);
  }

  void StartMeeting() {
    Changed();
    adding = Adding::kMeeting;
    meeting_text.clear();
  }

  // MEETING POINTS: "host:port" added to the list (at most 4), saved and used at once.
  void SubmitMeeting() {
    const auto one = online::ReadMeetingPoints(meeting_text);
    if (one.empty()) {
      error = "TYPE ADDRESS:PORT, SUCH AS MEET.EXAMPLE.ORG:47700";
      return;
    }
    auto list = online::ReadMeetingPoints(rex::cvar::GetFlagByName("fm4_online_meeting_points"));
    if (std::find(list.begin(), list.end(), one.front()) == list.end()) list.push_back(one.front());
    if (list.size() > 4) {
      error = "4 MEETING POINTS AT MOST";
      return;
    }
    SetMeetingPoints(list);
    adding = Adding::kNo;
    error.clear();
    notice = "MEETING POINT ADDED.";
    rows_stale = true;
    focus_after = meeting_row;
  }

  void SetMeetingPoints(const std::vector<std::string>& list) {
    std::string value;
    for (const auto& p : list) value += (value.empty() ? "" : ",") + p;
    if (value.empty()) {
      config.Remove("fm4_online_meeting_points");
    } else {
      config.Set("fm4_online_meeting_points", config::Quote(value));
    }
    if (!config.Save()) save_failed = true;
    if (rex::cvar::GetFlagSource("fm4_online_meeting_points") != rex::cvar::Source::kCommandLine)
      rex::cvar::SetFlagByName("fm4_online_meeting_points", value);
  }

  void StartFriendCode() {
    Changed();
    adding = Adding::kFriendCode;
    friend_text.clear();
  }

  // ADD FRIEND: a well-formed code or link goes to the presence thread, which looks it up over the DHT.
  void SubmitFriendCode() {
    const bool link = online::ReadFriendLink(friend_text).has_value();
    if (!link && !online::ReadFriendCode(friend_text)) {
      error = "THAT FRIEND CODE ISN'T RIGHT";
      return;
    }
    if (friend_text == online::MyFriendCode()) {
      error = "THAT'S YOUR OWN CODE";
      return;
    }
    online::RequestAddFriend(friend_text, "");
    adding = Adding::kNo;
    if (!play) {
      play = true;
      Changed();
    }
    error.clear();
    notice = "LOOKING UP " + (link ? std::string("THAT LINK") : friend_text) + "...";
    rows_stale = true;
    focus_after = dht_add_row;
  }

  void StartPassword(Adding which) {
    Changed();
    adding = which;
    WipePassword();
    password.reserve(64);  // typed in place: no stray copies from growing
  }

  void WipePassword() {
    std::fill(password.begin(), password.end(), '\0');
    password.clear();
  }

  void SubmitPassword() {
    if (password.size() < 8) {
      error = "AT LEAST 8 CHARACTERS";
      return;
    }
    const auto dir = config.path().parent_path();
    const auto file = online::DefaultBackupPath();
    if (adding == Adding::kBackup) {
      notice = online::WriteKeyBackup(dir, password, file) ? "KEY SAVED TO DOCUMENTS: FM4 ONLINE KEY BACKUP" : "COULD NOT SAVE THE BACKUP";
    } else if (online::RestoreKeyBackup(dir, password, file)) {
      notice = "KEY RESTORED. RESTART THE GAME TO USE IT.";
    } else {
      error = "WRONG PASSWORD, OR NO BACKUP IN DOCUMENTS";
      return;
    }
    WipePassword();
    adding = Adding::kNo;
    error.clear();
  }

  void StopAdding() {
    WipePassword();
    const bool code = adding == Adding::kJoinCode || adding == Adding::kPublic || adding == Adding::kFriendCode ||
                      adding == Adding::kTag ||
                      adding == Adding::kBackup || adding == Adding::kRestore || adding == Adding::kMeeting;
    adding = Adding::kNo;
    error.clear();
    if (code) return;
    rows_stale = true;
    focus_after = AddRow();
  }

  void RemoveFriend(size_t index) {
    Changed();
    friends.erase(friends.begin() + std::ptrdiff_t(index));
    SaveFriends();
    rows_stale = true;
    focus_after = kFirstFriendRow + index;
  }

  void Type(char32_t c) {
    error.clear();
    if (c < 0x20 || c > 0x7E) return;
    const char ch = char(c);
    if (adding == Adding::kName) {
      if (name.size() < kNameMax && ch != '=' && ch != ',' && ch != '"' && ch != '\\') name += ch;
    } else if (adding == Adding::kAddress) {
      if (address.size() < kAddressMax && (ch == '.' || (ch >= '0' && ch <= '9'))) address += ch;
    } else if (adding == Adding::kJoinCode) {
      if (code_text.size() < kCodeMax && (ch == '-' || std::isalnum(static_cast<unsigned char>(ch)))) {
        code_text += char(std::toupper(static_cast<unsigned char>(ch)));
      }
    } else if (adding == Adding::kBackup || adding == Adding::kRestore) {
      if (password.size() < 64) password += ch;
    } else if (adding == Adding::kFriendCode) {
      if (friend_text.size() < 72 && (ch == '-' || ch == ':' || std::isalnum(static_cast<unsigned char>(ch)))) {
        friend_text += char(std::toupper(static_cast<unsigned char>(ch)));
      }
    } else if (adding == Adding::kMeeting) {
      if (meeting_text.size() < 64 && (std::isalnum(static_cast<unsigned char>(ch)) || ch == '.' || ch == '-' ||
                                       ch == ':' || ch == '[' || ch == ']')) {
        meeting_text += char(std::tolower(static_cast<unsigned char>(ch)));
      }
    } else if (adding == Adding::kTag) {
      if (tag_text.size() < kTagMax && std::isalnum(static_cast<unsigned char>(ch))) {
        tag_text += char(std::toupper(static_cast<unsigned char>(ch)));
      }
    } else if (adding == Adding::kPublic) {
      if (public_text.size() < kPublicMax && (ch == '.' || ch == ':' || std::isxdigit(static_cast<unsigned char>(ch)))) {
        public_text += ch;
      }
    }
  }

  void Erase() {
    error.clear();
    std::string& field = adding == Adding::kName      ? name
                         : adding == Adding::kAddress ? address
                         : adding == Adding::kPublic  ? public_text
                         : adding == Adding::kTag     ? tag_text
                         : adding == Adding::kFriendCode ? friend_text
                         : adding == Adding::kMeeting ? meeting_text
                         : (adding == Adding::kBackup || adding == Adding::kRestore) ? password
                                                      : code_text;
    if (!field.empty()) field.pop_back();
  }

  void Paste() {
    for (const char c : clipboard()) {
      if (c != '\r' && c != '\n' && c != ' ') Type(char32_t(static_cast<unsigned char>(c)));
    }
  }

  void SubmitCode() {
    const auto target = online::ReadJoinCode(code_text);
    if (!target) {
      error = "THAT CODE ISN'T RIGHT";
      return;
    }
    if (rex::system::tunnel::InSession()) {
      error = "LEAVE THE RACE LOBBY FIRST";
      return;
    }
    join_code = NormalisedCode(code_text);
    config.Set(kJoinCode, config::Quote(join_code));
    if (!config.Save()) {
      save_failed = true;
      return;
    }
    adding = Adding::kNo;
    error.clear();
    if (saved_play && saved_mode == "join" && !Pending()) {
      online::ApplySavedOnlineSettings(config);
      notice = "CODE SAVED. CONNECTING...";
    } else {
      notice = "CODE SAVED. PRESS SAVE & APPLY TO JOIN.";
    }
  }

  // Enter: from the name on to the address, and from a good address to a saved friend. True when the address row
  // takes the focus.
  bool Submit() {
    if (adding == Adding::kBackup || adding == Adding::kRestore) {
      SubmitPassword();
      return false;
    }
    if (adding == Adding::kFriendCode) {
      SubmitFriendCode();
      return false;
    }
    if (adding == Adding::kMeeting) {
      SubmitMeeting();
      return false;
    }
    if (adding == Adding::kJoinCode) {
      SubmitCode();
      return false;
    }
    if (adding == Adding::kTag) {
      SetTag(tag_text);
      adding = Adding::kNo;
      error.clear();
      return false;
    }
    if (adding == Adding::kPublic) {
      const std::string parsed = online::ParsePublicAddress(public_text);
      if (!public_text.empty() && parsed.empty()) {
        error = "THAT ISN'T A PUBLIC IP ADDRESS";
        return false;
      }
      SetPublic(parsed);
      adding = Adding::kNo;
      error.clear();
      return false;
    }
    if (adding == Adding::kName) {
      error.clear();
      adding = Adding::kAddress;
      return true;
    }
    const std::string parsed = online::ParseAddress(address);
    if (parsed.empty()) {
      error = "THAT ISN'T AN IP ADDRESS";
      return false;
    }
    if (std::any_of(friends.begin(), friends.end(), [&](const online::Friend& f) { return f.address == parsed; })) {
      error = "THAT FRIEND IS ALREADY ADDED";
      return false;
    }
    const size_t first = name.find_first_not_of(' ');
    std::string shown = first == std::string::npos ? std::string() : name.substr(first);
    while (!shown.empty() && shown.back() == ' ') shown.pop_back();
    if (shown.empty()) shown = "FRIEND " + std::to_string(friends.size() + 1);
    friends.push_back({std::move(shown), parsed});
    SaveFriends();
    adding = Adding::kNo;
    error.clear();
    rows_stale = true;
    focus_after = AddRow();
    return false;
  }
};

MenuRow PlayRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "ONLINE PLAY";
  row.description =
      "Race friends over the internet, share files and auctions, join car clubs.\n"
      "1. Turn this ON (adding a friend does it too) and SAVE & APPLY.\n"
      "2. Give friends MY FRIEND CODE, add theirs with ADD FRIEND.\n"
      "3. If Windows Firewall asks, allow the game.\n"
      "Then: COMMUNITY > RACE ONLINE. Other ways to connect are in ADVANCED.";
  row.value = [draft] { return std::string(draft->play ? "ON" : "OFF"); };
  row.adjust = [draft](int direction) {
    const bool next = direction > 0;
    if (next == draft->play) return;
    draft->play = next;
    draft->Changed();
  };
  row.badge = [] { return LaunchOptionBadge(kPlay); };
  row.unapplied = [draft] { return draft->play != draft->saved_play; };
  return row;
}

MenuRow ConnectionRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "CONNECTION";
  row.description =
      "HOST: you run the game, friends join with your code.\n"
      "JOIN: enter a friend's code.\n"
      "HOME / VPN: everyone on one network, or on the same VPN (Radmin VPN, Hamachi: see the online guide).";
  row.enabled = [draft] { return draft->play; };
  row.value = [draft] {
    return std::string(draft->mode == "host" ? "HOST" : draft->mode == "join" ? "JOIN" : "HOME / VPN");
  };
  row.adjust = [draft](int direction) {
    const auto at = std::find(kModes.begin(), kModes.end(), draft->mode) - kModes.begin();
    const auto next = std::clamp<std::ptrdiff_t>(at + (direction > 0 ? 1 : -1), 0, std::ptrdiff_t(kModes.size()) - 1);
    if (next == at) return;
    draft->mode = kModes[size_t(next)];
    draft->Changed();
    draft->rows_stale = true;
    draft->focus_after = 1;
  };
  row.unapplied = [draft] { return draft->mode != draft->saved_mode; };
  return row;
}

MenuRow NetworkRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "NETWORK";
  row.description =
      "Everyone must be on the same network.\n"
      "On a VPN (Radmin VPN, Hamachi, ZeroTier, Tailscale)? Pick it by its name, not AUTO.";
  row.enabled = [draft] { return draft->play; };
  row.value = [draft] { return draft->network == "auto" ? std::string("AUTO") : Upper(draft->network); };
  row.adjust = [draft](int direction) {
    const std::vector<std::string> choices = draft->Choices();
    const auto at = std::find(choices.begin(), choices.end(), draft->network) - choices.begin();
    const auto next = std::clamp<std::ptrdiff_t>(at + (direction > 0 ? 1 : -1), 0, std::ptrdiff_t(choices.size()) - 1);
    if (next == at) return;
    draft->network = choices[size_t(next)];
    draft->Changed();
  };
  row.note = [draft] {
    if (draft->network == "auto") return std::string();
    const std::string address = online::ResolveNetworkAddress(draft->network, draft->adapters);
    return address.empty() ? std::string("This network is not up now.") : "Your address: " + address;
  };
  row.badge = [] { return LaunchOptionBadge(kNetwork); };
  row.unapplied = [draft] { return draft->network != draft->saved_network; };
  return row;
}

MenuRow HostCodeRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "YOUR JOIN CODE";
  row.description =
      "Send this to friends. It contains your internet address, so only share it with people you trust.\n"
      "Hosting shares your internet address with the players in your race (as on the Xbox 360).";
  row.enabled = [draft] { return draft->play; };
  row.slots = [draft] {
    const std::string code = draft->Pending() ? std::string() : online::CurrentHostInfo().code;
    if (!code.empty()) return std::vector<std::string>{code};
    return std::vector<std::string>{draft->Pending() ? "SAVE & APPLY FOR A CODE" : "STARTING..."};
  };
  row.pick = [draft](size_t) {
    const std::string code = draft->Pending() ? std::string() : online::CurrentHostInfo().code;
    if (code.empty()) return;
    draft->Changed();
    draft->notice = online::CopyToClipboard(code) ? "CODE COPIED." : "COULD NOT COPY THE CODE.";
  };
  row.note = [draft] {
    if (rex::system::tunnel::Flooded()) {
      return std::string("Your connection is being flooded: leave the race. Restarting your router usually gets a "
                         "new address.");
    }
    return draft->Pending() ? std::string() : online::CurrentHostInfo().note;
  };
  return row;
}

MenuRow WhoRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "WHO CAN JOIN";
  row.description =
      "FRIENDS: only players in your FRIENDS list, checked by their key, even if your code gets out.\n"
      "ANYONE WITH THE CODE: whoever you give the code to. Hosting shares your internet address with your race.";
  row.enabled = [draft] { return draft->play; };
  row.value = [] {
    return std::string(rex::cvar::GetFlagByName("fm4_online_who") == "anyone" ? "ANYONE WITH THE CODE"
                                                                                       : "FRIENDS");
  };
  row.adjust = [draft](int) {
    const bool anyone = rex::cvar::GetFlagByName("fm4_online_who") == "anyone";
    const std::string next = anyone ? "friends" : "anyone";
    if (rex::cvar::GetFlagSource("fm4_online_who") != rex::cvar::Source::kCommandLine) {
      rex::cvar::SetFlagByName("fm4_online_who", next);
    }
    if (next == "anyone") {
      draft->config.Set("fm4_online_who", "\"anyone\"");
    } else {
      draft->config.Remove("fm4_online_who");
    }
    if (!draft->config.Save()) draft->save_failed = true;
    draft->Changed();
    draft->notice = next == "anyone" ? "ANYONE WITH YOUR CODE CAN JOIN." : "ONLY YOUR FRIENDS CAN JOIN.";
  };
  return row;
}

MenuRow PublicAddressRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "PUBLIC ADDRESS";
  row.description =
      "Optional. If your router has no UPnP: forward UDP 47624 to this PC, search \"what's my IP\", and paste it here.";
  row.enabled = [draft] { return draft->play; };
  row.slots = [draft] {
    if (draft->adding == Adding::kPublic) return std::vector<std::string>{draft->public_text + "_"};
    return std::vector<std::string>{draft->public_address.empty() ? std::string("NOT SET") : draft->public_address};
  };
  row.pick = [draft](size_t) { draft->StartPublic(); };
  row.clear_label = [draft](size_t) { return draft->public_address.empty() ? std::string() : std::string("CLEAR"); };
  row.clear = [draft](size_t) {
    draft->Changed();
    draft->SetPublic({});
  };
  return row;
}

MenuRow JoinCodeRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "JOIN CODE";
  row.description = "Press A, type or paste the host's code, then press Enter.";
  row.enabled = [draft] { return draft->play; };
  row.slots = [draft] {
    if (draft->adding == Adding::kJoinCode) return std::vector<std::string>{draft->code_text + "_"};
    return std::vector<std::string>{draft->join_code.empty() ? std::string("ENTER CODE") : draft->join_code};
  };
  row.pick = [draft](size_t) { draft->StartCode(); };
  row.note = [draft] {
    if (draft->Pending() || draft->join_code.empty() || draft->adding == Adding::kJoinCode) return std::string();
    switch (rex::system::tunnel::Status()) {
      case rex::system::tunnel::Link::kConnected:
        return std::string("Connected. Find the race in RACE ONLINE.");
      case rex::system::tunnel::Link::kConnecting:
        return std::string("Looking for the host. Is their game open?");
      case rex::system::tunnel::Link::kFailed:
        return std::string("Could not open the network connection.");
      default:
        return std::string();
    }
  };
  return row;
}

MenuRow YourAddressRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "YOUR ADDRESS";
  row.description = "Send this to friends if they can't see your race.";
  row.enabled = [draft] { return draft->play; };
  row.slots = [draft] {
    std::string address = online::ResolveNetworkAddress(draft->network, draft->adapters);
    if (address.empty() && draft->network == "auto" && !draft->adapters.empty()) {
      address = draft->adapters.front().address;
    }
    return std::vector<std::string>{address.empty() ? std::string("NOT CONNECTED") : address};
  };
  return row;
}

MenuRow FriendRow(const std::shared_ptr<Draft>& draft, size_t index) {
  MenuRow row;
  row.label = Upper(draft->friends[index].name);
  row.description =
      "FIND RACE checks this address too.\n"
      "Not working? Their IP may have changed. X removes them.";
  row.enabled = [draft] { return draft->play; };
  row.slots = [draft, index] {
    return std::vector<std::string>{index < draft->friends.size() ? draft->friends[index].address : std::string()};
  };
  row.clear_label = [](size_t) { return std::string("REMOVE"); };
  row.clear = [draft, index](size_t) { draft->RemoveFriend(index); };
  return row;
}

MenuRow AddRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "ADD FRIEND";
  row.description =
      "Only needed if a friend's race isn't in FIND RACE.\n"
      "Add the host's VPN address (Radmin VPN: under their name; Hamachi: at the top of their window).";
  row.enabled = [draft] { return draft->play; };
  row.slots = [] { return std::vector<std::string>{"+ ADD"}; };
  row.pick = [draft](size_t) { draft->StartAdding(); };
  return row;
}

MenuRow FieldRow(const std::shared_ptr<Draft>& draft, bool is_name) {
  MenuRow row;
  row.label = is_name ? "NAME" : "IP ADDRESS";
  row.description = is_name ? "What to call this friend here. Press Enter for the address."
                            : "Their IPv4 address, such as 25.1.2.3. Ctrl+V pastes it. Press Enter to save.";
  row.enabled = [draft, is_name] { return draft->adding == (is_name ? Adding::kName : Adding::kAddress); };
  row.slots = [draft, is_name] {
    const bool here = draft->adding == (is_name ? Adding::kName : Adding::kAddress);
    return std::vector<std::string>{(is_name ? draft->name : draft->address) + (here ? "_" : "")};
  };
  return row;
}

// --- FRIENDS with no server (presence notes on the BitTorrent DHT) -----------------------------
MenuRow MyTagRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "MY TAG";
  row.description =
      "Up to 4 letters or digits, shown beside your name on your friends' leaderboards and Rivals.\n"
      "Names can't be unique without a server: your tag tells you apart from a friend with the same name.";
  row.slots = [draft] {
    if (draft->adding == Adding::kTag) return std::vector<std::string>{draft->tag_text + "_"};
    const std::string tag = rex::cvar::GetFlagByName(kTag);
    return std::vector<std::string>{tag.empty() ? std::string("NONE") : tag};
  };
  row.pick = [draft](size_t) { draft->StartTag(); };
  row.clear_label = [](size_t) {
    return rex::cvar::GetFlagByName(kTag).empty() ? std::string() : std::string("CLEAR");
  };
  row.clear = [draft](size_t) {
    draft->Changed();
    draft->SetTag({});
  };
  return row;
}

MenuRow MyCodeRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "MY FRIEND CODE";
  row.description =
      "Give this to friends so they can add you. It never changes and holds no address.\n"
      "Press A to copy it.";
  row.enabled = [draft] { return draft->play; };
  row.slots = [draft] {
    const std::string code = online::MyFriendCode();
    if (!draft->saved_play) return std::vector<std::string>{"TURN ONLINE PLAY ON"};
    return std::vector<std::string>{code.empty() ? std::string("STARTING...") : code};
  };
  row.pick = [draft](size_t) {
    const std::string code = online::MyFriendCode();
    if (code.empty()) return;
    draft->Changed();
    draft->notice = online::CopyToClipboard(code) ? "FRIEND CODE COPIED." : "COULD NOT COPY THE CODE.";
    // friends can now add me by this code: its lookup note goes up (this session)
    rex::cvar::SetFlagByName("fm4_online_share_code", "true");
  };
  return row;
}

MenuRow ConnectionCheckRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "YOUR CONNECTION";
  row.description =
      "GOOD: your router keeps one address for the game, so friends can reach you.\n"
      "STRICT: your router changes it for each player: if friends can't join you, let one of them host.";
  row.enabled = [draft] { return draft->play; };
  row.slots = [draft] {
    if (!draft->saved_play) return std::vector<std::string>{"TURN ONLINE PLAY ON"};
    const auto c = online::CurrentConnectionCheck();
    std::string text = !c.done ? "CHECKING..." : !c.reached ? "NO INTERNET ANSWER" : !c.compared ? "ONLINE"
                     : c.stable ? "GOOD" : "STRICT";
    if (c.done && c.ipv6) text += " + IPV6";
    return std::vector<std::string>{text};
  };
  return row;
}

MenuRow DhtFriendRow(const std::shared_ptr<Draft>& draft, size_t index) {
  MenuRow row;
  const auto friends = online::FriendStates();
  row.label = index < friends.size() ? Upper(friends[index].name) : std::string();
  row.description =
      "HOSTING: A joins their race. ONLINE: A invites them (you host the race). X removes this friend.\n"
      "TRUSTED: with HIDE MY ADDRESS on, only trusted friends get your internet address.";
  row.enabled = [draft] { return draft->play; };
  row.slots = [index] {
    const auto now = online::FriendStates();
    if (index >= now.size()) return std::vector<std::string>{""};
    const std::string& st = now[index].status;
    const std::string trust = now[index].trusted ? "TRUSTED" : "NOT TRUSTED";
    if (st == "hosting") return std::vector<std::string>{"HOSTING  > JOIN", trust};
    return std::vector<std::string>{st == "online" ? "ONLINE  > INVITE" : "OFFLINE", trust};
  };
  row.pick = [draft, index](size_t slot) {
    const auto now = online::FriendStates();
    if (index >= now.size()) return;
    if (slot == 1) {
      // TRUSTED <-> NOT TRUSTED
      const bool trusted = !now[index].trusted;
      online::SetTrusted(now[index].public_key, trusted);
      draft->Changed();
      draft->notice = Upper(now[index].name) + (trusted ? " IS TRUSTED: GETS YOUR ADDRESS." : " IS NOT TRUSTED.");
      return;
    }
    if (now[index].status != "hosting" || now[index].join_code.empty()) {
      // invite them to my race; not hosting yet: HOST is applied first, the invite goes once the code is ready
      draft->Changed();
      if (now[index].status != "online") {
        draft->notice = Upper(now[index].name) + " IS OFFLINE.";
        return;
      }
      if (!online::CurrentHostInfo().code.empty()) {
        online::RequestInvite(now[index].public_key);
        draft->notice = "INVITED " + Upper(now[index].name) + ".";
        return;
      }
      if (!draft->play) draft->play = true;
      draft->mode = "host";
      draft->SaveAndApply();
      if (!draft->error.empty() || draft->save_failed) return;
      draft->invite_after = now[index].public_key;
      draft->invite_name = Upper(now[index].name);
      draft->invite_since = std::chrono::steady_clock::now();
      draft->notice = "HOSTING A RACE, THEN INVITING " + draft->invite_name + "...";
      return;
    }
    // join their race: JOIN with the code from their note, applied now
    draft->Changed();
    draft->code_text = now[index].join_code;
    draft->mode = "join";
    draft->SubmitCode();
    draft->SaveAndApply();
    draft->notice = "JOINING " + Upper(now[index].name) + "...";
    draft->rows_stale = true;
    draft->focus_after = 1;
  };
  row.clear_label = [](size_t) { return std::string("REMOVE"); };
  row.clear = [draft, index](size_t) {
    const auto now = online::FriendStates();
    if (index >= now.size()) return;
    draft->Changed();
    online::RequestRemoveFriend(now[index].public_key);
    // a new race key from the next race I host: the removed friend held the old one (and may have seen other
    // friends' signed joins with it)
    draft->config.Remove("fm4_online_host_key");
    if (!draft->config.Save()) draft->save_failed = true;
    draft->notice = "REMOVED " + Upper(now[index].name) + ". YOUR NEXT RACE GETS A NEW JOIN CODE.";
  };
  return row;
}

MenuRow AddFriendCodeRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "ADD FRIEND";
  row.description = "Press A, type or paste your friend's code (or fm4friend: link), then press Enter.";
  row.enabled = [draft] { return draft->play; };
  row.slots = [draft] {
    if (draft->adding == Adding::kFriendCode) return std::vector<std::string>{draft->friend_text + "_"};
    return std::vector<std::string>{"+ ADD"};
  };
  row.pick = [draft](size_t) { draft->StartFriendCode(); };
  return row;
}

MenuRow InstantInvitesRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "INSTANT INVITES";
  row.description =
      "ON: invites arrive at once; your friends' games learn your internet address while you're online.\n"
      "OFF: invites take about 15 seconds; friends only see your address when you host a race.";
  row.enabled = [draft] { return draft->play; };
  row.value = [] {
    return std::string(rex::cvar::GetFlagByName("fm4_online_instant_invites") == "false" ? "OFF" : "ON");
  };
  row.adjust = [draft](int) {
    const bool on = rex::cvar::GetFlagByName("fm4_online_instant_invites") != "false";
    if (rex::cvar::GetFlagSource("fm4_online_instant_invites") != rex::cvar::Source::kCommandLine) {
      rex::cvar::SetFlagByName("fm4_online_instant_invites", on ? "false" : "true");
    }
    if (on) {
      draft->config.Set("fm4_online_instant_invites", "false");
    } else {
      draft->config.Remove("fm4_online_instant_invites");
    }
    if (!draft->config.Save()) draft->save_failed = true;
    draft->Changed();
    draft->notice = on ? "INSTANT INVITES OFF." : "INSTANT INVITES ON.";
  };
  return row;
}

MenuRow PublicBoardRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "PUBLIC BOARD";
  row.description =
      "ON: your best laps, shared files, auctions and bids go on a public board every player reads; theirs show"
      " in your game. While HIDE MY ADDRESS is on, you only read it.\n"
      "OFF: only your friends see your laps.";
  row.enabled = [draft] { return draft->play; };
  row.value = [] {
    return std::string(rex::cvar::GetFlagByName("fm4_online_public_board") == "false" ? "OFF" : "ON");
  };
  row.adjust = [draft](int) {
    const bool on = rex::cvar::GetFlagByName("fm4_online_public_board") != "false";
    if (rex::cvar::GetFlagSource("fm4_online_public_board") != rex::cvar::Source::kCommandLine) {
      rex::cvar::SetFlagByName("fm4_online_public_board", on ? "false" : "true");
    }
    if (on) {
      draft->config.Set("fm4_online_public_board", "false");
    } else {
      draft->config.Remove("fm4_online_public_board");
    }
    if (!draft->config.Save()) draft->save_failed = true;
    draft->Changed();
    draft->notice = on ? "PUBLIC BOARD OFF: ONLY FRIENDS SEE YOUR LAPS." : "PUBLIC BOARD ON.";
  };
  return row;
}

MenuRow HiddenPlayersRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "HIDDEN PLAYERS";
  row.description =
      "Players you hid from the public board (a leaderboard's player menu: VIEW GAMER CARD). Their laps and ghosts "
      "stay out of your game.\n"
      "Press A to show them all again.";
  row.enabled = [draft] { return draft->play; };
  row.value = [] {
    const size_t n = online::board::HiddenCount();
    return n == 0 ? std::string("NONE") : std::to_string(n) + (n == 1 ? " PLAYER" : " PLAYERS");
  };
  row.adjust = [draft](int) {
    if (online::board::HiddenCount() == 0) return;
    online::board::ShowAllHidden();
    draft->Changed();
    draft->notice = "HIDDEN PLAYERS SHOWN AGAIN: THEIR LAPS COME BACK WITH THE BOARD'S NEXT READ.";
  };
  return row;
}

MenuRow HelpFriendsRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "HELP FRIENDS CONNECT";
  row.description =
      "ON: in a race, your game can carry a player who can't reach the host (a little of your upload).\n"
      "Everyone in that race then sees your internet address, as they see the host's. OFF: never.";
  row.enabled = [draft] { return draft->play; };
  row.value = [] {
    return std::string(rex::cvar::GetFlagByName("xnet_help_relay") == "false" ? "OFF" : "ON");
  };
  row.adjust = [draft](int) {
    const bool on = rex::cvar::GetFlagByName("xnet_help_relay") != "false";
    if (rex::cvar::GetFlagSource("xnet_help_relay") != rex::cvar::Source::kCommandLine) {
      rex::cvar::SetFlagByName("xnet_help_relay", on ? "false" : "true");
    }
    if (on) {
      draft->config.Set("xnet_help_relay", "false");
    } else {
      draft->config.Remove("xnet_help_relay");
    }
    if (!draft->config.Save()) draft->save_failed = true;
    draft->Changed();
    draft->notice = on ? "YOUR GAME WON'T CARRY OTHER PLAYERS." : "YOUR GAME CAN HELP FRIENDS CONNECT.";
  };
  return row;
}

MenuRow HideAddressRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "HIDE MY ADDRESS";
  row.description =
      "ON: only friends you mark TRUSTED get your internet address. Other friends join your race through a "
      "trusted friend in it (with HELP FRIENDS CONNECT on), once one is there; their invites take a little longer.\n"
      "OFF: friends in your race can see your address.";
  row.enabled = [draft] { return draft->play; };
  row.value = [] {
    return std::string(rex::cvar::GetFlagByName("fm4_online_hide_address") == "true" ? "ON" : "OFF");
  };
  row.adjust = [draft](int) {
    const bool on = rex::cvar::GetFlagByName("fm4_online_hide_address") == "true";
    if (rex::cvar::GetFlagSource("fm4_online_hide_address") != rex::cvar::Source::kCommandLine) {
      rex::cvar::SetFlagByName("fm4_online_hide_address", on ? "false" : "true");
    }
    if (on) {
      draft->config.Remove("fm4_online_hide_address");
    } else {
      draft->config.Set("fm4_online_hide_address", "true");
    }
    if (!draft->config.Save()) draft->save_failed = true;
    draft->Changed();
    draft->notice = on ? "FRIENDS IN YOUR RACE SEE YOUR ADDRESS." : "ONLY TRUSTED FRIENDS GET YOUR ADDRESS.";
  };
  return row;
}

MenuRow KeyBackupRow(const std::shared_ptr<Draft>& draft, bool restore) {
  MenuRow row;
  row.label = restore ? "RESTORE MY KEY" : "BACK UP MY KEY";
  row.description = restore
      ? "On a new PC: put your backup file in Documents, press A and type its password. Then restart the game."
      : "Your friend code lives on this PC only. Press A, type a password (8+ characters): a backup goes to Documents.";
  row.enabled = [draft] { return draft->play; };
  row.slots = [draft, restore] {
    const Adding mine = restore ? Adding::kRestore : Adding::kBackup;
    if (draft->adding == mine) return std::vector<std::string>{std::string(draft->password.size(), '*') + "_"};
    return std::vector<std::string>{restore ? "RESTORE" : "SAVE BACKUP"};
  };
  row.pick = [draft, restore](size_t) { draft->StartPassword(restore ? Adding::kRestore : Adding::kBackup); };
  return row;
}

MenuRow MeetingPointsRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "MEETING POINTS";
  row.description =
      "Optional. Helpers anyone can run (meetpoint) that list public races and help strict routers connect; they "
      "never carry the race. Press A to add one (address:port), X removes them all.\n"
      "A meeting point sees your internet address when you look for races or list yours.";
  row.enabled = [draft] { return draft->play; };
  row.slots = [draft] {
    if (draft->adding == Adding::kMeeting) return std::vector<std::string>{draft->meeting_text + "_"};
    const size_t n = online::ReadMeetingPoints(rex::cvar::GetFlagByName("fm4_online_meeting_points")).size();
    return std::vector<std::string>{n == 0 ? std::string("NONE  + ADD") : std::to_string(n) + " ADDED  + ADD"};
  };
  row.pick = [draft](size_t) { draft->StartMeeting(); };
  row.clear_label = [](size_t) { return std::string("REMOVE ALL"); };
  row.clear = [draft](size_t) {
    draft->Changed();
    draft->SetMeetingPoints({});
    draft->notice = "MEETING POINTS REMOVED.";
  };
  return row;
}

MenuRow PublicRaceRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "PUBLIC RACE";
  row.description =
      "ON: your race (and its join code) is listed on your meeting points, so anyone can find and join it.\n"
      "Needs WHO CAN JOIN set to ANYONE WITH THE CODE, and HIDE MY ADDRESS off. Everyone who joins sees your address.";
  row.enabled = [draft] { return draft->play; };
  row.value = [] {
    return std::string(rex::cvar::GetFlagByName("fm4_online_public_race") == "true" ? "ON" : "OFF");
  };
  row.adjust = [draft](int) {
    const bool on = rex::cvar::GetFlagByName("fm4_online_public_race") == "true";
    if (!on && rex::cvar::GetFlagByName("fm4_online_who") != "anyone") {
      draft->notice = "SET WHO CAN JOIN TO ANYONE WITH THE CODE FIRST.";
      return;
    }
    if (!on && rex::cvar::GetFlagByName("fm4_online_hide_address") == "true") {
      draft->notice = "TURN HIDE MY ADDRESS OFF FIRST.";
      return;
    }
    if (rex::cvar::GetFlagSource("fm4_online_public_race") != rex::cvar::Source::kCommandLine) {
      rex::cvar::SetFlagByName("fm4_online_public_race", on ? "false" : "true");
    }
    if (on) {
      draft->config.Remove("fm4_online_public_race");
    } else {
      draft->config.Set("fm4_online_public_race", "true");
    }
    if (!draft->config.Save()) draft->save_failed = true;
    draft->Changed();
    draft->notice = on ? "YOUR RACE IS NO LONGER LISTED." : "YOUR RACE IS LISTED ON YOUR MEETING POINTS.";
  };
  return row;
}

MenuRow PublicRaceEntryRow(const std::shared_ptr<Draft>& draft, size_t index) {
  MenuRow row;
  const auto races = online::PublicRaces();
  row.label = index < races.size() ? Upper(races[index].name) : std::string();
  row.description = "A public race from your meeting points. A joins it.";
  row.enabled = [draft] { return draft->play && draft->mode != "host"; };
  row.slots = [index] {
    const auto now = online::PublicRaces();
    if (index >= now.size()) return std::vector<std::string>{""};
    return std::vector<std::string>{std::to_string(now[index].players) + "/" + std::to_string(now[index].max_players) +
                                    "  > JOIN"};
  };
  row.pick = [draft, index](size_t) {
    const auto now = online::PublicRaces();
    if (index >= now.size()) return;
    draft->Changed();
    draft->code_text = now[index].code;
    draft->mode = "join";
    draft->SubmitCode();
    draft->SaveAndApply();
    draft->notice = "JOINING " + Upper(now[index].name) + "...";
    draft->rows_stale = true;
    draft->focus_after = 1;
  };
  return row;
}

MenuRow AdvancedRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "ADVANCED";
  row.description =
      "Other ways to connect (host and join codes, home network, VPN), network friends, your connection check, "
      "privacy, hidden players, key backup and public races.";
  row.divider_above = true;
  row.slots = [] { return std::vector<std::string>{"OPEN"}; };
  row.pick = [draft](size_t) {
    draft->advanced = true;
    draft->rows_stale = true;
    draft->focus_after = 1;
  };
  return row;
}

MenuRow BackRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "ADVANCED";
  row.description = "Back to the main ONLINE options (B does the same).";
  row.slots = [] { return std::vector<std::string>{"BACK"}; };
  row.pick = [draft](size_t) {
    draft->advanced = false;
    draft->rows_stale = true;
    draft->focus_after = kFocusAdvanced;
  };
  return row;
}

void AddPublicRows(const std::shared_ptr<Draft>& draft, std::vector<MenuRow>& rows) {
  MenuRow heading;
  heading.label = "PUBLIC RACES";
  heading.heading = true;
  heading.divider_above = true;
  rows.push_back(std::move(heading));
  draft->meeting_row = rows.size();
  rows.push_back(MeetingPointsRow(draft));
  if (draft->mode == "host") rows.push_back(PublicRaceRow(draft));
  const size_t count = online::PublicRaces().size();
  draft->public_count = count;
  for (size_t i = 0; i < count; ++i) rows.push_back(PublicRaceEntryRow(draft, i));
}

// The main page: ONLINE PLAY, MY FRIEND CODE, MY TAG, the friends, ADD FRIEND, PUBLIC BOARD, ADVANCED.
std::vector<MenuRow> BuildMainRows(const std::shared_ptr<Draft>& draft) {
  std::vector<MenuRow> rows;
  rows.push_back(PlayRow(draft));
  rows.push_back(MyCodeRow(draft));
  rows.push_back(MyTagRow(draft));
  MenuRow heading;
  heading.label = "FRIENDS";
  heading.heading = true;
  heading.divider_above = true;
  rows.push_back(std::move(heading));
  const size_t count = online::FriendStates().size();
  draft->dht_count = count;
  for (size_t i = 0; i < count; ++i) rows.push_back(DhtFriendRow(draft, i));
  draft->dht_add_row = rows.size();
  rows.push_back(AddFriendCodeRow(draft));
  rows.push_back(PublicBoardRow(draft));
  draft->advanced_row = rows.size();
  rows.push_back(AdvancedRow(draft));
  return rows;
}

// ADVANCED's online rows, after its connection rows.
void AddAdvancedOnlineRows(const std::shared_ptr<Draft>& draft, std::vector<MenuRow>& rows) {
  MenuRow heading;
  heading.label = "CONNECTION AND PRIVACY";
  heading.heading = true;
  heading.divider_above = true;
  rows.push_back(std::move(heading));
  draft->dht_count = online::FriendStates().size();
  rows.push_back(ConnectionCheckRow(draft));
  rows.push_back(InstantInvitesRow(draft));
  rows.push_back(HelpFriendsRow(draft));
  rows.push_back(HideAddressRow(draft));
  rows.push_back(HiddenPlayersRow(draft));
  rows.push_back(KeyBackupRow(draft, false));
  rows.push_back(KeyBackupRow(draft, true));
}

std::vector<MenuRow> BuildRows(const std::shared_ptr<Draft>& draft) {
  if (!draft->advanced) return BuildMainRows(draft);
  std::vector<MenuRow> rows;
  rows.push_back(BackRow(draft));
  rows.push_back(ConnectionRow(draft));
  if (draft->mode == "host") {
    rows.push_back(HostCodeRow(draft));
    rows.push_back(WhoRow(draft));
    rows.push_back(PublicAddressRow(draft));
    AddAdvancedOnlineRows(draft, rows);
    AddPublicRows(draft, rows);
    return rows;
  }
  if (draft->mode == "join") {
    rows.push_back(JoinCodeRow(draft));
    AddAdvancedOnlineRows(draft, rows);
    AddPublicRows(draft, rows);
    return rows;
  }
  rows.push_back(NetworkRow(draft));
  MenuRow heading;
  heading.label = "NETWORK FRIENDS";
  heading.heading = true;
  heading.divider_above = true;
  rows.push_back(std::move(heading));
  rows.push_back(YourAddressRow(draft));
  for (size_t index = 0; index < draft->friends.size(); ++index) rows.push_back(FriendRow(draft, index));
  if (draft->adding == Adding::kNo) {
    rows.push_back(AddRow(draft));
  } else {
    rows.push_back(FieldRow(draft, true));
    rows.push_back(FieldRow(draft, false));
  }
  AddAdvancedOnlineRows(draft, rows);
  AddPublicRows(draft, rows);
  return rows;
}

}  // namespace

std::unique_ptr<MenuScreen> CreateOnlinePage(config::HostConfig& config,
                                             std::function<std::vector<online::NetworkAdapter>()> adapters,
                                             std::function<std::string()> clipboard) {
  auto draft = std::make_shared<Draft>(config, adapters(), std::move(clipboard));
  auto screen = std::make_unique<MenuScreen>("ONLINE", BuildRows(draft));
  MenuScreen* const page = screen.get();
  screen->set_apply([draft] { draft->SaveAndApply(); });
  screen->set_leave([draft] {
    if (draft->advanced && draft->adding == Adding::kNo) {
      draft->advanced = false;
      draft->rows_stale = true;
      draft->focus_after = kFocusAdvanced;
      return false;
    }
    if (!draft->Pending() || draft->leave_warned) return true;
    draft->leave_warned = true;
    return false;
  });
  screen->set_text_entry(hostui::MenuTextEntry{
      .active = [draft] { return draft->adding != Adding::kNo; },
      .type = [draft](char32_t c) { draft->Type(c); },
      .erase = [draft] { draft->Erase(); },
      .paste = [draft] { draft->Paste(); },
      .submit = [draft, page] {
        if (draft->Submit()) page->SetFocus(draft->AddRow() + 1);
      },
      .cancel = [draft] { draft->StopAdding(); }});
  // A row's own callback may ask for new rows, so they are swapped between frames.
  screen->set_update([draft, page](bool closing) {
    if (closing && draft->adding != Adding::kNo) draft->StopAdding();
    // an invite waiting for my join code (INVITE pressed while not hosting)
    if (draft->invite_after) {
      if (!online::CurrentHostInfo().code.empty()) {
        online::RequestInvite(*draft->invite_after);
        draft->notice = "INVITED " + draft->invite_name + ".";
        draft->invite_after.reset();
      } else if (std::chrono::steady_clock::now() - draft->invite_since > std::chrono::seconds(20)) {
        draft->error = "COULD NOT START HOSTING: TRY AGAIN";
        draft->invite_after.reset();
      }
    }
    // friends come and go on the presence thread: new rows when their number changes
    // (the focus stays on its row: moved down or up with it when friend rows come or go above it)
    if (const size_t now = online::FriendStates().size(); draft->adding == Adding::kNo && now != draft->dht_count) {
      size_t focus = page->focus();
      if (!draft->advanced && focus >= draft->dht_add_row) focus = focus + now - draft->dht_count;
      draft->rows_stale = true;
      draft->focus_after = focus;
    }
    // public races too
    if (draft->adding == Adding::kNo && draft->advanced && online::PublicRaces().size() != draft->public_count) {
      draft->rows_stale = true;
      draft->focus_after = page->focus();
    }
    if (!draft->rows_stale) return;
    draft->rows_stale = false;
    page->set_rows(BuildRows(draft));
    page->SetFocus(draft->focus_after == kFocusAdvanced ? draft->advanced_row : draft->focus_after);
  });
  screen->set_status([draft] {
    if (draft->save_failed) return hostui::MenuStatus{.text = "COULD NOT SAVE ONLINE.TOML", .warning = true};
    if (!draft->error.empty()) return hostui::MenuStatus{.text = draft->error, .warning = true};
    if (draft->adding == Adding::kName) return hostui::MenuStatus{.text = "TYPE YOUR FRIEND'S NAME"};
    if (draft->adding == Adding::kAddress) return hostui::MenuStatus{.text = "TYPE OR PASTE THEIR IP ADDRESS"};
    if (draft->adding == Adding::kJoinCode) return hostui::MenuStatus{.text = "TYPE OR PASTE THE JOIN CODE"};
    if (draft->adding == Adding::kPublic) return hostui::MenuStatus{.text = "TYPE OR PASTE YOUR PUBLIC IP"};
    if (draft->adding == Adding::kTag) return hostui::MenuStatus{.text = "TYPE YOUR TAG: UP TO 4 LETTERS OR DIGITS"};
    if (draft->adding == Adding::kFriendCode) return hostui::MenuStatus{.text = "TYPE OR PASTE YOUR FRIEND'S CODE"};
    if (draft->adding == Adding::kMeeting) return hostui::MenuStatus{.text = "TYPE A MEETING POINT: ADDRESS:PORT"};
    if (draft->adding == Adding::kBackup) return hostui::MenuStatus{.text = "TYPE A PASSWORD FOR THE BACKUP, THEN ENTER"};
    if (draft->adding == Adding::kRestore) return hostui::MenuStatus{.text = "TYPE THE BACKUP'S PASSWORD, THEN ENTER"};
    if (draft->Pending()) return hostui::MenuStatus{.text = "UNSAVED CHANGES", .warning = draft->leave_warned};
    if (!draft->notice.empty()) return hostui::MenuStatus{.text = draft->notice};
    if (draft->applied) return hostui::MenuStatus{.text = "APPLIED."};
    return hostui::MenuStatus{};
  });
  return screen;
}

}  // namespace fm4_static_recomp::ui
