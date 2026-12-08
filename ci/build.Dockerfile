# x86_64 build environment matching an Omarchy install on a given channel: the same Arch
# snapshot mirror and Omarchy package server that `omarchy-channel-set <channel>` configures
# (Omarchy's default/pacman/pacman-<channel>.conf), with [omarchy] ahead of [core] as on a real
# install. Signatures are required. ci/build-aarch64.Dockerfile is the aarch64 one.
#
# Channels today: stable ships Hyprland 0.56.2 and OpenSSL 3.6; rc and edge ship Hyprland 0.57.2
# and OpenSSL 4. The plugin builds on all three. Build with --build-arg OMARCHY_CHANNEL=stable
# (or edge) to check another channel; the default is rc.
#
# A channel whose snapshot predates the base image goes back in time with -Suu. Stable's predates
# Arch's split of OpenSSL 3 into openssl-3 (python needs it next to OpenSSL 4): the base image has
# openssl-3 (3.5), and stable's openssl 3.6 ships files at the same paths, /usr/lib/libcrypto.so.3
# and /usr/lib/libssl.so.3 (same soname, newer minor), so the downgrade stops on the conflict. A
# real stable install has no openssl-3, so the image drops it first, when the channel doesn't serve
# it; stable's python needs only openssl. Needed until stable serves OpenSSL 4 (Omarchy 4.6.0).
FROM archlinux:base-devel

ARG OMARCHY_CHANNEL=rc
ARG OMARCHY_KEY=40DFB630FF42BCFFB047046CF0134EE680CAC571

# pacman's download sandbox (seccomp + alpm user) fails under amd64 emulation on Apple
# Silicon (DisableSandbox). Package signatures are still verified; only the downloader sandbox
# is off. It stays on native x86 too, so one Dockerfile gives one image everywhere. ccache is for
# callers that keep a cache directory between runs (omarchy-vm gate); without one it does nothing.
RUN set -eu; \
    case "$OMARCHY_CHANNEL" in \
      stable) mirror='https://stable-mirror.omarchy.org/$repo/os/$arch'; pkgs='https://pkgs.omarchy.org/stable/$arch' ;; \
      rc)     mirror='https://rc-mirror.omarchy.org/$repo/os/$arch';     pkgs='https://pkgs.omarchy.org/rc/$arch' ;; \
      edge)   mirror='https://mirror.omarchy.org/$repo/os/$arch';        pkgs='https://pkgs.omarchy.org/edge/$arch' ;; \
      *) echo "unknown channel $OMARCHY_CHANNEL" >&2; exit 1 ;; \
    esac; \
    echo "Server = $mirror" > /etc/pacman.d/mirrorlist; \
    sed -i '/^\[options\]/a DisableSandbox' /etc/pacman.conf; \
    sed -i "0,/^\[core\]/s||[omarchy]\nSigLevel = Required DatabaseOptional\nServer = $pkgs\n\n[core]|" /etc/pacman.conf; \
    pacman-key --init; \
    pacman-key --populate archlinux; \
    pacman-key --recv-keys "${OMARCHY_KEY}" --keyserver hkps://keys.openpgp.org; \
    pacman-key --lsign-key "${OMARCHY_KEY}"; \
    pacman -Syy; \
    if pacman -Q openssl-3 >/dev/null 2>&1 && ! pacman -Si openssl-3 >/dev/null 2>&1; then \
      pacman -Rdd --noconfirm openssl-3; \
    fi; \
    pacman -Suu --noconfirm --needed \
      cmake ninja ccache pkgconf binutils git lua jq python shellcheck namcap \
      hyprland cairo pixman pango libdrm libinput wayland wayland-protocols libxkbcommon; \
    pacman -Scc --noconfirm; \
    echo "$OMARCHY_CHANNEL" > /etc/omarchy-canvas-build-channel

WORKDIR /src
