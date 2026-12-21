// SPDX-License-Identifier: GPL-2.0-only
'use strict';
'require view';
'require form';
'require uci';
'require fs';
'require ui';
'require rpc';
'require request';
'require poll';
'require dom';

/*
 * Network > Wireless on a FRITZ!Box x490: the radios sit on the WASP, a
 * second SoC the box boots over a cable of its own. /etc/init.d/avm-wasp
 * keeps it running and pushes /etc/config/wasp to it on every change;
 * /var/run/avm-wasp/status.json says how it is doing.
 */

var STATUS = '/var/run/avm-wasp/status.json';
var INIT = '/etc/init.d/avm-wasp';
var FW = '/usr/share/avm-wasp/firmware.sh';
var FW_TMP = '/var/run/avm-wasp-ui/avm-wasp-fw-upload.';

function readStatus() {
	return L.resolveDefault(fs.read(STATUS), '').then(function(text) {
		var st = null;

		try { st = JSON.parse(text); } catch (e) {}
		if (st && st.wasp) {
			try {
				var r = JSON.parse(st.wasp).result;
				st.wasp = Array.isArray(r) ? r[1] : null;
			} catch (e) { st.wasp = null; }
		}
		return st;
	});
}

function readFw() {
	return L.resolveDefault(fs.exec(FW, [ 'status' ]), null).then(function(r) {
		try { return r && r.stdout ? JSON.parse(r.stdout) : null; } catch (e) { return null; }
	});
}

/* The state box above the settings. */
function statusNode(st) {
	var STATES = {
		running: _('running'),
		booting: _('starting'),
		nofirmware: _('boot file missing'),
		error: _('error'),
		off: _('off')
	};
	var rows = [], aps;

	if (!st)
		return E('em', {}, _('The WASP service has not reported yet.'));
	rows.push([ _('WASP'), E('strong', { 'style': st.state == 'running' ? 'color:#2a7d2a' :
		(st.state == 'error' || st.state == 'nofirmware') ? 'color:#b32d2d' : '' },
		STATES[st.state] || st.state) ]);
	if (st.detail)
		rows.push([ _('Detail'), st.detail ]);
	aps = (st.wasp && st.wasp.aps) || [];
	if (st.state == 'running' && !aps.length)
		rows.push([ _('Access point'), _('off') ]);
	if (st.state == 'running' && st.wasp && st.wasp.pci5g === false)
		rows.push([ _('5 GHz'), _('radio not found') ]);
	if (st.wasp && st.wasp.capsman)
		rows.push([ _('CAPsMAN'), st.wasp.capagent ?
			_('CAP running, address %s').format(st.wasp.address || _('none yet')) :
			_('CAP not running') ]);
	aps.forEach(function(ap) {
		rows.push([ ap.band == '5g' ? _('Access point 5 GHz') : ap.band == '2g' ? _('Access point 2.4 GHz') : _('Access point'),
			'%s (%s)'.format(ap.ssid, ap.ifname) ]);
		rows.push([ _('Channel'), '%s%s'.format(ap.channel, ap.width ? ' / ' + ap.width : '') ]);
		if (ap.txpower)
			rows.push([ _('Transmit power'), '%s dBm'.format(ap.txpower) ]);
		rows.push([ _('Clients'), String(ap.clients) ]);
	});
	return E('table', { 'class': 'table' }, rows.map(function(r) {
		return E('tr', { 'class': 'tr' }, [
			E('td', { 'class': 'td left', 'width': '33%' }, r[0]),
			E('td', { 'class': 'td left' }, r[1])
		]);
	}));
}

function fwAnswer(r) {
	var j = null;

	try { j = r && r.stdout ? JSON.parse(r.stdout) : null; } catch (e) {}
	if (r && r.code == 0 && j && !j.error)
		return null;
	return (j && j.error) || (r && r.stderr) || _('no answer from the box');
}

function fwFail(msg) {
	ui.hideModal();
	ui.addNotification(null, E('p', {}, [ _('File not changed: %s').format(msg) ]), 'danger');
}

function fwDone(msg) {
	ui.hideModal();
	ui.addNotification(null, E('p', {}, msg), 'info');
	window.setTimeout(function() { window.location.reload(); }, 1500);
}

function fwUpload(f) {
	var input = E('input', { 'type': 'file', 'style': 'display:none' });

	input.addEventListener('change', function() {
		var file = input.files && input.files[0], data;

		input.parentNode.removeChild(input);
		if (!file)
			return;
		ui.showModal(_('Uploading'), [ E('p', { 'class': 'spinning' }, file.name) ]);
		data = new FormData();
		data.append('sessionid', rpc.getSessionID());
		data.append('filename', FW_TMP + f.role);
		data.append('filedata', file);
		fs.exec(INIT, [ 'ui_dir' ]).then(function() {
			return request.post(L.env.cgi_base + '/cgi-upload', data, { timeout: 0 });
		}).then(function(res) {
			if (!res.ok)
				throw new Error(res.statusText || ('HTTP ' + res.status));
			return fs.exec(FW, [ 'install', f.role, FW_TMP + f.role ]);
		}).then(function(r) {
			var err = fwAnswer(r);

			if (err)
				return fwFail(err);
			fwDone(_('%s is in place. The WASP is starting again with it.').format(f.name));
		}).catch(function(e) {
			fwFail(e.message || e);
		});
	});
	document.body.appendChild(input);
	input.click();
}

function fwDelete(f) {
	ui.showModal(_('Delete %s?').format(f.name), [
		E('p', {}, _('The WASP cannot boot without it: wireless stays off until the file is uploaded again.')),
		E('div', { 'class': 'right' }, [
			E('button', { 'class': 'btn', 'click': ui.hideModal }, _('Cancel')), ' ',
			E('button', { 'class': 'btn cbi-button-negative', 'click': function() {
				ui.showModal(_('Deleting'), [ E('p', { 'class': 'spinning' }, f.name) ]);
				return fs.exec(FW, [ 'delete', f.role ]).then(function(r) {
					var err = fwAnswer(r);

					if (err)
						return fwFail(err);
					fwDone(_('%s is deleted.').format(f.name));
				});
			} }, _('Delete'))
		])
	]);
}

function fwNode(fw) {
	var ROLES = {
		netboot: _('Network boot firmware (AVM)'),
		image: _('WASP system (OpenWrt)')
	};
	var STATES = { ok: _('present'), unknown: _('present, unknown build'), missing: _('missing') };

	if (!fw)
		return E('p', {}, _('The boot file check is not installed on this box.'));
	return E('div', {}, [
		E('p', {}, _('The WASP has no flash of its own: the box sends it two files on every start. The network boot firmware comes from AVM and cannot be shipped with OpenWrt; take netboot.fw from the FRITZ!OS image of this box. The WASP system is the OpenWrt image built for the WASP (wasp-image.bin). Both are kept in %s and survive a firmware upgrade of the box.').format(fw.dir)),
		E('table', { 'class': 'table cbi-section-table' }, [
			E('tr', { 'class': 'tr table-titles' }, [
				E('th', { 'class': 'th' }, _('File')),
				E('th', { 'class': 'th' }, _('Name')),
				E('th', { 'class': 'th' }, _('SHA-256')),
				E('th', { 'class': 'th' }, _('State')),
				E('th', { 'class': 'th' }, '')
			])
		].concat((fw.files || []).map(function(f) {
			return E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td' }, ROLES[f.role] || f.role),
				E('td', { 'class': 'td' }, f.name),
				E('td', { 'class': 'td' }, f.sha256 ?
					E('span', { 'title': f.sha256 }, f.sha256.substr(0, 12) + '…') : '-'),
				E('td', { 'class': 'td' }, E('strong', { 'style': f.state == 'ok' ? 'color:#2a7d2a' :
					f.state == 'missing' ? 'color:#b32d2d' : '' },
					(STATES[f.state] || f.state) + (f.version ? ' (' + f.version + ')' : ''))),
				E('td', { 'class': 'td' }, [
					E('button', { 'class': 'btn cbi-button cbi-button-action',
						'click': function() { fwUpload(f); } }, _('Upload…')), ' ',
					f.state == 'missing' ? '' : E('button', { 'class': 'btn cbi-button cbi-button-negative',
						'click': function() { fwDelete(f); } }, _('Delete'))
				])
			]);
		})))
	]);
}

/* DE: 5 GHz channels, from 52 on only after a radar check (DFS) */
var CHANNELS_5G = [ 36, 40, 44, 48, 52, 56, 60, 64,
	100, 104, 108, 112, 116, 120, 124, 128, 132, 136, 140 ];

/* Show or hide the access point sections: with CAPsMAN on, the manager
 * sets the radios and these settings rest. */
function showRadioSections(show) {
	[ '2g', '5g' ].forEach(function(band) {
		var el = document.getElementById('avm-wasp-radio-' + band);

		if (el)
			el.style.display = show ? '' : 'none';
	});
}

/* The settings of one access point (section radio '2g' or radio '5g'). */
function radioSection(m, band, title) {
	var s = m.section(form.NamedSection, band, 'radio', title);
	var o, ch;

	s.render = function() {
		return Promise.resolve(form.NamedSection.prototype.render.apply(this, arguments)).then(function(node) {
			node.id = 'avm-wasp-radio-' + band;
			if (uci.get('wasp', 'capsman', 'enabled') == '1')
				node.style.display = 'none';
			return node;
		});
	};

	o = s.option(form.Flag, 'disabled', _('Enable'));
	o.enabled = '0';
	o.disabled = '1';
	o.default = '1';
	o.rmempty = false;

	o = s.option(form.Value, 'ssid', _('Network name (SSID)'));
	o.datatype = 'maxlength(32)';
	o.rmempty = false;

	o = s.option(form.ListValue, 'encryption', _('Encryption'));
	o.value('psk2+ccmp', _('WPA2-PSK'));
	o.value('sae-mixed', _('WPA2-PSK/WPA3-SAE mixed mode'));
	o.value('sae', _('WPA3-SAE'));
	o.default = 'sae-mixed';

	o = s.option(form.Value, 'key', _('Password'),
		_('8 to 63 characters. Without one the access point stays off.'));
	o.password = true;
	o.rmempty = false;
	o.validate = function(id, v) {
		if (v.length < 8 || v.length > 63)
			return _('8 to 63 characters');
		if (!/^[\x20-\x7e]*$/.test(v))
			return _('Only printable ASCII characters');
		return true;
	};

	if (band == '2g') {
		o = s.option(form.ListValue, 'mode', _('Mode'),
			_('Leaving out 802.11b makes the network faster for everyone; 802.11n only also locks out g-only devices.'));
		o.value('bgn', _('802.11b/g/n'));
		o.value('gn', _('802.11g/n'));
		o.value('n', _('802.11n only'));
		o.default = 'gn';

		o = s.option(form.ListValue, 'channel', _('Channel'));
		o.value('auto', _('auto'));
		for (ch = 1; ch <= 13; ch++)
			o.value(String(ch), '%d (%d MHz)'.format(ch, 2407 + 5 * ch));
		o.default = 'auto';

		o = s.option(form.ListValue, 'htmode', _('Channel width'),
			_('40 MHz is faster, but the access point falls back to 20 MHz when it sees other networks nearby.'));
		o.value('HT20', _('20 MHz'));
		o.value('HT40', _('40 MHz'));
		o.default = 'HT20';
	} else {
		o = s.option(form.ListValue, 'channel', _('Channel'),
			_('On channels from 52 on the access point first listens for radar for a minute (on 120 to 128 for ten minutes) and changes the channel when it hears one.'));
		o.value('auto', _('auto'));
		CHANNELS_5G.forEach(function(c) {
			o.value(String(c), (c >= 52 ? '%d (%d MHz, %s)' : '%d (%d MHz)')
				.format(c, 5000 + 5 * c, _('radar detection')));
		});
		o.default = 'auto';

		o = s.option(form.ListValue, 'htmode', _('Channel width'),
			_('Wider channels are faster; 80 MHz takes four neighbouring channels.'));
		o.value('VHT20', _('20 MHz'));
		o.value('VHT40', _('40 MHz'));
		o.value('VHT80', _('80 MHz'));
		o.default = 'VHT80';
	}

	o = s.option(form.ListValue, 'txpower', _('Maximum transmit power'));
	o.value('', _('as much as allowed'));
	(band == '2g' ? [ 20, 17, 14, 11, 8, 5, 2 ] : [ 23, 20, 17, 14, 11, 8, 5, 2 ]).forEach(function(p) {
		o.value(String(p), '%d dBm (%d mW)'.format(p, Math.round(Math.pow(10, p / 10))));
	});
}

return view.extend({
	load: function() {
		return Promise.all([ readStatus(), readFw() ]);
	},

	render: function(data) {
		var st = data[0], fw = data[1];
		var m, s, o;

		m = new form.Map('wasp', _('Wireless'),
			_('The access point of this box runs on its WASP, the second chip with the radios. Changes are sent to it when they are applied; the access point is back after a few seconds.'));

		s = m.section(form.NamedSection, 'main', 'wasp', _('State'));
		o = s.option(form.DummyValue, '_status');
		o.rawhtml = true;
		o.render = function() {
			var node = E('div', { 'id': 'avm-wasp-status', 'class': 'cbi-value' }, statusNode(st));

			poll.add(function() {
				return readStatus().then(function(n) {
					var el = document.getElementById('avm-wasp-status');

					if (el)
						dom.content(el, statusNode(n));
				});
			}, 10);
			return node;
		};
		o = s.option(form.Flag, 'enabled', _('Start the WASP'),
			_('Off: the WASP is powered down and there is no wireless at all.'));
		o.rmempty = false;
		o.default = '1';

		s = m.section(form.NamedSection, 'capsman', 'capsman', _('CAPsMAN'),
			_('The box can also be a CAP of a MikroTik RouterOS 7 CAPsMAN (WiFi manager): the manager then sets network names, security and channels of both radios, and the access point settings below rest. The WASP takes an address from DHCP in the LAN to reach the manager.'));
		s.addremove = false;
		o = s.option(form.Flag, 'enabled', _('Run the radios by CAPsMAN'));
		o.rmempty = false;
		o.default = '0';
		o.onchange = function(ev, section_id, value) {
			showRadioSections(value != '1');
		};
		o = s.option(form.Value, 'manager', _('Manager address'),
			_('Empty: find the manager in the LAN by CAPsMAN discovery.'));
		o.datatype = 'ipaddr';
		o.placeholder = _('discovery');
		o.depends('enabled', '1');
		o = s.option(form.Value, 'identity', _('Name of the CAP'),
			_('Shown on the manager. Empty: the host name of this box.'));
		o.datatype = 'hostname';
		o.depends('enabled', '1');
		o = s.option(form.Flag, 'announce_ax', _('Offer the radios as Wi-Fi 6 (ax)'),
			_('The radios are Wi-Fi 4 (802.11n, 2.4 GHz) and Wi-Fi 5 (802.11ac, 5 GHz). On: the manager is told they also do 2ghz-ax and 5ghz-ax, so that profiles and provisioning rules written for ax match. Clients still see an 802.11n/ac access point.'));
		o.rmempty = false;
		o.default = '0';
		o.depends('enabled', '1');

		radioSection(m, '2g', _('2.4 GHz'));
		radioSection(m, '5g', _('5 GHz'));

		s = m.section(form.NamedSection, 'main', 'wasp', _('Boot files'));
		o = s.option(form.DummyValue, '_fw');
		o.rawhtml = true;
		o.render = function() { return E('div', { 'class': 'cbi-value' }, fwNode(fw)); };

		return m.render();
	}
});
