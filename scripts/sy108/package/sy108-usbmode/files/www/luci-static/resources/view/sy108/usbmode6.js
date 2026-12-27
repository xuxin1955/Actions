// SPDX-License-Identifier: Apache-2.0
'use strict';
'require view';
'require fs';
'require ui';

function parse(out) {
	var r = {};
	(out || '').trim().split('\n').forEach(function(l) {
		var i = l.indexOf('=');
		if (i > 0)
			r[l.substring(0, i)] = l.substring(i + 1).trim();
	});
	return r;
}

function row(label, value) {
	return E('div', { 'class': 'tr' }, [
		E('div', { 'class': 'td left', 'width': '33%' }, label),
		E('div', { 'class': 'td left' }, value)
	]);
}

return view.extend({
	load: function() {
		return fs.exec('/usr/libexec/sy108-usbmode', [ 'status' ])
			.catch(function() { return { stdout: '' }; });
	},

	showQueued: function(want) {
		var isHost = (want === 'host');

		ui.showModal(isHost ? _('已发起：切到 Host') : _('已发起：切到 Device'), [
			E('p', {}, _('5 秒后执行，页面会断开。')),
			E('ol', { 'style': 'line-height:1.8' }, isHost ? [
				E('li', {}, _('把 USB-C 从电脑拔下，改插 USB 网卡。')),
				E('li', {}, _('约 10 秒后打开 http://192.168.66.1。'))
			] : [
				E('li', {}, _('把 USB-C 从网卡拔下，插到电脑。')),
				E('li', {}, _('约 10 秒后打开 http://192.168.66.1。'))
			]),
			E('p', { 'style': 'color:#b26a00' }, isHost
				? _('口上没插 USB 网卡时，后台无法再进入。')
				: _('口上不是电脑时，后台无法再进入。')),
			E('div', { 'class': 'right' }, [
				E('button', {
					'class': 'btn cbi-button-action important',
					'click': function() {
						ui.hideModal();
						window.setTimeout(function() { location.reload(); }, 500);
					}
				}, _('知道了'))
			])
		]);
	},

	doSwitch: function(want) {
		var self = this;
		var isHost = (want === 'host');

		return ui.showModal(
			isHost ? _('切换到 Host 模式') : _('切换到 Device 模式'), [
			E('p', {}, isHost
				? _('USB 口变成主机口，要插 USB 网卡才能进后台。')
				: _('USB 口变回 USB 网卡，要把线插到电脑才能进后台。')),
			E('p', {}, _('点确认后 5 秒执行，页面会断开。')),
			E('div', { 'class': 'right' }, [
				E('button', { 'class': 'btn', 'click': ui.hideModal }, _('取消')),
				' ',
				E('button', {
					'class': 'btn cbi-button-action important',
					'click': ui.createHandlerFn(self, function() {
						return fs.exec('/usr/libexec/sy108-usbmode', [ 'defer', want ])
							.then(function() {
								ui.hideModal();
								self.showQueued(want);
							})
							.catch(function() {
								ui.hideModal();
								self.showQueued(want);
							});
					})
				}, _('确认切换'))
			])
		]);
	},

	render: function(res) {
		var u = parse(res && res.stdout);
		var isHost = (u.role === 'host');

		return E('div', { 'class': 'cbi-map' }, [
			E('h2', {}, _('网络模式（USB 口）')),
			E('div', { 'class': 'cbi-map-descr' }, _(
				'这颗芯片只有一个 USB-C 口，同一时间只能当主机（插 USB 网卡）或当网卡（插电脑）。')),

			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, _('当前状态')),
				E('div', { 'class': 'table' }, [
					row(_('USB 角色'), E('strong', {}, isHost ? _('Host（主机口）') : _('Device（USB 网卡）'))),
					row(_('管理地址'), '192.168.66.1')
				])
			]),

			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, _('切换')),
				E('div', { 'class': 'cbi-value' }, [
					E('div', { 'class': 'cbi-value-field' }, [
						E('button', {
							'class': 'btn cbi-button cbi-button-action' + (isHost ? ' important' : ''),
							'disabled': isHost ? 'disabled' : null,
							'click': ui.createHandlerFn(this, function() { return this.doSwitch('host'); })
						}, _('切到 Host')),
						' ',
						E('button', {
							'class': 'btn cbi-button cbi-button-action' + (isHost ? '' : ' important'),
							'disabled': isHost ? null : 'disabled',
							'click': ui.createHandlerFn(this, function() { return this.doSwitch('device'); })
						}, _('切到 Device'))
					])
				]),
				E('div', { 'class': 'cbi-value-description' }, _(
					'验证阶段！重启后默认回Device模式'))
			])
		]);
	}
});
