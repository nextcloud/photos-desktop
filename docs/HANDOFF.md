# Handing the spec to Claude Code

This repository starts with the specification for **Nextcloud Photos for Windows and Linux** (Qt 6 / QML / C++),
written on 2026-11-30.

| Path | Content |
|---|---|
| [SPEC.md](SPEC.md) | The specification: decisions, architecture, features, milestones D0–D6, roadmap. |
| [reference/server/](reference/server/) | Wire formats of the Nextcloud Photos server app, and the constants of the client algorithms. |
| [reference/apple-app/](reference/apple-app/) | The Apple app's spec, the edit recipe format and the optional companion server APIs, copied from nextcloud/photos-apple at `0e70f2b`. |

Start a Claude Code session in the repository's folder and say, for example:

> Read docs/SPEC.md and the files it references. Implement milestone D0.

Continue one milestone at a time (D1, D2 …). `docs/SPEC.md` and `docs/STATUS.md` are the source of truth.
