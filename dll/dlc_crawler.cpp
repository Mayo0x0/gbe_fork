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

#include "dll/dlc_crawler.h"

namespace gbe_dlc {

static constexpr size_t MAX_RESPONSE_SIZE = 16 * 1024 * 1024;
static constexpr size_t NAMES_PER_REQUEST = 100;

static const char DLCFORAPP_URL[] = "https://store.steampowered.com/api/dlcforapp/?appid=";
static const char APPDETAILS_URL[] = "https://store.steampowered.com/api/appdetails?appids=";
static const char ITEMS_URL[] = "https://api.steampowered.com/IStoreBrowseService/GetItems/v1/?input_json=";

static std::string url_encode(const std::string &s)
{
    static const char hex[] = "0123456789ABCDEF";
    std::string out{};
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

static void one_line(std::string &s)
{
    // the name ends up as an ini value
    for (auto &c : s) if (c == '\r' || c == '\n') c = ' ';
}

bool parse_dlcforapp(const std::string &body, std::map<uint32, std::string> &dlcs, std::string &error)
{
    auto j = nlohmann::json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object() || j.value("status", 0) != 1) {
        error = "unexpected answer from the Steam store";
        return false;
    }
    const auto &list = j.value("dlc", nlohmann::json::array());
    if (!list.is_array()) return true;
    for (const auto &d : list) {
        if (!d.is_object() || !d.contains("id") || !d["id"].is_number_unsigned()) continue;
        uint64 id = d["id"].get<uint64>();
        if (!id || id > UINT32_MAX) continue;
        std::string name = d.value("name", std::string());
        one_line(name);
        dlcs[(uint32)id] = name;
    }
    return true;
}

bool parse_appdetails(const std::string &body, uint32 appid, std::vector<uint32> &ids, std::string &error)
{
    ids.clear();
    auto j = nlohmann::json::parse(body, nullptr, false);
    const std::string key = std::to_string(appid);
    if (j.is_discarded() || !j.is_object() || !j.contains(key) || !j[key].is_object()) {
        error = "unexpected answer from the Steam store";
        return false;
    }
    const auto &app = j[key];
    if (!app.value("success", false)) {
        error = "the Steam store does not know App ID " + key;
        return false;
    }
    if (!app.contains("data") || !app["data"].is_object()) return true;
    const auto &dlc = app["data"].value("dlc", nlohmann::json::array());
    if (!dlc.is_array()) return true;
    for (const auto &id : dlc) {
        if (id.is_number_unsigned() && id.get<uint64>() > 0 && id.get<uint64>() <= UINT32_MAX) ids.push_back(id.get<uint32>());
    }
    return true;
}

bool parse_items(const std::string &body, std::map<uint32, std::string> &names, std::string &error)
{
    auto j = nlohmann::json::parse(body, nullptr, false);
    if (j.is_discarded() || !j.is_object() || !j.contains("response") || !j["response"].is_object()) {
        error = "unexpected answer from the Steam store";
        return false;
    }
    const auto &items = j["response"].value("store_items", nlohmann::json::array());
    if (!items.is_array()) return true;
    for (const auto &item : items) {
        if (!item.is_object()) continue;
        uint32 id = item.value("appid", 0u);
        if (!id) id = item.value("id", 0u);
        std::string name = item.value("name", std::string());
        one_line(name);
        if (id && name.size()) names[id] = name;
    }
    return true;
}

std::string items_url(const std::vector<uint32> &ids)
{
    nlohmann::json req{};
    req["ids"] = nlohmann::json::array();
    for (auto id : ids) req["ids"].push_back({ { "appid", id } });
    req["context"] = { { "language", "english" }, { "country_code", "US" } };
    return std::string(ITEMS_URL) + url_encode(req.dump());
}

bool fetch(uint32 appid, const gbe_achgen::Http_Get &get, Job &job)
{
    std::string body{}, error{}, first_error{};
    std::map<uint32, std::string> names{}; // every DLC id, name may be empty
    job.total = 2;

    bool any_ok = get(std::string(DLCFORAPP_URL) + std::to_string(appid), MAX_RESPONSE_SIZE, body, error) &&
        parse_dlcforapp(body, names, error);
    if (!any_ok) first_error = error;
    ++job.done;
    if (job.cancel) {
        job.error = "cancelled";
        return false;
    }

    std::vector<uint32> ids{};
    if (get(std::string(APPDETAILS_URL) + std::to_string(appid), MAX_RESPONSE_SIZE, body, error) &&
        parse_appdetails(body, appid, ids, error)) {
        any_ok = true;
        for (auto id : ids) names.emplace(id, std::string());
    }
    ++job.done;
    if (!any_ok) {
        job.error = first_error;
        return false;
    }

    std::vector<uint32> unnamed{};
    for (const auto &n : names) if (n.second.empty()) unnamed.push_back(n.first);
    job.total = job.done + (int)((unnamed.size() + NAMES_PER_REQUEST - 1) / NAMES_PER_REQUEST);
    for (size_t i = 0; i < unnamed.size(); i += NAMES_PER_REQUEST) {
        if (job.cancel) {
            job.error = "cancelled";
            return false;
        }
        std::vector<uint32> part(unnamed.begin() + i, unnamed.begin() + std::min(unnamed.size(), i + NAMES_PER_REQUEST));
        std::map<uint32, std::string> found{};
        // names are a nice-to-have, a failed batch leaves them empty
        if (get(items_url(part), MAX_RESPONSE_SIZE, body, error) && parse_items(body, found, error)) {
            for (const auto &f : found) {
                auto n = names.find(f.first);
                if (n != names.end()) n->second = f.second;
            }
        }
        ++job.done;
    }

    for (const auto &n : names) job.dlcs.push_back(Dlc{ n.first, n.second });
    return true;
}

}
