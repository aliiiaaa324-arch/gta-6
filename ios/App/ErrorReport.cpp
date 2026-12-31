#include "ErrorReport.h"

#include <algorithm>
#include <cstdio>

namespace via::app {

bool is_discord_webhook(std::string_view url) {
    constexpr std::string_view kStart = "https://discord.com/api/webhooks/";
    if (url.substr(0, kStart.size()) != kStart) return false;
    url.remove_prefix(kStart.size());
    const size_t slash = url.find('/');
    if (slash == 0 || slash == url.npos || slash + 1 == url.size()) return false;
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    const auto word = [&](char c) { return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_'; };
    return std::all_of(url.begin(), url.begin() + static_cast<long>(slash), digit) && std::all_of(url.begin() + static_cast<long>(slash) + 1, url.end(), word);
}

static void replace_all(std::string& text, std::string_view what, std::string_view by) {
    for (size_t at = 0; (at = text.find(what, at)) != text.npos; at += by.size()) text.replace(at, what.size(), by);
}

std::string without_folders(std::string text, std::vector<std::pair<std::string, std::string>> folders) {
    constexpr std::string_view kPackage = "package: ", kPrivate = "/private";
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        if (text.compare(at, kPackage.size(), kPackage) == 0) {
            folders.emplace_back(text.substr(at + kPackage.size(), end - at - kPackage.size()), "<game>");
            break;
        }
        at = end + 1;
    }
    for (auto& [path, name] : folders) {
        while (path.size() > 1 && path.back() == '/') path.pop_back();
        if (path.compare(0, kPrivate.size() + 1, "/private/") == 0) path.erase(0, kPrivate.size());
    }
    // A folder inside another one first.
    std::sort(folders.begin(), folders.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
    for (const auto& [path, name] : folders) {
        if (path.size() < 2 || path[0] != '/') continue;
        replace_all(text, std::string(kPrivate) + path, name);
        replace_all(text, path, name);
    }
    return text;
}

std::string without_player(std::string text, const std::string& name) {
    if (name.empty() || name == "Player") return text;
    for (const char* before : {"LEONIDA_GAMERTAG=", "\""}) replace_all(text, before + name + (*before == '"' ? "\"" : "\n"), before + std::string("<player>") + (*before == '"' ? "\"" : "\n"));
    return text;
}

static std::string json(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') out += '\\', out += c;
        else if (c == '\n') out += "\\n";
        else if (static_cast<unsigned char>(c) < 0x20) {
            char b[8];
            std::snprintf(b, sizeof b, "\\u%04x", c);
            out += b;
        } else out += c;
    }
    return out + "\"";
}

std::string webhook_body(std::string_view boundary, std::string_view message, std::string_view file_name, std::string_view file) {
    const std::string line = "--" + std::string(boundary);
    std::string body = line + "\r\nContent-Disposition: form-data; name=\"payload_json\"\r\nContent-Type: application/json\r\n\r\n";
    body += "{\"content\":" + json(message) + ",\"allowed_mentions\":{\"parse\":[]}}\r\n";
    body += line + "\r\nContent-Disposition: form-data; name=\"files[0]\"; filename=\"" + std::string(file_name) + "\"\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n";
    body.append(file);
    return body + "\r\n" + line + "--\r\n";
}

}  // namespace via::app
