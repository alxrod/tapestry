# x86_64 build environment matching an Omarchy install on a given channel: the same Arch
# snapshot mirror and Omarchy package server that `omarchy-channel-set <channel>` configures
# (Omarchy's default/pacman/pacman-<channel>.conf), with [omarchy] ahead of [core] as on a real
# install. Signatures are required. ci/build-aarch64.Dockerfile is the aarch64 one.
#
# Channels today: stable ships Hyprland 0.56.2 (too old for this plugin); rc and edge ship
# 0.57.2. Build with --build-arg OMARCHY_CHANNEL=edge to check edge.
FROM archlinux:base-devel

ARG OMARCHY_CHANNEL=rc
ARG OMARCHY_KEY=40DFB630FF42BCFFB047046CF0134EE680CAC571

# pacman's download sandbox (seccomp + alpm user) fails under amd64 emulation on Apple
# Silicon (DisableSandbox). Package signatures are still verified; only the downloader sandbox
# is off.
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
    pacman -Syyuu --noconfirm --needed \
      cmake ninja pkgconf binutils git lua jq python shellcheck namcap \
      hyprland cairo pixman pango libdrm libinput wayland wayland-protocols libxkbcommon; \
    pacman -Scc --noconfirm; \
    echo "$OMARCHY_CHANNEL" > /etc/omarchy-canvas-build-channel

WORKDIR /src
