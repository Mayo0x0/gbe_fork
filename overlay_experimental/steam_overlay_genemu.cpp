// "gen.emu.sharp" tab of the "GBE settings" window: runs the external generator gen.emu.sharp for this game
// (login in the overlay, QR code, Steam Guard codes) and takes its output into the local steam_settings folder.
// The process and file side lives in dll/gen_emu.cpp, this file is only the UI.

#include "overlay/steam_overlay.h"

#ifdef EMU_OVERLAY

#include "dll/dll.h"

namespace {

enum GT_Text : int {
    GT_Tab,
    GT_Info,
    GT_Missing,
    GT_Download,
    GT_OpenFolder,
    GT_Anon,
    GT_Account,
    GT_AccountHint,
    GT_Stored,
    GT_Password,
    GT_PasswordHint,
    GT_Qr,
    GT_Logout,
    GT_Start,
    GT_Cancel,
    GT_Running,
    GT_Done,
    GT_Failed,
    GT_Cancelled,
    GT_LoggedOut,
    GT_ScanQr,
    GT_QrRefreshed,
    GT_CodeApp,
    GT_CodeEmail,
    GT_CodeWrong,
    GT_CodeSend,
    GT_CodeWaiting,
    GT_Log,
    GT_Result,
    GT_NoOutput,
    GT_NoChanges,
    GT_Folder,
    GT_FolderController,
    GT_Skipped,
    GT_Apply,
    GT_Applied,

    GT_Count
};

struct GT_Pair { const char *en; const char *de; };

// shortcut: English + German only, other languages show English; move into steam_overlay_translations.h when translated
const GT_Pair gt_texts[GT_Count] = {
    { "gen.emu.sharp", "gen.emu.sharp" },
    { "Runs the generator gen.emu.sharp for App ID %u. It logs into Steam itself and gets what the public web APIs don't have: stats.json, controller configs, depots, branches and cloud save paths. The result is shown here first and only written into the local steam_settings folder when you take it over.",
      "Startet den Generator gen.emu.sharp für App-ID %u. Er meldet sich selbst bei Steam an und holt, was die öffentlichen Web-APIs nicht haben: stats.json, Controller-Configs, Depots, Branches und Cloud-Save-Pfade. Das Ergebnis wird hier erst angezeigt und nur auf Wunsch in den lokalen steam_settings-Ordner übernommen." },
    { "%s was not found. Put the files of a gen.emu.sharp release into this folder, it is shared by all games (logins and output stay there):",
      "%s wurde nicht gefunden. Lege die Dateien eines gen.emu.sharp-Releases in diesen Ordner, er gilt für alle Spiele (Logins und Ausgaben bleiben dort):" },
    { "Download (click to copy the link): https://github.com/Mayo0x0/gen.emu.sharp/releases", "Download (Klick kopiert den Link): https://github.com/Mayo0x0/gen.emu.sharp/releases" },
    { "Open folder", "Ordner öffnen" },
    { "Anonymous (no stats and achievements)", "Anonym (ohne Stats und Achievements)" },
    { "Account", "Konto" },
    { "empty = last used account", "leer = zuletzt benutztes Konto" },
    { "Stored logins", "Gespeicherte Logins" },
    { "Password", "Passwort" },
    { "only for a new login", "nur für einen neuen Login" },
    { "Login with a QR code (Steam mobile app)", "Login per QR-Code (Steam-App)" },
    { "Log out", "Abmelden" },
    { "Start", "Starten" },
    { "Cancel", "Abbrechen" },
    { "Running ...", "Läuft ..." },
    { "Done", "Fertig" },
    { "Failed (exit code %d), see the log", "Fehlgeschlagen (Exit-Code %d), siehe Log" },
    { "Cancelled", "Abgebrochen" },
    { "Stored login deleted", "Gespeicherter Login gelöscht" },
    { "Scan this QR code with the Steam mobile app:", "Diesen QR-Code mit der Steam-App scannen:" },
    { "Steam refreshed the QR code. Already scanned it? Then just confirm in the app.", "Steam hat den QR-Code erneuert. Schon gescannt? Dann nur in der App bestätigen." },
    { "Steam Guard code from the mobile app:", "Steam-Guard-Code aus der Steam-App:" },
    { "Steam Guard code from the email to %s:", "Steam-Guard-Code aus der E-Mail an %s:" },
    { "The previous code was wrong", "Der vorige Code war falsch" },
    { "Send", "Senden" },
    { "Code sent, waiting for Steam ...", "Code gesendet, warte auf Steam ..." },
    { "Log", "Log" },
    { "Result: %s", "Ergebnis: %s" },
    { "No output of gen.emu.sharp for this game yet", "Noch keine Ausgabe von gen.emu.sharp für dieses Spiel" },
    { "The settings files are the same as the local ones", "Die Einstellungsdateien sind gleich wie die lokalen" },
    { "Folder %s: %d files", "Ordner %s: %d Dateien" },
    { "Folder controller: %d files, replaces the action sets (.txt) of the local controller folder", "Ordner controller: %d Dateien, ersetzt die Action-Sets (.txt) des lokalen controller-Ordners" },
    { "Not taken over: %s", "Nicht übernommen: %s" },
    { "Take over into steam_settings", "In steam_settings übernehmen" },
    { "Taken over, backup in %s", "Übernommen, Sicherung in %s" },
};

constexpr const char RELEASES_URL[] = "https://github.com/Mayo0x0/gen.emu.sharp/releases";

const ImVec4 color_ok{ 0.3f, 0.85f, 0.3f, 1.0f };
const ImVec4 color_warn{ 1.0f, 0.75f, 0.2f, 1.0f };
const ImVec4 color_error{ 1.0f, 0.35f, 0.35f, 1.0f };
const ImVec4 color_dim{ 0.6f, 0.6f, 0.6f, 1.0f };

std::string timestamp()
{
    char buf[32]{};
    std::time_t now = std::time(nullptr);
    std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", std::localtime(&now));
    return buf;
}

void draw_qr(const std::vector<std::vector<bool>> &rows)
{
    const float module = std::max(3.0f, std::floor(ImGui::GetFontSize() * 0.45f));
    size_t width = 0;
    for (const auto &r : rows) width = std::max(width, r.size());
    const float quiet = module * 4;
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImVec2 size{ (float)width * module + quiet * 2, (float)rows.size() * module + quiet * 2 };
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32_WHITE);
    for (size_t y = 0; y < rows.size(); ++y) {
        for (size_t x = 0; x < rows[y].size(); ++x) {
            if (!rows[y][x]) continue;
            ImVec2 a{ pos.x + quiet + (float)x * module, pos.y + quiet + (float)y * module };
            dl->AddRectFilled(a, ImVec2(a.x + module, a.y + module), IM_COL32_BLACK);
        }
    }
    ImGui::Dummy(size);
}

}

#define GT(id) (gbe_german() ? gt_texts[id].de : gt_texts[id].en)

const char *Steam_Overlay::gbe_gen_tab_name() const
{
    return GT(GT_Tab);
}

void Steam_Overlay::add_gbe_gen_font_text()
{
    for (const auto &t : gt_texts) {
        font_builder.AddText(t.en);
        font_builder.AddText(t.de);
    }
}

void Steam_Overlay::gbe_gen_read_output()
{
    const std::string tool_dir = local_storage->get_current_save_directory() + "gen.emu.sharp" + PATH_SEPARATOR;
    gbe_gen_output = gbe_genemu::output_dir(tool_dir, settings->get_local_game_id().AppID());
    gbe_gen_result.reset();
    gbe_gen_preview.reset();
    if (gbe_gen_output.empty()) return;
    gbe_gen_result = gbe_genemu::read_output(gbe_gen_output);
    gbe_gen_preview = gbe_editor->preview_files(gbe_gen_result->files);
}

void Steam_Overlay::render_gbe_gen_tab()
{
    const std::string tool_dir = local_storage->get_current_save_directory() + "gen.emu.sharp" + PATH_SEPARATOR;
    const uint32 appid = settings->get_local_game_id().AppID();

    if (!gbe_gen_accounts_read) {
        gbe_gen_accounts_read = true;
        gbe_gen_accounts = gbe_genemu::accounts(tool_dir);
        gbe_gen_read_output();
    }

    // a finished job stays for its log, it is handled once
    if (gbe_gen_job && gbe_gen_job->finished && !gbe_gen_job_handled) {
        gbe_gen_job_handled = true;
        const auto &job = *gbe_gen_job;
        if (job.ok) {
            gbe_set_status(GT(gbe_gen_job_logout ? GT_LoggedOut : GT_Done), false);
        } else if (job.cancel) {
            gbe_set_status(GT(GT_Cancelled), false);
        } else if (job.error.size()) {
            gbe_set_status(job.error, true);
        } else {
            char msg[128]{};
            snprintf(msg, sizeof(msg), GT(GT_Failed), job.exit_code);
            gbe_set_status(msg, true);
        }
        // a login creates or updates an account folder, a logout deletes it
        gbe_gen_accounts = gbe_genemu::accounts(tool_dir);
        if (!gbe_gen_job_logout) gbe_gen_read_output();
    }
    const bool busy = gbe_gen_job && !gbe_gen_job->finished;

    ImGui::TextWrapped(GT(GT_Info), appid);
    ImGui::Spacing();

    std::error_code ec{};
    if (!std::filesystem::is_regular_file(std::filesystem::u8path(tool_dir + gbe_genemu::exe_name()), ec)) {
        ImGui::TextColored(color_warn, GT(GT_Missing), gbe_genemu::exe_name());
        ImGui::TextUnformatted(tool_dir.c_str());
        if (ImGui::Button(GT(GT_OpenFolder))) gbe_open_folder(tool_dir);
        ImGui::SameLine();
        ImGui::TextColored(color_dim, "%s", GT(GT_Download));
        if (ImGui::IsItemClicked()) ImGui::SetClipboardText(RELEASES_URL);
        return;
    }

    ImGui::BeginDisabled(busy);
    ImGui::Checkbox(GT(GT_Anon), &gbe_gen_anon);
    ImGui::BeginDisabled(gbe_gen_anon);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 15);
    ImGui::InputTextWithHint(GT(GT_Account), GT(GT_AccountHint), gbe_gen_account, sizeof(gbe_gen_account));
    if (gbe_gen_accounts.size()) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
        if (ImGui::BeginCombo("##gen_accounts", GT(GT_Stored))) {
            for (const auto &a : gbe_gen_accounts) {
                if (ImGui::Selectable(a.c_str())) snprintf(gbe_gen_account, sizeof(gbe_gen_account), "%s", a.c_str());
            }
            ImGui::EndCombo();
        }
    }
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 15);
    ImGui::InputTextWithHint(GT(GT_Password), GT(GT_PasswordHint), gbe_gen_password, sizeof(gbe_gen_password), ImGuiInputTextFlags_Password);
    ImGui::Checkbox(GT(GT_Qr), &gbe_gen_qr);
    ImGui::EndDisabled();

    auto start = [&](std::vector<std::string> args, bool logout) {
        std::string account = common_helpers::string_strip(gbe_gen_account);
        if (account.size() && (logout || !gbe_gen_anon)) {
            args.push_back("-u");
            args.push_back(account);
        }
        std::string password = logout || gbe_gen_anon ? std::string{} : std::string(gbe_gen_password);
        // the password is only kept for one start
        std::fill(std::begin(gbe_gen_password), std::end(gbe_gen_password), '\0');
        gbe_gen_job = std::make_shared<gbe_genemu::Job>();
        gbe_gen_job_logout = logout;
        gbe_gen_job_handled = false;
        gbe_gen_code[0] = '\0';
        gbe_status.clear();
        gbe_genemu::start(gbe_gen_job, tool_dir, args, password);
        std::fill(password.begin(), password.end(), '\0');
    };

    if (ImGui::Button(GT(GT_Start))) {
        std::vector<std::string> args{ std::to_string(appid), "--nologcolor", "--codes-from-stdin" };
        if (gbe_gen_anon) args.push_back("--anon");
        else if (gbe_gen_qr) args.push_back("--qr");
        start(args, false);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(gbe_gen_anon || (gbe_gen_accounts.empty() && !gbe_gen_account[0]));
    if (ImGui::Button(GT(GT_Logout))) start({ "--logout", "--nologcolor" }, true);
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    if (busy) {
        ImGui::SameLine();
        if (ImGui::Button(GT(GT_Cancel))) gbe_genemu::stop(*gbe_gen_job);
        ImGui::SameLine();
        ImGui::TextUnformatted(GT(GT_Running));
    }

    if (gbe_gen_job) {
        auto &job = *gbe_gen_job;
        std::lock_guard lock(job.mutex);
        if (busy && job.qr.size()) {
            ImGui::Separator();
            ImGui::TextUnformatted(GT(GT_ScanQr));
            if (job.qr_refreshed) ImGui::TextColored(color_warn, "%s", GT(GT_QrRefreshed));
            draw_qr(job.qr);
        }
        if (busy && job.code_kind.size()) {
            ImGui::Separator();
            if (job.code_kind.rfind("email:", 0) == 0) ImGui::Text(GT(GT_CodeEmail), job.code_kind.substr(6).c_str());
            else ImGui::TextUnformatted(GT(GT_CodeApp));
            if (job.code_retry) ImGui::TextColored(color_error, "%s", GT(GT_CodeWrong));
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
            bool enter = ImGui::InputText("##gen_code", gbe_gen_code, sizeof(gbe_gen_code), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            if ((ImGui::Button(GT(GT_CodeSend)) || enter) && gbe_gen_code[0]) {
                // send_code locks the mutex itself
                std::string code = common_helpers::string_strip(gbe_gen_code);
                gbe_gen_code[0] = '\0';
                job.mutex.unlock();
                gbe_genemu::send_code(job, code);
                job.mutex.lock();
            }
        } else if (busy && job.code_sent) {
            ImGui::TextColored(color_dim, "%s", GT(GT_CodeWaiting));
        }

        if (ImGui::CollapsingHeader(GT(GT_Log), ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::BeginChild("##gen_log", ImVec2(0, ImGui::GetTextLineHeightWithSpacing() * 10), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
                for (const auto &line : job.log) ImGui::TextUnformatted(line.c_str());
                if (busy && ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.0f);
            }
            ImGui::EndChild();
        }
    }

    ImGui::Separator();
    if (gbe_gen_output.empty() || !gbe_gen_result) {
        ImGui::TextColored(color_dim, "%s", GT(GT_NoOutput));
        return;
    }
    ImGui::TextWrapped(GT(GT_Result), gbe_gen_output.c_str());
    ImGui::SameLine();
    if (ImGui::Button((std::string(GT(GT_OpenFolder)) + "##gen_out").c_str())) gbe_open_folder(gbe_gen_output);

    const auto &result = *gbe_gen_result;
    if (gbe_gen_preview && gbe_gen_preview->changes.size()) render_gbe_changes("##gen_changes", gbe_gen_preview->changes);
    else ImGui::TextColored(color_ok, "%s", GT(GT_NoChanges));
    for (const auto &f : result.folders) {
        if (f.first == "controller") ImGui::Text(GT(GT_FolderController), f.second);
        else ImGui::Text(GT(GT_Folder), f.first.c_str(), f.second);
    }
    if (result.skipped.size()) {
        std::string names{};
        for (const auto &s : result.skipped) names += (names.empty() ? "" : ", ") + s;
        ImGui::TextColored(color_dim, GT(GT_Skipped), names.c_str());
    }

    ImGui::BeginDisabled(busy || ((!gbe_gen_preview || gbe_gen_preview->changes.empty()) && result.folders.empty()));
    if (ImGui::Button(GT(GT_Apply))) {
        std::string backup = local_storage->get_current_save_directory() + "settings_backups" + PATH_SEPARATOR + timestamp() + PATH_SEPARATOR;
        std::string error{};
        if (gbe_genemu::apply(gbe_gen_output, result, *gbe_editor, gbe_editor->folders().local, backup, error)) {
            char msg[1024]{};
            snprintf(msg, sizeof(msg), GT(GT_Applied), backup.c_str());
            gbe_set_status(msg, false);
            gbe_restart_needed = true;
            gbe_edit_bufs.clear();
            gbe_list_name.clear();
            gbe_ach_current = -2;
            gbe_gen_read_output();
        } else {
            gbe_set_status(error, true);
        }
    }
    ImGui::EndDisabled();
}

#endif // EMU_OVERLAY
