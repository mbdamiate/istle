# Status

**Current phase:** P89 Release 0.1, in two pull requests (*Istle Roadmap*). The first one, of the branch `p89-release-0.1`, prepares the release: the installer (ADR-094), *Istle Services* and `VERSION` with `0.1.0`.

**Next step:** after its merge, in this order, each one only after the user says yes to it:

1. Turn on immutable releases in the repository, and change its description to "A Lisp for network services and command-line tools, written in C".
2. Push the tag `v0.1.0`, look at the draft that *Built programs* makes, and publish it. Then run the command of `README.md` on a real machine.
3. Give each package version 0.1.1, with `:istle "0.1.0"` and a CI that installs Istle 0.1.0 with the installer, on Linux x86_64 and macOS arm64, and runs `istle test`, `check`, `lint` and `format --check`. The web framework goes first, as the static site generator uses it. The examples of their documents stay in `make packages-test`.
4. Make `istle-url-shortener`, with the web framework and the event store, and run it with `launchd` on the user's Mac, at `127.0.0.1`, for seven days. What it finds becomes issues.
5. Someone whom the user chooses, and who did not write Istle, installs it and runs a service from the documents alone. Rehearse it in a clean container first.
6. The second pull request: `VERSION` with `0.2.0-development`, a new section in `CHANGELOG.md`, the packages at 0.1.1 in `tests/packages/`, and P89 done.

P74 Colors by meaning is postponed. P71 and P74, and ADR-074 and ADR-077, stay unused.

**Pending decisions:** who does the test of step 5, which the user chooses.

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job of CI runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
