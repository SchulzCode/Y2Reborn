// SPDX-License-Identifier: MIT
#include "pair.h"
#include "vendor/ctr_drbg.h"
#include "vendor/entropy.h"
#include "vendor/sha256.h"
#include "vendor/ssl.h"
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context random;
    mbedtls_pk_context key;
    mbedtls_x509_crt cert;
    mbedtls_ssl_config config;
    mbedtls_ssl_context ssl;
    Pair *pair;
    int fd;
    int64_t expires, deadline;
} Listener;

static bool certificate(Listener *l, struct in_addr ip) {
    unsigned char serial[16], der[1024], hash[32];
    time_t start = time(NULL) - 300, end = start + 86400;
    struct tm utc;
    char from[16], until[16];
    if (!gmtime_r(&start, &utc) || !strftime(from, sizeof(from), "%Y%m%d%H%M%S", &utc) ||
        !gmtime_r(&end, &utc) || !strftime(until, sizeof(until), "%Y%m%d%H%M%S", &utc))
        return false;
    if (mbedtls_ctr_drbg_seed(&l->random, mbedtls_entropy_func, &l->entropy, NULL, 0) ||
        mbedtls_ctr_drbg_random(&l->random, serial, sizeof(serial)) ||
        mbedtls_pk_setup(&l->key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) ||
        mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(l->key), mbedtls_ctr_drbg_random,
                            &l->random))
        return false;
    serial[0] = (serial[0] & 0x7fU) | 1U;
    mbedtls_x509write_cert writer;
    mbedtls_x509write_crt_init(&writer);
    mbedtls_x509write_crt_set_md_alg(&writer, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&writer, &l->key);
    mbedtls_x509write_crt_set_issuer_key(&writer, &l->key);
    mbedtls_x509_san_list san = {0};
    san.node.type = MBEDTLS_X509_SAN_IP_ADDRESS;
    san.node.san.unstructured_name.p = (unsigned char *)&ip;
    san.node.san.unstructured_name.len = sizeof(ip);
    const char *name = "CN=Audiobook Sync";
    int size = -1;
    if (!mbedtls_x509write_crt_set_serial_raw(&writer, serial, sizeof(serial)) &&
        !mbedtls_x509write_crt_set_validity(&writer, from, until) &&
        !mbedtls_x509write_crt_set_subject_name(&writer, name) &&
        !mbedtls_x509write_crt_set_issuer_name(&writer, name) &&
        !mbedtls_x509write_crt_set_subject_alternative_name(&writer, &san))
        size = mbedtls_x509write_crt_der(&writer, der, sizeof(der), mbedtls_ctr_drbg_random, &l->random);
    mbedtls_x509write_crt_free(&writer);
    if (size <= 0 || (size_t)size > sizeof(der))
        return false;
    unsigned char *data = der + sizeof(der) - (size_t)size;
    if (mbedtls_x509_crt_parse_der(&l->cert, data, (size_t)size) ||
        mbedtls_sha256(data, (size_t)size, hash, 0))
        return false;
    for (size_t i = 0; i < sizeof(hash); i++)
        snprintf(l->pair->fingerprint + 2 * i, 3, "%02X", hash[i]);
    uint32_t pin;
    if (mbedtls_ctr_drbg_random(&l->random, (unsigned char *)&pin, sizeof(pin)))
        return false;
    snprintf(l->pair->pin, sizeof(l->pair->pin), "%06u", (unsigned)(pin % 1000000U));
    return true;
}

static bool configure(Listener *l, struct in_addr ip) {
    mbedtls_entropy_init(&l->entropy);
    mbedtls_ctr_drbg_init(&l->random);
    mbedtls_pk_init(&l->key);
    mbedtls_x509_crt_init(&l->cert);
    mbedtls_ssl_config_init(&l->config);
    mbedtls_ssl_init(&l->ssl);
    if (!certificate(l, ip) ||
        mbedtls_ssl_config_defaults(&l->config, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT))
        return false;
    mbedtls_ssl_conf_rng(&l->config, mbedtls_ctr_drbg_random, &l->random);
    mbedtls_ssl_conf_min_tls_version(&l->config, MBEDTLS_SSL_VERSION_TLS1_2);
    return !mbedtls_ssl_conf_own_cert(&l->config, &l->cert, &l->key) &&
           !mbedtls_ssl_setup(&l->ssl, &l->config);
}

static bool private_ip(struct in_addr ip) {
    uint32_t n = ntohl(ip.s_addr);
    return (n >> 24) == 10 || (n >> 20) == 0xac1 || (n >> 16) == 0xc0a8;
}

union Address {
    struct sockaddr generic;
    struct sockaddr_in ipv4;
};

static int bind_private(struct sockaddr_in *addr) {
    // A UDP route lookup sends no packet.
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    union Address route = {
        .ipv4 = {.sin_family = AF_INET, .sin_port = htons(9), .sin_addr.s_addr = htonl(0xc0000201U)}};
    socklen_t size = sizeof(*addr);
    bool ok = !connect(fd, &route.generic, sizeof(route.ipv4)) &&
              !getsockname(fd, (struct sockaddr *)addr, &size) && private_ip(addr->sin_addr);
    close(fd);
    if (!ok)
        return -1;
    fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return -1;
    addr->sin_port = 0;
    if (!bind(fd, (struct sockaddr *)addr, sizeof(*addr)) && !listen(fd, 3) &&
        !getsockname(fd, (struct sockaddr *)addr, &size))
        return fd;
    close(fd);
    return -1;
}

static bool available(Listener *l, short events) {
    struct pollfd p = {.fd = l->fd, .events = events};
    while (!atomic_load(&l->pair->stop) && y2_ms() < l->deadline && y2_ms() < l->expires) {
        int n = poll(&p, 1, 100);
        if (n > 0)
            return (p.revents & events) != 0;
        if (n < 0 && errno != EINTR)
            break;
    }
    return false;
}

static int send_bytes(void *ctx, const unsigned char *data, size_t size) {
    Listener *l = ctx;
    if (!available(l, POLLOUT))
        return MBEDTLS_ERR_SSL_TIMEOUT;
    ssize_t n = send(l->fd, data, size, MSG_NOSIGNAL);
    return n < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : (int)n;
}

static int read_bytes(void *ctx, unsigned char *data, size_t size) {
    Listener *l = ctx;
    if (!available(l, POLLIN))
        return MBEDTLS_ERR_SSL_TIMEOUT;
    ssize_t n = recv(l->fd, data, size, 0);
    return n < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : (int)n;
}

static bool write_all(Listener *l, const char *text) {
    size_t remaining = strlen(text);
    while (remaining) {
        int n = mbedtls_ssl_write(&l->ssl, (const unsigned char *)text, remaining);
        if (n <= 0)
            return false;
        text += n;
        remaining -= (size_t)n;
    }
    return true;
}

static void reply(Listener *l, const char *status, const char *body) {
    char headers[512];
    snprintf(headers, sizeof(headers),
             "HTTP/1.1 %s\r\nContent-Type: text/html; charset=utf-8\r\n"
             "Connection: close\r\nContent-Length: %zu\r\nCache-Control: no-store\r\n"
             "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; frame-ancestors "
             "'none'; form-action 'self'\r\n"
             "Referrer-Policy: no-referrer\r\n\r\n",
             status, strlen(body));
    if (write_all(l, headers) && write_all(l, body))
        (void)mbedtls_ssl_close_notify(&l->ssl);
}

static bool valid_length(const char *value) {
    return *value && strlen(value) <= 5 && !value[strspn(value, "0123456789")];
}

// One form per connection. Refuse ambiguous framing and foreign hosts.
static int form_size(char *request, const char *host) {
    bool same = false, form = false;
    int length = -1;
    char *state;
    char *line = strtok_r(request, "\r\n", &state);
    if (!line)
        return -1;
    bool post = !strcmp(line, "POST / HTTP/1.1");
    if (!post && strcmp(line, "GET / HTTP/1.1"))
        return -1;
    while ((line = strtok_r(NULL, "\r\n", &state))) {
        char *value = strchr(line, ':');
        if (!value)
            return -1;
        *value++ = 0;
        value += strspn(value, " \t");
        if (!strcasecmp(line, "Host")) {
            if (same || strcmp(value, host))
                return -1;
            same = true;
        } else if (!strcasecmp(line, "Content-Length")) {
            if (length >= 0 || !valid_length(value))
                return -1;
            length = (int)strtol(value, NULL, 10);
        } else if (!strcasecmp(line, "Transfer-Encoding"))
            return -1;
        else if (!strcasecmp(line, "Content-Type"))
            form = !strcasecmp(value, "application/x-www-form-urlencoded");
    }
    if (!same)
        return -1;
    if (!post)
        return length <= 0 ? 0 : -1;
    return form && length > 0 && length <= 16384 ? length : -1;
}

static bool submit_form(Listener *l, char *body, int *attempts) {
    if (!accept_form(&l->pair->input, body, l->pair->pin) ||
        (l->pair->key_only && !l->pair->input.key)) {
        (*attempts)--;
        reply(l, "403 Forbidden", "Check your pairing code and details. Go back to retry.");
        return false;
    }
    reply(l, "200 OK", "Received. Check your player for the sign-in result.");
    return true;
}

// Some scanners open the displayed IP and port over HTTP. Never serve the form there.
static void redirect_get(Listener *l, char *buffer) {
    size_t used = 0;
    while (used < 8192) {
        int n = read_bytes(l, (unsigned char *)buffer + used, 8192 - used);
        if (n <= 0 || memchr(buffer + used, 0, (size_t)n))
            return;
        used += (size_t)n;
        buffer[used] = 0;
        char *end = strstr(buffer, "\r\n\r\n");
        if (!end)
            continue;
        if (end + 4 != buffer + used || form_size(buffer, l->pair->host) != 0)
            return;
        char response[192];
        snprintf(response, sizeof(response),
                 "HTTP/1.1 302 Found\r\nLocation: https://%s/\r\nCache-Control: no-store\r\n"
                 "Content-Length: 0\r\nConnection: close\r\n\r\n",
                 l->pair->host);
        size_t sent = 0;
        while (sent < strlen(response)) {
            n = send_bytes(l, (const unsigned char *)response + sent, strlen(response) - sent);
            if (n <= 0)
                return;
            sent += (size_t)n;
        }
        return;
    }
}

static bool serve_request(Listener *l, const char *page, int *attempts, char *buffer) {
    char first;
    if (!available(l, POLLIN) || recv(l->fd, &first, 1, MSG_PEEK) != 1)
        return false;
    if (first == 'G') {
        redirect_get(l, buffer);
        return false;
    }
    if (mbedtls_ssl_session_reset(&l->ssl))
        return false;
    mbedtls_ssl_set_bio(&l->ssl, l, send_bytes, read_bytes, NULL);
    if (mbedtls_ssl_handshake(&l->ssl))
        return false;
    size_t used = 0;
    char *body = NULL;
    int length = 0;
    while (!body || used < (size_t)(body - buffer) + (size_t)length) {
        int n = mbedtls_ssl_read(&l->ssl, (unsigned char *)buffer + used, 24576 - used);
        if (n <= 0 || memchr(buffer + used, 0, (size_t)n))
            return false;
        used += (size_t)n;
        buffer[used] = 0;
        if (body)
            continue;
        char *end = strstr(buffer, "\r\n\r\n");
        if (!end) {
            if (used >= 8192)
                return false;
            continue;
        }
        if (end - buffer > 8188)
            return false;
        body = end + 4;
        *end = 0;
        length = form_size(buffer, l->pair->host);
        if (length < 0) {
            reply(l, "400 Bad Request", "Invalid request.");
            return false;
        }
        if (!length) {
            reply(l, "200 OK", page);
            return false;
        }
    }
    if (used != (size_t)(body - buffer) + (size_t)length || y2_ms() >= l->expires ||
        atomic_load(&l->pair->stop))
        return false;
    return submit_form(l, body, attempts);
}

static const char *listen_for_phone(Listener *l, int server, struct sockaddr_in address,
                                    const char *page) {
    char ip[INET_ADDRSTRLEN], url[48], buffer[24577];
    uint8_t temp[sizeof(l->pair->qr)];
    if (!inet_ntop(AF_INET, &address.sin_addr, ip, sizeof(ip)))
        return "Cannot determine Wi-Fi address.";
    snprintf(l->pair->host, sizeof(l->pair->host), "%s:%u", ip, (unsigned)ntohs(address.sin_port));
    snprintf(url, sizeof(url), "https://%s", l->pair->host);
    if (!qrcodegen_encodeText(url, temp, l->pair->qr, qrcodegen_Ecc_MEDIUM, 1, 4, qrcodegen_Mask_AUTO,
                              true))
        return "Cannot prepare QR code.";
    l->expires = y2_ms() + 15 * 60 * 1000;
    atomic_store(&l->pair->ready, true);
    int attempts = 5;
    while (attempts && !atomic_load(&l->pair->stop) && y2_ms() < l->expires) {
        struct pollfd p = {.fd = server, .events = POLLIN};
        if (poll(&p, 1, 100) <= 0)
            continue;
        union Address peer;
        socklen_t size = sizeof(peer);
        l->fd = accept(server, &peer.generic, &size);
        if (l->fd < 0)
            continue;
        l->deadline = y2_ms() + 5000;
        bool ok = private_ip(peer.ipv4.sin_addr) && serve_request(l, page, &attempts, buffer);
        explicit_bzero(buffer, sizeof(buffer));
        close(l->fd);
        if (ok)
            return NULL;
    }
    return attempts ? "Phone setup expired." : "Too many attempts. Start again.";
}

void *serve_phone(void *data) {
    Pair *pair = data;
    struct sockaddr_in address = {0};
    int server = bind_private(&address);
    pair->error = "Connect to a private Wi-Fi network.";
    if (server >= 0) {
        Listener *l = calloc(1, sizeof(*l));
        char *page = y2_asset("setup.txt", NULL);
        if (page && pair->key_only) {
            char *password = strstr(page, "<details name=\"auth\" open>");
            char *key = strstr(page, "<details name=\"auth\" >");
            if (password && key && key > password) {
                const char *end = strchr(key, '>');
                char *begin = strchr(password, '>');
                memmove(begin + 1, end + 1, strlen(end + 1) + 1);
            }
        }
        pair->error = "Unable to start HTTPS setup.";
        if (l) {
            l->pair = pair;
            if (configure(l, address.sin_addr) && page)
                pair->error = listen_for_phone(l, server, address, page);
            mbedtls_ssl_free(&l->ssl);
            mbedtls_ssl_config_free(&l->config);
            mbedtls_x509_crt_free(&l->cert);
            mbedtls_pk_free(&l->key);
            mbedtls_ctr_drbg_free(&l->random);
            mbedtls_entropy_free(&l->entropy);
            free(l);
        }
        free(page);
        close(server);
    }
    atomic_store(&pair->done, true);
    return NULL;
}
