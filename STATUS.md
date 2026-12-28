# Status

**Current phase:** none in progress. The Roadmap says which phases are done; the last one is P88 Versions and installing.

**Next step:** start P89 Release 0.1, in the package *Istle for services* (P78 to P94 in the Roadmap). Its dependency is done. It publishes, so each tag, release and change in the repositories of the packages waits for the user. `VERSION` has `0.1.0-development`, and `CHANGELOG.md` a section for 0.1.0 to complete. `make release` makes and tests the built programs, and the workflow *Built programs* does it for the four systems, without publishing. On macOS they are built with OpenSSL 3 but tested only without it, as on a clean Mac, so TLS and cryptography still have to be tried with `openssl@3` installed before publishing. The packages, `istle-event-store`, `istle-web-framework` and `istle-static-site-generator`, get there a CI with the published `istle` and `:istle "0.1.0"` (ADR-093); until then `make packages-test` tests them at the versions of `tests/packages/`. P74 Colors by meaning is postponed. P71 and P74, and ADR-074 and ADR-077, stay unused.

**Pending decisions:** those of the phase that starts, taken to the user. For the installer of P89, three are open: the directory that it installs in (proposed: `~/.local`), how it removes what it installed (proposed: an option of the script), and what it does when that `bin` is not on the `PATH` (proposed: say so, and never edit the files of the shell). Each later phase of the package takes its own decisions there too, in the ADR that the Roadmap names.

**CI:** GitHub Actions runs `ci-linux-x86_64` on each pull request and each push to `main`; no job of CI runs macOS there. The local runner of the Mac runs `ci-macos-arm64` (*Istle Tech Stack*). `ci-linux-arm64` runs only by hand, with Podman.

**Blockers:** none
