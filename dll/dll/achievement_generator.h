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

// Downloads the achievement definitions of a game from Steam and writes steam_settings/achievements.json
// with the icons, used by the overlay settings window. Holds no UI code.
// Source: the public IPlayerService/GetGameAchievements web API (no key or account needed), it returns
// API names, localized names/descriptions (also of hidden achievements), the hidden flag, both icons and
// the global unlock rate. Stats are not published without a web API key, so stats.json is not generated.

#ifndef __INCLUDED_ACHIEVEMENT_GENERATOR_H__
#define __INCLUDED_ACHIEVEMENT_GENERATOR_H__

#include "base.h"
#include <atomic>
#include <functional>

namespace gbe_achgen {

struct Achievement {
    std::string name{};
    // language -> text, "english" is always set, other languages only when Steam returned a translation
    std::map<std::string, std::string> display_name{};
    std::map<std::string, std::string> description{};
    bool hidden = false;
    std::string icon{};      // file name on the Steam CDN
    std::string icon_gray{};
    double percent = -1.0;
};

struct Result {
    std::vector<Achievement> achievements{};
    // language -> number of achievements Steam returned a real translation for
    std::map<std::string, int> translated{};
};

// returns false and sets error when the download fails, the body is limited to max_size bytes
using Http_Get = std::function<bool(const std::string &url, size_t max_size, std::string &body, std::string &error)>;
Http_Get curl_http_get();
// same, but sends form_data ("a=1&b=2") as a POST request
using Http_Post = std::function<bool(const std::string &url, const std::string &form_data, size_t max_size, std::string &body, std::string &error)>;
Http_Post curl_http_post();

// background job shared between the overlay and the worker thread,
// result/error/written are only read once finished is true
struct Job {
    std::atomic<bool> cancel{ false };
    std::atomic<bool> finished{ false };
    std::atomic<int> done{ 0 };
    std::atomic<int> total{ 0 };
    bool ok = false;
    std::string error{};
    Result result{};
    int icons_downloaded = 0;
    int icons_missing = 0;
};

// language codes Steam knows, english first
const std::vector<std::string>& steam_languages();

// one GetGameAchievements response
bool parse_response(const std::string &body, std::vector<Achievement> &out, std::string &error);

// downloads the definitions, english first, then the other languages
bool fetch(uint32 appid, const std::vector<std::string> &languages, const Http_Get &get, Job &job);

// new achievements.json: Steam order, languages and unknown fields of existing entries are kept,
// entries Steam does not know are appended
std::string build_json(const std::vector<Achievement> &achievements, const std::string &existing_json);

// a file name from Steam that is safe to write into images/
bool safe_icon_name(const std::string &name);

// downloads the missing icons into <settings_dir>images/, copies an existing achievements.json into
// backup_dir and writes the new one
bool write(uint32 appid, const Result &result, const std::string &settings_dir, const std::string &backup_dir,
    const Http_Get &get, Job &job);

}

#endif // __INCLUDED_ACHIEVEMENT_GENERATOR_H__
