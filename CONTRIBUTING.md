# Contributing to Vulcano

Thank you for helping. Ideas, bug reports, tests, documentation and code are all welcome.

## Report a problem or suggest something

Open an [issue](../../issues/new/choose). For a bug, attach the script or part that shows it, if you may share it. Files in issues are
public. For a security problem, follow [SECURITY.md](SECURITY.md) instead.

## Change the code

1. For anything larger than a small fix, open an issue first, so that nobody works for nothing.
2. [How Vulcano works](docs/ARCHITECTURE.md) explains what happens where, and which files to change for what. [AGENTS.md](AGENTS.md)
   explains how to build and test, and which rules apply. They hold for people and AI tools alike.
3. Add tests that compare results with a formula or a hand-written answer, not with the program's own output.
4. Run the complete tests (`scripts/build.sh linux` or `scripts\build.ps1`), then open a pull request. GitHub tests it on both systems.

## Rules about licences

- Vulcano is licensed under LGPL-2.1-or-later, and so is your contribution.
- **No code from GPL projects** such as SolveSpace or Dune 3D, and none that you may not pass on.
- **No text, tables or values copied from ISO standards.** ISO doesn't allow it. Name the standard and the clause instead.
- New libraries need to be agreed in an issue first. They must be free of charge for everybody, like Vulcano itself.
- If AI tools wrote a large part, say so in the pull request. You are responsible for it in the same way.

## Sign your commits

Commit with `git commit -s`. It adds a line such as `Signed-off-by: Your Name <your@address>`. With it you confirm the
[Developer Certificate of Origin](https://developercertificate.org/): you wrote the change or may pass it on under this licence. The name
and address become public; GitHub's hidden address is fine.
