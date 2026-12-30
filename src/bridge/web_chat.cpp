// Copyright (c) 2024 Gianluca Mazza
// SPDX-License-Identifier: MIT
#include "xllama/web_chat.h"

#include "xllama/api_chat_wire.h"
#include "xllama/app_settings.h"
#include "xllama/atomic_file.h"
#include "xllama/chat_profile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <mutex>
#include <utility>
#include <vector>

namespace xllama {
namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;

constexpr std::size_t kTitleBytes = 160;

std::string dump(const json& value) {
    // replace: a chat edited by hand may hold bytes that are not UTF-8.
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

WebChatReply refuse(const char* status, const std::string& message) {
    return {status, openai_error_json(message)};
}

fs::path chat_path(const fs::path& dir, const std::string& id) {
    return dir / (id + ".json");
}

std::string text_or_empty(const json& object, const char* key) {
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

// The chat in |value| with only the fields kept on disk, or null when it is not
// one: a chat has at least one message, and each has a role and a text.
json normalized_chat(const json& value) {
    if (!value.is_object())
        return nullptr;
    const auto messages = value.find("messages");
    if (messages == value.end() || !messages->is_array() || messages->empty())
        return nullptr;
    json kept = json::array();
    for (const json& m : *messages) {
        if (!m.is_object())
            return nullptr;
        const std::string role = text_or_empty(m, "role");
        const auto content = m.find("content");
        if ((role != "user" && role != "assistant") || content == m.end() || !content->is_string())
            return nullptr;
        kept.push_back({{"role", role}, {"content", *content}});
    }
    const auto when = value.find("when");
    return {{"when", when != value.end() && when->is_number() ? *when : json(0)},
            {"instructions", text_or_empty(value, "instructions")},
            {"messages", std::move(kept)}};
}

json read_chat(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return nullptr;
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return normalized_chat(json::parse(text, nullptr, false));
}

// The first |limit| bytes of |text|, without splitting a UTF-8 sequence.
std::string prefix(const std::string& text, std::size_t limit) {
    if (text.size() <= limit)
        return text;
    while (limit > 0 && (static_cast<unsigned char>(text[limit]) & 0xC0) == 0x80)
        --limit;
    return text.substr(0, limit);
}

WebChatReply list_chats(const fs::path& dir) {
    std::vector<json> chats;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".json")
            continue;
        const std::string id = it->path().stem().u8string();
        if (!valid_web_chat_id(id))
            continue;
        const json chat = read_chat(it->path());
        if (chat.is_null())
            continue;
        chats.push_back(
            {{"id", id},
             {"when", chat["when"]},
             {"instructions", chat["instructions"]},
             {"title", prefix(chat["messages"][0]["content"].get<std::string>(), kTitleBytes)}});
    }
    if (ec && fs::exists(dir))
        return refuse("500 Internal Server Error", "cannot read the saved chats");
    std::sort(chats.begin(), chats.end(), [](const json& a, const json& b) {
        return a["when"].get<double>() > b["when"].get<double>();
    });
    return {"200 OK", dump({{"chats", std::move(chats)}})};
}

} // namespace

bool api_route_is_web_chat(ApiRoute route) {
    return route == ApiRoute::WebChats || route == ApiRoute::WebChatOpen ||
           route == ApiRoute::WebChatSave || route == ApiRoute::WebChatDelete;
}

bool valid_web_chat_id(std::string_view id) {
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    return !id.empty() && id.size() <= 100 && digit(id.front()) &&
           std::all_of(id.begin(), id.end(), [&](char c) {
               return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' ||
                      c == '_';
           });
}

WebChatReply web_profiles(const std::optional<std::string>& profiles_json,
                          const std::optional<std::string>& settings_json) {
    const std::string default_prompt =
        settings_json ? parse_app_settings(*settings_json).settings.system_prompt
                      : AppSettings{}.system_prompt;
    json items = json::array();
    items.push_back({{"name", kDefaultProfileName}, {"system_prompt", default_prompt}});
    if (profiles_json)
        for (const ChatProfile& p : parse_chat_profiles(*profiles_json).profiles.items)
            items.push_back({{"name", p.name}, {"system_prompt", p.system_prompt}});
    return {"200 OK", dump({{"profiles", std::move(items)}})};
}

WebChatReply web_chat_request(ApiRoute route, const fs::path& dir, std::string_view body) {
    static std::mutex mtx; // one chat may be open on two devices
    std::lock_guard<std::mutex> lock(mtx);
    if (route == ApiRoute::WebChats)
        return list_chats(dir);

    const json request = json::parse(body.begin(), body.end(), nullptr, false);
    const std::string id = request.is_object() ? text_or_empty(request, "id") : std::string();
    if (!valid_web_chat_id(id))
        return refuse("400 Bad Request", "the request needs a valid chat id");
    const fs::path path = chat_path(dir, id);
    std::error_code ec;

    if (route == ApiRoute::WebChatSave) {
        const json chat = normalized_chat(request);
        if (chat.is_null())
            return refuse("400 Bad Request", "the chat has no messages, or an invalid one");
        fs::create_directories(dir, ec);
        if (!replace_file_bytes(path, dump(chat)))
            return refuse("500 Internal Server Error",
                          "cannot write the chat; the console's storage may be full");
        return {"200 OK", R"({"ok":true})"};
    }
    if (route == ApiRoute::WebChatDelete) {
        fs::remove(path, ec);
        if (ec)
            return refuse("500 Internal Server Error", "cannot delete the chat");
        return {"200 OK", R"({"ok":true})"};
    }
    json chat = read_chat(path);
    if (chat.is_null())
        return refuse("404 Not Found", "that chat is gone or its file is damaged");
    chat["id"] = id;
    return {"200 OK", dump(chat)};
}

} // namespace xllama
