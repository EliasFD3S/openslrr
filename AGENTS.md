# Agent working guide

Before changing the engine, read [ENGINE_CONTRACT.md](docs/core/ENGINE_CONTRACT.md).
This guide describes the SLRR contract, subsystem responsibilities, and
compatibility pitfalls. Then read the specialized documentation for your task:

- VM, threads, events, and dialogs: [scripting/runtime.md](docs/scripting/runtime.md).
- Host threads, the worker pool and how to add parallel work:
  [KNOWLEDGE_BASE.md §5.10](docs/core/KNOWLEDGE_BASE.md#510-threads-and-the-worker-pool)
  and [ENGINE_CONTRACT.md §6](docs/core/ENGINE_CONTRACT.md#host-threads-and-the-worker-pool).
- Object lifetime: [scripting/vm-gc.md](docs/scripting/vm-gc.md).
- Script compilation: [scripting/compiler.md](docs/scripting/compiler.md).
- Bindings, no-ops, and limitations: [scripting/natives.md](docs/scripting/natives.md).
- Building and running: [README.md](README.md).
- Verified code map, known doc drift, open risks and issue entry points:
  [KNOWLEDGE_BASE.md](docs/core/KNOWLEDGE_BASE.md).
- Formats, mechanics and lessons from SLRR_rev and draft PR #3:
  [EXTERNAL_RESEARCH.md](docs/research/EXTERNAL_RESEARCH.md).
- Proposed roadmap: [MILESTONES.md](docs/planning/MILESTONES.md).
- Everything else (rendering, vehicles, world, UI, saves, resources, build)
  is grouped by subsystem; start from the [documentation index](docs/README.md).

SLRR_rev (https://github.com/nedobylskiy/SLRR_rev) implements most game
mechanics. Before implementing a missing native or mechanic, check whether
SLRR_rev already has it and migrate it, following
[EXTERNAL_RESEARCH.md §7](docs/research/EXTERNAL_RESEARCH.md#7-migrating-mechanics-from-slrr_rev).

After changing code that the documentation cites, run
`python scripts/check_knowledge_refs.py`.

Write an issue's verified notes (cause, fix, validation) in its subsystem's
notes file under `docs/<subsystem>/`, not in the knowledge base. The
knowledge base keeps only cross-cutting knowledge; its §14 lists where each
subsystem's notes live.

Check the active code: some audits and comments describe earlier implementations.
Preserve changes already present in the working tree. Fix general primitives
rather than adding VM exceptions for a specific car or screen. Java changes
must remain within the scope authorized by the user and must be included in
the distributed patch when needed.

Update the relevant documentation whenever a contract or responsibility changes.
Report compilation and in-game validation separately; neither result alone
establishes complete compatibility.

## Branches and pull requests

- Name branches `{type}/{issue_number}-short-desc`, where `type` is `feature`,
  `bug`, `hotfix`, or `spike`. The issue number is required. For example:
  `bug/44-remaining-limitations-fix`.
- Start the PR title with `#<issue_number>` and make its wording match the
  branch's short description, for example: `#44 Remaining limitations fix`.
- Keep the PR description concise and direct. Include a `Not fixed / limitations`
  section listing remaining work so a crawler can add it to issue #44; write
  `None` when nothing remains. Do not omit known gaps.
- For UI changes, include labelled **Before** and **After** screenshots in the
  PR description.
- Keep pull requests inside `antomys/openslrr`. Use a branch of this fork
  as the head and its own `main` as the base. Do not open pull requests or
  request reviews in the parent repository or notify its maintainer.

## Game data repository

The game files OpenSLRR is distributed with (SLRR 2.2.1 MWM with `patch/`
applied, `sl/Scripts` sorted into domain folders, see
[scripting/notes.md](docs/scripting/notes.md#slscripts-folders-763)) live in
the private repository `EliasFD3S/openslrr-data`, checked out as `game/`.
They stay out of this GPL repository.

- A PR that changes shipped files under `patch/` also commits them to
  `openslrr-data`. Copy each changed file to the same path in `game/`, delete
  the files the PR deletes, and commit in `game/` with a message naming the
  OpenSLRR PR (for example `#763 Sort sl/Scripts (openslrr PR #764)`). Push it
  once the PR is merged.
- `sl/Scripts` classes go into their domain folder. Never leave a copy in
  another folder: a class in two folders stops the game.
- Do not commit `save/`, `screenshots/` or logs (see the repository's
  `.gitignore`). Its `.gitattributes` keeps every file byte for byte.

## Build speed and its edge cases

Compile options are described in [README.md](README.md#faster-builds). Known
limits and edge cases:

- MSVC targets build with `/MP`. With several builds at once the machine can
  run out of memory or cores; lower it with `-DSLRR_COMPILE_JOBS=<n>`.
- `slrr_runtime` uses a precompiled header of standard headers. Do not put project
  headers, macros such as `NOMINMAX`, or Windows headers in it, and a source
  file must still include what it uses.
- The shared `shaderc` (`SLRR_TOOLS_CACHE_DIR`) is keyed by the files of
  `third_party/bgfx.cmake`, the git revisions and uncommitted changes of bgfx,
  bimg and bx, the compiler and the toolset. Edits and commits elsewhere in
  OpenSLRR keep the same key. bgfx is OpenSLRR's fork (#717): it is keyed by
  its upstream commit (`SLRR_BGFX_UPSTREAM`) plus its changes outside bgfx's
  `src` `renderer_*` files, so fork commits that only patch a renderer keep the
  same `shaderc`; a fork change to any other bgfx file builds a new one.
  Changing the toolset's version or the sources builds a new copy; old
  `shaderc-<key>` folders are never deleted automatically, so remove them by
  hand when the disk fills.
- If bgfx, bimg or bx are not git checkouts, `shaderc` is built once in
  `<build>/shaderc-local` instead and is not shared. It is not rebuilt when the
  sources change: delete that folder after changing them.
- The first build for a new key compiles `shaderc` (about 13 minutes) while the
  other builds wait on its lock for up to 2 hours. A build killed midway leaves
  no half-written copy; the next build retries.
- The shared `shaderc` is always built in Release, whatever configuration the game uses.
- Pointing `FETCHCONTENT_SOURCE_DIR_BGFX` at another checkout compiles
  bgfx's ImGui files again under a new object path and leaves the old objects
  in `build/slrr_runtime.dir/Release`; `scripts/run_save_io_tests.ps1` links
  every object there and fails with duplicate ImGui symbols. Delete the old
  path's folder there first.
- Shader outputs are not regenerated when only `shaderc` changes; delete
  `<build>/generated/shaders` after switching to another `shaderc`.
- `python3 tests/test_cmake_dependency_paths.py --build-dir build` checks
  dependency selection offline after the first configuration. It uses
  Visual Studio on Windows and Ninja on Linux and macOS.
