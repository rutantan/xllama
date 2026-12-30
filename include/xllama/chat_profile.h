// Copyright (c) 2024 Gianluca Mazza
// SPDX-License-Identifier: MIT
//
// Chat profiles: named system prompts the pad user picks from
// (LocalState\profiles.json). WinRT-free and host-tested; MainPage only binds
// them to the UI.
//
// The Default profile is not stored here. It has the empty id and its prompt is
// settings.json "system_prompt", so an install without profiles.json behaves
// as it did before profiles existed. A saved chat records its profile's id
// (chat-history.h), not a copy of the prompt: an edited profile applies to its
// older chats too, and a chat whose profile was deleted falls back to Default.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace xllama {

inline constexpr const char kProfilesFileName[] = "profiles.json";
// Copy of a profiles.json that could not be read in full, kept before the next
// save replaces it: the prompts in it are the user's own text.
inline constexpr const char kProfilesBackupFileName[] = "profiles.bad.json";
inline constexpr const char kDefaultProfileName[] = "Default";
// UTF-16 units, the unit of TextBox.MaxLength. A name of this length is at most
// three times as many UTF-8 bytes, the limit profile_name_error applies.
inline constexpr std::size_t kProfileNameMaxLength = 40;

struct ChatProfile {
    std::string id;
    std::string name;
    std::string system_prompt;
};

struct ChatProfiles {
    std::string selected; // the profile a launch starts with; empty = Default
    std::vector<ChatProfile> items;

    // nullptr for Default (the empty id) and for an id that is not here.
    const ChatProfile* find(std::string_view id) const;
    // Replaces the profile with the same id, else appends it.
    void put(ChatProfile profile);
    // Removes the profile; a removed selection goes back to Default.
    bool erase(std::string_view id);
};

struct ChatProfilesLoad {
    ChatProfiles profiles;
    // Non-empty when something in the text was dropped; for the log.
    std::string error;
};

// |name| without surrounding whitespace.
std::string trim_profile_name(std::string_view name);

// Why |name| (trimmed) cannot name the profile |id|, or empty when it can. Pass
// an empty |id| for a new profile. Names are compared ignoring ASCII case.
std::string profile_name_error(const ChatProfiles& profiles, std::string_view name,
                               std::string_view id = {});

// Malformed JSON yields no profiles; an invalid entry is dropped on its own.
ChatProfilesLoad parse_chat_profiles(std::string_view json);
std::string format_chat_profiles(const ChatProfiles& profiles);

} // namespace xllama
