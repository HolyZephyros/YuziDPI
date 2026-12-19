#pragma once

#include <gio/gio.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include <fstream>
#include <mutex>

// Lightweight native Linux HTTPS client using GLib/GIO (GSocketClient + system TLS)
// with automatic runtime fallback to libcurl.so.4 via dlopen (zero extra link deps).
namespace YuziHttps {

struct ParsedUrl {
    std::string scheme;
    std::string host;
    uint16_t port{443};
    std::string path{"/"};
    bool valid{false};
};

static inline ParsedUrl ParseUrl(const std::string& url) {
    ParsedUrl out;
    size_t schemeEnd = url.find("://");
    if (schemeEnd == std::string::npos) return out;
    out.scheme = url.substr(0, schemeEnd);
    out.port = (out.scheme == "http") ? 80 : 443;

    size_t hostStart = schemeEnd + 3;
    size_t pathStart = url.find('/', hostStart);
    std::string hostPort = (pathStart == std::string::npos)
        ? url.substr(hostStart)
        : url.substr(hostStart, pathStart - hostStart);
    out.path = (pathStart == std::string::npos) ? "/" : url.substr(pathStart);

    size_t colon = hostPort.rfind(':');
    if (colon != std::string::npos && hostPort.find(']') == std::string::npos) {
        out.host = hostPort.substr(0, colon);
        int p = atoi(hostPort.substr(colon + 1).c_str());
        if (p > 0 && p <= 65535) out.port = (uint16_t)p;
    } else {
        out.host = hostPort;
    }
    out.valid = !out.host.empty();
    return out;
}

static inline bool DecodeChunkedBody(const std::string& raw, std::string& out) {
    out.clear();
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t lineEnd = raw.find("\r\n", pos);
        if (lineEnd == std::string::npos) break;
        std::string hexLen = raw.substr(pos, lineEnd - pos);
        size_t semi = hexLen.find(';');
        if (semi != std::string::npos) hexLen.resize(semi);
        unsigned long chunkLen = strtoul(hexLen.c_str(), nullptr, 16);
        pos = lineEnd + 2;
        if (chunkLen == 0) return true;
        if (pos + chunkLen > raw.size()) {
            out.append(raw.data() + pos, raw.size() - pos);
            return true;
        }
        out.append(raw.data() + pos, chunkLen);
        pos += chunkLen;
        if (pos + 2 <= raw.size() && raw[pos] == '\r' && raw[pos + 1] == '\n') {
            pos += 2;
        }
    }
    return !out.empty();
}

static inline bool HttpsGetToMemoryGio(const std::string& url,
                                       const std::string& extraHeaders,
                                       int timeoutSec,
                                       size_t maxBytes,
                                       std::string& outBody,
                                       int maxRedirects = 5) {
    outBody.clear();
    std::string curUrl = url;

    for (int redir = 0; redir <= maxRedirects; ++redir) {
        ParsedUrl pu = ParseUrl(curUrl);
        if (!pu.valid) return false;

        GSocketClient* client = g_socket_client_new();
        if (!client) return false;
        g_socket_client_set_timeout(client, (guint)(timeoutSec > 0 ? timeoutSec : 5));
        g_socket_client_set_enable_proxy(client, FALSE);
        if (pu.scheme == "https") {
            g_socket_client_set_tls(client, TRUE);
        }

        GError* err = nullptr;
        GSocketConnection* conn = g_socket_client_connect_to_host(client, pu.host.c_str(), pu.port, nullptr, &err);
        g_object_unref(client);
        if (!conn) {
            if (err) g_error_free(err);
            return false;
        }

        std::string req = "GET " + pu.path + " HTTP/1.1\r\n"
                          "Host: " + pu.host + "\r\n"
                          "User-Agent: YuziDPI/1.1\r\n"
                          "Connection: close\r\n" +
                          extraHeaders + "\r\n";

        GOutputStream* os = g_io_stream_get_output_stream(G_IO_STREAM(conn));
        GInputStream* is = g_io_stream_get_input_stream(G_IO_STREAM(conn));

        gsize written = 0;
        bool ok = g_output_stream_write_all(os, req.data(), req.size(), &written, nullptr, &err) != FALSE;
        if (!ok) {
            if (err) g_error_free(err);
            g_io_stream_close(G_IO_STREAM(conn), nullptr, nullptr);
            g_object_unref(conn);
            return false;
        }

        std::string raw;
        raw.reserve(4096);
        char buf[8192];
        while (raw.size() < maxBytes + 8192) {
            gssize r = g_input_stream_read(is, buf, sizeof(buf), nullptr, &err);
            if (r <= 0) {
                if (err) { g_error_free(err); err = nullptr; }
                break;
            }
            raw.append(buf, (size_t)r);
        }

        g_io_stream_close(G_IO_STREAM(conn), nullptr, nullptr);
        g_object_unref(conn);

        size_t hdrEnd = raw.find("\r\n\r\n");
        if (hdrEnd == std::string::npos) return false;

        std::string headers = raw.substr(0, hdrEnd);
        std::string body = raw.substr(hdrEnd + 4);

        int statusCode = 0;
        size_t sp1 = headers.find(' ');
        if (sp1 != std::string::npos) {
            statusCode = atoi(headers.c_str() + sp1 + 1);
        }

        if (statusCode == 301 || statusCode == 302 || statusCode == 303 || statusCode == 307 || statusCode == 308) {
            size_t locPos = headers.find("\r\nLocation:");
            if (locPos == std::string::npos) locPos = headers.find("\r\nlocation:");
            if (locPos == std::string::npos) return false;
            size_t valStart = locPos + 11;
            while (valStart < headers.size() && (headers[valStart] == ' ' || headers[valStart] == '\t')) ++valStart;
            size_t valEnd = headers.find("\r\n", valStart);
            std::string nextUrl = (valEnd == std::string::npos)
                ? headers.substr(valStart)
                : headers.substr(valStart, valEnd - valStart);
            if (nextUrl.empty()) return false;
            if (nextUrl[0] == '/') {
                curUrl = pu.scheme + "://" + pu.host + nextUrl;
            } else {
                curUrl = nextUrl;
            }
            continue;
        }

        if (statusCode != 200) return false;

        std::string lowerHdrs = headers;
        for (char& c : lowerHdrs) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (lowerHdrs.find("transfer-encoding: chunked") != std::string::npos) {
            DecodeChunkedBody(body, outBody);
        } else {
            outBody.swap(body);
        }
        return !outBody.empty();
    }
    return false;
}

static inline bool HttpsGetToFileGio(const std::string& url,
                                     const std::string& destPath,
                                     int timeoutSec,
                                     size_t minBytes,
                                     size_t maxBytes) {
    std::string data;
    if (!HttpsGetToMemoryGio(url, "Accept: */*\r\n", timeoutSec, maxBytes, data, 6)) {
        return false;
    }
    if (data.size() < minBytes || data.size() > maxBytes) {
        return false;
    }
    std::ofstream ofs(destPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write(data.data(), (std::streamsize)data.size());
    ofs.close();
    return ofs.good();
}

// Runtime dlopen fallback for minimal distros lacking glib-networking TLS backend
static inline size_t CurlWriteStringCb(void* ptr, size_t size, size_t nmemb, void* userdata) {
    size_t total = size * nmemb;
    std::string* s = (std::string*)userdata;
    if (s && s->size() + total <= 64 * 1024 * 1024) {
        s->append((const char*)ptr, total);
        return total;
    }
    return 0;
}

static inline bool HttpsGetToMemoryCurl(const std::string& url,
                                        const char* acceptHeader,
                                        int timeoutSec,
                                        std::string& outBody) {
    outBody.clear();
    static std::mutex s_curlMtx;
    static void* s_curlLib = nullptr;
    static bool s_triedLoad = false;
    {
        std::lock_guard<std::mutex> lk(s_curlMtx);
        if (!s_triedLoad) {
            s_triedLoad = true;
            const char* names[] = { "libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so" };
            for (const char* n : names) {
                s_curlLib = dlopen(n, RTLD_LAZY);
                if (s_curlLib) break;
            }
        }
    }
    if (!s_curlLib) return false;

    typedef void* (*PFN_easy_init)();
    typedef int (*PFN_easy_setopt)(void*, int, ...);
    typedef int (*PFN_easy_perform)(void*);
    typedef int (*PFN_easy_getinfo)(void*, int, ...);
    typedef void (*PFN_easy_cleanup)(void*);
    typedef void* (*PFN_slist_append)(void*, const char*);
    typedef void (*PFN_slist_free_all)(void*);

    auto pInit    = (PFN_easy_init)dlsym(s_curlLib, "curl_easy_init");
    auto pSetopt  = (PFN_easy_setopt)dlsym(s_curlLib, "curl_easy_setopt");
    auto pPerform = (PFN_easy_perform)dlsym(s_curlLib, "curl_easy_perform");
    auto pGetinfo = (PFN_easy_getinfo)dlsym(s_curlLib, "curl_easy_getinfo");
    auto pCleanup = (PFN_easy_cleanup)dlsym(s_curlLib, "curl_easy_cleanup");
    auto pAppend  = (PFN_slist_append)dlsym(s_curlLib, "curl_slist_append");
    auto pFreeLst = (PFN_slist_free_all)dlsym(s_curlLib, "curl_slist_free_all");
    if (!pInit || !pSetopt || !pPerform || !pGetinfo || !pCleanup) return false;

    void* curl = pInit();
    if (!curl) return false;

    void* hdrs = nullptr;
    if (pAppend && acceptHeader && acceptHeader[0]) {
        hdrs = pAppend(hdrs, acceptHeader);
    }

    // Standard libcurl CURLOPT constants (ABI-stable across all libcurl 7/8 releases)
    constexpr int OPT_URL            = 10002;
    constexpr int OPT_WRITEDATA      = 10001;
    constexpr int OPT_USERAGENT      = 10018;
    constexpr int OPT_HTTPHEADER     = 10023;
    constexpr int OPT_NOPROXY        = 10177;
    constexpr int OPT_WRITEFUNCTION  = 20011;
    constexpr int OPT_TIMEOUT        = 13;
    constexpr int OPT_CONNECTTIMEOUT = 78;
    constexpr int OPT_FOLLOWLOCATION = 52;
    constexpr int OPT_NOSIGNAL       = 99;
    constexpr int INFO_RESPONSE_CODE = 0x200002;

    pSetopt(curl, OPT_URL, url.c_str());
    pSetopt(curl, OPT_USERAGENT, "YuziDPI/1.1");
    pSetopt(curl, OPT_NOPROXY, "*");
    pSetopt(curl, OPT_FOLLOWLOCATION, 1L);
    pSetopt(curl, OPT_NOSIGNAL, 1L);
    pSetopt(curl, OPT_CONNECTTIMEOUT, (long)(timeoutSec > 0 ? timeoutSec : 3));
    pSetopt(curl, OPT_TIMEOUT, (long)(timeoutSec > 0 ? timeoutSec + 2 : 6));
    pSetopt(curl, OPT_WRITEFUNCTION, &CurlWriteStringCb);
    pSetopt(curl, OPT_WRITEDATA, &outBody);
    if (hdrs) pSetopt(curl, OPT_HTTPHEADER, hdrs);

    int res = pPerform(curl);
    long code = 0;
    if (res == 0) {
        pGetinfo(curl, INFO_RESPONSE_CODE, &code);
    }

    if (hdrs && pFreeLst) pFreeLst(hdrs);
    pCleanup(curl);
    return (res == 0 && code == 200 && !outBody.empty());
}

static inline bool GetJson(const std::string& url, const std::string& acceptHdr, int timeoutSec, std::string& outBody) {
    std::string extra = acceptHdr.empty() ? "" : ("Accept: " + acceptHdr + "\r\n");
    if (HttpsGetToMemoryGio(url, extra, timeoutSec, 256 * 1024, outBody)) {
        return true;
    }
    std::string curlHdr = acceptHdr.empty() ? "" : ("Accept: " + acceptHdr);
    return HttpsGetToMemoryCurl(url, curlHdr.c_str(), timeoutSec, outBody);
}

static inline bool DownloadBinary(const std::string& url, const std::string& destPath, int timeoutSec, size_t minBytes, size_t maxBytes) {
    if (HttpsGetToFileGio(url, destPath, timeoutSec, minBytes, maxBytes)) {
        return true;
    }
    std::string data;
    if (!HttpsGetToMemoryCurl(url, "Accept: */*", timeoutSec, data)) {
        return false;
    }
    if (data.size() < minBytes || data.size() > maxBytes) return false;
    std::ofstream ofs(destPath, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write(data.data(), (std::streamsize)data.size());
    ofs.close();
    return ofs.good();
}

} // namespace YuziHttps
