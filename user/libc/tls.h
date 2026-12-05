#pragma once

#include <stdint.h>

struct tls;

struct tls *tls_connect(int sock, const char *host, char *error, int error_size);
int64_t tls_send(struct tls *t, const void *buf, uint64_t len);
int64_t tls_recv(struct tls *t, void *buf, uint64_t len, int timeout_ms);
void tls_close(struct tls *t);
