#ifndef __socklib_h__
#define __socklib_h__

#include "srtypes.h"
#include "rip_manager.h"

#ifndef INADDR_NONE
#define INADDR_NONE (-1)
#endif

error_code socklib_init ();
error_code socklib_open (HSOCKET *socket_handle, char *host, int port, char *if_name, int timeout);
void socklib_close (HSOCKET *socket_handle);
/* Decode HTTP chunked transfer encoding on everything received from now on */
void socklib_set_chunked (HSOCKET *socket_handle, int chunked);
/* Make a blocked read/write in ANOTHER thread return, without freeing
   anything. The thread that uses the socket (or whoever joined it) must
   still call socklib_close(). */
void socklib_abort (HSOCKET *socket_handle);
/* Upgrade an open TCP connection to TLS (client side). 'host' is used for
   SNI and certificate checking. timeout is in seconds. */
error_code socklib_start_tls (HSOCKET *socket_handle, const char *host,
			      int timeout, int insecure);
void socklib_cleanup ();
error_code
socklib_read_header(RIP_MANAGER_INFO* rmi, HSOCKET *socket_handle, 
		    char *buffer, int size);
error_code
socklib_recvall (RIP_MANAGER_INFO* rmi, HSOCKET *socket_handle, 
		 char* buffer, int size, int timeout);
int socklib_sendall (HSOCKET *socket_handle, char* buffer, int size);
error_code read_interface (char *if_name, uint32_t *addr);

#endif	//__socklib_h__
