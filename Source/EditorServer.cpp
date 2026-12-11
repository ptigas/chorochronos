#include "EditorServer.h"
#include "BinaryData.h"

namespace
{
// the embedded editor files, by their original file name
const char* findResource (const juce::String& fileName, int& size)
{
    for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
        if (fileName == BinaryData::getNamedResourceOriginalFilename (BinaryData::namedResourceList[i]))
            return BinaryData::getNamedResource (BinaryData::namedResourceList[i], size);
    size = 0;
    return nullptr;
}

const char* kEditorFiles[] = { "index.html", "editor.js", "three.module.js", "three.core.js",
                               "OrbitControls.js", "TransformControls.js", "CSS2DRenderer.js" };
} // namespace

bool EditorServer::start (Callbacks c)
{
    if (isRunning()) return true;
    cb = std::move (c);
    for (int p = 8490; p < 8500; ++p)
    {
        auto s = std::make_unique<juce::StreamingSocket>();
        if (s->createListener (p, "127.0.0.1"))
        {
            listener = std::move (s);
            port = p;
            startThread();
            return true;
        }
    }
    return false;
}

void EditorServer::stop()
{
    signalThreadShouldExit();
    if (listener != nullptr) listener->close();   // wakes waitForNextConnection
    stopThread (3000);
    listener.reset();
    port = 0;
}

void EditorServer::run()
{
    while (! threadShouldExit())
    {
        std::unique_ptr<juce::StreamingSocket> c (listener != nullptr ? listener->waitForNextConnection() : nullptr);
        if (c == nullptr) { if (threadShouldExit()) break; juce::Thread::sleep (20); continue; }
        serve (*c);
    }
}

void EditorServer::serve (juce::StreamingSocket& s)
{
    // read the request head, then the body (Content-Length)
    juce::MemoryBlock in;
    char buf[8192];
    int headEnd = -1;
    const auto deadline = juce::Time::getMillisecondCounter() + 5000;
    while (headEnd < 0 && juce::Time::getMillisecondCounter() < deadline && in.getSize() < 64 * 1024)
    {
        if (s.waitUntilReady (true, 500) != 1) continue;
        const int n = s.read (buf, sizeof (buf), false);
        if (n <= 0) return;
        in.append (buf, (size_t) n);
        const juce::String sofar (static_cast<const char*> (in.getData()), juce::jmin<size_t> (in.getSize(), 64 * 1024));
        headEnd = sofar.indexOf ("\r\n\r\n");
    }
    if (headEnd < 0) return;
    const juce::String head (static_cast<const char*> (in.getData()), (size_t) headEnd);
    auto lines = juce::StringArray::fromLines (head);
    const auto request = juce::StringArray::fromTokens (lines[0], " ", "");
    if (request.size() < 2) return;
    juce::StringPairArray headers;
    for (int i = 1; i < lines.size(); ++i)
        if (lines[i].contains (":"))
            headers.set (lines[i].upToFirstOccurrenceOf (":", false, false).trim().toLowerCase(), lines[i].fromFirstOccurrenceOf (":", false, false).trim());
    const int length = headers["content-length"].getIntValue();
    if (length < 0 || length > 4 * 1024 * 1024) return;
    const size_t bodyStart = (size_t) headEnd + 4;
    while (in.getSize() < bodyStart + (size_t) length && juce::Time::getMillisecondCounter() < deadline)
    {
        if (s.waitUntilReady (true, 500) != 1) continue;
        const int n = s.read (buf, sizeof (buf), false);
        if (n <= 0) break;
        in.append (buf, (size_t) n);
    }
    const juce::String body = in.getSize() >= bodyStart + (size_t) length
        ? juce::String::fromUTF8 (static_cast<const char*> (in.getData()) + bodyStart, length) : juce::String();

    const auto r = handle (request[0], request[1], headers, body);
    const char* reason = r.status == 200 ? "OK" : r.status == 302 ? "Found" : r.status == 400 ? "Bad Request" : r.status == 403 ? "Forbidden" : "Not Found";
    juce::String h;
    h << "HTTP/1.1 " << r.status << " " << reason << "\r\n"
      << "Content-Type: " << r.type << "\r\n"
      << "Content-Length: " << (int) r.body.getSize() << "\r\n"
      << "Cache-Control: no-store\r\n"
      << (r.status == 302 ? "Location: /editor/\r\n" : "")
      << "Connection: close\r\n\r\n";
    s.write (h.toRawUTF8(), (int) h.getNumBytesAsUTF8());
    // the socket may be non-blocking: when its buffer is full, wait until it drains
    size_t off = 0;
    int stalls = 0;
    while (off < r.body.getSize() && stalls < 50)
    {
        const int n = s.write (static_cast<const char*> (r.body.getData()) + off, (int) juce::jmin<size_t> (65536, r.body.getSize() - off));
        if (n > 0) { off += (size_t) n; stalls = 0; continue; }
        if (s.waitUntilReady (false, 200) < 0) break;
        ++stalls;
    }
}

EditorServer::Response EditorServer::handle (const juce::String& method, const juce::String& rawPath, const juce::StringPairArray& headers, const juce::String& body)
{
    Response r;
    auto text = [&r] (int status, const juce::String& type, const juce::String& t) { r.status = status; r.type = type; r.body.replaceAll (t.toRawUTF8(), t.getNumBytesAsUTF8()); };
    const auto path = rawPath.upToFirstOccurrenceOf ("?", false, false);

    if (method == "GET" && (path == "/" || path == "/editor")) { text (302, "text/plain", "/editor/"); return r; }
    if (method == "GET" && path == "/editor/state") { text (200, "application/json", "{\"room\":true}"); return r; }
    if (method == "GET" && path == "/editor/layout.json") { text (200, "application/json", cb.layoutJson ? cb.layoutJson() : "{}"); return r; }

    if (method == "POST" && path == "/editor/layout")
    {
        // only the editor page itself: JSON (a cross-site form can't send that without a CORS preflight,
        // which this server never approves), and if the browser names an origin it must be ours
        const auto origin = headers["origin"];
        const juce::String self1 = "http://127.0.0.1:" + juce::String (port), self2 = "http://localhost:" + juce::String (port);
        if (! headers["content-type"].startsWithIgnoreCase ("application/json") || (origin.isNotEmpty() && origin != self1 && origin != self2))
        {
            text (403, "text/plain", "forbidden");
            return r;
        }
        const auto err = cb.onLayout ? cb.onLayout (body) : juce::String ("no room");
        if (err.isEmpty()) text (200, "text/plain", "ok");
        else text (400, "text/plain", err);
        return r;
    }

    if (method == "GET" && path.startsWith ("/editor/"))
    {
        auto file = path.fromLastOccurrenceOf ("/", false, false);
        if (file.isEmpty()) file = "index.html";
        for (auto allowed : kEditorFiles)
            if (file == allowed)
            {
                int size = 0;
                if (auto* data = findResource (file, size))
                {
                    r.type = file.endsWith (".html") ? "text/html; charset=utf-8" : "text/javascript; charset=utf-8";
                    r.body.replaceAll (data, (size_t) size);
                    return r;
                }
            }
    }
    text (404, "text/plain", "not found");
    return r;
}
