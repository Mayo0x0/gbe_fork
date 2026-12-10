// standalone self-check for dll/workshop_mods.cpp and dll/mod_share.cpp, not part of the normal build, needs no network
// build like test_achievement_generator.cpp (same flags and libs, plus /I %D%\mbedtls\install64\include and libprotobuf-lite), sources:
//   tools\settings_schema\test_workshop_mods.cpp dll\workshop_mods.cpp dll\mod_share.cpp dll\achievement_generator.cpp
//   helpers\common_helpers.cpp proto_gen\win\net.pb.cc
// run: test_workshop_mods.exe <folder that may be deleted> [appid mod_id [game folder] = also ask Steam]
#include "dll/mod_share.h"
#include <curl/curl.h>
#include <iostream>

using namespace gbe_mods;
namespace fs = std::filesystem;

#define CHECK(x) do { if (!(x)) { std::cerr << "FAIL line " << __LINE__ << ": " #x "\n"; std::exit(1); } } while (0)

static void put(const fs::path &p, const std::string &s)
{
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}

static std::string slurp(const fs::path &p)
{
    std::ifstream f(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

static nlohmann::json load(const fs::path &p) { return nlohmann::json::parse(slurp(p)); }

static std::vector<Mod> scanned(const std::string &dir)
{
    Job job{};
    CHECK(scan(dir, job, [](uint64) { return true; }));
    return job.mods;
}

static void test_helpers()
{
    CHECK(parse_id("3841211226") == 3841211226ull && !parse_id("") && !parse_id("12a") && !parse_id("-1") && !parse_id("007"));
    CHECK(parse_id("18446744073709551615") == UINT64_MAX && !parse_id("18446744073709551616"));

    CHECK(safe_path("a.lua") && safe_path("a b/c.d/e") && safe_path(".hidden/x") && safe_path("console.txt"));
    for (auto p : { "", "/a", "a/", "a//b", "..", "../a", "a/../b", "./a", "a\\b", "C:/a", "a:stream", "nul", "a/CON.txt", "com1.log", "a.", "a ", "a\nb", "x?" }) CHECK(!safe_path(p));

    auto e = clean_entry(nlohmann::json::parse(R"({"title":"T","path":"C:\\x","preview_url":"file:///x","primary_filename":"../x","preview_filename":"p.png","time_created":5,"upvotes":"no","score":0.5,"tags":7})"));
    CHECK(e.size() == 4 && e["title"] == "T" && e["preview_filename"] == "p.png" && e["time_created"] == 5 && e["score"] == 0.5);

    auto libs = parse_library_folders("\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"C:\\\\Steam\"\n\t\t\"label\"\t\t\"\"\n\t\t\"apps\"\n\t\t{\n\t\t\t\"228980\"\t\t\"1\"\n\t\t}\n\t}\n\t\"1\"\n\t{\n\t\t\"path\"\t\t\"D:\\\\Lib\"\n\t}\n}\n");
    CHECK(libs.size() == 2 && libs[0] == "C:\\Steam" && libs[1] == "D:\\Lib");

    Sha256 sha{};
    sha.update("abc", 3);
    CHECK(sha.hex() == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

static void test_hashes(const fs::path &root)
{
    const std::string dir = root.u8string() + "/";
    auto none = [](uint64) { return false; };
    auto all = [](uint64) { return true; };
    put(root / "mods/1/a.txt", "aaa");
    put(root / "mods/2/b.txt", "bbbb");

    Job quick{}; // lists everything, reads nothing
    CHECK(scan(dir, quick, none) && quick.mods.size() == 2 && !quick.done && !quick.total && quick.mods[0].hash.empty());
    Job one{};
    CHECK(scan(dir, one, [](uint64 id) { return id == 2; }) && one.done == 4 && one.mods[0].hash.empty() && one.mods[1].hash.size());
    Job rest{};
    CHECK(scan(dir, rest, all) && rest.done == 3 && rest.total == 3);
    Job known{}; // now known without reading
    CHECK(scan(dir, known, none) && !known.done && known.mods[0].hash == rest.mods[0].hash && known.mods[1].hash == one.mods[1].hash);

    // same size, new content
    put(root / "mods/1/a.txt", "xxx");
    fs::last_write_time(root / "mods/1/a.txt", fs::last_write_time(root / "mods/2/b.txt") + std::chrono::seconds(5));
    Job changed{};
    CHECK(scan(dir, changed, none) && changed.mods[0].hash.empty() && changed.mods[1].hash.size());

    // another path to the same folder starts without anything in memory, like a new game start
    const std::string again = (root / ".").u8string() + "/";
    Job restart{};
    CHECK(scan(again, restart, none) && restart.mods[0].hash.empty() && restart.mods[1].hash == one.mods[1].hash);

    Job cancelled{};
    cancelled.cancel = true;
    CHECK(!scan(dir, cancelled, all) && cancelled.mods.size() == 2 && cancelled.mods[1].hash.size());

    put(root / "mods_hashes.json", "{ broken");
    Job broken{};
    CHECK(scan((root / "." / ".").u8string() + "/", broken, all) && broken.done == 7);
}

static void test_files(const fs::path &root)
{
    fs::create_directories(root / "lib/steamapps/workshop/content/4000000001");
    auto dirs = steam_workshop_dirs(4000000001u, (root / "lib/steamapps/common/Game/bin").u8string() + "/");
    CHECK(dirs.size() == 1 && fs::equivalent(fs::u8path(dirs[0]), root / "lib/steamapps/workshop/content/4000000001"));

    const fs::path s = root / "settings", steam = root / "steam", imports = root / "imports";
    const std::string dir = s.u8string() + "/";
    std::string error{};

    CHECK(create_structure(dir, 0, error) && fs::is_directory(s / "mods") && fs::is_directory(s / "mod_images") && !fs::exists(s / "mods.json"));

    // a mod that the emu found without mods.json stays enabled once the file is created
    put(s / "mods/11/main.lua", "eleven");
    put(steam / "22/info.txt", "v1");
    put(steam / "22/data/big.bin", std::string(3000000, 'x'));
    put(steam / "notamod/x", "x");
    auto sources = find_sources({ steam.u8string() }, imports.u8string(), 10);
    CHECK(sources.size() == 1 && sources[0].id == 22 && sources[0].from_steam);
    Job imp{};
    CHECK(import_mods(sources, dir, imp) && imp.count == 1 && imp.done == imp.total);
    Job after{}; // hashed while copying, not read again
    CHECK(scan(dir, after, [](uint64) { return false; }) && after.mods[1].id == 22 && after.mods[1].hash.size());
    auto j = load(s / "mods.json");
    CHECK(j.size() == 2 && j["11"]["primary_filename"] == "main.lua" && j["22"]["primary_filename"] == "info.txt" && j["22"]["total_files_sizes"] == 3000002);
    CHECK(!fs::exists(s / "mods_incoming"));

    auto mods = scanned(dir);
    CHECK(mods.size() == 2 && mods[1].id == 22 && mods[1].file_count == 2 && mods[1].size == 3000002 && mods[1].enabled);
    const std::string hash_v1 = mods[1].hash;

    // replaced: old files gone, hand-made fields stay, fields about the old files go
    j["22"]["description"] = "by hand";
    j["22"]["path"] = "C:/elsewhere";
    j["22"]["custom"] = 1;
    put(s / "mods.json", j.dump());
    put(steam / "22/info.txt", "v2!");
    Job again{};
    CHECK(import_mods(sources, dir, again));
    j = load(s / "mods.json");
    CHECK(j["22"]["description"] == "by hand" && j["22"]["custom"] == 1 && !j["22"].contains("path"));
    CHECK(slurp(s / "mods/22/info.txt") == "v2!" && scanned(dir)[1].hash != hash_v1);
    CHECK(!fs::exists(s / "mods_backup") && !fs::exists(s / "mods_incoming"));

    // export and import the export elsewhere
    put(s / "mod_images/22/p.png", "png");
    Job ex{};
    CHECK(export_mods({ 22 }, 10, dir, imports.u8string(), ex) && ex.count == 1);
    const fs::path exported = fs::u8path(ex.path);
    CHECK(load(exported / "manifest.json")["mods"]["22"] == scanned(dir)[1].hash);
    const std::string other = (root / "other").u8string() + "/";
    sources = find_sources({}, imports.u8string(), 10);
    CHECK(find_sources({}, imports.u8string(), 99).empty()); // another game
    CHECK(sources.size() == 1 && sources[0].images_dir.size() && sources[0].hash.size() && sources[0].entry["description"] == "by hand");
    Job imp2{};
    CHECK(import_mods(sources, other, imp2));
    CHECK(scanned(other)[0].hash == scanned(dir)[1].hash && slurp(root / "other/mod_images/22/p.png") == "png");

    // a damaged export changes nothing
    put(exported / "mods/22/info.txt", "bad");
    Job bad{};
    CHECK(!import_mods(sources, other, bad) && bad.error.find("hash") != std::string::npos);
    CHECK(slurp(root / "other/mods/22/info.txt") == "v2!" && !fs::exists(fs::u8path(staging_dir(other, 22))));

    // a broken mods.json is never overwritten, the mod is rolled back
    put(root / "other/mods.json", "{ broken");
    put(exported / "mods/22/info.txt", "v2!");
    Job broken{};
    CHECK(!import_mods(sources, other, broken));
    CHECK(slurp(root / "other/mods.json") == "{ broken" && slurp(root / "other/mods/22/info.txt") == "v2!");

    Job cancelled{};
    cancelled.cancel = true;
    CHECK(!import_mods(sources, dir, cancelled) && cancelled.error == "cancelled");

    // details
    gbe_achgen::Http_Post post = [](const std::string &, const std::string &form, size_t, std::string &body, std::string &) {
        CHECK(form == "itemcount=2&publishedfileids%5B0%5D=11&publishedfileids%5B1%5D=22");
        body = R"({"response":{"publishedfiledetails":[
            {"publishedfileid":"11","result":1,"consumer_app_id":10,"creator":"76561199104812838","title":"Eleven","description":"d","time_created":7,"time_updated":8,"tags":[{"tag":"A"},{"tag":"B"}],"preview_url":"https://x/1"},
            {"publishedfileid":"22","result":1,"consumer_app_id":99,"title":"other game"},
            {"publishedfileid":"33","result":1,"consumer_app_id":10,"title":"not asked for"}]}})";
        return true;
    };
    gbe_achgen::Http_Get get = [](const std::string &, size_t, std::string &body, std::string &) { body = "\x89PNG.."; return true; };
    Job det{};
    CHECK(update_details({ 11, 22 }, 10, dir, post, get, det) && det.count == 1);
    j = load(s / "mods.json");
    CHECK(j["11"]["title"] == "Eleven" && j["11"]["tags"] == "A,B" && j["11"]["steam_id_owner"] == 76561199104812838ull && j["11"]["preview_filename"] == "preview.png");
    CHECK(j["11"]["primary_filename"] == "main.lua" && j["22"]["title"] == "22" && !j.contains("33"));

    CHECK(create_structure(dir, 44, error) && fs::is_directory(s / "mods/44") && load(s / "mods.json")["44"]["title"] == "44");

    // titles only, nothing is written
    const std::string before = slurp(s / "mods.json");
    Job titles{};
    CHECK(fetch_titles({ 11, 22 }, 10, post, titles) && titles.titles.size() == 1 && titles.titles[11] == "Eleven" && slurp(s / "mods.json") == before);

    // disable keeps the files and the entry, enable brings the same entry back
    CHECK(set_enabled(dir, { 11, 99 }, false, error));
    CHECK(!load(s / "mods.json").contains("11") && load(s / "mods_disabled.json")["11"]["title"] == "Eleven" && fs::exists(s / "mods/11/main.lua"));
    auto now = scanned(dir);
    CHECK(now[0].id == 11 && !now[0].enabled && now[0].title == "Eleven" && now[1].enabled);
    CHECK(set_enabled(dir, { 11 }, false, error) && load(s / "mods_disabled.json")["11"]["title"] == "Eleven"); // twice
    CHECK(set_enabled(dir, { 11 }, true, error));
    CHECK(load(s / "mods.json")["11"]["tags"] == "A,B" && !fs::exists(s / "mods_disabled.json") && scanned(dir)[0].enabled);

    // a new version of a disabled mod is enabled
    CHECK(set_enabled(dir, { 22 }, false, error));
    Job reimport{};
    const bool reimported = import_mods(find_sources({ steam.u8string() }, {}, 10), dir, reimport);
    if (!reimported) std::cerr << reimport.error << "\n";
    CHECK(reimported);
    CHECK(load(s / "mods.json").contains("22") && !fs::exists(s / "mods_disabled.json"));

    // delete moves the folders away
    CHECK(set_enabled(dir, { 44 }, false, error));
    CHECK(delete_mods(dir, { 22, 44 }, error));
    j = load(s / "mods.json");
    CHECK(!j.contains("22") && !j.contains("44") && j.contains("11") && !fs::exists(s / "mods/22") && !fs::exists(s / "mod_images/22"));
    CHECK(!fs::exists(s / "mods_backup") && !fs::exists(s / "mods_incoming") && !fs::exists(s / "mods_disabled.json"));
    CHECK(scanned(dir).size() == 1);

    // without mods.json the emu finds every folder, deleting doesn't create the file
    const std::string plain = (root / "plain").u8string() + "/";
    put(root / "plain/mods/5/a", "a");
    put(root / "plain/mods/6/b", "b");
    CHECK(delete_mods(plain, { 5 }, error) && !fs::exists(root / "plain/mods.json") && !fs::exists(root / "plain/mods/5"));
    // disabling has to create it, with the other mods in it
    CHECK(set_enabled(plain, { 6 }, false, error) && load(root / "plain/mods.json").empty() && !scanned(plain)[0].enabled);
}

// two players connected by queues
struct Net {
    struct Packet { uint64 from, to; Mod_Sync msg; };
    std::deque<Packet> queue{};
    std::map<uint64, Share *> peers{};
    std::function<bool(Packet &)> filter{}; // false = lost
    size_t max_queue = 0;

    Share::Send sender(uint64 from)
    {
        return [this, from](uint64 to, const Mod_Sync &m) {
            queue.push_back({ from, to, m });
            max_queue = std::max(max_queue, queue.size());
            return true;
        };
    }
    void pump(Share::Clock::time_point now)
    {
        for (auto &p : peers) p.second->run(now);
        while (queue.size()) {
            Packet p = std::move(queue.front());
            queue.pop_front();
            if (!filter || filter(p)) peers[p.to]->handle(p.from, p.msg, now);
        }
    }
};

static void test_share(const fs::path &root)
{
    const fs::path a = root / "a", b = root / "b";
    const std::string da = a.u8string() + "/", db = b.u8string() + "/";
    std::string big(1500000, '\0');
    for (size_t i = 0; i < big.size(); ++i) big[i] = (char)(i * 31 + i / 977);
    put(a / "mods/1/big.bin", big);
    put(a / "mods/1/empty.txt", "");
    put(a / "mods/1/sub/exact.bin", std::string(Share::CHUNK_SIZE, 'e'));
    put(a / "mods/1/zlast.txt", "");
    put(a / "mod_images/1/p.jpg", "jpg");
    put(a / "mods/2/x.txt", "two");
    put(a / "mods/3/empty.txt", "");
    put(a / "mods.json", R"({"1":{"title":"One","path":"mods/1"},"2":{"title":"Two"},"3":{"title":"Three"}})");
    put(b / "mods/2/x.txt", "old");
    put(a / "secret.txt", "secret");

    Net net{};
    Share sa(da, net.sender(1)), sb(db, net.sender(2));
    sa.set_appid(10);
    sb.set_appid(10);
    net.peers = { { 1, &sa }, { 2, &sb } };
    auto now = Share::Clock::now();
    auto view = [](Share &s, bool incoming) {
        for (auto &t : s.transfers()) if (t.incoming == incoming) return t;
        return Share::Transfer_View{};
    };

    // compare
    sb.request_list(1);
    Share::List_View list{};
    for (int i = 0; i < 500; ++i) {
        net.pump(now);
        sb.get_list(list);
        if (!list.waiting) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    auto mine = scanned(da);
    CHECK(list.mods.size() == 3 && list.mods[0].enabled);
    CHECK(!list.waiting && list.error.empty() && list.mods.size() == 3 && list.mods[0].title == "One" && list.mods[0].hash == mine[0].hash);

    // nothing moves before the friend accepts
    sa.offer(2, mine);
    net.pump(now);
    net.pump(now);
    CHECK(sb.take_new_offers() == std::vector<uint64>{ 1 } && sb.take_new_offers().empty());
    CHECK(view(sb, true).state == Share::State::Waiting && view(sb, true).mods.size() == 3 && !fs::exists(b / "mods/1"));

    sb.accept(1);
    net.max_queue = 0;
    net.pump(now);
    CHECK(view(sb, true).state == Share::State::Done && view(sa, false).state == Share::State::Done);
    CHECK(view(sb, true).done == view(sb, true).total && net.max_queue <= 10);
    Job received{};
    CHECK(scan(db, received, [](uint64) { return true; }) && !received.done); // hashed while receiving
    auto theirs = received.mods;
    CHECK(theirs.size() == 3);
    for (size_t i = 0; i < 3; ++i) CHECK(theirs[i].hash == mine[i].hash && theirs[i].enabled);
    CHECK(slurp(b / "mods/1/big.bin") == big && slurp(b / "mod_images/1/p.jpg") == "jpg" && !fs::exists(b / "mods_incoming"));
    CHECK(load(b / "mods.json")["1"]["title"] == "One" && !load(b / "mods.json")["1"].contains("path"));
    CHECK(slurp(b / "mods/2/x.txt") == "two" && !fs::exists(b / "mods_backup"));

    // an offer that is over can't be used to read files
    Mod_Sync req{};
    req.set_type(Mod_Sync::DATA_REQUEST);
    req.set_appid(10);
    req.set_mod_id(1);
    sa.handle(2, req, now);
    CHECK(net.queue.empty());

    auto restart = [&](const std::vector<Mod> &mods) {
        sa.cancel(2, false);
        sb.cancel(1, true);
        fs::remove_all(b);
        sa.offer(2, mods);
        net.pump(now);
        sb.accept(1);
    };

    // a lost chunk is fetched again after the timeout
    int n = 0;
    net.filter = [&n](Net::Packet &p) { return p.msg.type() != Mod_Sync::DATA || ++n != 5; };
    restart({ mine[0] });
    net.pump(now);
    CHECK(view(sb, true).state == Share::State::Running);
    net.pump(now += std::chrono::seconds(11));
    CHECK(view(sb, true).state == Share::State::Done && slurp(b / "mods/1/big.bin") == big);

    // changed data is never installed
    net.filter = [](Net::Packet &p) {
        if (p.msg.type() == Mod_Sync::DATA && p.msg.offset() == 0) (*p.msg.mutable_data())[0] ^= 1;
        return true;
    };
    restart({ mine[0] });
    net.pump(now);
    CHECK(view(sb, true).state == Share::State::Failed && view(sa, false).state == Share::State::Failed);
    CHECK(!fs::exists(b / "mods/1") && !fs::exists(b / "mods_incoming"));

    // a manifest that leaves the folder, even with a matching hash
    for (const char *path : { "../../evil.txt", "C:/evil.txt", "a\\..\\evil.txt" }) {
        std::vector<File_Entry> files{ { path, 3, mine[1].files[0].sha256 } };
        net.filter = [&](Net::Packet &p) {
            if (p.msg.type() == Mod_Sync::OFFER) {
                auto j = nlohmann::json::parse(p.msg.json());
                j[0]["hash"] = mod_hash(files);
                p.msg.set_json(j.dump());
            } else if (p.msg.type() == Mod_Sync::MANIFEST) {
                auto j = nlohmann::json::parse(p.msg.json());
                j["files"][0][0] = path;
                p.msg.set_json(j.dump());
            }
            return true;
        };
        restart({ mine[1] });
        net.pump(now);
        CHECK(view(sb, true).state == Share::State::Failed && !fs::exists(b / "evil.txt") && !fs::exists(root / "evil.txt") && !fs::exists(b / "mods/2"));
    }

    // silence ends the transfer on both sides
    net.filter = [](Net::Packet &p) { return p.msg.type() != Mod_Sync::DATA && p.msg.type() != Mod_Sync::END; };
    restart({ mine[0] });
    net.pump(now);
    for (int i = 0; i < 4; ++i) net.pump(now += std::chrono::seconds(11));
    CHECK(view(sb, true).state == Share::State::Failed && !fs::exists(b / "mods_incoming"));
    net.pump(now += std::chrono::seconds(61));
    CHECK(view(sa, false).state == Share::State::Failed);

    // a request answered by an offer of exactly these mods needs no second yes
    net.filter = {};
    sa.cancel(2, false);
    sb.cancel(1, true);
    fs::remove_all(b);
    sb.request_mods(1, { 2, 3, 77 });
    net.pump(now);
    auto reqs = sa.requests();
    CHECK(sa.take_new_requests() == std::vector<uint64>{ 2 } && reqs.size() == 1 && reqs[0].theirs && (reqs[0].mods == std::vector<uint64>{ 2, 3, 77 }));
    CHECK(sb.requests().size() == 1 && !sb.requests()[0].theirs && sb.requests()[0].error.empty());
    CHECK(sa.answer_request(2, { mine[1], mine[2] }) && sa.requests().empty() && !sa.answer_request(2, { mine[1] }));
    net.pump(now);
    net.pump(now);
    CHECK(view(sb, true).state == Share::State::Done && sb.requests().empty() && scanned(db).size() == 2);

    // an offer with more than was asked for has to be accepted
    sa.cancel(2, false);
    sb.cancel(1, true);
    sb.request_mods(1, { 2 });
    net.pump(now);
    CHECK(sa.answer_request(2, { mine[0], mine[1] }));
    net.pump(now);
    CHECK(view(sb, true).state == Share::State::Waiting && sb.requests().size() == 1);
    sb.cancel(1, true);
    sb.drop_request(1, false, "cancelled");
    net.pump(now);
    CHECK(sa.requests().empty() && view(sa, false).state == Share::State::Failed);

    // declined; an offer that claims to answer a declined request is not taken without asking
    sa.cancel(2, false);
    sb.request_mods(1, { 1 });
    net.pump(now);
    sa.drop_request(2, true, "declined");
    net.pump(now);
    CHECK(sb.requests().size() == 1 && sb.requests()[0].error == "declined");
    sb.drop_request(1, false, "cancelled");
    CHECK(sb.requests().empty());
    sb.request_mods(1, { 1 });
    sb.request_mods(1, { 2 }); // replaces the first one, the friend sees only the newest
    net.pump(now);
    CHECK(sa.requests().size() == 1 && (sa.requests()[0].mods == std::vector<uint64>{ 2 }));
    sb.friend_gone(1);
    CHECK(sb.requests()[0].error.size());
    sb.drop_request(1, false, "");

    // decline, and a friend who leaves
    net.filter = {};
    sa.cancel(2, false);
    sb.cancel(1, true);
    sa.offer(2, { mine[1] });
    net.pump(now);
    sb.cancel(1, true);
    net.pump(now);
    CHECK(sb.transfers().empty() && view(sa, false).state == Share::State::Failed && view(sa, false).error == "declined");
    sa.offer(2, { mine[1] });
    net.pump(now);
    sb.friend_gone(1);
    CHECK(sb.transfers().empty());

    // messages of another game are ignored
    Mod_Sync other{};
    other.set_type(Mod_Sync::OFFER);
    other.set_request_id(5);
    other.set_appid(11);
    other.set_json(nlohmann::json::array({ { { "id", 2 }, { "hash", mine[1].hash }, { "size", 3 } } }).dump());
    sb.handle(1, other, now);
    CHECK(sb.transfers().empty());
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::cerr << "usage: test_workshop_mods <folder that may be deleted> [appid mod_id]\n";
        return 2;
    }
    // non-ASCII on purpose
    const fs::path root = fs::u8path(argv[1]) / fs::u8path("mods_\xC3\xB6");
    fs::remove_all(root);
    fs::create_directories(root);

    test_helpers();
    test_hashes(root / "hashes");
    test_files(root / "files");
    test_share(root / "share");

    if (argc > 3) {
        curl_global_init(CURL_GLOBAL_ALL);
        const uint32 appid = (uint32)std::stoul(argv[2]);
        const uint64 id = parse_id(argv[3]);
        const std::string dir = (root / "live").u8string() + "/";
        std::string error{};
        CHECK(create_structure(dir, id, error));
        Job job{};
        if (!update_details({ id }, appid, dir, gbe_achgen::curl_http_post(), gbe_achgen::curl_http_get(), job)) {
            std::cerr << "live: " << job.error << "\n";
            return 1;
        }
        auto e = load(root / "live/mods.json")[std::to_string(id)];
        std::cout << "live: " << e["title"] << " tags " << e["tags"] << " preview " << e.value("preview_filename", "none") << "\n";
        for (const auto &d : steam_workshop_dirs(appid, argc > 4 ? argv[4] : "")) std::cout << "steam: " << d << ", " << find_sources({ d }, "", appid).size() << " mods\n";
    }
    std::cout << "OK\n";
    return 0;
}
