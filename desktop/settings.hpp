#pragma once
#include <windows.h>
#include <wincrypt.h>
#include <shlobj.h>
#include <json.hpp>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace fs = std::filesystem;
using json = nlohmann::json;
using std::string;
using std::wstring;

inline string utf8(const wstring& in) {
    if (in.empty()) return {};
    auto size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, in.c_str(), int(in.size()), nullptr,0,nullptr,nullptr);
    if (!size) throw std::runtime_error("invalid UTF16");
    string s(size, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, in.c_str(), int(in.size()),s.data(),size,nullptr,nullptr);
    return s;
}

inline wstring wide(const string& in) {
    if (in.empty()) return {};
    auto size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, in.c_str(), int(in.size()), nullptr,0);
    if (!size) throw std::runtime_error("invalid UTF8");
    wstring s(size, L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,in.c_str(),int(in.size()),s.data(),size);
    return s;
}

inline fs::path executable() {
    wchar_t buffer[32768];
    auto n = GetModuleFileNameW(nullptr,buffer,32768);
    if (!n || n >= 32768) throw std::runtime_error("missing path");
    return buffer;
}

inline fs::path profilePath(bool classroom) {
    PWSTR folder = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&folder)))
        throw std::runtime_error("missing profile");
    fs::path path(folder);
    CoTaskMemFree(folder);
    return path / L"ClassWindow" / (classroom? L"Classroom":L"Teacher");
}

inline constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
inline constexpr wchar_t kRunValue[] = L"ClassWindowClassroom";

inline bool startupEnabled() {
    wchar_t value[1024] = {};
    DWORD n = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER,kRunKey,kRunValue,RRF_RT_REG_SZ,
                        nullptr,value,&n) == ERROR_SUCCESS &&
           (L"\"" + executable().wstring() + L"\"") == value;
}

inline bool startup(bool enabled) {
    if (!enabled && !startupEnabled()) return true;
    HKEY key{};
    if (RegOpenKeyExW(HKEY_CURRENT_USER,kRunKey,0,KEY_SET_VALUE,&key)!=ERROR_SUCCESS) {
        if (!enabled) return false;
        if (RegCreateKeyExW(HKEY_CURRENT_USER,kRunKey,0,nullptr,0,KEY_SET_VALUE,nullptr,&key,nullptr)!=ERROR_SUCCESS)
            return false;
    }
    const wstring command = L"\"" + executable().wstring() + L"\"";
    LONG code = enabled? RegSetValueExW(key,kRunValue,0,REG_SZ,
        reinterpret_cast<const BYTE*>(command.c_str()),DWORD((command.size()+1)*sizeof(wchar_t)))
        : RegDeleteValueW(key,kRunValue);
    RegCloseKey(key);
    return code==ERROR_SUCCESS || (!enabled && code==ERROR_FILE_NOT_FOUND);
}

inline json readSettings(const fs::path& folder, bool classroom) {
    json fallback = {{"server",""},{"token",""},{"room",""},{"username","teacher"},
                     {"autoStart",classroom},{"autoReconnect",true},{"setupComplete",false},
                     {"authorized",false}};
    std::ifstream stream(folder / L"settings.bin",std::ios::binary|std::ios::ate);
    if (!stream || stream.tellg()<=0 || stream.tellg()>65536) return fallback;
    string bytes(static_cast<size_t>(stream.tellg()),'\0');
    stream.seekg(0);
    if (!stream.read(bytes.data(),bytes.size())) return fallback;
    DATA_BLOB input{DWORD(bytes.size()),reinterpret_cast<BYTE*>(bytes.data())}, output{};
    if (!CryptUnprotectData(&input,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&output)) return fallback;
    auto settings = json::parse(output.pbData,output.pbData+output.cbData,nullptr,false);
    SecureZeroMemory(output.pbData,output.cbData);
    LocalFree(output.pbData);
    if (!settings.is_object() || settings.value("classroom",!classroom)!=classroom) return fallback;
    fallback.update(settings);
    return fallback;
}

inline bool writeSettings(const fs::path& folder, const json& settings) {
    auto data = settings.dump();
    DATA_BLOB input{DWORD(data.size()),reinterpret_cast<BYTE*>(data.data())}, encrypted{};
    BOOL ok = CryptProtectData(&input,L"ClassWindow",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&encrypted);
    SecureZeroMemory(input.pbData,input.cbData);
    if (!ok) return false;
    const auto tmp = folder / L"settings.pending";
    std::ofstream file(tmp,std::ios::binary|std::ios::trunc);
    file.write(reinterpret_cast<char*>(encrypted.pbData),encrypted.cbData);
    LocalFree(encrypted.pbData);
    file.close();
    return file && MoveFileExW(tmp.c_str(),(folder/L"settings.bin").c_str(),
                              MOVEFILE_WRITE_THROUGH|MOVEFILE_REPLACE_EXISTING);
}

// Keep passwords and one-time codes out of storage, including error paths.
// A bearer token may never follow an edit to an unrelated server address.
inline json mergeSettings(const json& old, const json& msg, bool classroom) {
    json next=old;
    for (auto key:{"server","token","room","username","displayName","cameraId","micId","speakerId"}) {
        if (!msg.contains(key)) continue;
        const auto text = msg.at(key).get<string>();
        if (text.size()>2048 || text.find('\0')!=string::npos)
            throw std::runtime_error("bad field");
        next[key] = text;
    }
    for (auto key:{"autoStart","autoReconnect","setupComplete","authorized","remember"}) {
        if (msg.contains(key)) next[key]=msg.at(key).get<bool>();
    }
    next["classroom"]=classroom;
    if (!classroom) {
        next["autoStart"]=false;
        next["authorized"]=false;
        if (!next.value("remember",true)) next["token"]="";
    }
    const string server = next.at("server");
    const string token = next.at("token");
    if ((!server.empty() && (server.rfind("https://",0)!=0 ||
                server.substr(8).find_first_not_of("0123456789.:")!=string::npos ||
                server.size()>29 || server.size()<15)) ||
        (!token.empty() && server.empty())) throw std::runtime_error("invalid endpoint");
    if (server != old.at("server") || old.at("room")!=next.at("room")) {
        if (!token.empty() && token == old.at("token")) throw std::runtime_error("stale token");
    }
    if (classroom && !token.empty() && !next.at("authorized").get<bool>())
        throw std::runtime_error("not authorized");
    return next;
}

