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

// Compares the workshop mods with a friend and sends mods to them over the emu network (Mod_Sync in net.proto).
//
// Comparing: LIST_REQUEST -> LIST with id, title, size and hash of every mod, answered without asking the user.
// Sending:   the sender offers mods (OFFER), nothing is transferred until the friend accepts in the overlay.
//            A friend can also ask for mods (MOD_REQUEST); an offer that answers it starts without asking again.
//            The receiver then pulls: MANIFEST_REQUEST -> MANIFEST per mod, DATA_REQUEST -> DATA per chunk, END.
//            Files are addressed by their index in the offered manifest, so only offered files can be read.
// The receiver checks every path, size and sha256 before a mod is moved into steam_settings/mods.

#ifndef __INCLUDED_MOD_SHARE_H__
#define __INCLUDED_MOD_SHARE_H__

#include "workshop_mods.h"
#include <deque>

namespace gbe_mods {

class Share {
public:
    using Clock = std::chrono::steady_clock;
    using Send = std::function<bool(uint64 dest, const Mod_Sync &msg)>;

    enum class State : uint8 {
        Waiting, // for the receiver to accept
        Running,
        Done,
        Failed,
    };

    struct Transfer_View {
        uint64 friend_id = 0;
        bool incoming = false;
        State state = State::Waiting;
        std::string error{};
        uint64 done = 0;
        uint64 total = 0;
        std::vector<std::pair<uint64, std::string>> mods{}; // id, title
    };

    struct Request_View {
        uint64 friend_id = 0;
        bool theirs = false;       // true: the friend asks me for these mods
        std::string error{};       // mine only, the friend declined or went offline
        std::vector<uint64> mods{};
    };

    struct List_View {
        uint64 friend_id = 0;
        bool waiting = false;
        std::string error{};
        uint32 revision = 0;     // changes with every new list
        std::vector<Mod> mods{}; // without files
    };

    static constexpr uint32 CHUNK_SIZE = 64 * 1024;

    Share(const std::string &settings_dir, Send send);
    ~Share();

    // ---- any thread, these never wait for global_mutex
    void request_list(uint64 friend_id);
    // the list is only copied when its revision differs from view.revision
    void get_list(List_View &view) const;
    // mods must come from scan(), mods without a hash are left out
    void offer(uint64 friend_id, const std::vector<Mod> &mods);
    void accept(uint64 friend_id);
    // declines, cancels or removes a finished entry
    void cancel(uint64 friend_id, bool incoming);
    std::vector<Transfer_View> transfers() const;
    // friends whose offer arrived since the last call
    std::vector<uint64> take_new_offers();

    // asks the friend for these mods, replaces an earlier request to the same friend
    void request_mods(uint64 friend_id, const std::vector<uint64> &ids);
    std::vector<Request_View> requests() const;
    // theirs: declines the friend's request; mine: cancels it, or removes a declined one
    void drop_request(uint64 friend_id, bool theirs, const std::string &reason);
    // offers these mods as the answer to the friend's request, false when the request is gone
    bool answer_request(uint64 friend_id, const std::vector<Mod> &mods);
    // friends whose request arrived since the last call
    std::vector<uint64> take_new_requests();

    // ---- steam callback thread, global_mutex is held
    void set_appid(uint32 appid); // may be unknown until the game starts the API
    void handle(uint64 from, const Mod_Sync &msg, Clock::time_point now = Clock::now());
    void run(Clock::time_point now = Clock::now());
    void friend_gone(uint64 friend_id);

private:
    struct Outgoing {
        uint64 offer_id = 0;
        State state = State::Waiting;
        std::string error{};
        std::vector<Mod> mods{};
        uint64 done = 0;
        uint64 total = 0;
        Clock::time_point last{};
    };

    struct Request {
        uint64 id = 0;
        std::vector<uint64> mods{};
        std::string error{};
    };

    struct Offered_Mod {
        uint64 id = 0;
        std::string title{};
        std::string hash{};
        uint64 size = 0; // with images
    };

    struct Chunk {
        uint32 file = 0;
        uint64 offset = 0;
    };

    struct Incoming {
        uint64 offer_id = 0;
        State state = State::Waiting;
        std::string error{};
        std::vector<Offered_Mod> mods{};
        uint64 done = 0;
        uint64 total = 0;

        // current mod
        size_t mod = 0;
        bool have_manifest = false;
        std::vector<File_Entry> files{}; // "mod/..." and "image/...", index = file_index of the protocol
        nlohmann::json entry{};
        size_t write_file = 0;
        uint64 write_offset = 0;
        std::ofstream out{};
        std::unique_ptr<Sha256> sha{};
        Chunk next{};                    // next chunk to request
        std::deque<Chunk> pending{};     // requested, answered in order
        Clock::time_point last{};        // last progress or retry
        int retries = 0;
    };

    std::atomic<uint32> appid{ 0 };
    const std::string settings_dir;
    const Send send;

    mutable std::mutex mutex{}; // leaf lock, nothing else is locked while it is held
    std::deque<std::pair<uint64, Mod_Sync>> outbox{}; // sent by run()
    std::map<uint64, Outgoing> outgoing{}; // one per friend
    std::map<uint64, Incoming> incoming{}; // one per friend
    std::vector<uint64> new_offers{};
    std::map<uint64, Request> my_requests{};    // one per friend
    std::map<uint64, Request> their_requests{}; // one per friend
    std::vector<uint64> new_requests{};
    List_View list{};
    uint64 list_request = 0;
    Clock::time_point list_sent{};

    // own list for friends who compare, hashed in the background
    std::shared_ptr<Job> scan_job{};
    std::map<uint64, uint64> list_waiting{}; // friend -> request id

    Mod_Sync make(Mod_Sync::Types type, uint64 request_id) const;
    void offer_locked(uint64 friend_id, const std::vector<Mod> &mods, uint64 answer_to);
    void start_receiving(uint64 friend_id, Incoming &in);
    void on_request(uint64 from, const Mod_Sync &msg);
    void send_end(uint64 to, uint64 offer_id, const std::string &error);
    void close_files(Incoming &in);
    void fail(uint64 from, Incoming &in, const std::string &error, bool tell);
    bool install(Incoming &in, std::string &error);
    void request_manifest(uint64 from, Incoming &in, Clock::time_point now);
    void request_chunk(uint64 from, const Incoming &in, const Chunk &chunk);
    void request_more(uint64 from, Incoming &in);
    bool open_next_file(Incoming &in, std::string &error);
    void next_mod(uint64 from, Incoming &in, Clock::time_point now);

    void on_list(uint64 from, const Mod_Sync &msg);
    void on_offer(uint64 from, const Mod_Sync &msg, Clock::time_point now);
    void on_manifest_request(uint64 from, const Mod_Sync &msg, Clock::time_point now);
    void on_manifest(uint64 from, const Mod_Sync &msg, Clock::time_point now);
    void on_data_request(uint64 from, const Mod_Sync &msg, Clock::time_point now);
    void on_data(uint64 from, const Mod_Sync &msg, Clock::time_point now);
    void on_end(uint64 from, const Mod_Sync &msg);
};

}

#endif // __INCLUDED_MOD_SHARE_H__
