#!/bin/sh
# Generates configure and Makefile.in files. Needs: autoconf, automake,
# libtool and gettext (for the iconv/codeset m4 macros).
set -e
cd "$(dirname "$0")"
aclocal -I m4
autoheader
autoconf
automake --add-missing --foreign
echo "Done. Now run: ./configure && make"
