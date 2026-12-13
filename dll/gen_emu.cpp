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

#include "dll/gen_emu.h"

#ifndef __WINDOWS__
#include <signal.h>
#include <sys/prctl.h>
#include <sys/wait.h>
extern char **environ;
#endif

namespace fs = std::filesystem;

namespace gbe_genemu {

// markers of gen.emu.sharp (gen.emu.cfg/SteamNetwork/Auth.cs)
static constexpr const char QR_LINK_PREFIX[] = "QR code link: ";
static constexpr const char QR_REFRESHED_PREFIX[] = "Steam refreshed the QR code";
static constexpr const char CODE_PROMPT_PREFIX[] = "[gen.emu] Steam Guard code needed: ";
static constexpr const char CODE_PROMPT_RETRY_SUFFIX[] = " (previous code was wrong)";
static constexpr const char PASSWORD_ENV_VAR[] = "GEN_EMU_PASSWORD";
static constexpr const char QR_DARK[] = "\xE2\x96\x88"; // U+2588, two per dark module
static constexpr size_t MAX_LOG_LINES = 1000;

static bool starts_with(const std::string &s, const char *prefix)
{
    return s.rfind(prefix, 0) == 0;
}

static bool ends_with(const std::string &s, const std::string &suffix)
{
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

const char *exe_name()
{
#ifdef __WINDOWS__
    return "console.gen.emu.cfg.exe";
#else
    return "console.gen.emu.cfg";
#endif
}

// "██  ██" -> dark, white, dark
static std::vector<bool> qr_row(const std::string &line)
{
    std::vector<bool> chars{};
    for (size_t i = 0; i < line.size();) {
        if (line.compare(i, 3, QR_DARK) == 0) {
            chars.push_back(true);
            i += 3;
        } else {
            chars.push_back(false);
            ++i;
        }
    }
    std::vector<bool> row{};
    for (size_t i = 0; i < chars.size(); i += 2) row.push_back(chars[i]);
    return row;
}

void handle_line(Job &job, std::vector<std::vector<bool>> &qr_rows, const std::string &line)
{
    if (line.find(QR_DARK) != std::string::npos) {
        qr_rows.push_back(qr_row(line));
        return;
    }
    if (starts_with(line, QR_LINK_PREFIX)) {
        // the link follows the drawn code, the rows collected so far are the complete code
        job.qr = std::move(qr_rows);
        qr_rows.clear();
        return;
    }
    if (starts_with(line, CODE_PROMPT_PREFIX)) {
        std::string kind = line.substr(sizeof(CODE_PROMPT_PREFIX) - 1);
        job.code_retry = ends_with(kind, CODE_PROMPT_RETRY_SUFFIX);
        if (job.code_retry) kind.resize(kind.size() - (sizeof(CODE_PROMPT_RETRY_SUFFIX) - 1));
        job.code_kind = kind;
        job.code_sent = false;
        return;
    }
    if (starts_with(line, QR_REFRESHED_PREFIX)) job.qr_refreshed = true;
    if (ends_with(line, "Connected!")) {
        job.qr.clear();
        job.code_kind.clear();
    }
    if (line.find_first_not_of(" \t") == std::string::npos) return; // the quiet zone of the QR code
    job.log.push_back(line);
    while (job.log.size() > MAX_LOG_LINES) job.log.pop_front();
}

// splits the output into lines and hands them to handle_line
class Line_Reader {
    Job &job;
    std::string pending{};
    std::vector<std::vector<bool>> qr_rows{};

public:
    explicit Line_Reader(Job &job) : job(job) {}

    void feed(const char *data, size_t size, bool end = false)
    {
        pending.append(data, size);
        size_t start = 0;
        std::lock_guard lock(job.mutex);
        for (size_t nl; (nl = pending.find('\n', start)) != std::string::npos; start = nl + 1) {
            std::string line = pending.substr(start, nl - start);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            handle_line(job, qr_rows, line);
        }
        pending.erase(0, start);
        if (end && pending.size()) {
            handle_line(job, qr_rows, pending);
            pending.clear();
        }
    }
};

#ifdef __WINDOWS__

// one argument for CreateProcess, quoted the way the C runtime splits the command line
static std::wstring quote_arg(const std::wstring &arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        out.append(c == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
        backslashes = 0;
        out.push_back(c);
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

// the environment of the game, with the password added
static std::vector<wchar_t> child_environment(const std::string &password)
{
    std::vector<wchar_t> env{};
    const std::wstring var = common_helpers::to_wstr(PASSWORD_ENV_VAR) + L"=";
    wchar_t *block = GetEnvironmentStringsW();
    for (const wchar_t *p = block; p && *p; p += wcslen(p) + 1) {
        if (_wcsnicmp(p, var.c_str(), var.size()) == 0) continue;
        env.insert(env.end(), p, p + wcslen(p) + 1);
    }
    if (block) FreeEnvironmentStringsW(block);
    if (password.size()) {
        std::wstring entry = var + common_helpers::to_wstr(password);
        env.insert(env.end(), entry.c_str(), entry.c_str() + entry.size() + 1);
        SecureZeroMemory(entry.data(), entry.size() * sizeof(wchar_t));
    }
    env.push_back(L'\0');
    return env;
}

static void run(Job &job, const std::string &tool_dir, const std::string &exe, const std::vector<std::string> &args, const std::string &password)
{
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE out_r = nullptr, out_w = nullptr, in_r = nullptr, in_w = nullptr;
    if (!CreatePipe(&out_r, &out_w, &sa, 0)) { job.error = "CreatePipe failed"; return; }
    if (!CreatePipe(&in_r, &in_w, &sa, 0)) {
        CloseHandle(out_r); CloseHandle(out_w);
        job.error = "CreatePipe failed";
        return;
    }
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0);

    // only the two pipe ends go to the child, not every inheritable handle of the game
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::vector<char> attr_buf(attr_size);
    auto attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
    HANDLE inherit[2] = { in_r, out_w };
    bool attrs_ok = InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size) &&
        UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof(inherit), nullptr, nullptr);

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = in_r;
    si.StartupInfo.hStdOutput = out_w;
    si.StartupInfo.hStdError = out_w;
    si.lpAttributeList = attrs_ok ? attrs : nullptr;

    std::wstring exe_w = common_helpers::to_wstr(exe);
    std::wstring cmd = quote_arg(exe_w);
    for (const auto &a : args) cmd += L" " + quote_arg(common_helpers::to_wstr(a));
    std::wstring dir_w = common_helpers::to_wstr(tool_dir);
    std::vector<wchar_t> env = child_environment(password);

    PROCESS_INFORMATION pi{};
    BOOL started = CreateProcessW(exe_w.c_str(), cmd.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | (attrs_ok ? EXTENDED_STARTUPINFO_PRESENT : 0),
        env.data(), dir_w.c_str(), &si.StartupInfo, &pi);
    DWORD start_error = GetLastError();
    SecureZeroMemory(env.data(), env.size() * sizeof(wchar_t));
    if (attrs_ok) DeleteProcThreadAttributeList(attrs);
    CloseHandle(in_r);
    CloseHandle(out_w);
    if (!started) {
        CloseHandle(out_r);
        CloseHandle(in_w);
        job.error = "cannot start " + exe + " (error " + std::to_string(start_error) + ")";
        return;
    }
    CloseHandle(pi.hThread);
    // the tool dies with the game, closing the last handle of the job object kills it
    HANDLE kill_job = CreateJobObjectW(nullptr, nullptr);
    if (kill_job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(kill_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
        AssignProcessToJobObject(kill_job, pi.hProcess);
    }
    {
        std::lock_guard lock(job.mutex);
        job.process = pi.hProcess;
        job.stdin_pipe = (std::intptr_t)in_w;
    }
    if (job.cancel) TerminateProcess(pi.hProcess, 1);

    Line_Reader reader(job);
    char buf[4096];
    DWORD read = 0;
    while (ReadFile(out_r, buf, sizeof(buf), &read, nullptr) && read) reader.feed(buf, read);
    reader.feed(buf, 0, true);
    CloseHandle(out_r);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    std::lock_guard lock(job.mutex);
    job.exit_code = (int)code;
    job.process = nullptr;
    job.stdin_pipe = -1;
    CloseHandle(pi.hProcess);
    CloseHandle(in_w);
    if (kill_job) CloseHandle(kill_job);
}

void send_code(Job &job, const std::string &code)
{
    std::lock_guard lock(job.mutex);
    if (job.stdin_pipe == -1) return;
    std::string line = code + "\n";
    DWORD written = 0;
    WriteFile((HANDLE)job.stdin_pipe, line.data(), (DWORD)line.size(), &written, nullptr);
    job.code_kind.clear();
    job.code_sent = true;
}

void stop(Job &job)
{
    job.cancel = true;
    std::lock_guard lock(job.mutex);
    if (job.process) TerminateProcess((HANDLE)job.process, 1);
}

#else

static void run(Job &job, const std::string &tool_dir, const std::string &exe, const std::vector<std::string> &args, const std::string &password)
{
    int out[2]{ -1, -1 }, in[2]{ -1, -1 };
    if (pipe2(out, O_CLOEXEC) != 0 || pipe2(in, O_CLOEXEC) != 0) {
        for (int fd : { out[0], out[1], in[0], in[1] }) if (fd >= 0) close(fd);
        job.error = "pipe failed";
        return;
    }

    // everything is prepared before fork, the child may only call async-signal-safe functions
    std::vector<std::string> argv_s{ exe };
    argv_s.insert(argv_s.end(), args.begin(), args.end());
    std::vector<char *> argv{};
    for (auto &a : argv_s) argv.push_back(a.data());
    argv.push_back(nullptr);

    std::vector<std::string> env_s{};
    const std::string var = std::string(PASSWORD_ENV_VAR) + "=";
    for (char **e = environ; e && *e; ++e) {
        // LD_PRELOAD would load the emu (or other hooks of the game) into the tool as well
        if (starts_with(*e, var.c_str()) || starts_with(*e, "LD_PRELOAD=")) continue;
        env_s.push_back(*e);
    }
    if (password.size()) env_s.push_back(var + password);
    std::vector<char *> envp{};
    for (auto &e : env_s) envp.push_back(e.data());
    envp.push_back(nullptr);

    pid_t pid = fork();
    if (pid == 0) {
        // the tool dies with the game (with the thread that started it, which waits for the tool)
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        dup2(in[0], 0);
        dup2(out[1], 1);
        dup2(out[1], 2);
        if (chdir(tool_dir.c_str()) != 0) _exit(127);
        execve(exe.c_str(), argv.data(), envp.data());
        _exit(127);
    }
    for (auto &e : env_s) std::fill(e.begin(), e.end(), '\0');
    close(in[0]);
    close(out[1]);
    if (pid < 0) {
        close(out[0]);
        close(in[1]);
        job.error = "cannot start " + exe;
        return;
    }
    {
        std::lock_guard lock(job.mutex);
        job.pid = pid;
        job.stdin_pipe = in[1];
    }
    if (job.cancel) kill(pid, SIGKILL);

    Line_Reader reader(job);
    char buf[4096];
    for (;;) {
        ssize_t n = read(out[0], buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        reader.feed(buf, (size_t)n);
    }
    reader.feed(buf, 0, true);
    close(out[0]);

    // wait without reaping first, so stop() never kills a reused pid
    siginfo_t info{};
    while (waitid(P_PID, (id_t)pid, &info, WEXITED | WNOWAIT) != 0 && errno == EINTR) {}
    int status = 0;
    {
        std::lock_guard lock(job.mutex);
        job.pid = 0;
        close((int)job.stdin_pipe);
        job.stdin_pipe = -1;
    }
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    std::lock_guard lock(job.mutex);
    job.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    if (job.exit_code == 127 && job.log.empty()) job.error = "cannot start " + exe;
}

void send_code(Job &job, const std::string &code)
{
    std::lock_guard lock(job.mutex);
    if (job.stdin_pipe == -1) return;
    std::string line = code + "\n";
    // a tool that already exited must not kill the game with SIGPIPE
    sigset_t pipe_set{}, old_set{};
    sigemptyset(&pipe_set);
    sigaddset(&pipe_set, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe_set, &old_set);
    if (write((int)job.stdin_pipe, line.data(), line.size()) < 0 && errno == EPIPE) {
        timespec no_wait{ 0, 0 };
        sigtimedwait(&pipe_set, nullptr, &no_wait);
    }
    pthread_sigmask(SIG_SETMASK, &old_set, nullptr);
    job.code_kind.clear();
    job.code_sent = true;
}

void stop(Job &job)
{
    job.cancel = true;
    std::lock_guard lock(job.mutex);
    if (job.pid > 0) kill(job.pid, SIGKILL);
}

#endif

void start(std::shared_ptr<Job> job, const std::string &tool_dir, const std::vector<std::string> &args, const std::string &password)
{
    std::thread([job, tool_dir, args, pw = std::string(password)]() mutable {
        std::string exe = tool_dir + exe_name();
        std::error_code ec{};
        if (!fs::is_regular_file(fs::u8path(exe), ec)) {
            job->error = exe + " not found";
        } else {
            run(*job, tool_dir, exe, args, pw);
            job->ok = job->error.empty() && !job->cancel && job->exit_code == 0;
        }
        std::fill(pw.begin(), pw.end(), '\0');
        job->finished = true;
    }).detach();
}

std::vector<std::string> accounts(const std::string &tool_dir)
{
    std::vector<std::string> out{};
    std::error_code ec{};
    for (const auto &e : fs::directory_iterator(fs::u8path(tool_dir + "credentials"), ec)) {
        if (e.is_directory(ec)) out.push_back(e.path().filename().u8string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string output_dir(const std::string &tool_dir, uint32 appid)
{
    const std::string suffix = "-" + std::to_string(appid);
    fs::path best{};
    fs::file_time_type best_time{};
    std::error_code ec{};
    for (const auto &e : fs::directory_iterator(fs::u8path(tool_dir + "generated"), ec)) {
        if (!e.is_directory(ec) || !ends_with(e.path().filename().u8string(), suffix)) continue;
        fs::path settings = e.path() / "gse" / "steam_settings";
        if (!fs::is_directory(settings, ec)) continue;
        auto t = fs::last_write_time(settings, ec);
        if (best.empty() || t > best_time) {
            best = settings;
            best_time = t;
        }
    }
    return best.empty() ? std::string{} : best.u8string() + PATH_SEPARATOR;
}

static bool is_known_file(const std::string &name)
{
    using gbe_settings::Editor;
    for (const auto *list : { &Editor::ini_files(), &Editor::list_files(), &Editor::data_files() }) {
        if (std::find(list->begin(), list->end(), name) != list->end()) return true;
    }
    return false;
}

static const std::vector<std::string> &known_folders()
{
    static const std::vector<std::string> folders{ "controller", "ach_images" };
    return folders;
}

Output read_output(const std::string &dir)
{
    Output out{};
    std::error_code ec{};
    for (const auto &e : fs::directory_iterator(fs::u8path(dir), ec)) {
        const std::string name = e.path().filename().u8string();
        if (e.is_directory(ec)) {
            if (std::find(known_folders().begin(), known_folders().end(), name) == known_folders().end()) {
                out.skipped.push_back(name + "/");
                continue;
            }
            int files = 0;
            for (const auto &f : fs::recursive_directory_iterator(e.path(), ec)) files += f.is_regular_file(ec) ? 1 : 0;
            out.folders[name] = files;
            continue;
        }
        if (!e.is_regular_file(ec) || !is_known_file(name)) {
            out.skipped.push_back(name);
            continue;
        }
        std::ifstream f(e.path(), std::ios::binary);
        std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (name == "configs.app.ini") {
            // the tool always writes unlock_all=0, that would overwrite the player's own choice
            std::string kept{};
            std::istringstream lines(content);
            for (std::string line; std::getline(lines, line);) {
                if (!starts_with(line, "unlock_all=")) kept += line + "\n";
            }
            content = kept;
        }
        out.files[name] = content;
    }
    std::sort(out.skipped.begin(), out.skipped.end());
    return out;
}

// copies every file of src into dst, a file it replaces is copied to backup first
static bool copy_folder(const fs::path &src, const fs::path &dst, const fs::path &backup, std::string &error)
{
    std::error_code ec{};
    for (const auto &e : fs::recursive_directory_iterator(src, ec)) {
        if (!e.is_regular_file(ec)) continue;
        fs::path rel = fs::relative(e.path(), src, ec);
        fs::path target = dst / rel;
        if (fs::exists(target, ec)) {
            fs::create_directories((backup / rel).parent_path(), ec);
            fs::copy_file(target, backup / rel, fs::copy_options::overwrite_existing, ec);
            if (ec) { error = "backup of " + target.u8string() + ": " + ec.message(); return false; }
        }
        fs::create_directories(target.parent_path(), ec);
        fs::copy_file(e.path(), target, fs::copy_options::overwrite_existing, ec);
        if (ec) { error = target.u8string() + ": " + ec.message(); return false; }
    }
    return true;
}

bool apply(const std::string &dir, const Output &out, gbe_settings::Editor &editor, const std::string &local_dir,
    const std::string &backup_dir, std::string &error)
{
    if (out.files.size() && !editor.apply_files(out.files, backup_dir, error)) return false;

    std::error_code ec{};
    for (const auto &folder : out.folders) {
        fs::path src = fs::u8path(dir + folder.first);
        fs::path dst = fs::u8path(local_dir + folder.first);
        fs::path backup = fs::u8path(backup_dir + folder.first);
        if (folder.first == "controller") {
            // every .txt is an action set, old ones would stay active, the glyphs subfolder stays
            for (const auto &e : fs::directory_iterator(dst, ec)) {
                if (!e.is_regular_file(ec) || common_helpers::to_lower(e.path().extension().u8string()) != ".txt") continue;
                if (fs::exists(src / e.path().filename(), ec)) continue;
                fs::create_directories(backup, ec);
                fs::copy_file(e.path(), backup / e.path().filename(), fs::copy_options::overwrite_existing, ec);
                if (ec) { error = "backup of " + e.path().u8string() + ": " + ec.message(); return false; }
                fs::remove(e.path(), ec);
            }
        }
        if (!copy_folder(src, dst, backup, error)) return false;
    }
    editor.reload();
    return true;
}

}
