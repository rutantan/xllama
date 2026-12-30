// Copyright (c) 2024 Gianluca Mazza
// SPDX-License-Identifier: MIT
//
// The chat page the LAN API serves at GET /chat, and the routes only that page
// uses: the console's profiles, and the page's own saved chats. The page is one
// HTML file shipped in the package (uwp/web/index.html); a copy uploaded to
// LocalState\web\index.html replaces it, so it can be edited without a build.
// Generation goes through /v1/chat/completions like any other client's.
//
// Saved chats and profiles are the owner's text, so these routes are refused
// until an API token is set (api_auth.h). WinRT-free and host-tested;
// uwp/api-server.cpp only moves the bytes.
#pragma once

#include "xllama/api_route.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace xllama {

// LocalState names. Page chats are kept apart from the pad's chats\ folder:
// the two have different writers and formats.
inline constexpr const char kWebPageDir[] = "web";
inline constexpr const char kWebPageFile[] = "index.html";
inline constexpr const char kWebChatsDir[] = "web-chats";

struct WebChatReply {
    const char* status = "200 OK";
    std::string json;
};

// True for the routes web_chat_request answers.
bool api_route_is_web_chat(ApiRoute route);

// A chat id is its file name without ".json": 1-100 of A-Z a-z 0-9 - _, with a
// digit first, so it can be neither a path nor a reserved device name (CON).
bool valid_web_chat_id(std::string_view id);

// {"profiles":[{"name":…,"system_prompt":…},…]}, Default first. The arguments
// are the text of profiles.json and settings.json, or nullopt without the file.
WebChatReply web_profiles(const std::optional<std::string>& profiles_json,
                          const std::optional<std::string>& settings_json);

// Lists, reads, writes or deletes chats in |dir|, one file each:
// {"when":<ms>,"instructions":"…","messages":[{"role":…,"content":…},…]}.
//   GET  /web/chats         {"chats":[{id,when,instructions,title}]}, newest first
//   POST /web/chats/open    {"id"} -> the chat
//   POST /web/chats/save    {"id","when","instructions","messages"}
//   POST /web/chats/delete  {"id"}
// A file that is not a chat is left out of the list and never overwritten by it.
// Safe to call from several connections at once.
WebChatReply web_chat_request(ApiRoute route, const std::filesystem::path& dir,
                              std::string_view body);

} // namespace xllama
