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

#include "dll/mod_share.h"

namespace gbe_mods {

namespace fs = std::filesystem;

static constexpr size_t WINDOW = 8;                      // chunks in flight, keeps the send queues short for the game's own traffic
static constexpr size_t MAX_JSON_SIZE = 4 * 1024 * 1024; // the relay transport drops much larger messages
static constexpr size_t MAX_OFFERED_MODS = 1000;
static constexpr auto RETRY_AFTER = std::chrono::seconds(10);
static constexpr int MAX_RETRIES = 3;
static constexpr auto SENDER_TIMEOUT = std::chrono::seconds(60);
static constexpr auto LIST_TIMEOUT = std::chrono::minutes(5); // the friend may have to hash many GB first

static uint64 new_id()
{
    static std::atomic<uint64> counter{ 0 };
    const uint64 id = ((uint64)std::chrono::system_clock::now().time_since_epoch().count() << 8) + (++counter & 0xFF);
    return id ? id : 1;
}

static std::string to_bytes(const nlohmann::json &j)
{
    return j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

static bool is_sha256(const std::string &s)
{
    return s.size() == 64 && s.find_first_not_of("0123456789abcdef") == std::string::npos;
}

static uint64 transfer_size(const Mod &m)
{
    uint64 n = m.size;
    for (const auto &f : m.images) n += f.size;
    return n;
}

static nlohmann::json mod_summary(const Mod &m, uint64 size)
{
    return { { "id", m.id }, { "title", m.title }, { "hash", m.hash }, { "size", size }, { "files", m.file_count }, { "enabled", m.enabled } };
}

// list of mod_summary() from the network, files/entry stay empty
static bool parse_summaries(const std::string &bytes, std::vector<Mod> &mods)
{
    mods.clear();
    if (bytes.size() > MAX_JSON_SIZE) return false;
    const auto j = nlohmann::json::parse(bytes, nullptr, false);
    if (!j.is_array()) return false;
    std::set<uint64> seen{};
    for (const auto &e : j) {
        if (!e.is_object()) return false;
        try {
            Mod m{};
            m.id = e.value("id", (uint64)0);
            m.title = e.value("title", std::string()).substr(0, 512);
            m.hash = e.value("hash", std::string());
            m.size = e.value("size", (uint64)0);
            m.file_count = e.value("files", 0u);
            m.enabled = e.value("enabled", true); // missing in older versions
            if (!m.id || !is_sha256(m.hash) || !seen.insert(m.id).second) return false;
            mods.push_back(std::move(m));
        } catch (...) { // wrong type
            return false;
        }
    }
    return true;
}

static nlohmann::json files_json(const std::vector<File_Entry> &files)
{
    auto out = nlohmann::json::array();
    for (const auto &f : files) out.push_back({ f.path, f.size, f.sha256 });
    return out;
}

static bool parse_files(const nlohmann::json &j, std::vector<File_Entry> &files)
{
    if (!j.is_array()) return false;
    for (const auto &e : j) {
        if (!e.is_array() || e.size() != 3 || !e[0].is_string() || !e[1].is_number_unsigned() || !e[2].is_string()) return false;
        File_Entry f{ e[0].get<std::string>(), e[1].get<uint64>(), e[2].get<std::string>() };
        if (!safe_path(f.path) || !is_sha256(f.sha256)) return false;
        files.push_back(std::move(f));
    }
    return true;
}

Share::Share(const std::string &settings_dir, Send send) :
    settings_dir(settings_dir), send(std::move(send))
{
}

void Share::set_appid(uint32 id)
{
    appid = id;
}

Share::~Share()
{
    if (scan_job) scan_job->cancel = true;
    for (auto &in : incoming) {
        if (in.second.state == State::Running) close_files(in.second);
    }
}

Mod_Sync Share::make(Mod_Sync::Types type, uint64 request_id) const
{
    Mod_Sync msg{};
    msg.set_type(type);
    msg.set_request_id(request_id);
    msg.set_appid(appid);
    return msg;
}

// ---------------------------------------------------------------- called by the overlay

void Share::request_list(uint64 friend_id)
{
    std::lock_guard lock(mutex);
    list.friend_id = friend_id;
    list.waiting = true;
    list.error.clear();
    list.mods.clear();
    ++list.revision;
    list_request = new_id();
    list_sent = Clock::now();
    outbox.emplace_back(friend_id, make(Mod_Sync::LIST_REQUEST, list_request));
}

void Share::get_list(List_View &view) const
{
    std::lock_guard lock(mutex);
    if (view.revision != list.revision) view.mods = list.mods;
    view.friend_id = list.friend_id;
    view.waiting = list.waiting;
    view.error = list.error;
    view.revision = list.revision;
}

void Share::offer(uint64 friend_id, const std::vector<Mod> &mods)
{
    std::lock_guard lock(mutex);
    offer_locked(friend_id, mods, 0);
}

void Share::offer_locked(uint64 friend_id, const std::vector<Mod> &mods, uint64 answer_to)
{
    if (mods.empty() || mods.size() > MAX_OFFERED_MODS) return;
    auto &out = outgoing[friend_id];
    if (out.state == State::Running) return; // one at a time per friend
    out = Outgoing{};
    out.offer_id = new_id();
    auto j = nlohmann::json::array();
    for (const auto &m : mods) {
        if (m.files.empty() || m.hash.empty()) continue;
        j.push_back(mod_summary(m, transfer_size(m)));
        out.total += transfer_size(m);
        out.mods.push_back(m);
    }
    if (out.mods.empty()) {
        outgoing.erase(friend_id);
        return;
    }
    auto msg = make(Mod_Sync::OFFER, out.offer_id);
    msg.set_json(to_bytes(j));
    msg.set_answer_to(answer_to);
    outbox.emplace_back(friend_id, std::move(msg));
}

void Share::accept(uint64 friend_id)
{
    std::lock_guard lock(mutex);
    auto it = incoming.find(friend_id);
    if (it != incoming.end() && it->second.state == State::Waiting) start_receiving(friend_id, it->second);
}

void Share::start_receiving(uint64 friend_id, Incoming &in)
{
    if (!enough_space(settings_dir, in.total, in.error)) {
        in.state = State::Failed;
        outbox.emplace_back(friend_id, make(Mod_Sync::END, in.offer_id));
        outbox.back().second.set_error("not enough disk space");
        return;
    }
    in.state = State::Running;
    in.last = Clock::time_point{}; // run() sends the first request
}

void Share::request_mods(uint64 friend_id, const std::vector<uint64> &ids)
{
    if (ids.empty() || ids.size() > MAX_OFFERED_MODS) return;
    std::lock_guard lock(mutex);
    auto old = my_requests.find(friend_id);
    if (old != my_requests.end() && old->second.error.empty()) {
        outbox.emplace_back(friend_id, make(Mod_Sync::END, old->second.id));
        outbox.back().second.set_error("cancelled");
    }
    Request r{};
    r.id = new_id();
    r.mods = ids;
    auto msg = make(Mod_Sync::MOD_REQUEST, r.id);
    msg.set_json(to_bytes(ids));
    outbox.emplace_back(friend_id, std::move(msg));
    my_requests[friend_id] = std::move(r);
}

std::vector<Share::Request_View> Share::requests() const
{
    std::lock_guard lock(mutex);
    std::vector<Request_View> out{};
    for (bool theirs : { true, false }) {
        for (const auto &r : theirs ? their_requests : my_requests) out.push_back(Request_View{ r.first, theirs, r.second.error, r.second.mods });
    }
    return out;
}

void Share::drop_request(uint64 friend_id, bool theirs, const std::string &reason)
{
    std::lock_guard lock(mutex);
    auto &list = theirs ? their_requests : my_requests;
    auto it = list.find(friend_id);
    if (it == list.end()) return;
    if (theirs || it->second.error.empty()) {
        outbox.emplace_back(friend_id, make(Mod_Sync::END, it->second.id));
        outbox.back().second.set_error(reason);
    }
    list.erase(it);
}

bool Share::answer_request(uint64 friend_id, const std::vector<Mod> &mods)
{
    std::lock_guard lock(mutex);
    auto it = their_requests.find(friend_id);
    if (it == their_requests.end()) return false;
    const uint64 id = it->second.id;
    their_requests.erase(it);
    offer_locked(friend_id, mods, id);
    if (!outgoing.count(friend_id)) { // nothing of it is here
        outbox.emplace_back(friend_id, make(Mod_Sync::END, id));
        outbox.back().second.set_error("not available");
    }
    return true;
}

std::vector<uint64> Share::take_new_requests()
{
    std::lock_guard lock(mutex);
    return std::exchange(new_requests, {});
}

void Share::cancel(uint64 friend_id, bool is_incoming)
{
    std::lock_guard lock(mutex);
    uint64 offer_id = 0;
    const char *reason = "cancelled";
    if (is_incoming) {
        auto it = incoming.find(friend_id);
        if (it == incoming.end()) return;
        if (it->second.state == State::Waiting) reason = "declined";
        if (it->second.state <= State::Running) offer_id = it->second.offer_id;
        if (it->second.state == State::Running) close_files(it->second);
        incoming.erase(it);
    } else {
        auto it = outgoing.find(friend_id);
        if (it == outgoing.end()) return;
        if (it->second.state <= State::Running) offer_id = it->second.offer_id;
        outgoing.erase(it);
    }
    if (!offer_id) return;
    outbox.emplace_back(friend_id, make(Mod_Sync::END, offer_id));
    outbox.back().second.set_error(reason);
}

std::vector<Share::Transfer_View> Share::transfers() const
{
    std::lock_guard lock(mutex);
    std::vector<Transfer_View> out{};
    auto add = [&out](uint64 friend_id, bool is_incoming, const auto &t) {
        Transfer_View v{};
        v.friend_id = friend_id;
        v.incoming = is_incoming;
        v.state = t.state;
        v.error = t.error;
        v.done = std::min(t.done, t.total);
        v.total = t.total;
        for (const auto &m : t.mods) v.mods.emplace_back(m.id, m.title);
        out.push_back(std::move(v));
    };
    for (const auto &t : incoming) add(t.first, true, t.second);
    for (const auto &t : outgoing) add(t.first, false, t.second);
    return out;
}

std::vector<uint64> Share::take_new_offers()
{
    std::lock_guard lock(mutex);
    return std::exchange(new_offers, {});
}

// ---------------------------------------------------------------- steam callback thread

void Share::run(Clock::time_point now)
{
    std::lock_guard lock(mutex);
    while (outbox.size()) {
        send(outbox.front().first, outbox.front().second);
        outbox.pop_front();
    }

    if (list.waiting && now - list_sent > LIST_TIMEOUT) {
        list.waiting = false;
        list.error = "no answer";
    }

    if (scan_job && scan_job->finished) {
        auto job = std::move(scan_job);
        auto j = nlohmann::json::array();
        for (const auto &m : job->mods) j.push_back(mod_summary(m, m.size));
        const std::string bytes = job->ok ? to_bytes(j) : std::string();
        for (const auto &w : list_waiting) {
            auto msg = make(Mod_Sync::LIST, w.second);
            if (!job->ok) msg.set_error("the friend's mods can't be read");
            else if (bytes.size() > MAX_JSON_SIZE) msg.set_error("too many mods");
            else msg.set_json(bytes);
            send(w.first, msg);
        }
        list_waiting.clear();
    } else if (!scan_job && list_waiting.size()) {
        scan_job = std::make_shared<Job>();
        start(scan_job, [dir = settings_dir](Job &job) { return scan(dir, job, [](uint64) { return true; }); });
    }

    for (auto &kv : outgoing) {
        auto &out = kv.second;
        if (out.state == State::Running && now - out.last > SENDER_TIMEOUT) {
            out.state = State::Failed;
            out.error = "no answer";
        }
    }

    for (auto &kv : incoming) {
        auto &in = kv.second;
        if (in.state != State::Running) continue;
        if (in.last == Clock::time_point{}) {
            next_mod(kv.first, in, now);
        } else if (now - in.last > RETRY_AFTER) {
            if (++in.retries > MAX_RETRIES) {
                fail(kv.first, in, "no answer", true);
            } else if (!in.have_manifest) {
                request_manifest(kv.first, in, now);
            } else {
                in.last = now;
                for (const auto &c : in.pending) request_chunk(kv.first, in, c);
            }
        }
    }
}

void Share::handle(uint64 from, const Mod_Sync &msg, Clock::time_point now)
{
    if (msg.appid() != appid) return;
    std::lock_guard lock(mutex);
    switch (msg.type()) {
    case Mod_Sync::LIST_REQUEST: list_waiting[from] = msg.request_id(); break;
    case Mod_Sync::LIST: on_list(from, msg); break;
    case Mod_Sync::OFFER: on_offer(from, msg, now); break;
    case Mod_Sync::MANIFEST_REQUEST: on_manifest_request(from, msg, now); break;
    case Mod_Sync::MANIFEST: on_manifest(from, msg, now); break;
    case Mod_Sync::DATA_REQUEST: on_data_request(from, msg, now); break;
    case Mod_Sync::DATA: on_data(from, msg, now); break;
    case Mod_Sync::END: on_end(from, msg); break;
    case Mod_Sync::MOD_REQUEST: on_request(from, msg); break;
    default: break;
    }
}

void Share::friend_gone(uint64 friend_id)
{
    std::lock_guard lock(mutex);
    list_waiting.erase(friend_id);
    if (list.waiting && list.friend_id == friend_id) {
        list.waiting = false;
        list.error = "friend went offline";
    }
    auto out = outgoing.find(friend_id);
    if (out != outgoing.end() && out->second.state <= State::Running) {
        out->second.state = State::Failed;
        out->second.error = "friend went offline";
    }
    their_requests.erase(friend_id);
    auto mine = my_requests.find(friend_id);
    if (mine != my_requests.end() && mine->second.error.empty()) mine->second.error = "friend went offline";
    auto in = incoming.find(friend_id);
    if (in != incoming.end()) {
        if (in->second.state == State::Waiting) incoming.erase(in);
        else if (in->second.state == State::Running) fail(friend_id, in->second, "friend went offline", false);
    }
}

void Share::send_end(uint64 to, uint64 offer_id, const std::string &error)
{
    auto msg = make(Mod_Sync::END, offer_id);
    msg.set_error(error);
    send(to, msg);
}

void Share::on_list(uint64 from, const Mod_Sync &msg)
{
    if (!list.waiting || from != list.friend_id || msg.request_id() != list_request) return;
    list.waiting = false;
    ++list.revision;
    if (msg.error().size()) list.error = msg.error().substr(0, 256);
    else if (!parse_summaries(msg.json(), list.mods)) list.error = "invalid answer";
}

// ---------------------------------------------------------------- sender

void Share::on_manifest_request(uint64 from, const Mod_Sync &msg, Clock::time_point now)
{
    auto it = outgoing.find(from);
    if (it == outgoing.end() || it->second.offer_id != msg.request_id() || it->second.state > State::Running) return;
    auto &out = it->second;
    auto m = std::find_if(out.mods.begin(), out.mods.end(), [&msg](const Mod &m) { return m.id == msg.mod_id(); });
    if (m == out.mods.end()) return;
    out.state = State::Running;
    out.last = now;

    auto reply = make(Mod_Sync::MANIFEST, out.offer_id);
    reply.set_mod_id(m->id);
    reply.set_json(to_bytes({ { "files", files_json(m->files) }, { "images", files_json(m->images) }, { "entry", m->entry } }));
    if (reply.json().size() > MAX_JSON_SIZE) {
        out.state = State::Failed;
        out.error = "mod " + std::to_string(m->id) + " has too many files";
        send_end(from, out.offer_id, out.error);
        return;
    }
    send(from, reply);
}

void Share::on_data_request(uint64 from, const Mod_Sync &msg, Clock::time_point now)
{
    auto it = outgoing.find(from);
    if (it == outgoing.end() || it->second.offer_id != msg.request_id() || it->second.state != State::Running) return;
    auto &out = it->second;
    auto m = std::find_if(out.mods.begin(), out.mods.end(), [&msg](const Mod &m) { return m.id == msg.mod_id(); });
    if (m == out.mods.end()) return;

    const bool image = msg.file_index() >= m->files.size();
    const size_t index = image ? msg.file_index() - m->files.size() : msg.file_index();
    const auto &files = image ? m->images : m->files;
    if (index >= files.size() || msg.offset() >= files[index].size) return;
    const auto &f = files[index];
    out.last = now;

    std::string data((size_t)std::min<uint64>(CHUNK_SIZE, f.size - msg.offset()), '\0');
    std::ifstream in(fs::u8path(settings_dir) / (image ? "mod_images" : "mods") / std::to_string(m->id) / fs::u8path(f.path), std::ios::binary);
    in.seekg((std::streamoff)msg.offset());
    in.read(&data[0], (std::streamsize)data.size());
    if (!in || (size_t)in.gcount() != data.size()) {
        out.state = State::Failed;
        out.error = "can't read " + f.path;
        send_end(from, out.offer_id, out.error);
        return;
    }
    out.done += data.size();

    auto reply = make(Mod_Sync::DATA, out.offer_id);
    reply.set_mod_id(m->id);
    reply.set_file_index(msg.file_index());
    reply.set_offset(msg.offset());
    reply.set_data(std::move(data));
    send(from, reply);
}

// ---------------------------------------------------------------- receiver

void Share::on_offer(uint64 from, const Mod_Sync &msg, Clock::time_point now)
{
    (void)now;
    std::vector<Mod> mods{};
    if (!msg.request_id() || !parse_summaries(msg.json(), mods) || mods.empty() || mods.size() > MAX_OFFERED_MODS) return;
    auto it = incoming.find(from);
    if (it != incoming.end() && it->second.state == State::Running) {
        send_end(from, msg.request_id(), "another transfer is still running");
        return;
    }

    Incoming in{};
    in.offer_id = msg.request_id();
    for (const auto &m : mods) {
        if (m.size > UINT64_MAX - in.total) return;
        in.total += m.size;
        in.mods.push_back(Offered_Mod{ m.id, m.title, m.hash, m.size });
    }
    // the answer to my request needs no second yes, as long as it only holds what I asked for
    auto req = my_requests.find(from);
    const bool requested = msg.answer_to() && req != my_requests.end() && req->second.id == msg.answer_to() && req->second.error.empty() &&
        std::all_of(in.mods.begin(), in.mods.end(), [&req](const Offered_Mod &m) {
            return std::find(req->second.mods.begin(), req->second.mods.end(), m.id) != req->second.mods.end();
        });
    auto &stored = incoming[from] = std::move(in);
    if (requested) {
        my_requests.erase(req);
        start_receiving(from, stored);
    } else if (std::find(new_offers.begin(), new_offers.end(), from) == new_offers.end()) {
        new_offers.push_back(from);
    }
}

void Share::on_request(uint64 from, const Mod_Sync &msg)
{
    if (!msg.request_id() || msg.json().size() > MAX_JSON_SIZE) return;
    const auto j = nlohmann::json::parse(msg.json(), nullptr, false);
    if (!j.is_array() || j.empty() || j.size() > MAX_OFFERED_MODS) return;
    Request r{};
    r.id = msg.request_id();
    for (const auto &id : j) {
        if (!id.is_number_unsigned() || !id.get<uint64>()) return;
        if (std::find(r.mods.begin(), r.mods.end(), id.get<uint64>()) == r.mods.end()) r.mods.push_back(id.get<uint64>());
    }
    their_requests[from] = std::move(r);
    if (std::find(new_requests.begin(), new_requests.end(), from) == new_requests.end()) new_requests.push_back(from);
}

void Share::close_files(Incoming &in)
{
    in.out.close();
    in.out.clear();
    in.sha.reset();
    in.pending.clear();
    if (in.mod < in.mods.size()) {
        std::error_code ec{};
        fs::remove_all(fs::u8path(staging_dir(settings_dir, in.mods[in.mod].id)), ec);
        fs::remove(fs::u8path(settings_dir) / "mods_incoming", ec); // only works when it is empty
    }
}

void Share::fail(uint64 from, Incoming &in, const std::string &error, bool tell)
{
    close_files(in);
    in.state = State::Failed;
    in.error = error;
    if (tell) send_end(from, in.offer_id, error);
}

bool Share::install(Incoming &in, std::string &error)
{
    const uint64 id = in.mods[in.mod].id;
    if (!install_staged(id, in.entry, settings_dir, error)) return false;
    std::vector<File_Entry> files{}, images{};
    for (auto f : in.files) {
        const bool image = f.path.compare(0, 6, "image/") == 0;
        f.path.erase(0, f.path.find('/') + 1);
        (image ? images : files).push_back(std::move(f));
    }
    remember_hashes(settings_dir, id, files, images);
    return true;
}

void Share::request_manifest(uint64 from, Incoming &in, Clock::time_point now)
{
    in.last = now;
    auto msg = make(Mod_Sync::MANIFEST_REQUEST, in.offer_id);
    msg.set_mod_id(in.mods[in.mod].id);
    send(from, msg);
}

void Share::request_chunk(uint64 from, const Incoming &in, const Chunk &chunk)
{
    auto msg = make(Mod_Sync::DATA_REQUEST, in.offer_id);
    msg.set_mod_id(in.mods[in.mod].id);
    msg.set_file_index(chunk.file);
    msg.set_offset(chunk.offset);
    send(from, msg);
}

void Share::request_more(uint64 from, Incoming &in)
{
    while (in.pending.size() < WINDOW && in.next.file < in.files.size()) {
        const uint64 size = in.files[in.next.file].size;
        if (in.next.offset >= size) { // file completely requested, or empty
            ++in.next.file;
            in.next.offset = 0;
            continue;
        }
        in.pending.push_back(in.next);
        request_chunk(from, in, in.next);
        in.next.offset += std::min<uint64>(CHUNK_SIZE, size - in.next.offset);
    }
}

// opens the next file that needs data, creates empty files on the way
bool Share::open_next_file(Incoming &in, std::string &error)
{
    for (; in.write_file < in.files.size(); ++in.write_file) {
        const auto &f = in.files[in.write_file];
        const fs::path path = fs::u8path(staging_dir(settings_dir, in.mods[in.mod].id)) / fs::u8path(f.path);
        std::error_code ec{};
        fs::create_directories(path.parent_path(), ec);
        in.out.close();
        in.out.clear();
        in.out.open(path, std::ios::binary | std::ios::trunc);
        if (!in.out.is_open()) {
            error = "can't write " + path.u8string();
            return false;
        }
        in.sha = std::make_unique<Sha256>();
        in.write_offset = 0;
        if (f.size) return true;
        if (in.sha->hex() != f.sha256) {
            error = f.path + " does not match its hash";
            return false;
        }
    }
    in.out.close();
    return true;
}

void Share::next_mod(uint64 from, Incoming &in, Clock::time_point now)
{
    in.have_manifest = false;
    in.files.clear();
    in.pending.clear();
    in.next = Chunk{};
    in.write_file = 0;
    in.write_offset = 0;
    in.retries = 0;
    if (in.mod < in.mods.size()) {
        request_manifest(from, in, now);
    } else {
        in.state = State::Done;
        send_end(from, in.offer_id, "");
    }
}

void Share::on_manifest(uint64 from, const Mod_Sync &msg, Clock::time_point now)
{
    auto it = incoming.find(from);
    if (it == incoming.end() || it->second.offer_id != msg.request_id() || it->second.state != State::Running) return;
    auto &in = it->second;
    if (in.have_manifest || in.mod >= in.mods.size() || msg.mod_id() != in.mods[in.mod].id) return;
    const auto &offered = in.mods[in.mod];

    const auto j = msg.json().size() <= MAX_JSON_SIZE ? nlohmann::json::parse(msg.json(), nullptr, false) : nlohmann::json();
    std::vector<File_Entry> files{}, images{};
    bool valid = j.is_object() && j.contains("files") && j.contains("images") && parse_files(j["files"], files) && parse_files(j["images"], images);
    valid = valid && files.size() && mod_hash(files) == offered.hash;
    if (valid) {
        for (auto &f : files) f.path = "mod/" + f.path;
        for (auto &f : images) f.path = "image/" + f.path;
        files.insert(files.end(), images.begin(), images.end());
        // the user accepted exactly this size; names that only differ in case would overwrite each other on Windows
        uint64 left = offered.size;
        std::set<std::string> names{};
        for (const auto &f : files) {
            if (f.size > left || !names.insert(common_helpers::to_lower(f.path)).second) {
                valid = false;
                break;
            }
            left -= f.size;
        }
        valid = valid && !left;
    }
    if (!valid) {
        fail(from, in, "mod " + std::to_string(offered.id) + " has an invalid file list", true);
        return;
    }

    in.have_manifest = true;
    in.files = std::move(files);
    in.entry = j.contains("entry") ? clean_entry(j["entry"]) : nlohmann::json::object();
    in.last = now;
    in.retries = 0;
    std::error_code ec{};
    fs::remove_all(fs::u8path(staging_dir(settings_dir, offered.id)), ec);

    std::string error{};
    if (!open_next_file(in, error)) {
        fail(from, in, error, true);
        return;
    }
    request_more(from, in);
    if (in.write_file < in.files.size()) return;

    // only empty files, nothing to wait for
    if (!install(in, error)) {
        fail(from, in, error, true);
        return;
    }
    ++in.mod;
    next_mod(from, in, now);
}

void Share::on_data(uint64 from, const Mod_Sync &msg, Clock::time_point now)
{
    auto it = incoming.find(from);
    if (it == incoming.end() || it->second.offer_id != msg.request_id() || it->second.state != State::Running) return;
    auto &in = it->second;
    if (!in.have_manifest || in.pending.empty() || msg.mod_id() != in.mods[in.mod].id) return;
    // answers arrive in order, anything else is a duplicate after a retry or follows a lost chunk
    if (msg.file_index() != in.pending.front().file || msg.offset() != in.pending.front().offset) return;

    const auto &f = in.files[in.write_file];
    if (msg.file_index() != in.write_file || msg.offset() != in.write_offset ||
        msg.data().size() != std::min<uint64>(CHUNK_SIZE, f.size - in.write_offset)) {
        fail(from, in, "invalid data for " + f.path, true);
        return;
    }
    in.pending.pop_front();
    in.out.write(msg.data().data(), (std::streamsize)msg.data().size());
    in.sha->update(msg.data().data(), msg.data().size());
    in.write_offset += msg.data().size();
    in.done += msg.data().size();
    in.last = now;
    in.retries = 0;

    std::string error{};
    if (in.write_offset == f.size) {
        in.out.close();
        if (in.out.fail()) error = "can't write " + f.path;
        else if (in.sha->hex() != f.sha256) error = f.path + " does not match its hash";
        if (error.empty()) {
            ++in.write_file;
            open_next_file(in, error);
        }
    } else if (in.out.fail()) {
        error = "can't write " + f.path;
    }
    if (error.empty() && in.write_file == in.files.size()) {
        if (install(in, error)) {
            ++in.mod;
            next_mod(from, in, now);
            return;
        }
    }
    if (error.size()) {
        fail(from, in, error, true);
        return;
    }
    request_more(from, in);
}

void Share::on_end(uint64 from, const Mod_Sync &msg)
{
    const std::string error = msg.error().substr(0, 256);
    auto out = outgoing.find(from);
    if (out != outgoing.end() && out->second.offer_id == msg.request_id() && out->second.state <= State::Running) {
        // a success report only counts after the friend fetched something
        const bool ok = error.empty() && out->second.state == State::Running;
        out->second.state = ok ? State::Done : State::Failed;
        out->second.error = error;
        if (ok) out->second.done = out->second.total;
    }
    auto mine = my_requests.find(from);
    if (mine != my_requests.end() && mine->second.id == msg.request_id() && mine->second.error.empty()) mine->second.error = error.size() ? error : "declined";
    auto theirs = their_requests.find(from);
    if (theirs != their_requests.end() && theirs->second.id == msg.request_id()) their_requests.erase(theirs); // withdrawn
    auto in = incoming.find(from);
    if (in != incoming.end() && in->second.offer_id == msg.request_id()) {
        if (in->second.state == State::Waiting) incoming.erase(in); // withdrawn
        else if (in->second.state == State::Running) fail(from, in->second, error.size() ? error : "cancelled", false);
    }
}

}
