# Architecture Decision Records (ADRs)

This directory records lasting architectural and project-structure decisions for FES so rationale and trade-offs live outside chat threads, PR descriptions, and monolithic design docs.

## Format and lifecycle

- Copy [0000-template.md](0000-template.md) to `NNNN-short-kebab-title.md`.
- Status values: **Proposed** -> **Accepted** -> **Superseded** (by `ADR-XXXX`) or **Deprecated**.
- Keep ADRs short, concrete, and dated; link to the implementing PRs or canonical architecture docs rather than duplicating specs.

## Index

| ADR | Title | Status |
| --- | --- | --- |
| [0000](0000-template.md) | ADR Template | Reference |
| [0001](0001-architecture-decision-records.md) | Use Architecture Decision Records in `docs/adr/` | Accepted |
| [0002](0002-validation-payload-archival-off-repo.md) | Archive Bulk Validation Payloads Off-Repo on Wizball | Proposed |
| [0003](0003-tenfoot-sole-interactive-ui.md) | Standardize on Tenfoot as the Sole Interactive UI | Proposed |
| [0004](0004-de25-tamago-primary-linux-backup.md) | Treat Bare-Metal TamaGo as Primary DE25 OS Path with Linux Backup | Proposed |
