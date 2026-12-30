// Copyright (c) 2024 Gianluca Mazza
// SPDX-License-Identifier: MIT

#include <doctest/doctest.h>

#include "test_tmpdir.h"
#include "xllama/api_auth.h"
#include "xllama/api_origin.h"
#include "xllama/http_framing.h"
#include "xllama/web_chat.h"

#include <nlohmann/json.hpp>

#include <fstream>
#include <string>

using namespace xllama;
using json = nlohmann::json;

namespace {
json body(const WebChatReply& reply) {
    return json::parse(reply.json);
}
std::string chat(const std::string& id, double when, const std::string& text) {
    return json{
        {"id", id},
        {"when", when},
        {"instructions", "Be brief."},
        {"messages",
         {{{"role", "user"}, {"content", text}}, {{"role", "assistant"}, {"content", "ok"}}}}}
        .dump();
}
void put(const std::filesystem::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
}
} // namespace

TEST_CASE("web chat: ids are file names, never paths or device names") {
    CHECK(valid_web_chat_id("2026-12-30_16-17-50_hello_7rgd"));
    for (const char* bad : {"", "CON", "-1", "1/2", "1\\2", "../1", "1.json", "1 2", "1:a"}) {
        CAPTURE(bad);
        CHECK_FALSE(valid_web_chat_id(bad));
    }
    CHECK(valid_web_chat_id(std::string(100, '1')));
    CHECK_FALSE(valid_web_chat_id(std::string(101, '1')));
}

TEST_CASE("web chat: save, list, open, replace and delete") {
    const TestTmpDir tmp;
    const auto dir = tmp.path / "web-chats";
    CHECK(body(web_chat_request(ApiRoute::WebChats, dir, "")) == json{{"chats", json::array()}});

    const std::string text = "Olá, \"você\"\n?";
    CHECK(std::string(web_chat_request(ApiRoute::WebChatSave, dir, chat("1-a", 10, text)).status) ==
          "200 OK");
    web_chat_request(ApiRoute::WebChatSave, dir, chat("2-b", 20, std::string(500, 'x')));
    json list = body(web_chat_request(ApiRoute::WebChats, dir, ""))["chats"];
    REQUIRE(list.size() == 2);
    CHECK(list[0]["id"] == "2-b"); // newest first
    CHECK(list[0]["title"].get<std::string>().size() == 160);
    CHECK(list[1]["title"] == text);
    CHECK(list[1]["instructions"] == "Be brief.");

    json open = body(web_chat_request(ApiRoute::WebChatOpen, dir, R"({"id":"1-a"})"));
    CHECK(open["id"] == "1-a");
    CHECK(open["when"] == 10);
    CHECK(open["messages"][0]["content"] == text);

    web_chat_request(ApiRoute::WebChatSave, dir, chat("1-a", 30, "again"));
    list = body(web_chat_request(ApiRoute::WebChats, dir, ""))["chats"];
    REQUIRE(list.size() == 2);
    CHECK(list[0]["title"] == "again");

    CHECK(body(web_chat_request(ApiRoute::WebChatDelete, dir, R"({"id":"1-a"})"))["ok"] == true);
    CHECK(std::string(web_chat_request(ApiRoute::WebChatOpen, dir, R"({"id":"1-a"})").status) ==
          "404 Not Found");
    CHECK(body(web_chat_request(ApiRoute::WebChats, dir, ""))["chats"].size() == 1);
}

TEST_CASE("web chat: bad requests change nothing and damaged files are skipped") {
    const TestTmpDir tmp;
    const auto& dir = tmp.path;
    for (const char* bad : {"", "[]", "{}", R"({"id":5})", R"({"id":"../x"})", R"({"id":"1"})",
                            R"({"id":"1","messages":[]})", R"({"id":"1","messages":[5]})",
                            R"({"id":"1","messages":[{"role":"system","content":"x"}]})",
                            R"({"id":"1","messages":[{"role":"user","content":5}]})"}) {
        CAPTURE(bad);
        CHECK(std::string(web_chat_request(ApiRoute::WebChatSave, dir, bad).status) ==
              "400 Bad Request");
    }
    put(dir / "1.json", "{oops");
    put(dir / "2.json", "[]");
    put(dir / "notes.txt", "x");
    put(dir / "3.json", R"({"when":"soon","messages":[{"role":"user","content":"a)"
                        "\xFF"
                        R"("}]})");
    put(dir / "4.json", R"({"messages":[{"role":"user","content":"kept","extra":1}]})");
    const json list = body(web_chat_request(ApiRoute::WebChats, dir, ""))["chats"];
    REQUIRE(list.size() == 1);
    CHECK(list[0]["id"] == "4");
    CHECK(list[0]["when"] == 0);
}

TEST_CASE("web chat: a long title is cut between characters") {
    const TestTmpDir tmp;
    std::string text = "a";
    for (int i = 0; i < 100; ++i)
        text += "\xC3\xA9"; // é: byte 160 is in the middle of one
    web_chat_request(ApiRoute::WebChatSave, tmp.path, chat("1", 1, text));
    const json list = body(web_chat_request(ApiRoute::WebChats, tmp.path, ""))["chats"];
    CHECK(list[0]["title"] == text.substr(0, 159));
}

TEST_CASE("web chat: profiles list Default first, with the prompt from settings") {
    json p = body(web_profiles(std::nullopt, std::nullopt))["profiles"];
    REQUIRE(p.size() == 1);
    CHECK(p[0]["name"] == "Default");
    CHECK_FALSE(p[0]["system_prompt"].get<std::string>().empty());

    p = body(web_profiles(
        R"({"schema":1,"selected":"","profiles":[{"id":"a","name":"Tutor","system_prompt":"Teach."}]})",
        R"({"system_prompt":"Mine."})"))["profiles"];
    REQUIRE(p.size() == 2);
    CHECK(p[0]["system_prompt"] == "Mine.");
    CHECK(p[1] == json{{"name", "Tutor"}, {"system_prompt", "Teach."}});

    CHECK(body(web_profiles("{oops", "{oops"))["profiles"].size() == 1);
}

TEST_CASE("web chat: chats and profiles are never served without a token") {
    const ApiTokenPolicy off;
    const ApiTokenPolicy on = api_token_policy(true, "0123456789abcdef");
    for (const ApiRoute route : {ApiRoute::WebProfiles, ApiRoute::WebChats, ApiRoute::WebChatOpen,
                                 ApiRoute::WebChatSave, ApiRoute::WebChatDelete}) {
        CHECK(api_authorize(off, route, false, "") == ApiAuthResult::TokenUnset);
        CHECK(api_authorize(off, route, true, "Bearer x") == ApiAuthResult::TokenUnset);
        CHECK(api_authorize(on, route, false, "") == ApiAuthResult::Missing);
        CHECK(api_authorize(on, route, true, "Bearer 0123456789abcdef") == ApiAuthResult::Allowed);
    }
    CHECK(api_auth_refusal_json(ApiAuthResult::TokenUnset, "/web/chats").find("Settings") !=
          std::string::npos);
    // The page itself carries no data, and is where the token is typed.
    CHECK(api_authorize(on, ApiRoute::WebPage, false, "") == ApiAuthResult::Allowed);
    CHECK(api_authorize(off, ApiRoute::ChatCompletions, false, "") == ApiAuthResult::Allowed);
}

TEST_CASE("web chat: only the page this server sent counts as its own origin") {
    CHECK(api_origin_is_own_page("192.0.2.20:11434", "http://192.0.2.20:11434"));
    CHECK(api_origin_is_own_page("Xbox.local:11434", "http://xbox.local:11434"));
    CHECK_FALSE(api_origin_is_own_page("192.0.2.20:11434", "http://192.0.2.20:8080"));
    CHECK_FALSE(api_origin_is_own_page("192.0.2.20:11434", "http://192.0.2.20"));
    CHECK_FALSE(api_origin_is_own_page("192.0.2.20:11434", "https://192.0.2.20:11434"));
    CHECK_FALSE(api_origin_is_own_page("192.0.2.20:11434", "https://evil.example"));
    CHECK_FALSE(api_origin_is_own_page("192.0.2.20:11434", "null"));
    CHECK_FALSE(api_origin_is_own_page("", "http://"));
    CHECK_FALSE(api_origin_is_own_page("", ""));
}

TEST_CASE("web chat: the page is sent uncached with its byte length") {
    const std::string out = http_page_response("<p>\xC3\xA9</p>");
    CHECK(out.find("Content-Type: text/html; charset=utf-8\r\n") != std::string::npos);
    CHECK(out.find("Content-Length: 9\r\n") != std::string::npos);
    CHECK(out.find("Cache-Control: no-store\r\n") != std::string::npos);
}
