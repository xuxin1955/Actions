/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UDX_NOTIFY_COMMON_H
#define UDX_NOTIFY_COMMON_H
#define _GNU_SOURCE
#include <json-c/json.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

typedef struct json_object J;

extern _Thread_local char notify_error[512];
int errorf(const char *format, ...) __attribute__((format(printf, 1, 2)));
double mono(void);
int random_hex(char *out, size_t bytes);
bool text_equal(const char *a, const char *b);
J *get(J *o, const char *key);
const char *str(J *o, const char *key);
void string(J *o, const char *key, const char *value);
void integer(J *o, const char *key, int64_t value);
void boolean(J *o, const char *key, bool value);
void real(J *o, const char *key, double value);
bool keys(J *o, const char *const *names, size_t count);
J *parse_json(const char *data, size_t length);
J *read_json(const char *path, size_t maximum);
int atomic_json(const char *path, J *value, bool durable);
int mkdir_private(const char *path);
int command_run(const char *const argv[], const char *input, unsigned timeout_ms, size_t maximum,
		char **output);
int64_t unix_now(void);
/* HTTP and cryptography helpers (curl + OpenSSL are linked already). */
int http_json(const char *method, const char *url, const char *body, const char *const headers[],
	      size_t header_count, char **response, unsigned timeout_ms);
int hmac_sha256_hex(const char *key, const void *data, size_t length, char out[65]);
int hmac_sha256_base64(const char *key, const void *data, size_t length, char *out, size_t size);
size_t url_encode(const char *text, char *out, size_t size);
/* Scoring-based extraction from SMS content (verify.c). */
bool extract_verification_code(const char *content, char *out, size_t size);
/* UCI-backed configuration. Sections are returned keyed by type. */
J *notify_config_sections(void);
int notify_config_write(const char *section, const char *type, J *options);
int notify_config_delete(const char *section);
/* ubus helper for invoking remote objects. */
J *bus_call(const char *object, const char *method, J *args, unsigned timeout_ms);
int bus_send_event(const char *name);
#endif
