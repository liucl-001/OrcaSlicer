// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// A test runner small enough to read in one sitting. GoogleTest would be one more dependency to
// vendor for what is a few dozen assertions; this keeps the build offline and the failure output
// (file:line plus the expression) is the part that actually matters.

#pragma once

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace testfw {

struct Case {
    const char* name;
    void (*fn)();
};

inline std::vector<Case>& registry() {
    static std::vector<Case> cases;
    return cases;
}

inline int& failures() {
    static int n = 0;
    return n;
}

inline int& checks() {
    static int n = 0;
    return n;
}

struct Registrar {
    Registrar(const char* name, void (*fn)()) { registry().push_back(Case{name, fn}); }
};

inline void report(bool ok, const char* expr, const char* file, int line) {
    ++checks();
    if (ok)
        return;
    ++failures();
    std::printf("FAIL %s:%d  %s\n", file, line, expr);
}

}  // namespace testfw

#define TEST_CASE(name)                                              \
    static void name();                                              \
    static ::testfw::Registrar name##_registrar(#name, &name);       \
    static void name()

#define CHECK(expr) ::testfw::report(static_cast<bool>(expr), #expr, __FILE__, __LINE__)

#define CHECK_EQ(a, b)                                                                     \
    do {                                                                                   \
        const auto& lhs_ = (a);                                                            \
        const auto& rhs_ = (b);                                                            \
        ::testfw::report(lhs_ == rhs_, #a " == " #b, __FILE__, __LINE__);                  \
    } while (0)

#define CHECK_MSG(expr, msg)                                                              \
    do {                                                                                  \
        const bool ok_ = static_cast<bool>(expr);                                         \
        if (!ok_)                                                                         \
            std::printf("  detail: %s\n", std::string(msg).c_str());                      \
        ::testfw::report(ok_, #expr, __FILE__, __LINE__);                                 \
    } while (0)
