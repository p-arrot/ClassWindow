#pragma once

#include "contract.hpp"

#include <memory>
#include <string>

namespace cw {

// A lightweight, single-room control-plane server. The implementation owns
// its SQLite database and CivetWeb context for the duration of serve().
class ControlServer {
public:
    ControlServer(const json& config, IceProvider ice, std::function<void()> end_session = {});
    ~ControlServer();

    ControlServer(const ControlServer&) = delete;
    ControlServer& operator=(const ControlServer&) = delete;

    void run_until(const std::function<bool()>& stop);
    void set_teacher_password(const std::string& password);
    std::string issue_pair_code();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace cw
