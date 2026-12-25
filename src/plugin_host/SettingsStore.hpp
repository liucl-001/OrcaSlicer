// Host-side settings store: one JSON file, write-through, atomic replace.
//
// Why this exists: the Anycubic plugins each kept a private copy of state (download_path lived in
// UtilityPlugin's member, login state lived in the app config), so two plugins could disagree about
// the same fact. Plugins now live in other processes, where a private copy is not even visible to
// the rest of the system, so every mutable value a plugin can set is persisted here and read back
// by whoever asks.
//
// Secrets (login token, username, password) are DPAPI-protected on Windows. On other platforms
// they are stored with a "protection":"none" marker in the file instead of pretending to be
// encrypted.

#pragma once

#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace ph {

class SettingsStore {
public:
    // `file` is created on first write; its parent directory is created as needed.
    explicit SettingsStore(std::filesystem::path file);
    ~SettingsStore();

    SettingsStore(const SettingsStore&)            = delete;
    SettingsStore& operator=(const SettingsStore&) = delete;

    // Reads the file. A missing file is not an error (an empty store is returned).
    bool load(std::string* err = nullptr);

    bool                     has(const std::string& key) const;
    std::string              get(const std::string& key, const std::string& fallback = {}) const;
    // Accepts "1"/"true"/"yes"/"on"/"y"/"t" as true; anything else is false.
    bool                     get_bool(const std::string& key, bool fallback = false) const;
    // Writes immediately; returns false with `err` when the file could not be replaced.
    bool set(const std::string& key, const std::string& value, std::string* err = nullptr);
    bool set_bool(const std::string& key, bool value, std::string* err = nullptr);
    bool erase(const std::string& key, std::string* err = nullptr);

    bool        has_secret(const std::string& key) const;
    std::string get_secret(const std::string& key) const;
    bool        set_secret(const std::string& key, const std::string& value, std::string* err = nullptr);
    bool        erase_secret(const std::string& key, std::string* err = nullptr);

    std::vector<std::string> keys() const;
    const std::filesystem::path& path() const;

    // "dpapi" on Windows, "none" elsewhere. Reported in the file so an operator can see what the
    // secret values actually are.
    std::string secret_protection() const;

private:
    bool write_locked(std::string* err);

    mutable std::mutex   m_mutex;
    std::filesystem::path m_path;
    std::map<std::string, std::string> m_values;
    std::map<std::string, std::string> m_secrets; // protected form, as stored in the file
};

} // namespace ph
