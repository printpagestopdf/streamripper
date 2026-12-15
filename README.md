# Streamripper (Linux, with HTTPS)

[![CI](../../actions/workflows/ci.yml/badge.svg)](../../actions/workflows/ci.yml)

Streamripper records SHOUTcast and Icecast compatible internet radio streams
(MP3, AAC, NSV, Ogg) and uses the stream's metadata to split them into
individual tracks. It can also run a relay server so you can listen while
recording.

This is a Linux-only fork of the last official release line (1.64.6.x). The
original program cannot open `https://` streams, and many stations have
switched to HTTPS. This fork fixes that and brings the code and build
up to date on current Linux systems.

This fork, the code changes and the CI changes are done by using 
an AI system.

## What is different from the original

* **HTTPS streams.** TLS 1.2+ via OpenSSL, with SNI and verification of the
    certificate and host name against the system's certificate authorities.
    `--tls-insecure` skips the verification for stations with broken
    certificates.
* **Redirects.** `http://` to `https://` redirects work, relative
    `Location` headers are understood, and redirect loops stop after 10 hops.
    Playlists (`.pls`/`.m3u`) may point to `https://` URLs.
* **HTTPS through an HTTP proxy** (`-p`) uses a `CONNECT` tunnel.
* **Chunked transfer encoding** is decoded. Streams served by CDNs or
    reverse proxies often use it, and the original would write the chunk
    headers into the audio.
* **IPv6.** Connections go through `getaddrinfo()`: IPv4 and IPv6, every
    address of a host name is tried in turn, `http://[::1]:8000/` literals
    work, and connecting times out after the `-m` value (15 s by default).
    `-I <interface>` picks a local address of the right family.
* **Build.** Linux only, with a working Autotools setup (`./autogen.sh`).
    The bundled Windows and third-party sources (glib, libmad, tre, cdk,
    iconv-win32, Winamp plugin, BeOS, ...) and the curses front end are
    gone. The system libraries are used.
* **Fix:** a use-after-free when stopping a TLS connection.
* **Tests and CI.** `make check` runs an end-to-end test suite against local
    test servers. GitHub Actions builds on two Ubuntu releases, runs the tests
    with AddressSanitizer, and checks the build without TLS.

See [CHANGES](CHANGES) for the full list.

The version number lives in one place, `AC_INIT` in `configure.ac`. It
sets what `streamripper --version` prints, the User-Agent, the name of the
source tarball and of the directory inside it.

## Download

Tagged versions are published on the GitHub *Releases* page: the source
tarball and a Linux binary (`streamripper-<version>-linux-x86_64.tar.gz`,
dynamically linked, built on Ubuntu 22.04). The binary needs glib, libmad,
libogg, libvorbis and OpenSSL 3 at run time, `DEPENDENCIES` in the archive
lists them. Every CI run also uploads a binary package as a build artifact.
Checksums are in `SHA256SUMS`.

## Build

Dependencies (Debian/Ubuntu):

```sh
sudo apt install build-essential autoconf automake pkg-config \
    libglib2.0-dev libogg-dev libvorbis-dev libmad0-dev libssl-dev
# for "make check":
sudo apt install python3 openssl
```

```sh
./autogen.sh
./configure          # add --without-ssl to build without HTTPS support
make -j"$(nproc)"
sudo make install    # optional
```

OpenSSL 1.1.1 or newer is required unless you configure with `--without-ssl`.
Without TLS, `https://` URLs fail immediately with a clear error message.

## Usage

```sh
streamripper http://example.org:8000/stream            # record, split by track
streamripper https://example.org/stream -d ~/Music     # HTTPS, choose directory
streamripper https://example.org/stream -a -A -l 3600  # one file, one hour
streamripper https://example.org/stream -r             # also start a relay on port 8000
streamripper "http://[2001:db8::1]:8000/live"          # IPv6 literal
streamripper https://example.org/stream -p http://proxy:3128
streamripper https://example.org/stream -I eth0        # bind to an interface
```

`streamripper -h` lists all options, `man ./streamripper.1` has the full
description. The new option:

| Option | Meaning |
| ------ | ------- |
| `--tls-insecure` | Don't verify TLS certificates of `https://` streams |

Certificates are checked against the system's certificate store. To trust
an additional CA for a single run, point OpenSSL at it, for example
`SSL_CERT_FILE=/path/to/ca.pem streamripper https://...`.

Only record streams you are allowed to record. Respect the copyright and
terms of use of the stations and the content.

## Tests

```sh
make check
```

`testing/tls/run-tests.sh` starts a local TLS "radio" server and a `CONNECT`
proxy and checks, among others: HTTPS with trusted and untrusted
certificates, `--tls-insecure`, host name mismatch, redirects, redirect
loops, chunked encoding with misaligned chunk sizes (the ripped audio must
be bit-exact), a proxy tunnel, interface binding and IPv6 literals. The IPv6
cases are skipped on machines without an IPv6 loopback address.

## Status and known limitations

* The tests use synthetic local servers. The HTTPS support has not been
    tried against a wide range of real stations yet. Reports of stations
    that don't work are welcome, please include the output of `--debug`
    (`gcs.txt`, remove anything private first).
* The relay server (`-r`) still listens on IPv4 only.
* Connections are tried one after another in the order the resolver
    returns them (no parallel "happy eyeballs"). If a host's IPv6 route
    silently drops packets, the connect attempt waits up to the `-m` timeout
    before IPv4 is tried.
* Not changed from the original: the track splitting heuristics, the
    metadata parse rules, and the ID3 handling.

## Origin and license

Streamripper was written by Jon Clegg (2000-2002) and Gregory C. Sharp
(2004-2009). The project site is [https://streamripper.sourceforge.net/](https://streamripper.sourceforge.net/).
This fork builds on the repository by Tim De Baets
([https://github.com/tdebaets/streamripper](https://github.com/tdebaets/streamripper)), branch `sripper-1_64_6`,
which in turn contains the history of the official source.

Streamripper is free software under the GNU General Public License,
version 2 (see [COPYING](COPYING)). Changes in this fork are released under
the same license. See [THANKS](THANKS) for the people who contributed to
the original.