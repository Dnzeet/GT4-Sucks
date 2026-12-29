#pragma once

// The lobby of an online race (docs/specs/net.md "Lobby"): what the program's LAN battle keeps of each machine while its
// menus run (the member records behind the natives raceMenuNotify... / raceMenuPeek..., 0x1E5750 on; RTIME's client table),
// on the shared engine's session. Each player's record travels as one opaque block in the session's car info, sent whole
// when it changes, so nothing is added to the wire; the host's record also carries the race's settings.
//
//   net::Lobby lobby;
//   lobby.session().set_disc(...) (net::online_disc); lobby.session().host(...) / join(...);
//   lobby.begin("Player1"); every frame: lobby.poll();
//   the menus' natives (menu/game_network.*) notify and peek; lobby.take_race() gives the race once the host loads it.

#include "gt4r/net/car_choice.h"
#include "gt4r/net/mod_server.h"
#include "gt4r/net/psp_cars.h"

#include "net/session.h"

#include <array>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <set>
#include <string>
#include <vector>

namespace gt4r::net {

// GT4R's online engine supports 16 human players and up to 32 total grid cars (humans plus CPU).
constexpr int kMaxLobbyPlayers = gt3r::net::kMaxPlayers;
constexpr int kTireKinds = 13;         // the tire kinds 0 .. 12 (sim::tire_kind; the words Tire_00 .. Tire_12)
constexpr u16 kAllTires = (1u << kTireKinds) - 1;
constexpr u8 kAllDrives = 31; // the drivetrains, bit k for kind k (CarBuilder::Build::drive): FR, FF, 4WD, MR, RR
constexpr u8 kDriveByEngine = 32; // beside them: FF was chosen by where the engine is, not as FWD (the same cars, another name)

// What the host lets race, ours (the original's LAN battle has no such rules): 0 and true allow everything.
struct LobbyLimits {
    u16 max_power = 0;        // PS as the car races (0: no limit)
    bool garage_cars = true;  // Gran Turismo mode's cars, with their parts and settings
    bool any_car = true;      // every car of the car pages (false: the favorites alone, the original's)
    bool no_nitrous = false;  // nitrous kits off for the race (the setting 0: lobby.cpp's Load); older builds ignore it
    u16 tires = kAllTires;    // the tire kinds a car may race on, front and rear, on a paved course (bit k: kind k)
    int cpu_tire = -1;        // the CPU cars' tire kind, where their car has it (-1: each car's own); older builds ignore it
    // Of the car as it races, its parts and settings counted. Older builds ignore these four: the host's machine still holds
    // their cars to them.
    u16 min_weight = 0, max_weight = 0;             // kg (0: no limit)
    u8 drives = kAllDrives;                         // the drivetrains allowed
    std::array<s16, 2> max_downforce{s16(-1), s16(-1)}; // front and rear (-1: no limit)
    bool more() const { return min_weight || max_weight || drives != kAllDrives || max_downforce[0] >= 0 || max_downforce[1] >= 0; }
    bool operator==(const LobbyLimits&) const = default;
};
// What a car's build breaks of the last four ("": nothing). `weight`: kg.
std::string build_problem(const LobbyLimits& limits, int weight, const CarBuilder::Build& build);
// The drivetrains of a mask in words: "RWD", "FR or MR", "Any".
std::string drives_text(u8 drives);

// Why a car may not race by the host's limits, or cannot be built here ("" : it races).
// `unit`, `unit_name`: the player's unit of power (of PS).
std::string limits_problem(const CarBuilder& builder, const CarChoice& c, const LobbyLimits& limits, float unit = 1, const std::string& unit_name = "PS");

// Lobby chat (ours): a player's last few messages ride at the end of its record as an optional
// 'C' extension, like the 'S'/'T'/'P' ones below it, so a build that knows no chat stops before
// it and still joins and races; it just sees no chat. No protocol or version change.
constexpr size_t kChatMaxText = 120; // bytes of one message, after cleaning
constexpr size_t kChatTail = 3;      // messages a record carries (a fast double-send is not lost)
constexpr size_t kChatHistory = 50;  // messages a lobby keeps to show
struct ChatLine {
    u16 sequence = 0;
    std::string text;
    bool operator==(const ChatLine&) const = default;
};
// One message as the lobby shows it: who sent it (its lobby name), what, and whether it is ours.
struct ChatMessage {
    u8 sender_id = 0;
    std::string sender, text;
    bool mine = false;
};
// A message cleaned for the wire and the screen: control characters and runs of spaces gone,
// trimmed, at most kChatMaxText bytes (never cutting a UTF-8 sequence). "" : nothing to send.
std::string clean_chat_text(const std::string& text);

// A machine's record. Names as the program's natives have them.
struct Member {
    SpecIIDisc disc = SpecIIDisc::None;
    std::string account, style = "play", target, course, car; // NotifyAccountName, Style, Target, Course, Car
    u8 paint = 0;
    int sequence = 0;     // NotifySequence: 1 the host waits, 2 connected, 3 the course page, 4 a course proposed, 5 the course
                          // taken, 6 the car page, 7 ready (the pregrid page), 8 off to the race
    int client_count = 0; // NotifyClientCount: the players the race waits for
    u32 time = 0;         // NotifyTime: the game time (ms) from which all are connected
    int ready_to_race = 0;
    std::array<u32, 8> entry{}; // the entry's setting (getBattleSettingEntry 0x162018)
    u16 sync = 0;         // the round whose barrier (enterNetSync) it entered
    u16 ended = 0;        // the round whose menus it ended (raceMenuEnd)
    std::optional<CarChoice> choice; // the car it races
    // The host's own:
    u16 round = 1;        // the races of this session so far, + 1
    bool closed = false;  // setGameClosed
    RaceRules rules;
    LobbyLimits limits;
    int player_limit = kMaxLobbyPlayers; // host: humans including the host
    std::vector<ChatLine> chat;          // its last messages (the 'C' extension), oldest first
    // The mod course (docs/specs/net.md "Mod courses"), the 'M' extension at the very end: the host's course as its machine has
    // it, 64 hex digits (net/mod_course_id.h) and its name; a guest's the digest of its own course of that label. "" : a course
    // of the disc, or (a guest's) none here.
    std::string course_digest, course_name;
    u32 course_size = 0;         // host: its files' bytes together
    std::string course_package;  // host: its package's SHA-256 (net/mod_course_package.h); "" : it is not sent (32 MB or more)
    std::string lobby_name;              // host: the lobby's name ('L', after the chat; "": the host's name)
    bool operator==(const Member& o) const;
};
// A block of at most 1 KB; nullopt for another version's or a malformed one.
Bytes encode_member(const Member& m, bool host);
std::optional<Member> decode_member(ByteSpan data);

class Lobby {
public:
    Lobby();
    explicit Lobby(gt3r::net::Session& session);

    gt3r::net::Session& session() { return session_; }
    const gt3r::net::Session& session() const { return session_; }
    // A session open and, for a guest, accepted.
    bool active() const { return session_.active() && session_.joined(); }
    bool host() const { return active() && session_.is_host(); }
    // Whether send_chat can send now: in a lobby we joined (else it refuses whatever the text).
    bool chat_ready() const { return begun_ && active(); }

    // After host(...) / join(...) of the session: our record from its start.
    void begin(const std::string& account);
    // Leaves: the session closed, the records gone.
    void end();
    // Receives and sends; the session's events, as far as the lobby deals with them. Not while a race owns the session.
    void poll();
    // Why the lobby ended or the last try failed ("" : it did not), once.
    std::string take_error();
    // A race the host started without us (we were not ready): true once, then false. We stay in the lobby.
    bool take_left_out() { return std::exchange(left_out_, false); }
    bool closed() const { return closed_; } // the session ended by itself (its reason in take_error)

    // The members by the program's index (the host first), and ours.
    int count() const { return int(session_.players().size()); }
    int my_index() const;
    u8 id_of(int index) const;
    const Member& member(int index) const; // an empty record for a member not heard from
    const Member& host_member() const { return member(0); }
    std::string name(int index) const; // its account name, else the session's
    bool heard(int index) const;       // its record arrived, of this version
    const Member& mine() const { return mine_; }
    // Chat: send one message to the lobby (cleaned, length-capped, flood-limited; false when
    // nothing was sent). It shows in chat_history() at once and rides our record to the others.
    bool send_chat(const std::string& text);
    const std::deque<ChatMessage>& chat_history() const { return chat_history_; }
    u64 chat_version() const { return chat_version_; } // grows with every message shown
    // Changes our record (sent when it differs).
    void change(const std::function<void(Member&)>& f);
    // The host's CPU lineup: each choice is sent through the session's CPU car-info channel and
    // the count is part of its normal settings packet.
    void set_cpu_cars(std::vector<CarChoice> cars);
    const std::vector<CarChoice>& cpu_cars() const { return cpu_cars_; }
    // The records changed since the last call (raceMenuChanged 0x1F7520).
    bool changed();

    // The program's conditions.
    u32 game_time() const;         // the host's clock, ms (0x4FB1E8)
    bool all_connected() const;    // 0x1F7460
    int style_count(const std::string& style) const; // 0x1F6D60
    bool menus_ended() const;      // raceMenuForceEnd 0x1F6AC0: somebody ended this round's menus
    void enter_sync();             // enterNetSync: our barrier of this round, our part of the last race's menus forgotten
    bool synced() const;           // netSync 0x1F75C8: every member entered it
    u16 round() const { return host_member().round; }
    bool lost() const { return closed_ || (alone_ && host()); } // isDisconnected, isClientDisconnected

    // The host, its menus done: loads the race once every player's are (sequence 8 and a car), and not while one of their
    // cars cannot race. `waiting_for` says what it waits for.
    void want_race(const std::string& course);
    std::string waiting_for();
    // The disc's side (net/car_choice.h), set by whoever has the disc: a car's digest, why a car cannot race here ("" : it
    // can), and its equipment as raced on a course.
    std::function<u64(const CarChoice&)> digest_car;
    std::function<std::string(const CarChoice&, const LobbyLimits&)> check_car;
    std::function<std::optional<sim::Equipment>(const CarChoice&, const std::string& course)> build_car;
    // The car's tire kinds on a paved course, front and rear (-1: none), and the kinds it can be put on (CarBuilder's).
    std::function<std::array<int, 2>(const CarChoice&)> tires_of;
    std::function<std::vector<int>(const CarChoice&)> tire_choices;
    // The car's figures as raced (CarBuilder's): power in PS and weight in kg, 0 when it cannot be
    // built. For the lobby's View cars page; nothing is sent.
    std::function<float(const CarChoice&)> power_of; // PS with its fraction (the shown figure is rounded in the player's unit)
    std::function<int(const CarChoice&)> weight_of;
    std::function<CarBuilder::Build(const CarChoice&)> build_of; // its drivetrain and downforce
    std::function<int(const CarChoice&)> top_speed_of; // km/h as raced
    std::function<float(const CarChoice&)> torque_of; // kgf.m as raced
    // Our Spec II disc, by whoever has it (before begin: our record carries it).
    SpecIIDisc our_disc = SpecIIDisc::None;
    // Why a car may not race because the players' discs, by their patches, have other makes of it ("" : it may).
    std::string patch_problem(const std::string& label) const;
    // Mod courses: the digest and the name of this machine's mod course of a label (both empty for a course of the disc or one it
    // lacks), by whoever has the disc; asked every frame, so kept there. The race starts only with the same course everywhere.
    // `to_send` (the host's): its package made too.
    struct CourseId {
        std::string digest, name;
        u32 size = 0;                      // its files together
        std::string package;               // its package's SHA-256; "" : not to be sent
        std::shared_ptr<const Bytes> data; // the package
    };
    std::function<CourseId(const std::string& label, bool to_send)> identify_course;
    // A guest without the host's mod course gets it from the host before the race: `wants_course` whether it is one to fetch,
    // `on_course` takes the package that came (the host's record, its name) and returns "" when the course is installed, else why not.
    std::function<bool(const std::string& label)> wants_course;
    std::function<std::string(const std::string& hash, Bytes blob, const Member& host, const std::string& from)> on_course;
    // Why a player cannot race on the host's course ("" : it can): it lacks the mod course, or has another make of it.
    std::string course_problem(int index) const;
    std::string cpu_problem() const; // the same of the host's CPU cars: the first that may not, named
    std::string car_problem(int index); // ("" : none, or it has no car yet)
    // A guest's sight of the host's CPU cars (ours): their cars as the host's session tells them, and the first that cannot
    // race here yet (its mod car's files on their way or refused, or no such car), named "CPU n's car: ..."; "" : none.
    std::vector<CarChoice> remote_cpu_cars() const;
    std::string remote_cpu_problem();
    // Mod cars (formats/db/mod_cars.h, net/mod_car_package.h), set by whoever has the disc: `describe_car` fills our car's
    // package and donor (and offers the package to the session) as our record changes; `wants_package` says whether a car
    // received is one to fetch (this disc lacks it and has its donor); `on_package` takes a package fetched (its hash, the
    // car, who sent it) and returns "" when it is installed, else why not. A package is asked of `server` first (net/
    // mod_server.h; "": none), of the car's owner when the server has not got it.
    std::string server;
    std::function<void(CarChoice&)> describe_car;
    std::function<bool(const CarChoice&)> wants_package;
    std::function<std::string(const std::string& hash, Bytes blob, const CarChoice&, const std::string& from)> on_package;
    // Each event of the session the lobby read, after the lobby dealt with it (the app's lobby page shows them).
    std::function<void(const gt3r::net::Event&)> observe;
    // The race the host loaded, once: every machine's car by its record. The race owns the session from here; end_race
    // after it.
    std::optional<OnlineRace> take_race();
    bool race_waiting() const { return race_.has_value(); } // (one is loaded and not taken yet)
    // The race is over: the host takes everyone back (Session::lobby), a new round.
    void end_race();
    bool racing() const { return racing_; }
    // Whether others may watch this lobby's races through the relay server (net/spectate.h). The host's; no player's machine
    // sends more for it unless somebody does.
    void allow_spectators(bool on) { spectators_ = on; }
    bool spectators_allowed() const { return spectators_; }
    std::string disc_id; // the disc's id for a race's card (net::online_disc), by whoever has the disc

private:
    void publish();
    void refresh(); // the others' records out of the session's car info
    void take_chat(u8 id, const Member& m); // a record's chat lines not seen yet, into the history
    void on_event(const gt3r::net::Event& e);
    void advertise(); // to the relay: whether it can be watched
    bool spectators_ = true;

    gt3r::net::Session& session_;
    Member mine_;
    std::vector<CarChoice> cpu_cars_;
    std::map<u8, Member> members_;
    std::map<u8, Bytes> seen_;
    std::deque<ChatMessage> chat_history_;
    std::set<u32> chat_seen_;       // (sender id, sequence) already shown
    std::deque<double> chat_sent_;  // when we sent, for the flood limit (session ms)
    u16 chat_sequence_ = 0;
    u64 chat_version_ = 0;
    std::optional<std::string> wanted_;
    std::optional<OnlineRace> race_;
    std::string error_;
    bool left_out_ = false; // a race started without us (take_left_out)
    std::map<Bytes, std::string> problems_; // car_problem's, by the record (kept: the check builds the car)
    std::map<std::string, std::string> packages_; // the packages asked for, by hash: "" on the way or installed, else why not
    std::map<std::string, std::unique_ptr<ServerPackage>> from_server_; // the ones the server is asked for
    void fetch_packages();
    void fetch_course();
    std::string offered_course_; // the package offered to this session
    void take_from_server();
    void package_came(const std::string& hash, Bytes blob);
    LobbyLimits problems_for_;
    u64 version_ = 0, version_seen_ = 0;
    u16 next_round_ = 0; // after a race: the round it leads to (the host's word of it may still be on its way)
    bool closed_ = false, alone_ = false, racing_ = false, begun_ = false, loading_ = false;
};

// The lobby the menus, the pages and the race share (its session: gt3r::net::online()).
Lobby& lobby();

} // namespace gt4r::net
