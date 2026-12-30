#!/usr/bin/env bash
# Invoked by build_linux.ps1 with the Windows workspace as the initial directory; its arguments go to uc-bot.
set -euo pipefail
src=$PWD
dest=$HOME/uc
export CARGO_TARGET_DIR=$HOME/uc-target
export CARGO_ENCODED_RUSTFLAGS=-Ctarget-cpu=x86-64
unset RUSTUP_TOOLCHAIN
export PATH="$HOME/.cargo/bin:$PATH"
target=x86_64-unknown-linux-gnu
# One mirror and one target directory for all checkouts: a build waits for the one that is running, until its bot has ended.
exec 9> "$HOME/uc.lock"
flock -n 9 || { echo "another Linux build is running: waiting for it" >&2; flock 9; }
packages=(uc-pack uc-protocol uc-core uc-rules uc-world-walk uc-valley uc-planet ucsim uc-conformance uc-bot)
mkdir -p "$dest/crates" "$CARGO_TARGET_DIR"
for path in "$dest" "$CARGO_TARGET_DIR"; do
    case $(findmnt -n -o FSTYPE -T "$path") in
        9p|drvfs|'') echo "Expected a Linux filesystem at $path" >&2; exit 1 ;;
    esac
done

# Limit --delete to each mirrored crate. Check contents even if Windows and
# Linux timestamps differ or a branch switch preserves the original time.
members=()
selection=()
for package in "${packages[@]}"; do
    rsync -r --checksum --delete "$src/crates/$package/" "$dest/crates/$package/"
    members+=("\"crates/$package\"")
    selection+=(-p "$package")
done
# Keep the real workspace resolver, shared dependencies and package profiles.
# Only the member list changes. Unused workspace dependencies are never built.
member_list=$(IFS=,; echo "${members[*]}")
awk -v members="$member_list" '
    /^\[workspace\]\r?$/ { workspace = 1 }
    /^\[/ && !/^\[workspace\]\r?$/ { workspace = 0 }
    workspace && /^members = \["crates\/\*"\]\r?$/ {
        print "members = [" members "]"; found++; next
    }
    { print }
    END { if (found != 1) exit 1 }
' "$src/Cargo.toml" > "$dest/Cargo.toml"
cp "$src/rust-toolchain.toml" "$src/Cargo.lock" "$dest/"
cd "$dest"

# Cargo prunes the full workspace lock when members are removed. Seed it from
# the reviewed lock on every invocation. Fail before building if the projection
# introduces any other version, source or checksum, even on a cold machine.
cargo update -q --workspace >&2
pins() {
    awk '/^\[\[package\]\]/ { if (p) print p; p=""; next }
         /^(name|version|source|checksum) = "/ { sub(/\r$/, ""); p=p "|" $0 }
         END { if (p) print p }' "$1" | LC_ALL=C sort
}
unexpected=$(LC_ALL=C comm -13 <(pins "$src/Cargo.lock") <(pins Cargo.lock))
if [[ -n $unexpected ]]; then
    echo "Linux resolution differs from Cargo.lock: $unexpected" >&2
    exit 1
fi

flags=(--locked --no-default-features --target "$target")
cargo build "${flags[@]}" "${selection[@]}" >&2
# UC_BOT_ONLY=1 (a repeated bot run) skips the tests.
if [[ ${UC_BOT_ONLY:-} != 1 ]]; then cargo test "${flags[@]}" "${selection[@]}" >&2; fi
# UC_NO_BOT=1 (the determinism gate's build pass) stops here: its bot runs later, beside the Windows one.
if [[ ${UC_NO_BOT:-} == 1 ]]; then exit 0; fi
# Bot arguments (WP-N6b: live packs) are passed through; an input file is copied into the Linux filesystem first.
args=()
for arg in "$@"; do
    if [[ -f $arg ]]; then
        mkdir -p "$HOME/uc-input"
        cp "$arg" "$HOME/uc-input/"
        args+=("$HOME/uc-input/$(basename "$arg")")
    else
        args+=("$arg")
    fi
done
exec cargo run -q "${flags[@]}" -p uc-bot -- "${args[@]}"
