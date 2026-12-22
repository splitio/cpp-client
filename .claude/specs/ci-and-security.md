# CI and security guardrails

## Pipeline map

- `cpp_client_ci`: PR quality, compiler/sanitizer matrix, conformance, Redis, package installation, compatibility, and
  device size checks.
- `cpp_client_package`: standalone release archives, clean-prefix consumers, required SBOM evidence, and ABI check. It does
  not publish SDK packages.
- `cpp_client_rdk_dev`: ARMv7/AArch64 cross-build, QEMU tests, and installed-package consumers. Use
  `package_source=source` to avoid publishing OCI images.
- `split_vcpkg_registry_release_cpp_client`: generates and tests registry ports and opens a PR; it does not merge that PR.
- `split_vcpkg_registry_check_guide`: builds and runs the registry guide's exact examples.
- `split_openfeature_provider_cpp_client_package`: provider tests, C++17/C++20, packaging, and consumers in the provider
  repository.

Check the pipeline definition before running it; descriptions can distinguish validation from publication. Do not start
publishing or image-producing pipelines merely to obtain test evidence when a source-only alternative exists.

## Credentials and customer data

- Never print, read, commit, or send SDK keys, access tokens, customer data, or credentials to external services.
- Do not create credentials, change secret settings, or read secret values to work around an access restriction.
- Keep approved live-check credentials in a protected file outside the repository. Loopback mocks and fixtures are the
  default test path.
- Logs must not contain full SDK keys, targeting keys, attributes, customer data, headers, certificates, or proxy
  credentials. Use the SDK's masking helpers and inspect captured logs before sharing them.

## External actions

Commit, push, merge, tag mutation/deletion, package publication, registry baseline changes, Jira/Confluence edits, and
pipeline runs with publishing side effects require explicit user approval for that action. Never force-push `main`,
push directly to `main`, bypass review rules, or treat a stale review as fresh approval.

Do not start Docker/Colima or install system services just to run local tests. Use existing tools or the appropriate CI
pipeline. Keep generated build artifacts, credentials, and temporary consumer data out of the commit.
