/* Def Jam: Fight for NY NX: Automatic GitHub Release updater using native Horizon OS SSL + BSD sockets.
 * Ported from lemooz/heronemesis-nx (includes ENOENT SocketDescriptor fix + TLS diagnostics).
 * Targets https://api.github.com/repos/lemooz/dfjamny-nx/releases/latest.
 */
#include "updater.h"
#include "mod_menu.h"

#ifdef __SWITCH__
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <switch.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#ifndef DEFJAM_PORT_VERSION
#define DEFJAM_PORT_VERSION "1.0.1"
#endif

namespace {

constexpr const char* kRepoApiUrl = "https://api.github.com/repos/lemooz/dfjamny-nx/releases/latest";

std::mutex g_banner_m;
std::string g_banner;
std::chrono::steady_clock::time_point g_banner_until{};
std::atomic<bool> g_running{false};
std::atomic<bool> g_update_ready{false};
std::string g_installed_tag;

void SetBanner(const std::string& msg, int seconds = 10) {
    {
        std::lock_guard<std::mutex> lock(g_banner_m);
        g_banner = msg;
        g_banner_until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    }
    defjam_mod_menu_mark_dirty();
}

struct ParsedUrl {
    std::string host;
    std::string port = "443";
    std::string path = "/";
    bool valid = false;
};

ParsedUrl ParseHttpsUrl(const std::string& url) {
    ParsedUrl out;
    const std::string prefix = "https://";
    if (url.rfind(prefix, 0) != 0) return out;
    size_t host_start = prefix.size();
    size_t slash = url.find('/', host_start);
    std::string authority = (slash == std::string::npos) ? url.substr(host_start) : url.substr(host_start, slash - host_start);
    out.path = (slash == std::string::npos) ? "/" : url.substr(slash);
    size_t colon = authority.find(':');
    if (colon != std::string::npos) {
        out.host = authority.substr(0, colon);
        out.port = authority.substr(colon + 1);
    } else {
        out.host = authority;
    }
    out.valid = !out.host.empty();
    return out;
}

bool ParseSemver(const std::string& raw, int& maj, int& minv, int& pat) {
    maj = minv = pat = 0;
    size_t i = 0;
    while (i < raw.size() && (raw[i] == 'v' || raw[i] == 'V' || std::isspace((unsigned char)raw[i]))) i++;
    if (i >= raw.size() || !std::isdigit((unsigned char)raw[i])) return false;
    return std::sscanf(raw.c_str() + i, "%d.%d.%d", &maj, &minv, &pat) >= 2;
}

bool IsNewerVersion(const std::string& remote_tag, const std::string& local_ver) {
    int r1 = 0, r2 = 0, r3 = 0, l1 = 0, l2 = 0, l3 = 0;
    if (!ParseSemver(remote_tag, r1, r2, r3) || !ParseSemver(local_ver, l1, l2, l3)) return false;
    if (r1 != l1) return r1 > l1;
    if (r2 != l2) return r2 > l2;
    return r3 > l3;
}

std::string JsonStringField(const std::string& json, const std::string& key, size_t start_pos = 0) {
    std::string pat = "\"" + key + "\"";
    size_t k = json.find(pat, start_pos);
    if (k == std::string::npos) return {};
    size_t colon = json.find(':', k + pat.size());
    if (colon == std::string::npos) return {};
    size_t q1 = json.find('"', colon + 1);
    if (q1 == std::string::npos) return {};
    std::string val;
    for (size_t i = q1 + 1; i < json.size(); i++) {
        if (json[i] == '\\' && i + 1 < json.size()) {
            val.push_back(json[++i]);
        } else if (json[i] == '"') {
            return val;
        } else {
            val.push_back(json[i]);
        }
    }
    return {};
}

std::string FindNroDownloadUrl(const std::string& json) {
    size_t pos = 0;
    while (true) {
        size_t k = json.find("\"browser_download_url\"", pos);
        if (k == std::string::npos) return {};
        std::string url = JsonStringField(json, "browser_download_url", k);
        pos = k + 22;
        if (url.size() >= 4) {
            std::string tail = url.substr(url.size() - 4);
            std::transform(tail.begin(), tail.end(), tail.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            if (tail == ".nro") return url;
        }
    }
}

bool HttpsGet(const std::string& start_url, std::string* out_body, FILE* out_file, size_t* out_bytes,
              int timeout_sec = 6, int max_redirects = 5) {
    std::string cur_url = start_url;
    for (int redir = 0; redir <= max_redirects; redir++) {
        ParsedUrl u = ParseHttpsUrl(cur_url);
        if (!u.valid) return false;

        struct addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        struct addrinfo* res = nullptr;
        if (getaddrinfo(u.host.c_str(), u.port.c_str(), &hints, &res) != 0 || !res) {
            fprintf(stderr, "[updater] getaddrinfo failed for %s (errno=%d)\n", u.host.c_str(), errno);
            return false;
        }

        int sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
        if (sock < 0) {
            fprintf(stderr, "[updater] socket() failed (errno=%d)\n", errno);
            freeaddrinfo(res);
            return false;
        }
        struct timeval tv{timeout_sec, 0};
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        if (connect(sock, res->ai_addr, res->ai_addrlen) != 0) {
            fprintf(stderr, "[updater] connect(%s:%s) failed (errno=%d)\n", u.host.c_str(), u.port.c_str(), errno);
            close(sock);
            freeaddrinfo(res);
            return false;
        }
        freeaddrinfo(res);

        SslContext ctx{};
        SslConnection conn{};
        Result rc = sslCreateContext(&ctx, SslVersion_TlsV12 | SslVersion_TlsV13);
        if (R_FAILED(rc)) rc = sslCreateContext(&ctx, SslVersion_Auto);
        if (R_SUCCEEDED(rc)) rc = sslContextCreateConnection(&ctx, &conn);
        if (R_SUCCEEDED(rc)) rc = sslConnectionSetOption(&conn, SslOptionType_DoNotCloseSocket, true);
        if (R_SUCCEEDED(rc)) {
            errno = 0;
            if (socketSslConnectionSetSocketDescriptor(&conn, sock) < 0 && errno != ENOENT) {
                fprintf(stderr, "[updater] SetSocketDescriptor failed (errno=%d)\n", errno);
                rc = MAKERESULT(Module_Libnx, 1);
            }
        }
        if (R_SUCCEEDED(rc)) rc = sslConnectionSetHostName(&conn, u.host.c_str(), uint32_t(u.host.size()));
        if (R_SUCCEEDED(rc)) rc = sslConnectionSetVerifyOption(&conn, SslVerifyOption_PeerCa | SslVerifyOption_HostName);
        if (R_SUCCEEDED(rc)) rc = sslConnectionDoHandshake(&conn, nullptr, nullptr, nullptr, 0);
        if (R_FAILED(rc)) {
            fprintf(stderr, "[updater] TLS handshake failed for %s (rc=0x%X)\n", u.host.c_str(), rc);
            sslConnectionClose(&conn);
            sslContextClose(&ctx);
            close(sock);
            return false;
        }

        std::string req = "GET " + u.path + " HTTP/1.1\r\n"
                          "Host: " + u.host + "\r\n"
                          "User-Agent: DefJamFFNY-NX/" DEFJAM_PORT_VERSION "\r\n"
                          "Accept: application/vnd.github+json, application/octet-stream, */*\r\n"
                          "Connection: close\r\n\r\n";

        size_t sent = 0;
        bool ok = true;
        while (sent < req.size()) {
            u32 n = 0;
            rc = sslConnectionWrite(&conn, req.data() + sent, uint32_t(req.size() - sent), &n);
            if (R_FAILED(rc) || n == 0) {
                ok = false;
                break;
            }
            sent += n;
        }

        std::string header_buf;
        std::vector<uint8_t> buf(32768);
        bool headers_done = false;
        int status_code = 0;
        bool chunked = false;
        std::string location;
        size_t body_bytes = 0;
        std::string chunk_acc;

        auto consume_body = [&](const uint8_t* data, size_t len) -> bool {
            if (!len) return true;
            if (!chunked) {
                body_bytes += len;
                if (out_body) out_body->append(reinterpret_cast<const char*>(data), len);
                if (out_file && std::fwrite(data, 1, len, out_file) != len) return false;
                return true;
            }
            chunk_acc.append(reinterpret_cast<const char*>(data), len);
            for (;;) {
                size_t crlf = chunk_acc.find("\r\n");
                if (crlf == std::string::npos) break;
                size_t csz = 0;
                if (std::sscanf(chunk_acc.substr(0, crlf).c_str(), "%zx", &csz) != 1) break;
                if (csz == 0) {
                    chunk_acc.clear();
                    break;
                }
                if (chunk_acc.size() < crlf + 2 + csz + 2) break;
                const char* ptr = chunk_acc.data() + crlf + 2;
                body_bytes += csz;
                if (out_body) out_body->append(ptr, csz);
                if (out_file && std::fwrite(ptr, 1, csz, out_file) != csz) return false;
                chunk_acc.erase(0, crlf + 2 + csz + 2);
            }
            return true;
        };

        while (ok) {
            u32 got = 0;
            rc = sslConnectionRead(&conn, buf.data(), uint32_t(buf.size()), &got);
            if (R_FAILED(rc) || got == 0) break;
            if (!headers_done) {
                header_buf.append(reinterpret_cast<const char*>(buf.data()), got);
                size_t sep = header_buf.find("\r\n\r\n");
                if (sep == std::string::npos) {
                    if (header_buf.size() > 65536) {
                        ok = false;
                        break;
                    }
                    continue;
                }
                headers_done = true;
                std::string hdrs = header_buf.substr(0, sep);
                std::sscanf(hdrs.c_str(), "HTTP/%*d.%*d %d", &status_code);
                std::string low = hdrs;
                std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                if (low.find("transfer-encoding: chunked") != std::string::npos) chunked = true;
                size_t loc_pos = low.find("\r\nlocation:");
                if (loc_pos != std::string::npos) {
                    size_t vstart = loc_pos + 11;
                    while (vstart < hdrs.size() && hdrs[vstart] == ' ') vstart++;
                    size_t vend = hdrs.find("\r\n", vstart);
                    location = hdrs.substr(vstart, vend == std::string::npos ? std::string::npos : vend - vstart);
                }
                if (status_code >= 300 && status_code < 400 && !location.empty()) break;
                if (status_code != 200) {
                    ok = false;
                    break;
                }
                size_t rem_off = sep + 4;
                if (rem_off < header_buf.size()) {
                    ok = consume_body(reinterpret_cast<const uint8_t*>(header_buf.data() + rem_off),
                                      header_buf.size() - rem_off);
                }
                header_buf.clear();
            } else {
                ok = consume_body(buf.data(), got);
            }
        }

        sslConnectionClose(&conn);
        sslContextClose(&ctx);
        close(sock);

        if (status_code >= 300 && status_code < 400 && !location.empty()) {
            cur_url = location;
            if (out_body) out_body->clear();
            if (out_file) std::rewind(out_file);
            continue;
        }
        if (out_bytes) *out_bytes = body_bytes;
        return ok && headers_done && status_code == 200;
    }
    return false;
}

bool ValidateNroFile(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    uint8_t hdr[0x20] = {};
    size_t n = std::fread(hdr, 1, sizeof(hdr), f);
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fclose(f);
    return n == sizeof(hdr) && sz > (1 << 20) && std::memcmp(hdr + 0x10, "NRO0", 4) == 0;
}

void RunUpdateCheck(bool manual) {
    if (g_running.exchange(true)) return;
    struct Guard { ~Guard() { g_running.store(false); } } guard;

    Result sock_rc = socketInitializeDefault();
    bool own_socket = R_SUCCEEDED(sock_rc);
    if (R_FAILED(sock_rc) && sock_rc != MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized)) {
        fprintf(stderr, "[updater] socketInitializeDefault failed (0x%X)\n", sock_rc);
        if (manual) SetBanner("Network unavailable on Switch.", 5);
        return;
    }
    if (R_FAILED(sslInitialize(2))) {
        if (own_socket) socketExit();
        fprintf(stderr, "[updater] sslInitialize failed\n");
        if (manual) SetBanner("SSL service unavailable.", 5);
        return;
    }

    fprintf(stderr, "[updater] checking %s (installed v%s)\n", kRepoApiUrl, DEFJAM_PORT_VERSION);
    if (manual) SetBanner("Checking GitHub for updates...", 5);

    std::string json;
    bool fetched = HttpsGet(kRepoApiUrl, &json, nullptr, nullptr, 5);
    if (!fetched || json.empty()) {
        fprintf(stderr, "[updater] GitHub release check returned no release (offline or none published)\n");
        if (manual) SetBanner("No response from GitHub (offline or no release).", 5);
        sslExit();
        if (own_socket) socketExit();
        return;
    }

    std::string tag = JsonStringField(json, "tag_name");
    fprintf(stderr, "[updater] latest tag=%s (local v%s)\n", tag.c_str(), DEFJAM_PORT_VERSION);
    if (!IsNewerVersion(tag, DEFJAM_PORT_VERSION)) {
        if (manual) SetBanner("Def Jam NX is up to date (v" DEFJAM_PORT_VERSION ").", 5);
        sslExit();
        if (own_socket) socketExit();
        return;
    }

    std::string nro_url = FindNroDownloadUrl(json);
    if (nro_url.empty()) {
        SetBanner("New version " + tag + " available on GitHub!", 10);
        sslExit();
        if (own_socket) socketExit();
        return;
    }

    fprintf(stderr, "[updater] downloading %s -> %s\n", tag.c_str(), nro_url.c_str());
    SetBanner("Downloading update " + tag + "...", 60);

    const char* cur_nro = defjam_mod_menu_get_nro_path();
    std::string nro_path = (cur_nro && cur_nro[0]) ? cur_nro : "sdmc:/switch/defjamx_re/defjamx.nro";
    std::string tmp_path = nro_path + ".new";
    std::string bak_path = nro_path + ".bak";

    FILE* f = std::fopen(tmp_path.c_str(), "wb");
    size_t downloaded = 0;
    bool dl_ok = f && HttpsGet(nro_url, nullptr, f, &downloaded, 20);
    if (f) std::fclose(f);

    if (!dl_ok || !ValidateNroFile(tmp_path)) {
        fprintf(stderr, "[updater] download failed or invalid NRO (%zu bytes)\n", downloaded);
        std::remove(tmp_path.c_str());
        SetBanner("Failed to download update " + tag + ".", 8);
        sslExit();
        if (own_socket) socketExit();
        return;
    }

    std::remove(bak_path.c_str());
    std::rename(nro_path.c_str(), bak_path.c_str());
    if (std::rename(tmp_path.c_str(), nro_path.c_str()) != 0) {
        fprintf(stderr, "[updater] rename failed, restoring backup\n");
        std::rename(bak_path.c_str(), nro_path.c_str());
        SetBanner("Error installing update " + tag + ".", 8);
    } else {
        {
            std::lock_guard<std::mutex> lock(g_banner_m);
            g_installed_tag = tag;
        }
        g_update_ready.store(true, std::memory_order_release);
        fprintf(stderr, "[updater] installed %s (%zu bytes) -> %s\n", tag.c_str(), downloaded, nro_path.c_str());
        SetBanner("Update " + tag + " installed! Restart to apply.", 15);
    }

    sslExit();
    if (own_socket) socketExit();
}

}  // namespace

static void* UpdaterThreadEntry(void* arg) {
    bool manual = (arg != nullptr);
    if (!manual) {
        /* Delay background check so early boot/Deko3D init runs completely undisturbed. */
        svcSleepThread(3000000000ULL);
    }
    RunUpdateCheck(manual);
    return nullptr;
}

static void LaunchUpdaterThread(bool manual) {
    pthread_attr_t attr;
    pthread_t th;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 256u * 1024u);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &attr, UpdaterThreadEntry, manual ? (void*)1 : nullptr) != 0) {
        fprintf(stderr, "[updater] pthread_create failed\n");
    }
    pthread_attr_destroy(&attr);
}

extern "C" void defjam_updater_start_async(void) {
    LaunchUpdaterThread(false);
}

extern "C" void defjam_updater_check_manual(void) {
    LaunchUpdaterThread(true);
}

extern "C" int defjam_updater_get_banner(char *buf, size_t cap) {
    if (!buf || cap == 0) return 0;
    std::lock_guard<std::mutex> lock(g_banner_m);
    if (g_banner.empty()) {
        buf[0] = '\0';
        return 0;
    }
    if (std::chrono::steady_clock::now() > g_banner_until) {
        g_banner.clear();
        buf[0] = '\0';
        return 0;
    }
    snprintf(buf, cap, "%s", g_banner.c_str());
    return 1;
}

extern "C" int defjam_updater_is_ready(void) {
    return g_update_ready.load(std::memory_order_acquire) ? 1 : 0;
}

extern "C" void defjam_updater_get_installed_tag(char *buf, size_t cap) {
    if (!buf || cap == 0) return;
    std::lock_guard<std::mutex> lock(g_banner_m);
    snprintf(buf, cap, "%s", g_installed_tag.c_str());
}
#else
extern "C" void defjam_updater_start_async(void) {}
extern "C" void defjam_updater_check_manual(void) {}
extern "C" int  defjam_updater_get_banner(char *buf, size_t cap) {
    if (buf && cap) buf[0] = '\0';
    return 0;
}
extern "C" int  defjam_updater_is_ready(void) { return 0; }
extern "C" void defjam_updater_get_installed_tag(char *buf, size_t cap) {
    if (buf && cap) buf[0] = '\0';
}
#endif
