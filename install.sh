#!/usr/bin/env bash
# Installs Oma3dprint for the current user: https://github.com/NostraJames/oma3dprint
#
#   curl -fsSL https://raw.githubusercontent.com/NostraJames/oma3dprint/main/install.sh | bash
#
# Read it before you run it:
#
#   curl -fsSL https://raw.githubusercontent.com/NostraJames/oma3dprint/main/install.sh | less
#
# What it does, and nothing more:
#   1. Installs the build tools and Qt packages that are missing, with
#      `sudo pacman -S --needed` (it shows the list and pacman asks first).
#   2. Downloads the latest tagged release of Oma3dprint's source from GitHub into
#      ~/.cache/oma3dprint/src, builds it, and installs it into ~/.local
#      (the program, its launcher entry and icon). No root for this part.
#   3. Offers, and only offers, to install OrcaSlicer, which it slices with.
#
# Options:
#   --uninstall   Remove what the install put in place (keeps your settings).
#   --purge       With --uninstall, also remove ~/.config/oma3dprint.
#   --yes         Answer yes to every question (for unattended installs).
#
# Environment:
#   OMA3DPRINT_VERSION  A tag or branch to install instead of the latest release.
#   OMA3DPRINT_SOURCE   A local checkout to build instead of downloading one.
#
# Everything is inside main(), which runs on the last line: if the download
# is cut short, nothing runs at all.

set -euo pipefail

main() {
    local app=oma3dprint
    local repo="https://github.com/NostraJames/oma3dprint"
    local prefix="$HOME/.local"
    local cache="${XDG_CACHE_HOME:-$HOME/.cache}/$app"
    local src="$cache/src"
    local deps=(base-devel cmake git qt6-base qt6-declarative qt6-quick3d qt6-shadertools
                qt6-svg qt6-wayland curl libarchive)

    local uninstall=0 purge=0
    ASSUME_YES=0
    for arg in "$@"; do
        case "$arg" in
            --uninstall) uninstall=1 ;;
            --purge) purge=1 ;;
            --yes|-y) ASSUME_YES=1 ;;
            -h|--help) sed -n '2,30p' "${BASH_SOURCE[0]:-/dev/null}" 2>/dev/null | sed 's/^# \{0,1\}//'
                       [[ -n "${BASH_SOURCE[0]:-}" ]] || say "See the top of install.sh in $repo"
                       return 0 ;;
            *) die "Unknown option: $arg (try --help)" ;;
        esac
    done

    [[ $EUID -ne 0 ]] || die "Run this as your own user, not root. It asks for sudo only to install packages."

    if (( uninstall )); then
        remove_install "$app" "$src" "$prefix"
        if (( purge )); then
            rm -rf -- "${XDG_CONFIG_HOME:-$HOME/.config}/$app" "$cache"
            say "Removed your Oma3dprint settings and cache."
        fi
        say "Your models in ~/Prints were left alone."
        return 0
    fi

    command -v pacman >/dev/null \
        || die "This installer is for Arch-based systems like Omarchy. See $repo#build-it-yourself to build by hand."

    step "Checking what Oma3dprint builds with"
    local missing
    missing=$(pacman -T "${deps[@]}" || true)
    if [[ -n "$missing" ]]; then
        # shellcheck disable=SC2086  # one package name per word
        say "These packages are missing:" $missing
        confirm "Install them with sudo pacman?" yes || die "Oma3dprint can't build without them."
        # shellcheck disable=SC2024,SC2046,SC2086  # names split on purpose; stdin is the terminal
        sudo pacman -S --needed $( (( ASSUME_YES )) && echo --noconfirm ) $missing <"$(input)"
    else
        say "Everything is already installed."
    fi

    step "Getting the source"
    if [[ -n "${OMA3DPRINT_SOURCE:-}" ]]; then
        src="$(cd "$OMA3DPRINT_SOURCE" && pwd)"
        say "Building your checkout in $src"
    else
        local ref="${OMA3DPRINT_VERSION:-}"
        if [[ -z "$ref" ]]; then
            ref=$(git ls-remote --tags --refs --sort=-v:refname "$repo" 'v*' 2>/dev/null \
                  | head -n1 | sed 's|.*refs/tags/||')
            [[ -n "$ref" ]] || ref=main
        fi
        say "Version: $ref"
        rm -rf -- "$src"
        mkdir -p "$cache"
        # A shallow clone of a release tag warns that the tag "is not a commit";
        # it's harmless, so only that line is hidden.
        git -c advice.detachedHead=false clone --quiet --depth 1 --branch "$ref" "$repo.git" "$src" \
            2> >(grep -v 'is not a commit!' >&2)
    fi

    step "Building (a minute or two)"
    mkdir -p "$cache"
    # On some machines CMake now and then fails to find a Qt module that is
    # plainly installed, and finds it on the next try; so it gets three.
    local attempt
    for attempt in 1 2 3; do
        rm -rf -- "$src/build"
        if cmake -S "$src" -B "$src/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
               >"$cache/configure.log" 2>&1; then
            break
        fi
        if (( attempt == 3 )); then
            cat "$cache/configure.log" >&2
            die "CMake couldn't set up the build; its log is in $cache/configure.log"
        fi
        say "CMake couldn't find part of Qt; trying again ($attempt of 3 failed)."
    done
    cmake --build "$src/build" --target "$app" -j"$(nproc)"

    step "Installing into $prefix"
    cmake --install "$src/build" >/dev/null
    if command -v update-desktop-database >/dev/null; then
        update-desktop-database -q "$prefix/share/applications" || true
    fi
    gtk-update-icon-cache -q -t "$prefix/share/icons/hicolor" 2>/dev/null || true
    say "Installed $prefix/bin/$app"
    case ":$PATH:" in
        *":$prefix/bin:"*) ;;
        *) say "Note: $prefix/bin isn't on your PATH. The app launcher finds Oma3dprint anyway." ;;
    esac

    offer_orca_slicer "$repo"

    step "Done"
    say "Open Oma3dprint from the app launcher, or run: oma3dprint"
    say "Export an STL or 3MF from Blender into ~/Prints/inbox and it appears on the plate; Tab shows the printer."
    say "To uninstall: curl -fsSL https://raw.githubusercontent.com/NostraJames/oma3dprint/main/install.sh | bash -s -- --uninstall"
}

offer_orca_slicer() {
    command -v orca-slicer >/dev/null && return 0
    step "OrcaSlicer"
    say "Oma3dprint slices with OrcaSlicer, which isn't installed."
    local helper=""
    command -v yay >/dev/null && helper=yay
    command -v paru >/dev/null && helper=${helper:-paru}
    if [[ "$(uname -m)" == x86_64 && -n "$helper" ]]; then
        say "It's in the AUR as orca-slicer-bin. AUR packages are made by the community, not checked by Arch."
        if confirm "Install orca-slicer-bin with $helper?" no; then
            "$helper" -S --needed orca-slicer-bin <"$(input)"
            return 0
        fi
    fi
    say "To install it yourself, see $1#orcaslicer"
}


# Removes only the files this app's install recorded, and only under ~/.local.
remove_install() {
    local app=$1 src=$2 prefix=$3 manifest="$2/build/install_manifest.txt" file
    if [[ -f "$manifest" ]]; then
        while IFS= read -r file; do
            [[ "$file" == "$prefix"/* ]] && rm -f -- "$file"
        done < "$manifest"
    else
        rm -f -- "$prefix/bin/$app" "$prefix/share/applications/$app.desktop" \
                 "$prefix/share/icons/hicolor/scalable/apps/$app.svg"
        rm -rf -- "$prefix/share/licenses/$app"
    fi
    rm -rf -- "$src"
    say "Removed $app from $prefix."
}

step() { printf '\n\033[1m==> %s\033[0m\n' "$*"; }
say() { printf '    %s\n' "$*"; }
die() { printf '\n\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }

# The terminal, when there is one; stdin is this script when piped to bash.
has_tty() { { : </dev/tty; } 2>/dev/null; }
input() { if has_tty; then echo /dev/tty; else echo /dev/null; fi; }

# Asks on the terminal, not stdin, which is this script when piped to bash.
confirm() {
    local question=$1 default=$2 answer
    (( ASSUME_YES )) && return 0
    if ! has_tty; then
        [[ "$default" == yes ]]
        return
    fi
    if [[ "$default" == yes ]]; then
        read -r -p "    $question [Y/n] " answer </dev/tty || true
        [[ -z "$answer" || "$answer" =~ ^[Yy] ]]
    else
        read -r -p "    $question [y/N] " answer </dev/tty || true
        [[ "$answer" =~ ^[Yy] ]]
    fi
}

main "$@"
