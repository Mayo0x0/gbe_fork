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

#include "dll/achievement_generator.h"
#include <curl/curl.h>

namespace gbe_achgen {

static constexpr size_t MAX_RESPONSE_SIZE = 16 * 1024 * 1024;
static constexpr size_t MAX_ICON_SIZE = 4 * 1024 * 1024;
static constexpr long HTTP_TIMEOUT_SEC = 30;

static const char API_URL[] = "https://api.steampowered.com/IPlayerService/GetGameAchievements/v1/";
static const char ICON_URL[] = "https://cdn.fastly.steamstatic.com/steamcommunity/public/images/apps/";
static const char IMAGES_FOLDER[] = "images";
static const char ACHIEVEMENTS_FILE[] = "achievements.json";

static size_t curl_write(char *data, size_t size, size_t nmemb, void *userp)
{
    auto *ctx = static_cast<std::pair<std::string *, size_t> *>(userp);
    size_t n = size * nmemb;
    if (ctx->first->size() + n > ctx->second) return 0; // aborts the transfer
    ctx->first->append(data, n);
    return n;
}

static bool curl_request(const std::string &url, const std::string *form_data, size_t max_size, std::string &body, std::string &error)
{
    body.clear();
    CURL *c = curl_easy_init();
    if (!c) {
        error = "curl_easy_init() failed";
        return false;
    }
    std::pair<std::string *, size_t> ctx{ &body, max_size };
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    if (form_data) {
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)form_data->size());
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, form_data->c_str());
    } else {
        curl_easy_setopt(c, CURLOPT_HTTPGET, 1L);
    }
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, HTTP_TIMEOUT_SEC);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "gbe_fork");
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curl_write);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &ctx);
    // shortcut: no certificate check, the emu's curl uses mbedtls without a CA bundle (same as steam_http.cpp);
    // the data is public and only parsed as json / written as image files. Ship a CA bundle to verify.
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);

    CURLcode res = curl_easy_perform(c);
    long status = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(c);

    if (res != CURLE_OK) {
        error = res == CURLE_WRITE_ERROR ? "response too large" : curl_easy_strerror(res);
        return false;
    }
    if (status != 200) {
        error = "HTTP " + std::to_string(status);
        return false;
    }
    return true;
}

Http_Get curl_http_get()
{
    return [](const std::string &url, size_t max_size, std::string &body, std::string &error) {
        return curl_request(url, nullptr, max_size, body, error);
    };
}

Http_Post curl_http_post()
{
    return [](const std::string &url, const std::string &form_data, size_t max_size, std::string &body, std::string &error) {
        return curl_request(url, &form_data, max_size, body, error);
    };
}

const std::vector<std::string>& steam_languages()
{
    static const std::vector<std::string> langs{
        "english", "arabic", "bulgarian", "schinese", "tchinese", "czech", "danish", "dutch", "finnish", "french",
        "german", "greek", "hungarian", "italian", "japanese", "koreana", "norwegian", "polish", "portuguese",
        "brazilian", "romanian", "russian", "spanish", "latam", "swedish", "thai", "turkish", "ukrainian",
        "vietnamese", "croatian", "indonesian",
    };
    return langs;
}

bool parse_response(const std::string &body, std::vector<Achievement> &out, std::string &error)
{
    out.clear();
    nlohmann::json j = nlohmann::json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object() || !j.contains("response") || !j["response"].is_object()) {
        error = "unexpected answer from Steam";
        return false;
    }
    const auto &resp = j["response"];
    if (!resp.contains("achievements")) return true; // the game has no achievements
    if (!resp["achievements"].is_array()) {
        error = "unexpected answer from Steam";
        return false;
    }

    for (const auto &a : resp["achievements"]) {
        if (!a.is_object()) continue;
        Achievement ach{};
        ach.name = a.value("internal_name", std::string{});
        if (ach.name.empty()) continue;
        ach.display_name["english"] = a.value("localized_name", std::string{});
        ach.description["english"] = a.value("localized_desc", std::string{});
        ach.hidden = a.value("hidden", false);
        ach.icon = a.value("icon", std::string{});
        ach.icon_gray = a.value("icon_gray", std::string{});
        // "player_percent_unlocked" is a string like "63.9"
        auto p = a.find("player_percent_unlocked");
        if (p != a.end()) {
            try {
                ach.percent = p->is_string() ? std::stod(p->get<std::string>()) : p->get<double>();
            } catch (...) {}
        }
        out.push_back(std::move(ach));
    }
    return true;
}

static std::string api_url(uint32 appid, const std::string &language)
{
    return std::string(API_URL) + "?appid=" + std::to_string(appid) + "&language=" + language;
}

static bool valid_language(const std::string &lang)
{
    // language codes are plain lowercase words ("german", "schinese"), they go into the url as is
    return !lang.empty() && lang.size() < 32 &&
        std::all_of(lang.begin(), lang.end(), [](char c) { return c >= 'a' && c <= 'z'; });
}

bool fetch(uint32 appid, const std::vector<std::string> &languages, const Http_Get &get, Job &job)
{
    job.result = Result{};
    std::vector<std::string> langs{ "english" };
    for (const auto &l : languages) {
        if (l != "english" && valid_language(l) && std::find(langs.begin(), langs.end(), l) == langs.end()) langs.push_back(l);
    }
    job.total = (int)langs.size();
    job.done = 0;

    std::map<std::string, size_t> index{};
    for (const auto &lang : langs) {
        if (job.cancel) {
            job.error = "cancelled";
            return false;
        }

        std::string body{}, error{};
        if (!get(api_url(appid, lang), MAX_RESPONSE_SIZE, body, error)) {
            job.error = lang + ": " + error;
            return false;
        }
        std::vector<Achievement> list{};
        if (!parse_response(body, list, error)) {
            job.error = lang + ": " + error;
            return false;
        }

        if (lang == "english") {
            job.result.achievements = std::move(list);
            for (size_t i = 0; i < job.result.achievements.size(); ++i) index[job.result.achievements[i].name] = i;
        } else {
            // Steam answers with the english text where a translation is missing, only keep real ones
            int translated = 0;
            for (auto &a : list) {
                auto it = index.find(a.name);
                if (it == index.end()) continue;
                Achievement &target = job.result.achievements[it->second];
                const std::string &name = a.display_name["english"];
                const std::string &desc = a.description["english"];
                bool any = false;
                if (name.size() && name != target.display_name["english"]) {
                    target.display_name[lang] = name;
                    any = true;
                }
                if (desc.size() && desc != target.description["english"]) {
                    target.description[lang] = desc;
                    any = true;
                }
                if (any) ++translated;
            }
            job.result.translated[lang] = translated;
        }
        ++job.done;
    }
    return true;
}

static std::string icon_path(const std::string &file)
{
    return file.empty() ? std::string{} : std::string(IMAGES_FOLDER) + "/" + file;
}

// keeps the languages of an existing entry that were not downloaded this time
static nlohmann::json merge_texts(const nlohmann::json *existing, const std::map<std::string, std::string> &texts)
{
    nlohmann::json obj = nlohmann::json::object();
    if (existing && existing->is_object()) {
        obj = *existing;
    } else if (existing && existing->is_string()) {
        obj["english"] = *existing;
    }
    for (const auto &t : texts) obj[t.first] = t.second;
    return obj;
}

std::string build_json(const std::vector<Achievement> &achievements, const std::string &existing_json)
{
    nlohmann::json existing = nlohmann::json::parse(existing_json, nullptr, false);
    std::map<std::string, nlohmann::json> old_entries{};
    std::vector<std::string> old_order{};
    if (!existing.is_discarded() && existing.is_array()) {
        for (const auto &e : existing) {
            if (!e.is_object() || !e.contains("name") || !e["name"].is_string()) continue;
            std::string name = e["name"].get<std::string>();
            if (old_entries.emplace(name, e).second) old_order.push_back(name);
        }
    }

    nlohmann::json out = nlohmann::json::array();
    std::set<std::string> written{};
    for (const auto &a : achievements) {
        auto old = old_entries.find(a.name);
        nlohmann::json e = old != old_entries.end() ? old->second : nlohmann::json::object();
        const nlohmann::json *old_name = e.contains("displayName") ? &e["displayName"] : nullptr;
        const nlohmann::json *old_desc = e.contains("description") ? &e["description"] : nullptr;
        nlohmann::json display_name = merge_texts(old_name, a.display_name);
        nlohmann::json description = merge_texts(old_desc, a.description);

        e["name"] = a.name;
        e["displayName"] = std::move(display_name);
        e["description"] = std::move(description);
        e["hidden"] = a.hidden ? "1" : "0";
        if (a.icon.size()) e["icon"] = icon_path(a.icon);
        if (a.icon_gray.size()) {
            e["icon_gray"] = icon_path(a.icon_gray);
            e["icongray"] = icon_path(a.icon_gray); // old format
        }
        if (a.percent >= 0) e["unlock_percentage"] = a.percent;
        out.push_back(std::move(e));
        written.insert(a.name);
    }
    // entries added by hand that Steam does not list
    for (const auto &name : old_order) {
        if (!written.count(name)) out.push_back(old_entries[name]);
    }
    return out.dump(2);
}

bool safe_icon_name(const std::string &name)
{
    if (name.empty() || name.size() > 128 || name == "." || name == "..") return false;
    return std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
    }) && name.find("..") == std::string::npos;
}

static bool write_file(const std::filesystem::path &p, const std::string &content, std::string &error)
{
    std::error_code ec{};
    if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
    // write a temp file first, a cancelled or failed write never leaves a broken file behind
    auto tmp = p;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::out | std::ios::trunc);
        if (f.is_open()) f.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!f.is_open() || !f) {
            error = "cannot write '" + p.u8string() + "'";
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
    std::filesystem::rename(tmp, p, ec);
    if (ec) {
        error = "cannot write '" + p.u8string() + "'";
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

bool write(uint32 appid, const Result &result, const std::string &settings_dir, const std::string &backup_dir,
    const Http_Get &get, Job &job)
{
    const auto settings = std::filesystem::u8path(settings_dir);
    const auto images = settings / IMAGES_FOLDER;

    std::vector<std::string> icons{};
    std::set<std::string> seen{};
    for (const auto &a : result.achievements) {
        for (const auto *f : { &a.icon, &a.icon_gray }) {
            if (f->empty() || !seen.insert(*f).second) continue;
            if (!safe_icon_name(*f)) {
                job.error = "unexpected icon name from Steam: " + *f;
                return false;
            }
            icons.push_back(*f);
        }
    }

    job.total = (int)icons.size() + 1;
    job.done = 0;
    job.icons_downloaded = 0;
    job.icons_missing = 0;

    for (const auto &icon : icons) {
        if (job.cancel) {
            job.error = "cancelled";
            return false;
        }
        std::error_code ec{};
        auto target = images / std::filesystem::u8path(icon);
        if (std::filesystem::file_size(target, ec) > 0 && !ec) {
            ++job.done; // icons are named by their hash, an existing file is the same image
            continue;
        }
        std::string body{}, error{};
        if (get(std::string(ICON_URL) + std::to_string(appid) + "/" + icon, MAX_ICON_SIZE, body, error) && body.size()) {
            if (!write_file(target, body, job.error)) return false;
            ++job.icons_downloaded;
        } else {
            PRINT_DEBUG("icon '%s' not downloaded: %s", icon.c_str(), error.c_str());
            ++job.icons_missing;
        }
        ++job.done;
    }

    const auto ach_file = settings / ACHIEVEMENTS_FILE;
    std::string existing{};
    {
        std::ifstream f(ach_file, std::ios::binary | std::ios::in);
        if (f.is_open()) existing.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }
    if (existing.size() && !write_file(std::filesystem::u8path(backup_dir) / ACHIEVEMENTS_FILE, existing, job.error)) return false;
    if (!write_file(ach_file, build_json(result.achievements, existing), job.error)) return false;
    ++job.done;
    return true;
}

}
