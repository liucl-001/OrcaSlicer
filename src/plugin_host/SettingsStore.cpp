#include "SettingsStore.hpp"

#include <nlohmann/json.hpp>

#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <wincrypt.h>
#else
#  include <sys/stat.h>
#endif

using json = nlohmann::json;

namespace ph {
namespace {

#ifdef _WIN32

std::string base64_encode(const std::vector<BYTE>& bytes)
{
    DWORD chars = 0;
    if (!CryptBinaryToStringA(bytes.data(), static_cast<DWORD>(bytes.size()),
                              CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &chars))
        return {};
    std::string out(chars, '\0');
    if (!CryptBinaryToStringA(bytes.data(), static_cast<DWORD>(bytes.size()),
                              CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, out.data(), &chars))
        return {};
    out.resize(chars);
    while (!out.empty() && (out.back() == '\0' || out.back() == '\n' || out.back() == '\r'))
        out.pop_back();
    return out;
}

bool base64_decode(const std::string& text, std::vector<BYTE>& out)
{
    DWORD size = 0;
    if (!CryptStringToBinaryA(text.c_str(), static_cast<DWORD>(text.size()),
                              CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr))
        return false;
    out.resize(size);
    return CryptStringToBinaryA(text.c_str(), static_cast<DWORD>(text.size()), CRYPT_STRING_BASE64,
                                out.data(), &size, nullptr, nullptr) != FALSE;
}

// DPAPI, user scope: the value can only be read back by the same Windows user on this machine.
std::string protect(const std::string& plain)
{
    DATA_BLOB in{};
    in.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(plain.data()));
    in.cbData = static_cast<DWORD>(plain.size());

    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"orcaslicer plugin host", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &out))
        return {};
    std::vector<BYTE> bytes(out.pbData, out.pbData + out.cbData);
    LocalFree(out.pbData);
    return "dpapi:" + base64_encode(bytes);
}

std::string unprotect(const std::string& stored)
{
    const std::string prefix = "dpapi:";
    if (stored.rfind(prefix, 0) != 0)
        return {};
    std::vector<BYTE> bytes;
    if (!base64_decode(stored.substr(prefix.size()), bytes))
        return {};

    DATA_BLOB in{};
    in.pbData = bytes.data();
    in.cbData = static_cast<DWORD>(bytes.size());

    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return {};
    std::string plain(reinterpret_cast<char*>(out.pbData), out.cbData);
    LocalFree(out.pbData);
    return plain;
}

constexpr const char* kProtection = "dpapi";

#else

// No platform secret store in this build: the values are base64'd and the file says so, rather than
// claiming an encryption that does not exist.
std::string base64_encode_plain(const std::string& text);
std::string base64_decode_plain(const std::string& text);

std::string protect(const std::string& plain) { return "plain:" + base64_encode_plain(plain); }
std::string unprotect(const std::string& stored)
{
    const std::string prefix = "plain:";
    if (stored.rfind(prefix, 0) != 0)
        return {};
    return base64_decode_plain(stored.substr(prefix.size()));
}
constexpr const char* kProtection = "none";

static const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64_encode_plain(const std::string& text)
{
    std::string out;
    int         value = 0, bits = -6;
    for (const unsigned char c : text) {
        value = (value << 8) + c;
        bits += 8;
        while (bits >= 0) {
            out += kB64[(value >> bits) & 0x3F];
            bits -= 6;
        }
    }
    if (bits > -6)
        out += kB64[((value << 8) >> (bits + 8)) & 0x3F];
    while (out.size() % 4)
        out += '=';
    return out;
}

std::string base64_decode_plain(const std::string& text)
{
    std::string out;
    int         value = 0, bits = -8;
    for (const unsigned char c : text) {
        if (c == '=')
            break;
        const char* pos = std::strchr(kB64, c);
        if (pos == nullptr)
            continue;
        value = (value << 6) + static_cast<int>(pos - kB64);
        bits += 6;
        if (bits >= 0) {
            out += static_cast<char>((value >> bits) & 0xFF);
            bits -= 8;
        }
    }
    return out;
}

#endif

std::string lower(std::string text)
{
    for (char& c : text)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

} // namespace

SettingsStore::SettingsStore(std::filesystem::path file) : m_path(std::move(file)) {}
SettingsStore::~SettingsStore() = default;

const std::filesystem::path& SettingsStore::path() const { return m_path; }

std::string SettingsStore::secret_protection() const { return kProtection; }

bool SettingsStore::load(std::string* err)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_values.clear();
    m_secrets.clear();

    std::error_code ec;
    if (!std::filesystem::exists(m_path, ec))
        return true; // empty store

    std::ifstream in(m_path, std::ios::binary);
    if (!in) {
        if (err != nullptr)
            *err = "cannot open " + m_path.string();
        return false;
    }
    std::stringstream buffer;
    buffer << in.rdbuf();

    json doc;
    try {
        doc = json::parse(buffer.str());
    } catch (const std::exception& e) {
        if (err != nullptr)
            *err = std::string("settings file is not valid JSON: ") + e.what();
        return false;
    }

    if (doc.contains("values") && doc["values"].is_object())
        for (auto it = doc["values"].begin(); it != doc["values"].end(); ++it)
            if (it.value().is_string())
                m_values[it.key()] = it.value().get<std::string>();
    if (doc.contains("secrets") && doc["secrets"].is_object())
        for (auto it = doc["secrets"].begin(); it != doc["secrets"].end(); ++it)
            if (it.value().is_string())
                m_secrets[it.key()] = it.value().get<std::string>();
    return true;
}

bool SettingsStore::write_locked(std::string* err)
{
    json doc;
    doc["version"]             = 1;
    doc["secret_protection"]   = kProtection;
    doc["values"]              = json::object();
    doc["secrets"]             = json::object();
    for (const auto& entry : m_values)
        doc["values"][entry.first] = entry.second;
    for (const auto& entry : m_secrets)
        doc["secrets"][entry.first] = entry.second;

    std::error_code ec;
    const auto parent = m_path.parent_path();
    if (!parent.empty())
        std::filesystem::create_directories(parent, ec);

    const auto tmp = m_path.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            if (err != nullptr)
                *err = "cannot write " + tmp;
            return false;
        }
        out << doc.dump(2);
        if (!out) {
            if (err != nullptr)
                *err = "write failed for " + tmp;
            return false;
        }
    }

#ifndef _WIN32
    ::chmod(tmp.c_str(), S_IRUSR | S_IWUSR); // secrets file: owner only
#endif

    std::filesystem::rename(tmp, m_path, ec);
    if (ec) {
        if (err != nullptr)
            *err = "cannot replace " + m_path.string() + ": " + ec.message();
        return false;
    }
    return true;
}

bool SettingsStore::has(const std::string& key) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_values.count(key) != 0;
}

std::string SettingsStore::get(const std::string& key, const std::string& fallback) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_values.find(key);
    return it == m_values.end() ? fallback : it->second;
}

bool SettingsStore::get_bool(const std::string& key, bool fallback) const
{
    const std::string raw = lower(get(key, fallback ? "true" : "false"));
    return raw == "1" || raw == "true" || raw == "yes" || raw == "on" || raw == "y" || raw == "t";
}

bool SettingsStore::set(const std::string& key, const std::string& value, std::string* err)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_values[key] = value;
    return write_locked(err);
}

bool SettingsStore::set_bool(const std::string& key, bool value, std::string* err)
{
    return set(key, value ? "true" : "false", err);
}

bool SettingsStore::erase(const std::string& key, std::string* err)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_values.erase(key);
    return write_locked(err);
}

bool SettingsStore::has_secret(const std::string& key) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_secrets.count(key) != 0;
}

std::string SettingsStore::get_secret(const std::string& key) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_secrets.find(key);
    return it == m_secrets.end() ? std::string() : unprotect(it->second);
}

bool SettingsStore::set_secret(const std::string& key, const std::string& value, std::string* err)
{
    const std::string stored = value.empty() ? std::string() : protect(value);
    if (!value.empty() && stored.empty()) {
        if (err != nullptr)
            *err = "secret protection failed";
        return false;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    if (value.empty())
        m_secrets.erase(key);
    else
        m_secrets[key] = stored;
    return write_locked(err);
}

bool SettingsStore::erase_secret(const std::string& key, std::string* err)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_secrets.erase(key);
    return write_locked(err);
}

std::vector<std::string> SettingsStore::keys() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<std::string> out;
    out.reserve(m_values.size());
    for (const auto& entry : m_values)
        out.push_back(entry.first);
    return out;
}

} // namespace ph
