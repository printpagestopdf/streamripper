/* socklib.c
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <time.h>
#if WIN32
#include <winsock2.h>
#else
#include <sys/time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <netinet/in.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <netdb.h>
#include <ifaddrs.h>
#include <unistd.h>
#include <fcntl.h>
#endif

#if __UNIX__
#include <arpa/inet.h>
#elif __BEOS__
#include <be/net/netdb.h>   
#endif

#include "srtypes.h"
#include "socklib.h"
#include "threadlib.h"
#include "compat.h"
#include "debug.h"

#if HAVE_OPENSSL
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/x509v3.h>
#endif
#if __UNIX__
#include <signal.h>
#endif


#if WIN32
#define DEFAULT_TIMEOUT		(15 * 1000)
#define FIRST_READ_TIMEOUT	(30 * 1000)
#endif


/****************************************************************************
 * Function definitions
 ****************************************************************************/
error_code
socklib_init()
{
#if WIN32
    WORD wVersionRequested;
    WSADATA wsaData;
    int err;

    wVersionRequested = MAKEWORD( 2, 2 );
    err = WSAStartup( wVersionRequested, &wsaData );
    if ( err != 0 )
        return SR_ERROR_WIN32_INIT_FAILURE;
#endif
#if __UNIX__
    /* Writing to a connection closed by the peer must not kill us
       (TLS writes use write(), which raises SIGPIPE). */
    signal (SIGPIPE, SIG_IGN);
#endif

    return SR_SUCCESS;
}

/* Try to find the local interface to bind to */
error_code
read_interface (char *if_name, uint32_t *addr)
{
#if defined (WIN32)
    return -1;
#else
    int fd;
    struct ifreq ifr;

    memset(&ifr, 0, sizeof(struct ifreq));
    if((fd = socket(AF_INET, SOCK_DGRAM, 0)) >= 0) {
	ifr.ifr_addr.sa_family = AF_INET;
	strcpy(ifr.ifr_name, if_name);
	if (ioctl(fd, SIOCGIFADDR, &ifr) == 0)
	    *addr = ((struct sockaddr_in *)&ifr.ifr_addr)->sin_addr.s_addr;
	else {
	    close(fd);
	    return -2;
	}
    } else 
	return -1;
    close(fd);
    return 0;
#endif
}

/*
 * open's a tcp connection to host at port, host can be a dns name or IP,
 * socket_handle gets assigned to the handle for the connection
 */
#if __UNIX__
/* Find an address of the given family on a local interface, for binding
   outgoing connections to it (-I). Global addresses are preferred over
   IPv6 link-local ones. Returns 0 on success. */
static int
interface_address (const char *if_name, int family, 
		   struct sockaddr_storage *out, socklen_t *outlen)
{
    struct ifaddrs *list, *ifa;
    const struct ifaddrs *best = NULL;

    if (getifaddrs (&list) != 0)
	return -1;
    for (ifa = list; ifa; ifa = ifa->ifa_next) {
	if (!ifa->ifa_addr || strcmp (ifa->ifa_name, if_name) != 0)
	    continue;
	if (ifa->ifa_addr->sa_family != family)
	    continue;
	if (family == AF_INET6 && IN6_IS_ADDR_LINKLOCAL 
	    (&((struct sockaddr_in6 *) ifa->ifa_addr)->sin6_addr)) {
	    if (!best)
		best = ifa;	/* only if nothing better turns up */
	    continue;
	}
	best = ifa;
	break;
    }
    if (!best) {
	freeifaddrs (list);
	return -1;
    }
    memset (out, 0, sizeof(*out));
    if (family == AF_INET6) {
	memcpy (out, best->ifa_addr, sizeof(struct sockaddr_in6));
	((struct sockaddr_in6 *) out)->sin6_port = 0;
	*outlen = sizeof(struct sockaddr_in6);
    } else {
	memcpy (out, best->ifa_addr, sizeof(struct sockaddr_in));
	((struct sockaddr_in *) out)->sin_port = 0;
	*outlen = sizeof(struct sockaddr_in);
    }
    freeifaddrs (list);
    return 0;
}
#endif

/* connect() that gives up after 'timeout' seconds (blocking sockets can 
   wait minutes for an unreachable address). The socket is blocking again
   when this returns. 0 on success, -1 on error. */
static int
connect_with_timeout (SOCKET s, const struct sockaddr *addr, socklen_t len,
		      int timeout)
{
#ifdef WIN32
    (void) timeout;
    return connect (s, addr, len) == SOCKET_ERROR ? -1 : 0;
#else
    int flags = fcntl (s, F_GETFL, 0);
    int rc;

    if (flags == -1 || fcntl (s, F_SETFL, flags | O_NONBLOCK) == -1)
	return connect (s, addr, len) == 0 ? 0 : -1;

    rc = connect (s, addr, len);
    if (rc != 0 && errno == EINPROGRESS) {
	fd_set wfds;
	struct timeval tv;
	int sel;

	FD_ZERO (&wfds);
	FD_SET (s, &wfds);
	tv.tv_sec = timeout > 0 ? timeout : 15;
	tv.tv_usec = 0;
	do {
	    sel = select (s + 1, NULL, &wfds, NULL, &tv);
	} while (sel < 0 && errno == EINTR);
	rc = -1;
	if (sel == 1) {
	    int err = 0;
	    socklen_t elen = sizeof(err);
	    if (getsockopt (s, SOL_SOCKET, SO_ERROR, &err, &elen) == 0 
		&& err == 0)
		rc = 0;
	    else
		errno = err;
	} else if (sel == 0) {
	    errno = ETIMEDOUT;
	}
    }
    fcntl (s, F_SETFL, flags);
    return rc == 0 ? 0 : -1;
#endif
}

/* Connect to host:port over IPv4 or IPv6. All addresses the name resolves
   to are tried in the order the resolver returns them. */
error_code
socklib_open (HSOCKET *socket_handle, char *host, int port, 
	      char *if_name, int timeout)
{
    struct addrinfo hints, *res = NULL, *ai;
    char portstr[16];
    char numeric[NI_MAXHOST];
    error_code last_err = SR_ERROR_CONNECT_FAILED;
    int gai, rc;

    if (!socket_handle || !host)
	return SR_ERROR_INVALID_PARAM;

    socket_handle->ssl = NULL;
    socklib_set_chunked (socket_handle, 0);

    memset (&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICSERV;
    snprintf (portstr, sizeof(portstr), "%d", port);

    debug_printf ("Calling getaddrinfo\n");
    gai = getaddrinfo (host, portstr, &hints, &res);
    if (gai != 0 || !res) {
	debug_printf ("resolving hostname: %s failed: %s\n", host, 
		      gai_strerror (gai));
	return SR_ERROR_CANT_RESOLVE_HOSTNAME;
    }

    socket_handle->s = SOCKET_ERROR;
    for (ai = res; ai; ai = ai->ai_next) {
	SOCKET s;

	if (getnameinfo (ai->ai_addr, ai->ai_addrlen, numeric, 
			 sizeof(numeric), NULL, 0, NI_NUMERICHOST) != 0)
	    snprintf (numeric, sizeof(numeric), "?");
	debug_printf ("Trying %s port %d (family %d)\n", numeric, port, 
		      ai->ai_family);

	/* On error: Unix returns -1 and sets errno. */
	s = socket (ai->ai_family, ai->ai_socktype, ai->ai_protocol);
	if (s == SOCKET_ERROR) {
	    debug_printf ("socket() failed: %s\n", strerror (errno));
	    if (last_err == SR_ERROR_CONNECT_FAILED)
		last_err = SR_ERROR_CANT_CREATE_SOCKET;
	    continue;
	}

#if __UNIX__
	if (if_name && if_name[0]) {
	    struct sockaddr_storage local;
	    socklen_t llen;
	    /* An interface without an address of this family can't be 
	       used for this destination: try the next address. */
	    if (interface_address (if_name, ai->ai_family, &local, &llen) != 0
		|| bind (s, (struct sockaddr *) &local, llen) == SOCKET_ERROR) {
		debug_printf ("Can't bind to %s for family %d\n", if_name, 
			      ai->ai_family);
		last_err = SR_ERROR_CANT_BIND_ON_INTERFACE;
		closesocket (s);
		continue;
	    }
	}
#endif

	debug_printf ("Calling connect\n");
	rc = connect_with_timeout (s, ai->ai_addr, ai->ai_addrlen, timeout);
	if (rc != 0) {
	    debug_printf ("connect to %s failed: %s\n", numeric, 
			  strerror (errno));
	    last_err = SR_ERROR_CONNECT_FAILED;
	    closesocket (s);
	    continue;
	}
	debug_printf ("Connect complete\n");
	socket_handle->s = s;
	break;
    }
    freeaddrinfo (res);

    if (socket_handle->s == SOCKET_ERROR)
	return last_err;

#ifdef WIN32
    {
	struct timeval tv = {timeout, 0};
	rc = setsockopt (socket_handle->s, SOL_SOCKET,  SO_RCVTIMEO, 
			 (char *)&tv, sizeof(struct timeval));
	if (rc == SOCKET_ERROR) {
	    debug_printf ("setsockopt failed\n");
	    closesocket (socket_handle->s);
	    return SR_ERROR_CANT_SET_SOCKET_OPTIONS;
	}
    }
#endif

    socket_handle->closed = FALSE;
    return SR_SUCCESS;
}

void
socklib_cleanup()
{
    WSACleanup();
}

/* ---------------------------------------------------------------------
 * TLS support (OpenSSL)
 * ------------------------------------------------------------------- */
#if HAVE_OPENSSL
static void
tls_log_errors (const char *what)
{
    unsigned long e;
    char buf[256];
    while ((e = ERR_get_error ()) != 0) {
	ERR_error_string_n (e, buf, sizeof(buf));
	debug_printf ("%s: %s\n", what, buf);
    }
}
#endif

error_code
socklib_start_tls (HSOCKET *socket_handle, const char *host, 
		   int timeout, int insecure)
{
#if HAVE_OPENSSL
    SSL_CTX *ctx;
    SSL *ssl;
    X509_VERIFY_PARAM *param;
    struct in_addr ip4;
    struct in6_addr ip6;
    int is_ip, rc;
    struct timeval tv;

    if (!socket_handle || !host)
	return SR_ERROR_INVALID_PARAM;

    ctx = SSL_CTX_new (TLS_client_method ());
    if (!ctx) {
	tls_log_errors ("SSL_CTX_new");
	return SR_ERROR_TLS_INIT_FAILED;
    }
    SSL_CTX_set_min_proto_version (ctx, TLS1_2_VERSION);
#ifdef SSL_OP_IGNORE_UNEXPECTED_EOF
    /* Streaming servers often drop the connection without close_notify */
    SSL_CTX_set_options (ctx, SSL_OP_IGNORE_UNEXPECTED_EOF);
#endif
    if (insecure) {
	SSL_CTX_set_verify (ctx, SSL_VERIFY_NONE, NULL);
    } else {
	SSL_CTX_set_verify (ctx, SSL_VERIFY_PEER, NULL);
	if (!SSL_CTX_set_default_verify_paths (ctx)) {
	    tls_log_errors ("SSL_CTX_set_default_verify_paths");
	    SSL_CTX_free (ctx);
	    return SR_ERROR_TLS_INIT_FAILED;
	}
    }

    ssl = SSL_new (ctx);
    SSL_CTX_free (ctx);		/* ssl keeps its own reference */
    if (!ssl) {
	tls_log_errors ("SSL_new");
	return SR_ERROR_TLS_INIT_FAILED;
    }

    is_ip = inet_pton (AF_INET, host, &ip4) == 1
	|| inet_pton (AF_INET6, host, &ip6) == 1;
    if (!insecure) {
	param = SSL_get0_param (ssl);
	X509_VERIFY_PARAM_set_hostflags (param, 
					 X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
	if (is_ip)
	    rc = X509_VERIFY_PARAM_set1_ip_asc (param, host);
	else
	    rc = X509_VERIFY_PARAM_set1_host (param, host, 0);
	if (!rc) {
	    SSL_free (ssl);
	    return SR_ERROR_TLS_INIT_FAILED;
	}
    }
    if (!is_ip) {
	/* SNI: needed by virtually every shared/CDN host */
	SSL_set_tlsext_host_name (ssl, host);
    }

    if (!SSL_set_fd (ssl, (int) socket_handle->s)) {
	tls_log_errors ("SSL_set_fd");
	SSL_free (ssl);
	return SR_ERROR_TLS_INIT_FAILED;
    }

    /* Don't hang forever in the handshake */
    tv.tv_sec = timeout > 0 ? timeout : 15;
    tv.tv_usec = 0;
    setsockopt (socket_handle->s, SOL_SOCKET, SO_RCVTIMEO, 
		(char *)&tv, sizeof(tv));
    setsockopt (socket_handle->s, SOL_SOCKET, SO_SNDTIMEO, 
		(char *)&tv, sizeof(tv));

    debug_printf ("Starting TLS handshake with %s\n", host);
    rc = SSL_connect (ssl);

    /* Back to blocking mode without timeouts: reads use select() */
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    setsockopt (socket_handle->s, SOL_SOCKET, SO_RCVTIMEO, 
		(char *)&tv, sizeof(tv));
    setsockopt (socket_handle->s, SOL_SOCKET, SO_SNDTIMEO, 
		(char *)&tv, sizeof(tv));

    if (rc != 1) {
	long vr = SSL_get_verify_result (ssl);
	debug_printf ("SSL_connect failed (ssl error %d)\n", 
		      SSL_get_error (ssl, rc));
	tls_log_errors ("SSL_connect");
	SSL_free (ssl);
	if (!insecure && vr != X509_V_OK) {
	    debug_printf ("Certificate verify: %s\n", 
			  X509_verify_cert_error_string (vr));
	    return SR_ERROR_TLS_CERT_VERIFY_FAILED;
	}
	return SR_ERROR_TLS_HANDSHAKE_FAILED;
    }

    debug_printf ("TLS established: %s, %s\n", SSL_get_version (ssl), 
		  SSL_get_cipher (ssl));
    socket_handle->ssl = ssl;
    return SR_SUCCESS;
#else
    (void) socket_handle; (void) host; (void) timeout; (void) insecure;
    return SR_ERROR_TLS_NOT_SUPPORTED;
#endif
}

void
socklib_close(HSOCKET *socket_handle)
{
    /* Closing twice would close an unrelated descriptor that reused 
       the number */
    if (socket_handle->closed)
	return;
#if HAVE_OPENSSL
    if (socket_handle->ssl) {
	SSL_shutdown ((SSL *) socket_handle->ssl);
	SSL_free ((SSL *) socket_handle->ssl);
	socket_handle->ssl = NULL;
    }
#endif
    closesocket(socket_handle->s);
    socket_handle->closed = TRUE;
}

void
socklib_abort (HSOCKET *sh)
{
    if (sh->closed)
	return;
#if WIN32
    shutdown (sh->s, SD_BOTH);
#else
    shutdown (sh->s, SHUT_RDWR);
#endif
}

void
socklib_set_chunked (HSOCKET *sh, int chunked)
{
    sh->chunked = chunked;
    sh->chunk_left = 0;
    sh->chunk_need_crlf = 0;
    sh->chunk_eof = 0;
}

/* recv()/send() wrappers that go through TLS when it is active.
   sock_recv_raw: bytes read, 0 on end of stream, -1 on error. */
static int
sock_recv_raw (HSOCKET *sh, char *buf, int size)
{
#if HAVE_OPENSSL
    if (sh->ssl) {
	SSL *ssl = (SSL *) sh->ssl;
	int n = SSL_read (ssl, buf, size);
	if (n > 0)
	    return n;
	switch (SSL_get_error (ssl, n)) {
	case SSL_ERROR_ZERO_RETURN:
	    return 0;
	case SSL_ERROR_SYSCALL:
	    if (n == 0)
		return 0;	/* EOF without close_notify */
	    /* fall through */
	default:
	    tls_log_errors ("SSL_read");
	    return -1;
	}
    }
#endif
    return recv (sh->s, buf, size, 0);
}

/* Read one line (without the line end) one byte at a time, so that no
   data is read ahead of what the chunk decoder needs. Returns 1 on 
   success, 0 on end of stream, -1 on error or overlong line. */
static int
chunk_read_line (HSOCKET *sh, char *line, int maxlen)
{
    int n = 0;
    while (1) {
	char c;
	int r = sock_recv_raw (sh, &c, 1);
	if (r <= 0)
	    return r;
	if (c == '\n')
	    break;
	if (c != '\r') {
	    if (n >= maxlen - 1)
		return -1;
	    line[n++] = c;
	}
    }
    line[n] = '\0';
    return 1;
}

/* Like sock_recv_raw, but removes HTTP chunked framing when enabled.
   Only exactly the bytes needed are consumed from the connection, so
   select() on the socket stays meaningful. */
static int
sock_recv (HSOCKET *sh, char *buf, int size)
{
    int n, want;

    if (!sh->chunked)
	return sock_recv_raw (sh, buf, size);
    if (sh->chunk_eof)
	return 0;

    while (sh->chunk_left == 0) {
	char line[80];
	char *end;
	unsigned long sz;
	int r;

	if (sh->chunk_need_crlf) {
	    /* line end that terminates the previous chunk's data */
	    r = chunk_read_line (sh, line, sizeof(line));
	    if (r <= 0)
		return r;
	    sh->chunk_need_crlf = 0;
	}
	r = chunk_read_line (sh, line, sizeof(line));
	if (r <= 0)
	    return r;
	/* "<hex size>[;extensions]" */
	sz = strtoul (line, &end, 16);
	if (end == line) {
	    debug_printf ("Bad chunk header: %s\n", line);
	    return -1;
	}
	if (sz == 0) {
	    /* Last chunk. Trailers (if any) are ignored, the stream ends. */
	    sh->chunk_eof = 1;
	    return 0;
	}
	sh->chunk_left = sz;
    }

    want = (sh->chunk_left < (unsigned long) size) 
	? (int) sh->chunk_left : size;
    n = sock_recv_raw (sh, buf, want);
    if (n > 0) {
	sh->chunk_left -= n;
	if (sh->chunk_left == 0)
	    sh->chunk_need_crlf = 1;
    }
    return n;
}

static int
sock_send (HSOCKET *sh, const char *buf, int size)
{
#if HAVE_OPENSSL
    if (sh->ssl) {
	int n = SSL_write ((SSL *) sh->ssl, buf, size);
	if (n > 0)
	    return n;
	tls_log_errors ("SSL_write");
	return -1;
    }
#endif
    return send (sh->s, buf, size, 0);
}

/* Is decrypted data already buffered (select() would not see it)? */
static int
sock_pending (HSOCKET *sh)
{
#if HAVE_OPENSSL
    if (sh->ssl)
	return SSL_pending ((SSL *) sh->ssl) > 0;
#endif
    (void) sh;
    return 0;
}

error_code
socklib_read_header(RIP_MANAGER_INFO* rmi, HSOCKET *socket_handle, 
		    char *buffer, int size)
{
    int i;
#ifdef WIN32
    int timeout;
#endif
    int ret;
    char *t;

    if (socket_handle->closed)
	return SR_ERROR_SOCKET_CLOSED;

#ifdef WIN32
    timeout = 2 * rmi->prefs->timeout * 1000;  /* Convert sec to msec */
    if (setsockopt (socket_handle->s, SOL_SOCKET,  SO_RCVTIMEO, (char *)&timeout, sizeof(int)) == SOCKET_ERROR)
	return SR_ERROR_CANT_SET_SOCKET_OPTIONS;
#endif

    memset(buffer, 0, size);
    for (i = 0; i < size; i++)
    {
	ret = socklib_recvall (rmi, socket_handle, &buffer[i], 1, 0);
	if (ret < 0) {
	    return ret;
	}

	if (ret == 0) {
	    debug_printf("http header:\n%s\n", buffer);
	    return SR_ERROR_NO_HTTP_HEADER;
	}

	if (socket_handle->closed)
	    return SR_ERROR_SOCKET_CLOSED;

#if defined (commentout)
	/* This is too restrictive.  Some servers do not send this. */
	if (!strstr(buffer, "icy-") && !strstr(buffer,"ice-"))
	    continue;
#endif

	t = buffer + (i > 3 ? i - 3: i);

	if (strncmp(t, "\r\n\r\n", 4) == 0)
	    break;
	/* Allegedly live365 used to do this */
	if (strncmp(t, "\n\0\r\n", 4) == 0)
	    break;
    }

    if (i == size) {
	debug_printf("http header:\n%s\n", buffer);
	return SR_ERROR_NO_HTTP_HEADER;
    }

    buffer[i] = '\0';

#ifdef WIN32
    timeout = rmi->prefs->timeout * 1000;  /* Convert sec to msec */
    if (setsockopt (socket_handle->s, SOL_SOCKET,  SO_RCVTIMEO, (char *)&timeout, sizeof(timeout)) == SOCKET_ERROR)
	return SR_ERROR_CANT_SET_SOCKET_OPTIONS;
#endif

    return SR_SUCCESS;
}

error_code
socklib_recvall (RIP_MANAGER_INFO* rmi, HSOCKET *socket_handle, 
		 char* buffer, int size, int timeout)
{
    int ret = 0, read = 0;
    int sock;
    fd_set fds;
    struct timeval tv;
    
    sock = socket_handle->s;
    FD_ZERO(&fds);
    while(size) {
	if (socket_handle->closed)
	    return SR_ERROR_SOCKET_CLOSED;
	
	if (timeout > 0 && !sock_pending (socket_handle)) {
	    /* Wait up to 'timeout' seconds for data on socket to be 
	       ready for read */
#if __UNIX__
	    FD_SET(rmi->abort_pipe[0], &fds);
#endif
	    FD_SET(sock, &fds);
	    tv.tv_sec = timeout;
	    tv.tv_usec = 0;
	    ret = select (sock + 1, &fds, NULL, NULL, &tv);
	    if (ret == SOCKET_ERROR) {
		/* This happens when I kill winamp while ripping */
		return SR_ERROR_SELECT_FAILED;
	    }
	    if (ret == 0) {
		return SR_ERROR_TIMEOUT;
	    }
	}
#if __UNIX__
	if (FD_ISSET(rmi->abort_pipe[0], &fds)) {
	    debug_printf ("socklib_recvall detected write to abort pipe.\n");
	    return SR_ERROR_ABORT_PIPE_SIGNALLED;
	}
#endif
        ret = sock_recv (socket_handle, &buffer[read], size);
	debug_printf ("RECV req %5d bytes, got %5d bytes\n", size, ret);

        if (ret == SOCKET_ERROR) {
	    debug_printf ("RECV failed, errno = %d\n", errno);
	    debug_printf ("Err = %s\n",strerror(errno));
	    return SR_ERROR_RECV_FAILED;
	}

	/* Got zero bytes on blocking read.  For unix this is an 
	   orderly shutdown. */
	if (ret == 0) {
	    debug_printf ("recv received zero bytes!\n");
	    break;
	}

	read += ret;
	size -= ret;
    }

    return read;
}

int
socklib_sendall (HSOCKET *socket_handle, char* buffer, int size)
{
    int ret = 0, sent = 0;

    while(size) {
	if (socket_handle->closed)
	    return SR_ERROR_SOCKET_CLOSED;

        ret = sock_send (socket_handle, &buffer[sent], size);
        if (ret == SOCKET_ERROR)
	    return SR_ERROR_SEND_FAILED;

	if (ret == 0)
	    break;

	sent += ret;
	size -= ret;
    }

    return sent;
}
