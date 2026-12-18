---
name: ship-it
description: Run the tests, bump the version, commit and push the work, then publish a GitHub release of Viewr.exe. Only the user starts this, by typing /ship-it.
argument-hint: "[patch|minor|major|<x.y.z>] [release notes]"
disable-model-invocation: true
---

# Ship it

Publish a Viewr release from the current working tree. The user typing
`/ship-it` is their approval to commit, push and publish. Stop at the first
failure and report it. Never skip, retry around or work around a failed step.

## Arguments

`$ARGUMENTS` may hold, in order:

1. **The version bump**, optional. `patch` is the default. `minor` and `major`
   bump those parts and reset the lower parts to zero. An explicit `x.y.z` sets
   that version, which must be higher than the current one.
2. **Release notes**, optional: any remaining text. When none are given, the
   release uses GitHub's generated notes.

## Steps

1. **Check the state.** Run `git status` and `git branch --show-current`. If
   nothing has changed since the last release tag (`git describe --tags --abbrev=0`)
   and the tree is clean, stop and say there is nothing to ship.

2. **Run the tests.** Run `.\test\run-tests.ps1` in PowerShell. If any test
   fails, stop and show the failing output. Commit nothing.

3. **Bump the version.** Edit `src\version.h`. Update `VIEWR_VERSION_MAJOR`,
   `VIEWR_VERSION_MINOR`, `VIEWR_VERSION_PATCH` and `VIEWR_VERSION_TEXT`
   together so they agree. Check that the tag `v<new version>` does not already
   exist locally or on origin (`git ls-remote --tags origin v<new version>`).

4. **Commit.** Review the diff, then stage the changed files by name. Never
   stage secrets or local settings such as `.claude/settings.local.json`, or
   the `build\` folder. Write the message in the repository's style, which is
   one plain sentence describing the change (see `git log --oneline -10`).
   When the work and the version bump are separate concerns, make two commits:
   the work first, then `Release <version>`. End each message with the
   attribution lines the session's instructions give.

5. **Push.** Run `git push origin <branch>`. If the push is rejected, stop and
   report it. Never force-push.

6. **Release.** Run `.\scripts\release.ps1`, adding `-Notes "<notes>"` when
   notes were given. The script rebuilds with tests, tags `v<version>`, pushes
   the tag and creates the GitHub release with `build\Viewr.exe` attached. If
   the script fails after pushing the tag, report exactly which step failed and
   what state it left (tag pushed or not, release created or not). Do not
   delete tags or releases to clean up without asking.

7. **Report.** Give the new version, the commit(s) pushed, and the release URL
   (`gh release view v<version> --json url -q .url`).
