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

// Lists the DLCs of a game from the public Steam store (no key or account) for configs.app.ini [app::dlcs].
// Holds no UI code. Hidden/unlisted DLCs are not in the store list, unlock_all=1 covers those.

#ifndef __INCLUDED_DLC_CRAWLER_H__
#define __INCLUDED_DLC_CRAWLER_H__

#include "base.h"
#include "achievement_generator.h" // Http_Get, curl_http_get

namespace gbe_dlc {

struct Dlc {
    uint32 appid = 0;
    std::string name{};
};

// background job shared between the overlay and the worker thread, dlcs/ok/error are read once finished is true
struct Job {
    std::atomic<bool> cancel{ false };
    std::atomic<bool> finished{ false };
    std::atomic<int> done{ 0 };
    std::atomic<int> total{ 0 };
    bool ok = false;
    std::string error{};
    std::vector<Dlc> dlcs{};
};

// store dlcforapp response -> DLC app id -> name, false when the answer is not usable
bool parse_dlcforapp(const std::string &body, std::map<uint32, std::string> &dlcs, std::string &error);
// store appdetails response -> DLC app ids, false when Steam does not know the app
bool parse_appdetails(const std::string &body, uint32 appid, std::vector<uint32> &ids, std::string &error);
// IStoreBrowseService/GetItems response -> appid -> name
bool parse_items(const std::string &body, std::map<uint32, std::string> &names, std::string &error);
// URL of one GetItems request for these app ids
std::string items_url(const std::vector<uint32> &ids);

// downloads the DLC ids and names, sorted by app id; DLCs without a store name keep an empty name.
// Sources: store dlcforapp (ids + names), store appdetails (ids), IStoreBrowseService/GetItems (missing names);
// a source that fails is skipped as long as one of the first two answers
bool fetch(uint32 appid, const gbe_achgen::Http_Get &get, Job &job);

}

#endif // __INCLUDED_DLC_CRAWLER_H__
