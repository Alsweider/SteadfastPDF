/* Copyright 2026 the SteadfastPDF project authors.
   License: GPLv3 */

// Exercise the actual GPUI client used by the NG updater, not base/Http.cpp.
// The test accepts only the private loopback server started by the harness.
#include "gpui.h"

#include <cstdio>
#include <cstring>
#include <string>

// The standalone executable supplies the host logging hook that GPUI expects.
// Keep library diagnostics visible without linking the reader or its settings.
namespace base {
void log(Str s) {
    if (s) {
        std::fwrite(s.s, 1, static_cast<size_t>(s.len), stderr);
    }
}
} // namespace base

namespace gp = gpui;

static bool Check(bool ok, const char* name) {
    std::printf("%s: GPUI HTTP %s\n", ok ? "PASS" : "FAIL", name);
    return ok;
}

static gp::Str View(const std::string& s) {
    return gp::Str((char*)s.data(), (int)s.size());
}

struct Received {
    int bytes = 0;
    bool correct = true;
};

static bool CountBody(void* ctx, const uint8_t* data, int n) {
    auto* recv = (Received*)ctx;
    for (int i = 0; i < n; i++) {
        recv->correct = recv->correct && data[i] == 67;
    }
    recv->bytes += n;
    return true;
}

int GpuiMain(int argc, char** argv) {
    const std::string prefix = "http://127.0.0.1:";
    if (argc != 2 || std::string(argv[1]).compare(0, prefix.size(), prefix) != 0) {
        return 2;
    }
    std::string base = argv[1];
    if (base.size() == prefix.size() || base.find_first_not_of("0123456789", prefix.size()) != std::string::npos) {
        return 2;
    }
    gp::HttpSetProxy(StrL("direct"));
    bool success = true;
    auto run = [&](const char* path, gp::HttpReq req, auto verify, const char* name) {
        std::string url = base + path;
        req.url = View(url);
        gp::HttpRsp rsp;
        bool sent = gp::HttpSend(req, &rsp);
        success = Check(verify(sent, rsp), name) && success;
        gp::HttpRspFree(&rsp);
    };

    gp::HttpReq req;
    run("/public-redirect", req, [](bool sent, const gp::HttpRsp& rsp) {
        return sent && rsp.status == 200 && rsp.body.len == 100000 && rsp.body.els[0] == 67;
    }, "follow redirect and read body");

    req.noRedirect = true;
    run("/public-redirect", req, [](bool sent, const gp::HttpRsp& rsp) {
        return sent && rsp.status == 302;
    }, "do not follow redirect");

    req = {};
    req.maxBodyBytes = 1024;
    run("/public-2mb", req, [](bool sent, const gp::HttpRsp& rsp) {
        return !sent && rsp.body.len <= 1024;
    }, "reject oversized successful response");

    req = {};
    req.errorBodyBytes = 4;
    run("/error", req, [](bool sent, const gp::HttpRsp& rsp) {
        return sent && rsp.status == 401 && rsp.body.len == 4 && std::memcmp(rsp.body.els, "unau", 4) == 0;
    }, "bound error response");

    req = {};
    Received recv;
    req.onBody = CountBody;
    req.onBodyCtx = &recv;
    run("/public", req, [&](bool sent, const gp::HttpRsp& rsp) {
        return sent && rsp.status == 200 && recv.bytes == 100000 && recv.correct;
    }, "stream complete update body");

    req = {};
    run("/truncated", req, [](bool sent, const gp::HttpRsp&) {
        return !sent;
    }, "reject truncated transfer");

    req = {};
    req.totalTimeoutMs = 1000;
    run("/slow", req, [](bool sent, const gp::HttpRsp&) {
        return !sent;
    }, "enforce total timeout");

    return success ? 0 : 1;
}

// GPUI provides main() on Unix, and wWinMain() on Windows. The test target
// is a console program so test logs and exit status are captured on Windows.
#if defined(_WIN32)
int main(int argc, char** argv) {
    return GpuiMain(argc, argv);
}
#endif
