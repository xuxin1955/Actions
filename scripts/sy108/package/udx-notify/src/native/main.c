/* SPDX-License-Identifier: GPL-2.0-only
 * SY108 notification daemon. Exposes the notification center and the
 * automation center over ubus (object udx.notify), consumes grouped SMS
 * events published by udx-cellular, and runs the automation scheduler.
 */
#include "engine.h"
#include "channel.h"
#include <errno.h>
#include <libubox/blobmsg_json.h>
#include <libubox/uloop.h>
#include <libubus.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <syslog.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#define TICK_SECONDS 30
#define PROCESSED_MAX 2000

#ifndef container_of
#define container_of(ptr, type, member) \
	((type *)((char *)(ptr) - offsetof(type, member)))
#endif

/* Crash diagnostics: print signal/addr/pc then hold so /proc/<pid>/maps
 * can be captured from outside to identify the faulting module. */
static void crash_handler(int sig, siginfo_t *si, void *ctx)
{
	ucontext_t *uc = ctx;
	unsigned long pc = 0;
	char buf[128];
	int n;
	if (uc)
		pc = (unsigned long)uc->uc_mcontext.pc;
	n = snprintf(buf, sizeof(buf), "CRASH sig=%d addr=%p pc=0x%lx\n",
		     sig, si ? si->si_addr : NULL, pc);
	write(2, buf, (size_t)n);
	syslog(LOG_ERR, "CRASH sig=%d addr=%p pc=0x%lx", sig,
	       si ? si->si_addr : NULL, pc);
	_exit(1);
}

static void crash_install(void)
{
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_sigaction = crash_handler;
	sa.sa_flags = SA_SIGINFO;
	sigaction(SIGSEGV, &sa, NULL);
	sigaction(SIGBUS, &sa, NULL);
	sigaction(SIGILL, &sa, NULL);
	sigaction(SIGFPE, &sa, NULL);
}

struct daemon {
	struct ubus_auto_conn bus;
	struct uloop_timeout tick;
};

static struct daemon server;
static bool running = true;
static bool booted;

static void stop(int sig)
{
	(void)sig;
	running = false;
	uloop_end();
}

/* ---------- SMS event ring ---------- */

/* Groups arrive with all part ids; delivery state is tracked per group in
 * state.json so a replayed ring never forwards the same message twice. */
static void group_key(J *event, char *out, size_t size)
{
	out[0] = 0;
	J *ids = get(event, "ids");
	if (json_object_is_type(ids, json_type_array)) {
		size_t n = json_object_array_length(ids);
		for (size_t i = 0; i < n && strlen(out) < size - 20; i++)
			snprintf(out + strlen(out), size - strlen(out), "%s%s", i ? "," : "",
				 json_object_get_string(json_object_array_get_idx(ids, i)));
	} else {
		snprintf(out, size, "%s", str(event, "id"));
	}
}

static void sms_vars(J *event, J *vars)
{
	string(vars, "phone_number", str(event, "peer"));
	string(vars, "content", str(event, "text"));
	char code[16];
	if (extract_verification_code(str(event, "text"), code, sizeof(code)))
		string(vars, "verification_code", code);
	string(vars, "own_number", "");
	string(vars, "carrier", "");
	string(vars, "direction", "received");
	string(vars, "status", "received");
}

static void process_sms_ring(void)
{
	J *ring = ring_load(SMS_EVENT_RING, 256 * 1024);
	if (!json_object_array_length(ring)) {
		json_object_put(ring);
		return;
	}
	J *state = read_json(NOTIFY_STATE, 256 * 1024);
	if (!state)
		state = json_object_new_object();
	J *processed = get(state, "processed");
	if (!processed) {
		processed = json_object_new_object();
		json_object_object_add(state, "processed", processed);
	}
	for (size_t i = 0; i < json_object_array_length(ring); i++) {
		J *event = json_object_array_get_idx(ring, i);
		char key[320];
		group_key(event, key, sizeof(key));
		if (!key[0] || get(processed, key))
			continue;
		if (text_equal(str(event, "kind"), "received")) {
			J *vars = json_object_new_object();
			sms_vars(event, vars);
			int64_t ts = json_object_get_int64(get(event, "timestamp"));
			time_t seconds = (time_t)(ts ? ts : unix_now());
			struct tm parts;
			localtime_r(&seconds, &parts);
			char stamp[32];
			strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &parts);
			string(vars, "time", stamp);
			char summary[768];
			snprintf(summary, sizeof(summary), "[%.64s] %.300s", str(event, "peer"),
				 str(event, "text"));
			engine_dispatch("sms", summary, vars, "received", NULL);
			json_object_put(vars);
		}
		integer(processed, key, unix_now());
		if (json_object_object_length(processed) > PROCESSED_MAX) {
			/* Drop the oldest key; lh_table keeps insertion order. */
			const char *oldest = NULL;
			json_object_object_foreach(processed, scan_name, scan_value) {
				oldest = scan_name;
				break;
			}
			if (oldest)
				json_object_object_del(processed, oldest);
		}
	}
	json_object_put(ring);
	atomic_json(NOTIFY_STATE, state, true);
	json_object_put(state);
}

/* ---------- system events ---------- */

static void system_event(const char *code, const char *message)
{
	J *sections = notify_config_sections();
	bool enabled = true;
	if (sections) {
		J *settings = get(sections, "settings");
		if (settings && json_object_array_length(settings)) {
			J *row = json_object_array_get_idx(settings, 0);
			if (text_equal(str(row, "system_events"), "0"))
				enabled = false;
		}
		json_object_put(sections);
	}
	if (!enabled)
		return;
	J *vars = json_object_new_object();
	string(vars, "event_code", code);
	string(vars, "message", message);
	time_t seconds = (time_t)unix_now();
	struct tm parts;
	localtime_r(&seconds, &parts);
	char stamp[32];
	strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &parts);
	string(vars, "time", stamp);
	char summary[512];
	snprintf(summary, sizeof(summary), "[%s] %.300s", code, message);
	engine_dispatch("system", summary, vars, code, NULL);
	json_object_put(vars);
}

/* Tracks the baseband through udx.runtime, the owner of the health lease. */
static void check_baseband(char *previous, size_t size)
{
	J *status = bus_call("udx.runtime", "status", NULL, 15000);
	if (!status) {
		/* The runtime may not be up yet; absence is not a transition. */
		return;
	}
	const char *state = str(status, "baseband");
	json_object_put(status);
	if (!*state)
		return;
	const char *now = !strcmp(state, "ready") ? "up" : "down";
	if (*previous && strcmp(previous, now))
		system_event(now[0] == 'u' ? "baseband.up" : "baseband.down",
			     now[0] == 'u' ? "基带已就绪" : "基带健康检查失败");
	snprintf(previous, size, "%s", now);
}

/* ---------- tick ---------- */

static void tick(struct uloop_timeout *timeout)
{
	struct daemon *daemon = container_of(timeout, struct daemon, tick);
	bool first = !booted;
	booted = true;
	syslog(LOG_INFO, "tick: enter first=%d", first);
	process_sms_ring();
	syslog(LOG_INFO, "tick: ring done");
	engine_queue_process();
	syslog(LOG_INFO, "tick: queue done");
	char previous[8] = "";
	J *state = read_json(NOTIFY_STATE, 256 * 1024);
	if (state) {
		J *value = get(state, "baseband");
		if (value)
			snprintf(previous, sizeof(previous), "%s", str(state, "baseband"));
		json_object_put(state);
	}
	check_baseband(previous, sizeof(previous));
	syslog(LOG_INFO, "tick: baseband done");
	state = read_json(NOTIFY_STATE, 256 * 1024);
	if (state) {
		string(state, "baseband", previous);
		if (first)
			integer(state, "booted_at", unix_now());
		atomic_json(NOTIFY_STATE, state, false);
		json_object_put(state);
	}
	syslog(LOG_INFO, "tick: state done");
	if (first)
		system_event("boot", "设备已启动");
	syslog(LOG_INFO, "tick: boot event done");
	automation_tick(true);
	syslog(LOG_INFO, "tick: automation done");
	if (running)
		uloop_timeout_set(&daemon->tick, TICK_SECONDS * 1000);
}

/* ---------- ubus surface ---------- */

/* Handlers parse the raw message as JSON; NOARG keeps n_policy at zero, so
 * ubus performs no argument validation and every message still arrives. */

static J *message_parse(struct blob_attr *msg)
{
	if (!msg)
		return json_object_new_object();
	char *blob = blobmsg_format_json(msg, true);
	J *args = blob ? parse_json(blob, strlen(blob)) : NULL;
	free(blob);
	return args ? args : json_object_new_object();
}

static int reply_json(struct ubus_context *ctx, struct ubus_request_data *req, J *value)
{
	char *text =
		strdup(json_object_to_json_string_ext(value, JSON_C_TO_STRING_PLAIN));
	if (!text)
		return UBUS_STATUS_UNKNOWN_ERROR;
	struct blob_buf b = {0};
	blob_buf_init(&b, 0);
	blobmsg_add_json_from_string(&b, text);
	free(text);
	ubus_send_reply(ctx, req, b.head);
	blob_buf_free(&b);
	return 0;
}

static int api_status(struct ubus_context *ctx, struct ubus_object *obj,
		      struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
	(void)obj;
	(void)method;
	(void)msg;
	J *reply = notify_config_sections();
	if (!reply)
		return UBUS_STATUS_UNKNOWN_ERROR;
	J *queue = ring_load(NOTIFY_QUEUE, 512 * 1024);
	integer(reply, "queue_pending", (int64_t)json_object_array_length(queue));
	json_object_put(queue);
	J *logs = ring_load(NOTIFY_LOGS, 512 * 1024);
	integer(reply, "logs_count", (int64_t)json_object_array_length(logs));
	json_object_put(logs);
	int rc = reply_json(ctx, req, reply);
	json_object_put(reply);
	return rc;
}

static int api_logs(struct ubus_context *ctx, struct ubus_object *obj,
		    struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
	(void)obj;
	(void)method;
	J *args = message_parse(msg);
	size_t limit = (size_t)json_object_get_int64(get(args, "limit"));
	json_object_put(args);
	if (!limit)
		limit = 200;
	J *rows = engine_logs(limit);
	int rc = rows ? reply_json(ctx, req, rows) : UBUS_STATUS_UNKNOWN_ERROR;
	json_object_put(rows);
	return rc;
}

static int api_automation_logs(struct ubus_context *ctx, struct ubus_object *obj,
			       struct ubus_request_data *req, const char *method,
			       struct blob_attr *msg)
{
	(void)obj;
	(void)method;
	(void)msg;
	J *rows = automation_logs(200);
	int rc = rows ? reply_json(ctx, req, rows) : UBUS_STATUS_UNKNOWN_ERROR;
	json_object_put(rows);
	return rc;
}

/* Copies every argument except "id" into the section options. */
static int write_section(J *args, const char *type)
{
	const char *id = str(args, "id");
	J *options = json_object_new_object();
	json_object_object_foreach(args, name, value)
		if (strcmp(name, "id"))
			json_object_object_add(options, name, json_object_get(value));
	int rc = notify_config_write(id, type, options);
	json_object_put(options);
	return rc;
}

static int api_channel_save(struct ubus_context *ctx, struct ubus_object *obj,
			    struct ubus_request_data *req, const char *method,
			    struct blob_attr *msg)
{
	(void)ctx;
	(void)obj;
	(void)req;
	(void)method;
	J *args = message_parse(msg);
	int rc = (!*str(args, "id") || !*str(args, "type")) ? UBUS_STATUS_INVALID_ARGUMENT :
							     write_section(args, "channel");
	json_object_put(args);
	return rc;
}

static int api_delete(struct ubus_context *ctx, struct ubus_object *obj,
		      struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
	(void)ctx;
	(void)obj;
	(void)req;
	(void)method;
	J *args = message_parse(msg);
	if (!*str(args, "id")) {
		json_object_put(args);
		return UBUS_STATUS_INVALID_ARGUMENT;
	}
	int rc = notify_config_delete(str(args, "id"));
	json_object_put(args);
	return rc;
}

static int api_channel_test(struct ubus_context *ctx, struct ubus_object *obj,
			    struct ubus_request_data *req, const char *method,
			    struct blob_attr *msg)
{
	(void)obj;
	(void)method;
	(void)req;
	J *args = message_parse(msg);
	if (!*str(args, "type")) {
		json_object_put(args);
		return UBUS_STATUS_INVALID_ARGUMENT;
	}
	/* The test path passes the whole argument set as the channel config. */
	int rc = channel_send_test(str(args, "type"), args);
	struct blob_buf b = {0};
	blob_buf_init(&b, 0);
	blobmsg_add_string(&b, "ok", rc < 0 ? "0" : "1");
	blobmsg_add_string(&b, "error", rc < 0 ? notify_error : "");
	ubus_send_reply(ctx, req, b.head);
	blob_buf_free(&b);
	json_object_put(args);
	return 0;
}

static int api_rule_save(struct ubus_context *ctx, struct ubus_object *obj,
			 struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
	(void)ctx;
	(void)obj;
	(void)req;
	(void)method;
	J *args = message_parse(msg);
	int rc = (!*str(args, "id") || !*str(args, "type")) ? UBUS_STATUS_INVALID_ARGUMENT :
							     write_section(args, "rule");
	json_object_put(args);
	return rc;
}

static int api_task_save(struct ubus_context *ctx, struct ubus_object *obj,
			 struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
	(void)ctx;
	(void)obj;
	(void)req;
	(void)method;
	J *args = message_parse(msg);
	int rc = (!*str(args, "id") || !*str(args, "action")) ? UBUS_STATUS_INVALID_ARGUMENT :
							       write_section(args, "task");
	json_object_put(args);
	return rc;
}

static int api_task_run(struct ubus_context *ctx, struct ubus_object *obj,
			struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
	(void)obj;
	(void)method;
	J *args = message_parse(msg);
	if (!*str(args, "id")) {
		json_object_put(args);
		return UBUS_STATUS_INVALID_ARGUMENT;
	}
	int rc = automation_run_task(str(args, "id"));
	struct blob_buf b = {0};
	blob_buf_init(&b, 0);
	blobmsg_add_string(&b, "ok", rc < 0 ? "0" : "1");
	blobmsg_add_string(&b, "error", rc < 0 ? notify_error : "");
	ubus_send_reply(ctx, req, b.head);
	blob_buf_free(&b);
	json_object_put(args);
	return 0;
}

static int api_logs_clear(struct ubus_context *ctx, struct ubus_object *obj,
			  struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
	(void)obj;
	(void)method;
	(void)msg;
	return engine_logs_clear() < 0 ? UBUS_STATUS_UNKNOWN_ERROR : 0;
}

static int api_queue_flush(struct ubus_context *ctx, struct ubus_object *obj,
			   struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
	(void)obj;
	(void)method;
	(void)msg;
	return engine_queue_process() < 0 ? UBUS_STATUS_UNKNOWN_ERROR : 0;
}

static const struct ubus_method notify_methods[] = {
	UBUS_METHOD_NOARG("status", api_status),
	UBUS_METHOD_NOARG("logs", api_logs),
	UBUS_METHOD_NOARG("automation_logs", api_automation_logs),
	UBUS_METHOD_NOARG("channel_save", api_channel_save),
	UBUS_METHOD_NOARG("channel_delete", api_delete),
	UBUS_METHOD_NOARG("channel_test", api_channel_test),
	UBUS_METHOD_NOARG("rule_save", api_rule_save),
	UBUS_METHOD_NOARG("rule_delete", api_delete),
	UBUS_METHOD_NOARG("task_save", api_task_save),
	UBUS_METHOD_NOARG("task_delete", api_delete),
	UBUS_METHOD_NOARG("task_run", api_task_run),
	UBUS_METHOD_NOARG("logs_clear", api_logs_clear),
	UBUS_METHOD_NOARG("queue_flush", api_queue_flush),
};

static struct ubus_object_type notify_object_type =
	UBUS_OBJECT_TYPE("udx_notify", notify_methods);

static struct ubus_object notify_object = {
	.name = "udx.notify",
	.type = &notify_object_type,
	.methods = notify_methods,
	.n_methods = sizeof(notify_methods) / sizeof(*notify_methods),
};

/* ---------- main ---------- */

int main(void)
{
	umask(0077);
	openlog("udx-notify", LOG_PID, LOG_DAEMON);
	signal(SIGPIPE, SIG_IGN);
	crash_install();
	if (mkdir_private("/etc/udx-notify") < 0)
		syslog(LOG_WARNING, "state dir: %s", notify_error);

	uloop_init();
	ubus_auto_connect(&server.bus);
	ubus_add_uloop(&server.bus.ctx);
	if (ubus_add_object(&server.bus.ctx, &notify_object)) {
		syslog(LOG_ERR, "Cannot register udx.notify");
		return 1;
	}
	server.tick.cb = tick;
	uloop_timeout_set(&server.tick, 1500); /* first sweep shortly after start */
	syslog(LOG_NOTICE, "notification daemon started");
	uloop_run();
	uloop_done();
	ubus_auto_shutdown(&server.bus);
	syslog(LOG_NOTICE, "notification daemon stopped");
	return 0;
}
