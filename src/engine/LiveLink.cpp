#include "engine/LiveLink.h"

namespace mixx::livelink
{
void Connection::push (Event e)
{
    const std::lock_guard<std::mutex> g (lock);
    incoming.push_back (std::move (e));
}

bool Connection::next (std::pair<bool, std::vector<std::uint8_t>>& out, int waitMs)
{
    std::unique_lock<std::mutex> g (lock);
    if (outgoing.empty() && waitMs > 0)
        wake.wait_for (g, std::chrono::milliseconds (waitMs), [this] { return ! outgoing.empty() || stopping.load(); });
    if (outgoing.empty())
        return false;
    out = std::move (outgoing.front());
    outgoing.pop_front();
    outgoingBytes -= out.second.size();
    return true;
}

void Connection::send (std::vector<std::uint8_t> message)
{
    {
        const std::lock_guard<std::mutex> g (lock);
        outgoingBytes += message.size();
        outgoing.push_back ({ true, std::move (message) });
    }
    wake.notify_all();
}

void Connection::sendText (const std::string& text)
{
    {
        const std::lock_guard<std::mutex> g (lock);
        outgoingBytes += text.size();
        outgoing.push_back ({ false, std::vector<std::uint8_t> (text.begin(), text.end()) });
    }
    wake.notify_all();
}

std::size_t Connection::queuedBytes() const
{
    const std::lock_guard<std::mutex> g (lock);
    return outgoingBytes;
}

std::vector<Event> Connection::events()
{
    const std::lock_guard<std::mutex> g (lock);
    std::vector<Event> out;
    out.swap (incoming);
    return out;
}

void Connection::open (const std::string& url, const std::string& token, const std::string& userAgent)
{
    close();
    {
        const std::lock_guard<std::mutex> g (lock);
        incoming.clear();
    }
    stopping = false;
    state = 1;
    run (url, token, userAgent);
}

struct Connection::Impl
{
};

Connection::Connection() : impl (std::make_unique<Impl>()) {}

bool Connection::available (std::string* why)
{
    if (why != nullptr)
        *why = "network access is disabled (offline build)";
    return false;
}

void Connection::run (std::string, std::string, std::string)
{
    state = 3;
    Event e;
    e.type = Event::Type::closed;
    e.code = 0;
    e.text = "network access is disabled (offline build)";
    push (std::move (e));
}

void Connection::close()
{
    if (reader.joinable())
    {
        stopping = true;
        wake.notify_all();
        reader.join();
    }
    state = 0;
}

Connection::~Connection()
{
    close();
}

bool httpAvailable() { return false; }

HttpAnswer http (const std::string&, const std::string&, const std::vector<std::string>&, const std::string&, const std::string&, int)
{
    return {};
}
} // namespace mixx::livelink
