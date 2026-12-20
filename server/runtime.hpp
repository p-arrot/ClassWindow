#pragma once
#include "contract.hpp"
#include <filesystem>
namespace cw {
std::string issue_certificate(const std::filesystem::path& dir, const std::string& ip);
struct Relay { IceProvider open; std::function<void()> close; };
Relay start_relay(const json& config);
}

