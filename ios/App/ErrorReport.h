#pragma once

// What the app sends to the project's Discord channel when something went wrong (UI/Reports.h).
// Plain C++, no Foundation: tests/error_report_test.cpp.

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace via::app {

// Only a webhook of Discord's own, over https: anything else in the bundle's Info.plist is not written to.
bool is_discord_webhook(std::string_view url);

// `text` without the folders of this phone, each replaced by its name here. iOS writes the same folder with and without /private in
// front: both are found. The game folder is read from the log's own header ("package: ...").
std::string without_folders(std::string text, std::vector<std::pair<std::string, std::string>> folders);

// `text` without the name the player chose, which is sent nowhere. The usual one says nothing about anybody and stays.
std::string without_player(std::string text, const std::string& name);

// A multipart/form-data body: one message and one text file. Nobody is notified by what the text holds (allowed_mentions is empty).
std::string webhook_body(std::string_view boundary, std::string_view message, std::string_view file_name, std::string_view file);

}  // namespace via::app
