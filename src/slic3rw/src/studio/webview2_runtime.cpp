// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

#include "webview2_runtime.h"

#include <windows.h>
#include <shellapi.h>
#include <WebView2.h>

#include <vector>

namespace slic3rw::webview2 {
namespace {

constexpr wchar_t kClientGuid[] = L"{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}";
constexpr wchar_t kBootstrapperUrl[] = L"https://go.microsoft.com/fwlink/p/?LinkId=2124703";

std::wstring EnvironmentVariable(const wchar_t *name) {
  const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
  if (size == 0) return {};
  std::wstring value(size, L'\0');
  const DWORD written = GetEnvironmentVariableW(name, value.data(), size);
  value.resize(written);
  return value;
}

/** The pv value under EdgeUpdate\Clients\<guid>, or empty. */
std::wstring RegistryVersion(HKEY root, const std::wstring &sub_key) {
  HKEY key = nullptr;
  if (RegOpenKeyExW(root, sub_key.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS &&
      RegOpenKeyExW(root, sub_key.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
    return {};
  wchar_t buffer[64]{};
  DWORD bytes = sizeof(buffer) - sizeof(wchar_t);
  const bool ok = RegQueryValueExW(key, L"pv", nullptr, nullptr, reinterpret_cast<LPBYTE>(buffer),
                                   &bytes) == ERROR_SUCCESS;
  RegCloseKey(key);
  return ok ? std::wstring(buffer) : std::wstring();
}

/** Newest version directory under "\Microsoft\EdgeWebView\Application". */
std::wstring VersionFromDisk(const std::wstring &base) {
  const std::wstring root = base + L"\\Microsoft\\EdgeWebView\\Application";
  WIN32_FIND_DATAW data{};
  HANDLE find = FindFirstFileW((root + L"\\*").c_str(), &data);
  if (find == INVALID_HANDLE_VALUE) return {};
  std::wstring best;
  do {
    if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
    if (data.cFileName[0] == L'.') continue;
    // Only a directory that carries the browser DLL is an install.
    if (GetFileAttributesW((root + L"\\" + data.cFileName + L"\\msedgewebview2.exe").c_str()) ==
        INVALID_FILE_ATTRIBUTES)
      continue;
    if (best.empty() || wcscmp(data.cFileName, best.c_str()) > 0) best = data.cFileName;
  } while (FindNextFileW(find, &data));
  FindClose(find);
  return best;
}

/** A machine with Edge installed can host the WebView2 control out of Edge's own runtime tree. It is
 *  not registered as a WebView2 client, so the registry says nothing about it — only the tree does. */
std::wstring VersionFromEdge(const std::wstring &base) {
  const std::wstring root = base + L"\\Microsoft\\Edge\\Application";
  WIN32_FIND_DATAW data{};
  HANDLE find = FindFirstFileW((root + L"\\*").c_str(), &data);
  if (find == INVALID_HANDLE_VALUE) return {};
  std::wstring best;
  do {
    if (!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
    if (data.cFileName[0] == L'.') continue;
    if (GetFileAttributesW((root + L"\\" + data.cFileName + L"\\EBWebView\\msedgewebview2.exe").c_str()) ==
        INVALID_FILE_ATTRIBUTES)
      continue;
    if (best.empty() || wcscmp(data.cFileName, best.c_str()) > 0) best = data.cFileName;
  } while (FindNextFileW(find, &data));
  FindClose(find);
  return best;
}

std::string Narrow(const std::wstring &text) {
  if (text.empty()) return {};
  const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                       nullptr, 0, nullptr, nullptr);
  std::string out(static_cast<size_t>(size), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size,
                      nullptr, nullptr);
  return out;
}

}  // namespace

const wchar_t *RuntimeDownloadUrl() { return kBootstrapperUrl; }

Info Detect() {
  // Probed once per process: the answer cannot change while the shell is running, and the loader call
  // is not free — asking repeatedly is what makes start-up look like it is going online.
  static const Info cached = [] {
    Info info;

    // The loader is statically linked, so asking it is the shortest route to the truth. It reports the
    // version of whatever runtime the client will actually use, not merely what is on disk.
    LPWSTR version = nullptr;
    if (SUCCEEDED(GetAvailableCoreWebView2BrowserVersionString(nullptr, &version)) && version) {
      info.version = version;
      CoTaskMemFree(version);
      if (!info.version.empty()) {
        info.installed = true;
        info.source = "loader-api";
        return info;
      }
    }

    // The runtime can be installed and still not answer the loader API (a damaged fix-up, a locked
    // file). The registry and the install tree are the official fallbacks.
    const std::wstring client = std::wstring(L"SOFTWARE\\Microsoft\\EdgeUpdate\\Clients\\") + kClientGuid;
    const std::wstring client_wow = std::wstring(L"SOFTWARE\\WOW6432Node\\Microsoft\\EdgeUpdate\\Clients\\") + kClientGuid;
    struct Attempt {
      HKEY root;
      const std::wstring *key;
      const char *source;
    } attempts[] = {
        {HKEY_LOCAL_MACHINE, &client_wow, "registry(hklm-wow64)"},
        {HKEY_LOCAL_MACHINE, &client, "registry(hklm)"},
        {HKEY_CURRENT_USER, &client, "registry(hkcu)"},
    };
    for (const Attempt &attempt : attempts) {
      const std::wstring value = RegistryVersion(attempt.root, *attempt.key);
      if (value.empty()) continue;
      info.installed = true;
      info.version = value;
      info.source = attempt.source;
      return info;
    }

    for (const wchar_t *name : {L"ProgramFiles(x86)", L"ProgramFiles", L"LOCALAPPDATA"}) {
      const std::wstring base = EnvironmentVariable(name);
      if (base.empty()) continue;
      const std::wstring found = VersionFromDisk(base);
      if (found.empty()) continue;
      info.installed = true;
      info.version = found;
      info.source = "filesystem(" + Narrow(name) + ")";
      return info;
    }

    // Some machines carry no WebView2 client at all and still render the control out of Edge.
    for (const wchar_t *name : {L"ProgramFiles(x86)", L"ProgramFiles"}) {
      const std::wstring base = EnvironmentVariable(name);
      if (base.empty()) continue;
      const std::wstring found = VersionFromEdge(base);
      if (found.empty()) continue;
      info.installed = true;
      info.version = found;
      info.source = "edge(" + Narrow(name) + ")";
      return info;
    }

    return info;
  }();
  return cached;
}

bool InstallRuntime(std::string *error) {
  // Deliberately no download: the shell does not fetch an installer and run it with elevation. A
  // program that quietly pulls an executable off the network and elevates it is a supply-chain risk
  // for no gain here, and the runtime ships with every supported Windows. The page is opened, the
  // user installs it, and the next start finds it.
  const HINSTANCE launched =
      ShellExecuteW(nullptr, L"open", kBootstrapperUrl, nullptr, nullptr, SW_SHOWNORMAL);
  if (reinterpret_cast<INT_PTR>(launched) <= 32) {
    if (error) *error = "cannot open the download page (ShellExecute " +
                        std::to_string(reinterpret_cast<INT_PTR>(launched)) + ")";
    return false;
  }
  if (error) *error = "the download page was opened; install the runtime and start the shell again";
  return false;
}

}  // namespace slic3rw::webview2
