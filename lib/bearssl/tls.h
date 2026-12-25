/* tls.h: a TLS 1.2 client over a socket.  Old (K&R) C can use it: no prototypes needed.
 *
 *	cc prog.c -ltls
 *
 * The TLS is done by /bin/tlsd (BearSSL), a process of its own that tls_open starts, so a program
 * that uses this stays small.  A connected socket goes in; plain text goes in and out of the TLS:
 *
 *	t = tls_open(fd, "host", 0)	handshake on the connected socket fd, asking for "host"
 *					(SNI) and checking the certificate's name against it.
 *					0 on failure, and tls_error() says why.  The third
 *					argument: 0 to check the certificate against /etc/ssl/ca.pem,
 *					a PEM file's name for another, or TLS_INSECURE.
 *	tls_read(t, buf, n)		bytes read, 0 at the end, -1 on an error
 *	tls_write(t, buf, n)		n, or -1
 *	tls_shutdown(t)			no more to send (the server may still answer)
 *	tls_close(t)			ends the TLS side and waits for tlsd; fd stays open
 *	tls_fd(t)			a descriptor to poll() for what is to be read
 */
#ifndef _TLS_H
#define _TLS_H

typedef struct tls TLS;
#define TLS_INSECURE ((char *)1)	/* believe any certificate: no protection at all */

#if defined(__STDC__) || defined(__cplusplus)
TLS *tls_open(int fd, const char *host, const char *cafile);
int tls_read(TLS *t, void *buf, int n);
int tls_write(TLS *t, const void *buf, int n);
void tls_shutdown(TLS *t);
void tls_close(TLS *t);
int tls_fd(TLS *t);
const char *tls_error(void);
#else
TLS *tls_open();
int tls_read();
int tls_write();
void tls_shutdown();
void tls_close();
int tls_fd();
char *tls_error();
#endif

#endif
