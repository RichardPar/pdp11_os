/* tlsd: the TLS 1.2 client engine, on BearSSL, as a process of its own (libtls.a starts it).
 *
 *	tlsd [-k] [-c cafile] hostname
 *
 * File 0 brings the plain text to send, file 1 takes the plain text received, file 3 is the
 * connected socket and file 4 takes one byte of news when the handshake is done: 'K' for
 * success, else the reason, as text.  -k believes any certificate.  The point of a process:
 * BearSSL's code and libc's sockets will not both fit in a program's 64 KB.  See README. */
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include "bearssl.h"
#include <libc.h>
#include <poll.h>

void br_ssl_engine_fail(br_ssl_engine_context *cc, int err);	/* inner.h's */


static unsigned char *dnb;	/* the subject name, copied out of the decoder */
static size_t dnn, dnmax;
static br_x509_trust_anchor *anchors;
static size_t nanchors;
static int insecure;
static char errbuf[64];
static br_ssl_client_context sc;
static br_x509_minimal_context xc;
static unsigned char iobuf[BR_SSL_BUFSIZE_MONO];	/* half duplex: 16.7 KB */

static void utoa(unsigned v, char *p)
{
	char t[8];
	int i = 0;

	do
		t[i++] = '0' + v % 10;
	while ((v /= 10) && i < 7);
	while (i)
		*p++ = t[--i];
	*p = 0;
}

/* What br_ssl_client_init_full does, less what a 64 KB program cannot carry: TLS 1.2 only,
 * ECDHE with the ciphers chosen by -DTLS_GCM (AES-128-GCM) and -DTLS_CHACHA
 * (ChaCha20-Poly1305), SHA-256, and SHA-384 with -DTLS_SHA384 (15 KB more), the 15-bit generic EC code (P-256, P-384, P-521; no x25519).
 * -DTLS_FULL gives the whole of BearSSL's list (it needs overlays). */
#ifdef TLS_GCM
extern const br_sslrec_in_gcm_class dev_in_gcm_vtable;
extern const br_sslrec_out_gcm_class dev_out_gcm_vtable;
#endif
#ifdef TLS_CHACHA
extern const br_sslrec_in_chapol_class dev_in_chapol_vtable;
extern const br_sslrec_out_chapol_class dev_out_chapol_vtable;
#endif
int cryprobe(void);
uint32_t dev_rsa_public(unsigned char *x, size_t xlen, const br_rsa_public_key *pk);
uint32_t dev_rsa_pkcs1_vrfy(const unsigned char *x, size_t xlen, const unsigned char *hash_oid, size_t hash_len,
			    const br_rsa_public_key *pk, unsigned char *hash_out);
const br_ec_impl *dev_ec_impl(void);
uint32_t dev_ecdsa_vrfy_asn1(const br_ec_impl *impl, const void *hash, size_t hash_len, const br_ec_public_key *pk,
			     const void *sig, size_t sig_len);

static void profile(br_ssl_client_context *cc, br_x509_minimal_context *xc)
{
	int cap = cryprobe();	/* the accelerator's algorithms (bit n is algorithm n), or -1: none, or not root */
	const char *no = getenv("TLSNODEV");	/* r: no accelerator for records, p: none for the public key arithmetic */
	/* and for the public key arithmetic, where a handshake spends its time: modexp (algorithm 8) and curves (9) */
	br_rsa_public rsapub = &br_rsa_i15_public;
	br_rsa_pkcs1_vrfy rsavrfy = &br_rsa_i15_pkcs1_vrfy;
	const br_ec_impl *iec = &br_ec_prime_i15;
	br_ecdsa_vrfy ecdsa = &br_ecdsa_i15_vrfy_asn1;

	if (cap >= 0 && cap & 0400 && !(no && strchr(no, 'p'))) {
		rsapub = &dev_rsa_public;
		rsavrfy = &dev_rsa_pkcs1_vrfy;
	}
	if (cap >= 0 && cap & 01000 && !(no && strchr(no, 'p')))
		iec = dev_ec_impl();
	if (cap >= 0 && cap & 02000 && !(no && strchr(no, 'p')))
		ecdsa = &dev_ecdsa_vrfy_asn1;
#ifdef TLS_FULL
	br_ssl_client_init_full(cc, xc, anchors, nanchors);
#else
	static const uint16_t suites[] = {
#ifdef TLS_CHACHA
		BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
		BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
#endif
#ifdef TLS_GCM
		BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
		BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
#endif
	};

	br_ssl_client_zero(cc);
	br_ssl_engine_set_versions(&cc->eng, BR_TLS12, BR_TLS12);
	br_x509_minimal_init(xc, &br_sha256_vtable, anchors, nanchors);
	br_ssl_engine_set_suites(&cc->eng, suites, sizeof suites / sizeof suites[0]);
	br_ssl_client_set_rsapub(cc, rsapub);
	br_ssl_engine_set_rsavrfy(&cc->eng, rsavrfy);
	br_ssl_engine_set_ec(&cc->eng, iec);
	br_ssl_engine_set_ecdsa(&cc->eng, ecdsa);
	br_x509_minimal_set_rsa(xc, rsavrfy);
	br_x509_minimal_set_ecdsa(xc, iec, ecdsa);
	br_ssl_engine_set_hash(&cc->eng, br_sha256_ID, &br_sha256_vtable);
	br_x509_minimal_set_hash(xc, br_sha256_ID, &br_sha256_vtable);
#ifdef TLS_SHA384
	br_ssl_engine_set_hash(&cc->eng, br_sha384_ID, &br_sha384_vtable);
	br_x509_minimal_set_hash(xc, br_sha384_ID, &br_sha384_vtable);
#endif
	br_ssl_engine_set_x509(&cc->eng, &xc->vtable);
	br_ssl_engine_set_prf_sha256(&cc->eng, &br_tls12_sha256_prf);
#ifdef TLS_GCM
	if (cap >= 0 && cap & 020 && !(no && strchr(no, 'r')))	/* the crypto accelerator of kek does a record at a time (recdev.c) */
		br_ssl_engine_set_gcm(&cc->eng, &dev_in_gcm_vtable, &dev_out_gcm_vtable);
	else
		br_ssl_engine_set_gcm(&cc->eng, &br_sslrec_in_gcm_vtable, &br_sslrec_out_gcm_vtable);
	br_ssl_engine_set_aes_ctr(&cc->eng, &br_aes_small_ctr_vtable);
	br_ssl_engine_set_ghash(&cc->eng, &br_ghash_ctmul);
#endif
#ifdef TLS_CHACHA
	if (cap >= 0 && cap & 040 && !(no && strchr(no, 'r')))
		br_ssl_engine_set_chapol(&cc->eng, &dev_in_chapol_vtable, &dev_out_chapol_vtable);
	else
		br_ssl_engine_set_chapol(&cc->eng, &br_sslrec_in_chapol_vtable, &br_sslrec_out_chapol_vtable);
	br_ssl_engine_set_chacha20(&cc->eng, &br_chacha20_ct_run);
	br_ssl_engine_set_poly1305(&cc->eng, &br_poly1305_i15_run);
#endif
#endif
}

/* ---- no checking: the key is taken from the first certificate ---- */

typedef struct {
	const br_x509_class *vtable;
	br_x509_decoder_context dec;
	int first, ok;
	br_x509_pkey pk;
	unsigned char keybuf[600];	/* the key, copied: the decoder's is in its stack */
} nocheck;

static void nc_start_chain(const br_x509_class **c, const char *name)
{
	nocheck *n = (nocheck *)c;
	(void)name;
	n->first = 1;
	n->ok = 0;
}
static void nc_start_cert(const br_x509_class **c, uint32_t len)
{
	nocheck *n = (nocheck *)c;
	(void)len;
	if (n->first)
		br_x509_decoder_init(&n->dec, 0, 0);
}
static void nc_append(const br_x509_class **c, const unsigned char *b, size_t len)
{
	nocheck *n = (nocheck *)c;
	if (n->first)
		br_x509_decoder_push(&n->dec, b, len);
}
static void nc_end_cert(const br_x509_class **c)
{
	nocheck *n = (nocheck *)c;
	if (n->first) {
		n->first = 0;
		if (br_x509_decoder_last_error(&n->dec) == 0) {
			const br_x509_pkey *k = br_x509_decoder_get_pkey(&n->dec);
			if (k)
				n->ok = 1, n->pk = *k;
		}
	}
}
static unsigned nc_end_chain(const br_x509_class **c)
{
	nocheck *n = (nocheck *)c;
	return n->ok ? 0 : BR_ERR_X509_EXPIRED;
}
static const br_x509_pkey *nc_get_pkey(const br_x509_class *const *c, unsigned *usages)
{
	nocheck *n = (nocheck *)c;
	if (usages)
		*usages = BR_KEYTYPE_KEYX | BR_KEYTYPE_SIGN;
	return n->ok ? &n->pk : 0;
}
static const br_x509_class nocheck_class = {
	sizeof(nocheck), nc_start_chain, nc_start_cert, nc_append, nc_end_cert, nc_end_chain, nc_get_pkey
};

/* ---- trust anchors from a PEM file ---- */

struct pemctx {
	br_x509_decoder_context dec;
	unsigned char *der;
	size_t dlen, dmax;
};

static void dnappend(void *ctx, const void *b, size_t n)
{
	(void)ctx;
	if (dnn + n > dnmax) {
		dnmax = dnn + n + 64;
		dnb = realloc(dnb, dnmax);
	}
	if (dnb)
		memcpy(dnb + dnn, b, n), dnn += n;
}

static int addanchor(const unsigned char *der, size_t len)
{
	br_x509_decoder_context d;
	br_x509_trust_anchor *a;
	const br_x509_pkey *k;
	unsigned char *dn = 0;
	size_t dnlen = 0;

	dnn = 0;
	br_x509_decoder_init(&d, dnappend, 0);
	br_x509_decoder_push(&d, der, len);
	k = br_x509_decoder_get_pkey(&d);
	if (!k || !dnb)
		return 0;
	dn = malloc(dnn);
	if (!dn)
		return 0;
	memcpy(dn, dnb, dnn);
	dnlen = dnn;
	a = realloc(anchors, (nanchors + 1) * sizeof *a);
	if (!a) {
		free(dn);
		return 0;
	}
	anchors = a;
	a += nanchors;
	memset(a, 0, sizeof *a);
	a->dn.data = dn;
	a->dn.len = dnlen;
	if (br_x509_decoder_isCA(&d))
		a->flags |= BR_X509_TA_CA;
	if (k->key_type == BR_KEYTYPE_RSA) {
		a->pkey.key_type = BR_KEYTYPE_RSA;
		a->pkey.key.rsa.nlen = k->key.rsa.nlen;
		a->pkey.key.rsa.elen = k->key.rsa.elen;
		a->pkey.key.rsa.n = malloc(k->key.rsa.nlen + k->key.rsa.elen);
		if (!a->pkey.key.rsa.n) {
			free(dn);
			return 0;
		}
		memcpy(a->pkey.key.rsa.n, k->key.rsa.n, k->key.rsa.nlen);
		a->pkey.key.rsa.e = a->pkey.key.rsa.n + k->key.rsa.nlen;
		memcpy(a->pkey.key.rsa.e, k->key.rsa.e, k->key.rsa.elen);
	} else if (k->key_type == BR_KEYTYPE_EC) {
		a->pkey.key_type = BR_KEYTYPE_EC;
		a->pkey.key.ec.curve = k->key.ec.curve;
		a->pkey.key.ec.qlen = k->key.ec.qlen;
		a->pkey.key.ec.q = malloc(k->key.ec.qlen);
		if (!a->pkey.key.ec.q) {
			free(dn);
			return 0;
		}
		memcpy(a->pkey.key.ec.q, k->key.ec.q, k->key.ec.qlen);
	} else {
		free(dn);
		return 0;
	}
	nanchors++;
	return 1;
}

static void pemout(void *ctx, const void *b, size_t n)
{
	struct pemctx *p = ctx;
	if (p->dlen + n > p->dmax) {
		p->dmax = p->dlen + n + 512;
		p->der = realloc(p->der, p->dmax);
	}
	if (p->der)
		memcpy(p->der + p->dlen, b, n), p->dlen += n;
}

static int trust(const char *file)
{
	br_pem_decoder_context pc;
	struct pemctx p;
	unsigned char buf[256];
	int fd, n, got = 0, in = 0;
	size_t used, off;

	fd = open(file, O_RDONLY);
	if (fd < 0)
		return -1;
	memset(&p, 0, sizeof p);
	br_pem_decoder_init(&pc);
	while ((n = read(fd, buf, sizeof buf)) > 0) {
		off = 0;
		while (off < (size_t)n) {
			used = br_pem_decoder_push(&pc, buf + off, n - off);
			off += used;
			switch (br_pem_decoder_event(&pc)) {
			case BR_PEM_BEGIN_OBJ:
				in = !strcmp(br_pem_decoder_name(&pc), "CERTIFICATE");
				if (in) {
					p.dlen = 0;
					br_pem_decoder_setdest(&pc, pemout, &p);
				} else
					br_pem_decoder_setdest(&pc, 0, 0);
				break;
			case BR_PEM_END_OBJ:
				if (in && addanchor(p.der, p.dlen))
					got++;
				in = 0;
				break;
			case BR_PEM_ERROR:
				close(fd);
				free(p.der);
				return -1;
			}
		}
	}
	close(fd);
	free(p.der);
	return got;
}

/* ---- the news for tls_open, and the pump ---- */

static void news(const char *s)
{
	write(4, s, strlen(s));
}

static const struct {
	int code;
	const char *text;
} errs[] = {
	{ BR_ERR_X509_EXPIRED, "certificate expired (or the clock is wrong)" },
	{ BR_ERR_X509_NOT_TRUSTED, "certificate not trusted: its CA is not in the file" },
	{ BR_ERR_X509_BAD_SERVER_NAME, "certificate is for another name" },
	{ BR_ERR_X509_INVALID_VALUE, "bad certificate" },
	{ BR_ERR_X509_UNSUPPORTED, "certificate uses something unsupported" },
	{ BR_ERR_X509_WEAK_PUBLIC_KEY, "weak key in certificate" },
	{ BR_ERR_X509_BAD_SIGNATURE, "bad signature in certificate" },
	{ BR_ERR_X509_TIME_UNKNOWN, "the time is not known" },
	{ BR_ERR_X509_EMPTY_CHAIN, "no certificate" },
	{ BR_ERR_X509_NOT_CA, "certificate chain: not a CA" },
	{ BR_ERR_X509_FORBIDDEN_KEY_USAGE, "certificate key not for this use" },
	{ BR_ERR_X509_CRITICAL_EXTENSION, "certificate has an extension not understood" },
	{ BR_ERR_X509_DN_MISMATCH, "certificate chain: names do not match" },
	{ BR_ERR_X509_LIMIT_EXCEEDED, "certificate chain too long" },
	{ BR_ERR_UNSUPPORTED_VERSION, "the server speaks no TLS 1.2" },
	{ BR_ERR_NO_CLIENT_AUTH, "server wants a client certificate" },
	{ BR_ERR_BAD_CIPHER_SUITE, "no cipher suite in common" },
	{ BR_ERR_IO, "connection lost" },
};

static void fail(int code)
{
	unsigned i;

	strcpy(errbuf, "TLS error ");
	utoa(code, errbuf + 10);
	if (code >= BR_ERR_RECV_FATAL_ALERT && code < BR_ERR_RECV_FATAL_ALERT + 256) {
		strcpy(errbuf, "the server sent alert ");
		utoa(code - BR_ERR_RECV_FATAL_ALERT, errbuf + 22);
	}
	for (i = 0; i < sizeof errs / sizeof errs[0]; i++)
		if (errs[i].code == code) {
			strcpy(errbuf, errs[i].text);
			break;
		}
	news(errbuf);
	_exit(1);
}

int main(int argc, char **argv)
{
	const char *ca = "/etc/ssl/ca.pem", *host;
	unsigned char seed[32];
	unsigned st;
	size_t len;
	unsigned char *b;
	int n, fd, eof = 0, up = 0;
	long now;
	struct pollfd pf[2];

	while (argc > 2 && argv[1][0] == '-') {
		if (!strcmp(argv[1], "-k"))
			insecure = 1;
		else if (!strcmp(argv[1], "-c") && argc > 3)
			ca = argv[2], argc--, argv++;
		else
			break;
		argc--, argv++;
	}
	if (argc != 2) {
		news("usage: tlsd [-k] [-c cafile] hostname");
		return 2;
	}
	host = argv[1];
	if (!insecure && trust(ca) <= 0) {
		news("no certificates in ");
		news(ca);
		return 1;
	}
	profile(&sc, &xc);
	if (insecure) {
		static nocheck nc;
		nc.vtable = &nocheck_class;
		br_ssl_engine_set_x509(&sc.eng, &nc.vtable);
	} else {
		now = time(0);
		br_x509_minimal_set_time(&xc, (uint32_t)(now / 86400 + 719528), (uint32_t)(now % 86400));
	}
	br_ssl_engine_set_buffer(&sc.eng, iobuf, sizeof iobuf, 0);
	fd = open("/dev/urandom", O_RDONLY);
	if (fd >= 0) {
		if (read(fd, seed, sizeof seed) == (int)sizeof seed)
			br_ssl_engine_inject_entropy(&sc.eng, seed, sizeof seed);
		close(fd);
	}
	now = time(0);
	br_ssl_engine_inject_entropy(&sc.eng, &now, sizeof now);
	br_ssl_client_reset(&sc, host, 0);

	for (;;) {
		st = br_ssl_engine_current_state(&sc.eng);
		if (st & BR_SSL_CLOSED) {
			n = br_ssl_engine_last_error(&sc.eng);
			if (n == BR_ERR_OK)
				return 0;
			if (!up)
				fail(n);
			return n != BR_ERR_IO;	/* a server that just closes (no close_notify) is common */
		}
		if (!up && (st & (BR_SSL_SENDAPP | BR_SSL_RECVAPP))) {
			up = 1;
			news("K");
		}
		if (st & BR_SSL_SENDREC) {
			b = br_ssl_engine_sendrec_buf(&sc.eng, &len);
			n = write(3, b, len);
			if (n <= 0)
				br_ssl_engine_fail(&sc.eng, BR_ERR_IO);
			else
				br_ssl_engine_sendrec_ack(&sc.eng, n);
			continue;
		}
		if (st & BR_SSL_RECVAPP) {
			b = br_ssl_engine_recvapp_buf(&sc.eng, &len);
			n = write(1, b, len);
			if (n <= 0)
				return 0;	/* the program has gone */
			br_ssl_engine_recvapp_ack(&sc.eng, n);
			continue;
		}
		pf[0].fd = (st & BR_SSL_RECVREC) ? 3 : -1;
		pf[0].events = POLLIN;
		pf[1].fd = (st & BR_SSL_SENDAPP) && !eof ? 0 : -1;
		pf[1].events = POLLIN;
		if (pf[0].fd < 0 && pf[1].fd < 0) {
			/* nothing to wait for but the other side's close */
			pf[0].fd = 3;
		}
		pf[0].revents = pf[1].revents = 0;
		if (kpoll(pf, 2, -1L) < 0)
			continue;
		if (pf[0].revents & (POLLIN | POLLHUP | POLLERR)) {
			b = br_ssl_engine_recvrec_buf(&sc.eng, &len);
			n = read(3, b, len);
			if (n <= 0)
				br_ssl_engine_fail(&sc.eng, BR_ERR_IO);	/* ends it, quietly if after a close_notify */
			else
				br_ssl_engine_recvrec_ack(&sc.eng, n);
		} else if (pf[1].revents & (POLLIN | POLLHUP | POLLERR)) {
			b = br_ssl_engine_sendapp_buf(&sc.eng, &len);
			n = read(0, b, len);
			if (n <= 0) {
				eof = 1;
				br_ssl_engine_close(&sc.eng);
			} else {
				br_ssl_engine_sendapp_ack(&sc.eng, n);
				br_ssl_engine_flush(&sc.eng, 0);
			}
		}
	}
}
