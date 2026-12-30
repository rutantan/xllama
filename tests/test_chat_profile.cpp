// Copyright (c) 2024 Gianluca Mazza
// SPDX-License-Identifier: MIT

#include "xllama/chat_profile.h"

#include <doctest/doctest.h>

using namespace xllama;

static ChatProfiles two_profiles() {
    ChatProfiles p;
    p.put({"a", "Pirate", "You are a pirate.\nSay \"arr\"."});
    p.put({"b", "Città", ""});
    p.selected = "a";
    return p;
}

TEST_CASE("chat_profile: format and parse round trip") {
    const auto loaded = parse_chat_profiles(format_chat_profiles(two_profiles()));
    CHECK(loaded.error.empty());
    CHECK(loaded.profiles.selected == "a");
    REQUIRE(loaded.profiles.items.size() == 2);
    CHECK(loaded.profiles.items[0].name == "Pirate");
    CHECK(loaded.profiles.items[0].system_prompt == "You are a pirate.\nSay \"arr\".");
    CHECK(loaded.profiles.items[1].name == "Città");
    CHECK(loaded.profiles.items[1].system_prompt.empty());
}

TEST_CASE("chat_profile: malformed files yield no profiles and say so") {
    for (const char* text : {"", "{", "[]", "null", "{}", R"({"profiles":{}})"}) {
        CAPTURE(text);
        const auto loaded = parse_chat_profiles(text);
        CHECK(loaded.profiles.items.empty());
        CHECK_FALSE(loaded.error.empty());
    }
}

TEST_CASE("chat_profile: an invalid entry is dropped without losing the others") {
    const auto loaded = parse_chat_profiles(R"({"selected":"gone","profiles":[
        7, {"id":"x"}, {"id":"","name":"n","system_prompt":"p"},
        {"id":"y","name":"  ","system_prompt":"p"},
        {"id":"z","name":"n","system_prompt":3},
        {"id":"ok","name":" Kept ","system_prompt":"p"},
        {"id":"ok","name":"Same id","system_prompt":"q"}]})");
    CHECK(loaded.error == "dropped 6 invalid profile(s)");
    REQUIRE(loaded.profiles.items.size() == 1);
    CHECK(loaded.profiles.items[0].name == "Kept");
    CHECK(loaded.profiles.items[0].system_prompt == "p");
    CHECK(loaded.profiles.selected.empty()); // names no profile
}

TEST_CASE("chat_profile: put, find and erase") {
    ChatProfiles p = two_profiles();
    CHECK(p.find("") == nullptr); // Default
    CHECK(p.find("nope") == nullptr);
    p.put({"a", "Captain", "x"});
    CHECK(p.items.size() == 2);
    REQUIRE(p.find("a"));
    CHECK(p.find("a")->name == "Captain");
    CHECK(p.erase("b"));
    CHECK(p.selected == "a");
    CHECK(p.erase("a"));
    CHECK(p.selected.empty());
    CHECK_FALSE(p.erase("a"));
}

TEST_CASE("chat_profile: names") {
    const ChatProfiles p = two_profiles();
    CHECK(profile_name_error(p, " Chef ").empty());
    CHECK_FALSE(profile_name_error(p, " \t\n").empty());
    CHECK_FALSE(profile_name_error(p, "default").empty());
    CHECK_FALSE(profile_name_error(p, " pirate").empty());
    CHECK(profile_name_error(p, "pirate", "a").empty()); // its own name
    CHECK_FALSE(profile_name_error(p, "pirate", "b").empty());
    CHECK(profile_name_error(p, std::string(kProfileNameMaxLength * 3, 'x')).empty());
    CHECK_FALSE(profile_name_error(p, std::string(kProfileNameMaxLength * 3 + 1, 'x')).empty());
}

TEST_CASE("chat_profile: invalid UTF-8 is replaced, not thrown") {
    ChatProfiles p;
    p.put({"a", "n", "bad \xed\xa0\x80 bytes"});
    const auto loaded = parse_chat_profiles(format_chat_profiles(p));
    CHECK(loaded.error.empty());
    CHECK(loaded.profiles.items.size() == 1);
}
