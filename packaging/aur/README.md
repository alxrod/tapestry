# AUR recipes

Each folder here is the content of one AUR package's git repository (`PKGBUILD` plus a generated
`.SRCINFO`), kept in this repo so changes are reviewed with the code. Regenerate `.SRCINFO` with
`makepkg --printsrcinfo > .SRCINFO` after editing a `PKGBUILD`; publishing copies the folder to
`ssh://aur@aur.archlinux.org/<pkgname>.git`.

- `cable-uhid-bridge/`: the passkey bridge passkey-push needs, built from upstream source for
  x86_64 and aarch64 (measured: 81 s native on aarch64, 61/61 tests on both).
- `omarchy-tapestry/`: written by `release.sh` from `packaging/PKGBUILD` for the tag `v<pkgver>`
  (the same split recipe, omarchy-tapestry + passkey-push, with the tag's tarball as its source).
  Release: bump `pkgver` in `packaging/PKGBUILD`, merge, tag `v<pkgver>` and push the tag, then run
  `packaging/aur/release.sh` and publish the folder.
