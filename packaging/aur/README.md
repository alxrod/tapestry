# AUR recipes

Each folder here is the content of one AUR package's git repository (`PKGBUILD` plus a generated
`.SRCINFO`), kept in this repo so changes are reviewed with the code. Regenerate `.SRCINFO` with
`makepkg --printsrcinfo > .SRCINFO` after editing a `PKGBUILD`. Publishing pushes a folder to
`ssh://aur@aur.archlinux.org/<pkgbase>.git`; `release.sh --publish` does it. The AUR repositories
hold recipes only, never built packages.

- `cable-uhid-bridge/`: the passkey bridge passkey-push needs, built from upstream source for
  x86_64 and aarch64 (measured: 81 s native on aarch64, 61/61 tests on both).
- `omarchy-tapestry/`: written by `release.sh` from `packaging/PKGBUILD` for the tag `v<pkgver>`
  (the same split recipe, omarchy-tapestry + passkey-push, with the tag's tarball as its source).
  passkey-push has no AUR repository of its own: it is built from this one.

## Releasing: the AUR step is required

Every release ends by publishing to the AUR. A release isn't finished until the AUR serves it.

1. Bump `pkgver` (and reset `pkgrel=1`) in `packaging/PKGBUILD`, merge, tag `v<pkgver>`, push the
   tag, and wait for its `release.yml` run to go green.
2. On an Arch machine (makepkg) run `packaging/aur/release.sh`. It downloads the published tag's
   tarball and writes `omarchy-tapestry/` with that tarball's sha256 and a fresh `.SRCINFO`.
3. Commit `packaging/aur/` (with any `cable-uhid-bridge/` change) in a PR and merge it.
4. From the merged commit, with an SSH key on the AUR account, run
   `packaging/aur/release.sh --publish`. It writes the recipe again and stops unless it matches
   the commit and each `.SRCINFO` is current. Then it pushes `omarchy-tapestry` (every release) and
   `cable-uhid-bridge` (only when its recipe changed; one the AUR already has is skipped) as
   commits named `<pkgbase> <pkgver>-<pkgrel>`, and waits until the AUR RPC lists each package at
   the new version.
5. Check https://aur.archlinux.org/packages/omarchy-tapestry, `/packages/passkey-push` and, when it
   changed, `/packages/cable-uhid-bridge`, and note the versions on the step 3 PR.

If the AUR refuses SSH, the release isn't finished: report that and publish once a key is in
place.

To test a recipe before tagging, run `release.sh` with `RELEASE_TARBALL` (see the script's
header). That run only writes files: `--publish` refuses `RELEASE_TARBALL`. To test publishing
without the AUR, point `AUR_GIT_BASE` at local bare repositories (`file:///tmp/aur`, holding
`omarchy-tapestry.git` and `cable-uhid-bridge.git`); the AUR RPC check is skipped then.
