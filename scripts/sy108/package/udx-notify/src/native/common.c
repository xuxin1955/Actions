/* SPDX-License-Identifier: GPL-2.0-only */
#include "common.h"
#include <errno.h>
#include <fcntl.h>
#include <libubox/blobmsg_json.h>
#include <libubus.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <uci.h>
#include <unistd.h>

_Thread_local char notify_error[512];

int errorf(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	vsnprintf(notify_error, sizeof(notify_error), format, args);
	va_end(args);
	return -1;
}

double mono(void)
{
	struct timespec t;
	if (clock_gettime(CLOCK_MONOTONIC, &t))
		return 0;
	return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

int64_t unix_now(void)
{
	return (int64_t)time(NULL);
}

int random_hex(char *out, size_t bytes)
{
	static const char digits[] = "0123456789abcdef";
	unsigned char pool[32];
	if (bytes > sizeof(pool))
		bytes = sizeof(pool);
	int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
	if (fd < 0 || (ssize_t)read(fd, pool, bytes) != (ssize_t)bytes) {
		if (fd >= 0)
			close(fd);
		return errorf("Cannot read entropy: %s", strerror(errno));
	}
	close(fd);
	for (size_t i = 0; i < bytes; i++) {
		out[i * 2] = digits[pool[i] >> 4];
		out[i * 2 + 1] = digits[pool[i] & 0xf];
	}
	out[bytes * 2] = 0;
	return 0;
}

bool text_equal(const char *a, const char *b)
{
	return a && b && !strcmp(a, b);
}

J *get(J *o, const char *key)
{
	J *v = NULL;
	if (o && json_object_is_type(o, json_type_object))
		json_object_object_get_ex(o, key, &v);
	return v;
}

const char *str(J *o, const char *key)
{
	J *v = get(o, key);
	return v && json_object_is_type(v, json_type_string) ? json_object_get_string(v) : "";
}

void string(J *o, const char *key, const char *value)
{
	json_object_object_add(o, key, value ? json_object_new_string(value) : NULL);
}

void integer(J *o, const char *key, int64_t value)
{
	json_object_object_add(o, key, json_object_new_int64(value));
}

void boolean(J *o, const char *key, bool value)
{
	json_object_object_add(o, key, json_object_new_boolean(value));
}

void real(J *o, const char *key, double value)
{
	json_object_object_add(o, key, json_object_new_double(value));
}

bool keys(J *o, const char *const *names, size_t count)
{
	if (!o || !json_object_is_type(o, json_type_object))
		return false;
	for (size_t i = 0; i < count; i++)
		if (!get(o, names[i]))
			return false;
	return true;
}

J *parse_json(const char *data, size_t length)
{
	enum json_tokener_error error = json_tokener_success;
	J *value = json_tokener_parse_verbose(data, &error);
	(void)length;
	if (!value || !(json_object_is_type(value, json_type_object) ||
			json_object_is_type(value, json_type_array))) {
		json_object_put(value);
		return NULL;
	}
	return value;
}

static int write_all(int fd, const char *data, size_t size)
{
	while (size) {
		ssize_t n = write(fd, data, size);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		data += n;
		size -= (size_t)n;
	}
	return 0;
}

J *read_json(const char *path, size_t maximum)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return NULL;
	char *buffer = malloc(maximum + 1);
	if (!buffer) {
		close(fd);
		return NULL;
	}
	size_t used = 0;
	while (used < maximum) {
		ssize_t n = read(fd, buffer + used, maximum - used);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (!n)
			break;
		used += (size_t)n;
	}
	close(fd);
	buffer[used] = 0;
	J *value = used ? parse_json(buffer, used) : NULL;
	free(buffer);
	return value;
}

int atomic_json(const char *path, J *value, bool durable)
{
	char temp[256];
	snprintf(temp, sizeof(temp), "%s.tmp", path);
	int fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd < 0)
		return errorf("Persist %s: %s", temp, strerror(errno));
	const char *text = json_object_to_json_string_ext(value, JSON_C_TO_STRING_PLAIN);
	int r = write_all(fd, text, strlen(text));
	if (!r && durable)
		r = fsync(fd);
	if (close(fd) && !r)
		r = -1;
	if (!r)
		r = rename(temp, path);
	if (!r && durable) {
		char parent[256];
		snprintf(parent, sizeof(parent), "%s", path);
		char *slash = strrchr(parent, '/');
		if (slash)
			*slash = 0;
		fd = open(parent, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if (fd >= 0) {
			r = fsync(fd);
			close(fd);
		}
	}
	if (r)
		return errorf("Persist %s: %s", path, strerror(errno));
	return 0;
}

int mkdir_private(const char *path)
{
	if (mkdir(path, 0700) && errno != EEXIST)
		return errorf("Mkdir %s: %s", path, strerror(errno));
	return 0;
}

int command_run(const char *const argv[], const char *input, unsigned ms, size_t max, char **out)
{
	int in[2] = {-1, -1}, output[2] = {-1, -1};
	if (out)
		*out = NULL;
	if (pipe2(in, O_CLOEXEC) || pipe2(output, O_CLOEXEC | O_NONBLOCK))
		goto pipe_fail;
	pid_t pid = fork();
	if (pid < 0)
		goto pipe_fail;
	if (!pid) {
		setpgid(0, 0);
		dup2(in[0], STDIN_FILENO);
		dup2(output[1], STDOUT_FILENO);
		int null = open("/dev/null", O_WRONLY);
		if (null >= 0)
			dup2(null, STDERR_FILENO);
		close(in[0]);
		close(in[1]);
		close(output[0]);
		close(output[1]);
		execv(argv[0], (char *const *)argv);
		_exit(127);
	}
	setpgid(pid, pid);
	close(in[0]);
	close(output[1]);
	fcntl(in[1], F_SETFL, O_NONBLOCK);
	char *buffer = malloc(max + 1);
	if (!buffer) {
		kill(-pid, SIGKILL);
		close(in[1]);
		close(output[0]);
		waitpid(pid, NULL, 0);
		return errorf("Out of memory");
	}
	size_t used = 0, sent = 0, size = input ? strlen(input) : 0;
	double end = mono() + ms / 1000.0;
	int status = 0;
	bool done = false;
	while (mono() < end) {
		if (in[1] >= 0) {
			ssize_t n = size > sent ? write(in[1], input + sent, size - sent) : 0;
			if (n > 0)
				sent += (size_t)n;
			if (sent == size || (n < 0 && errno != EAGAIN && errno != EINTR)) {
				close(in[1]);
				in[1] = -1;
			}
		}
		ssize_t n = read(output[0], buffer + used, max - used);
		if (n > 0)
			used += (size_t)n;
		if (used == max)
			break;
		if (waitpid(pid, &status, WNOHANG) == pid) {
			done = true;
			while ((n = read(output[0], buffer + used, max - used)) > 0) {
				used += (size_t)n;
				if (used == max)
					break;
			}
			break;
		}
		struct pollfd fds[2] = {{output[0], POLLIN, 0}, {in[1], POLLOUT, 0}};
		poll(fds, 2, 20);
	}
	if (in[1] >= 0)
		close(in[1]);
	close(output[0]);
	if (!done) {
		kill(-pid, SIGKILL);
		while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
		}
	}
	if (!done || !WIFEXITED(status) || WEXITSTATUS(status)) {
		buffer[used < max ? used : max] = 0;
		if (out)
			*out = buffer;
		else
			free(buffer);
		return errorf("%s failed%s: %.160s", argv[0],
			      !done ? "; timeout" : "", out && *out ? *out : "");
	}
	buffer[used] = 0;
	if (out)
		*out = buffer;
	else
		free(buffer);
	return 0;
pipe_fail:
	for (size_t i = 0; i < 2; i++) {
		if (in[i] >= 0)
			close(in[i]);
		if (output[i] >= 0)
			close(output[i]);
	}
	return errorf("Cannot create pipes: %s", strerror(errno));
}

int http_json(const char *method, const char *url, const char *body, const char *const headers[],
	      size_t header_count, char **response, unsigned timeout_ms)
{
	if (response)
		*response = NULL;
	char timeout[16];
	snprintf(timeout, sizeof(timeout), "%u", timeout_ms / 1000 + 1);
	const char *argv[32];
	size_t n = 0;
	argv[n++] = "/usr/bin/curl";
	argv[n++] = "-sS";
	argv[n++] = "--fail";
	argv[n++] = "--show-error";
	argv[n++] = "--location";
	argv[n++] = "--max-time";
	argv[n++] = timeout;
	argv[n++] = "-X";
	argv[n++] = method;
	for (size_t i = 0; i < header_count && i < 6; i++) {
		argv[n++] = "-H";
		argv[n++] = headers[i];
	}
	if (body && *body) {
		argv[n++] = "--data-binary";
		argv[n++] = "@-";
		/* curl buffers stdin fully and derives Content-Length itself. */
	}
	argv[n++] = url;
	argv[n] = NULL;
	char *out = NULL;
	int rc = command_run(argv, body, timeout_ms + 2000, 32768, &out);
	if (rc < 0) {
		free(out);
		return -1;
	}
	if (response)
		*response = out;
	else
		free(out);
	return 0;
}

int hmac_sha256_hex(const char *key, const void *data, size_t length, char out[65])
{
	unsigned char digest[EVP_MAX_MD_SIZE];
	unsigned int size = 0;
	if (!HMAC(EVP_sha256(), key, (int)strlen(key), data, length, digest, &size) || size != 32)
		return errorf("HMAC failed");
	for (size_t i = 0; i < 32; i++)
		snprintf(out + i * 2, 3, "%02x", digest[i]);
	return 0;
}

static const char base64_table[] =
	"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int hmac_sha256_base64(const char *key, const void *data, size_t length, char *out, size_t size)
{
	unsigned char digest[EVP_MAX_MD_SIZE];
	unsigned int digest_size = 0;
	if (!HMAC(EVP_sha256(), key, (int)strlen(key), data, length, digest, &digest_size) ||
	    digest_size != 32)
		return errorf("HMAC failed");
	char buffer[64];
	size_t used = 0;
	for (size_t i = 0; i < 32; i += 3) {
		unsigned v = (unsigned)(digest[i] << 16) |
			     (i + 1 < 32 ? (unsigned)digest[i + 1] << 8 : 0) |
			     (i + 2 < 32 ? (unsigned)digest[i + 2] : 0);
		buffer[used++] = base64_table[(v >> 18) & 63];
		buffer[used++] = base64_table[(v >> 12) & 63];
		buffer[used++] = i + 1 < 32 ? base64_table[(v >> 6) & 63] : '=';
		buffer[used++] = i + 2 < 32 ? base64_table[v & 63] : '=';
	}
	buffer[used] = 0;
	if (used >= size)
		return errorf("Base64 output too long");
	memcpy(out, buffer, used + 1);
	return 0;
}

size_t url_encode(const char *text, char *out, size_t size)
{
	static const char hex[] = "0123456789ABCDEF";
	size_t used = 0;
	for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
		char token[4];
		size_t n;
		if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
		    (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.' || *p == '~') {
			token[0] = (char)*p;
			n = 1;
		} else {
			token[0] = '%';
			token[1] = hex[*p >> 4];
			token[2] = hex[*p & 0xf];
			n = 3;
		}
		if (used + n >= size)
			break;
		memcpy(out + used, token, n);
		used += n;
	}
	out[used] = 0;
	return used;
}

static J *uci_option_value(struct uci_option *option)
{
	if (option->type == UCI_TYPE_LIST) {
		J *list = json_object_new_array();
		struct uci_element *e;
		uci_foreach_element(&option->v.list, e)
			json_object_array_add(list, json_object_new_string(e->name));
		return list;
	}
	return json_object_new_string(option->v.string ? option->v.string : "");
}

static J *uci_sections(struct uci_package *package, const char *type)
{
	J *list = json_object_new_array();
	struct uci_element *e;
	uci_foreach_element(&package->sections, e)
	{
		struct uci_section *section = uci_to_section(e);
		if (strcmp(section->type, type))
			continue;
		J *row = json_object_new_object();
		string(row, "id", section->e.name);
		struct uci_element *o;
		uci_foreach_element(&section->options, o)
		{
			struct uci_option *option = uci_to_option(o);
			json_object_object_add(row, o->name, uci_option_value(option));
		}
		json_object_array_add(list, row);
	}
	return list;
}

J *notify_config_sections(void)
{
	struct uci_context *ctx = uci_alloc_context();
	if (!ctx)
		return NULL;
	ctx->flags |= UCI_FLAG_STRICT;
	struct uci_package *package = NULL;
	J *out = json_object_new_object();
	if (uci_load(ctx, "udx-notify", &package)) {
		uci_free_context(ctx);
		json_object_put(out);
		return NULL;
	}
	static const char *const types[] = {"settings", "channel", "rule", "task"};
	for (size_t i = 0; i < 4; i++) {
		J *rows = uci_sections(package, types[i]);
		json_object_object_add(out, types[i],
				       json_object_get(rows) ? rows : json_object_new_array());
	}
	uci_unload(ctx, package);
	uci_free_context(ctx);
	return out;
}

static int uci_lookup(struct uci_context *ctx, const char *command, struct uci_ptr *ptr)
{
	/* uci_lookup_ptr tokenizes the string in place; work on a copy. */
	char buffer[192];
	snprintf(buffer, sizeof(buffer), "%s", command);
	memset(ptr, 0, sizeof(*ptr));
	return uci_lookup_ptr(ctx, ptr, buffer, true) ? -1 : 0;
}

static int uci_option_set(struct uci_context *ctx, const char *section, const char *name,
			  const char *value)
{
	char command[192];
	struct uci_ptr ptr;
	snprintf(command, sizeof(command), "udx-notify.%s.%s", section, name);
	if (uci_lookup(ctx, command, &ptr))
		return -1;
	ptr.value = (char *)value;
	return uci_set(ctx, &ptr) ? -1 : 0;
}

int notify_config_write(const char *section, const char *type, J *options)
{
	struct uci_context *ctx = uci_alloc_context();
	if (!ctx)
		return errorf("Cannot allocate UCI context");
	struct uci_package *package = NULL;
	int rc = -1;
	if (!uci_load(ctx, "udx-notify", &package)) {
		char command[192];
		struct uci_ptr ptr;
		/* "package.section=type" creates the section when absent. */
		snprintf(command, sizeof(command), "udx-notify.%s=%s", section, type);
		rc = uci_lookup(ctx, command, &ptr) || uci_set(ctx, &ptr) ? -1 : 0;
		if (!rc) {
			json_object_object_foreach(options, name, value) {
				if (rc)
					break;
				if (json_object_is_type(value, json_type_array)) {
					/* Lists replace wholesale: clear, then append items. */
					snprintf(command, sizeof(command), "udx-notify.%s.%s",
						 section, name);
					if (uci_lookup(ctx, command, &ptr) && ptr.s)
						rc = uci_delete(ctx, &ptr) ? -1 : 0;
					size_t count = json_object_array_length(value);
					for (size_t i = 0; i < count && !rc; i++) {
						rc = uci_option_set(ctx, section, name,
								    json_object_get_string(
									    json_object_array_get_idx(
										value, i)));
						if (!rc) {
							snprintf(command, sizeof(command),
								 "udx-notify.%s.%s", section,
								 name);
							rc = uci_lookup(ctx, command, &ptr) ||
								     uci_add_list(ctx, &ptr) ? -1
											     : 0;
						}
					}
				} else {
					rc = uci_option_set(ctx, section, name,
							    json_object_get_string(value));
				}
			}
		}
		if (!rc)
			rc = uci_save(ctx, package) ? -1 : 0;
		if (!rc)
			rc = uci_commit(ctx, &package, false) ? -1 : 0;
	}
	if (rc)
		errorf("UCI write failed: %s", strerror(errno));
	if (package)
		uci_unload(ctx, package);
	uci_free_context(ctx);
	return rc;
}

int notify_config_delete(const char *section)
{
	struct uci_context *ctx = uci_alloc_context();
	if (!ctx)
		return errorf("Cannot allocate UCI context");
	struct uci_package *package = NULL;
	int rc = -1;
	char buffer[128];
	if (!uci_load(ctx, "udx-notify", &package)) {
		struct uci_ptr ptr = {0};
		snprintf(buffer, sizeof(buffer), "udx-notify.%s", section);
		if (!uci_lookup_ptr(ctx, &ptr, buffer, true) && ptr.s)
			rc = uci_delete(ctx, &ptr) ? -1 : 0;
		else
			rc = 0; /* Absent section counts as deleted. */
		if (!rc)
			rc = uci_save(ctx, package) ? -1 : 0;
		if (!rc)
			rc = uci_commit(ctx, &package, false) ? -1 : 0;
	}
	if (rc)
		errorf("UCI delete failed: %s", strerror(errno));
	if (package)
		uci_unload(ctx, package);
	uci_free_context(ctx);
	return rc;
}

static void bus_response(struct ubus_request *request, int type, struct blob_attr *msg)
{
	(void)type;
	J **result = request->priv;
	if (!msg)
		return;
	char *text = blobmsg_format_json(msg, true);
	if (text) {
		json_object_put(*result);
		*result = parse_json(text, strlen(text));
		free(text);
	}
}

J *bus_call(const char *object, const char *method, J *args, unsigned timeout_ms)
{
	struct ubus_context *ctx = ubus_connect(getenv("UBUS_SOCKET"));
	if (!ctx) {
		return errorf("Cannot connect to ubus"), NULL;
	}
	uint32_t id;
	J *result = NULL;
	struct blob_buf b = {0};
	blob_buf_init(&b, 0);
	int ret = ubus_lookup_id(ctx, object, &id);
	if (!ret && args &&
	    !blobmsg_add_json_from_string(&b,
					  json_object_to_json_string_ext(args,
									 JSON_C_TO_STRING_PLAIN)))
		ret = UBUS_STATUS_INVALID_ARGUMENT;
	if (!ret)
		ret = ubus_invoke(ctx, id, method, b.head, bus_response, &result, timeout_ms);
	blob_buf_free(&b);
	ubus_free(ctx);
	if (ret) {
		json_object_put(result);
		return errorf("ubus %s %s: %s", object, method, ubus_strerror(ret)), NULL;
	}
	return result ? result : (errorf("ubus %s %s: empty reply", object, method), NULL);
}

int bus_send_event(const char *name)
{
	struct ubus_context *ctx = ubus_connect(getenv("UBUS_SOCKET"));
	if (!ctx)
		return -1;
	struct blob_buf b = {0};
	blob_buf_init(&b, 0);
	int ret = ubus_send_event(ctx, name, b.head);
	blob_buf_free(&b);
	ubus_free(ctx);
	return ret ? -1 : 0;
}
