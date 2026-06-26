#!/bin/sh
# Grove source-build dependencies for Linux.
#
# This is intentionally the repository's only shell program. It must be usable
# before Ruby exists, because Ruby runs the remaining build and installation
# helpers. It is POSIX sh: no Bash arrays, no process substitution and no
# shell-specific syntax are required.
#
# What this program does, in order:
#   1. reads /etc/os-release as plain text, without sourcing or evaluating it;
#   2. identifies a supported distribution family and its package manager;
#   3. checks the commands needed by both Make and Ninja build paths;
#   4. prints the static package set and exact package-manager plan;
#   5. asks for explicit confirmation before changing the system;
#   6. rechecks the commands after package installation.
#
# Required commands:
#   ruby  cmake  make  ninja  cc  c++
#
# Security boundary:
#   - No remote script is fetched or executed.
#   - No repository, signing key, PPA, or third-party source is added.
#   - No `eval` is used, and /etc/os-release is never sourced.
#   - The only downloads are normal distribution packages after confirmation.
#   - Unknown distributions are never modified. They receive package guidance
#     only, even if a familiar package-manager binary happens to be in PATH.
#
# Usage:
#   ./dependencies.sh          # audit, then ask before installing missing tools
#   ./dependencies.sh --check  # audit only; never modify the system
#   ./dependencies.sh --yes    # authorize package installation noninteractively
#   ./dependencies.sh --help
#
# Exit status:
#   0  every required command is present after the audit or installation
#   1  commands are missing, installation was declined, or distro is unknown
#   2  invalid arguments or a recognized distro without its expected manager

set -eu

PROGRAM=${0##*/}
MODE=interactive
ASSUME_YES=false
OS_RELEASE_FILE=${GROVE_OS_RELEASE:-/etc/os-release}

say() {
    printf '%s\n' "$*"
}

warn() {
    printf '%s\n' "$*" >&2
}

die() {
    warn "$PROGRAM: $*"
    exit 2
}

usage() {
    cat <<'EOF'
Usage: ./dependencies.sh [--check] [--yes]

Checks the Linux source-build requirements for Grove:
  ruby, cmake, make, ninja, cc, c++

--check  Report missing commands and exit without changing the system.
--yes    Install missing packages without the interactive confirmation prompt.
--help   Print this help.

Unknown distributions are never changed automatically. The script prints the
required packages so they can be installed with the local package manager.
EOF
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --check|--no-install)
            MODE=check
            ;;
        --yes)
            ASSUME_YES=true
            ;;
        --help|-h)
            usage
            exit 0
            ;;
        *)
            die "unknown option: $1 (run ./$PROGRAM --help)"
            ;;
    esac
    shift
done

# command -v is specified by POSIX and avoids parsing `which` output.
has_command() {
    command -v "$1" >/dev/null 2>&1
}

# Read an os-release value without turning the file into executable shell input.
# The requested keys are fixed literals below, so the sed expression never uses
# user-controlled regular-expression data.
read_os_release_value() {
    key=$1
    [ -r "$OS_RELEASE_FILE" ] || return 0
    sed -n "s/^${key}=//p" "$OS_RELEASE_FILE" | sed -n '1p' | sed -e 's/^"//' -e 's/"$//'
}

OS_ID=$(read_os_release_value ID)
OS_LIKE=$(read_os_release_value ID_LIKE)
OS_NAME=$(read_os_release_value PRETTY_NAME)
[ -n "$OS_NAME" ] || OS_NAME=${OS_ID:-unknown}

# Select the package-manager family from distro identity, not merely from PATH.
# An unfamiliar system can ship apt-get or pacman for compatibility; that alone
# is not enough evidence that Grove should make package-manager changes there.
FAMILY=unknown
PM=
case " $OS_ID $OS_LIKE " in
    *" arch "*|*" manjaro "*|*" endeavouros "*)
        FAMILY=arch
        PM=pacman
        ;;
    *" debian "*|*" ubuntu "*|*" linuxmint "*|*" pop "*)
        FAMILY=debian
        PM=apt-get
        ;;
    *" fedora "*|*" rhel "*|*" rocky "*|*" almalinux "*|*" centos "*)
        FAMILY=fedora
        PM=dnf
        ;;
    *" opensuse "*|*" sles "*|*" suse "*)
        FAMILY=suse
        PM=zypper
        ;;
    *" alpine "*)
        FAMILY=alpine
        PM=apk
        ;;
    *" void "*)
        FAMILY=void
        PM=xbps-install
        ;;
    *" gentoo "*)
        FAMILY=gentoo
        PM=emerge
        ;;
esac

MISSING=

# CMake's top-level project requires 3.25. Parsing only major/minor components
# keeps this POSIX-shell check simple and accepts normal patch suffixes such as
# 3.25.1. A package-manager recheck after installation remains authoritative.
cmake_version_at_least() {
    actual=$1
    required_major=3
    required_minor=25

    actual_major=${actual%%.*}
    actual_tail=${actual#*.}
    if [ "$actual_tail" = "$actual" ]; then
        actual_minor=0
    else
        actual_minor=${actual_tail%%.*}
    fi

    case "$actual_major:$actual_minor" in
        *[!0-9:]*|:*) return 1 ;;
    esac

    [ "$actual_major" -gt "$required_major" ] || {
        [ "$actual_major" -eq "$required_major" ] && [ "$actual_minor" -ge "$required_minor" ]
    }
}

check_required_command() {
    command_name=$1
    if has_command "$command_name"; then
        say "found:   $command_name ($(command -v "$command_name"))"
    else
        warn "missing: $command_name"
        MISSING="${MISSING}${MISSING:+ }${command_name}"
    fi
}

say "Grove dependency audit"
say "distribution: $OS_NAME"

# Package-manager availability is reported even when the build requirements are
# already installed. The manager is not itself a compiler dependency, but this
# confirms whether the automatic installation path would be usable later.
PM_AVAILABLE=false
if [ "$FAMILY" = unknown ]; then
    say "package manager: unknown (automatic installation disabled)"
elif has_command "$PM"; then
    PM_AVAILABLE=true
    say "package manager: $PM ($(command -v "$PM"))"
else
    warn "package manager: $PM (not found in PATH)"
fi

check_required_command ruby
check_required_command cmake
if has_command cmake; then
    CMAKE_VERSION=$(cmake --version | sed -n '1s/^cmake version //p')
    if cmake_version_at_least "$CMAKE_VERSION"; then
        say "cmake:   version $CMAKE_VERSION (requires 3.25+)"
    else
        warn "unsupported: cmake ${CMAKE_VERSION:-unknown} (requires 3.25 or newer)"
        MISSING="${MISSING}${MISSING:+ }cmake>=3.25"
    fi
fi
check_required_command make
check_required_command ninja
check_required_command cc
check_required_command c++

if [ -z "$MISSING" ]; then
    say "status: ready"
    exit 0
fi

say ""
warn "missing required commands: $MISSING"

# The package names are static for each family. They are not assembled from PATH,
# os-release, the current directory, or command-line input.
package_hint() {
    case "$FAMILY" in
        arch)    say "packages: ruby cmake make ninja gcc" ;;
        debian)  say "packages: ruby cmake make ninja-build build-essential" ;;
        fedora)  say "packages: ruby cmake make ninja-build gcc gcc-c++" ;;
        suse)    say "packages: ruby cmake make ninja gcc gcc-c++" ;;
        alpine)  say "packages: ruby cmake make ninja build-base" ;;
        void)    say "packages: ruby cmake make ninja base-devel" ;;
        gentoo)  say "packages: dev-lang/ruby dev-build/cmake dev-build/ninja sys-devel/make sys-devel/gcc" ;;
        *)       say "packages: Ruby, CMake, GNU Make, Ninja, a C compiler, and a C++17 compiler" ;;
    esac
}

# Show the exact plan before consent. These lines mirror install_packages below;
# the actual invocation may omit `sudo` when the caller is already root.
print_install_plan() {
    case "$FAMILY" in
        arch)
            say "plan: pacman -S --needed -- ruby cmake make ninja gcc"
            ;;
        debian)
            say "plan: apt-get update"
            say "plan: apt-get install -y -- ruby cmake make ninja-build build-essential"
            ;;
        fedora)
            say "plan: dnf install -y ruby cmake make ninja-build gcc gcc-c++"
            ;;
        suse)
            say "plan: zypper --non-interactive install ruby cmake make ninja gcc gcc-c++"
            ;;
        alpine)
            say "plan: apk add ruby cmake make ninja build-base"
            ;;
        void)
            say "plan: xbps-install -Sy ruby cmake make ninja base-devel"
            ;;
        gentoo)
            say "plan: emerge --ask dev-lang/ruby dev-build/cmake dev-build/ninja sys-devel/make sys-devel/gcc"
            ;;
    esac
}

if [ "$FAMILY" = unknown ]; then
    warn "distribution is not in Grove's automatic installer table. Nothing was changed."
    package_hint
    warn "Install those requirements with your distribution's package manager, then rerun ./$PROGRAM --check."
    exit 1
fi

package_hint
print_install_plan

if [ "$PM_AVAILABLE" = false ]; then
    warn "recognized distribution family '$FAMILY', but '$PM' was not found in PATH. Nothing was changed."
    warn "Install the packages above with the package manager available on this system, then rerun ./$PROGRAM --check."
    exit 2
fi

if [ "$MODE" = check ]; then
    warn "status: missing dependencies (check-only mode made no changes)"
    exit 1
fi

# Lack of a terminal is never treated as consent. Automated environments must
# pass --yes explicitly; interactive use defaults to no.
if [ "$ASSUME_YES" = false ]; then
    if [ ! -t 0 ]; then
        warn "no interactive terminal; rerun with --yes to authorize installation, or install the listed packages manually"
        exit 1
    fi
    printf 'Install the listed packages with %s? [y/N] ' "$PM"
    IFS= read -r answer || answer=
    case "$answer" in
        y|Y|yes|YES|Yes)
            ;;
        *)
            warn "installation declined; no system changes were made"
            exit 1
            ;;
    esac
fi

# Elevation is delayed until after both the static package plan and confirmation.
# `sudo ./dependencies.sh` works, but ordinary execution is preferred: sudo is
# used only around the package-manager command when administrator rights are
# actually needed.
run_as_root() {
    if [ "$(id -u)" -eq 0 ]; then
        "$@"
    elif has_command sudo; then
        sudo "$@"
    else
        warn "administrator privileges are required to install packages, but sudo is not available"
        exit 1
    fi
}

install_packages() {
    case "$FAMILY" in
        arch)
            run_as_root pacman -S --needed -- ruby cmake make ninja gcc
            ;;
        debian)
            # `apt-get update` refreshes package metadata only. It does not run
            # an OS upgrade; installation below is limited to the listed tools.
            run_as_root apt-get update
            run_as_root apt-get install -y -- ruby cmake make ninja-build build-essential
            ;;
        fedora)
            run_as_root dnf install -y ruby cmake make ninja-build gcc gcc-c++
            ;;
        suse)
            run_as_root zypper --non-interactive install ruby cmake make ninja gcc gcc-c++
            ;;
        alpine)
            run_as_root apk add ruby cmake make ninja build-base
            ;;
        void)
            run_as_root xbps-install -Sy ruby cmake make ninja base-devel
            ;;
        gentoo)
            # emerge resolves the complete dependency graph itself. --ask keeps
            # Gentoo's final package list visible even when this script used --yes.
            run_as_root emerge --ask dev-lang/ruby dev-build/cmake dev-build/ninja sys-devel/make sys-devel/gcc
            ;;
        *)
            die "internal error: no installer for family '$FAMILY'"
            ;;
    esac
}

say "installing missing build requirements"
install_packages

# Prove that the selected packages exposed all required commands. The recursive
# --check invocation cannot install anything because check mode exits first.
exec "$0" --check
