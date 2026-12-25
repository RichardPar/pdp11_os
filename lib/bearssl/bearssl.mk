# BearSSL 0.6 (bearssl.org, MIT), as a package: "make bearssl-pkg", then "pkg install bearssl".
# Not on the disk images.  Included by the top Makefile.  See lib/bearssl/README.
BSL     := lib/bearssl
BSLO    := $O/lib/bearssl
BSLSRC  := $(shell find $(BSL)/src -name '*.c')
# ec_prime_i15.c is a copy of BearSSL's with a one-pass x*A + y*B (ecdsa verifies), in lib/bearssl
BSLSRC  := $(filter-out %/src/ec/ec_prime_i15.c,$(BSLSRC)) $(BSL)/ec_prime_i15.c
# br_i15_montymul, the inner loop of all the big-integer work, is in assembler (pdp/i15_montmul.s)
BSLMM   := $(BSLO)/i15_montmul.o $(BSLO)/i15_addsub.o $(BSLO)/ccopy.o $(BSLO)/pdouble.o
BSLOBJ  := $(patsubst $(BSL)/%.c,$(BSLO)/%.o,$(filter-out %/i15_montmul.c %/i15_add.c %/i15_sub.c %/ccopy.c,$(BSLSRC))) $(BSLMM)
BSLSRC  += $(BSL)/recdev.c $(BSL)/pkdev.c	# in tlsd only: the library has no use for it
BSLINC  := -I$(BSL)/src -I$(BSL)/inc -I$(BSL)
# 16-bit int and no 64-bit multiplies worth having: BR_64=0 and BR_LOMUL=1 keep it all in 32 bits
# The ciphers (TLS_CHACHA, TLS_GCM) and SHA-384 (TLS_SHA384) tlsd offers; the overlays hold them all.
TLSDEF  ?= -DTLS_CHACHA -DTLS_GCM -DTLS_SHA384
BSLFLAGS := $(COMMON) $(TLSDEF) -w -DBR_64=0 -DBR_LOMUL=1 $(BSLINC)

$(BSLO)/%.o: $(BSL)/%.c $(BSL)/src/config.h config.mk | check-cross
	@mkdir -p $(@D)
	$(CC) $(BSLFLAGS) -c -o $@ $<
# gcc 14 stops with an internal error on SHA-384/512 at -Os
$(BSLO)/src/hash/sha2big.o: $(BSL)/src/hash/sha2big.c config.mk | check-cross
	@mkdir -p $(@D)
	$(CC) $(BSLFLAGS) -O1 -c -o $@ $<
$(BSLO)/tls.o: $(BSL)/tls.c $(BSL)/tls.h | check-cross
	@mkdir -p $(@D)
	$(CC) $(COMMON) -I$(BSL) -c -o $@ $<
$(BSLO)/tlsd.o: $(BSL)/tlsd.c $(BSL)/src/config.h | check-cross
	@mkdir -p $(@D)
	$(CC) $(BSLFLAGS) -c -o $@ $<
$(BSLO)/tget.o: $(BSL)/tget.c $(BSL)/tls.h | check-cross
	@mkdir -p $(@D)
	$(CC) $(COMMON) -I$(BSL) -c -o $@ $<

$(BSLO)/%.o: $(BSL)/pdp/%.s | check-cross
	@mkdir -p $(@D)
	$(AS) -o $@ $<
$O/libbearssl.a: $(BSLOBJ)
	rm -f $@
	$(AR) rcs $@ $^
$O/libtls.a: $(BSLO)/tls.o
	rm -f $@
	$(AR) rcs $@ $^
# tlsd: all of BearSSL, in two overlays (ld -Z) of some 38 KB each, so that with both cipher suites and
# SHA-384 it still fits.  Grouped by who calls whom: the handshake, records, PRF, hashes and ciphers (1);
# certificates, big integers, EC, RSA, ECDSA, SHA-384 and Poly1305 (2), whose heavy work stays inside
# one overlay.  A call from one into the other costs about a system call.  ovfix.py makes the static
# functions that BearSSL's tables point at global, as overlays need.
BSLOV1 := recdev ssl_hs_client ssl_engine ssl_client prf prf_sha256 ssl_rec_chapol ssl_rec_gcm hmac hmac_drbg \
          multihash sha2small pemdec chacha20_ct ghash_ctmul aes_common aes_small_ctr aes_small_enc \
          dec32be enc32be dec64be enc64be sysrng
BSLOV2 := pkdev x509_minimal x509_decoder sha2big ec_prime_i15 ec_secp256r1 ec_secp384r1 ec_secp521r1 ecdsa_atr \
          ecdsa_i15_bits ecdsa_i15_vrfy_asn1 ecdsa_i15_vrfy_raw rsa_i15_pkcs1_vrfy rsa_i15_pub \
          rsa_pkcs1_sig_unpad poly1305_i15 i15_bitlen i15_decmod i15_decode i15_encode i15_fmont \
          i15_iszero i15_modpow i15_modpow2 i15_muladd i15_ninv15 i15_rshift i15_tmont
define BSLOVRULE
$$(BSLO)/ov/$(1).c: $$(firstword $$(filter %/$(1).c,$$(BSLSRC))) $$(BSL)/ovfix.py
	@mkdir -p $$(@D)
	python3 $$(BSL)/ovfix.py $$< $$@ 2>/dev/null
$$(BSLO)/ov/$(1).o: $$(BSLO)/ov/$(1).c $$(BSL)/src/config.h | check-cross
	$$(CC) $$(BSLFLAGS) $$(BSLXF) -c -o $$@ $$<
endef
$(foreach n,$(BSLOV1) $(BSLOV2),$(eval $(call BSLOVRULE,$(n))))
$(BSLO)/ov/sha2big.o: BSLXF := -O1
BSLOVO1 := $(addprefix $(BSLO)/ov/,$(addsuffix .o,$(BSLOV1)))
BSLOVO2 := $(addprefix $(BSLO)/ov/,$(addsuffix .o,$(BSLOV2))) $(BSLMM)
$(BSLO)/tlsd: $(BSLO)/tlsd.o $(BSLOVO1) $(BSLOVO2) $O/lib/crt/crt0.o $O/libc.a $O/ld.host
	$O/ld.host -o $@ $O/lib/crt/crt0.o $< -Z $(BSLOVO1) -Z $(BSLOVO2) -Y $O/libc.a $(LIBGCC)
$(BSLO)/kat.o: $(BSL)/kat.c $(BSL)/kat_vec.h | check-cross
	@mkdir -p $(@D)
	$(CC) $(BSLFLAGS) -I$(BSL) -c -o $@ $<
$(BSLO)/tlskat: $(BSLO)/kat.o $O/libbearssl.a $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -s -o $@ $O/lib/crt/crt0.o $< $O/libbearssl.a $O/libc.a $(LIBGCC)
$(BSLO)/tget: $(BSLO)/tget.o $O/libtls.a $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -s -o $@ $O/lib/crt/crt0.o $< $O/libtls.a $O/libc.a $(LIBGCC)
$(BSLO)/tlsrec.o: $(BSL)/tlsrec.c $(BSL)/src/config.h | check-cross
	$(CC) $(BSLFLAGS) -c -o $@ $<
$(BSLO)/recdev.o: $(BSL)/recdev.c $(BSL)/src/config.h | check-cross
	$(CC) $(BSLFLAGS) -c -o $@ $<
$(BSLO)/pkdev.o: $(BSL)/pkdev.c $(BSL)/src/config.h | check-cross
	$(CC) $(BSLFLAGS) -c -o $@ $<
# the assembler br_i15_montymul against the C one, bit for bit, and how long each takes: tlsmm in kek or simh
$(BSLO)/tlsmm.o: $(BSL)/tlsmm.c $(BSL)/src/config.h | check-cross
	$(CC) $(BSLFLAGS) -c -o $@ $<
$(BSLO)/mmref.o: $(BSL)/src/int/i15_montmul.c $(BSL)/src/config.h | check-cross
	$(CC) $(BSLFLAGS) -Dbr_i15_montymul=ref_i15_montymul -c -o $@ $<
$(BSLO)/addref.o: $(BSL)/src/int/i15_add.c $(BSL)/src/config.h | check-cross
	$(CC) $(BSLFLAGS) -Dbr_i15_add=ref_i15_add -c -o $@ $<
$(BSLO)/subref.o: $(BSL)/src/int/i15_sub.c $(BSL)/src/config.h | check-cross
	$(CC) $(BSLFLAGS) -Dbr_i15_sub=ref_i15_sub -c -o $@ $<
$(BSLO)/ccref.o: $(BSL)/src/codec/ccopy.c $(BSL)/src/config.h | check-cross
	$(CC) $(BSLFLAGS) -Dbr_ccopy=ref_ccopy -c -o $@ $<
TLSMMO := $(BSLO)/tlsmm.o $(BSLO)/mmref.o $(BSLO)/addref.o $(BSLO)/subref.o $(BSLO)/ccref.o
$(BSLO)/tlsmm: $(TLSMMO) $O/libbearssl.a $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -s -o $@ $O/lib/crt/crt0.o $(TLSMMO) $O/libbearssl.a $O/libc.a $(LIBGCC)
# where the time goes in the software P-256 multiplication (see tlsprof.c)
$(BSLO)/tlsprof.o: $(BSL)/tlsprof.c $(BSL)/src/config.h | check-cross
	$(CC) $(BSLFLAGS) -c -o $@ $<
$(BSLO)/pfec.o: $(BSL)/ec_prime_i15.c $(BSL)/src/config.h | check-cross
	$(CC) $(BSLFLAGS) -Dbr_ec_prime_i15=pf_ec -Dbr_i15_add=pf_add -Dbr_i15_sub=pf_sub -Dbr_i15_montymul=pf_mm \
		-Dbr_i15_encode=pf_enc -Dbr_i15_decode_mod=pf_dec -Dbr_i15_iszero=pf_isz -Dbr_i15_modpow=pf_mp -c -o $@ $<
$(BSLO)/tlsprof: $(BSLO)/tlsprof.o $(BSLO)/pfec.o $O/libbearssl.a $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -s -o $@ $O/lib/crt/crt0.o $(BSLO)/tlsprof.o $(BSLO)/pfec.o $O/libbearssl.a $O/libc.a $(LIBGCC)
# the records of recdev.c with the accelerator, against BearSSL's own: root, in kek (see tlsrec.c)
$(BSLO)/tlsrec: $(BSLO)/tlsrec.o $(BSLO)/recdev.o $(BSLO)/pkdev.o $O/libbearssl.a $O/lib/crt/crt0.o $O/libc.a
	$(LD) -z -Ttext 0 -e _start -s -o $@ $O/lib/crt/crt0.o $(BSLO)/tlsrec.o $(BSLO)/recdev.o $(BSLO)/pkdev.o $O/libbearssl.a $O/libc.a $(LIBGCC)
bearssl-bins: $(BSLO)/tlsd $(BSLO)/tget $(BSLO)/tlskat $(BSLO)/tlsrec $(BSLO)/tlsmm $(BSLO)/tlsprof $O/libtls.a
.PHONY: bearssl-bins

BSLVER  := 0.6
BSLROOT := $(BSLO)/pkgroot
BSLPKG  := $O/pkg/bearssl-$(BSLVER).pkg
$(BSLPKG): bearssl-bins $(BSL)/etc/ca.pem $(BSL)/tls.h $(BSL)/README tools/mkpkg.py
	rm -rf $(BSLROOT)
	mkdir -p $(BSLROOT)/bin $(BSLROOT)/lib $(BSLROOT)/usr/include $(BSLROOT)/usr/doc $(BSLROOT)/etc/ssl
	install -m 0755 $(BSLO)/tget $(BSLO)/tlsd $(BSLO)/tlskat $(BSLO)/tlsrec $(BSLO)/tlsmm $(BSLROOT)/bin
	install -m 0644 $O/libtls.a $(BSLROOT)/lib
	install -m 0644 $(BSL)/etc/ca.pem $(BSLROOT)/etc/ssl
	install -m 0644 $(BSL)/tls.h $(BSLROOT)/usr/include
	install -m 0644 $(BSL)/README $(BSLROOT)/usr/doc/bearssl
	python3 tools/mkpkg.py pkg bearssl $(BSLVER) $(BSLROOT) $O/pkg -m "TLS 1.2 client (BearSSL): libtls, tlsd, tget"
	python3 tools/mkpkg.py index $O/pkg
bearssl-pkg: $(BSLPKG)
.PHONY: bearssl-pkg
clean-bearssl:
	rm -rf $(BSLO) $O/libbearssl.a $O/libtls.a
.PHONY: clean-bearssl
$(BSLO)/ov/ec_prime_i15.o $(BSLO)/ec_prime_i15.o $(BSLO)/pfec.o: $(BSL)/p256comb.h $(BSL)/p256gw.h
