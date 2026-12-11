#include "PhoneServer.h"
#import <Foundation/Foundation.h>
#import <Network/Network.h>
#import <Security/Security.h>
#include <ifaddrs.h>
#include <arpa/inet.h>
#include <atomic>
#include <string>

namespace
{
juce::File tlsDir()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("Application Support/Chorochronos/tls");
}

bool runTool (const juce::StringArray& args, juce::String& err)
{
    juce::ChildProcess p;
    if (! p.start (args, juce::ChildProcess::wantStdErr | juce::ChildProcess::wantStdOut)) { err = "cannot run " + args[0]; return false; }
    const auto out = p.readAllProcessOutput();
    p.waitForProcessToFinish (20000);
    if (p.getExitCode() != 0) { err = args[0] + " failed: " + out.substring (0, 300); return false; }
    return true;
}

// self-signed certificate + PKCS#12 bundle, created once with the system's openssl (LibreSSL)
bool ensureIdentityFile (juce::File& p12, juce::String& err)
{
    auto d = tlsDir();
    d.createDirectory();
    p12 = d.getChildFile ("identity.p12");
    if (p12.existsAsFile()) return true;
    auto cfg = d.getChildFile ("openssl.cnf");
    cfg.replaceWithText ("[req]\ndistinguished_name=dn\nx509_extensions=ext\nprompt=no\n[dn]\nCN=Chorochronos head tracker\n"
                         "[ext]\nsubjectAltName=IP:" + PhoneServer::lanAddress() + ",IP:127.0.0.1,DNS:localhost\n"
                         "basicConstraints=CA:FALSE\nkeyUsage=digitalSignature,keyEncipherment\nextendedKeyUsage=serverAuth\n");
    const auto key = d.getChildFile ("key.pem").getFullPathName(), crt = d.getChildFile ("cert.pem").getFullPathName();
    if (! runTool ({ "/usr/bin/openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-sha256", "-days", "3650",
                     "-keyout", key, "-out", crt, "-config", cfg.getFullPathName() }, err)) return false;
    if (! runTool ({ "/usr/bin/openssl", "pkcs12", "-export", "-inkey", key, "-in", crt, "-out", p12.getFullPathName(),
                     "-passout", "pass:ars", "-certpbe", "PBE-SHA1-3DES", "-keypbe", "PBE-SHA1-3DES", "-macalg", "sha1" }, err)) return false;
    return p12.existsAsFile();
}

sec_identity_t loadIdentity (const juce::File& p12, juce::String& err)
{
    NSData* data = [NSData dataWithContentsOfFile: [NSString stringWithUTF8String: p12.getFullPathName().toRawUTF8()]];
    if (data == nil) { err = "cannot read identity"; return nil; }
    NSMutableDictionary* opts = [NSMutableDictionary dictionaryWithObject: @"ars" forKey: (__bridge id) kSecImportExportPassphrase];
    if (@available (macOS 15.0, *)) opts[(__bridge id) kSecImportToMemoryOnly] = @YES;   // don't touch the keychain
    CFArrayRef items = nullptr;
    const OSStatus st = SecPKCS12Import ((__bridge CFDataRef) data, (__bridge CFDictionaryRef) opts, &items);
    if (st != errSecSuccess || items == nullptr || CFArrayGetCount (items) == 0) { err = "PKCS12 import failed (" + juce::String ((int) st) + ")"; return nil; }
    auto dict = (CFDictionaryRef) CFArrayGetValueAtIndex (items, 0);
    auto ident = (SecIdentityRef) CFDictionaryGetValue (dict, kSecImportItemIdentity);
    sec_identity_t sid = ident != nullptr ? sec_identity_create (ident) : nil;
    CFRelease (items);
    if (sid == nil) err = "no identity in PKCS12";
    return sid;
}

std::string response (int code, const char* status, const char* type, const std::string& body)
{
    std::string h = "HTTP/1.1 " + std::to_string (code) + " " + status + "\r\nContent-Type: " + type
                  + "\r\nContent-Length: " + std::to_string (body.size())
                  + "\r\nCache-Control: no-store\r\nConnection: keep-alive\r\n\r\n";
    return h + body;
}
} // namespace

struct PhoneServer::Impl
{
    nw_listener_t listener = nil;
    dispatch_queue_t queue = dispatch_queue_create ("ars.phoneserver", DISPATCH_QUEUE_SERIAL);
    Callbacks cb;
    std::atomic<bool> running { false };
    int port = 0;

    void send (nw_connection_t c, const std::string& s)
    {
        dispatch_data_t d = dispatch_data_create (s.data(), s.size(), queue, DISPATCH_DATA_DESTRUCTOR_DEFAULT);
        nw_connection_send (c, d, NW_CONNECTION_DEFAULT_MESSAGE_CONTEXT, false, ^(nw_error_t) {});
    }

    void handle (nw_connection_t c, std::shared_ptr<std::string> buf)
    {
        for (;;)
        {
            const auto hdrEnd = buf->find ("\r\n\r\n");
            if (hdrEnd == std::string::npos) return;
            const std::string head = buf->substr (0, hdrEnd);
            size_t clen = 0;
            {
                std::string lower = head;
                for (auto& ch : lower) ch = (char) std::tolower ((unsigned char) ch);
                const auto p = lower.find ("content-length:");
                if (p != std::string::npos) clen = (size_t) std::strtoul (lower.c_str() + p + 15, nullptr, 10);
            }
            if (buf->size() < hdrEnd + 4 + clen) return;
            const std::string body = buf->substr (hdrEnd + 4, clen);
            buf->erase (0, hdrEnd + 4 + clen);
            const auto sp1 = head.find (' '), sp2 = head.find (' ', sp1 + 1);
            const std::string method = head.substr (0, sp1), path = head.substr (sp1 + 1, sp2 - sp1 - 1);

            if (method == "POST" && path.rfind ("/ypr", 0) == 0)
            {
                float y = 0, p = 0, r = 0;
                if (std::sscanf (body.c_str(), "%f %f %f", &y, &p, &r) == 3 && cb.onYpr) cb.onYpr (y, p, r);
                send (c, response (200, "OK", "text/plain", "ok"));
            }
            else if (method == "POST" && path.rfind ("/move", 0) == 0)
            {
                float f = 0, r = 0, dt = 0;
                if (std::sscanf (body.c_str(), "%f %f %f", &f, &r, &dt) == 3 && cb.onMove) cb.onMove (f, r, dt);
                send (c, response (200, "OK", "text/plain", "ok"));
            }
            else if (method == "GET" && path.rfind ("/state", 0) == 0)
                send (c, response (200, "OK", "application/json", cb.state ? cb.state().toStdString() : "{}"));
            else if (method == "GET" && (path == "/" || path.rfind ("/?", 0) == 0 || path == "/index.html"))
                send (c, response (200, "OK", "text/html; charset=utf-8", cb.page ? cb.page().toStdString() : ""));
            else
                send (c, response (404, "Not Found", "text/plain", "not found"));
        }
    }

    void receiveLoop (nw_connection_t c, std::shared_ptr<std::string> buf)
    {
        nw_connection_receive (c, 1, 1 << 16, ^(dispatch_data_t content, nw_content_context_t, bool isComplete, nw_error_t error) {
            if (content != nil)
                dispatch_data_apply (content, ^bool (dispatch_data_t, size_t, const void* ptr, size_t size) {
                    buf->append ((const char*) ptr, size);
                    return true;
                });
            if (buf->size() > (1u << 20)) { nw_connection_cancel (c); return; }
            handle (c, buf);
            if (error != nil || isComplete) { nw_connection_cancel (c); return; }
            receiveLoop (c, buf);
        });
    }
};

PhoneServer::PhoneServer() : impl (std::make_unique<Impl>()) {}
PhoneServer::~PhoneServer()
{
    stop();
    // connections may still have blocks in flight that reference impl: clear the callbacks on the
    // server queue and deliberately keep the (tiny) Impl alive instead of freeing it under them.
    Impl* im = impl.release();
    dispatch_sync (im->queue, ^{ im->cb = {}; });
}

bool PhoneServer::start (int port, Callbacks cb, juce::String& error)
{
    stop();
    juce::File p12;
    if (! ensureIdentityFile (p12, error)) return false;
    sec_identity_t ident = loadIdentity (p12, error);
    if (ident == nil) return false;

    impl->cb = std::move (cb);
    nw_parameters_t params = nw_parameters_create_secure_tcp (^(nw_protocol_options_t tls) {
        sec_protocol_options_t sec = nw_tls_copy_sec_protocol_options (tls);
        sec_protocol_options_set_local_identity (sec, ident);
        sec_protocol_options_set_min_tls_protocol_version (sec, tls_protocol_version_TLSv12);
    }, NW_PARAMETERS_DEFAULT_CONFIGURATION);
    nw_parameters_set_reuse_local_address (params, true);
    const std::string portStr = std::to_string (port);
    nw_listener_t l = nw_listener_create_with_port (portStr.c_str(), params);
    if (l == nil) { error = "cannot create listener on port " + juce::String (port); return false; }

    Impl* im = impl.get();
    nw_listener_set_queue (l, im->queue);
    nw_listener_set_new_connection_handler (l, ^(nw_connection_t c) {
        nw_connection_set_queue (c, im->queue);
        nw_connection_start (c);
        im->receiveLoop (c, std::make_shared<std::string>());
    });
    nw_listener_set_state_changed_handler (l, ^(nw_listener_state_t s, nw_error_t) {
        if (s == nw_listener_state_failed || s == nw_listener_state_cancelled) im->running.store (false);
        if (s == nw_listener_state_ready) im->running.store (true);
    });
    impl->listener = l;
    impl->port = port;
    nw_listener_start (l);
    // wait briefly for the listener to come up (or fail, e.g. port in use)
    for (int i = 0; i < 40 && ! impl->running.load(); ++i) juce::Thread::sleep (10);
    if (! impl->running.load()) { error = "port " + juce::String (port) + " unavailable"; stop(); return false; }
    return true;
}

void PhoneServer::stop()
{
    if (impl->listener != nil) { nw_listener_cancel (impl->listener); impl->listener = nil; }
    impl->running.store (false);
}

bool PhoneServer::isRunning() const { return impl->running.load(); }
int PhoneServer::port() const { return impl->port; }
juce::String PhoneServer::url() const { return "https://" + lanAddress() + ":" + juce::String (impl->port) + "/"; }

juce::String PhoneServer::lanAddress()
{
    juce::String best = "127.0.0.1";
    ifaddrs* ifs = nullptr;
    if (getifaddrs (&ifs) != 0) return best;
    for (auto* i = ifs; i != nullptr; i = i->ifa_next)
    {
        if (i->ifa_addr == nullptr || i->ifa_addr->sa_family != AF_INET) continue;
        const juce::String name (i->ifa_name);
        if (name.startsWith ("lo") || name.startsWith ("utun") || name.startsWith ("bridge")) continue;
        char buf[INET_ADDRSTRLEN] {};
        inet_ntop (AF_INET, &((sockaddr_in*) i->ifa_addr)->sin_addr, buf, sizeof (buf));
        best = buf;
        if (name == "en0") break;   // prefer the primary interface
    }
    freeifaddrs (ifs);
    return best;
}
