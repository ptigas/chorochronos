// Portable phone head-tracker server (Windows, Linux; optionally macOS): HTTPS via Mbed TLS.
// Same API and routes as PhoneServer.mm. A self-signed ECDSA P-256 certificate is generated on first
// use with Mbed TLS itself and kept in the user's application-data folder.
#include "PhoneServer.h"

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace
{
juce::File tlsDir()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Chorochronos").getChildFile ("tls");
}

juce::String mbedErr (int code)
{
    char buf[160] {};
    mbedtls_strerror (code, buf, sizeof (buf));
    return juce::String (buf) + " (" + juce::String (code) + ")";
}

std::string response (int code, const char* status, const char* type, const std::string& body)
{
    return "HTTP/1.1 " + std::to_string (code) + " " + status + "\r\nContent-Type: " + type
         + "\r\nContent-Length: " + std::to_string (body.size())
         + "\r\nCache-Control: no-store\r\nConnection: keep-alive\r\n\r\n" + body;
}
} // namespace

struct PhoneServer::Impl
{
    Callbacks cb;
    std::mutex cbMutex;
    std::atomic<bool> running { false };
    std::atomic<int> workers { 0 };
    int port = 0;
    bool cryptoReady = false;

    mbedtls_net_context listenFd;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt cert;
    mbedtls_pk_context key;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
    std::thread acceptThread;

    Impl()
    {
        mbedtls_net_init (&listenFd);
        mbedtls_ssl_config_init (&conf);
        mbedtls_x509_crt_init (&cert);
        mbedtls_pk_init (&key);
        mbedtls_entropy_init (&entropy);
        mbedtls_ctr_drbg_init (&drbg);
    }

    ~Impl()
    {
        mbedtls_net_free (&listenFd);
        mbedtls_ssl_config_free (&conf);
        mbedtls_x509_crt_free (&cert);
        mbedtls_pk_free (&key);
        mbedtls_ctr_drbg_free (&drbg);
        mbedtls_entropy_free (&entropy);
    }

    bool setupCrypto (juce::String& err)
    {
        if (cryptoReady) return true;
        if (psa_crypto_init() != PSA_SUCCESS) { err = "psa_crypto_init failed"; return false; }
        const char* pers = "ars-phone-server";
        if (int r = mbedtls_ctr_drbg_seed (&drbg, mbedtls_entropy_func, &entropy, (const unsigned char*) pers, std::strlen (pers)))
        { err = "rng: " + mbedErr (r); return false; }

        auto dir = tlsDir();
        dir.createDirectory();
        auto keyFile = dir.getChildFile ("key.pem"), certFile = dir.getChildFile ("cert.pem");
        if (! keyFile.existsAsFile() || ! certFile.existsAsFile())
            if (! generate (keyFile, certFile, err)) return false;

        const auto keyPem = keyFile.loadFileAsString().toStdString(), certPem = certFile.loadFileAsString().toStdString();
        if (int r = mbedtls_x509_crt_parse (&cert, (const unsigned char*) certPem.c_str(), certPem.size() + 1)) { err = "cert: " + mbedErr (r); return false; }
        if (int r = mbedtls_pk_parse_key (&key, (const unsigned char*) keyPem.c_str(), keyPem.size() + 1, nullptr, 0, mbedtls_ctr_drbg_random, &drbg))
        { err = "key: " + mbedErr (r); return false; }

        if (int r = mbedtls_ssl_config_defaults (&conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT))
        { err = "tls config: " + mbedErr (r); return false; }
        mbedtls_ssl_conf_rng (&conf, mbedtls_ctr_drbg_random, &drbg);
        mbedtls_ssl_conf_read_timeout (&conf, 500);
        if (int r = mbedtls_ssl_conf_own_cert (&conf, &cert, &key)) { err = "own cert: " + mbedErr (r); return false; }
        cryptoReady = true;
        return true;
    }

    bool generate (const juce::File& keyFile, const juce::File& certFile, juce::String& err)
    {
        mbedtls_pk_context k;
        mbedtls_pk_init (&k);
        mbedtls_x509write_cert crt;
        mbedtls_x509write_crt_init (&crt);
        bool ok = false;
        do
        {
            int r = mbedtls_pk_setup (&k, mbedtls_pk_info_from_type (MBEDTLS_PK_ECKEY));
            if (r == 0) r = mbedtls_ecp_gen_key (MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec (k), mbedtls_ctr_drbg_random, &drbg);
            if (r) { err = "keygen: " + mbedErr (r); break; }
            mbedtls_x509write_crt_set_version (&crt, MBEDTLS_X509_CRT_VERSION_3);
            mbedtls_x509write_crt_set_md_alg (&crt, MBEDTLS_MD_SHA256);
            mbedtls_x509write_crt_set_subject_key (&crt, &k);
            mbedtls_x509write_crt_set_issuer_key (&crt, &k);
            mbedtls_x509write_crt_set_subject_name (&crt, "CN=Chorochronos head tracker");
            mbedtls_x509write_crt_set_issuer_name (&crt, "CN=Chorochronos head tracker");
            unsigned char serial[8];
            mbedtls_ctr_drbg_random (&drbg, serial, sizeof (serial));
            serial[0] &= 0x7f;
            mbedtls_x509write_crt_set_serial_raw (&crt, serial, sizeof (serial));
            mbedtls_x509write_crt_set_validity (&crt, "20250101000000", "20350101000000");
            mbedtls_x509write_crt_set_basic_constraints (&crt, 0, -1);
            std::vector<unsigned char> buf (8192, 0);
            if ((r = mbedtls_x509write_crt_pem (&crt, buf.data(), buf.size(), mbedtls_ctr_drbg_random, &drbg))) { err = "cert write: " + mbedErr (r); break; }
            certFile.replaceWithText (juce::String ((const char*) buf.data()));
            std::fill (buf.begin(), buf.end(), 0);
            if ((r = mbedtls_pk_write_key_pem (&k, buf.data(), buf.size()))) { err = "key write: " + mbedErr (r); break; }
            keyFile.replaceWithText (juce::String ((const char*) buf.data()));
            ok = true;
        } while (false);
        mbedtls_x509write_crt_free (&crt);
        mbedtls_pk_free (&k);
        return ok;
    }

    std::string route (const std::string& method, const std::string& path, const std::string& body)
    {
        Callbacks c;
        {
            std::lock_guard<std::mutex> lk (cbMutex);
            c = cb;
        }
        float a = 0, b = 0, d = 0;
        if (method == "POST" && path.rfind ("/ypr", 0) == 0)
        {
            if (std::sscanf (body.c_str(), "%f %f %f", &a, &b, &d) == 3 && c.onYpr) c.onYpr (a, b, d);
            return response (200, "OK", "text/plain", "ok");
        }
        if (method == "POST" && path.rfind ("/move", 0) == 0)
        {
            if (std::sscanf (body.c_str(), "%f %f %f", &a, &b, &d) == 3 && c.onMove) c.onMove (a, b, d);
            return response (200, "OK", "text/plain", "ok");
        }
        if (method == "GET" && path.rfind ("/state", 0) == 0)
            return response (200, "OK", "application/json", c.state ? c.state().toStdString() : "{}");
        if (method == "GET" && (path == "/" || path.rfind ("/?", 0) == 0 || path == "/index.html"))
            return response (200, "OK", "text/html; charset=utf-8", c.page ? c.page().toStdString() : "");
        return response (404, "Not Found", "text/plain", "not found");
    }

    // parse as many complete requests as the buffer holds; returns the responses to send
    std::string handle (std::string& buf)
    {
        std::string out;
        for (;;)
        {
            const auto hdrEnd = buf.find ("\r\n\r\n");
            if (hdrEnd == std::string::npos) break;
            const std::string head = buf.substr (0, hdrEnd);
            size_t clen = 0;
            {
                std::string lower = head;
                for (auto& ch : lower) ch = (char) std::tolower ((unsigned char) ch);
                const auto p = lower.find ("content-length:");
                if (p != std::string::npos) clen = (size_t) std::strtoul (lower.c_str() + p + 15, nullptr, 10);
            }
            if (buf.size() < hdrEnd + 4 + clen) break;
            const std::string body = buf.substr (hdrEnd + 4, clen);
            buf.erase (0, hdrEnd + 4 + clen);
            const auto sp1 = head.find (' '), sp2 = head.find (' ', sp1 + 1);
            if (sp1 == std::string::npos || sp2 == std::string::npos) break;
            out += route (head.substr (0, sp1), head.substr (sp1 + 1, sp2 - sp1 - 1), body);
        }
        return out;
    }

    void serve (mbedtls_net_context client)
    {
        mbedtls_ssl_context ssl;
        mbedtls_ssl_init (&ssl);
        if (mbedtls_ssl_setup (&ssl, &conf) == 0)
        {
            mbedtls_ssl_set_bio (&ssl, &client, mbedtls_net_send, mbedtls_net_recv, mbedtls_net_recv_timeout);
            int r;
            int tries = 0;
            while ((r = mbedtls_ssl_handshake (&ssl)) != 0)
            {
                if ((r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE || r == MBEDTLS_ERR_SSL_TIMEOUT) && running.load() && ++tries < 20)
                    continue;
                break;
            }
            if (r == 0)
            {
                std::string buf;
                unsigned char rx[8192];
                int idle = 0;
                while (running.load())
                {
                    r = mbedtls_ssl_read (&ssl, rx, sizeof (rx));
                    if (r == MBEDTLS_ERR_SSL_TIMEOUT || r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE
                        || r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET)
                    {
                        if (++idle > 120) break;   // ~60 s without traffic
                        continue;
                    }
                    if (r <= 0) break;
                    idle = 0;
                    buf.append ((const char*) rx, (size_t) r);
                    if (buf.size() > (1u << 20)) break;
                    const std::string out = handle (buf);
                    size_t sent = 0;
                    while (sent < out.size())
                    {
                        const int w = mbedtls_ssl_write (&ssl, (const unsigned char*) out.data() + sent, out.size() - sent);
                        if (w == MBEDTLS_ERR_SSL_WANT_READ || w == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
                        if (w <= 0) { sent = out.size() + 1; break; }
                        sent += (size_t) w;
                    }
                    if (sent > out.size()) break;
                }
                mbedtls_ssl_close_notify (&ssl);
            }
        }
        mbedtls_ssl_free (&ssl);
        mbedtls_net_free (&client);
        workers.fetch_sub (1);
    }

    void acceptLoop()
    {
        while (running.load())
        {
            // poll with a timeout instead of blocking in accept(), so stop() never hangs
            if (mbedtls_net_poll (&listenFd, MBEDTLS_NET_POLL_READ, 250) <= 0) continue;
            mbedtls_net_context client;
            mbedtls_net_init (&client);
            const int r = mbedtls_net_accept (&listenFd, &client, nullptr, 0, nullptr);
            if (r != 0) { mbedtls_net_free (&client); if (! running.load()) break; std::this_thread::sleep_for (std::chrono::milliseconds (20)); continue; }
            if (workers.load() >= 16) { mbedtls_net_free (&client); continue; }
            workers.fetch_add (1);
            std::thread ([this, client] { serve (client); }).detach();
        }
    }
};

PhoneServer::PhoneServer() : impl (std::make_unique<Impl>()) {}

PhoneServer::~PhoneServer()
{
    stop();
    // wait for connection threads (they time out within ~0.5 s once running == false)
    for (int i = 0; i < 300 && impl->workers.load() > 0; ++i) std::this_thread::sleep_for (std::chrono::milliseconds (10));
    if (impl->workers.load() > 0) (void) impl.release();   // never free state under a live thread
}

bool PhoneServer::start (int port, Callbacks cb, juce::String& error)
{
    stop();
    if (! impl->setupCrypto (error)) return false;
    {
        std::lock_guard<std::mutex> lk (impl->cbMutex);
        impl->cb = std::move (cb);
    }
    mbedtls_net_free (&impl->listenFd);
    mbedtls_net_init (&impl->listenFd);
    if (int r = mbedtls_net_bind (&impl->listenFd, nullptr, std::to_string (port).c_str(), MBEDTLS_NET_PROTO_TCP))
    {
        error = "port " + juce::String (port) + ": " + mbedErr (r);
        return false;
    }
    impl->port = port;
    impl->running.store (true);
    impl->acceptThread = std::thread ([im = impl.get()] { im->acceptLoop(); });
    return true;
}

void PhoneServer::stop()
{
    if (! impl->running.exchange (false)) return;
    if (impl->acceptThread.joinable()) impl->acceptThread.join();   // exits within one poll period
    mbedtls_net_free (&impl->listenFd);
    mbedtls_net_init (&impl->listenFd);
}

bool PhoneServer::isRunning() const { return impl->running.load(); }
int PhoneServer::port() const { return impl->port; }
juce::String PhoneServer::url() const { return "https://" + lanAddress() + ":" + juce::String (impl->port) + "/"; }

juce::String PhoneServer::lanAddress()
{
    juce::String fallback = "127.0.0.1";
    for (auto& a : juce::IPAddress::getAllAddresses (false))
    {
        const auto s = a.toString();
        if (s.startsWith ("127.") || s.startsWith ("169.254.")) continue;
        if (s.startsWith ("192.168.") || s.startsWith ("10.") || s.startsWith ("172.")) return s;   // private LAN
        fallback = s;
    }
    return fallback;
}
