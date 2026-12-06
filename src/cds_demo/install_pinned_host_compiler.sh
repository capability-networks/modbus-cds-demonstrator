#!/bin/sh
set -eu

# Keep the host compiler and all of its dependencies at one Ubuntu archive
# snapshot. The CHERIoT toolchain image itself is pinned by digest in CI.
snapshot=$(cat "$(dirname "$0")/host_compiler_snapshot.txt")
if ! printf '%s\n' "$snapshot" | grep -Eq '^[0-9]{8}T[0-9]{6}Z$'; then
    echo 'Invalid Ubuntu snapshot ID' >&2
    exit 1
fi
if [ "$(dpkg --print-architecture)" != amd64 ]; then
    echo 'The pinned CI host compiler is for the ubuntu-24.04 amd64 runner' >&2
    exit 1
fi

apt_dir=$(mktemp -d)
trap 'rm -rf "$apt_dir"' EXIT HUP INT TERM
mkdir "$apt_dir/lists"
chmod 755 "$apt_dir"
cat > "$apt_dir/ubuntu.sources" <<EOF
Types: deb
URIs: https://snapshot.ubuntu.com/ubuntu/$snapshot
Suites: noble noble-updates noble-security
Components: main universe
Signed-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg
EOF

# Isolate package indexes from the image's mutable Ubuntu and xmake sources.
DEBIAN_FRONTEND=noninteractive apt-get -o Dir::Etc::sourcelist="$apt_dir/ubuntu.sources" \
    -o Dir::Etc::sourceparts=- -o Dir::State::lists="$apt_dir/lists" update
DEBIAN_FRONTEND=noninteractive apt-get -o Dir::Etc::sourcelist="$apt_dir/ubuntu.sources" \
    -o Dir::Etc::sourceparts=- -o Dir::State::lists="$apt_dir/lists" \
    install -y --no-install-recommends build-essential
