#include "../ErrorReport.h"

#include <cstdio>

using namespace via::app;

static int failed = 0, checks = 0;
#define CHECK(x) (++checks, (x) ? void() : void((++failed, std::printf("FAILED line %d: %s\n", __LINE__, #x))))
static bool has(const std::string& s, const char* what) { return s.find(what) != s.npos; }

int main() {
    CHECK(is_discord_webhook("https://discord.com/api/webhooks/123/ab-C_9"));
    for (const char* no : {"", "https://discord.com/api/webhooks/", "https://discord.com/api/webhooks/123", "https://discord.com/api/webhooks/123/", "https://discord.com/api/webhooks//x",
                           "http://discord.com/api/webhooks/123/x", "https://discord.com.example.org/api/webhooks/123/x", "https://discord.com/api/webhooks/123/x?wait=1", "https://discord.com/api/webhooks/12a/x"})
        CHECK(!is_discord_webhook(no));

    const std::string log = "device: iPhone18,2\npackage: /private/var/mobile/Shared/AB/My Name's Files/game\nexe: /private/var/mobile/Shared/AB/My Name's Files/game/a.exe\n"
                            "open /var/mobile/Shared/AB/My Name's Files/game/shaders.rpf\nsave /var/mobile/Data/77/Documents/s1\nkept /private/var/mobile/Data/77/x\n";
    const std::string out = without_folders(log, {{"/var/mobile/Data/77/", "<app>"}, {"", "<nothing>"}, {"/", "<root>"}});
    CHECK(!has(out, "My Name") && !has(out, "/var/") && !has(out, "/private") && !has(out, "<nothing>") && !has(out, "<root>"));
    CHECK(has(out, "package: <game>\n") && has(out, "exe: <game>/a.exe\n") && has(out, "open <game>/shaders.rpf\n") && has(out, "save <app>/Documents/s1\n") && has(out, "kept <app>/x\n"));
    // The game unpacked inside the app's own folder: the longer name wins, whatever the order.
    const std::string inside = without_folders("package: /var/mobile/Data/77/Games/one\nx /var/mobile/Data/77/Games/one/b\n", {{"/var/mobile/Data/77", "<app>"}});
    CHECK(inside == "package: <game>\nx <game>/b\n");
    CHECK(without_folders("no folders", {}) == "no folders");

    CHECK(without_player("env: LEONIDA_GAMERTAG=on\nenv: GTA6RT_AUDIO=on\nuser \"on\"\n", "on") == "env: LEONIDA_GAMERTAG=<player>\nenv: GTA6RT_AUDIO=on\nuser \"<player>\"\n");
    CHECK(without_player("env: LEONIDA_GAMERTAG=Player\n", "Player") == "env: LEONIDA_GAMERTAG=Player\n" && without_player("\"\"", "") == "\"\"");

    const std::string body = webhook_body("B", "a \"b\" \\ \n\x01 @everyone", "log.txt", "line\n");
    CHECK(has(body, "{\"content\":\"a \\\"b\\\" \\\\ \\n\\u0001 @everyone\",\"allowed_mentions\":{\"parse\":[]}}\r\n--B\r\n"));
    CHECK(body.rfind("--B\r\n", 0) == 0 && has(body, "filename=\"log.txt\"") && has(body, "\r\n\r\nline\n\r\n--B--\r\n"));
    std::printf("error_report_test: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
