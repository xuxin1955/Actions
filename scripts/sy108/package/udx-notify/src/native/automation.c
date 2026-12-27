/* SPDX-License-Identifier: GPL-2.0-only
 * Automation center: fixed-time and interval task scheduling with the
 * Beijing-time minute-dedup semantics of the SimAdmin scheduler.
 */
#include "engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

struct automation_task {
	char id[40];
	char name[64];
	bool enabled;
	char trigger[12]; /* fixed | interval */
	char weekdays[24];
	char times[256]; /* comma separated HH:MM */
	int interval_value;
	char interval_unit[8];
	char action[20]; /* restart_baseband | reboot_device | send_sms */
	char phone_number[32];
	char content[1024];
	int random_delay;
	int retry_limit;
	int reboot_delay;
};

static bool task_from_row(J *row, struct automation_task *task)
{
	memset(task, 0, sizeof(*task));
	const char *id = str(row, "id");
	snprintf(task->id, sizeof(task->id), "%s", id);
	snprintf(task->name, sizeof(task->name), "%s",
		 *str(row, "name") ? str(row, "name") : id);
	task->enabled = !text_equal(str(row, "enabled"), "0");
	snprintf(task->trigger, sizeof(task->trigger), "%s",
		 *str(row, "trigger") ? str(row, "trigger") : "fixed");
	snprintf(task->weekdays, sizeof(task->weekdays), "%s", str(row, "weekdays"));
	snprintf(task->times, sizeof(task->times), "%s", str(row, "times"));
	task->interval_value = (int)json_object_get_int64(get(row, "interval_value"));
	snprintf(task->interval_unit, sizeof(task->interval_unit), "%s", str(row, "interval_unit"));
	snprintf(task->action, sizeof(task->action), "%s", str(row, "action"));
	snprintf(task->phone_number, sizeof(task->phone_number), "%s", str(row, "phone_number"));
	snprintf(task->content, sizeof(task->content), "%s", str(row, "content"));
	task->random_delay = (int)json_object_get_int64(get(row, "random_delay"));
	task->retry_limit = (int)json_object_get_int64(get(row, "retry_limit"));
	task->reboot_delay = (int)json_object_get_int64(get(row, "reboot_delay"));
	return task->id[0] && task->action[0];
}

static int automation_log(const char *task, const char *action, const char *status,
			  const char *message)
{
	J *rows = ring_load(NOTIFY_AUTOMATION_LOGS, 256 * 1024);
	J *row = json_object_new_object();
	integer(row, "ts", unix_now());
	string(row, "task", task);
	string(row, "action", action);
	string(row, "status", status);
	string(row, "message", message);
	json_object_array_add(rows, row);
	size_t count = json_object_array_length(rows);
	J *flipped = json_object_new_array();
	for (size_t i = 0; i < count; i++)
		json_object_array_add(flipped,
				      json_object_get(json_object_array_get_idx(rows, count - 1 - i)));
	json_object_put(rows);
	int rc = ring_save(NOTIFY_AUTOMATION_LOGS, flipped, AUTOMATION_LOGS_MAX);
	json_object_put(flipped);
	return rc;
}

J *automation_logs(size_t limit)
{
	J *rows = ring_load(NOTIFY_AUTOMATION_LOGS, 256 * 1024);
	size_t count = json_object_array_length(rows);
	if (limit && count > limit) {
		J *trimmed = json_object_new_array();
		for (size_t i = 0; i < limit; i++)
			json_object_array_add(trimmed,
					      json_object_get(json_object_array_get_idx(rows, i)));
		json_object_put(rows);
		rows = trimmed;
	}
	return rows;
}

/* ---------- actions ---------- */

static void emit_automation_event(const struct automation_task *task, const char *status,
				  const char *message)
{
	J *vars = json_object_new_object();
	string(vars, "task_name", task->name);
	string(vars, "task_id", task->id);
	string(vars, "task_type", task->action);
	string(vars, "status", status);
	string(vars, "message", message);
	char summary[512];
	snprintf(summary, sizeof(summary), "[%s] %s", task->name, message);
	/* Automation outcomes feed the notification center; type automation. */
	engine_dispatch("automation", summary, vars, status, NULL);
	json_object_put(vars);
	automation_log(task->name, task->action, status, message);
}

static int action_send_sms(const struct automation_task *task, J *vars)
{
	char *text = engine_render(task->content, vars, false);
	if (!text)
		return -1;
	char stamp[64];
	time_t seconds = (time_t)unix_now();
	struct tm parts;
	localtime_r(&seconds, &parts);
	strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &parts);
	string(vars, "time", stamp);
	free(text);
	text = engine_render(task->content, vars, false);
	if (!text)
		return -1;
	for (int attempt = 0; attempt <= task->retry_limit; attempt++) {
		J *args = json_object_new_object();
		string(args, "number", task->phone_number);
		string(args, "text", text);
		char request[33];
		if (!random_hex(request, 16))
			string(args, "request_id", request);
		J *reply = bus_call("udx.cellular", "sms_send", args, 60000);
		json_object_put(args);
		if (reply) {
			json_object_put(reply);
			free(text);
			return 0;
		}
		char message[512];
		snprintf(message, sizeof(message), "Attempt %d failed: %.300s", attempt + 1,
			 notify_error);
		automation_log(task->name, task->action, "retry", message);
		sleep(5);
	}
	free(text);
	return errorf("短信发送失败 (已达重试上限)");
}

int automation_execute(const struct automation_task *task)
{
	J *vars = json_object_new_object();
	string(vars, "task_name", task->name);
	string(vars, "task_id", task->id);
	string(vars, "task_type", task->action);
	string(vars, "status", "success");
	char message[512] = "";
	int rc = 0;

	if (!strcmp(task->action, "restart_baseband")) {
		J *args = json_object_new_object();
		boolean(args, "enabled", false);
		J *reply = bus_call("udx.cellular", "radio", args, 45000);
		json_object_put(args);
		if (!reply) {
			rc = -1;
			snprintf(message, sizeof(message), "Radio off failed: %.300s",
				 notify_error);
		} else {
			json_object_put(reply);
			sleep(3);
			args = json_object_new_object();
			boolean(args, "enabled", true);
			reply = bus_call("udx.cellular", "radio", args, 45000);
			json_object_put(args);
			if (reply) {
				json_object_put(reply);
				snprintf(message, sizeof(message), "基带已重启");
			} else {
				rc = -1;
				snprintf(message, sizeof(message), "Radio on failed: %.300s",
					 notify_error);
			}
		}
	} else if (!strcmp(task->action, "reboot_device")) {
		if (task->reboot_delay > 0)
			sleep(task->reboot_delay > 60 ? 60 : task->reboot_delay);
		const char *argv[2] = {"/sbin/reboot", NULL};
		rc = command_run(argv, NULL, 10000, 4096, NULL);
		snprintf(message, sizeof(message), "设备重启命令已下发");
		/* The reboot tears down this process; log first. */
		emit_automation_event(task, rc < 0 ? "failed" : "success", message);
		json_object_put(vars);
		return rc;
	} else if (!strcmp(task->action, "send_sms")) {
		if (task->random_delay > 0)
			sleep((unsigned)(task->random_delay > 3600 ? 3600 : task->random_delay));
		rc = action_send_sms(task, vars);
		snprintf(message, sizeof(message), rc < 0 ? "%.300s" : "短信已发送至 %.24s",
			 rc < 0 ? notify_error : task->phone_number);
		if (rc < 0)
			string(vars, "status", "failed");
	} else {
		rc = errorf("Unknown automation action: %s", task->action);
		snprintf(message, sizeof(message), "%s", notify_error);
	}
	emit_automation_event(task, rc < 0 ? "failed" : "success", message);
	json_object_put(vars);
	return rc;
}

/* ---------- scheduler ---------- */

static J *state_load(void)
{
	J *state = read_json(NOTIFY_STATE, 256 * 1024);
	if (!state)
		state = json_object_new_object();
	J *processed = get(state, "processed");
	if (!processed)
		json_object_object_add(state, "processed", json_object_new_object());
	J *fixed = get(state, "fixed_last_run");
	if (!fixed)
		json_object_object_add(state, "fixed_last_run", json_object_new_object());
	return state;
}

/* Prunes processed message keys older than 14 days. */
static void state_prune(J *state)
{
	J *processed = get(state, "processed");
	if (!processed)
		return;
	int64_t cutoff = unix_now() - 14 * 86400;
	J *stale = json_object_new_array();
	json_object_object_foreach(processed, name, value)
		if (json_object_get_int64(value) < cutoff)
			json_object_array_add(stale, json_object_new_string(name));
	for (size_t i = 0; i < json_object_array_length(stale); i++)
		json_object_object_del(processed,
				       json_object_get_string(json_object_array_get_idx(stale, i)));
	json_object_put(stale);
}

int automation_tick(bool enabled)
{
	J *sections = notify_config_sections();
	if (!sections)
		return -1;
	J *tasks = get(sections, "task");
	J *settings = get(sections, "settings");
	if (settings && json_object_array_length(settings)) {
		J *row = json_object_array_get_idx(settings, 0);
		if (text_equal(str(row, "automation_enabled"), "0"))
			enabled = false;
	}
	if (!enabled || !tasks) {
		json_object_put(sections);
		return 0;
	}
	J *state = state_load();
	int64_t now = unix_now();
	time_t seconds = (time_t)now;
	struct tm parts;
	localtime_r(&seconds, &parts);
	int weekday = parts.tm_wday == 0 ? 7 : parts.tm_wday;
	char minute_key[24];
	strftime(minute_key, sizeof(minute_key), "%Y-%m-%d %H:%M", &parts);

	for (size_t i = 0; i < json_object_array_length(tasks); i++) {
		struct automation_task task;
		if (!task_from_row(json_object_array_get_idx(tasks, i), &task) || !task.enabled)
			continue;
		bool trigger = false;
		if (!strcmp(task.trigger, "fixed")) {
			bool day = false;
			char weekdays[24];
			memcpy(weekdays, task.weekdays, sizeof(weekdays));
			char *save = NULL;
			for (char *item = strtok_r(weekdays, ",", &save); item;
			     item = strtok_r(NULL, ",", &save))
				if (atoi(item) == weekday)
					day = true;
			if (!day)
				continue;
			bool time_matches = false;
			char times[256];
			memcpy(times, task.times, sizeof(times));
			save = NULL;
			for (char *item = strtok_r(times, ",", &save); item;
			     item = strtok_r(NULL, ",", &save)) {
				if (!strcmp(item, minute_key + 11))
					time_matches = true;
			}
			if (!time_matches)
				continue;
			/* Once per minute per task. */
			J *fixed = get(state, "fixed_last_run");
			if (text_equal(str(fixed, task.id), minute_key))
				continue;
			string(fixed, task.id, minute_key);
			trigger = true;
		} else if (!strcmp(task.trigger, "interval")) {
			if (task.interval_value <= 0)
				continue;
			J *logs = automation_logs(0);
			int64_t last = 0;
			for (size_t k = 0; k < json_object_array_length(logs); k++) {
				J *row = json_object_array_get_idx(logs, k);
				if (!strcmp(str(row, "task"), task.name)) {
					last = json_object_get_int64(get(row, "ts"));
					break;
				}
			}
			json_object_put(logs);
			int64_t span = task.interval_value *
				       (!strcmp(task.interval_unit, "mins") ? 60 :
					!strcmp(task.interval_unit, "hours") ? 3600 : 86400);
			if (!last || now - last >= span)
				trigger = true;
		}
		if (trigger)
			automation_execute(&task);
	}
	state_prune(state);
	atomic_json(NOTIFY_STATE, state, true);
	json_object_put(state);
	json_object_put(sections);
	return 0;
}

int automation_run_task(const char *id)
{
	J *sections = notify_config_sections();
	if (!sections)
		return -1;
	J *tasks = get(sections, "task");
	int rc = -1;
	if (tasks) {
		for (size_t i = 0; i < json_object_array_length(tasks); i++) {
			struct automation_task task;
			if (task_from_row(json_object_array_get_idx(tasks, i), &task) &&
			    !strcmp(task.id, id)) {
				rc = automation_execute(&task);
				break;
			}
		}
	}
	json_object_put(sections);
	return rc < 0 ? rc : 0;
}
