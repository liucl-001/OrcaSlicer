// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

#pragma once

// Is there a WebView2 runtime on this machine, and can this process reach it?
//
// "Installed" and "reachable" are reported separately on purpose: the runtime can be present while
// the loader that talks to it is not, and the two failures need different advice — one is "install
// the runtime", the other is "the copy you ran is incomplete". A single "cannot create WebView2"
// leaves the user guessing which.

#include <string>

namespace slic3rw::webview2 {

struct Info {
  bool installed = false;
  /** Always true here: the shell links the loader statically, so it cannot be missing at run time.
   *  Kept so callers can print one line about both, and so a future dynamically-loaded host keeps
   *  reporting honestly. */
  bool loader = true;
  /** e.g. "131.0.2903.112"; empty when it could not be read. */
  std::wstring version;
  /** Where the answer came from: loader-api, registry(hklm-wow64), registry(hkcu), filesystem(...). */
  std::string source;

  bool usable() const { return installed && loader; }
};

/** Cheap enough to call at start-up: one loader API call, then the registry, then the install trees.
 *  The answer is computed once per process. */
Info Detect();

/** Opens the official download page in the user's browser. Nothing is downloaded or run by this
 *  program: the runtime ships with every supported Windows, and a self-elevating download would be a
 *  supply-chain risk for no gain. Returns false with a reason in `error` — the caller asks the user to
 *  install and start again. */
bool InstallRuntime(std::string *error);

/** The download URL, so a refusal can tell the user where to go instead. */
const wchar_t *RuntimeDownloadUrl();

}  // namespace slic3rw::webview2
