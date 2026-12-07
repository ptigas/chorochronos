// Phone head-tracker server: not yet implemented on this platform (macOS uses PhoneServer.mm).
// Head tracking still works over OSC (/ypr on UDP 9000).
#include "PhoneServer.h"

struct PhoneServer::Impl {};
PhoneServer::PhoneServer() : impl (std::make_unique<Impl>()) {}
PhoneServer::~PhoneServer() = default;
bool PhoneServer::start (int, Callbacks, juce::String& error)
{
    error = "phone tracker page is macOS-only for now (OSC /ypr on UDP 9000 works)";
    return false;
}
void PhoneServer::stop() {}
bool PhoneServer::isRunning() const { return false; }
int PhoneServer::port() const { return 0; }
juce::String PhoneServer::url() const { return {}; }
juce::String PhoneServer::lanAddress() { return "127.0.0.1"; }
