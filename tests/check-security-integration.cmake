# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# openi2pd: check security integration.
#
# Compile-free contract for the GitHub security policy, private reporting
# entry points, Dependabot configuration, manual dependency-review workflow
# and local secret-hygiene ignore rules. It never invokes a compiler, a
# workflow, a package manager or a project binary.
#

cmake_policy(SET CMP0012 NEW)
# Preserve empty newline-split elements so list(FIND) works identically
# under the project's CMake floor without developer warnings.
cmake_policy(SET CMP0007 NEW)

if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()

function(read_required path out_var)
  if(NOT EXISTS "${path}")
    message(FATAL_ERROR "Missing security integration file: ${path}")
  endif()
  file(READ "${path}" contents)
  set(${out_var} "${contents}" PARENT_SCOPE)
endfunction()

function(assert_present text needle description)
  string(FIND "${text}" "${needle}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "${description}: missing '${needle}'")
  endif()
endfunction()

function(assert_absent text needle description)
  string(FIND "${text}" "${needle}" position)
  if(NOT position EQUAL -1)
    message(FATAL_ERROR "${description}: unexpected '${needle}'")
  endif()
endfunction()

include("${PROJECT_ROOT}/build/cmake_modules/Version.cmake")
set_version("${PROJECT_ROOT}/libi2pd/version.h" _product_version)

read_required("${PROJECT_ROOT}/.github/SECURITY.md" security_policy)
foreach(needle IN ITEMS
    "## Supported versions"
    "## Reporting a vulnerability"
    "## Coordinated disclosure"
    "https://github.com/daviduhden/openi2pd/security/advisories/new"
    "https://github.com/daviduhden/openi2pd/security/advisories"
    "docs/security/vulnerability-management.md"
    "docs/security/github-security.md")
  assert_present("${security_policy}" "${needle}" "security policy")
endforeach()
assert_present("${security_policy}" "${_product_version}" "security policy version")
read_required("${PROJECT_ROOT}/SECURITY.md" root_security_policy)
assert_present("${root_security_policy}" "${_product_version}" "root security policy version")

read_required("${PROJECT_ROOT}/.github/ISSUE_TEMPLATE/config.yml" issue_config)
assert_present("${issue_config}" "blank_issues_enabled: true"
  "issue configuration keeps ordinary issues")
assert_present("${issue_config}"
  "https://github.com/daviduhden/openi2pd/security/advisories/new"
  "issue configuration private reporting link")

read_required("${PROJECT_ROOT}/.github/dependabot.yml" dependabot)
foreach(needle IN ITEMS
    "version: 2"
    "package-ecosystem: \"github-actions\""
    "directories:\n      - \"/\"\n      - \"/.github/actions/*\""
    "package-ecosystem: \"gradle\""
    "directory: \"/android\""
    "package-ecosystem: \"docker\""
    "directory: \"/contrib/docker\""
    "package-ecosystem: \"vcpkg\""
    "directory: \"/contrib/ci/android\""
    "groups:"
    "update-types:")
  assert_present("${dependabot}" "${needle}" "Dependabot configuration")
endforeach()
assert_absent("${dependabot}" "open-pull-requests-limit: 0"
  "Dependabot configuration must not disable version update PRs")
assert_absent("${dependabot}" "ignore:"
  "Dependabot configuration must not hide updates without review")

read_required("${PROJECT_ROOT}/contrib/ci/android/vcpkg.json" vcpkg_manifest)
string(REGEX MATCH "\"builtin-baseline\"[ \t]*:[ \t]*\"([0-9a-f][0-9a-f]*)\""
  baseline_match "${vcpkg_manifest}")
set(vcpkg_baseline "${CMAKE_MATCH_1}")
read_required("${PROJECT_ROOT}/.github/workflows/build-android.yml" android_workflow)
string(REGEX MATCH "VCPKG_COMMIT: \"([0-9a-f][0-9a-f]*)\""
  workflow_match "${android_workflow}")
set(vcpkg_workflow_commit "${CMAKE_MATCH_1}")
if(NOT vcpkg_baseline OR NOT vcpkg_workflow_commit)
  message(FATAL_ERROR
    "vcpkg builtin-baseline and build-android.yml VCPKG_COMMIT must be hex pins")
endif()
if(NOT vcpkg_baseline STREQUAL vcpkg_workflow_commit)
  message(FATAL_ERROR
    "vcpkg builtin-baseline (${vcpkg_baseline}) does not match build-android.yml VCPKG_COMMIT (${vcpkg_workflow_commit})")
endif()
string(REGEX MATCHALL "ref: \\$\\{\\{ env\\.VCPKG_COMMIT \\}\\}"
  vcpkg_refs "${android_workflow}")
list(LENGTH vcpkg_refs vcpkg_ref_count)
if(NOT vcpkg_ref_count EQUAL 2)
  message(FATAL_ERROR
    "build-android.yml must use env.VCPKG_COMMIT for both vcpkg checkout refs")
endif()

read_required("${PROJECT_ROOT}/.github/workflows/security.yml" security_workflow)
assert_present("${security_workflow}" "workflow_dispatch:" "security workflow trigger")
assert_present("${security_workflow}" "base-ref:" "dependency review base input")
assert_present("${security_workflow}" "head-ref:" "dependency review head input")
assert_present("${security_workflow}" "license-check: false"
  "dependency review must not impose an undefined license policy")
assert_present("${security_workflow}" "fail-on-severity: high"
  "dependency review severity threshold")
foreach(needle IN ITEMS
    "Resolve review revision inputs to full commit SHAs"
    "id: review_refs"
    "git check-ref-format --allow-onelevel"
    "git rev-parse --verify --quiet"
    "fetch --no-tags --depth=1 origin"
    "40-character lowercase SHA"
    "ambiguous git ref"
    "does not resolve to a commit"
    "GITHUB_OUTPUT")
  assert_present("${security_workflow}" "${needle}"
    "security workflow must validate and resolve review refs")
endforeach()
assert_present("${security_workflow}"
  [=[base-ref: ${{ steps.review_refs.outputs.base_sha }}]=]
  "dependency review base input must use the resolved full SHA")
assert_present("${security_workflow}"
  [=[head-ref: ${{ steps.review_refs.outputs.head_sha }}]=]
  "dependency review head input must use the resolved full SHA")
assert_absent("${security_workflow}" [=[base-ref: ${{ inputs.base_ref }}]=]
  "dependency review must not pass a raw base_ref input to the action")
assert_absent("${security_workflow}" [=[head-ref: ${{ inputs.head_ref }}]=]
  "dependency review must not pass a raw head_ref input to the action")
foreach(needle IN ITEMS
    "sbom:"
    "dependency-graph/sbom/generate-report"
    "sbom_url"
    "spdxVersion"
    "openi2pd-sbom.spdx.json"
    "name: spdx-sbom"
    "retention-days: 7")
  assert_present("${security_workflow}" "${needle}"
    "manual SBOM export workflow")
endforeach()
string(REGEX MATCH
  "uses: actions/dependency-review-action@[0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f][0-9a-f]"
  pinned_action "${security_workflow}")
if(NOT pinned_action)
  message(FATAL_ERROR
    "dependency-review action must be pinned to a full 40-hex commit SHA")
endif()

foreach(ignore_file IN ITEMS ".gitignore" ".dockerignore")
  read_required("${PROJECT_ROOT}/${ignore_file}" ignore_text)
  string(REPLACE "\r\n" "\n" ignore_text "${ignore_text}")
  string(REPLACE "\n" ";" ignore_lines "${ignore_text}")
  foreach(pattern IN ITEMS "*.key" "*.pem" "*.p12" ".env" ".env.*")
    list(FIND ignore_lines "${pattern}" ignored_index)
    if(ignored_index EQUAL -1)
      message(FATAL_ERROR
        "${ignore_file}: missing local secret pattern '${pattern}'")
    endif()
  endforeach()
endforeach()

read_required("${PROJECT_ROOT}/docs/mkdocs.yml" docs_nav)
foreach(page IN ITEMS
    "security/vulnerability-management.md"
    "security/github-security.md")
  assert_present("${docs_nav}" "${page}" "security documentation navigation")
endforeach()
read_required("${PROJECT_ROOT}/docs/security/vulnerability-management.md"
  vulnerability_docs)
foreach(needle IN ITEMS
    "## Private reporting channel"
    "GitHub Private Vulnerability Reporting is the preferred channel"
    "https://github.com/daviduhden/openi2pd/security/advisories/new"
    "## Triage and private repair"
    "Do not copy a private report into a public issue"
    "## Advisory contents and version alignment"
    "a product version in `libi2pd/version.h` or a changelog entry is not a"
    "## Publishing an advisory and requesting a CVE"
    "## Sensitive-data handling"
    "do not claim a historical tag was fixed"
    "never write credentials into tracked files")
  assert_present("${vulnerability_docs}" "${needle}"
    "vulnerability management documentation contract")
endforeach()
read_required("${PROJECT_ROOT}/docs/security/github-security.md"
  github_security_docs)
foreach(needle IN ITEMS
    "CodeQL default setup"
    "Administrator actions"
    "generate-report"
    "sha_pinning_required: true"
    "non_fast_forward"
    "`actions`, `c-cpp`, `go`, `java-kotlin` and `ruby`"
    "51494472215"
    "JavaScript/TypeScript"
    "javascript-typescript"
    "cancelled runs"
    "24 assets"
    "79cf34a95"
    "a5361a4e0afafcd8ea3b89a0c8edd15f6bb6783b"
    "CodeQL-only")
  assert_present("${github_security_docs}" "${needle}"
    "GitHub security documentation contract")
endforeach()
assert_present("${github_security_docs}" "v${_product_version}"
  "GitHub security documentation records the current release tag")

read_required("${PROJECT_ROOT}/docs/ci.md" ci_docs)
assert_present("${ci_docs}" "security.yml"
  "CI policy indexes the manual security workflow")
read_required("${PROJECT_ROOT}/.agents/skills/openi2pd-ci/references/ci-matrix.md"
  ci_matrix)
assert_present("${ci_matrix}" "security.yml"
  "CI skill index covers the manual security workflow")

message(STATUS
  "security-integration-static: policy, reporting, Dependabot, workflow and ignore contracts agree")
