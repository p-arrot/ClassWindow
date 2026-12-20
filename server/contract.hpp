#pragma once
#include <functional>
#include <string>
#include "vendor/json.hpp"
namespace cw {
using json = nlohmann::json;
// All paths UTF-8, absolute. Config fields bind, https_port, certificate (PEM includes key), private_key, room, teacher_username, teacher_display_name, data_dir, web_root.
using IceProvider = std::function<json()>; // returns JSON array for iceServers
// blocking, wait until stop() true, initialize DB if needed, throw runtime_error on failure
void serve(const json& config, IceProvider ice, std::function<bool()> stop, std::function<void()> end_session = {});
// create DB + set teacher password, invalidate teacher tokens. Separate CLI runs while stopped.
void set_password(const json& config, const std::string& password);
// revoke old pairing, issue single-use pair code valid 30 min
std::string new_pair_code(const json& config);
}

