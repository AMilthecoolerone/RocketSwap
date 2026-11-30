# Contributing to RocketSwap

Thanks for helping make RocketSwap better. This guide explains how to get a change merged. Following it keeps reviews short and the app stable for everyone who uses it.

**Contents:** [What a PR needs to be merged](#what-a-pr-needs-to-be-merged) · [Before you start](#before-you-start) · [Setting up](#setting-up) · [Pull requests](#pull-requests-small-and-single-purpose) · [Commits](#commits) · [Code style](#code-style) · [Tests](#tests) · [What never goes in the repo](#what-never-goes-in-the-repo) · [License](#license) · [Docs](#docs) · [Reporting bugs](#reporting-bugs) · [Security](#security)

## What a PR needs to be merged

1. **It builds.** `RocketSwap` builds with no new warnings, and so does every helper or test target you touched.
2. **The tests that cover your change pass,** and a bug fix comes with a test when one is possible (see [Tests](#tests)).
3. **It does one thing.** One fix or one feature per pull request.
4. **It says how it was tested.** The description lists what you checked, on which setup (Epic or Steam, Windows version), and what you could not check.
5. **It contains nothing from the [never list](#what-never-goes-in-the-repo).**
6. **A maintainer approved it.**

## Before you start

- **Search first.** Look through open issues and pull requests so two people don't build the same thing.
- **Talk about big changes first.** For a new feature, a new page or anything that changes how RocketSwap touches the game, open an issue or ask on [Discord](https://discord.gg/Gfdvwjdwz4) before you write the code. A quick "yes, go ahead" saves you from a rewrite later.
- **Small fixes don't need an issue.** Typos, obvious bugs and small UI fixes can go straight to a pull request.

## Setting up

Follow [Building from source](README.md#building-from-source) in the README. In short: install Visual Studio with C++, the .NET 10 SDK and Python 3.13, run `tools\get-helpers.ps1` once to get the prebuilt helpers, then build with `cmake --preset release`.

For full release builds and every test target, see [HOW_TO_REBUILD.md](HOW_TO_REBUILD.md).

> [!WARNING]
> Some scripts under `tools/native-cosmetics/` talk to a **running game** (for example `test_underglow_launch_order.py`). They are not unit tests. Only run them on purpose, with a test account, and never from an automated test run.

## Pull requests: small and single-purpose

- **Branch from `main`** and name the branch after what it does: `fix/quick-chat-keys`, `feature/map-merging`, `ui/settings-layout`, `docs/build-steps`.
- **Keep it small.** Aim for a few hundred changed lines. If a feature is large, split it into steps that each build and work on their own, and say in each PR which one it builds on.
- **Open it as a draft** until it builds and you have tested it, then mark it ready for review.
- **Keep it up to date by rebasing** onto `main` instead of merging `main` into your branch.
- **Don't mix in unrelated changes:** no reformatting of untouched code, no renames you don't need, no dependency updates on the side.
- **Screenshots or a short clip help a lot** for anything you can see in the app.

### PR description

The pull request template asks for these sections. Fill in all of them:

```markdown
## What changed
One or two sentences: what this does and why.

## How I tested it
What you ran and what you checked in the app or the game, and on which setup.

## Not tested
What you could not check (another launcher, a controller, a language...). Write "Nothing" if that's true.

## Screenshots
For visible changes.
```

## Commits

- **Subject:** start with the area, then say what changed, in under about 72 characters:
  `Quick Chat: fix custom messages not sending`, `Items: add rarity filter to list view`, `Installer: check the update signature`.
  Common areas: `Items`, `Presets`, `Overlays`, `Tracker`, `Workshop`, `Lobby`, `Quick Chat`, `Textures`, `Launch`, `Settings`, `UI`, `Updates`, `Installer`, `Build`, `Tests`, `Docs`.
- **Body:** say *why* when the subject doesn't. Link issues with `Fixes #123`.
- **One logical change per commit,** and each commit should build. Squash "fix typo", "wip" and "review fixes" commits before review.

## Code style

- **Match the code around you.** Each part of RocketSwap has its own conventions (C++20 in `src/`, C# in the helper bridges, Python in the game helpers). Follow the file you are editing.
- **C++:** no new compiler warnings. Prefer the existing UI components in `src/ui/components` and the theme in `src/ui/theme` over drawing new widgets by hand, so the app keeps one look.
- **User-facing text:** short, plain sentences. If the text is translated, add it to `src/app/Localization.cpp` for every language, or note in the PR that translations are missing.
- **Errors shown to users** say what went wrong and what to do next.
- **English** for code, comments, commits and docs.
- **Only format the lines you change.** Don't run a formatter over whole files.

## Tests

- **Bug fixes:** add a test that fails before your fix and passes after it, when the bug can be tested without the game running.
- **New behaviour:** add a test for the logic behind it.
- **Docs, comments and pure renames** don't need tests.
- **Where tests live:** C++ contract tests are `tools/*-test.cpp` / `tools/*-tests.cpp` files, each built as its own CMake target (see the `add_executable(... EXCLUDE_FROM_ALL ...)` lines in `CMakeLists.txt`). Helper tests live next to the helper, for example `tools/native-cosmetics/test_*.py` and the `tools/*-tests/` C# projects.
- **Never delete, skip or weaken a test to make it pass.** Fix the cause, or explain the problem in the PR.
- **Tests must not need the real game, a real account or the network.** Use fixtures instead.

## What never goes in the repo

- **Prebuilt helpers in `assets/tools/`.** They ship with releases and are ignored by git. Change the source in `tools/` instead.
- **Game files** (`.upk` packages, dumps, extracted textures or audio) beyond what the maintainers have already agreed to include.
- **Secrets:** tokens, passwords, API keys, account IDs, and above all the **update signing key**. Only its public half lives in `src/update/UpdateSigningKey.h`.
- **Personal data:** your Windows username in paths, Epic or Steam IDs, Discord IDs, logs or screenshots that show them. Check logs and screenshots before you attach them.
- **Build output:** `build/`, `release/`, `bin/`, `obj/`, logs and other generated files.
- **Links to cracked, leaked or pirated copies** of the game, in code, issues or PRs.

## License

RocketSwap is licensed under the [GNU General Public License v3.0](LICENSE). By opening a pull request you agree that your contribution is licensed under the same terms.

- Only submit code you wrote or have the right to share.
- Code or libraries you bring in must be GPL-3.0-compatible. Keep their copyright and license notices, add the license to `assets/licenses/` and say in the PR where the code came from.

## Docs

- If your change affects what users see or do, update [README.md](README.md) and add a line to [CHANGELOG.md](CHANGELOG.md).
- If it changes how RocketSwap is built or released, update [HOW_TO_REBUILD.md](HOW_TO_REBUILD.md) or [RELEASE.md](RELEASE.md).

## Reporting bugs

Use the **Bug report** issue form. A good report has:

- the RocketSwap version (bottom of the sidebar) and your launcher (Epic or Steam);
- the steps to make it happen, what you expected, and what happened instead;
- the error report from the **Console** page, if there is one, with personal details removed.

One problem per issue, please. For ideas, use the **Feature request** form.

## Security

Found a way to get around the update signature check, to run code through RocketSwap, or anything else that could put users at risk? **Don't open a public issue.** Report it privately through GitHub's **Report a vulnerability** button on the Security tab, or message a maintainer on [Discord](https://discord.gg/Gfdvwjdwz4). We'll reply as soon as we can and credit you in the fix if you'd like.
