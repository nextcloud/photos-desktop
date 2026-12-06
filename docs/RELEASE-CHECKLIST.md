# Release checklist

What `.github/workflows/release.yml` does for a release and what a person still has to do. The requirements are in
[SPEC §13.7](SPEC.md#137-d6--release); what needs the owner or Nextcloud GmbH first is in
[SPEC §15](SPEC.md#15-prerequisites-and-open-items-need-the-owner-or-nextcloud-gmbh).

## Before the tag

1. **The version.** `project(VERSION x.y.z)` in the top-level `CMakeLists.txt` is the source of truth. Add a
   `<release version="x.y.z" date="…">` with a short description as the first entry of
   `packaging/linux/com.nextcloud.photos.metainfo.xml`. `scripts/release-version.sh` checks that the two agree
   (`check.sh` and CI's lint job run it); `scripts/release-version.sh x.y.z-beta.1 --strict` checks a tag's version
   before you push it. Pre-releases are `x.y.z-alpha.N`, `-beta.N`, `-rc.N` (N up to 99) of the same project version.
2. **CI is green on the commit** (`build.yml`), and `docs/STATUS.md` says what is in the release.
3. **A trial run:** start "Release packages" by hand (workflow_dispatch) with the version. It builds everything a tag
   would, starts every package once and leaves the files and `SHA256SUMS` as the artifact `release-<version>`, without
   an attestation and without a release. Install the MSI and the Flatpak from it on a real machine.
4. **Pinned inputs still current?** Dependabot moves the actions. By hand: the Flatpak build container's digest and
   the modules in `packaging/linux/com.nextcloud.photos.yml`, QtKeychain's and linuxdeploy's versions and hashes and
   the WiX version in the workflows, the vcpkg baseline in `vcpkg.json` (a commit of microsoft/vcpkg; all Windows
   libraries move with it), the Qt version (`QT_VERSION`).

## The tag

Push the tag `v<version>` on the commit. The workflow then:

1. fails at once when the tag is not the project's version or the metainfo's newest release is another one;
2. runs the build and test jobs of `build.yml` on the commit;
3. builds, with every optional library required (`NCP_REQUIRE_ALL_DEPS`; a missing one stops the build) and without
   the development overrides (so app passwords can only be in the system keychain): the MSI, the MSIX (unsigned), the
   portable folder, the AppImage with its `.zsync`, the Flatpak bundle; each is started with `--version` and
   `--self-test`, the MSI is installed and uninstalled;
4. writes `update.json` and, when the signing key is set, `update.json.sig`;
5. after all of that passed: collects the files, zips the portable folder, writes `SHA256SUMS`, attests the
   provenance of every file, generates the winget manifests from the MSI (artifact `winget-manifests-<version>`), and
   creates a **draft** release `v<version>` with the files (marked as a pre-release when the version has a suffix).

Running the workflow again for the same tag replaces the files of the draft; it refuses to touch a published release.

## By hand, every release

1. **Review the draft:** the notes (generated from the merged pull requests; rewrite them for users), the file list
   (MSI, MSIX, portable zip, AppImage, `.zsync`, Flatpak, `update.json`, `update.json.sig`, `SHA256SUMS`).
2. **Verify one file:** `gh attestation verify NextcloudPhotos-<version>-x64.msi --repo nextcloud/photos-desktop` and
   `sha256sum -c SHA256SUMS`.
3. **Install and upgrade** on a Windows 11 machine and a Linux machine: a fresh install, and an upgrade from the
   previous release that keeps accounts and the index (SPEC §13.7 "Accept").
4. **Publish the draft.** The apps' update check reads GitHub's latest published release: after this step installed
   MSIs offer the update. The workflow marks a version with a suffix as a pre-release, and a pre-release is not
   "latest" for GitHub and is not offered by the apps: untick "Set as a pre-release" before publishing when testers of
   the alpha builds should be offered it.
5. **Metainfo screenshots:** for a Flathub submission, point the `<image>` URLs of the metainfo at the release's tag
   instead of `main`.

## Not automated yet

| What | State | To do |
|---|---|---|
| **Code signing** (SPEC §15 item 2) | Not done: the MSI, the MSIX and the binaries are unsigned; SmartScreen warns | Needs the certificate or an Azure Trusted Signing account. Signing goes into the `windows` job before the MSI is uploaded, so that `update.json`, `SHA256SUMS`, the attestation and the winget hash are those of the signed file. The MSIX's publisher in the workflow must then match the certificate |
| **Updater key** (SPEC §2 "Updates") | Not set: without the repository variable `NCP_UPDATE_PUBLIC_KEY` the apps only announce a new version and open the release page | Make the key pair once, offline (the commands are at the top of `release.yml`); the public half goes into the variable `NCP_UPDATE_PUBLIC_KEY`, the PEM into the secret `NCP_UPDATE_SIGNING_KEY`. With the variable but without the secret the workflow fails on purpose |
| **winget** (SPEC §15 item 3) | The three manifests are generated per release from the templates in `packaging/windows/winget/`; nothing is submitted | After signing exists: open a pull request at microsoft/winget-pkgs with the files of the artifact `winget-manifests-<version>` under `manifests/n/Nextcloud/Photos/<version>/` (`winget validate` and `winget install --manifest` first) |
| **Flathub** (SPEC §15 item 4) | The manifest builds in CI; nothing is submitted | The submission under `com.nextcloud.photos` with the manifest's `dir` source replaced by the tag and its commit (the commented block at its end), and the domain verification for nextcloud.com. Flathub's review will ask about `--device=all` and the removable-media folders; the reasons are in the manifest |
| **Translations** (SPEC §15 item 5) | `.tx/config` has a placeholder project | The Transifex resource and the bot |
| **Microsoft Store, ARM builds** | Not built | Roadmap |
