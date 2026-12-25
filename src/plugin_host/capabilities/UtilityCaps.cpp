#include "UtilityCaps.hpp"

#include "CapabilityRegistry.hpp"
#include "SettingsStore.hpp"

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <filesystem>

using json = nlohmann::json;

namespace ph {
namespace {

constexpr const char* kKeyRegion         = "region";
constexpr const char* kKeyLanguage       = "language";
constexpr const char* kKeyDownloadPath   = "download_path";
constexpr const char* kKeyDeveloperMode  = "developer_mode";
constexpr const char* kKeyAutoLogin      = "user/auto_login";
constexpr const char* kSecToken          = "user/login_token";
constexpr const char* kSecUsername       = "user/username";
constexpr const char* kSecPassword       = "user/password";

std::string home_dir()
{
#ifdef _WIN32
    if (const char* profile = std::getenv("USERPROFILE"); profile != nullptr)
        return profile;
#else
    if (const char* home = std::getenv("HOME"); home != nullptr)
        return home;
#endif
    return {};
}

std::string default_download_dir(const std::string& app_name)
{
    const std::string home = home_dir();
    if (home.empty())
        return {};
    return (std::filesystem::path(home) / "Downloads" / app_name).string();
}

} // namespace

void register_utility_capabilities(CapabilityRegistry& registry, UtilityContext context)
{
    SettingsStore* settings = context.settings;

    registry.add({"data.app.versions", Face::Data, ThreadAffinity::Any, false,
                  "Slicer, application and build version numbers",
                  {},
                  [context](const std::string&) {
                      return rpc_ok(json{{"slic3r_version", context.slic3r_version},
                                         {"app_version", context.app_version},
                                         {"app_version_code", context.app_version_code}}
                                        .dump());
                  }});

    registry.add({"data.env.test", Face::Data, ThreadAffinity::Any, false,
                  "Developer/test environment flag", {}, [settings](const std::string&) {
                      return rpc_ok(json(settings->get_bool(kKeyDeveloperMode, false)).dump());
                  }});

    registry.add({"data.env.region", Face::Data, ThreadAffinity::Any, false,
                  "Configured service region (Global or a regional name)", {},
                  [settings, context](const std::string&) {
                      return rpc_ok(json(settings->get(kKeyRegion, context.default_region)).dump());
                  }});

    registry.add({"data.env.language", Face::Data, ThreadAffinity::Any, false,
                  "UI language code", {}, [settings, context](const std::string&) {
                      return rpc_ok(json(settings->get(kKeyLanguage, context.default_language)).dump());
                  }});

    // Derived, and derived consistently in one place: a regional deployment is "china env" for
    // every plugin, instead of each plugin comparing the string itself.
    registry.add({"data.env.china", Face::Data, ThreadAffinity::Any, false,
                  "True when the configured region is not Global", {},
                  [settings, context](const std::string&) {
                      const std::string region = settings->get(kKeyRegion, context.default_region);
                      return rpc_ok(json(region != "Global").dump());
                  }});

    registry.add({"data.paths.temp", Face::Data, ThreadAffinity::Any, false,
                  "Application temp directory (created on demand)", {},
                  [context](const std::string&) {
                      std::error_code ec;
                      const auto dir =
                          std::filesystem::temp_directory_path(ec) / context.app_name;
                      std::filesystem::create_directories(dir, ec);
                      return rpc_ok(json(dir.string()).dump());
                  }});

    registry.add({"data.paths.download", Face::Data, ThreadAffinity::Any, false,
                  "Download directory for plugin downloads", {},
                  [settings, context](const std::string&) {
                      const std::string stored = settings->get(kKeyDownloadPath);
                      return rpc_ok(json(stored.empty() ? default_download_dir(context.app_name)
                                                        : stored)
                                        .dump());
                  }});

    registry.add({"command.paths.set_download_path", Face::Command, ThreadAffinity::Any, false,
                  "Set and persist the download directory", {"path"},
                  [settings](const std::string& args_json) {
                      const json args = json::parse(args_json);
                      const std::string path = args.value("path", std::string());
                      if (path.empty())
                          return rpc_error(kErrInvalidParams, "path must not be empty");
                      std::error_code ec;
                      std::filesystem::create_directories(path, ec);
                      std::string err;
                      if (!settings->set(kKeyDownloadPath, path, &err))
                          return rpc_error(kErrUnavailable, err);
                      return rpc_ok(json{{"path", path}}.dump());
                  }});

    registry.add({"data.user.auto_login", Face::Data, ThreadAffinity::Any, false,
                  "Whether the app should log the user in automatically", {},
                  [settings](const std::string&) {
                      return rpc_ok(json(settings->get_bool(kKeyAutoLogin, false)).dump());
                  }});

    registry.add({"command.user.set_auto_login", Face::Command, ThreadAffinity::Any, false,
                  "Enable or disable automatic login", {"enabled"},
                  [settings](const std::string& args_json) {
                      const json args = json::parse(args_json);
                      std::string err;
                      if (!settings->set_bool(kKeyAutoLogin, args.value("enabled", false), &err))
                          return rpc_error(kErrUnavailable, err);
                      return rpc_ok("true");
                  }});

    registry.add({"data.user.token", Face::Data, ThreadAffinity::Any, false,
                  "Stored access token (empty when logged out)", {},
                  [settings](const std::string&) {
                      return rpc_ok(json(settings->get_secret(kSecToken)).dump());
                  }});

    // Setting a token implies "log me in again": the original flipped auto_login here too, and that
    // coupling is what keeps the login state consistent across a restart.
    registry.add({"command.user.set_token", Face::Command, ThreadAffinity::Any, false,
                  "Store the access token and enable auto login", {"token"},
                  [settings](const std::string& args_json) {
                      const json args  = json::parse(args_json);
                      const std::string token = args.value("token", std::string());
                      std::string err;
                      if (!settings->set_secret(kSecToken, token, &err))
                          return rpc_error(kErrUnavailable, err);
                      if (!settings->set_bool(kKeyAutoLogin, !token.empty(), &err))
                          return rpc_error(kErrUnavailable, err);
                      return rpc_ok("true");
                  }});

    registry.add({"data.user.credentials", Face::Data, ThreadAffinity::Any, false,
                  "Stored username and password (password empty unless saved)", {},
                  [settings](const std::string&) {
                      return rpc_ok(json{{"username", settings->get_secret(kSecUsername)},
                                         {"password", settings->get_secret(kSecPassword)}}
                                        .dump());
                  }});

    registry.add({"command.user.set_credentials", Face::Command, ThreadAffinity::Any, false,
                  "Store username and password and enable auto login", {"username", "password"},
                  [settings](const std::string& args_json) {
                      const json args = json::parse(args_json);
                      const std::string username = args.value("username", std::string());
                      const std::string password = args.value("password", std::string());
                      std::string err;
                      if (!settings->set_secret(kSecUsername, username, &err) ||
                          !settings->set_secret(kSecPassword, password, &err))
                          return rpc_error(kErrUnavailable, err);
                      if (!settings->set_bool(kKeyAutoLogin, !username.empty(), &err))
                          return rpc_error(kErrUnavailable, err);
                      return rpc_ok("true");
                  }});

    // Clears both credential styles unconditionally. The original picked one branch based on the
    // region, which leaves the other half of the login state behind.
    registry.add({"command.user.clear_login", Face::Command, ThreadAffinity::Any, false,
                  "Forget token, credentials and auto login", {},
                  [settings](const std::string&) {
                      std::string err;
                      settings->erase_secret(kSecToken, &err);
                      settings->erase_secret(kSecUsername, &err);
                      settings->erase_secret(kSecPassword, &err);
                      if (!settings->set_bool(kKeyAutoLogin, false, &err))
                          return rpc_error(kErrUnavailable, err);
                      return rpc_ok("true");
                  }});

    // The machine id needs the platform serial number, which belongs to the app side.
    registry.add_forwarded("data.machine.pcid", Face::Data, ThreadAffinity::Any,
                           "Machine identifier derived from the platform serial");
}

} // namespace ph
