#!/usr/bin/env bash
set -euo pipefail

repo_root=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)

prefix=${PREFIX:-"$repo_root/.deps/quotient-deps/usr"}
build_root=${BUILD_ROOT:-"$repo_root/.deps/matrix-deps-build"}
qt_prefix=${QT_PREFIX:-}
extra_cmake_prefix_path=${EXTRA_CMAKE_PREFIX_PATH:-}
jobs=${JOBS:-$(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)}
quotient_shared=ON

if [[ "$(uname -s)" == MINGW* || "$(uname -s)" == MSYS* || "$(uname -s)" == CYGWIN* ]]; then
  # Native CMake/MSVC tools expect Windows-style drive paths; Git Bash provides cygpath.
  prefix=$(cygpath -m "$prefix")
  build_root=$(cygpath -m "$build_root")
  if [[ -n "$qt_prefix" ]]; then
    qt_prefix=$(cygpath -m "$qt_prefix")
  fi
  if [[ -n "$extra_cmake_prefix_path" ]]; then
    extra_cmake_prefix_path=$(cygpath -m "$extra_cmake_prefix_path")
  fi
  # libQuotient's Windows shared build is not supported upstream; its Windows CI and
  # README use static linking. Shared works on Linux/macOS.
  quotient_shared=OFF
fi

ecm_version=${ECM_VERSION:-v6.32.0}
corrosion_version=${CORROSION_VERSION:-v0.6.1}
qtkeychain_version=${QTKEYCHAIN_VERSION:-0.16.0}
quotient_version=${QUOTIENT_VERSION:-0.10-beta1}

ecm_repo=${ECM_REPO:-https://invent.kde.org/frameworks/extra-cmake-modules.git}
corrosion_repo=${CORROSION_REPO:-https://github.com/corrosion-rs/corrosion.git}
qtkeychain_repo=${QTKEYCHAIN_REPO:-https://github.com/frankosterfeld/qtkeychain.git}
quotient_repo=${QUOTIENT_REPO:-https://github.com/quotient-im/libQuotient.git}

usage() {
  cat <<'EOF'
Usage: scripts/bootstrap-libquotient.sh

Builds and installs the pinned Matrix chat build dependencies into a local prefix:
ECM, Corrosion, QtKeychain and libQuotient 0.10-beta1 (including the Rust crypto library).

System prerequisites: CMake, Ninja, git, a C++23 compiler, Rust (cargo/rustc),
pkg-config, SQLite3 and OpenSSL development packages, and Qt 6.8+ with Core,
Gui, Network, Sql, Test and Qml. Qt 6.10+ additionally needs the Qt Core private
headers (Qt6CorePrivate).

libQuotient is built shared on Linux/macOS and static on Windows (its Windows
shared-library build is not supported upstream).

Environment:
  PREFIX       install prefix (default: <repo>/.deps/quotient-deps/usr)
  BUILD_ROOT   source/build tree (default: <repo>/.deps/matrix-deps-build)
  QT_PREFIX    Qt installation prefix (optional; otherwise CMake system discovery)
  EXTRA_CMAKE_PREFIX_PATH
               additional CMake prefix for dependencies, e.g. the vcpkg installed tree
               (use this on Windows/macOS where SQLite and OpenSSL come from vcpkg)
  JOBS         parallel build jobs (default: nproc)
  CARGO_HOME   Rust Cargo home; must be writable and able to fetch crates.io dependencies
  ECM_VERSION / CORROSION_VERSION / QTKEYCHAIN_VERSION / QUOTIENT_VERSION
               override pinned tags for local experiments
  ECM_REPO / CORROSION_REPO / QTKEYCHAIN_REPO / QUOTIENT_REPO
               override source repositories
EOF
}

if [[ "${1:-}" == "-h" || "${1:-}" == "--help" ]]; then
  usage
  exit 0
fi

require_command() {
  if ! command -v "$1" >/dev/null 2>&1; then
    printf >&2 'Required command not found: %s\n' "$1"
    exit 2
  fi
}

for command_name in cmake ninja git cargo rustc pkg-config; do
  require_command "$command_name"
done

if ! pkg-config --exists sqlite3; then
  printf >&2 'SQLite3 development package is missing (pkg-config module sqlite3).\n'
  exit 2
fi

if ! pkg-config --exists openssl; then
  printf >&2 'OpenSSL development package is missing (pkg-config module openssl).\n'
  exit 2
fi

qt_version=unknown
if [[ -n "$qt_prefix" && -x "$qt_prefix/bin/qmake6" ]]; then
  qt_version=$("$qt_prefix/bin/qmake6" -query QT_VERSION)
elif [[ -n "$qt_prefix" && -x "$qt_prefix/bin/qmake6.exe" ]]; then
  qt_version=$("$qt_prefix/bin/qmake6.exe" -query QT_VERSION)
elif [[ -n "$qt_prefix" && -x "$qt_prefix/bin/qmake" ]]; then
  qt_version=$("$qt_prefix/bin/qmake" -query QT_VERSION)
elif [[ -n "$qt_prefix" && -x "$qt_prefix/bin/qmake.exe" ]]; then
  qt_version=$("$qt_prefix/bin/qmake.exe" -query QT_VERSION)
elif command -v qmake6 >/dev/null 2>&1; then
  qt_version=$(qmake6 -query QT_VERSION)
fi

cmake_prefix_path="$prefix"
if [[ -n "$qt_prefix" ]]; then
  cmake_prefix_path="$cmake_prefix_path;$qt_prefix"
fi
if [[ -n "$extra_cmake_prefix_path" ]]; then
  cmake_prefix_path="$cmake_prefix_path;$extra_cmake_prefix_path"
fi

marker="$prefix/.matrix-deps-version"
marker_content="ecm=$ecm_version;corrosion=$corrosion_version;qtkeychain=$qtkeychain_version;libquotient=$quotient_version;quotient_shared=$quotient_shared;qt=$qt_version;qt_prefix=${qt_prefix:-system};deps_prefix=${extra_cmake_prefix_path:-system}"

mkdir -p "$prefix" "$build_root"

if [[ -f "$marker" ]]; then
  existing_marker=$(cat "$marker" 2>/dev/null || true)
  if [[ "$existing_marker" == "$marker_content" ]] &&
    [[ -n "$(find "$prefix" -type f -path '*/cmake/QuotientQt6/QuotientQt6Config.cmake' -print -quit)" ]]; then
    echo "libQuotient dependencies already installed in $prefix"
    exit 0
  fi
  if [[ "$existing_marker" != "$marker_content" ]]; then
    printf >&2 'Error: %s contains a different dependency set.\n' "$prefix"
    printf >&2 'Remove %s and %s, then run this script again.\n' "$prefix" "$build_root"
    exit 1
  fi
fi

src_root="$build_root/src"
mkdir -p "$src_root"

fetch_dependency() {
  local directory=$1
  local repository=$2
  local tag=$3

  if [[ ! -d "$directory/.git" ]]; then
    git clone --depth 1 --branch "$tag" "$repository" "$directory"
    return
  fi

  if [[ "$(git -C "$directory" describe --tags --exact-match 2>/dev/null || true)" == "$tag" ]]; then
    return
  fi

  git -C "$directory" fetch --depth 1 origin "refs/tags/$tag:refs/tags/$tag" >/dev/null 2>&1 || true
  if ! git -C "$directory" checkout --detach "$tag" >/dev/null 2>&1; then
    git -C "$directory" fetch --tags origin
    git -C "$directory" checkout --detach "$tag"
  fi
}

build_component() {
  local name=$1
  local source_dir=$2
  local build_dir=$3
  shift 3

  printf '\n== Building %s ==\n' "$name"
  local extra_cmake_args=()
  if [[ "$(uname -s)" == "Darwin" ]]; then
    # Keep the installed dylibs relocatable for the macOS app bundle; macdeployqt
    # resolves their Qt frameworks and the CppWiki QtKeychain install supplies the
    # shared leaf name.
    extra_cmake_args+=(-DCMAKE_INSTALL_NAME_DIR=@rpath -DCMAKE_MACOSX_RPATH=ON)
  fi
  cmake -S "$source_dir" -B "$build_dir" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$prefix" \
    -DCMAKE_PREFIX_PATH="$cmake_prefix_path" \
    -DBUILD_TESTING=OFF \
    "${extra_cmake_args[@]}" \
    "$@"
  cmake --build "$build_dir" --parallel "$jobs"
  cmake --install "$build_dir"
}

ecm_src="$src_root/extra-cmake-modules"
ecm_build="$build_root/extra-cmake-modules"
fetch_dependency "$ecm_src" "$ecm_repo" "$ecm_version"
build_component "Extra CMake Modules" "$ecm_src" "$ecm_build" \
  -DBUILD_HTML_DOCS=OFF \
  -DBUILD_MAN_DOCS=OFF \
  -DBUILD_QTHELP_DOCS=OFF

corrosion_src="$src_root/corrosion"
corrosion_build="$build_root/corrosion"
fetch_dependency "$corrosion_src" "$corrosion_repo" "$corrosion_version"
build_component "Corrosion" "$corrosion_src" "$corrosion_build" \
  -DCORROSION_BUILD_TESTS=OFF

qtkeychain_src="$src_root/qtkeychain"
qtkeychain_build="$build_root/qtkeychain"
fetch_dependency "$qtkeychain_src" "$qtkeychain_repo" "$qtkeychain_version"
libsecret_support=OFF
if [[ "$(uname -s)" == "Linux" ]]; then
  libsecret_support=ON
fi
build_component "QtKeychain" "$qtkeychain_src" "$qtkeychain_build" \
  -DBUILD_WITH_QT6=ON \
  -DBUILD_TEST_APPLICATION=OFF \
  -DBUILD_TRANSLATIONS=OFF \
  -DLIBSECRET_SUPPORT="$libsecret_support"

quotient_src="$src_root/libQuotient"
quotient_build="$build_root/libQuotient"
fetch_dependency "$quotient_src" "$quotient_repo" "$quotient_version"
build_component "libQuotient" "$quotient_src" "$quotient_build" \
  -DBUILD_SHARED_LIBS="$quotient_shared"

printf '%s\n' "$marker_content" > "$marker"
echo
echo "Installed Matrix dependencies in $prefix"
