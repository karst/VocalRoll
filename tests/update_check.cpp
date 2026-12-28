// Checks and installs an update; see VR_UPDATE_URL and VR_VERSIONS in the plugin code (Linux only).
#include "../plugin/Update.hpp"
#include <cassert>
#include <iostream>
using namespace vr;
int main(int c, char** v) {
    assert(sha256("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" && sha256(std::string(119,'x')).size()==64);
    assert(versionNumber("0.7.0") < versionNumber("0.10.0") && !versionNumber("0.7") && !versionNumber("..") && !versionNumber("0.7.1.new") && !versionNumber("1.2.3x"));
    Updater& u = Updater::get(); u.check(false);
    auto wait = [&]() { for (;;) { sleepMs(30); auto s = u.info().state; if (s != Updater::Checking && s != Updater::Downloading) return s; } };
    auto s = wait(); std::cout << "check -> " << s << " " << u.info().version << " " << u.info().message << "\n";
    if (s == Updater::Available) { u.install(); s = wait(); std::cout << "install -> " << s << " " << u.info().message << " restart needed: " << u.info().needsRestart << "\n"; }
}
