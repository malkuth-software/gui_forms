// GUI.Forms application identity, from an installed SDK: the program's
// build declares it (gui_forms_application_identity in CMakeLists.txt), and
// the program reads back what its build compiled in. The declared
// definition wins over the SDK's empty one at link time; a program that
// links the empty one, or an icon that is missing where the platform keeps
// it in the program, exits 1.
#include <gui_forms/application/application_identity/application_identity.hpp>

#include <cstdio>

namespace gf = gui_forms;

int main() {
    const gf::ApplicationIdentity& identity = gf::application_identity();
    if (!identity.declared() || identity.identifier != "dev.guiforms.reference.identityprobe" ||
        identity.name != "Identity Probe" || identity.version != "1.2.3") {
        std::fprintf(stderr, "identity_probe: the build's identity is not the program's\n");
        return 1;
    }
#if defined(_WIN32)
    // Windows keeps the pixels in the ICON resource only.
    const bool icon_where_expected = identity.icon.empty();
#else
    const bool icon_where_expected = identity.icon.size() == 6U && identity.icon[0].side == 16U &&
                                     identity.icon[5].side == 256U && !identity.icon[5].png.empty();
#endif
    if (!icon_where_expected) {
        std::fprintf(stderr, "identity_probe: the compiled-in icon is not as the platform keeps it\n");
        return 1;
    }
    std::printf("identity_probe: %.*s %.*s\n", static_cast<int>(identity.name.size()), identity.name.data(),
                static_cast<int>(identity.version.size()), identity.version.data());
    return 0;
}
