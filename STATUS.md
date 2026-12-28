# Status

**Current phase:** P89 Release 0.1, whose first pull request is merged. Version 0.1.0 is [published](https://github.com/mbdamiate/istle/releases/tag/v0.1.0), with its installer (ADR-094). The three packages are at 0.1.1, each with a CI of its own. The service of the project, [istle-url-shortener](https://github.com/mbdamiate/istle-url-shortener), has been running on the user's Mac since 2026-12-28, with the published Istle and `launchd`, at `http://127.0.0.1:8090`.

**Next step:** what is left of P89 (*Istle Roadmap*):

1. The service has to be in use for seven days, until 2027-01-04. Its log is `~/Library/Logs/istle-url-shortener.log`, and what the user finds becomes issues, in the repository that has the defect.
2. Someone whom the user chooses, and who did not write Istle, installs it and runs a service from the documents alone. It was rehearsed on 2026-12-28 in a clean Ubuntu 24.04, with systemd, and what was missing in the documents is corrected. What stops them is corrected too.
3. The second pull request ends the phase: `VERSION` with `0.2.0-development`, a new section in `CHANGELOG.md`, the packages at 0.1.1 in `tests/packages/`, and P89 done. It also corrects two details of the installer that the rehearsal found: it does not say that the line for the `PATH` counts only from the next terminal, and `--uninstall` leaves behind the empty directories that it made.

P74 Colors by meaning is postponed. P71 and P74, and ADR-074 and ADR-077, stay unused.

**Pending decisions:** who does the test of step 2, which the user chooses.

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job of CI runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). `ci-linux-arm64` runs only by hand, with Podman. GitHub often has no free machine with macOS: a job of *Built programs*, or of the CI of a package, is then cancelled after 15 minutes without running any step, and `gh run rerun <run> --failed` runs it again. For the tag of a version, the draft of the release comes only once all four systems have passed.

**Blockers:** none
