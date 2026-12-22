# Agent project guide

This directory gives coding agents a short, task-oriented map of the repository. It complements rather than replaces
`CONTRIBUTING.md`, `ARCHITECTURE.md`, and `docs/`.

## How to use it

1. Read `../CLAUDE.md` (or `../AGENTS.md`) and `../CONTRIBUTING.md`.
2. Read the specification for the area being changed:
   - `specs/architecture.md`: source layout, product boundaries, and invariants.
   - `specs/testing.md`: unit, integration, packaging, and change-specific validation.
   - `specs/packaging-and-release.md`: versions, package metadata, tags, registry, and documentation releases.
   - `specs/ci-and-security.md`: CI pipeline map, credentials, live checks, and approval boundaries.
3. Make the smallest coherent change and run the checks for that area. Report skipped checks honestly.
4. Update the relevant specification and human documentation when the workflow or contracts change.

For C++ naming, headers, class ownership, comments, and deliberate style departures, also read
`../.cursor/skills/google-cpp-style/SKILL.md`. It complements the architecture and testing specifications.

Do not add another agent-instruction hierarchy without a demonstrated need. Keep these files short, linked to the source
of truth, and consistent with the actual build and CI definitions.
