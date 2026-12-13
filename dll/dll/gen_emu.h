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

// Runs the external config generator gen.emu.sharp (console.gen.emu.cfg) as a child process for the
// overlay settings window and takes its output into the local steam_settings folder. Holds no UI code.
// gen.emu.sharp logs into Steam itself (anonymous, password + Steam Guard or QR code), so it gets what the
// public web APIs don't have: stats.json, controller configs, depots, branches, cloud save paths.
// It keeps its logins and output beside its exe, so it lives in one folder shared by all games.

#ifndef __INCLUDED_GEN_EMU_H__
#define __INCLUDED_GEN_EMU_H__

#include "base.h"
#include "settings_editor.h"
#include <atomic>
#include <deque>

namespace gbe_genemu {

// file name of the generator exe, it is looked for in the folder given to the functions below
const char *exe_name();

struct Job {
    std::atomic<bool> cancel{ false };
    std::atomic<bool> finished{ false };

    // everything below is guarded by mutex while the job runs
    std::mutex mutex{};
    std::deque<std::string> log{};
    // the QR code to scan, one string per row, true = dark module; empty when no QR login is waiting
    std::vector<std::vector<bool>> qr{};
    bool qr_refreshed = false;
    // set while the tool waits for a Steam Guard code: "app" or "email:<address>"
    std::string code_kind{};
    bool code_retry = false;   // the previous code was wrong
    bool code_sent = false;    // answered, waiting for the next prompt

    // read once finished is true
    bool ok = false;
    int exit_code = -1;
    std::string error{};

    // internal: the running process
    void *process = nullptr;   // HANDLE on Windows
    int pid = 0;
    std::intptr_t stdin_pipe = -1;
};

// one line of the tool's output, updates the job (QR code, code prompt, log), job.mutex must be held
void handle_line(Job &job, std::vector<std::vector<bool>> &qr_rows, const std::string &line);

// runs <tool_dir>/<exe_name()> with args in a background thread, the password goes into the environment
// (not the command line, other programs can read that), job.finished is set when the process ended
void start(std::shared_ptr<Job> job, const std::string &tool_dir, const std::vector<std::string> &args, const std::string &password);
// answers the Steam Guard prompt
void send_code(Job &job, const std::string &code);
// kills the process, the job finishes shortly after
void stop(Job &job);

// accounts that have a stored login in <tool_dir>/credentials
std::vector<std::string> accounts(const std::string &tool_dir);

// <tool_dir>/generated/<name>-<appid>/gse/steam_settings/ of the last run, empty when there is none
std::string output_dir(const std::string &tool_dir, uint32 appid);

struct Output {
    std::map<std::string, std::string> files{};  // known settings files, name -> content
    std::map<std::string, int> folders{};        // controller, ach_images -> number of files
    std::vector<std::string> skipped{};          // other files, not taken over
};
Output read_output(const std::string &dir);

// backs up what gets replaced into backup_dir, then merges the ini files and copies the rest into the local folder
bool apply(const std::string &dir, const Output &out, gbe_settings::Editor &editor, const std::string &local_dir,
    const std::string &backup_dir, std::string &error);

}

#endif // __INCLUDED_GEN_EMU_H__
