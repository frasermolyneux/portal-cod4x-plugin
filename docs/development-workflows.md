# Development Workflows

## Prerequisites (Windows)

Local builds require a C++ toolchain and CMake. Install both with winget:

```pwsh
# CMake (provides cmake + ctest on PATH)
winget install --id Kitware.CMake --source winget --accept-source-agreements --accept-package-agreements --silent

# Visual Studio Build Tools 2022 with the C++ workload (provides the MSVC compiler)
winget install --id Microsoft.VisualStudio.2022.BuildTools --source winget --accept-source-agreements --accept-package-agreements --override "--quiet --wait --norestart --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
```

| Dependency                                    | winget id                                | Provides                              |
| --------------------------------------------- | ---------------------------------------- | ------------------------------------- |
| CMake                                         | `Kitware.CMake`                          | `cmake`, `ctest`                      |
| Visual Studio Build Tools 2022 (C++ workload) | `Microsoft.VisualStudio.2022.BuildTools` | MSVC C++ compiler (`cl`), Windows SDK |

Notes:

- After installing, open a new terminal so the updated `PATH` is picked up. CMake's `project()` step needs a working C++ compiler — without the Build Tools, configure fails with `CMAKE_CXX_COMPILER not set`.
- Do not create an empty `cmake/` directory in the repo root. A folder named `cmake` shadows the `cmake` command in `process`-type VS Code tasks, producing `Path to shell executable ...\cmake does not exist`.

## Local validation

```pwsh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build --output-on-failure --build-config Release
```

## CI workflows

- `build-and-test.yml` runs for `feature/**`, `bugfix/**`, and `hotfix/**` pushes. Its `build-and-test-push` check does not validate a PR merge.
- [PR Verify and PR Controls](#pr-verify) separate source validation from production plan requests on PRs targeting `main`.
- `codequality.yml` runs scheduled Monday scans, push-to-main scans, and PR dependency review.
- `dependabot-automerge.yml` applies org policy and auto-merges safe Dependabot updates.

### PR Verify

`pr-verify.yml` owns source validation. Its run name records the PR number, source event and
tested merge SHA. `pr-controls.yml` handles label additions separately so that even a skipped
label run cannot replace the required `build-and-test` check or cancel pending validation.

| Event | Work |
| --- | --- |
| Non-draft `opened`, `synchronize`, `reopened`, `ready_for_review` | Run `build-and-test`. On success build and upload Linux and Windows x86 artifacts, plan Development unless `deploy-dev` is present, and plan Production for a same-repository PR carrying `run-prd-plan`. |
| Add `run-prd-plan` to a non-draft, same-repository PR | PR Controls verifies the latest non-draft source `build-and-test` for the exact PR head and tested merge, then calls PR Verify for the Production plan only on success. No rebuild, artifact upload or Development plan. |
| Other label added (even with `run-prd-plan` present), draft, or label added to a fork PR | No work in either workflow. `deploy-dev` is not a deployment trigger. |
| Any label removed | Neither workflow runs. A queued or retried Production plan that has not yet started Terraform fails closed once `run-prd-plan` is gone; removal does not cancel a plan already running. |

Request `run-prd-plan` only with explicit user approval. Only the latest source run for the
current head and tested merge counts: a missing, superseded, skipped, cancelled or failed build
is not a pass. The pinned `verify-pr-validation` action reads run and job metadata with
`actions: read` only, without checkout or cloud access, and waits up to 15 minutes for an
in-flight source run before failing closed. If `main` has moved since that run, the tested merge
differs and verification fails; update the branch so PR Verify revalidates, then re-add the
approved label. A label run is not evidence of source validation. Neither workflow applies
Terraform or publishes a plugin release.

After entering the Production slot and before planning, the Production job rechecks through the
GitHub API that the PR is still open and non-draft, still carries `run-prd-plan`, and still has
the same head and tested merge. It fails closed if any of these changed or the PR cannot be read.
Partial re-runs reuse earlier job results, so a label-requested plan also requires verification
from the same PR Controls attempt. To retry one, use **Re-run all jobs** on the PR Controls run;
re-running only the failed or plan jobs fails before planning.
