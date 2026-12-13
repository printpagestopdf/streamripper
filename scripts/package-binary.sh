#!/bin/sh
# Package the built binary with man page and docs into
# streamripper-<version>-linux-<arch>.tar.gz (in the top directory).
# Run "make" first.
set -e
cd "$(dirname "$0")/.."
[ -x ./streamripper ] || { echo "streamripper not built, run make first" >&2; exit 1; }

version=$(./streamripper --version | awk 'NR==1 {print $2}')
name="streamripper-$version-linux-$(uname -m)"

rm -rf "$name"
mkdir "$name"
cp streamripper "$name/"
strip "$name/streamripper"
cp streamripper.1 README.md COPYING CHANGES "$name/"

{
    echo "Streamripper $version, dynamically linked."
    echo
    echo "Needs these shared libraries at run time (Debian/Ubuntu package names"
    echo "may carry a t64 suffix on newer releases):"
    echo
    ldd "$name/streamripper" | awk '/=>/ && $3 ~ /^\// {print "  " $1}' \
        | grep -E 'glib|mad|ogg|vorbis|ssl|crypto'
    echo
    echo "e.g.: sudo apt install libglib2.0-0 libmad0 libogg0 libvorbis0a libssl3"
} > "$name/DEPENDENCIES"

tar czf "$name.tar.gz" "$name"
rm -rf "$name"
echo "$name.tar.gz"
