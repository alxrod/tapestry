# Build environment matching stock Omarchy: Arch Linux plus Hyprland from Omarchy's own
# package repo (the Hyprland build Omarchy users actually run). Signatures are required.
FROM archlinux:base-devel

ARG OMARCHY_CHANNEL=stable
ARG OMARCHY_KEY=40DFB630FF42BCFFB047046CF0134EE680CAC571

# pacman's download sandbox (seccomp + alpm user) fails under amd64 emulation on Apple
# Silicon. Package signatures are still verified; only the downloader sandbox is off.
RUN sed -i '/^\[options\]/a DisableSandbox' /etc/pacman.conf \
 && pacman-key --init \
 && pacman-key --populate archlinux \
 && pacman-key --recv-keys "${OMARCHY_KEY}" --keyserver hkps://keys.openpgp.org \
 && pacman-key --lsign-key "${OMARCHY_KEY}" \
 && printf '\n[omarchy]\nSigLevel = Required DatabaseOptional\nServer = https://pkgs.omarchy.org/%s/$arch\n' "${OMARCHY_CHANNEL}" >> /etc/pacman.conf \
 && pacman -Syu --noconfirm --needed \
      cmake ninja pkgconf binutils git lua jq python shellcheck namcap \
      hyprland cairo pixman pango libdrm libinput wayland wayland-protocols libxkbcommon \
 && pacman -Scc --noconfirm

WORKDIR /src
