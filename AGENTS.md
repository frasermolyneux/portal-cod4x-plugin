# AGENTS.md — portal-cod4x-plugin

C++ CoD4x plugin for the XtremeIdiots portal estate, plus a Terraform root scoped to this workload's build-artifact storage only.

Execution brief for the GitHub Copilot coding agent (and other [agents.md](https://agents.md)-following agents) running without local VS Code workspace context. See `.github/copilot-instructions.md` for repository structure, CoD4x ABI conventions, and the docs index.

Follow the shared [delivery workflow](https://github.com/frasermolyneux/.github/blob/main/docs/delivery-workflow.md). Repository-specific exceptions are listed below.

---

## Build, test, format

```pwsh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build --output-on-failure --build-config Release
```

Optional: `clang-format --dry-run --Werror src/*.cpp include/portal_cod4x/*.h tests/*.cpp`

## Terraform boundary

`terraform/` (single root) provisions only this workload's build-artifact storage account + container + RBAC. It reads remote state from `platform-workloads` and `portal-environments` (managed identities only) — it never creates, owns, or copies `portal-environments` resources (Key Vault, APIM, managed identities).

```pwsh
terraform -chdir=terraform fmt -check -recursive
```

Never run backend initialization, planning, apply, or destroy locally. [PR Verify](docs/development-workflows.md#pr-verify) may automatically initialize the backend and plan development under OIDC after a non-draft source build. Do not request `run-prd-plan` without explicit user approval. Adding it runs PR Controls to verify the current merge's source build and request only a production plan; neither a label run nor a push build replaces source validation. The plan rechecks the open PR, label, head and tested merge first; retry only with **Re-run all jobs** on PR Controls. The `terraform-toolchain.yml` workflow may run `init -backend=false -lockfile=readonly` and `validate` on PRs and main without Azure credentials, state access, or planning. Other backend operations remain limited to the approved deployment, destroy, and release workflows.

## Artifact ownership

CI builds Linux (`.so`) / Windows (`.dll`) binaries and uploads them as GitHub Actions artifacts on qualifying pushes and non-draft PR source builds, not label events. The release version workflow runs on qualifying main-branch changes or manual dispatch; after it succeeds, `release-publish-plugin.yml` publishes tagged artifacts to the Terraform-provisioned Azure Blob container (`releases/<tag>/<os>/x86/...`) and creates a GitHub Release. Follow the user's PR, checks, review, merge, and release-monitoring workflow; trigger a release manually only when approved. Installing the artifact on a game server host is out of scope for this repo.

## Do NOT

- ❌ Hard-code runtime secrets; config is cvar/env/local-JSON only (`docs/plugin-settings-rollout.md`).
- ❌ Create or modify `portal-environments` resources/config from this repo — read-only remote state consumption only.
- ❌ Run backend initialization, planning, apply, or destroy locally, trigger deploy/destroy workflow runs, or request a production plan without explicit user approval.
- ❌ Change workflow schedules, Terraform resource naming, or role-assignment scopes without the task explicitly calling for it.
