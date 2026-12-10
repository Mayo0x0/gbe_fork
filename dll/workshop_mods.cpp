/* This file is part of the Goldberg Emulator

   The Goldberg Emulator is free software; you can redistribute it and/or
   modify it under the terms of the GNU Lesser General Public
   License as published by the Free Software Foundation; either
   version 3 of the License, or (at your option) any later version.

   The Goldberg Emulator is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Lesser General Public License for more details.

   You should have received a copy of the GNU Lesser General Public
   License along with the Goldberg Emulator; if not, see
   <http://www.gnu.org/licenses/>.  */

#include "dll/workshop_mods.h"
#include <ctime>

#if defined(__WINDOWS__)
    #pragma warning(push, 0)
    #include "mbedtls/sha256.h"
    #pragma warning(pop)
#else
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wall"
    #include "mbedtls/sha256.h"
    #pragma GCC diagnostic pop
#endif

namespace gbe_mods {

namespace fs = std::filesystem;

static constexpr size_t COPY_BUFFER = 1024 * 1024;
static constexpr size_t MAX_RESPONSE_SIZE = 16 * 1024 * 1024;
static constexpr size_t MAX_PREVIEW_SIZE = 16 * 1024 * 1024;
static constexpr size_t DETAILS_PER_REQUEST = 50;
static const char DETAILS_URL[] = "https://api.steampowered.com/ISteamRemoteStorage/GetPublishedFileDetails/v1/";
static const char CANCELLED[] = "cancelled";

// ---------------------------------------------------------------- helpers

void start(const std::shared_ptr<Job> &job, std::function<bool(Job &)> work)
{
    std::thread([job, work = std::move(work)]() {
        try {
            job->ok = work(*job);
        } catch (const std::exception &e) { // e.g. file names that can't be converted to utf-8
            job->ok = false;
            job->error = e.what();
        }
        job->finished = true;
    }).detach();
}

struct Sha256::Ctx { mbedtls_sha256_context c{}; };

Sha256::Sha256() : ctx(std::make_unique<Ctx>())
{
    mbedtls_sha256_init(&ctx->c);
    mbedtls_sha256_starts(&ctx->c, 0);
}

Sha256::~Sha256()
{
    mbedtls_sha256_free(&ctx->c);
}

void Sha256::update(const void *data, size_t size)
{
    if (size) mbedtls_sha256_update(&ctx->c, (const unsigned char *)data, size);
}

std::string Sha256::hex()
{
    static const char digits[] = "0123456789abcdef";
    unsigned char hash[32]{};
    mbedtls_sha256_finish(&ctx->c, hash);
    std::string out{};
    for (unsigned char b : hash) {
        out += digits[b >> 4];
        out += digits[b & 15];
    }
    return out;
}

uint64 parse_id(const std::string &name)
{
    if (name.empty() || name.size() > 20 || name[0] == '0') return 0;
    uint64 id = 0;
    for (char c : name) {
        if (c < '0' || c > '9') return 0;
        const uint64 digit = (uint64)(c - '0');
        if (id > (UINT64_MAX - digit) / 10) return 0;
        id = id * 10 + digit;
    }
    return id;
}

bool safe_path(const std::string &path)
{
    if (path.empty() || path.size() > 1024) return false;
    size_t start = 0;
    while (start <= path.size()) {
        const size_t end = std::min(path.find('/', start), path.size());
        const std::string part = path.substr(start, end - start);
        // also rejects "." and "..", Windows drops trailing dots and spaces
        if (part.empty() || part.back() == '.' || part.back() == ' ') return false;
        for (unsigned char c : part) {
            if (c < 0x20 || strchr("\\:*?\"<>|", c)) return false;
        }
        std::string base = common_helpers::to_upper(part.substr(0, part.find('.')));
        while (base.size() && base.back() == ' ') base.pop_back();
        if (base == "CON" || base == "PRN" || base == "AUX" || base == "NUL" || base == "CONIN$" || base == "CONOUT$") return false;
        if (base.size() == 4 && (base.compare(0, 3, "COM") == 0 || base.compare(0, 3, "LPT") == 0) && base[3] >= '0' && base[3] <= '9') return false;
        start = end + 1;
    }
    try {
        (void)fs::u8path(path).native(); // throws on invalid utf-8 on Windows
    } catch (...) {
        return false;
    }
    return true;
}

nlohmann::json clean_entry(const nlohmann::json &entry)
{
    static const char *const strings[] = { "title", "description", "tags", "metadata", "min_game_branch", "max_game_branch" };
    static const char *const files[] = { "primary_filename", "preview_filename" };
    static const char *const numbers[] = { "steam_id_owner", "time_created", "time_updated", "time_added", "upvotes", "downvotes", "num_children" };
    nlohmann::json out = nlohmann::json::object();
    if (!entry.is_object()) return out;
    for (auto k : strings) if (entry.contains(k) && entry[k].is_string()) out[k] = entry[k];
    for (auto k : files) if (entry.contains(k) && entry[k].is_string() && safe_path(entry[k].get<std::string>())) out[k] = entry[k];
    for (auto k : numbers) if (entry.contains(k) && entry[k].is_number_unsigned()) out[k] = entry[k];
    if (entry.contains("score") && entry["score"].is_number()) out["score"] = entry["score"];
    return out;
}

std::string mod_hash(const std::vector<File_Entry> &files)
{
    std::vector<const File_Entry *> sorted{};
    for (const auto &f : files) sorted.push_back(&f);
    std::sort(sorted.begin(), sorted.end(), [](const File_Entry *a, const File_Entry *b) { return a->path < b->path; });
    Sha256 sha{};
    for (auto f : sorted) {
        const std::string line = f->path + "\n" + std::to_string(f->size) + "\n" + f->sha256 + "\n";
        sha.update(line.data(), line.size());
    }
    return sha.hex();
}

std::string time_stamp()
{
    char buf[32]{};
    std::time_t now = std::time(nullptr);
    std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", std::localtime(&now));
    return buf;
}

static fs::path mod_path(const std::string &settings_dir, uint64 id)
{
    return fs::u8path(settings_dir) / "mods" / std::to_string(id);
}

static fs::path image_path(const std::string &settings_dir, uint64 id)
{
    return fs::u8path(settings_dir) / "mod_images" / std::to_string(id);
}

static bool read_file(const fs::path &path, std::string &out)
{
    std::ifstream f(path, std::ios::binary);
    if (!f.is_open()) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return !f.bad();
}

static bool write_file(const fs::path &path, const std::string &data, std::string &error)
{
    std::error_code ec{};
    fs::create_directories(path.parent_path(), ec);
    fs::path tmp = path;
    tmp += ".tmp";
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f.write(data.data(), (std::streamsize)data.size());
    f.close();
    if (f.fail()) {
        error = "can't write " + tmp.u8string();
        fs::remove(tmp, ec);
        return false;
    }
    fs::rename(tmp, path, ec);
    if (ec) {
        error = "can't write " + path.u8string() + ": " + ec.message();
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

// regular files below dir (links are not followed), sorted; a missing folder is an empty list
static bool list_files(const fs::path &dir, std::vector<File_Entry> &files, std::string &error)
{
    files.clear();
    std::error_code ec{};
    if (!fs::is_directory(dir, ec)) return true;
    fs::recursive_directory_iterator it(dir, ec), end{};
    for (; !ec && it != end; it.increment(ec)) {
        std::error_code fec{};
        if (it->is_symlink(fec) || !it->is_regular_file(fec)) continue;
        File_Entry f{};
        f.path = it->path().lexically_relative(dir).generic_u8string();
        f.size = (uint64)it->file_size(fec);
        if (fec) {
            error = "can't read " + it->path().u8string() + ": " + fec.message();
            return false;
        }
        files.push_back(std::move(f));
    }
    if (ec) {
        error = "can't read " + dir.u8string() + ": " + ec.message();
        return false;
    }
    std::sort(files.begin(), files.end(), [](const File_Entry &a, const File_Entry &b) { return a.path < b.path; });
    return true;
}

// hashes one file, copies it at the same time when dest is set
static bool process_file(const fs::path &src, const fs::path *dest, std::string &sha256, Job &job)
{
    std::ifstream in(src, std::ios::binary);
    if (!in.is_open()) {
        job.error = "can't read " + src.u8string();
        return false;
    }
    std::ofstream out{};
    if (dest) {
        std::error_code ec{};
        fs::create_directories(dest->parent_path(), ec);
        out.open(*dest, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            job.error = "can't write " + dest->u8string();
            return false;
        }
    }
    std::vector<char> buf(COPY_BUFFER);
    Sha256 sha{};
    while (in) {
        if (job.cancel) {
            job.error = CANCELLED;
            return false;
        }
        in.read(buf.data(), (std::streamsize)buf.size());
        const size_t n = (size_t)in.gcount();
        sha.update(buf.data(), n);
        if (dest) out.write(buf.data(), (std::streamsize)n);
        job.done += n;
    }
    if (in.bad()) {
        job.error = "can't read " + src.u8string();
        return false;
    }
    if (dest) {
        out.close();
        if (out.fail()) {
            job.error = "can't write " + dest->u8string();
            return false;
        }
    }
    sha256 = sha.hex();
    return true;
}

struct Known_Hash {
    uint64 size = 0;
    int64 time = 0; // last write time, only compared for equality
    std::string sha256{};
};
static std::mutex known_mutex{};
// settings_dir -> path below it -> hash, loaded from mods_hashes.json on first use
static std::map<std::string, std::map<std::string, Known_Hash>> known_hashes{};
static const char HASHES_FILE[] = "mods_hashes.json";

// known_mutex is held
static std::map<std::string, Known_Hash>& known_for(const std::string &settings_dir)
{
    auto it = known_hashes.find(settings_dir);
    if (it != known_hashes.end()) return it->second;
    auto &known = known_hashes[settings_dir];
    std::string text{};
    if (!read_file(fs::u8path(settings_dir) / HASHES_FILE, text)) return known;
    const auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object()) return known;
    for (auto e = j.begin(); e != j.end(); ++e) {
        const auto &v = e.value();
        if (!v.is_array() || v.size() != 3 || !v[0].is_number_unsigned() || !v[1].is_number_integer() || !v[2].is_string()) continue;
        known[e.key()] = Known_Hash{ v[0].get<uint64>(), v[1].get<int64>(), v[2].get<std::string>() };
    }
    return known;
}

// known_mutex is held; the file only saves time, so a failed write doesn't matter
static void save_known(const std::string &settings_dir)
{
    auto j = nlohmann::json::object();
    for (const auto &k : known_for(settings_dir)) j[k.first] = { k.second.size, k.second.time, k.second.sha256 };
    std::string ignored{};
    write_file(fs::u8path(settings_dir) / HASHES_FILE, j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace), ignored);
}

static bool write_time(const fs::path &path, int64 &time)
{
    std::error_code ec{};
    time = (int64)fs::last_write_time(path, ec).time_since_epoch().count();
    return !ec;
}

static std::string known_key(const char *folder, uint64 id, const std::string &path)
{
    return std::string(folder) + "/" + std::to_string(id) + "/" + path;
}

// fills in the hashes that are still valid, returns the number of bytes without one
static uint64 use_known(const std::string &settings_dir, const char *folder, uint64 id, std::vector<File_Entry> &files)
{
    std::lock_guard lock(known_mutex);
    const auto &known = known_for(settings_dir);
    uint64 missing = 0;
    for (auto &f : files) {
        const std::string key = known_key(folder, id, f.path);
        const auto k = known.find(key);
        int64 time = 0;
        if (k != known.end() && k->second.size == f.size && write_time(fs::u8path(settings_dir) / fs::u8path(key), time) && k->second.time == time) {
            f.sha256 = k->second.sha256;
        } else {
            missing += f.size;
        }
    }
    return missing;
}

static bool hash_missing(const std::string &settings_dir, const char *folder, uint64 id, std::vector<File_Entry> &files, Job &job)
{
    for (auto &f : files) {
        if (f.sha256.size()) continue;
        const std::string key = known_key(folder, id, f.path);
        const fs::path path = fs::u8path(settings_dir) / fs::u8path(key);
        int64 time = 0;
        const bool has_time = write_time(path, time); // before reading, a change meanwhile must not go unnoticed
        if (!process_file(path, nullptr, f.sha256, job)) {
            f.sha256.clear();
            return false;
        }
        if (!has_time) continue;
        std::lock_guard lock(known_mutex);
        known_for(settings_dir)[key] = Known_Hash{ f.size, time, f.sha256 };
    }
    return true;
}

void remember_hashes(const std::string &settings_dir, uint64 id, const std::vector<File_Entry> &files, const std::vector<File_Entry> &images)
{
    std::lock_guard lock(known_mutex);
    auto &known = known_for(settings_dir);
    auto add = [&](const char *folder, const std::vector<File_Entry> &list) {
        for (const auto &f : list) {
            const std::string key = known_key(folder, id, f.path);
            int64 time = 0;
            if (write_time(fs::u8path(settings_dir) / fs::u8path(key), time)) known[key] = Known_Hash{ f.size, time, f.sha256 };
        }
    };
    add("mods", files);
    add("mod_images", images);
    save_known(settings_dir);
}

static uint64 sum_size(const std::vector<File_Entry> &files)
{
    uint64 n = 0;
    for (const auto &f : files) n += f.size;
    return n;
}

// ids of the <dir>/<id>/ folders
static std::vector<uint64> id_folders(const fs::path &dir)
{
    std::vector<uint64> ids{};
    std::error_code ec{};
    for (fs::directory_iterator it(dir, ec), end{}; !ec && it != end; it.increment(ec)) {
        std::error_code dec{};
        const uint64 id = it->is_directory(dec) ? parse_id(it->path().filename().u8string()) : 0;
        if (id) ids.push_back(id);
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

bool enough_space(const std::string &dir, uint64 needed, std::string &error)
{
    std::error_code ec{};
    const fs::path path = fs::u8path(dir);
    fs::create_directories(path, ec);
    const auto space = fs::space(path, ec);
    if (ec || space.available >= needed) return true;
    error = "not enough disk space in " + dir;
    return false;
}

// ---------------------------------------------------------------- mods.json

// missing file: ok with exists=false; a broken file is an error, it must not be overwritten
static bool load_mods_json(const fs::path &path, nlohmann::json &mods, bool &exists, std::string &error)
{
    mods = nlohmann::json::object();
    std::error_code ec{};
    exists = fs::exists(path, ec);
    if (!exists) return true;
    std::string text{};
    if (!read_file(path, text)) {
        error = "can't read " + path.u8string();
        return false;
    }
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
    auto j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object()) {
        error = path.u8string() + " is not valid, please fix or delete it first";
        return false;
    }
    mods = std::move(j);
    return true;
}

static std::string first_top_level_file(const fs::path &dir)
{
    std::vector<std::string> names{};
    std::error_code ec{};
    for (fs::directory_iterator it(dir, ec), end{}; !ec && it != end; it.increment(ec)) {
        std::error_code fec{};
        if (it->is_regular_file(fec)) names.push_back(it->path().filename().u8string());
    }
    return names.empty() ? std::string() : *std::min_element(names.begin(), names.end());
}

// title and file names, the emu detects these itself only without a mods.json
static void fill_entry(nlohmann::json &e, uint64 id, const std::string &settings_dir)
{
    if (!e.is_object()) e = nlohmann::json::object();
    if (!e.contains("title")) e["title"] = std::to_string(id);
    if (!e.contains("primary_filename") && !e.contains("path")) {
        const auto name = first_top_level_file(mod_path(settings_dir, id));
        if (name.size()) e["primary_filename"] = name;
    }
    if (!e.contains("preview_filename")) {
        const auto name = first_top_level_file(image_path(settings_dir, id));
        if (name.size()) e["preview_filename"] = name;
    }
}

// loads mods.json for a change; without the file, all folders are listed
// because the emu only loads the listed mods once the file exists
static bool edit_mods_json(const std::string &settings_dir, const std::set<uint64> &skip,
    nlohmann::json &mods, bool &exists, std::string &error)
{
    if (!load_mods_json(fs::u8path(settings_dir) / "mods.json", mods, exists, error)) return false;
    if (!exists) {
        // the emu stops looking for mod folders once mods.json exists, so list the ones it found so far
        for (auto id : id_folders(fs::u8path(settings_dir) / "mods")) {
            if (!skip.count(id)) fill_entry(mods[std::to_string(id)], id, settings_dir);
        }
    }
    return true;
}

static bool save_json(const fs::path &path, const nlohmann::json &j, std::string &error)
{
    return write_file(path, j.dump(4, ' ', false, nlohmann::json::error_handler_t::replace), error);
}

// mods_disabled.json, a missing or broken file is empty
static nlohmann::json load_disabled(const std::string &settings_dir)
{
    nlohmann::json disabled{};
    bool exists = false;
    std::string ignored{};
    if (!load_mods_json(fs::u8path(settings_dir) / "mods_disabled.json", disabled, exists, ignored)) disabled = nlohmann::json::object();
    return disabled;
}

static bool save_disabled(const std::string &settings_dir, const nlohmann::json &disabled, std::string &error)
{
    const fs::path path = fs::u8path(settings_dir) / "mods_disabled.json";
    if (disabled.size()) return save_json(path, disabled, error);
    std::error_code ec{};
    fs::remove(path, ec);
    return true;
}

// merges the new fields into mods.json, everything else in the file stays. files_changed: the mods were replaced
static bool update_mods_json(const std::map<uint64, nlohmann::json> &entries, bool files_changed,
    const std::string &settings_dir, std::string &error)
{
    nlohmann::json mods{};
    bool exists = false;
    std::set<uint64> skip{};
    for (const auto &kv : entries) skip.insert(kv.first);
    if (!edit_mods_json(settings_dir, skip, mods, exists, error)) return false;

    for (const auto &kv : entries) {
        auto &e = mods[std::to_string(kv.first)];
        if (!e.is_object()) e = nlohmann::json::object();
        if (files_changed) {
            // these describe the replaced files, "path" would point away from mods/<id>
            for (auto k : { "path", "primary_filename", "primary_filesize", "preview_filename", "preview_filesize", "preview_url", "total_files_sizes" }) e.erase(k);
        }
        for (auto f = kv.second.begin(); f != kv.second.end(); ++f) e[f.key()] = f.value();

        if (files_changed) {
            auto drop_missing = [&e](const char *key, const fs::path &dir) {
                std::error_code ec{};
                if (e.contains(key) && !fs::is_regular_file(dir / fs::u8path(e[key].get<std::string>()), ec)) e.erase(key);
            };
            drop_missing("primary_filename", mod_path(settings_dir, kv.first));
            drop_missing("preview_filename", image_path(settings_dir, kv.first));

            std::vector<File_Entry> files{};
            if (!list_files(mod_path(settings_dir, kv.first), files, error)) return false;
            e["total_files_sizes"] = sum_size(files);
        }
        fill_entry(e, kv.first, settings_dir);
    }
    return save_json(fs::u8path(settings_dir) / "mods.json", mods, error);
}

bool set_enabled(const std::string &settings_dir, const std::vector<uint64> &ids, bool enabled, std::string &error)
{
    nlohmann::json mods{}, disabled = load_disabled(settings_dir);
    bool exists = false;
    if (!edit_mods_json(settings_dir, {}, mods, exists, error)) return false;
    for (auto id : ids) {
        const std::string key = std::to_string(id);
        if (enabled) {
            auto e = disabled.contains(key) ? disabled[key] : nlohmann::json::object();
            if (!mods.contains(key)) {
                fill_entry(e, id, settings_dir);
                mods[key] = e;
            }
            disabled.erase(key);
        } else if (mods.contains(key)) {
            disabled[key] = mods[key];
            mods.erase(key);
        }
    }
    // the entries are only in mods_disabled.json for a moment, a crash in between can only lose text
    return save_disabled(settings_dir, disabled, error) && save_json(fs::u8path(settings_dir) / "mods.json", mods, error);
}

bool delete_mods(const std::string &settings_dir, const std::vector<uint64> &ids, std::string &error)
{
    nlohmann::json mods{}, disabled = load_disabled(settings_dir);
    bool exists = false;
    // read before anything moves, a broken mods.json stops the deletion
    if (!edit_mods_json(settings_dir, std::set<uint64>(ids.begin(), ids.end()), mods, exists, error)) return false;

    std::vector<uint64> moved{};
    bool ok = true;
    for (auto id : ids) {
        // moved out of the way first, so a file that is in use can't leave half a mod behind
        const fs::path trash = fs::u8path(staging_dir(settings_dir, id) + "_delete");
        std::error_code ec{};
        fs::remove_all(trash, ec);
        for (const auto &dir : { mod_path(settings_dir, id), image_path(settings_dir, id) }) {
            if (!fs::exists(dir, ec)) continue;
            fs::create_directories(trash, ec);
            fs::rename(dir, trash / dir.parent_path().filename(), ec);
            if (ec) {
                error = "can't delete " + dir.u8string() + " (in use by the game?): " + ec.message();
                ok = false;
                break;
            }
        }
        if (!ok) break;
        moved.push_back(id);
        mods.erase(std::to_string(id));
        disabled.erase(std::to_string(id));
    }
    // the moved mods are gone for the emu either way, so the json files follow them
    ok = save_disabled(settings_dir, disabled, error) && (!exists || save_json(fs::u8path(settings_dir) / "mods.json", mods, error)) && ok;
    for (auto id : moved) {
        std::error_code ec{};
        fs::remove_all(fs::u8path(staging_dir(settings_dir, id) + "_delete"), ec);
    }
    std::error_code ec{};
    fs::remove(fs::u8path(settings_dir) / "mods_incoming", ec); // only works when it is empty
    return ok;
}

// ---------------------------------------------------------------- scan

bool scan(const std::string &settings_dir, Job &job, const std::function<bool(uint64 id)> &want_hash)
{
    nlohmann::json mods_json{};
    bool exists = false;
    std::string ignored{};
    // a broken mods.json makes the emu detect the folders, same here
    if (!load_mods_json(fs::u8path(settings_dir) / "mods.json", mods_json, exists, ignored)) exists = false;

    const nlohmann::json disabled = load_disabled(settings_dir);
    std::vector<Mod> mods{};
    uint64 missing = 0;
    for (auto id : id_folders(fs::u8path(settings_dir) / "mods")) {
        Mod m{};
        m.id = id;
        if (!list_files(mod_path(settings_dir, id), m.files, job.error)) return false;
        if (!list_files(image_path(settings_dir, id), m.images, job.error)) return false;
        m.size = sum_size(m.files);
        m.file_count = (uint32)m.files.size();
        const uint64 unknown = use_known(settings_dir, "mods", id, m.files) + use_known(settings_dir, "mod_images", id, m.images);
        if (want_hash(id)) missing += unknown;
        const std::string key = std::to_string(id);
        m.enabled = !exists || mods_json.contains(key);
        if (mods_json.contains(key)) m.entry = clean_entry(mods_json[key]);
        else if (disabled.contains(key)) m.entry = clean_entry(disabled[key]);
        m.title = m.entry.value("title", key);
        mods.push_back(std::move(m));
    }

    job.total = missing;
    bool ok = true;
    for (auto &m : mods) {
        ok = ok && (!want_hash(m.id) || (hash_missing(settings_dir, "mods", m.id, m.files, job) && hash_missing(settings_dir, "mod_images", m.id, m.images, job)));
        auto hashed = [](const File_Entry &f) { return f.sha256.size() > 0; };
        if (std::all_of(m.files.begin(), m.files.end(), hashed) && std::all_of(m.images.begin(), m.images.end(), hashed)) m.hash = mod_hash(m.files);
    }

    if (job.done) {
        // also after a cancel; files that are gone are dropped
        std::set<std::string> keys{};
        for (const auto &m : mods) {
            for (const auto &f : m.files) keys.insert(known_key("mods", m.id, f.path));
            for (const auto &f : m.images) keys.insert(known_key("mod_images", m.id, f.path));
        }
        std::lock_guard lock(known_mutex);
        auto &known = known_for(settings_dir);
        for (auto k = known.begin(); k != known.end();) k = keys.count(k->first) ? std::next(k) : known.erase(k);
        save_known(settings_dir);
    }
    job.mods = std::move(mods);
    return ok;
}

// ---------------------------------------------------------------- create, install

bool create_structure(const std::string &settings_dir, uint64 id, std::string &error)
{
    std::vector<fs::path> dirs{ fs::u8path(settings_dir) / "mods", fs::u8path(settings_dir) / "mod_images" };
    if (id) {
        dirs.push_back(mod_path(settings_dir, id));
        dirs.push_back(image_path(settings_dir, id));
    }
    for (const auto &d : dirs) {
        std::error_code ec{};
        fs::create_directories(d, ec);
        if (ec) {
            error = "can't create " + d.u8string() + ": " + ec.message();
            return false;
        }
    }
    return !id || update_mods_json({ { id, nlohmann::json::object() } }, false, settings_dir, error);
}

std::string staging_dir(const std::string &settings_dir, uint64 id)
{
    return (fs::u8path(settings_dir) / "mods_incoming" / std::to_string(id)).u8string();
}

bool install_staged(uint64 id, const nlohmann::json &entry, const std::string &settings_dir, std::string &error)
{
    struct Move {
        fs::path from, to, old;
        bool replaced = false, moved = false;
    };
    const fs::path staged = fs::u8path(staging_dir(settings_dir, id));
    const fs::path old = fs::u8path(staging_dir(settings_dir, id) + "_old"); // the replaced version until all went well
    Move moves[2]{};
    moves[0].from = staged / "mod";
    moves[0].to = mod_path(settings_dir, id);
    moves[0].old = old / "mod";
    moves[1].from = staged / "image";
    moves[1].to = image_path(settings_dir, id);
    moves[1].old = old / "image";

    // all on one drive, so these are renames that can be undone
    auto roll_back = [&moves]() {
        for (auto &m : moves) {
            std::error_code ec{};
            if (m.moved) fs::rename(m.to, m.from, ec);
            if (m.replaced) fs::rename(m.old, m.to, ec);
        }
    };

    std::error_code ec{};
    fs::remove_all(old, ec); // left over from a crash
    for (auto &m : moves) {
        if (!fs::is_directory(m.from, ec)) continue;
        if (fs::exists(m.to, ec)) {
            fs::create_directories(old, ec);
            fs::rename(m.to, m.old, ec);
            if (ec) {
                error = "can't replace " + m.to.u8string() + " (in use by the game?): " + ec.message();
                roll_back();
                return false;
            }
            m.replaced = true;
        }
        fs::create_directories(m.to.parent_path(), ec);
        fs::rename(m.from, m.to, ec);
        if (ec) {
            error = "can't create " + m.to.u8string() + ": " + ec.message();
            roll_back();
            return false;
        }
        m.moved = true;
    }
    if (!update_mods_json({ { id, clean_entry(entry) } }, true, settings_dir, error)) {
        roll_back();
        return false;
    }
    // a new version of a disabled mod is enabled again
    nlohmann::json disabled = load_disabled(settings_dir);
    std::string ignored{};
    if (disabled.erase(std::to_string(id))) save_disabled(settings_dir, disabled, ignored);
    fs::remove_all(staged, ec);
    fs::remove_all(old, ec);
    fs::remove(staged.parent_path(), ec); // mods_incoming, only works when it is empty
    return true;
}

// ---------------------------------------------------------------- import sources

std::vector<std::string> parse_library_folders(const std::string &vdf)
{
    std::vector<std::string> out{}, tokens{};
    for (size_t i = 0; i < vdf.size(); ++i) {
        if (vdf[i] == '{' || vdf[i] == '}') tokens.clear();
        if (vdf[i] != '"') continue;
        std::string t{};
        for (++i; i < vdf.size() && vdf[i] != '"'; ++i) {
            if (vdf[i] == '\\' && i + 1 < vdf.size()) ++i;
            t += vdf[i];
        }
        tokens.push_back(t);
        if (tokens.size() == 2) {
            if (tokens[0] == "path" && t.size()) out.push_back(t);
            tokens.clear();
        }
    }
    return out;
}

std::vector<std::string> steam_workshop_dirs(uint32 appid, const std::string &game_dir)
{
    std::vector<fs::path> roots{};
    // a game in <library>/steamapps/common/<game>/... shows where its library is
    for (fs::path p = fs::u8path(game_dir); p.has_relative_path(); p = p.parent_path()) {
        if (common_helpers::to_lower(p.filename().u8string()) == "steamapps") roots.push_back(p.parent_path());
    }
#if defined(__WINDOWS__)
    auto add_registry = [&roots](HKEY root, const wchar_t *name, REGSAM view) {
        HKEY key{};
        if (RegOpenKeyExW(root, L"Software\\Valve\\Steam", 0, KEY_QUERY_VALUE | view, &key) != ERROR_SUCCESS) return;
        wchar_t buf[1024]{};
        DWORD size = sizeof(buf) - sizeof(wchar_t), type = 0;
        if (RegQueryValueExW(key, name, nullptr, &type, (LPBYTE)buf, &size) == ERROR_SUCCESS && type == REG_SZ && buf[0]) roots.emplace_back(buf);
        RegCloseKey(key);
    };
    // ColdClientLoader points SteamPath to its own folder, InstallPath still has the real one
    add_registry(HKEY_CURRENT_USER, L"SteamPath", 0);
    add_registry(HKEY_LOCAL_MACHINE, L"InstallPath", KEY_WOW64_32KEY);
#else
    if (const char *home = std::getenv("HOME")) {
        roots.push_back(fs::u8path(home) / ".steam" / "steam");
        roots.push_back(fs::u8path(home) / ".local" / "share" / "Steam");
    }
#endif
    std::vector<fs::path> libraries = roots;
    for (const auto &r : roots) {
        std::string vdf{};
        if (!read_file(r / "steamapps" / "libraryfolders.vdf", vdf)) continue;
        for (const auto &p : parse_library_folders(vdf)) {
            try {
                libraries.push_back(fs::u8path(p));
            } catch (...) {}
        }
    }

    std::vector<std::string> out{};
    std::set<fs::path> seen{};
    for (const auto &l : libraries) {
        std::error_code ec{};
        const fs::path dir = fs::canonical(l / "steamapps" / "workshop" / "content" / std::to_string(appid), ec);
        if (!ec && fs::is_directory(dir, ec) && seen.insert(dir).second) out.push_back(dir.u8string());
    }
    return out;
}

std::vector<Source> find_sources(const std::vector<std::string> &workshop_dirs, const std::string &import_dir, uint32 appid)
{
    std::vector<Source> out{};
    auto add_plain = [&out](const fs::path &dir, bool from_steam) {
        for (auto id : id_folders(dir)) {
            Source s{};
            s.id = id;
            s.from_steam = from_steam;
            s.dir = (dir / std::to_string(id)).u8string();
            s.origin = from_steam ? std::string("Steam") : std::to_string(id);
            out.push_back(std::move(s));
        }
    };
    const fs::path imports = fs::u8path(import_dir);
    for (const auto &w : workshop_dirs) add_plain(fs::u8path(w), true);
    add_plain(imports, false);

    std::vector<fs::path> exports{};
    std::error_code ec{};
    for (fs::directory_iterator it(imports, ec), end{}; !ec && it != end; it.increment(ec)) {
        std::error_code dec{};
        if (!parse_id(it->path().filename().u8string()) && fs::is_directory(it->path() / "mods", dec)) exports.push_back(it->path());
    }
    std::sort(exports.begin(), exports.end());
    for (const auto &dir : exports) {
        nlohmann::json mods{}, hashes = nlohmann::json::object();
        bool exists = false;
        std::string ignored{}, text{};
        load_mods_json(dir / "mods.json", mods, exists, ignored);
        if (read_file(dir / "manifest.json", text)) {
            auto manifest = nlohmann::json::parse(text, nullptr, false);
            if (manifest.is_object()) {
                if (manifest.contains("appid") && manifest["appid"] != appid) continue;
                if (manifest.contains("mods") && manifest["mods"].is_object()) hashes = manifest["mods"];
            }
        }
        for (auto id : id_folders(dir / "mods")) {
            const std::string key = std::to_string(id);
            Source s{};
            s.id = id;
            s.dir = (dir / "mods" / key).u8string();
            s.images_dir = (dir / "mod_images" / key).u8string();
            s.origin = dir.filename().u8string();
            if (hashes.contains(key) && hashes[key].is_string()) s.hash = hashes[key].get<std::string>();
            if (mods.contains(key)) s.entry = clean_entry(mods[key]);
            out.push_back(std::move(s));
        }
    }
    return out;
}

// ---------------------------------------------------------------- import, export

static bool copy_files(const fs::path &from, const fs::path &to, std::vector<File_Entry> &files, Job &job)
{
    for (auto &f : files) {
        const fs::path dest = to / fs::u8path(f.path);
        if (!process_file(from / fs::u8path(f.path), &dest, f.sha256, job)) return false;
    }
    return true;
}

bool import_mods(const std::vector<Source> &sources, const std::string &settings_dir, Job &job)
{
    std::vector<std::vector<File_Entry>> files(sources.size()), images(sources.size());
    uint64 total = 0;
    for (size_t i = 0; i < sources.size(); ++i) {
        const auto &s = sources[i];
        if (!list_files(fs::u8path(s.dir), files[i], job.error)) return false;
        if (s.images_dir.size() && !list_files(fs::u8path(s.images_dir), images[i], job.error)) return false;
        if (files[i].empty()) {
            job.error = s.dir + " is empty";
            return false;
        }
        total += sum_size(files[i]) + sum_size(images[i]);
    }
    job.total = total;
    if (!enough_space(settings_dir, total, job.error)) return false;

    for (size_t i = 0; i < sources.size(); ++i) {
        const auto &s = sources[i];
        const fs::path staged = fs::u8path(staging_dir(settings_dir, s.id));
        std::error_code ec{};
        fs::remove_all(staged, ec);
        bool ok = copy_files(fs::u8path(s.dir), staged / "mod", files[i], job) &&
            copy_files(fs::u8path(s.images_dir), staged / "image", images[i], job);
        if (ok && s.hash.size() && mod_hash(files[i]) != s.hash) {
            job.error = "mod " + std::to_string(s.id) + " does not match its hash in manifest.json";
            ok = false;
        }
        if (ok) ok = install_staged(s.id, s.entry, settings_dir, job.error);
        if (!ok) {
            fs::remove_all(staged, ec);
            return false;
        }
        remember_hashes(settings_dir, s.id, files[i], images[i]);
        ++job.count;
    }
    return true;
}

bool export_mods(const std::vector<uint64> &ids, uint32 appid, const std::string &settings_dir, const std::string &export_dir, Job &job)
{
    std::vector<std::vector<File_Entry>> files(ids.size()), images(ids.size());
    uint64 total = 0;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (!list_files(mod_path(settings_dir, ids[i]), files[i], job.error)) return false;
        if (!list_files(image_path(settings_dir, ids[i]), images[i], job.error)) return false;
        total += sum_size(files[i]) + sum_size(images[i]);
    }
    job.total = total;
    if (!enough_space(export_dir, total, job.error)) return false;

    nlohmann::json mods_json{}, out_json = nlohmann::json::object();
    nlohmann::json manifest = { { "appid", appid }, { "created", common_helpers::get_utc_time() }, { "mods", nlohmann::json::object() } };
    bool exists = false;
    std::string ignored{};
    load_mods_json(fs::u8path(settings_dir) / "mods.json", mods_json, exists, ignored);

    const fs::path out = fs::u8path(export_dir) / ("gbe_mods_" + std::to_string(appid) + "_" + time_stamp());
    const std::string out_dir = out.u8string();
    std::error_code ec{};
    if (fs::exists(out, ec)) {
        job.error = out_dir + " already exists";
        return false;
    }

    auto run = [&]() {
        for (size_t i = 0; i < ids.size(); ++i) {
            const std::string key = std::to_string(ids[i]);
            if (!copy_files(mod_path(settings_dir, ids[i]), mod_path(out_dir, ids[i]), files[i], job)) return false;
            if (!copy_files(image_path(settings_dir, ids[i]), image_path(out_dir, ids[i]), images[i], job)) return false;
            manifest["mods"][key] = mod_hash(files[i]);
            nlohmann::json entry = nlohmann::json::object();
            if (mods_json.contains(key)) entry = clean_entry(mods_json[key]);
            fill_entry(entry, ids[i], out_dir);
            out_json[key] = entry;
            ++job.count;
        }
        constexpr auto replace = nlohmann::json::error_handler_t::replace;
        return write_file(out / "mods.json", out_json.dump(4, ' ', false, replace), job.error) &&
            write_file(out / "manifest.json", manifest.dump(4, ' ', false, replace), job.error);
    };
    if (!run()) {
        fs::remove_all(out, ec); // created by this call
        return false;
    }
    job.path = out_dir;
    return true;
}

// ---------------------------------------------------------------- details from Steam

// the API sends numbers as numbers or as strings
static uint64 to_number(const nlohmann::json &item, const char *key)
{
    if (!item.contains(key)) return 0;
    if (item[key].is_number_unsigned()) return item[key].get<uint64>();
    return item[key].is_string() ? parse_id(item[key].get<std::string>()) : 0;
}

static std::string to_text(const nlohmann::json &item, const char *key)
{
    return item.contains(key) && item[key].is_string() ? item[key].get<std::string>() : std::string();
}

// the workshop items of this game that Steam knows, by id
static bool fetch_details(const std::vector<uint64> &ids, uint32 appid, const gbe_achgen::Http_Post &post,
    std::map<uint64, nlohmann::json> &items, Job &job)
{
    job.total = ids.size();
    for (size_t i = 0; i < ids.size(); i += DETAILS_PER_REQUEST) {
        if (job.cancel) {
            job.error = CANCELLED;
            return false;
        }
        const size_t n = std::min(DETAILS_PER_REQUEST, ids.size() - i);
        std::string form = "itemcount=" + std::to_string(n), body{};
        for (size_t k = 0; k < n; ++k) form += "&publishedfileids%5B" + std::to_string(k) + "%5D=" + std::to_string(ids[i + k]);
        if (!post(DETAILS_URL, form, MAX_RESPONSE_SIZE, body, job.error)) return false;

        const auto j = nlohmann::json::parse(body, nullptr, false);
        if (!j.is_object() || !j.contains("response") || !j["response"].is_object()) {
            job.error = "unexpected answer from Steam";
            return false;
        }
        for (const auto &item : j["response"].value("publishedfiledetails", nlohmann::json::array())) {
            if (!item.is_object()) continue;
            const uint64 id = to_number(item, "publishedfileid");
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) continue;
            if (to_number(item, "result") != 1 || to_number(item, "consumer_app_id") != appid) continue;
            items[id] = item;
        }
        job.done += n;
    }
    return true;
}

bool fetch_titles(const std::vector<uint64> &ids, uint32 appid, const gbe_achgen::Http_Post &post, Job &job)
{
    std::map<uint64, nlohmann::json> items{};
    if (!fetch_details(ids, appid, post, items, job)) return false;
    for (const auto &kv : items) {
        const std::string title = to_text(kv.second, "title");
        if (title.size()) job.titles[kv.first] = title;
    }
    return true;
}

bool update_details(const std::vector<uint64> &ids, uint32 appid, const std::string &settings_dir,
    const gbe_achgen::Http_Post &post, const gbe_achgen::Http_Get &get, Job &job)
{
    std::map<uint64, nlohmann::json> items{}, entries{};
    if (!fetch_details(ids, appid, post, items, job)) return false;
    {
        for (const auto &kv : items) {
            if (job.cancel) { // the previews take a while
                job.error = CANCELLED;
                return false;
            }
            const uint64 id = kv.first;
            const auto &item = kv.second;

            nlohmann::json e = nlohmann::json::object();
            if (to_text(item, "title").size()) e["title"] = to_text(item, "title");
            e["description"] = to_text(item, "description");
            if (auto v = to_number(item, "creator")) e["steam_id_owner"] = v;
            if (auto v = to_number(item, "time_created")) e["time_created"] = v;
            if (auto v = to_number(item, "time_updated")) e["time_updated"] = v;
            std::string tags{};
            if (item.contains("tags") && item["tags"].is_array()) {
                for (const auto &t : item["tags"]) {
                    const std::string tag = t.is_object() ? to_text(t, "tag") : std::string();
                    if (tag.size()) tags += (tags.size() ? "," : "") + tag;
                }
            }
            e["tags"] = tags;

            // the preview is optional, an existing one is kept
            std::string image{}, ignored{};
            const std::string url = to_text(item, "preview_url");
            if (url.compare(0, 8, "https://") == 0 && first_top_level_file(image_path(settings_dir, id)).empty() &&
                get(url, MAX_PREVIEW_SIZE, image, ignored) && image.size()) {
                const char *name = image.compare(0, 4, "\x89PNG") == 0 ? "preview.png" : image.compare(0, 4, "GIF8") == 0 ? "preview.gif" : "preview.jpg";
                if (write_file(image_path(settings_dir, id) / name, image, ignored)) e["preview_filename"] = name;
            }
            entries[id] = std::move(e);
        }
    }
    if (entries.empty()) {
        job.error = "Steam knows none of these mods for App ID " + std::to_string(appid);
        return false;
    }
    job.count = (int)entries.size();
    return update_mods_json(entries, false, settings_dir, job.error);
}

}
