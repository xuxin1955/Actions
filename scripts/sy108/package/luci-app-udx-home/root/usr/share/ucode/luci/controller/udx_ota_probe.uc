/* OTA 下载线路测速（独立模块，避免与 udx_home.uc 并发改同一文件）。
 *
 * 用户 2026-11-24：有更新时弹出下载浮窗，三个加速节点后面要显示各自
 * 耗时，一眼看出哪个快。这个接口串行探测四条线路（直连 + 三节点），
 * 每条用 curl 取 release API 的开头 1KB，检查 HTTP 码并解析 JSON 里
 * 是否有 tag_name（githubproxy.cc 会回自己的首页 HTML，HTTP 200 但不是
 * 有效响应，必须挡掉）。
 *
 * 注意 ucode 的 system() 不返回 stdout，只能让 shell 把结果 -o 落文件，
 * 再用 readfile() 读回来；每次尝试前必须删掉临时文件，否则 curl 解析
 * 失败时可能读到上一轮的残留结果（假成功）。
 */
import { readfile, writefile } from 'fs';

const API = 'https://api.github.com/repos/lai-art/sy108-mainline/releases/latest';

/* 2026-12-02 从设备实测（下载方是设备，所以必须在设备上测），每站跑 3 次：
 *   直连            200  0.38 / 0.47 / 0.71s  ← 目前最快
 *   gh-proxy.com    200  0.77 / 0.78 / 1.02s
 *   gh-proxy.org    200  0.85 / 0.88 / 1.12s
 * 加速站比直连多一跳，所以正常情况下直连最快；它们的价值在于
 * 访问不了 github.com 时兜底（这正是这个下拉框存在的理由）。
 *
 * 已剔除（都实测过，不要再加回来）：
 *   ghproxy.net     连接超时 8s
 *   githubproxy.cc  返回自己首页 HTML，46KB 无 tag_name
 *   ghfast.top      api.github.com 403；换成 releases/latest 有时能拿 302，
 *                   但时通时不通，不可靠
 *   另外试过 gh.llkk.cc / hub.gitmirror.com / ghproxy.cfd / github.moeyy.xyz /
 *   ghproxy.link / gh.monlor.com / ghproxy.imciel.com / gh.zzs6.net /
 *   ghapi.hesy.cc / gh.7v1.cn / ghproxy.1314.codes / gh.mrrui.com /
 *   gh-proxy.muyuzh.top 等，均连接失败或返回非 JSON。
 */
const NODES = [
	{ key: 'direct',       url: '' },
	{ key: 'gh-proxy.com', url: 'https://gh-proxy.com/' },
	{ key: 'gh-proxy.org', url: 'https://gh-proxy.org/' }
];

const PROBE_OUT = '/tmp/.udx-ota-probe.out';
const PROBE_META = '/tmp/.udx-ota-probe.meta';

/* 读文件；ucode 的 readfile() 失败返回 null，统一成空串 */
function _rd(path) {
	return readfile(path) ?? '';
}

function probe_one(node) {
	let target = node.url + API;
	let cmd = sprintf(
		"rm -f %s %s; curl -sS -L -m 6 " +
		  "-H 'Accept: application/vnd.github+json' -H 'User-Agent: sy108-ota' " +
		  "-o %s -w '%%{http_code} %%{time_total}' '%s' > %s 2>/dev/null",
		PROBE_OUT, PROBE_META, PROBE_OUT, target, PROBE_META);
	try { system(cmd); } catch (e) { }

	let meta = trim(_rd(PROBE_META));
	let parts = split(meta, ' ');
	let code = (length(parts) > 0) ? int(parts[0]) : 0;
	let ms = 0;
	if (length(parts) > 1) {
		/* curl 的 %{time_total} 是 "1.234567" 这种小数秒字符串。ucode 没有
		 * number()，int("1.234") 也不行；用 split('.') 取整数和小数前三位
		 * 自己拼出毫秒整数：1.234567 -> 1234。 */
		let d = split(parts[1], '.');
		if (length(d) > 0) {
			let frac = (length(d) > 1) ? substr(sprintf('%s000', d[1]), 0, 3) : '000';
			ms = int(d[0]) * 1000 + int(frac);
		}
	}
	let ok = false, note = null;
	let body = _rd(PROBE_OUT);
	if (code == 200) {
		let j = null;
		try { j = json(body); } catch (e) { j = null; }
		if (type(j) == 'object' && j?.tag_name != null)
			ok = true;
		else
			note = '返回非JSON';
	} else if (code == 0) {
		note = '连接失败';
	} else {
		note = sprintf('HTTP %d', code);
	}

	return { code: code, ms: ms, ok: ok, note: note };
}

function ota_probe() {
	http.prepare_content('application/json; charset=UTF-8');
	http.write_json({ ok: false, error: 'disabled' });
	return;
	http.prepare_content('application/json; charset=UTF-8');
	let results = {};
	let best = null, best_ms = 0;

	for (let n in NODES) {
		let r = probe_one(n);
		results[n.key] = r;
		if (r.ok && (best == null || r.ms < best_ms)) {
			best = n.key;
			best_ms = r.ms;
		}
	}

	try { system(sprintf('rm -f %s %s', PROBE_OUT, PROBE_META)); } catch (e) { }

	http.write_json({ ok: true, results: results, best: best });
}

return {
	ota_probe: ota_probe
};
