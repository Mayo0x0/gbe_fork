// standalone self-check for dll/achievement_generator.cpp, not part of the normal build, needs no network
// build from a "x64 Native Tools Command Prompt" in the repo root (deps built with build_win_premake_deps.bat):
//   set D=build\deps\win\vs2022
//   cl /EHsc /std:c++17 /MT /permissive- /utf-8 /Zc:char8_t- /DUTF_CPP_CPLUSPLUS=201703L /D_CRT_SECURE_NO_WARNINGS /DCURL_STATICLIB /DEMU_RELEASE_BUILD ^
//      /I dll /I libs /I libs\utfcpp /I helpers /I sdk /I crash_printer /I proto_gen\win ^
//      /I %D%\curl\install64\include /I %D%\protobuf\install64\include ^
//      tools\settings_schema\test_achievement_generator.cpp dll\achievement_generator.cpp helpers\common_helpers.cpp /Fe:test_achievement_generator.exe ^
//      /link /LIBPATH:%D%\curl\install64\lib /LIBPATH:%D%\mbedtls\install64\lib /LIBPATH:%D%\zlib\install64\lib ^
//      libcurl.lib mbedtls.lib mbedx509.lib mbedcrypto.lib everest.lib p256m.lib zs.lib Ws2_32.lib Crypt32.lib Bcrypt.lib Advapi32.lib Wldap32.lib Normaliz.lib Iphlpapi.lib Shell32.lib Ole32.lib
// run: test_achievement_generator.exe <folder that may be deleted> [appid = also download it from Steam]
#include "dll/achievement_generator.h"
#include <curl/curl.h>
#include <cassert>
#include <iostream>

using namespace gbe_achgen;

static std::string slurp(const std::filesystem::path &p)
{
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

#define CHECK(x) do { if (!(x)) { std::cerr << "FAIL line " << __LINE__ << ": " #x "\n"; return 1; } } while (0)

static const char EN[] = R"({"response":{"achievements":[
 {"internal_name":"ACH_A","localized_name":"First","localized_desc":"Do a","icon":"a.jpg","icon_gray":"a_gray.jpg","hidden":false,"player_percent_unlocked":"63.9"},
 {"internal_name":"ACH_B","localized_name":"Second","localized_desc":"Do b","icon":"b.jpg","icon_gray":"a_gray.jpg","hidden":true,"player_percent_unlocked":"2.5"},
 {"localized_name":"no api name, skipped"}
]}})";
// ACH_A translated, ACH_B came back in english (= no translation)
static const char DE[] = R"({"response":{"achievements":[
 {"internal_name":"ACH_A","localized_name":"Erstes","localized_desc":"Mach a","icon":"a.jpg","icon_gray":"a_gray.jpg","hidden":false},
 {"internal_name":"ACH_B","localized_name":"Second","localized_desc":"Do b","icon":"b.jpg","icon_gray":"a_gray.jpg","hidden":true}
]}})";

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::cerr << "usage: test_achievement_generator <empty temp folder> [appid]\n";
        return 2;
    }
    const std::filesystem::path root = std::filesystem::u8path(argv[1]);
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);

    std::vector<std::string> requested{};
    Http_Get fake = [&](const std::string &url, size_t max_size, std::string &body, std::string &error) {
        requested.push_back(url);
        if (url.find("language=english") != std::string::npos) body = EN;
        else if (url.find("language=german") != std::string::npos) body = DE;
        else if (url.find("/b.jpg") != std::string::npos) { error = "HTTP 404"; return false; }
        else if (url.find(".jpg") != std::string::npos) body = "JPEG:" + url;
        else { error = "unexpected url " + url; return false; }
        return body.size() <= max_size;
    };

    // parse
    std::vector<Achievement> list{};
    std::string error{};
    CHECK(parse_response(EN, list, error));
    CHECK(list.size() == 2 && list[1].hidden && list[0].percent > 63.8 && list[0].percent < 64.0);
    CHECK(parse_response(R"({"response":{}})", list, error) && list.empty()); // game without achievements
    CHECK(!parse_response("<html>", list, error));

    // fetch: english always first, invalid language names never reach the url
    Job job{};
    CHECK(fetch(10, { "german", "bad&lang", "english" }, fake, job));
    CHECK(requested.size() == 2 && requested[0].find("appid=10&language=english") != std::string::npos);
    CHECK(job.done == 2 && job.total == 2);
    const auto &r = job.result;
    CHECK(r.achievements.size() == 2);
    CHECK(r.achievements[0].display_name.at("german") == "Erstes");
    CHECK(r.achievements[1].display_name.count("german") == 0);
    CHECK(r.translated.at("german") == 1);

    // build_json keeps unknown fields, other languages and hand-made entries of an existing file
    const std::string existing = R"([
        {"name":"MANUAL","displayName":"by hand","hidden":"0"},
        {"name":"ACH_A","displayName":{"english":"old","french":"Premier"},"progress":{"min_val":0,"max_val":10}}
    ])";
    nlohmann::json out = nlohmann::json::parse(build_json(r.achievements, existing));
    CHECK(out.size() == 3);
    CHECK(out[0]["name"] == "ACH_A" && out[1]["name"] == "ACH_B" && out[2]["name"] == "MANUAL");
    CHECK(out[0]["displayName"]["english"] == "First" && out[0]["displayName"]["french"] == "Premier");
    CHECK(out[0]["displayName"]["german"] == "Erstes" && out[0]["description"]["german"] == "Mach a");
    CHECK(out[0]["progress"]["max_val"] == 10);
    CHECK(out[0]["icon"] == "images/a.jpg" && out[0]["icon_gray"] == "images/a_gray.jpg" && out[0]["icongray"] == "images/a_gray.jpg");
    CHECK(out[1]["hidden"] == "1" && out[0]["hidden"] == "0");
    CHECK(out[0]["unlock_percentage"].get<double>() > 63.8);
    CHECK(nlohmann::json::parse(build_json(r.achievements, "not json")).size() == 2);

    // icon names come from the network
    CHECK(safe_icon_name("731d7f726063fdeb3f07ba5670521442d78c9b1c.jpg") && safe_icon_name("SURVIVE_CONTAINER_RIDE_BW.jpg"));
    CHECK(!safe_icon_name("../x.jpg") && !safe_icon_name("a/b.jpg") && !safe_icon_name("a\\b.jpg") && !safe_icon_name("") && !safe_icon_name(".."));

    // write: downloads missing icons once, keeps existing ones, backs up the old file
    const std::filesystem::path settings = root / "steam_settings";
    const std::filesystem::path backup = root / "backup";
    std::filesystem::create_directories(settings / "images");
    { std::ofstream(settings / "images" / "a.jpg", std::ios::binary) << "OLD"; }
    { std::ofstream(settings / "achievements.json", std::ios::binary) << existing; }
    requested.clear();
    Job wjob{};
    CHECK(write(10, r, settings.u8string() + "/", backup.u8string() + "/", fake, wjob));
    CHECK(requested.size() == 2); // a_gray.jpg (shared by both) and b.jpg, a.jpg already there
    CHECK(wjob.icons_downloaded == 1 && wjob.icons_missing == 1);
    CHECK(slurp(settings / "images" / "a.jpg") == "OLD");
    CHECK(slurp(settings / "images" / "a_gray.jpg").find("/apps/10/a_gray.jpg") != std::string::npos);
    CHECK(slurp(backup / "achievements.json") == existing);
    CHECK(nlohmann::json::parse(slurp(settings / "achievements.json")).size() == 3);
    CHECK(!std::filesystem::exists(settings / "achievements.json.tmp"));

    // a bad icon name stops before anything is written
    Result evil = r;
    evil.achievements[0].icon = "../../evil.dll";
    Job ejob{};
    CHECK(!write(10, evil, settings.u8string() + "/", backup.u8string() + "/", fake, ejob));
    CHECK(!std::filesystem::exists(root / "evil.dll"));

    // cancel
    Job cjob{};
    cjob.cancel = true;
    CHECK(!fetch(10, {}, fake, cjob) && cjob.error == "cancelled");

    // optional: real download
    if (argc > 2) {
        curl_global_init(CURL_GLOBAL_ALL);
        Job live{};
        if (!fetch((uint32)std::stoul(argv[2]), { "german" }, curl_http_get(), live)) {
            std::cerr << "live fetch failed: " << live.error << "\n";
            return 1;
        }
        std::cout << "live: " << live.result.achievements.size() << " achievements, german translated "
                  << live.result.translated["german"] << "\n";
        Job lw{};
        CHECK(write((uint32)std::stoul(argv[2]), live.result, (root / "live").u8string() + "/", (root / "live_backup").u8string() + "/", curl_http_get(), lw));
        std::cout << "live: icons downloaded " << lw.icons_downloaded << ", missing " << lw.icons_missing << "\n";
    }

    std::cout << "OK\n";
    return 0;
}
