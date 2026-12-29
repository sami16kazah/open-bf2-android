// A stand-in for the engine's window helper: the device only asks it for the desktop's mode and the focus.
#include "Platform/Host/ClientHost.h"
namespace dice { namespace hfe { namespace host {
alignas(64) static unsigned char none[1 << 16];
ClientHost& ClientHost::instance() { return *reinterpret_cast<ClientHost*>(none); }
bool ClientHost::isAppActive() const { return true; }
unsigned int ClientHost::deactivationCount() const { return 0; }
std::vector<HostDisplayModeInfo> ClientHost::displayModes() const { return {{1280, 720, 60, 32}}; }
HostDisplayModeInfo ClientHost::desktopMode() const { return {1280, 720, 60, 32}; }
}}}
