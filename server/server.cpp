#include "server.hpp"
#include "vendor/civetweb.h"
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <sqlite3.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <vector>

namespace cw {
namespace fs = std::filesystem;
namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Timestamp = sqlite3_int64;
Timestamp now() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string field(const json& value, const char* key) {
    auto it = value.find(key);
    return it != value.end() && it->is_string() ? it->get<std::string>() : std::string();
}

std::string hex(const unsigned char* data, size_t len) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        result.push_back(digits[data[i] >> 4]);
        result.push_back(digits[data[i] & 15]);
    }
    return result;
}

std::string random_hex(int bytes) {
    std::vector<unsigned char> data(bytes);
    if (RAND_bytes(data.data(), bytes) != 1) throw std::runtime_error("RAND_bytes failed");
    return hex(data.data(), data.size());
}

std::string digest(const std::string& value) {
    std::array<unsigned char, 32> data;
    if (EVP_Digest(value.data(), value.size(), data.data(), nullptr, EVP_sha256(), nullptr) != 1)
        throw std::runtime_error("EVP_Digest failed");
    return hex(data.data(), data.size());
}

std::string password_hash(const std::string& password, const std::string& salt) {
    std::array<unsigned char, 32> data;
    if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
            reinterpret_cast<const unsigned char*>(salt.data()), static_cast<int>(salt.size()),
            600000, EVP_sha256(), static_cast<int>(data.size()), data.data()) != 1)
        throw std::runtime_error("PBKDF2 failed");
    return "pbkdf2-sha256$600000$" + hex(data.data(), data.size());
}

class Statement {
    sqlite3_stmt* stmt = nullptr;
    sqlite3* db;
    void check(int code) const {
        if (code != SQLITE_OK) throw std::runtime_error(sqlite3_errmsg(db));
    }
    void bind(int index, const std::string& s) {
        check(sqlite3_bind_text(stmt, index, s.data(), static_cast<int>(s.size()), SQLITE_TRANSIENT));
    }
    void bind(int index, Timestamp t) { check(sqlite3_bind_int64(stmt, index, t)); }
public:
    Statement(sqlite3* db, const char* sql) : db(db) {
        check(sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr));
    }
    ~Statement() { sqlite3_finalize(stmt); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    template<typename... Values> bool run(const Values&... values) {
        [[maybe_unused]] int index = 1;
        (bind(index++, values), ...);
        int code = sqlite3_step(stmt);
        if (code == SQLITE_ROW) return true;
        if (code != SQLITE_DONE) check(code);
        return false;
    }
    std::string text(int i) const {
        const auto* s = sqlite3_column_text(stmt, i);
        return s ? std::string(reinterpret_cast<const char*>(s), sqlite3_column_bytes(stmt, i)) : "";
    }
};

class Transaction {
    sqlite3* db;
public:
    explicit Transaction(sqlite3* d) : db(d) { Statement(db, "BEGIN IMMEDIATE").run(); }
    ~Transaction() { if (db) sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr); }
    void commit() {
        Statement(db, "COMMIT").run();
        db = nullptr;
    }
};

std::string read_file(const fs::path& path, size_t limit) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) throw std::runtime_error("Missing file: " + path.u8string());
    const auto size = in.tellg();
    if (size < 0 || static_cast<size_t>(size) > limit)
        throw std::runtime_error("Invalid file length: " + path.u8string());
    std::string contents(static_cast<size_t>(size), '\0');
    in.seekg(0);
    if (!in.read(contents.data(), size)) throw std::runtime_error("File read failed");
    return contents;
}

// No narrow Win32 filenames are passed to OpenSSL. This supports Chinese
// installation paths and a single PEM containing the leaf certificate + key.
int load_tls(void* raw, void* data) noexcept {
    try {
        auto* ctx = static_cast<SSL_CTX*>(raw);
        const auto& config = *static_cast<const json*>(data);
        const auto cert = field(config, "certificate");
        const auto key = field(config, "private_key");
        const auto cert_data = read_file(fs::u8path(cert), 1 << 20);
        const auto key_data = key.empty() || key == cert ? cert_data : read_file(fs::u8path(key), 1 << 20);
        std::unique_ptr<BIO, decltype(&BIO_free)> cert_in(
            BIO_new_mem_buf(cert_data.data(), static_cast<int>(cert_data.size())), BIO_free);
        std::unique_ptr<BIO, decltype(&BIO_free)> key_in(
            BIO_new_mem_buf(key_data.data(), static_cast<int>(key_data.size())), BIO_free);
        if (!cert_in || !key_in) return -1;
        std::unique_ptr<X509, decltype(&X509_free)> leaf(
            PEM_read_bio_X509(cert_in.get(), nullptr, nullptr, nullptr), X509_free);
        std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> priv(
            PEM_read_bio_PrivateKey(key_in.get(), nullptr,
                [](char*, int, int, void*) { return 0; }, nullptr), EVP_PKEY_free);
        if (!leaf || !priv || SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION) != 1
            || SSL_CTX_use_certificate(ctx, leaf.get()) != 1
            || SSL_CTX_use_PrivateKey(ctx, priv.get()) != 1
            || SSL_CTX_check_private_key(ctx) != 1) return -1;
        return 1;
    } catch (...) { return -1; }
}

const char* media_type(const std::string& uri) {
    if (uri == "/" || uri == "/teacher.html") return "text/html; charset=utf-8";
    // Only single-file resources in assets/ are public. The classroom bridge
    // is never delivered by this HTTP server, even when web_root includes it.
    if (uri.rfind("/assets/", 0) != 0 || uri.size() > 128) return nullptr;
    const auto name = uri.substr(8);
    if (name.empty() || name.front() == '.' || name.find("..") != std::string::npos ||
        name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") != std::string::npos)
        return nullptr;
    const auto ext = fs::path(name).extension().string();
    if (ext == ".js") return "text/javascript; charset=utf-8";
    if (ext == ".css") return "text/css; charset=utf-8";
    if (ext == ".png") return "image/png";
    if (ext == ".ico") return "image/x-icon";
    if (ext == ".svg") return "image/svg+xml";
    return nullptr;
}

bool valid_origin(const mg_connection* c) {
    const auto* origin = mg_get_header(c, "Origin");
    if (!origin) return true; // Non-browser clients still need a token.
    if (std::strcmp(origin, "https://teacher.classwindow.local") == 0 ||
        std::strcmp(origin, "https://room.classwindow.local") == 0) return true;
    const char* host = mg_get_header(c, "Host");
    return host && ("https://" + std::string(host)) == origin;
}

int reply(mg_connection* c, int status, const std::string& body,
          const char* type = "application/json; charset=utf-8") {
    const char* origin = mg_get_header(c, "Origin");
    std::string cors;
    if (origin && valid_origin(c)) {
        cors = std::string("Access-Control-Allow-Origin: ") + origin +
            "\r\nVary: Origin\r\nAccess-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
            "Access-Control-Allow-Headers: Content-Type\r\n";
    }
    std::string header = "HTTP/1.1 " + std::to_string(status) + " " +
        mg_get_response_code_text(c, status) + "\r\n" + cors +
        "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
        "Referrer-Policy: no-referrer\r\nX-Frame-Options: DENY\r\n"
        "Permissions-Policy: camera=(), microphone=(self), geolocation=()\r\n"
        "Content-Security-Policy: default-src 'none'; frame-ancestors 'none'; base-uri 'none'; "
        "form-action 'none'; script-src 'self'; style-src 'self'; img-src 'self' data:; "
        "connect-src 'self' wss:; media-src 'self' blob:\r\n"
        "Content-Type: " + type + "\r\nConnection: close\r\nContent-Length: " +
        std::to_string(body.size()) + "\r\n\r\n";
    if (mg_write(c, header.data(), header.size()) > 0 && !body.empty())
        mg_write(c, body.data(), body.size());
    return status;
}

struct Result {
    int status;
    json data;
    static Result fail(int status, const char* why) { return {status, {{"error", why}}}; }
};

json read_body(mg_connection* c, long long size) {
    if (size < 1 || size > 8192) return nullptr;
    std::string buffer(static_cast<size_t>(size), '\0');
    for (size_t i = 0; i < buffer.size();) {
        int n = mg_read(c, buffer.data() + i, buffer.size() - i);
        if (n <= 0) return nullptr;
        i += static_cast<size_t>(n);
    }
    return json::parse(buffer, nullptr, false);
}
} // namespace

struct ControlServer::Impl {
    struct Peer {
        std::string role, token_digest;
        Clock::time_point deadline = Clock::now() + 8s; // Auth handshake
        bool closing = false;
    };
    using Conn = mg_connection*;
    struct Session {
        Conn teacher = nullptr;
        std::string id;
        bool offered = false, answered = false;
        Clock::time_point started;
    };
    struct Failure {
        Clock::time_point reset;
        int count = 0;
    };

    const json config;
    const std::string room, teacher, display;
    const fs::path web;
    IceProvider ice;
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> connection{nullptr, sqlite3_close};
    sqlite3* db = nullptr;
    mg_context* ctx = nullptr;
    // Single-room state transitions and SQLite writes share this lock.
    // CivetWeb's close handler also takes it before freeing each socket, so
    // forwarding cannot use a connection after the close callback returns.
    std::mutex lock;
    std::unordered_map<Conn, Peer> peers;
    std::unordered_map<std::string, Failure> failures;
    Conn classroom = nullptr;
    Session call;
    Clock::time_point next_prune{};

    explicit Impl(const json& c, IceProvider p)
        : config(c), room(config.at("room")), teacher(config.value("teacher_username", "teacher")),
          display(config.value("teacher_display_name", "教师")), web(fs::u8path(field(c, "web_root"))),
          ice(std::move(p)) {
        if (room.empty() || teacher.empty() || display.empty()) throw std::runtime_error("Missing room or account");
        const auto dir = fs::u8path(config.at("data_dir").get<std::string>());
        fs::create_directories(dir);
        int rc = sqlite3_open((dir / "classwindow.sqlite3").u8string().c_str(), &db);
        connection.reset(db);
        if (rc != SQLITE_OK) throw std::runtime_error("Cannot open classwindow.sqlite3");
        sqlite3_busy_timeout(db, 3000);
        execute("PRAGMA journal_mode=WAL");
        execute("CREATE TABLE IF NOT EXISTS teachers(username TEXT PRIMARY KEY,display_name TEXT NOT NULL,room TEXT NOT NULL,salt TEXT NOT NULL,password_hash TEXT NOT NULL,enabled INTEGER NOT NULL DEFAULT 1)");
        execute("CREATE TABLE IF NOT EXISTS tokens(digest TEXT PRIMARY KEY,username TEXT NOT NULL,role TEXT NOT NULL,room TEXT NOT NULL,expires INTEGER NOT NULL)");
        execute("CREATE TABLE IF NOT EXISTS classrooms(room TEXT PRIMARY KEY,token_digest TEXT NOT NULL,device_name TEXT NOT NULL,online INTEGER NOT NULL DEFAULT 0,last_seen INTEGER NOT NULL DEFAULT 0)");
        execute("CREATE TABLE IF NOT EXISTS pair_codes(digest TEXT PRIMARY KEY,room TEXT NOT NULL,expires INTEGER NOT NULL,used INTEGER NOT NULL DEFAULT 0)");
        execute("CREATE TABLE IF NOT EXISTS audit(ts INTEGER NOT NULL,event TEXT NOT NULL,room TEXT,username TEXT,detail TEXT)");
        execute("CREATE INDEX IF NOT EXISTS audit_time ON audit(ts)");
        // Never accept auto-created accounts or credentials from the prototype.
        if (sqlite3_user_version() < 1) {
            Transaction tx(db);
            execute("DELETE FROM teachers");
            execute("DELETE FROM tokens");
            execute("DELETE FROM classrooms");
            execute("DELETE FROM pair_codes");
            execute("PRAGMA user_version=1");
            tx.commit();
        }
    }

    ~Impl() {
        if (ctx) {
            mg_stop(ctx);
            mg_exit_library();
        }
    }
    int sqlite3_user_version() const {
        Statement q(db, "PRAGMA user_version");
        q.run();
        return std::stoi(q.text(0));
    }
    template<typename... Args> void execute(const char* sql, const Args&... args) {
        Statement(db, sql).run(args...);
    }
    void audit(const char* event, const std::string& detail = {}) {
        execute("INSERT INTO audit(ts,event,room,username,detail) VALUES(?,?,?,?,?)",
                now(), event, room, teacher, detail);
    }
    void set_teacher(const std::string& password) {
        if (password.size() < 12 || password.size() > 1024)
            throw std::runtime_error("Teacher password must contain 12-1024 UTF-8 bytes");
        const auto salt = random_hex(16);
        const auto encoded = password_hash(password, salt);
        Transaction tx(db);
        execute("DELETE FROM teachers");
        execute("INSERT INTO teachers(username,display_name,room,salt,password_hash) VALUES(?,?,?,?,?)",
                teacher, display, room, salt, encoded);
        execute("DELETE FROM tokens WHERE role='teacher'");
        audit("password_changed");
        tx.commit();
    }
    std::string pair_code() {
        const auto code = random_hex(6);
        Transaction tx(db);
        execute("DELETE FROM tokens WHERE role='classroom'");
        execute("DELETE FROM classrooms");
        execute("DELETE FROM pair_codes");
        execute("INSERT INTO pair_codes(digest,room,expires) VALUES(?,?,?)", digest(code), room, now() + 1800);
        audit("pair_code_issued");
        tx.commit();
        return code;
    }
    bool authorized(const Peer& peer) {
        return Statement(db, "SELECT 1 FROM tokens WHERE digest=? AND role=? AND room=? AND expires>?"
                             " AND (role='classroom' OR username=?)")
            .run(peer.token_digest, peer.role, room, now(), teacher);
    }
    Result login(const json& input) {
        const auto password = field(input, "password");
        if (password.size() > 1024 || password.empty())
            return Result::fail(401, "账号或密码错误");
        Statement q(db, "SELECT salt,password_hash FROM teachers WHERE username=? AND room=? AND enabled=1");
        if (!q.run(teacher, room)) return Result::fail(403, "教师账号尚未初始化");
        const auto actual = password_hash(password, q.text(0));
        const auto expected = q.text(1);
        if (field(input, "username") != teacher || expected.size() != actual.size() ||
            CRYPTO_memcmp(expected.data(), actual.data(), expected.size()) != 0)
            return Result::fail(401, "账号或密码错误");
        const auto token = random_hex(32);
        const auto expires = now() + 12 * 3600;
        Transaction tx(db);
        execute("INSERT INTO tokens(digest,username,role,room,expires) VALUES(?,?,'teacher',?,?)",
                digest(token), teacher, room, expires);
        audit("login");
        tx.commit();
        return {200, {{"token", token}, {"room", room}, {"displayName", display}, {"expiresAt", expires}}};
    }
    Result pair(const json& input) {
        const auto device = field(input, "deviceName");
        if (device.size() > 160) return Result::fail(400, "设备名称过长");
        const auto hash = digest(field(input, "pairCode"));
        Transaction tx(db);
        execute("UPDATE pair_codes SET used=1 WHERE digest=? AND room=? AND expires>? AND used=0",
                hash, room, now());
        if (sqlite3_changes(db) != 1 || field(input, "room") != room)
            return Result::fail(401, "配对码或门牌号错误，请检查是否已过期");
        const auto token = random_hex(32);
        const auto td = digest(token);
        execute("DELETE FROM tokens WHERE role='classroom'");
        execute("INSERT INTO tokens(digest,username,role,room,expires) VALUES(?,'classroom','classroom',?,?)",
                td, room, now() + 365LL * 24 * 3600);
        execute("INSERT OR REPLACE INTO classrooms(room,token_digest,device_name) VALUES(?,?,?)", room, td, device);
        audit("pair", device);
        tx.commit();
        return {200, {{"token", token}, {"room", room}}};
    }
    Result api(const std::string& uri, const json& msg, const std::string& ip) {
        std::lock_guard<std::mutex> guard(lock);
        if (uri == "/api/logout") {
            const auto td = digest(field(msg, "token"));
            execute("DELETE FROM tokens WHERE role='teacher' AND digest=?", td);
            if (sqlite3_changes(db)) {
                for (auto& [c, p] : peers) {
                    if (p.token_digest == td) disconnect(c, "教师已退出登录", true);
                }
                audit("logout");
            }
            return {200, {{"ok", true}}};
        }
        const auto key = uri + ip;
        const auto time = Clock::now();
        auto& rate = failures[key];
        if (rate.reset <= time) rate = {time + 60s, 0};
        if (rate.count >= 6) return Result::fail(429, "尝试过多，请稍后再试");
        Result result = uri == "/api/login" ? login(msg) : pair(msg);
        if (result.status == 200) failures.erase(key);
        else {
            ++rate.count;
            audit(uri == "/api/login" ? "login_failed" : "pair_failed", ip);
        }
        return result;
    }
    int http(Conn c) {
        const auto* r = mg_get_request_info(c);
        if (!r || !r->is_ssl || !valid_origin(c))
            return reply(c, 403, R"({"error":"请求来源未授权"})");
        const std::string method = r->request_method;
        const std::string uri = r->local_uri;
        if (method == "GET") {
            if (uri == "/healthz") return reply(c, 200, R"({"ok":true})");
            if (const auto* mime = media_type(uri)) {
                auto path = web / (uri == "/" ? "teacher.html" : uri.substr(1));
                if (fs::is_regular_file(path) && !fs::is_symlink(path) && !fs::is_symlink(path.parent_path()))
                    return reply(c, 200, read_file(path, 8 << 20), mime);
            }
        }
        if (uri == "/api/login" || uri == "/api/pair" || uri == "/api/logout") {
            if (method == "OPTIONS") return reply(c, 204, "");
            if (method != "POST") return reply(c, 405, R"({"error":"请求方式错误"})");
            const auto* ct = mg_get_header(c, "Content-Type");
            if (!ct || std::string(ct).substr(0, 16) != "application/json")
                return reply(c, 415, R"({"error":"需要 JSON 请求"})");
            const auto body = read_body(c, r->content_length);
            if (!body.is_object()) return reply(c, 400, R"({"error":"请求格式错误"})");
            const auto result = api(uri, body, r->remote_addr);
            return reply(c, result.status, result.data.dump());
        }
        return reply(c, 404, R"({"error":"未找到该资源"})");
    }

    std::function<void()> end_session;
    void release_relay() noexcept {
        if (end_session) {
            try { end_session(); } catch (...) { /* local call still ends */ }
        }
    }
    bool send(Conn c, const json& msg) {
        if (!c) return false;
        auto it = peers.find(c);
        if (it == peers.end() || it->second.closing) return false;
        const auto text = msg.dump();
        // mg_websocket_write holds CivetWeb's connection lock internally.
        return mg_websocket_write(c, MG_WEBSOCKET_OPCODE_TEXT, text.data(), text.size()) > 0;
    }
    int error(Conn c, const char* code, const char* message, bool close = false) {
        send(c, {{"type", "error"}, {"code", code}, {"error", message}});
        return close ? 0 : 1;
    }
    void announce() {
        const json status{{"type", "status"}, {"online", classroom != nullptr}, {"busy", call.teacher != nullptr}};
        for (const auto& [c, p] : peers) if (p.role == "teacher") send(c, status);
    }
    void stop_call(const std::string& reason, Conn skip = nullptr) {
        if (!call.teacher) return;
        const auto old = std::move(call);
        call = {};
        release_relay();
        const json end{{"type", "hangup"}, {"sessionId", old.id}, {"reason", reason}};
        if (old.teacher != skip) send(old.teacher, end);
        if (classroom != skip) send(classroom, end);
        const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - old.started);
        audit("call_ended", old.id + " " + std::to_string(elapsed.count()) + "s");
    }
    void disconnect(Conn c, const std::string& reason, bool notify) {
        auto it = peers.find(c);
        if (it == peers.end() || it->second.closing) return;
        const bool room_gone = c == classroom;
        const bool changed = room_gone || c == call.teacher;
        if (room_gone) classroom = nullptr;
        it->second.closing = true;
        if (changed) {
            stop_call(reason, c);
            announce();
        }
        if (notify) {
            // Any later frame is ignored while the peer acknowledges the close.
            mg_websocket_write(c, MG_WEBSOCKET_OPCODE_CONNECTION_CLOSE, nullptr, 0);
        }
        if (room_gone) execute("UPDATE classrooms SET online=0,last_seen=? WHERE room=?", now(), room);
        if (!it->second.role.empty()) audit("offline", it->second.role);
    }
    int hello(Conn c, Peer& p, const json& msg) {
        auto role = field(msg, "role");
        auto token = field(msg, "token");
        if ((role != "teacher" && role != "classroom") || token.size() != 64 ||
            field(msg, "room") != room) return error(c, "auth", "身份验证失败", true);
        Peer candidate{role, digest(token), Clock::now() + 15s};
        if (!authorized(candidate)) return error(c, "auth", "凭证已过期，请重新登录或配对", true);
        if (role == "classroom") {
            if (classroom) return error(c, "busy", "已有教室设备在线", true);
            execute("UPDATE classrooms SET online=1,last_seen=? WHERE room=?", now(), room);
            classroom = c;
        }
        p = std::move(candidate);
        audit("online", role);
        send(c, {{"type", "welcome"}, {"room", room}, {"displayName", display},
                 {"online", classroom != nullptr}, {"busy", call.teacher != nullptr}});
        if (c == classroom) announce();
        return 1;
    }
    int start_call(Conn c, const std::string& mode) {
        if (mode != "audio" && mode != "view") return error(c, "invalid", "无效通话模式");
        if (!classroom) return error(c, "offline", "教室设备离线");
        if (call.teacher) return error(c, "busy", "教室已有连接");
        if (!authorized(peers.at(classroom))) {
            disconnect(classroom, "教室配对失效", true);
            return error(c, "offline", "教室设备需要重新配对");
        }
        call = {c, random_hex(16), false, false, Clock::now()};
        try {
            const json invite{{"type", "start"}, {"mode", mode}, {"sessionId", call.id},
                              {"displayName", display}, {"iceServers", ice ? ice() : json::array()}};
            audit("call_started", call.id + " " + mode);
            if (!send(classroom, invite) || !send(c, invite)) stop_call("无法建立连接");
            announce();
        } catch (...) {
            stop_call("建立通话失败");
            announce();
            return error(c, "invalid", "无法初始化通话，请检查中转服务");
        }
        return 1;
    }
    int message(Conn c, const json& msg) {
        auto it = peers.find(c);
        if (it == peers.end() || it->second.closing) return 0;
        Peer& p = it->second;
        const auto type = field(msg, "type");
        if (p.role.empty()) {
            if (type != "hello") return error(c, "auth", "请先登录", true);
            return hello(c, p, msg);
        }
        if (!authorized(p)) return error(c, "auth", "凭证已失效", true);
        if (type == "heartbeat") {
            p.deadline = Clock::now() + 15s;
            send(c, {{"type", "heartbeat"}});
            return 1;
        }
        if (type == "teacher_call" && p.role == "teacher") return start_call(c, field(msg, "mode"));
        if (!call.teacher || (c != classroom && c != call.teacher) || field(msg, "sessionId") != call.id)
            return error(c, "invalid", "通话无效或已结束");
        if (type == "hangup") {
            auto reason = field(msg, "reason");
            stop_call(reason.size() <= 256 ? reason : "");
            announce();
            return 1;
        }
        const bool from_teacher = c == call.teacher;
        json out{{"type", type}, {"sessionId", call.id}};
        if ((type == "offer" && from_teacher && !call.offered) ||
            (type == "answer" && !from_teacher && call.offered && !call.answered)) {
            const auto sdp = field(msg, "sdp");
            if (sdp.empty()) return error(c, "invalid", "缺少媒体描述");
            if (from_teacher) call.offered = true;
            else call.answered = true;
            out["sdp"] = sdp;
        } else if (type == "ice" && msg.contains("candidate") && msg.at("candidate").is_object()) {
            out["candidate"] = msg.at("candidate");
        } else if (type == "quality" && from_teacher) {
            const auto quality = field(msg, "quality");
            if (quality != "auto" && quality != "360" && quality != "720" && quality != "1080")
                return error(c, "invalid", "画质参数错误");
            out["quality"] = quality;
        } else return error(c, "invalid", "无效的通话指令");
        if (!send(from_teacher ? classroom : call.teacher, out)) {
            stop_call("连接已中断");
            announce();
        }
        return 1;
    }

    void tick() {
        const auto time = Clock::now();
        std::lock_guard<std::mutex> guard(lock);
        for (auto& [c, peer] : peers) {
            if (peer.closing) continue;
            if (time >= peer.deadline) disconnect(c, "心跳超时", true);
            else if (!peer.role.empty() && !authorized(peer)) {
                error(c, "auth", "凭证已失效");
                disconnect(c, "凭证已失效", true);
            }
        }
        if (call.teacher && !call.answered && time - call.started > 30s) {
            stop_call("建立连接超时");
            announce();
        }
        if (time >= next_prune) {
            for (auto it = failures.begin(); it != failures.end();) {
                if (it->second.reset <= time) it = failures.erase(it);
                else ++it;
            }
            execute("DELETE FROM audit WHERE ts<?", now() - 30LL * 24 * 3600);
            execute("DELETE FROM tokens WHERE expires<=?", now());
            execute("DELETE FROM pair_codes WHERE used=1 OR expires<=?", now());
            next_prune = time + 1h;
        }
    }

    // Guard all C entry points: malformed data or a storage failure can end
    // a request/session but must not propagate exceptions across the ABI.
    static int request(Conn c, void* data) noexcept {
        try { return static_cast<Impl*>(data)->http(c); }
        catch (...) {
            mg_send_http_error(c, 500, "Service unavailable");
            return 500;
        }
    }
    static int ws_connect(const mg_connection* c, void*) noexcept {
        try {
            const auto* r = mg_get_request_info(c);
            return (r && r->is_ssl && r->local_uri && !std::strcmp(r->local_uri, "/ws")
                    && valid_origin(c)) ? 0 : 1;
        } catch (...) { return 1; }
    }
    static void ws_ready(Conn c, void* data) noexcept {
        auto& self = *static_cast<Impl*>(data);
        try {
            std::lock_guard<std::mutex> guard(self.lock);
            self.peers.try_emplace(c);
        } catch (...) { mg_websocket_write(c, MG_WEBSOCKET_OPCODE_CONNECTION_CLOSE, nullptr, 0); }
    }
    static int ws_data(Conn c, int bits, char* buf, size_t len, void* data) noexcept {
        auto& self = *static_cast<Impl*>(data);
        if (bits == (0x80 | MG_WEBSOCKET_OPCODE_CONNECTION_CLOSE)) {
            mg_websocket_write(c, MG_WEBSOCKET_OPCODE_CONNECTION_CLOSE, nullptr, 0);
            return 0;
        }
        if (bits != (0x80 | MG_WEBSOCKET_OPCODE_TEXT) || len > CW_MAX_WS_FRAME) return 0;
        try {
            auto msg = json::parse(buf, buf + len, [](int depth, json::parse_event_t, json&) {
                if (depth > 8) throw std::invalid_argument("Invalid message depth");
                return true;
            }, false);
            if (!msg.is_object()) return 0;
            std::lock_guard<std::mutex> guard(self.lock);
            return self.message(c, msg);
        } catch (...) { return 0; }
    }
    static void ws_close(const mg_connection* connection, void* data) noexcept {
        auto& self = *static_cast<Impl*>(data);
        Conn c = const_cast<Conn>(connection);
        std::lock_guard<std::mutex> guard(self.lock);
        try { self.disconnect(c, "连接已断开", false); }
        catch (...) { /* database errors must never leave a dangling socket */ }
        self.peers.erase(c);
    }
    void start() {
        if (!Statement(db, "SELECT 1 FROM teachers WHERE username=? AND room=? AND enabled=1")
                .run(teacher, room)) throw std::runtime_error("Initialize the teacher password first");
        const auto addr = config.at("bind").get<std::string>();
        const int port = config.at("https_port").get<int>();
        if (addr.empty() || addr.find_first_not_of("0123456789.") != std::string::npos ||
            port < 1 || port > 65535) throw std::runtime_error("Invalid bind address or port");
        const auto listen = addr + ":" + std::to_string(port) + "s";
        const char* options[] = {
            "listening_ports", listen.c_str(), "num_threads", "16", "request_timeout_ms", "5000",
            "websocket_timeout_ms", "3000", "enable_websocket_ping_pong", "yes",
            "tcp_nodelay", "1", "ssl_protocol_version", "4", nullptr
        };
        mg_callbacks callbacks{};
        callbacks.init_ssl = load_tls;
        mg_init_data init{&callbacks, const_cast<json*>(&config), options};
        char buf[512]{};
        mg_error_data error_data{0, 0, buf, sizeof(buf)};
        const auto features = MG_FEATURES_TLS | MG_FEATURES_WEBSOCKET;
        if ((mg_init_library(features) & features) != features)
            throw std::runtime_error("CivetWeb must include TLS and WebSockets");
        ctx = mg_start2(&init, &error_data);
        if (!ctx) {
            mg_exit_library();
            throw std::runtime_error("HTTPS startup failed: " + std::string(buf));
        }
        execute("UPDATE classrooms SET online=0");
        mg_set_request_handler(ctx, "/", request, this);
        mg_set_websocket_handler(ctx, "/ws", ws_connect, ws_ready, ws_data, ws_close, this);
    }
};

ControlServer::ControlServer(const json& config, IceProvider ice, std::function<void()> end)
    : impl_(std::make_unique<Impl>(config, std::move(ice))) {
    impl_->end_session = std::move(end);
}
ControlServer::~ControlServer() = default;
void ControlServer::run_until(const std::function<bool()>& stop) {
    impl_->start();
    while (!stop()) {
        impl_->tick();
        std::this_thread::sleep_for(250ms);
    }
    std::lock_guard<std::mutex> guard(impl_->lock);
    impl_->stop_call("服务器停止");
}
void ControlServer::set_teacher_password(const std::string& password) { impl_->set_teacher(password); }
std::string ControlServer::issue_pair_code() { return impl_->pair_code(); }

void serve(const json& c, IceProvider ice, std::function<bool()> stop, std::function<void()> end) {
    ControlServer server(c, std::move(ice), std::move(end));
    server.run_until(stop);
}
void set_password(const json& config, const std::string& password) {
    ControlServer(config, {}).set_teacher_password(password);
}
std::string new_pair_code(const json& config) { return ControlServer(config, {}).issue_pair_code(); }
} // namespace cw
