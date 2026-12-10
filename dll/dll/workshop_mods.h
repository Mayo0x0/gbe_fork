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

// Workshop mods in steam_settings/mods: list and hash them, import, export, look up their details on Steam
// and keep mods.json in step. Holds no UI and no emu network code (see mod_share.h for sending to friends).
//
// Layout below steam_settings/ (dir arguments end with a path separator):
//   mods/<id>/          mod files             mod_images/<id>/  preview image
//   mods.json           only mods listed here are loaded once the file exists
//   mods_disabled.json  mods.json entries of disabled mods, their files stay in mods/<id>/
//   mods_incoming/<id>/ a mod is completed here first, then moved into place; a replaced or deleted mod is gone
//   mods_hashes.json    known file hashes, so that only new and changed files are read again

#ifndef __INCLUDED_WORKSHOP_MODS_H__
#define __INCLUDED_WORKSHOP_MODS_H__

#include "base.h"
#include "achievement_generator.h" // Http_Get, Http_Post

namespace gbe_mods {

struct File_Entry {
    std::string path{}; // relative, '/' as separator
    uint64 size = 0;
    std::string sha256{};
};

struct Mod {
    uint64 id = 0;
    std::string title{};
    uint64 size = 0;                  // mod files only
    uint32 file_count = 0;
    std::string hash{};               // over path, size and sha256 of all mod files, empty: not calculated yet
    bool enabled = true;              // false: mods.json exists without this mod, the emu doesn't load it
    std::vector<File_Entry> files{};
    std::vector<File_Entry> images{}; // mod_images/<id>/, not part of the hash
    nlohmann::json entry = nlohmann::json::object(); // cleaned mods.json entry
};

// a folder that can be imported as a mod
struct Source {
    uint64 id = 0;
    bool from_steam = false;  // Steam's own workshop folder, otherwise the imports folder
    std::string dir{};
    std::string images_dir{}; // may be empty
    std::string origin{};     // folder name shown to the user
    std::string hash{};       // expected hash from the export's manifest, may be empty
    nlohmann::json entry = nlohmann::json::object();
};

// background job shared between the overlay and the worker thread, the plain members are read once finished is true
struct Job {
    std::atomic<bool> cancel{ false };
    std::atomic<bool> finished{ false };
    std::atomic<uint64> done{ 0 };
    std::atomic<uint64> total{ 0 };
    bool ok = false;
    std::string error{};
    std::vector<Mod> mods{}; // scan
    std::vector<Source> sources{};
    int count = 0;           // mods imported/exported/looked up
    std::string path{};      // export folder
    std::map<uint64, std::string> titles{}; // fetch_titles
};

// runs work in a detached thread, its return value becomes ok
void start(const std::shared_ptr<Job> &job, std::function<bool(Job &)> work);

class Sha256 {
public:
    Sha256();
    ~Sha256();
    Sha256(const Sha256 &) = delete;
    Sha256& operator=(const Sha256 &) = delete;
    void update(const void *data, size_t size);
    std::string hex(); // ends the calculation
private:
    struct Ctx;
    std::unique_ptr<Ctx> ctx;
};

// decimal folder name -> mod id, 0 when it isn't one
uint64 parse_id(const std::string &name);
// relative path that stays inside its folder and is a valid file name on Windows and Linux
bool safe_path(const std::string &path);
// keeps only known fields with the right type; "path" and "preview_url" never come from outside
nlohmann::json clean_entry(const nlohmann::json &entry);
std::string mod_hash(const std::vector<File_Entry> &files);
std::string time_stamp();

// All mods in steam_settings/mods. Known hashes are always filled in, missing ones are only calculated for mods
// that want_hash accepts (reads the whole files). Hashes calculated before a cancel are kept.
bool scan(const std::string &settings_dir, Job &job, const std::function<bool(uint64 id)> &want_hash);
// stores the hashes of files that were just written, paths as in Mod::files and Mod::images
void remember_hashes(const std::string &settings_dir, uint64 id, const std::vector<File_Entry> &files, const std::vector<File_Entry> &images);

// creates mods/ and mod_images/, with an id also mods/<id>/ and mod_images/<id>/ and the mods.json entry
bool create_structure(const std::string &settings_dir, uint64 id, std::string &error);

// <library>/steamapps/workshop/content/<appid>/ of every Steam library on this PC, game_dir helps to find them
std::vector<std::string> steam_workshop_dirs(uint32 appid, const std::string &game_dir);
// "path" values of a libraryfolders.vdf
std::vector<std::string> parse_library_folders(const std::string &vdf);
// Steam's workshop folders, exports (folder with mods/ inside) and plain <id> folders in import_dir.
// import_dir is shared by all games, exports of another app id are left out
std::vector<Source> find_sources(const std::vector<std::string> &workshop_dirs, const std::string &import_dir, uint32 appid);

bool import_mods(const std::vector<Source> &sources, const std::string &settings_dir, Job &job);
// copies the mods into <export_dir>/gbe_mods_<appid>_<date>/, same layout as steam_settings plus manifest.json
bool export_mods(const std::vector<uint64> &ids, uint32 appid, const std::string &settings_dir, const std::string &export_dir, Job &job);

// only the titles, into job.titles; for the mods that are not imported yet
bool fetch_titles(const std::vector<uint64> &ids, uint32 appid, const gbe_achgen::Http_Post &post, Job &job);
// title, description, tags, owner, dates and preview image from Steam's public workshop API into mods.json,
// items that Steam doesn't know or that belong to another game are skipped
bool update_details(const std::vector<uint64> &ids, uint32 appid, const std::string &settings_dir,
    const gbe_achgen::Http_Post &post, const gbe_achgen::Http_Get &get, Job &job);

// false with an error when the drive of dir has less than needed bytes left
bool enough_space(const std::string &dir, uint64 needed, std::string &error);

// disabling takes the mod out of mods.json (its entry is kept in mods_disabled.json), the files stay
bool set_enabled(const std::string &settings_dir, const std::vector<uint64> &ids, bool enabled, std::string &error);
// deletes the mods and their images for good and takes them out of mods.json
bool delete_mods(const std::string &settings_dir, const std::vector<uint64> &ids, std::string &error);

// moves mods_incoming/<id>/mod and .../image into place and updates mods.json, the previous version is deleted
std::string staging_dir(const std::string &settings_dir, uint64 id);
bool install_staged(uint64 id, const nlohmann::json &entry, const std::string &settings_dir, std::string &error);

}

#endif // __INCLUDED_WORKSHOP_MODS_H__
