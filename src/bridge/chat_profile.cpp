// Copyright (c) 2024 Gianluca Mazza
// SPDX-License-Identifier: MIT
#include "xllama/chat_profile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <utility>

namespace xllama {
namespace {

using json = nlohmann::json;

std::string ascii_lower(std::string_view text) {
    std::string out(text);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return out;
}

// The string at |key|, or nullptr when it is missing or not a string.
const std::string* string_field(const json& object, const char* key) {
    const auto it = object.find(key);
    return it == object.end() ? nullptr : it->get_ptr<const std::string*>();
}

} // namespace

const ChatProfile* ChatProfiles::find(std::string_view id) const {
    if (id.empty())
        return nullptr;
    const auto it =
        std::find_if(items.begin(), items.end(), [&](const ChatProfile& p) { return p.id == id; });
    return it == items.end() ? nullptr : &*it;
}

void ChatProfiles::put(ChatProfile profile) {
    for (ChatProfile& p : items) {
        if (p.id == profile.id) {
            p = std::move(profile);
            return;
        }
    }
    items.push_back(std::move(profile));
}

bool ChatProfiles::erase(std::string_view id) {
    const auto it =
        std::find_if(items.begin(), items.end(), [&](const ChatProfile& p) { return p.id == id; });
    if (it == items.end())
        return false;
    if (selected == it->id)
        selected.clear();
    items.erase(it);
    return true;
}

std::string trim_profile_name(std::string_view name) {
    constexpr std::string_view kSpace = " \t\r\n";
    const auto first = name.find_first_not_of(kSpace);
    if (first == std::string_view::npos)
        return {};
    return std::string(name.substr(first, name.find_last_not_of(kSpace) - first + 1));
}

std::string profile_name_error(const ChatProfiles& profiles, std::string_view name,
                               std::string_view id) {
    const std::string trimmed = trim_profile_name(name);
    if (trimmed.empty())
        return "Enter a name for the profile.";
    if (trimmed.size() > kProfileNameMaxLength * 3)
        return "The name is too long.";
    const std::string lowered = ascii_lower(trimmed);
    if (lowered == ascii_lower(kDefaultProfileName))
        return "Default is the built-in profile. Choose another name.";
    for (const ChatProfile& p : profiles.items)
        if (p.id != id && ascii_lower(p.name) == lowered)
            return "Another profile already has this name.";
    return {};
}

ChatProfilesLoad parse_chat_profiles(std::string_view text) {
    ChatProfilesLoad out;
    const json root = json::parse(text.begin(), text.end(), nullptr, false);
    if (!root.is_object()) {
        out.error = "not a JSON object";
        return out;
    }
    const auto items = root.find("profiles");
    if (items == root.end() || !items->is_array()) {
        out.error = "no profiles array";
        return out;
    }
    std::size_t dropped = 0;
    for (const json& item : *items) {
        const std::string* id = item.is_object() ? string_field(item, "id") : nullptr;
        const std::string* name = id ? string_field(item, "name") : nullptr;
        const std::string* prompt = name ? string_field(item, "system_prompt") : nullptr;
        if (!prompt || id->empty() || trim_profile_name(*name).empty() || out.profiles.find(*id)) {
            ++dropped;
            continue;
        }
        out.profiles.items.push_back({*id, trim_profile_name(*name), *prompt});
    }
    if (dropped)
        out.error = "dropped " + std::to_string(dropped) + " invalid profile(s)";
    if (const std::string* selected = string_field(root, "selected");
        selected && out.profiles.find(*selected))
        out.profiles.selected = *selected;
    return out;
}

std::string format_chat_profiles(const ChatProfiles& profiles) {
    json items = json::array();
    for (const ChatProfile& p : profiles.items)
        items.push_back({{"id", p.id}, {"name", p.name}, {"system_prompt", p.system_prompt}});
    const json root = {
        {"schema", 1}, {"selected", profiles.selected}, {"profiles", std::move(items)}};
    // replace: a lone surrogate typed into a TextBox must not throw on save.
    return root.dump(2, ' ', false, json::error_handler_t::replace) + "\n";
}

} // namespace xllama
