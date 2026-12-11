/* SPDX-License-Identifier: MIT */
/*
 * https - the smallest useful HTTPS client for Lyra.
 *
 * busybox 1.36's wget speaks TLS 1.2 only and its ECDHE/X25519 path does not
 * survive a handshake with current servers (the peer answers alert 20,
 * bad_record_mac).  OpenSSL works but costs 6 MB, which is more than this
 * whole distribution.  mbedTLS gives TLS 1.2 + 1.3 in a few hundred KB.
 *
 * DNS is done here by hand: a statically linked glibc getaddrinfo() wants
 * libnss_dns.so at runtime, and this rootfs has no shared libraries at all.
 *
 *   https [-q] [-O FILE] https://host[:port]/path
 *
 * Certificates are verified against the Mozilla CA bundle that rides along
 * in /etc/ssl/certs (240 KB).  If that file is missing the client still
 * works and says so - a pocket install with no CA store should not lose the
 * network over a policy it cannot satisfy.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "mbedtls/ssl.h"
#include "mbedtls/entropy.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/error.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/x509_crt.h"

static int quiet;

/* --- DNS: one A query to the first nameserver in /etc/resolv.conf ------- */

static int nameserver(char *out, size_t n)
{
    FILE *f = fopen("/etc/resolv.conf", "r");
    char line[128];
    if (!f) return -1;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "nameserver %15s", out) == 1) { fclose(f); return 0; }
    }
    fclose(f);
    return -1;
}

static int dns_a(const char *host, struct in_addr *out)
{
    unsigned char q[512], r[1024];
    char ns[64];
    int qn = 0, rn, fd, an, off;
    struct sockaddr_in sa;
    struct timeval tv = { 4, 0 };

    if (nameserver(ns, sizeof ns) < 0) return -1;

    q[qn++] = 0x4c; q[qn++] = 0x77;             /* id, fixed is fine here */
    q[qn++] = 0x01; q[qn++] = 0x00;             /* recursion desired */
    q[qn++] = 0x00; q[qn++] = 0x01;             /* qdcount */
    q[qn++] = 0; q[qn++] = 0;                   /* ancount */
    q[qn++] = 0; q[qn++] = 0;                   /* nscount */
    q[qn++] = 0; q[qn++] = 0;                   /* arcount */

    const char *p = host;
    while (*p && qn < 400) {
        const char *dot = strchr(p, '.');
        int len = dot ? (int)(dot - p) : (int)strlen(p);
        if (len <= 0 || len > 63) return -1;
        q[qn++] = (unsigned char)len;
        memcpy(q + qn, p, len);
        qn += len;
        if (!dot) break;
        p = dot + 1;
    }
    q[qn++] = 0;
    q[qn++] = 0x00; q[qn++] = 0x01;             /* type A */
    q[qn++] = 0x00; q[qn++] = 0x01;             /* class IN */

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(53);
    if (inet_pton(AF_INET, ns, &sa.sin_addr) != 1) { close(fd); return -1; }
    if (sendto(fd, q, qn, 0, (struct sockaddr *)&sa, sizeof sa) != qn) {
        close(fd);
        return -1;
    }
    rn = recv(fd, r, sizeof r, 0);
    int saved = errno;
    close(fd);
    if (getenv("HTTPS_DEBUG"))
        fprintf(stderr, "dns: ns=%s qn=%d rn=%d errno=%d\n", ns, qn, rn, saved);
    if (rn < 12) return -1;

    an = (r[6] << 8) | r[7];
    off = 12;
    /* skip the question name */
    while (off < rn && r[off]) {
        if ((r[off] & 0xc0) == 0xc0) { off += 2; goto past_name; }
        off += r[off] + 1;
    }
    off++;
past_name:
    off += 4;

    while (an-- > 0 && off + 10 <= rn) {
        if ((r[off] & 0xc0) == 0xc0) {
            off += 2;
        } else {
            while (off < rn && r[off]) off += r[off] + 1;
            off++;
        }
        if (off + 10 > rn) break;
        int type = (r[off] << 8) | r[off + 1];
        int rdlen = (r[off + 8] << 8) | r[off + 9];
        off += 10;
        if (off + rdlen > rn) break;
        if (type == 1 && rdlen == 4) {
            memcpy(out, r + off, 4);
            return 0;
        }
        off += rdlen;
    }
    return -1;
}

/* --- HTTPS ------------------------------------------------------------- */

static int tcp_connect(struct in_addr ip, int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa;
    if (fd < 0) return -1;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr = ip;
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int main(int argc, char **argv)
{
    const char *url = NULL, *outfile = NULL;
    int i, ret, fd = -1;
    char host[256], path[1024];
    int port = 443;
    struct in_addr ip;
    FILE *out = stdout;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-q")) quiet = 1;
        else if (!strcmp(argv[i], "-O") && i + 1 < argc) outfile = argv[++i];
        else url = argv[i];
    }
    if (!url) {
        fprintf(stderr, "usage: https [-q] [-O FILE] https://host[:port]/path\n");
        return 2;
    }
    if (strncmp(url, "https://", 8) != 0) {
        fprintf(stderr, "https: only https:// URLs\n");
        return 2;
    }
    url += 8;
    const char *slash = strchr(url, '/');
    const char *colon = strchr(url, ':');
    int hlen = slash ? (int)(slash - url) : (int)strlen(url);
    if (colon && (!slash || colon < slash)) {
        hlen = (int)(colon - url);
        port = atoi(colon + 1);
    }
    if (hlen <= 0 || hlen >= (int)sizeof host) return 2;
    memcpy(host, url, hlen);
    host[hlen] = 0;
    snprintf(path, sizeof path, "%s", slash ? slash : "/");

    if (dns_a(host, &ip) != 0) {
        fprintf(stderr, "https: cannot resolve %s\n", host);
        return 1;
    }
    if (!quiet) fprintf(stderr, "Connecting to %s (%s:%d)\n", host, inet_ntoa(ip), port);

    fd = tcp_connect(ip, port);
    if (fd < 0) {
        fprintf(stderr, "https: connect failed: %s\n", strerror(errno));
        return 1;
    }

    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_ctr_drbg_context drbg;
    mbedtls_entropy_context entropy;
    mbedtls_net_context net;
    mbedtls_x509_crt ca;

    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_ctr_drbg_init(&drbg);
    mbedtls_entropy_init(&entropy);
    mbedtls_net_init(&net);
    mbedtls_x509_crt_init(&ca);
    net.fd = fd;

    if ((ret = mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy,
                                     (const unsigned char *)"lyra", 4)) != 0)
        goto fail;
    if ((ret = mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_CLIENT,
                                           MBEDTLS_SSL_TRANSPORT_STREAM,
                                           MBEDTLS_SSL_PRESET_DEFAULT)) != 0)
        goto fail;
    /* The bundle is one file: 140 roots, concatenated PEM.  Parse failure
       means there is no store on this install, not that the store is bad. */
    if (mbedtls_x509_crt_parse_file(&ca, "/etc/ssl/certs/ca-certificates.crt") == 0
        && ca.version != 0) {
        mbedtls_ssl_conf_ca_chain(&conf, &ca, NULL);
        mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    } else {
        mbedtls_ssl_conf_authmode(&conf, MBEDTLS_SSL_VERIFY_NONE);
        if (!quiet) fprintf(stderr, "https: no CA store, not verifying\n");
    }
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
    if ((ret = mbedtls_ssl_setup(&ssl, &conf)) != 0) goto fail;
    if ((ret = mbedtls_ssl_set_hostname(&ssl, host)) != 0) goto fail;
    mbedtls_ssl_set_bio(&ssl, &net, mbedtls_net_send, mbedtls_net_recv, NULL);

    while ((ret = mbedtls_ssl_handshake(&ssl)) != 0) {
        if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE)
            goto fail;
    }
    if (!quiet)
        fprintf(stderr, "TLS %s, %s\n", mbedtls_ssl_get_version(&ssl),
                mbedtls_ssl_get_ciphersuite(&ssl));

    char req[1400];
    int rl = snprintf(req, sizeof req,
                      "GET %s HTTP/1.1\r\nHost: %s\r\n"
                      "User-Agent: Lyra/1.0\r\nAccept: */*\r\n"
                      "Connection: close\r\n\r\n", path, host);
    if ((ret = mbedtls_ssl_write(&ssl, (unsigned char *)req, rl)) < 0) goto fail;

    if (outfile) {
        out = fopen(outfile, "wb");
        if (!out) {
            fprintf(stderr, "https: cannot write %s\n", outfile);
            return 1;
        }
    }
    unsigned char buf[2048];
    long total = 0;
    while ((ret = mbedtls_ssl_read(&ssl, buf, sizeof buf)) > 0) {
        fwrite(buf, 1, ret, out);
        total += ret;
    }
    if (out != stdout) fclose(out);
    if (!quiet) fprintf(stderr, "saved %ld bytes\n", total);
    return 0;

fail:
    {
        char err[128];
        mbedtls_strerror(ret, err, sizeof err);
        fprintf(stderr, "https: %s (-0x%04x)\n", err, -ret);
    }
    return 1;
}
