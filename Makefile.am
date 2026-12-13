## Process this file with automake to produce Makefile.in

ACLOCAL_AMFLAGS = -I m4

AM_CPPFLAGS = @OGG_CFLAGS@ @VORBIS_CFLAGS@ @GLIB_CFLAGS@ @OPENSSL_CFLAGS@
AM_CPPFLAGS += -I@abs_top_srcdir@/lib
AM_CPPFLAGS += -DSRVERSION=\"$(VERSION)\"

SUBDIRS = lib

bin_PROGRAMS = streamripper

EXTRA_PROGRAMS = ictest

ictest_SOURCES = \
	lib/ictest.c

streamripper_SOURCES = \
	console/streamripper.c

if USE_INCLUDED_ARGV
streamripper_SOURCES += lib/argv.c
endif

man_MANS = \
	streamripper.1

TESTS = testing/tls/run-tests.sh

EXTRA_DIST = \
	README.md \
	scripts/package-binary.sh \
	testing/tls/run-tests.sh \
	testing/tls/server.py \
	testing/tls/proxy.py \
	testing/tls/check_audio.py \
	config.rpath \
	CHANGES \
	parse_rules.txt \
	fake_external_metadata.pl \
	fetch_external_metadata.pl \
	autogen.sh \
	$(man_MANS)

streamripper_LDADD = \
	lib/libstreamripper.a \
	@FAAD_LIBS@ \
	@LIBMAD@ \
	@THREADLIBS@ \
	@LTLIBICONV@ @LIBCHARSET@ \
	@LIBIBERTY_LIBS@ \
	@OGG_LIBS@ @VORBIS_LIBS@ \
	@OPENSSL_LIBS@ \
	@GLIB_LIBS@
