/* SPDX-License-Identifier: GPL-2.0-only
 * Verification code extraction, ported from the SimAdmin scoring design.
 * Candidates are 4-8 character numeric / alphanumeric / upper-alpha tokens
 * scored by surrounding context keywords; the highest score wins.
 */
#include "common.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define MIN_CODE_LEN 4
#define MAX_CODE_LEN 8
#define SCORE_THRESHOLD 70

static const char *const strong_keywords[] = {"验证码", "校验码", "动态码", "动态密码",
					      "认证码", "短信码", "登录码", "安全码",
					      "安全代码", "确认码", "验证代码", "一次性代码",
					      "一次性验证码", "一次性密码", "verification code",
					      "one-time code", "otp", "code is", "code:"};
static const char *const action_keywords[] = {"登录", "注册", "绑定", "换绑", "重置",
					      "密码", "支付", "验证", "申请", "login",
					      "register", "verify"};
static const char *const trust_keywords[] = {"分钟内有效", "有效期", "请勿泄露", "不要告诉",
					     "非本人", "本人操作", "完成验证", "valid for",
					     "do not share"};
static const char *const negative_keywords[] = {"订单号", "运单号", "快递单号", "工单号",
						"流水号", "编号", "序号", "金额", "余额",
						"积分", "卡号", "尾号", "手机号", "账号",
						"账户", "日期", "版本", "端口", "invoice",
						"order number"};
static const char *const non_code_words[] = {"IOS", "SMS", "USB", "APP", "WIFI", "HTTP", "HTTPS",
					     "SDK", "API", "PIN", "NOTE"};

enum candidate_kind { NUMERIC, ALPHANUMERIC, UPPER_ALPHA };

struct candidate {
	char code[16];
	int score;
};

static bool contains_keyword(const char *const *list, size_t count, const char *text)
{
	for (size_t i = 0; i < count; i++)
		if (strstr(text, list[i]))
			return true;
	return false;
}

static bool is_separator(char c)
{
	return c == '-' || c == ' ' || c == ':' || c == ',' || c == '.';
}

/* Full-width digits are normalized before scanning, mirroring the source. */
static void normalize(char *text)
{
	for (char *p = text; *p; p++)
		if ((unsigned char)p[0] == 0xef && (unsigned char)p[1] == 0xbc &&
		    (unsigned char)p[2] >= 0x90 && (unsigned char)p[2] <= 0x99) {
			*p = (char)('0' + (p[2] - 0x90));
			memmove(p + 1, p + 3, strlen(p + 3) + 1);
		}
}

static bool unit_token(const char *token)
{
	static const char *const units[] = {"gb", "mb", "kb", "tb", "g", "m", "k", "t", "bps",
					    "kbps", "mbps", "gbps", "hz", "khz", "mhz", "ghz",
					    "mah", "kg", "km", "cm", "mm", "ms", "px"};
	size_t digits = 0;
	while (token[digits] && isdigit((unsigned char)token[digits]))
		digits++;
	if (!digits || !token[digits])
		return false;
	char suffix[8] = {0};
	for (size_t i = 0; i < sizeof(suffix) - 1 && token[digits + i]; i++)
		suffix[i] = (char)tolower((unsigned char)token[digits + i]);
	for (size_t i = 0; i < sizeof(units) / sizeof(*units); i++)
		if (!strcmp(suffix, units[i]))
			return true;
	return false;
}

static bool word_with_digits(const char *token)
{
	size_t length = strlen(token);
	if (length < 4 || !isalpha((unsigned char)token[0]))
		return false;
	size_t lower = 1;
	while (lower < length && islower((unsigned char)token[lower]))
		lower++;
	if (lower < 3 || lower == length)
		return false;
	for (size_t i = lower; i < length; i++)
		if (!isdigit((unsigned char)token[i]))
			return false;
	return true;
}

static int classify(const char *token, enum candidate_kind *kind)
{
	bool digit = false, alpha = false;
	for (const char *p = token; *p; p++) {
		if (isdigit((unsigned char)*p))
			digit = true;
		else if (isalpha((unsigned char)*p))
			alpha = true;
		else
			return -1;
	}
	if (digit && !alpha) {
		*kind = NUMERIC;
		return 0;
	}
	if (digit && alpha) {
		if (unit_token(token) || word_with_digits(token))
			return -1;
		*kind = ALPHANUMERIC;
		return 0;
	}
	bool upper = true;
	for (const char *p = token; *p; p++)
		if (!isupper((unsigned char)*p))
			upper = false;
	if (upper) {
		for (size_t i = 0; i < sizeof(non_code_words) / sizeof(*non_code_words); i++)
			if (!strcmp(token, non_code_words[i]))
				return -1;
		*kind = UPPER_ALPHA;
		return 0;
	}
	return -1;
}

static int score_candidate(const char *token, size_t start, size_t end, enum candidate_kind kind,
			   const char *text)
{
	int score = 40;
	char context[768] = {0};
	size_t from = start > 24 ? start - 24 : 0;
	size_t window = end - from + 48 < sizeof(context) - 1 ? end - from + 48
							      : sizeof(context) - 1;
	size_t take = strlen(text) - from < window ? strlen(text) - from : window;
	memcpy(context, text + from, take);
	char immediate[160] = {0};
	size_t ifrom = start > 32 ? start - 32 : 0;
	size_t icount = strlen(text) - ifrom < 128 ? strlen(text) - ifrom : 128;
	memcpy(immediate, text + ifrom, icount);

	if (contains_keyword(strong_keywords, sizeof(strong_keywords) / sizeof(*strong_keywords),
			     immediate))
		score += 45;
	else if (contains_keyword(strong_keywords, sizeof(strong_keywords) / sizeof(*strong_keywords),
				  context))
		score += 20;
	if (contains_keyword(trust_keywords, sizeof(trust_keywords) / sizeof(*trust_keywords),
			     context))
		score += 15;
	if (contains_keyword(action_keywords, sizeof(action_keywords) / sizeof(*action_keywords),
			     context))
		score += 10;
	if (contains_keyword(negative_keywords, sizeof(negative_keywords) / sizeof(*negative_keywords),
			     context))
		score -= 35;
	if (kind == NUMERIC)
		score += 15;
	else if (kind == ALPHANUMERIC)
		score += 10;
	if (strlen(token) == 6)
		score += 10;
	else if (strlen(token) == 4 || strlen(token) == 5)
		score += 5;
	/* Numbers right after a digit separator pattern like 161-675 were merged
	 * by the scanner and earn no extra credit; pure digits following
	 * punctuation such as ": " are preferred. */
	if (start > 0 && (text[start - 1] == ':' || text[start - 1] == ' '))
		score += 5;
	return score;
}

static void scan_text(char *text, const char *source)
{
	snprintf(text, 2048, "%s", source);
	normalize(text);
}

bool extract_verification_code(const char *content, char *out, size_t size)
{
	char text[2048];
	scan_text(text, content);
	struct candidate best = {{0}, 0};
	size_t length = strlen(text);
	for (size_t i = 0; i < length;) {
		if (!isalnum((unsigned char)text[i])) {
			i++;
			continue;
		}
		size_t start = i, run = i;
		while (run < length && isalnum((unsigned char)text[run]))
			run++;
		char token[16] = {0};
		size_t token_length = run - start;
		enum candidate_kind kind = NUMERIC;
		if (token_length >= MIN_CODE_LEN && token_length <= MAX_CODE_LEN) {
			memcpy(token, text + start, token_length);
			if (classify(token, &kind) < 0)
				token[0] = 0;
		} else if (token_length > MAX_CODE_LEN && token_length < 12 && text[run] &&
			   is_separator(text[run])) {
			/* Merged pairs like 161-675 when both halves are digits. */
			size_t second = run + 1, second_end = second;
			bool all_digits = true;
			for (size_t k = start; k < run; k++)
				if (!isdigit((unsigned char)text[k]))
					all_digits = false;
			while (second_end < length && isdigit((unsigned char)text[second_end]))
				second_end++;
			size_t total = token_length + (second_end - second);
			if (all_digits && second_end - second >= 2 &&
			    total >= MIN_CODE_LEN && total <= MAX_CODE_LEN) {
				memcpy(token, text + start, token_length);
				memcpy(token + token_length, text + second, second_end - second);
				kind = NUMERIC;
			} else {
				i = run;
				continue;
			}
		}
		if (token[0]) {
			int score = score_candidate(token, start, start + strlen(token), kind,
						    text);
			if (score >= SCORE_THRESHOLD && score > best.score)
				snprintf(best.code, sizeof(best.code), "%s", token);
		}
		i = run;
	}
	if (!best.code[0])
		return false;
	snprintf(out, size, "%s", best.code);
	return true;
}
