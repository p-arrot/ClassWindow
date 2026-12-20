#include "runtime.hpp"
#include <juice/juice.h>
#include <openssl/rand.h>
#include <stdexcept>
#include <memory>

namespace cw {
namespace {
std::string nonce() {
    unsigned char bytes[20];
    if (RAND_bytes(bytes, sizeof bytes) != 1) throw std::runtime_error("Random generator failed");
    constexpr char hex[] = "0123456789abcdef";
    std::string out;
    for (auto b : bytes) { out += hex[b >> 4]; out += hex[b & 15]; }
    return out;
}
uint16_t port(const json& cfg, const char* key) {
    auto n = cfg.at(key).get<int>();
    if (n < 1 || n > 65535) throw std::runtime_error(std::string("Invalid port: ") + key);
    return static_cast<uint16_t>(n);
}
}

Relay start_relay(const json& config) {
    if (!config.value("turn_enabled",true)) return {[]{ return json::array(); }, []{}};
    const std::string host = config.at("bind");
    auto listen = port(config, "turn_port");
    auto first = port(config, "turn_relay_port_min");
    auto last = port(config, "turn_relay_port_max");
    if (last - first < 7 || (listen >= first && listen <= last))
        throw std::runtime_error("Invalid TURN relay port range");
    juice_set_log_level(JUICE_LOG_LEVEL_ERROR);
    // One active room. Bind per session and destroy every allocation on hangup.
    using Handle = std::shared_ptr<juice_server_t>;
    auto active = std::make_shared<Handle>();
    return {[=]() {
        active->reset();
        auto user = nonce(), password = nonce();
        juice_server_credentials_t cred{user.c_str(), password.c_str(), 8};
        juice_server_config_t cfg{};
        cfg.credentials = &cred;
        cfg.credentials_count = 1;
        cfg.max_allocations = 8;
        cfg.max_peers = 8;
        cfg.bind_address = cfg.external_address = host.c_str();
        cfg.port = listen;
        cfg.relay_port_range_begin = first;
        cfg.relay_port_range_end = last;
        cfg.realm = "ClassWindow";
        auto server = juice_server_create(&cfg);
        if (!server) throw std::runtime_error("TURN port unavailable");
        active->reset(server, juice_server_destroy);
        const auto address = host + ":" + std::to_string(listen);
        return json::array({json{{"urls","stun:"+address}},
                            json{{"urls","turn:"+address+"?transport=udp"},{"username",user},{"credential",password}}});
    }, [active]() { active->reset(); }};
}
}
