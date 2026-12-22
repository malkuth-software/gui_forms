# Sourced by build_linux_from_sysroot.sh and build_macos_from_linux.sh: maps
# the folders of this machine out of __FILE__ and debug paths, so that two
# machines with the same inputs write the same bytes. The flags go through
# the environment, which CMake reads at every first configure, the stx
# package's and the runtimes' included. The most specific folder comes last,
# which is the one clang applies.
map_paths() {
    maps="-ffile-prefix-map=$root=gui_forms -ffile-prefix-map=$STXLIB_SOURCE=stxlib"
    maps="$maps -ffile-prefix-map=$DEVKIT_SOURCE=gui_forms_devkit -ffile-prefix-map=$WORK=build"
    if [ -n "${LLVM_SRC:-}" ]; then maps="$maps -ffile-prefix-map=$LLVM_SRC=llvm"; fi
    export CFLAGS="$maps" CXXFLAGS="$maps" OBJCFLAGS="$maps" OBJCXXFLAGS="$maps"
}
