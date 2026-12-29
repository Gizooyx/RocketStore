<h1 align="center">RocketStore</h1>

<p align="center">
  <img src="docs/logo.png" alt="RocketStore" width="220">
</p>

<p align="center"><b>An open-source homebrew store for jailbroken PS4 consoles, fed straight from GitHub.</b></p>

<p align="center">
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-GPL_v3-blue" alt="License GPL v3"></a>
  <a href="https://github.com/Gizooyx/RocketStore/releases/latest"><img src="https://img.shields.io/github/v/release/Gizooyx/RocketStore?color=ffcc33&label=release" alt="Latest release"></a>
  <a href="https://github.com/Gizooyx/RocketStore/actions/workflows/catalog.yml"><img src="https://img.shields.io/github/actions/workflow/status/Gizooyx/RocketStore/catalog.yml?label=catalog" alt="Catalog refresh"></a>
  <a href="https://github.com/Gizooyx/RocketStore/stargazers"><img src="https://img.shields.io/github/stars/Gizooyx/RocketStore?style=social" alt="Stars"></a>
</p>

<p align="center">
  <a href="#features">Features</a> •
  <a href="#compatibility">Compatibility</a> •
  <a href="#screenshots">Screenshots</a> •
  <a href="#installation">Installation</a> •
  <a href="#how-the-catalog-works">Catalog</a> •
  <a href="#building">Building</a> •
  <a href="#contributing">Contributing</a> •
  <a href="#credits">Credits</a>
</p>

---

RocketStore lists the PS4 homebrew that developers publish on GitHub. Pick an app and the
store downloads the `.pkg` from the project's own release, checks it, installs it with the
system installer and deletes the package right away. No accounts, no tracking, no mirrors.
Every app in the catalog belongs to its developers; RocketStore only links to their releases.

## Features

- **Discover** – latest releases, updates for your console, recently updated, most starred,
  and one row per category
- **Apps** – the whole catalog as a grid with category filter and search
- **Library** – every app on the console with installed and latest version, *Update all*
  and uninstall
- **Details** – description, stars, size, firmware, languages and the release notes of the
  current version, with a live install log
- **Safe installs** – every package is checked against the SHA-256 that GitHub publishes for
  the release, and against its title ID and size, before it is installed
- **Self-update** – a new RocketStore release is downloaded, checked and placed in `/data/pkg` for the GoldHEN Package Installer
- **Settings** – Modern or Retro arcade theme, start animation, welcome message, which apps
  are shown, music and volume
- **Daily catalog** – a GitHub Action looks for new projects and releases every day

## Compatibility

| Item | Requirement |
|---|---|
| Console | PS4, PS4 Slim, PS4 Pro |
| Firmware | any firmware with GoldHEN (tested on 11.52) |
| Needs | GoldHEN with the package installer, internet access to github.com |
| Apps | each app's own minimum firmware is shown in its details |

## Screenshots

<p align="center"><img src="docs/screenshots/start.jpg" alt="Start animation" width="900"></p>
<p align="center"><i>Start: the rocket launches and bursts into the catalog's app icons</i></p>

<p align="center"><img src="docs/screenshots/discover.jpg" alt="Discover" width="900"></p>
<p align="center"><i>Discover: latest release, updates for your installed apps, recently updated and a row per category</i></p>

<p align="center"><img src="docs/screenshots/apps.jpg" alt="Apps" width="900"></p>
<p align="center"><i>Apps: the whole catalog with category filter, search and details</i></p>

## Installation

1. Download `IV0000-RCKT00001_00-ROCKETSTORE00000.pkg` from the
   [latest release](https://github.com/Gizooyx/RocketStore/releases/latest).
2. Copy it to the PS4, e.g. to `/data/pkg` via FTP or to a USB stick.
3. Install it with GoldHEN's *Package Installer* and start RocketStore from the home screen.

Later versions arrive through RocketStore itself.

## How the catalog works

The catalog lives in [`catalog/`](catalog) and is rebuilt every day by
[`catalog.yml`](.github/workflows/catalog.yml):

| Step | Tool | Output |
|---|---|---|
| Find projects and their latest releases, read every package header | `tools/discover.py` | `catalog/catalog.json`, `catalog/review.md` |
| Extract the app icons from the packages | `tools/icons.py` | `catalog/icons/` |
| Read minimum firmware and languages | `tools/pkgmeta.py` | `catalog/pkgmeta.json` |
| Take the SHA-256 of every package from GitHub | `tools/digests.py` | `catalog/digests.json` |
| Readable descriptions from the READMEs | `tools/describe.py` | `catalog/about.json` |
| Release notes of the current versions | `tools/changelog.py` | `catalog/changelog.json` |
| Sort into categories | `tools/categorize.py` | `catalog/categories.json` |
| Build the files the store reads | `tools/dist.py` | `catalog/dist/` |

Hand-kept files: `descriptions.json` (better descriptions), `category-overrides.json`,
`verified.json`.

### Source protection

Anyone can upload a package with a well-known title ID. So that such a package is never
offered as an "update" for a real app:

- `catalog/verified.json` names the **official project** for a title ID. Only that project may
  ship packages for it; other projects with the same ID go to the review list.
- An unverified title ID claimed by several projects: the original with the most stars is
  listed as *unverified*, the others go to the review list.
- Unverified apps are marked in the store and need a second confirmation to install.
- *Update all* only installs updates from verified sources.

Manage it with `tools/verify.py`; `tools/rebuild.py` rebuilds the catalog without a new search.

## Building

RocketStore is written in C with the [OpenOrbis PS4 toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain),
SDL2, FreeType and PolarSSL.

```sh
cd app
. ../toolchain/env.sh
make GITHUB_REPO=Gizooyx/RocketStore
```

The version is set once, as `APP_VERSION` in `app/Makefile`. A new version published as a
GitHub release is offered as an update by installed stores.

To test against a local copy of the catalog, run `tools/devserver.py` and put
`http://<computer-ip>:8787` into `/data/rocketstore/source.txt` on the PS4.

## Contributing

- **Missing an app?** Open an issue with the GitHub link. The project needs a release with a
  `.pkg` in it.
- **Wrong description or category?** Edit `catalog/descriptions.json` or
  `catalog/category-overrides.json` and open a pull request.
- **Developers:** publish your `.pkg` as a GitHub release asset and RocketStore finds it.

## Credits

- [OpenOrbis](https://github.com/OpenOrbis) – PS4 toolchain, SDL2 and library ports
- [GoldHEN](https://github.com/GoldHEN) – homebrew enabler and SDK

## License

[GPL-3.0](LICENSE)

Portions of this software are copyright © The FreeType Project (www.freetype.org). All rights reserved.
