# TechEngine

TechEngine is a client/server 3D game engine written in C++20. It has a data-oriented core
and a physically grounded renderer, and it targets Windows first and Linux second.

The engine is built as static libraries with a strict link order, under `engine/`:
`base`, `platform`, `core`, `client` and `app`. The executables live in `apps/` (the
`runtime` and the `editor`), and `sdk/` is the public surface that game scripts compile
against.

## Install Git LFS

The images, sky sources and imported textures under `projects/` are stored with Git LFS. Install
it once per machine, before you clone, or those files arrive as small pointer files:

```bash
git lfs install
```

The build and the tests do not need them.

## Clone the vault

The design notes, ADRs and sprint plans live in a separate repository, the vault. Clone it
into `docs/` at the root of this checkout:

```bash
git clone git@github.com:techattackteam/TechEngine-vault.git docs
```

Nothing in the build needs `docs/`, and nothing warns you when it is missing.

## Clone the large scenes (optional)

Bistro and Intel's new Sponza live in a project of their own, in a private repository, because of their size
and their licences. With access to it and Git LFS installed, clone it beside this checkout. It downloads about 4.9 GB:

```bash
git clone git@github.com:techattackteam/TechEngine-scenes.git ../TechEngine-scenes
```

Open it by passing its folder to the editor as the first argument. With no argument, the editor opens `projects/dev`.

The build and the tests do not need it.

## Build and test

Every build goes through `CMakePresets.json`, so a local build runs the same presets as CI.
On Windows (MSVC, Ninja Multi-Config):

```bash
cmake --preset windows
cmake --build --preset windows-debug
ctest --preset windows-debug
```

On Linux (Clang, Ninja), each configuration has its own configure preset:

```bash
cmake --preset linux-debug
cmake --build --preset linux-debug
ctest --preset linux-debug
```

`CMakePresets.json` lists the other configurations: release, sanitizer and profiling builds.
