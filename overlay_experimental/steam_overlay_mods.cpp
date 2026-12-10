// "Workshop mods" tab of the "GBE settings" window: own mods, import/export, compare with a friend, send mods.
// The file side lives in dll/workshop_mods.cpp, the transfer in dll/mod_share.cpp, this file is only the UI.

#include "overlay/steam_overlay.h"

#ifdef EMU_OVERLAY

#include "dll/dll.h"

using namespace gbe_mods;

namespace {

enum MT_Text : int {
    MT_Tab,
    MT_Info,
    MT_OpenMods,
    MT_CreateFolders,
    MT_Refresh,
    MT_Cancel,
    MT_Working,
    MT_OwnMods,
    MT_NoMods,
    MT_ColTitle,
    MT_ColFiles,
    MT_ColSize,
    MT_ColHash,
    MT_ColSource,
    MT_ColState,
    MT_Enabled,
    MT_Disabled,
    MT_DisabledTip,
    MT_Enable,
    MT_Disable,
    MT_Delete,
    MT_DeleteConfirm,
    MT_Yes,
    MT_DoneEnable,
    MT_DoneDisable,
    MT_DoneDelete,
    MT_SelectAll,
    MT_SelectNone,
    MT_Export,
    MT_Details,
    MT_DetailsTip,
    MT_Import,
    MT_ImportInfo,
    MT_OpenImports,
    MT_NoSources,
    MT_ImportSelected,
    MT_Installed,
    MT_NewId,
    MT_Create,
    MT_InvalidId,
    MT_Friends,
    MT_Friend,
    MT_Mine,
    MT_NoFriends,
    MT_Compare,
    MT_Send,
    MT_SendTip,
    MT_CompareWaiting,
    MT_CompareResult,
    MT_Same,
    MT_Different,
    MT_OnlyMine,
    MT_OnlyTheirs,
    MT_SelectForFriend,
    MT_Offer,
    MT_Accept,
    MT_Decline,
    MT_OfferSent,
    MT_Receiving,
    MT_Sending,
    MT_Received,
    MT_Sent,
    MT_TransferFailed,
    MT_Close,
    MT_OfferNotification,
    MT_DoneImport,
    MT_DoneExport,
    MT_DoneDetails,
    MT_DoneCreate,
    MT_FoldersCreated,
    MT_Hashing,
    MT_Importing,
    MT_Exporting,
    MT_CalcHashes,
    MT_CalcHashesTip,
    MT_NoHash,
    MT_HashMissing,
    MT_LoadingTitles,
    MT_Request,
    MT_RequestMissing,
    MT_RequestTip,
    MT_TheirRequest,
    MT_NotHere,
    MT_SendRequested,
    MT_MyRequest,
    MT_MyRequestFailed,
    MT_RequestNotification,

    MT_Count
};

struct MT_Pair { const char *en; const char *de; };

// shortcut: English + German only, other languages show English; move into steam_overlay_translations.h when translated
const MT_Pair mt_texts[MT_Count] = {
    { "Workshop mods", "Workshop-Mods" },
    { "Mods are stored in %s, changes apply after restarting the game.", "Mods liegen in %s, Änderungen wirken nach einem Neustart des Spiels." },
    { "Open mods folder", "Mods-Ordner öffnen" },
    { "Create folders", "Ordner anlegen" },
    { "Refresh", "Aktualisieren" },
    { "Cancel", "Abbrechen" },
    { "Working ...", "Läuft ..." },
    { "My mods (%d)", "Meine Mods (%d)" },
    { "No mods yet", "Noch keine Mods vorhanden" },
    { "Title", "Titel" },
    { "Files", "Dateien" },
    { "Size", "Größe" },
    { "Hash", "Hash" },
    { "Source", "Quelle" },
    { "State", "Status" },
    { "enabled", "aktiv" },
    { "disabled", "deaktiviert" },
    { "The game doesn't get this mod. The files stay, \"Enable\" brings it back.", "Das Spiel bekommt diesen Mod nicht. Die Dateien bleiben, \"Aktivieren\" holt ihn zurück." },
    { "Enable (%d)", "Aktivieren (%d)" },
    { "Disable (%d)", "Deaktivieren (%d)" },
    { "Delete (%d)", "Löschen (%d)" },
    { "Delete %d mods for good? This can't be undone.", "%d Mods endgültig löschen? Das lässt sich nicht rückgängig machen." },
    { "Delete", "Löschen" },
    { "%d mods enabled", "%d Mods aktiviert" },
    { "%d mods disabled", "%d Mods deaktiviert" },
    { "%d mods deleted", "%d Mods gelöscht" },
    { "Select all", "Alle auswählen" },
    { "Select none", "Keine auswählen" },
    { "Export (%d)", "Exportieren (%d)" },
    { "Get details from Steam (%d)", "Details von Steam holen (%d)" },
    { "Writes title, description, tags, owner, dates and the preview image into mods.json and mod_images (no account or key needed)", "Schreibt Titel, Beschreibung, Tags, Ersteller, Datum und Vorschaubild in mods.json und mod_images (ohne Konto oder Key)" },
    { "Import", "Importieren" },
    { "Found in Steam's workshop folder and in %s (exported folders, or mod folders named after their ID). A mod that is already there is replaced.", "Gefunden im Workshop-Ordner von Steam und in %s (exportierte Ordner oder Mod-Ordner mit der ID als Namen). Ein schon vorhandener Mod wird ersetzt." },
    { "Open imports folder", "Import-Ordner öffnen" },
    { "Nothing to import found", "Nichts zum Importieren gefunden" },
    { "Import (%d)", "Importieren (%d)" },
    { "installed", "vorhanden" },
    { "Workshop ID", "Workshop-ID" },
    { "Create mod folder", "Mod-Ordner anlegen" },
    { "The workshop ID must be a number", "Die Workshop-ID muss eine Zahl sein" },
    { "Friends", "Freunde" },
    { "Friend", "Freund" },
    { "Mine", "Meins" },
    { "No friends online", "Keine Freunde online" },
    { "Compare mods", "Mods vergleichen" },
    { "Send selected mods (%d)", "Ausgewählte Mods senden (%d)" },
    { "Sends the mods selected under \"My mods\", the friend has to accept first", "Sendet die unter \"Meine Mods\" ausgewählten Mods, der Freund muss erst annehmen" },
    { "Waiting for %s ... (the first time their mods have to be hashed)", "Warte auf %s ... (beim ersten Mal müssen die Mods dort erst gehasht werden)" },
    { "%d the same, %d different, %d only here, %d only at %s", "%d gleich, %d unterschiedlich, %d nur hier, %d nur bei %s" },
    { "same", "gleich" },
    { "different", "unterschiedlich" },
    { "only here", "nur hier" },
    { "only at friend", "nur beim Freund" },
    { "Select what the friend is missing", "Auswählen, was dem Freund fehlt" },
    { "%s wants to send you %d mods (%s)", "%s möchte dir %d Mods senden (%s)" },
    { "Accept", "Annehmen" },
    { "Decline", "Ablehnen" },
    { "%d mods (%s) offered, waiting for %s", "%d Mods (%s) angeboten, warte auf %s" },
    { "Receiving from %s", "Empfange von %s" },
    { "Sending to %s", "Sende an %s" },
    { "%d mods received from %s", "%d Mods von %s empfangen" },
    { "%d mods sent to %s", "%d Mods an %s gesendet" },
    { "Transfer with %s failed: %s", "Übertragung mit %s fehlgeschlagen: %s" },
    { "Close", "Schließen" },
    { "%s wants to send you %d mods. Open GBE settings > Workshop mods to accept.", "%s möchte dir %d Mods senden. Annehmen unter GBE-Einstellungen > Workshop-Mods." },
    { "%d mods imported", "%d Mods importiert" },
    { "%d mods exported to %s", "%d Mods exportiert nach %s" },
    { "Details of %d mods written", "Details von %d Mods geschrieben" },
    { "Mod folder created, put the mod's files into it", "Mod-Ordner angelegt, lege die Dateien des Mods dort ab" },
    { "Folders created", "Ordner angelegt" },
    { "Calculating hashes", "Berechne Hashes" },
    { "Importing", "Importiere" },
    { "Exporting", "Exportiere" },
    { "Calculate hashes", "Hashes berechnen" },
    { "Needed to compare and send mods, this also happens by itself then. Reads all new and changed mod files once.", "Nötig zum Vergleichen und Senden von Mods, passiert dann auch von selbst. Liest alle neuen und geänderten Mod-Dateien einmal." },
    { "no hash yet", "noch kein Hash" },
    { "%d of your mods have no hash yet", "%d deiner Mods haben noch keinen Hash" },
    { "Loading titles from Steam", "Lade Titel von Steam" },
    { "Request", "Anfordern" },
    { "Request missing mods (%d)", "Fehlende Mods anfordern (%d)" },
    { "Asks the friend to send this mod, it is received without asking you again", "Bittet den Freund, diesen Mod zu senden. Er wird ohne weitere Nachfrage empfangen" },
    { "%s asks you for %d mods", "%s bittet dich um %d Mods" },
    { "not here", "nicht vorhanden" },
    { "Send", "Senden" },
    { "Asked %s for %d mods, waiting for an answer", "%s um %d Mods gebeten, warte auf Antwort" },
    { "Request to %s: %s", "Anfrage an %s: %s" },
    { "%s asks you for %d mods. Open GBE settings > Workshop mods to send them.", "%s bittet dich um %d Mods. Senden unter GBE-Einstellungen > Workshop-Mods." },
};

const ImVec4 color_ok{ 0.3f, 0.85f, 0.3f, 1.0f };
const ImVec4 color_warn{ 1.0f, 0.75f, 0.2f, 1.0f };
const ImVec4 color_error{ 1.0f, 0.35f, 0.35f, 1.0f };
const ImVec4 color_dim{ 0.6f, 0.6f, 0.6f, 1.0f };

constexpr ImGuiTableFlags table_flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;

template<typename... Args>
std::string format(const char *text, Args... args)
{
    char buf[1024]{};
    snprintf(buf, sizeof(buf), text, args...);
    return buf;
}

std::string size_text(uint64 bytes)
{
    if (bytes >= 1024ull * 1024 * 1024) return format("%.2f GB", (double)bytes / (1024.0 * 1024 * 1024));
    if (bytes >= 1024ull * 1024) return format("%.1f MB", (double)bytes / (1024.0 * 1024));
    return format("%.1f KB", (double)bytes / 1024.0);
}

ImVec2 table_size(size_t rows)
{
    return ImVec2(0, ImGui::GetFrameHeightWithSpacing() * (float)(std::min<size_t>(rows, 9) + 1) + ImGui::GetStyle().ScrollbarSize);
}

void progress(uint64 done, uint64 total)
{
    const std::string label = size_text(done) + " / " + size_text(total);
    ImGui::ProgressBar(total ? (float)((double)done / (double)total) : 0.0f, ImVec2(ImGui::GetFontSize() * 18, 0), label.c_str());
}

}

#define MT(id) (gbe_german() ? mt_texts[id].de : mt_texts[id].en)

const char* Steam_Overlay::gbe_mods_tab_name() const
{
    return MT(MT_Tab);
}

void Steam_Overlay::add_gbe_mods_font_text()
{
    for (const auto &t : mt_texts) {
        font_builder.AddText(t.en);
        font_builder.AddText(t.de);
    }
}

void Steam_Overlay::gbe_mods_start(Mods_Action action, std::function<bool(Job &)> work)
{
    if (gbe_mods_job) return;
    gbe_mods_job = std::make_shared<Job>();
    gbe_mods_action = action;
    start(gbe_mods_job, std::move(work));
}

void Steam_Overlay::gbe_mods_start_scan(Mods_Action action, std::function<bool(uint64 id)> want_hash)
{
    const std::string settings_dir = Local_Storage::get_game_settings_path();
    const uint32 appid = settings->get_local_game_id().AppID();
    const std::string import_dir = local_storage->get_current_save_directory() + "imports" + PATH_SEPARATOR;
    const std::string game_dir = get_full_program_path();
    gbe_mods_start(action, [=](Job &job) {
        job.sources = find_sources(steam_workshop_dirs(appid, game_dir), import_dir, appid);
        return scan(settings_dir, job, want_hash);
    });
}

void Steam_Overlay::gbe_mods_offer()
{
    std::vector<Mod> mods{};
    for (const auto &m : gbe_mods_list) if (gbe_mods_send.count(m.id)) mods.push_back(m);
    auto &share = get_steam_client()->steam_friends->mod_share;
    if (!gbe_mods_answer) share->offer(gbe_mods_send_to, mods);
    else if (!share->answer_request(gbe_mods_send_to, mods)) gbe_set_status("the request was withdrawn", true);
    gbe_mods_send_to = 0;
    gbe_mods_answer = false;
}

// steam callback thread, global_mutex is held
void Steam_Overlay::gbe_mods_check_offers()
{
    auto &share = get_steam_client()->steam_friends->mod_share;
    for (auto id : share->take_new_offers()) {
        const std::string name = get_steam_client()->steam_friends->GetFriendPersonaName((uint64)id);
        for (const auto &t : share->transfers()) {
            if (t.incoming && t.friend_id == id) add_chat_message_notification(format(MT(MT_OfferNotification), name.c_str(), (int)t.mods.size()));
        }
    }
    for (auto id : share->take_new_requests()) {
        const std::string name = get_steam_client()->steam_friends->GetFriendPersonaName((uint64)id);
        for (const auto &r : share->requests()) {
            if (r.theirs && r.friend_id == id) add_chat_message_notification(format(MT(MT_RequestNotification), name.c_str(), (int)r.mods.size()));
        }
    }
}

void Steam_Overlay::render_gbe_mods_tab()
{
    const std::string settings_dir = Local_Storage::get_game_settings_path();
    const std::string mods_dir = settings_dir + "mods" + PATH_SEPARATOR;

    if (gbe_mods_job && gbe_mods_job->finished) {
        auto job = std::move(gbe_mods_job);
        if (gbe_mods_action == Mods_Action::Titles) {
            // nice to have, so offline or a Steam error stays quiet
            gbe_mods_titles.insert(job->titles.begin(), job->titles.end());
            job->ok = true;
        }
        const bool listing = gbe_mods_action == Mods_Action::Scan || gbe_mods_action == Mods_Action::Hash;
        // a cancelled hash calculation still has a usable list
        if (listing && (job->ok || job->mods.size())) {
            gbe_mods_list = std::move(job->mods);
            gbe_mods_sources = std::move(job->sources);
            std::set<uint64> ids{};
            for (const auto &m : gbe_mods_list) if (gbe_mods_selected.count(m.id)) ids.insert(m.id);
            gbe_mods_selected = std::move(ids);
            std::set<std::string> dirs{};
            for (const auto &s : gbe_mods_sources) if (gbe_mods_sources_selected.count(s.dir)) dirs.insert(s.dir);
            gbe_mods_sources_selected = std::move(dirs);
        }
        if (listing) gbe_mods_scanned = true;

        if (!job->ok) {
            if (!job->cancel) gbe_set_status(job->error, true);
            gbe_mods_rescan = gbe_mods_rescan || !listing; // some mods may be done already
            gbe_mods_send_to = 0;
        } else {
            switch (gbe_mods_action) {
            case Mods_Action::Scan: break;
            case Mods_Action::Titles: break;
            case Mods_Action::Hash: if (gbe_mods_send_to) gbe_mods_offer(); break;
            case Mods_Action::Import:
                gbe_set_status(format(MT(MT_DoneImport), job->count), false);
                gbe_mods_sources_selected.clear();
            break;
            case Mods_Action::Export: gbe_set_status(format(MT(MT_DoneExport), job->count, job->path.c_str()), false); break;
            case Mods_Action::Details: gbe_set_status(format(MT(MT_DoneDetails), job->count), false); break;
            case Mods_Action::Create:
                gbe_set_status(MT(MT_DoneCreate), false);
                gbe_open_folder(job->path);
            break;
            }
            if (!listing && gbe_mods_action != Mods_Action::Export && gbe_mods_action != Mods_Action::Titles) {
                gbe_restart_needed = true;
                gbe_mods_rescan = true;
            }
        }
    }

    ImGui::TextWrapped(MT(MT_Info), mods_dir.c_str());
    if (ImGui::Button(MT(MT_OpenMods))) gbe_open_folder(mods_dir);
    ImGui::SameLine();
    ImGui::BeginDisabled(!!gbe_mods_job);
    if (ImGui::Button(MT(MT_CreateFolders))) {
        std::string error{};
        if (create_structure(settings_dir, 0, error)) gbe_set_status(MT(MT_FoldersCreated), false);
        else gbe_set_status(error, true);
    }
    ImGui::SameLine();
    if (ImGui::Button(MT(MT_Refresh))) gbe_mods_rescan = true;
    ImGui::EndDisabled();

    if (gbe_mods_rescan && !gbe_mods_job) {
        gbe_mods_rescan = false;
        gbe_mods_start_scan(Mods_Action::Scan, [](uint64) { return false; });
    } else if (gbe_mods_scanned && !gbe_mods_job) {
        // titles of the mods in Steam's workshop folder, asked once per id and game start
        std::vector<uint64> ids{};
        for (const auto &s : gbe_mods_sources) {
            if (!s.entry.contains("title") && !gbe_mods_titles.count(s.id) && gbe_mods_titles_asked.insert(s.id).second) ids.push_back(s.id);
        }
        if (ids.size()) {
            const uint32 appid = settings->get_local_game_id().AppID();
            gbe_mods_start(Mods_Action::Titles, [ids, appid](Job &job) {
                lan_only_allow_this_thread();
                return fetch_titles(ids, appid, gbe_achgen::curl_http_post(), job);
            });
        }
    }
    if (gbe_mods_hash_all && !gbe_mods_job) {
        gbe_mods_hash_all = false;
        gbe_mods_start_scan(Mods_Action::Hash, [](uint64) { return true; });
    }
    if (gbe_mods_job) {
        ImGui::SameLine();
        if (ImGui::Button(MT(MT_Cancel))) gbe_mods_job->cancel = true;
        ImGui::SameLine();
        int label = MT_Working;
        if (gbe_mods_action == Mods_Action::Hash) label = MT_Hashing;
        else if (gbe_mods_action == Mods_Action::Titles) label = MT_LoadingTitles;
        else if (gbe_mods_action == Mods_Action::Import) label = MT_Importing;
        else if (gbe_mods_action == Mods_Action::Export) label = MT_Exporting;
        ImGui::TextUnformatted(MT(label));
        if (label != MT_Working) {
            ImGui::SameLine();
            progress(gbe_mods_job->done, gbe_mods_job->total);
        }
    }

    if (ImGui::BeginChild("##gbemods")) {
        render_gbe_mods_transfers();
        render_gbe_mods_requests();
        if (gbe_mods_scanned) {
            render_gbe_mods_own();
            render_gbe_mods_import();
            render_gbe_mods_compare();
        }
    }
    ImGui::EndChild();
}

void Steam_Overlay::render_gbe_mods_transfers()
{
    auto &share = get_steam_client()->steam_friends->mod_share;
    std::set<uint64> received{};
    for (const auto &t : share->transfers()) {
        std::string name = std::to_string(t.friend_id);
        for (const auto &f : friends) if (f.first.id() == t.friend_id) name = f.first.name();
        const int count = (int)t.mods.size();

        ImGui::PushID((int)t.friend_id);
        ImGui::PushID(t.incoming);
        const char *button = MT(MT_Cancel);
        switch (t.state) {
        case Share::State::Waiting:
            if (t.incoming) {
                ImGui::TextColored(color_warn, MT(MT_Offer), name.c_str(), count, size_text(t.total).c_str());
                ImGui::SameLine();
                if (ImGui::Button(MT(MT_Accept))) share->accept(t.friend_id);
                button = MT(MT_Decline);
            } else {
                ImGui::Text(MT(MT_OfferSent), count, size_text(t.total).c_str(), name.c_str());
            }
        break;
        case Share::State::Running:
            ImGui::Text(MT(t.incoming ? MT_Receiving : MT_Sending), name.c_str());
            ImGui::SameLine();
            progress(t.done, t.total);
        break;
        case Share::State::Done:
            ImGui::TextColored(color_ok, MT(t.incoming ? MT_Received : MT_Sent), count, name.c_str());
            button = MT(MT_Close);
        break;
        case Share::State::Failed:
            ImGui::TextColored(color_error, MT(MT_TransferFailed), name.c_str(), t.error.c_str());
            button = MT(MT_Close);
        break;
        }
        ImGui::SameLine();
        if (ImGui::Button(button)) share->cancel(t.friend_id, t.incoming);

        if (t.incoming && t.state == Share::State::Waiting) {
            for (size_t i = 0; i < t.mods.size() && i < 10; ++i) ImGui::BulletText("%s (%llu)", t.mods[i].second.c_str(), (unsigned long long)t.mods[i].first);
            if (t.mods.size() > 10) ImGui::BulletText("...");
        }
        // also after a failure, the mods before it are installed
        if (t.incoming && t.state >= Share::State::Done) {
            received.insert(t.friend_id);
            if (!gbe_mods_received.count(t.friend_id)) {
                gbe_mods_rescan = true;
                gbe_restart_needed = true;
            }
        }
        ImGui::PopID();
        ImGui::PopID();
    }
    gbe_mods_received = std::move(received);
}

void Steam_Overlay::render_gbe_mods_requests()
{
    auto &share = get_steam_client()->steam_friends->mod_share;
    std::map<uint64, const Mod *> own{};
    for (const auto &m : gbe_mods_list) own[m.id] = &m;

    for (const auto &r : share->requests()) {
        std::string name = std::to_string(r.friend_id);
        for (const auto &f : friends) if (f.first.id() == r.friend_id) name = f.first.name();
        ImGui::PushID((int)r.friend_id);
        ImGui::PushID(r.theirs);
        if (!r.theirs) {
            if (r.error.empty()) ImGui::Text(MT(MT_MyRequest), name.c_str(), (int)r.mods.size());
            else ImGui::TextColored(color_error, MT(MT_MyRequestFailed), name.c_str(), r.error.c_str());
            ImGui::SameLine();
            if (ImGui::Button(MT(r.error.empty() ? MT_Cancel : MT_Close))) share->drop_request(r.friend_id, false, "cancelled");
        } else {
            ImGui::TextColored(color_warn, MT(MT_TheirRequest), name.c_str(), (int)r.mods.size());
            std::set<uint64> here{};
            for (auto id : r.mods) if (own.count(id)) here.insert(id);
            ImGui::SameLine();
            ImGui::BeginDisabled(here.empty() || gbe_mods_job);
            if (ImGui::Button(MT(MT_SendRequested))) {
                // offered once their hashes are known, see gbe_mods_offer()
                gbe_mods_send_to = r.friend_id;
                gbe_mods_answer = true;
                gbe_mods_send = here;
                gbe_mods_start_scan(Mods_Action::Hash, [here](uint64 id) { return here.count(id) > 0; });
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button(MT(MT_Decline))) share->drop_request(r.friend_id, true, "declined");
            for (size_t i = 0; i < r.mods.size() && i < 10; ++i) {
                auto m = own.find(r.mods[i]);
                if (m != own.end()) ImGui::BulletText("%s (%llu)", m->second->title.c_str(), (unsigned long long)r.mods[i]);
                else ImGui::BulletText("%llu: %s", (unsigned long long)r.mods[i], MT(MT_NotHere));
            }
            if (r.mods.size() > 10) ImGui::BulletText("...");
        }
        ImGui::PopID();
        ImGui::PopID();
    }
}

void Steam_Overlay::render_gbe_mods_own()
{
    ImGui::SeparatorText(format(MT(MT_OwnMods), (int)gbe_mods_list.size()).c_str());
    if (gbe_mods_list.empty()) {
        ImGui::TextColored(color_dim, "%s", MT(MT_NoMods));
        return;
    }

    const std::string settings_dir = Local_Storage::get_game_settings_path();
    const uint32 appid = settings->get_local_game_id().AppID();
    const std::vector<uint64> ids(gbe_mods_selected.begin(), gbe_mods_selected.end());

    if (ImGui::Button(MT(MT_SelectAll))) for (const auto &m : gbe_mods_list) gbe_mods_selected.insert(m.id);
    ImGui::SameLine();
    if (ImGui::Button(MT(MT_SelectNone))) gbe_mods_selected.clear();
    ImGui::SameLine();
    ImGui::BeginDisabled(ids.empty() || gbe_mods_job);
    if (ImGui::Button((format(MT(MT_Export), (int)ids.size()) + "###modexport").c_str())) {
        const std::string export_dir = local_storage->get_current_save_directory() + "exports" + PATH_SEPARATOR;
        gbe_mods_start(Mods_Action::Export, [=](Job &job) { return export_mods(ids, appid, settings_dir, export_dir, job); });
    }
    ImGui::SameLine();
    if (ImGui::Button((format(MT(MT_Details), (int)ids.size()) + "###moddetails").c_str())) {
        gbe_mods_start(Mods_Action::Details, [=](Job &job) {
            lan_only_allow_this_thread();
            return update_details(ids, appid, settings_dir, gbe_achgen::curl_http_post(), gbe_achgen::curl_http_get(), job);
        });
    }
    ImGui::SetItemTooltip("%s", MT(MT_DetailsTip));
    ImGui::EndDisabled();
    const bool hash_missing = std::any_of(gbe_mods_list.begin(), gbe_mods_list.end(), [](const Mod &m) { return m.hash.empty(); });
    ImGui::SameLine();
    ImGui::BeginDisabled(!hash_missing || gbe_mods_job);
    if (ImGui::Button(MT(MT_CalcHashes))) gbe_mods_hash_all = true;
    ImGui::SetItemTooltip("%s", MT(MT_CalcHashesTip));
    ImGui::EndDisabled();

    // a running job may read these files, so wait for it
    ImGui::BeginDisabled(ids.empty() || gbe_mods_job);
    auto done = [&](bool ok, const std::string &error, int text) {
        if (ok) gbe_set_status(format(MT(text), (int)ids.size()), false);
        else gbe_set_status(error, true);
        gbe_mods_rescan = true;
        gbe_restart_needed = true;
    };
    for (bool enable : { true, false }) {
        if (ImGui::Button((format(MT(enable ? MT_Enable : MT_Disable), (int)ids.size()) + (enable ? "###modon" : "###modoff")).c_str())) {
            std::string error{};
            done(set_enabled(settings_dir, ids, enable, error), error, enable ? MT_DoneEnable : MT_DoneDisable);
        }
        ImGui::SameLine();
    }
    if (ImGui::Button((format(MT(MT_Delete), (int)ids.size()) + "###moddelete").c_str())) ImGui::OpenPopup("##moddelete");
    ImGui::EndDisabled();
    if (ImGui::BeginPopup("##moddelete")) {
        ImGui::TextUnformatted(format(MT(MT_DeleteConfirm), (int)ids.size()).c_str());
        if (ImGui::Button(MT(MT_Yes))) {
            std::string error{};
            done(delete_mods(settings_dir, ids, error), error, MT_DoneDelete);
            gbe_mods_selected.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(MT(MT_Cancel))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (!ImGui::BeginTable("##ownmods", 7, table_flags, table_size(gbe_mods_list.size()))) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("ID", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn(MT(MT_ColTitle));
    ImGui::TableSetupColumn(MT(MT_ColFiles), ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn(MT(MT_ColSize), ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn(MT(MT_ColHash), ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn(MT(MT_ColState), ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();
    ImGuiListClipper clipper;
    clipper.Begin((int)gbe_mods_list.size());
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const auto &m = gbe_mods_list[(size_t)i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            bool on = gbe_mods_selected.count(m.id) > 0;
            if (ImGui::Checkbox(("##mod" + std::to_string(m.id)).c_str(), &on)) {
                if (on) gbe_mods_selected.insert(m.id);
                else gbe_mods_selected.erase(m.id);
            }
            ImGui::TableNextColumn();
            ImGui::Text("%llu", (unsigned long long)m.id);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(m.title.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%u", m.file_count);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(size_text(m.size).c_str());
            ImGui::TableNextColumn();
            if (m.hash.size()) {
                ImGui::TextUnformatted(m.hash.substr(0, 8).c_str());
                ImGui::SetItemTooltip("SHA-256: %s", m.hash.c_str());
            } else {
                ImGui::TextColored(color_dim, "-");
            }
            ImGui::TableNextColumn();
            if (m.enabled) {
                ImGui::TextColored(color_ok, "%s", MT(MT_Enabled));
            } else {
                ImGui::TextColored(color_dim, "%s", MT(MT_Disabled));
                ImGui::SetItemTooltip("%s", MT(MT_DisabledTip));
            }
        }
    }
    ImGui::EndTable();
}

void Steam_Overlay::render_gbe_mods_import()
{
    const std::string settings_dir = Local_Storage::get_game_settings_path();
    const std::string import_dir = local_storage->get_current_save_directory() + "imports" + PATH_SEPARATOR;

    ImGui::SeparatorText(MT(MT_Import));
    ImGui::TextWrapped(MT(MT_ImportInfo), import_dir.c_str());
    if (ImGui::Button(MT(MT_OpenImports))) gbe_open_folder(import_dir);

    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
    ImGui::InputTextWithHint("##newmod", MT(MT_NewId), gbe_mods_new_id, sizeof(gbe_mods_new_id), ImGuiInputTextFlags_CharsDecimal);
    ImGui::SameLine();
    ImGui::BeginDisabled(!!gbe_mods_job);
    if (ImGui::Button(MT(MT_Create))) {
        const uint64 id = parse_id(gbe_mods_new_id);
        const uint32 appid = settings->get_local_game_id().AppID();
        if (!id) {
            gbe_set_status(MT(MT_InvalidId), true);
        } else {
            gbe_mods_new_id[0] = '\0';
            gbe_mods_start(Mods_Action::Create, [=](Job &job) {
                if (!create_structure(settings_dir, id, job.error)) return false;
                job.path = settings_dir + "mods" + PATH_SEPARATOR + std::to_string(id);
                // the folder is usable without the details, e.g. offline or for a mod that isn't on Steam
                Job details{};
                lan_only_allow_this_thread();
                update_details({ id }, appid, settings_dir, gbe_achgen::curl_http_post(), gbe_achgen::curl_http_get(), details);
                return true;
            });
        }
    }
    ImGui::EndDisabled();

    if (gbe_mods_sources.empty()) {
        ImGui::TextColored(color_dim, "%s", MT(MT_NoSources));
        return;
    }

    std::map<uint64, const Mod *> own{};
    for (const auto &m : gbe_mods_list) own[m.id] = &m;

    ImGui::PushID("import");
    // one source per mod
    auto select = [this](const Source &s) {
        for (const auto &o : gbe_mods_sources) if (o.id == s.id) gbe_mods_sources_selected.erase(o.dir);
        gbe_mods_sources_selected.insert(s.dir);
    };
    if (ImGui::Button(MT(MT_SelectAll))) for (const auto &s : gbe_mods_sources) select(s);
    ImGui::SameLine();
    if (ImGui::Button(MT(MT_SelectNone))) gbe_mods_sources_selected.clear();
    ImGui::SameLine();
    ImGui::BeginDisabled(gbe_mods_sources_selected.empty() || gbe_mods_job);
    if (ImGui::Button((format(MT(MT_ImportSelected), (int)gbe_mods_sources_selected.size()) + "###modimport").c_str())) {
        std::vector<Source> sources{};
        for (const auto &s : gbe_mods_sources) if (gbe_mods_sources_selected.count(s.dir)) sources.push_back(s);
        const uint32 appid = settings->get_local_game_id().AppID();
        gbe_mods_start(Mods_Action::Import, [=](Job &job) {
            if (!import_mods(sources, settings_dir, job)) return false;
            // Steam's folders hold no titles, the import is fine without them
            std::vector<uint64> ids{};
            for (const auto &s : sources) if (!s.entry.contains("title")) ids.push_back(s.id);
            Job details{};
            lan_only_allow_this_thread();
            if (ids.size()) update_details(ids, appid, settings_dir, gbe_achgen::curl_http_post(), gbe_achgen::curl_http_get(), details);
            return true;
        });
    }
    ImGui::EndDisabled();

    if (ImGui::BeginTable("##modsources", 5, table_flags, table_size(gbe_mods_sources.size()))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("ID", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn(MT(MT_ColTitle));
        ImGui::TableSetupColumn(MT(MT_ColSource));
        ImGui::TableSetupColumn(MT(MT_ColState), ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        ImGuiListClipper clipper;
        clipper.Begin((int)gbe_mods_sources.size());
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const auto &s = gbe_mods_sources[(size_t)i];
                const auto mine = own.find(s.id);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                bool on = gbe_mods_sources_selected.count(s.dir) > 0;
                if (ImGui::Checkbox(("##src" + s.dir).c_str(), &on)) {
                    if (on) select(s);
                    else gbe_mods_sources_selected.erase(s.dir);
                }
                ImGui::TableNextColumn();
                ImGui::Text("%llu", (unsigned long long)s.id);
                ImGui::TableNextColumn();
                auto steam_title = gbe_mods_titles.find(s.id);
                std::string title = s.entry.value("title", mine != own.end() ? mine->second->title : std::string());
                if (!s.entry.contains("title") && steam_title != gbe_mods_titles.end()) title = steam_title->second;
                ImGui::TextUnformatted(title.c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(s.origin.c_str());
                ImGui::SetItemTooltip("%s", s.dir.c_str());
                ImGui::TableNextColumn();
                if (mine != own.end()) ImGui::TextColored(color_dim, "%s", MT(MT_Installed));
            }
        }
        ImGui::EndTable();
    }
    ImGui::PopID();
}

void Steam_Overlay::render_gbe_mods_compare()
{
    auto &share = get_steam_client()->steam_friends->mod_share;
    ImGui::SeparatorText(MT(MT_Friends));

    const uint32 appid = settings->get_local_game_id().AppID();
    std::map<uint64, std::string> online{};
    for (const auto &f : friends) if (f.first.appid() == appid) online[f.first.id()] = f.first.name();
    if (online.empty()) {
        ImGui::TextColored(color_dim, "%s", MT(MT_NoFriends));
        return;
    }
    if (!online.count(gbe_mods_friend)) gbe_mods_friend = online.begin()->first;
    const std::string name = online[gbe_mods_friend];

    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
    if (ImGui::BeginCombo(MT(MT_Friend), name.c_str())) {
        for (const auto &f : online) {
            ImGui::PushID((int)f.first);
            if (ImGui::Selectable(f.second.c_str(), f.first == gbe_mods_friend)) gbe_mods_friend = f.first;
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    int unhashed = 0;
    for (const auto &m : gbe_mods_list) unhashed += m.hash.empty() ? 1 : 0;
    if (ImGui::Button(MT(MT_Compare))) {
        share->request_list(gbe_mods_friend);
        gbe_mods_hash_all = unhashed > 0;
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(gbe_mods_selected.empty() || gbe_mods_job);
    if (ImGui::Button((format(MT(MT_Send), (int)gbe_mods_selected.size()) + "###modsend").c_str())) {
        // offered once the hashes of these mods are known, at once when they already are
        gbe_mods_send_to = gbe_mods_friend;
        gbe_mods_answer = false;
        gbe_mods_send = gbe_mods_selected;
        gbe_mods_start_scan(Mods_Action::Hash, [ids = gbe_mods_send](uint64 id) { return ids.count(id) > 0; });
    }
    ImGui::SetItemTooltip("%s", MT(MT_SendTip));
    ImGui::EndDisabled();

    share->get_list(gbe_mods_theirs);
    const auto &theirs = gbe_mods_theirs;
    if (theirs.friend_id != gbe_mods_friend) return;
    if (theirs.waiting) {
        ImGui::Text(MT(MT_CompareWaiting), name.c_str());
        return;
    }
    if (theirs.error.size()) {
        ImGui::TextColored(color_error, "%s: %s", name.c_str(), theirs.error.c_str());
        return;
    }

    struct Row { const Mod *mine = nullptr, *theirs = nullptr; };
    std::map<uint64, Row> rows{};
    for (const auto &m : gbe_mods_list) rows[m.id].mine = &m;
    for (const auto &m : theirs.mods) rows[m.id].theirs = &m;
    auto state = [](const Row &r) {
        if (!r.theirs) return MT_OnlyMine;
        if (!r.mine) return MT_OnlyTheirs;
        if (r.mine->hash.empty()) return MT_NoHash;
        return r.mine->hash == r.theirs->hash ? MT_Same : MT_Different;
    };
    std::map<int, int> count{};
    for (const auto &r : rows) ++count[state(r.second)];
    ImGui::Text(MT(MT_CompareResult), count[MT_Same], count[MT_Different], count[MT_OnlyMine], count[MT_OnlyTheirs], name.c_str());
    if (count[MT_NoHash]) ImGui::TextColored(color_warn, MT(MT_HashMissing), count[MT_NoHash]);
    if (rows.empty()) return;

    if (ImGui::Button(MT(MT_SelectForFriend))) {
        gbe_mods_selected.clear();
        for (const auto &r : rows) if (state(r.second) == MT_OnlyMine) gbe_mods_selected.insert(r.first);
    }
    ImGui::SameLine();
    std::vector<uint64> missing{};
    for (const auto &r : rows) if (state(r.second) == MT_OnlyTheirs) missing.push_back(r.first);
    ImGui::BeginDisabled(missing.empty());
    if (ImGui::Button((format(MT(MT_RequestMissing), (int)missing.size()) + "###modreqall").c_str())) share->request_mods(gbe_mods_friend, missing);
    ImGui::SetItemTooltip("%s", MT(MT_RequestTip));
    ImGui::EndDisabled();

    if (!ImGui::BeginTable("##modcompare", 6, table_flags, table_size(rows.size()))) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("ID", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn(MT(MT_ColTitle));
    ImGui::TableSetupColumn(MT(MT_Mine), ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn(MT(MT_Friend), ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn(MT(MT_ColState), ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();
    for (const auto &r : rows) {
        const int st = state(r.second);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::Text("%llu", (unsigned long long)r.first);
        ImGui::TableNextColumn();
        ImGui::TextUnformatted((r.second.mine ? r.second.mine : r.second.theirs)->title.c_str());
        for (const Mod *m : { r.second.mine, r.second.theirs }) {
            ImGui::TableNextColumn();
            if (!m || m->hash.empty()) continue;
            if (!m->enabled) {
                ImGui::TextColored(color_dim, "(%s)", MT(MT_Disabled));
                ImGui::SameLine();
            }
            ImGui::TextUnformatted(m->hash.substr(0, 8).c_str());
            ImGui::SetItemTooltip("SHA-256: %s\n%u, %s", m->hash.c_str(), m->file_count, size_text(m->size).c_str());
        }
        ImGui::TableNextColumn();
        ImGui::TextColored(st == MT_Same ? color_ok : st == MT_Different ? color_error : color_warn, "%s", MT(st));
        ImGui::TableNextColumn();
        if (st == MT_OnlyTheirs || st == MT_Different) {
            ImGui::PushID((int)r.first);
            if (ImGui::SmallButton(MT(MT_Request))) share->request_mods(gbe_mods_friend, { r.first });
            ImGui::SetItemTooltip("%s", MT(MT_RequestTip));
            ImGui::PopID();
        }
    }
    ImGui::EndTable();
}

#endif // EMU_OVERLAY
