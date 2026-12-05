# The renderer's build toolchain for a second machine (tools/kyty_build.py --on ally): Fedora 45 with
# the main PC's compiler, build tools, glslang and FFmpeg pinned, git for the FetchContent pins, and the
# development headers the PC's build finds (SDL3, OpenXR loader, Vulkan, audio, input).
FROM registry.fedoraproject.org/fedora:45
RUN dnf -y install https://mirrors.rpmfusion.org/free/fedora/rpmfusion-free-release-45.noarch.rpm \
 && dnf -y install clang-23.1.6-1.fc45 lld-23.1.6-1.fc45 llvm-23.1.6-1.fc45 \
      ninja-build-1.13.2-6.fc45 cmake-4.3.0-7.fc45 pkgconf git-core glslang-16.3.0-2.fc45 ffmpeg-devel-9.0.2-4.fc45 \
      alsa-lib-devel dbus-devel fontconfig-devel freetype-devel fribidi-devel libdrm-devel \
      libglvnd-devel libthai-devel libusb1-devel libX11-devel libXau-devel libxcb-devel \
      libXcomposite-devel libXcursor-devel libXdamage-devel libXext-devel libXfixes-devel \
      libXft-devel libXi-devel libXinerama-devel libxkbcommon-devel libxkbcommon-x11-devel \
      libXrandr-devel libXrender-devel libXtst-devel libXxf86vm-devel mesa-libGLU-devel \
      systemd-devel vulkan-loader-devel wayland-devel wayland-protocols-devel \
      xcb-util-cursor-devel xcb-util-devel xcb-util-image-devel xcb-util-keysyms-devel \
      xcb-util-renderutil-devel xcb-util-wm-devel \
 && dnf clean all
