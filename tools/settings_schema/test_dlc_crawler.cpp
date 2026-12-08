// standalone self-check for dll/dlc_crawler.cpp, not part of the normal build, needs no network
// build like test_achievement_generator.cpp (same flags and libs), sources:
//   tools\settings_schema\test_dlc_crawler.cpp dll\dlc_crawler.cpp dll\achievement_generator.cpp helpers\common_helpers.cpp
// run: test_dlc_crawler.exe [appid = also download it from Steam]
#include "dll/dlc_crawler.h"
#include <curl/curl.h>
#include <iostream>

using namespace gbe_dlc;

#define CHECK(x) do { if (!(x)) { std::cerr << "FAIL line " << __LINE__ << ": " #x "\n"; return 1; } } while (0)

int main(int argc, char **argv)
{
    std::vector<uint32> ids{};
    std::string error{};
    CHECK(parse_appdetails(R"({"10":{"success":true,"data":{"dlc":[30,20,-1,"x",30]}}})", 10, ids, error));
    CHECK((ids == std::vector<uint32>{ 30, 20, 30 }));
    CHECK(parse_appdetails(R"({"10":{"success":true,"data":{"name":"no dlc"}}})", 10, ids, error) && ids.empty());
    CHECK(!parse_appdetails(R"({"10":{"success":false}})", 10, ids, error));
    CHECK(!parse_appdetails(R"({"11":{"success":true}})", 10, ids, error));
    CHECK(!parse_appdetails("<html>", 10, ids, error));

    std::map<uint32, std::string> names{};
    CHECK(parse_items(R"({"response":{"store_items":[{"appid":20,"name":"Two\nlines"},{"id":30,"name":"Thirty"},{"appid":40}]}})", names, error));
    CHECK(names.size() == 2 && names[20] == "Two lines" && names[30] == "Thirty");
    CHECK(items_url({ 1, 2 }).find("input_json=%7B%22context%22") != std::string::npos);

    std::map<uint32, std::string> dlcs{};
    CHECK(parse_dlcforapp(R"({"status":1,"dlc":[{"id":20,"name":"Twenty"},{"id":0},{"name":"no id"}]})", dlcs, error));
    CHECK(dlcs.size() == 1 && dlcs[20] == "Twenty");
    CHECK(!parse_dlcforapp(R"({"status":2})", dlcs, error));

    // fetch: dlcforapp names + appdetails ids, sorted and unique, GetItems only for ids still without a name
    std::vector<std::string> urls{};
    bool items_fail = false;
    gbe_achgen::Http_Get fake = [&](const std::string &url, size_t, std::string &body, std::string &err) {
        urls.push_back(url);
        if (url.find("dlcforapp") != std::string::npos) { body = R"({"status":1,"dlc":[{"id":20,"name":"Twenty"}]})"; return true; }
        if (url.find("appdetails") != std::string::npos) { body = R"({"10":{"success":true,"data":{"dlc":[30,20,30]}}})"; return true; }
        if (url.find("GetItems") != std::string::npos && !items_fail) { body = R"({"response":{"store_items":[{"appid":30,"name":"Thirty"}]}})"; return true; }
        err = "HTTP 502";
        return false;
    };
    Job job{};
    CHECK(fetch(10, fake, job));
    CHECK(urls.size() == 3 && urls[2].find("2657") == std::string::npos && urls[2].find("%3A30%7D") != std::string::npos);
    CHECK(job.done == 3 && job.total == 3);
    CHECK(job.dlcs.size() == 2 && job.dlcs[0].appid == 20 && job.dlcs[0].name == "Twenty" && job.dlcs[1].appid == 30 && job.dlcs[1].name == "Thirty");

    items_fail = true; // a failed name lookup only leaves the name empty
    Job noname{};
    CHECK(fetch(10, fake, noname) && noname.dlcs.size() == 2 && noname.dlcs[1].name.empty());

    gbe_achgen::Http_Get down = [](const std::string &, size_t, std::string &, std::string &err) { err = "offline"; return false; };
    Job fail{};
    CHECK(!fetch(10, down, fail) && fail.error == "offline");

    if (argc > 1) {
        curl_global_init(CURL_GLOBAL_ALL);
        Job live{};
        if (!fetch((uint32)std::stoul(argv[1]), gbe_achgen::curl_http_get(), live)) {
            std::cerr << "live fetch failed: " << live.error << "\n";
            return 1;
        }
        int named = 0;
        for (const auto &d : live.dlcs) named += d.name.size() ? 1 : 0;
        std::cout << "live: " << live.dlcs.size() << " DLCs, " << named << " with name";
        if (live.dlcs.size()) std::cout << ", first " << live.dlcs[0].appid << "=" << live.dlcs[0].name;
        std::cout << "\n";
    }

    std::cout << "OK\n";
    return 0;
}
