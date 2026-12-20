// System page: firmware images, updates, time servers, logs, restart and factory reset.

const API = "../api/extras/system";
const UP = "../api/extras/update";
const $ = (id) => document.getElementById(id);
let offset = 0; // Device clock minus this computer's, in ms
let zone = "";
let editing = false;

async function call(method, path, body) {
	const opts = {method: method, headers: {}};
	if (body !== undefined) {
		opts.headers["Content-Type"] = "application/json";
		opts.body = JSON.stringify(body);
	}
	const resp = await fetch(path.startsWith("../") ? path : `${API}/${path}`, opts);
	if (resp.status === 401) {
		location.href = "../login";
		throw new Error("Not logged in");
	}
	let data = {};
	try {
		data = await resp.json();
	} catch {
		// nginx error pages are not JSON
	}
	if (!resp.ok) {
		throw new Error(data.error || `The device answered ${resp.status}`);
	}
	return data;
}

function showError(text) {
	$("error").hidden = !text;
	$("error").textContent = text || "";
}

function renderFirmware(fw) {
	// A restart now would boot the older image back (the update is not confirmed yet): the helper refuses it too.
	// (The poll draws this again: a button is only enabled again when no action is under way.)
	for (const id of ["restart", "up-restart", "reset", "reset-go"]) {
		$(id).disabled = !!fw.restart_refused || acting;
	}
	for (const id of ["restart-note", "reset-note"]) {
		$(id).hidden = !fw.restart_refused;
		$(id).textContent = fw.restart_refused || "";
	}
	const box = $("images");
	box.replaceChildren();
	$("failed").hidden = !fw.failed || fw.failed === fw.booted;
	$("failed-text").textContent = "The last new version did not start" +
		(fw.health_failed ? ` (${fw.health_failed} did not come up)` : "") +
		", so the device went back to this one. The boot log is in the downloaded logs.";
	for (const im of fw.slots) {
		if (!im.present) {
			continue;
		}
		const running = (im.slot === fw.booted);
		const row = document.createElement("div");
		row.className = "sy-image" + (running ? " on" : "");
		const text = document.createElement("div");
		const title = document.createElement("div");
		title.className = "net-strong";
		const slot = document.createElement("span");
		slot.className = "sy-slot";
		slot.textContent = im.slot;
		title.append(slot, [im.name, im.version || im.build].filter(Boolean).join(" ") || "Unknown version");
		const detail = document.createElement("div");
		detail.className = "net-small";
		if (running) {
			detail.textContent = "Running";
		} else if (im.slot === fw.failed) {
			detail.textContent = "Did not start";
		} else if (im.slot === fw.trial) {
			detail.textContent = "Tried at the next start";
		} else {
			detail.textContent = "The version before";
		}
		if (im.version && im.build) {
			detail.textContent += ` · build ${im.build}`;
		}
		text.append(title, detail);
		row.append(text);
		// Going back needs a start from a slot (not the development path), to the other, working image.
		if (im.rollback_refused) {
			detail.textContent += ` · cannot go back here: ${im.rollback_refused}`;
		} else if (!running && (fw.booted === "a" || fw.booted === "b") && im.slot !== fw.failed && im.slot !== fw.trial) {
			const button = document.createElement("button");
			button.type = "button";
			button.textContent = "Go back to this version";
			button.addEventListener("click", () => ask("rollback-ask"));
			row.append(button);
		}
		box.append(row);
	}
}

function renderTime(time) {
	offset = time.now * 1000 - Date.now();
	zone = time.zone;
	if (time.synced && time.server_name) {
		$("sync").textContent = `Set from ${time.server_address || time.server_name}` +
			(time.server_address && time.server_address !== time.server_name ? ` (${time.server_name})` : "");
	} else {
		$("sync").textContent = time.synced ? "Set from the network" : "Not set yet: no time server answered";
	}
	$("sync").style.color = time.synced ? "#8fcf9a" : "#e2c08d";
	if (!editing) {
		$("ntp").value = time.servers.join(" ");
	}
	tickClock();
}

function tickClock() {
	const now = new Date(Date.now() + offset);
	let text;
	try {
		const parts = new Intl.DateTimeFormat("sv-SE", {
			timeZone: zone || "UTC", year: "numeric", month: "2-digit", day: "2-digit",
			hour: "2-digit", minute: "2-digit", second: "2-digit", hour12: false,
		}).format(now);
		text = `${parts} ${zone || "UTC"}`;
	} catch {
		text = now.toISOString().replace("T", " ").slice(0, 19) + " UTC";
	}
	$("clock").textContent = text;
}

function ask(id) {
	for (const other of ["rollback-ask", "restart-ask", "reset-ask"]) {
		$(other).hidden = (other !== id);
	}
}

// After a restart or a reset the page cannot reach the device for a while.
function gone(text) {
	ask(null);
	for (const button of document.querySelectorAll("button")) {
		button.disabled = true;
	}
	$("gone").hidden = false;
	$("gone").textContent = text;
}

let acting = false; // A restart, rollback or reset was asked for: the poll must not enable its buttons again

async function act(path, button, text) {
	acting = true;
	button.disabled = true;
	try {
		showError(null);
		await call("POST", path, {});
		gone(text);
	} catch (ex) {
		showError(ex.message);
		acting = false;
		button.disabled = false;
	}
}

// ---- Updates ----

const BUSY = ["downloading", "uploading", "verifying", "installing", "copying"];
const UP_BOXES = ["up-idle", "up-available", "up-busy", "up-unsigned", "up-approve", "up-ready", "up-installed", "up-error"];
let upPoll = null;
let shownSha = "";  // The image this page showed: Install names it, and the device refuses another
let autoInstall = false; // "Download and install": a verified download installs without a second click

function since(seconds) {
	const m = Math.round((Date.now() / 1000 - seconds) / 60);
	if (m < 1) {
		return "just now";
	}
	if (m < 60) {
		return `${m} min ago`;
	}
	const h = Math.round(m / 60);
	return h < 36 ? `${h} h ago` : `${Math.round(h / 24)} days ago`;
}

function upShow(id) {
	for (const box of UP_BOXES) {
		$(box).hidden = (box !== id);
	}
}

function renderUpdate(s) {
	const job = s.job || {state: "idle"};
	const name = s.current.name || "The system";
	$("up-auto").checked = s.auto;
	$("up-token").placeholder = s.token ? "Saved (type a new one to replace it, or save empty to remove)" : "github_pat_...";
	if (BUSY.includes(job.state)) {
		upShow("up-busy");
		const what = {
			downloading: `Downloading ${job.version || ""}`.trim(), uploading: "Sending the file to the device",
			verifying: "Checking the signature",
			installing: job.by === "screen" ? "Installing from the device" : "Installing in the other copy",
			copying: "Copying the image for the device to check",
		}[job.state];
		const pct = ["installing", "verifying", "copying"].includes(job.state) ? 100 : (job.pct || 0);
		$("up-busy-text").textContent = what;
		$("up-pct").textContent = `${pct}%`;
		$("up-bar").setAttribute("aria-valuenow", pct);
		$("up-bar-fill").style.width = `${pct}%`;
		if (!upPoll) {
			upPoll = setInterval(() => call("GET", `${UP}/state`).then(renderUpdate).catch(() => null), 1000);
		}
		return;
	}
	clearInterval(upPoll);
	upPoll = null;
	if (job.state === "approving") {
		openApproval(job);
		upShow("up-approve");
		return;
	}
	closeApproval();
	shownSha = job.sha256 || "";
	if (job.state === "ready" && job.signed) {
		$("up-ready-text").textContent = `${name} ${job.version} is verified`;
		upShow("up-ready");
		if (autoInstall) {
			autoInstall = false;
			install(false);
		}
	} else if (job.state === "ready") {
		autoInstall = false;
		$("up-unsigned-what").textContent = job.source === "file" ? "This file is not signed by the project." :
			"This release is not signed by the project.";
		$("up-unsigned-why").textContent = job.why ? `(${job.why}.)` : "";
		$("up-unsigned-hash").textContent = job.sha256 ? `sha256 ${job.sha256.slice(0, 16)} \u00b7 ${imageMb(job.size)} MB` : "";
		$("up-trust").checked = false;
		$("up-install-anyway").disabled = true;
		upShow("up-unsigned");
	} else if (job.state === "installed") {
		$("up-installed-text").textContent = job.version ? `${name} ${job.version} is installed` : "The new version is installed";
		upShow("up-installed");
	} else if (job.state === "error") {
		autoInstall = false;
		$("up-error-text").textContent = job.error;
		upShow("up-error");
	} else if (s.available) {
		const a = s.available;
		$("up-new").textContent = `${name} ${a.version} is available`;
		$("up-new-badge").className = "sy-badge " + (a.signed ? "ok" : "warn");
		$("up-new-badge").textContent = a.signed ? "✓ Signed" : "Not signed";
		const size = a.image ? ` \u00b7 ${Math.round(a.image.size / 1048576)} MB` : " · no image in this release";
		$("up-new-info").textContent = (a.published_at ? `Released ${since(Date.parse(a.published_at) / 1000)}` : "") + size;
		$("up-notes").replaceChildren(...(a.notes || []).map((n) => {
			const li = document.createElement("li");
			li.textContent = n;
			return li;
		}));
		$("up-link").href = a.url || "#";
		$("up-link").hidden = !a.url;
		$("up-download").disabled = !a.image;
		upShow("up-available");
	} else {
		$("up-title").textContent = s.checked_at && !s.check_error ? "This is the latest version" :
			(s.check_error ? "Could not check for updates" : "Not checked yet");
		const where = s.repo ? ` on github.com/${s.repo}` : "";
		$("up-checked").textContent = s.check_error ? s.check_error :
			(s.checked_at ? `Checked ${since(s.checked_at)}${where}` : `Releases come from github.com/${s.repo || "?"}`);
		$("up-checked").classList.toggle("sy-red", !!s.check_error);
		upShow("up-idle");
	}
}

// An image that is not verified installs only with the code the device shows on its front screen. Root made
// the code and copied the image; this page asks (Install anyway), shows what was asked as the screen does, and
// sends the request's id with the code the person typed. It reads the request's state every 2 s only while the
// dialog is open. The code goes nowhere but to the device, as typed.
const APPROVAL_ENDED = {
	expired: "The code expired. Download or send the image again.",
	refused: "Refused on the device.",
	burnt: "Too many wrong codes: this request is spent. Wait a little, then download or send the image again.",
	replaced: "A newer request replaced this one. Download or send the image again.",
	cancelled: "This request was cancelled.",
	done: "This request was already used.",
	none: "This request is gone. Download or send the image again.",
};
let ia = null;  // {id, timer, sending, ended} while the dialog is open

// The size in MB with one decimal, as the front screen shows it
function imageMb(bytes) {
	const tenth = Math.floor((Number(bytes) * 10 + 500000) / 1000000);
	return `${Math.floor(tenth / 10)}.${tenth % 10}`;
}

// As the front screen shows it, on two lines: "sha256 " and the first 16 hex digits, then the size in MB
function shortImage(what) {
	const m = /^sha256 ([0-9a-f]{16}), ([0-9]+) bytes$/.exec(String(what));
	return m ? [`sha256 ${m[1]}`, `${imageMb(m[2])} MB`] : [String(what), ""];
}

// The file the person chose, hashed here (the Web Crypto digest reads all of it into memory: fine up to this size).
// Only an uploaded image has one; a download has no local file. The promise gives the hex digest, or "" if it
// could not be made.
const LOCAL_HASH_MAX = 512 * 1024 * 1024;
let localHash = null;

function hashLocalFile(file) {
	if (file.size > LOCAL_HASH_MAX || !(window.crypto && crypto.subtle)) {
		return Promise.resolve("");
	}
	return file.arrayBuffer().then((buf) => crypto.subtle.digest("SHA-256", buf)).then((digest) =>
		Array.from(new Uint8Array(digest), (b) => b.toString(16).padStart(2, "0")).join("")).catch(() => "");
}

// Next to the hash root shows: whether it is the hash of the file chosen in this page. Nothing when it could not
// be made (too big, no Web Crypto) or when the image was downloaded.
function showLocalMatch(job, my) {
	const box = $("ia-match");
	box.textContent = "";
	const m = /^sha256 ([0-9a-f]{16}),/.exec(String(job.what));
	if (job.source !== "file" || !localHash || !m) {
		return;
	}
	localHash.then((hex) => {
		if (!ia || ia !== my || !hex) {
			return;
		}
		box.textContent = hex.startsWith(m[1]) ? "Matches the file you chose" : "Does not match the file you chose";
	});
}

function showApprovalError(text) {
	// Emptied first and filled a frame later, so a second message is announced again
	const box = $("ia-error");
	box.textContent = "";
	box.hidden = !text;
	if (text) {
		requestAnimationFrame(() => {
			box.textContent = text;
		});
	}
}

function approvalEnded(text) {
	ia.ended = true;
	clearInterval(ia.timer);
	ia.timer = null;
	$("ia-code").disabled = true;
	$("ia-confirm").hidden = true;
	$("ia-cancel").hidden = true;
	$("ia-close").hidden = false;
	$("ia-left").textContent = "";
	showApprovalError(text);
}

function closeApproval() {
	if (!ia) {
		return;
	}
	clearInterval(ia.timer);
	ia = null;
	$("ia-code").value = "";
	$("ia-what").textContent = "";
	$("ia-size").textContent = "";
	$("ia-match").textContent = "";
	showApprovalError(null);
}

function openApproval(job) {
	if (ia && ia.id === job.id) {
		return;  // Already open: it is not redrawn, so what the person typed stays
	}
	closeApproval();
	ia = {id: job.id, timer: null, sending: false, ended: false};
	const [line1, line2] = shortImage(job.what);
	$("ia-what").textContent = line1;
	$("ia-size").textContent = line2;
	showLocalMatch(job, ia);
	$("ia-why").textContent = job.why ? `Not signed by the project: ${job.why}.` : "Not signed by the project.";
	$("ia-code").disabled = false;
	$("ia-code").value = "";
	$("ia-confirm").hidden = false;
	$("ia-confirm").disabled = false;
	$("ia-cancel").hidden = false;
	$("ia-close").hidden = true;
	$("ia-left").textContent = "";
	showApprovalError(null);
	ia.timer = setInterval(pollApproval, 2000);
	setTimeout(() => $("ia-code").focus(), 0);
}

// "" while the request waits for this dialog's code, else why it does not
function approvalEnds(doc, mine) {
	if (doc.id !== mine.id) {
		return APPROVAL_ENDED[doc.state === "none" ? "none" : "replaced"];
	}
	return doc.state === "waiting" ? "" : (APPROVAL_ENDED[doc.state] || APPROVAL_ENDED.none);
}

async function pollApproval() {
	const mine = ia;
	if (!mine || mine.sending || mine.ended) {
		return;
	}
	let doc;
	try {
		doc = await call("GET", `${UP}/approval`);
	} catch {
		return;  // The next poll tries again
	}
	if (ia !== mine || mine.sending) {
		return;  // Closed, or a submit started meanwhile: its answer is the newer one
	}
	const ended = approvalEnds(doc, mine);
	if (ended) {
		approvalEnded(ended);
		return;
	}
	const left = Math.max(0, Number(doc.expires_in) || 0);
	$("ia-left").textContent = `Expires in ${Math.floor(left / 60)}:${String(left % 60).padStart(2, "0")}`
		+ (doc.tries_left < 3 ? `. ${doc.tries_left} ${doc.tries_left === 1 ? "try" : "tries"} left.` : "");
}

async function sendInstallCode() {
	const mine = ia;
	const code = $("ia-code").value.replace(/\s+/g, "");
	if (!mine || mine.ended) {
		return;
	}
	if (!/^[0-9]{6}$/.test(code)) {
		showApprovalError("The code is 6 digits.");
		return;
	}
	mine.sending = true;
	$("ia-confirm").disabled = true;
	showApprovalError(null);
	try {
		renderUpdate(await call("POST", `${UP}/install`, {id: mine.id, code: code}));
	} catch (ex) {
		if (ia !== mine) {
			return;
		}
		mine.sending = false;
		$("ia-confirm").disabled = false;
		$("ia-code").select();
		showApprovalError(ex.message);
		// The state says whether the request lives on (wrong code: tries left) or ended (spent, expired, refused)
		try {
			const ended = approvalEnds(await call("GET", `${UP}/approval`), mine);
			if (ia === mine && ended) {
				approvalEnded(ended);
			}
		} catch {
			// The message above stands
		}
	}
}

async function upAct(path, body, button) {
	if (button) {
		button.disabled = true;
	}
	try {
		showError(null);
		renderUpdate(await call("POST", `${UP}/${path}`, body));
	} catch (ex) {
		showError(ex.message);
	} finally {
		if (button) {
			button.disabled = false;
		}
	}
}

function install(unsigned) {
	return upAct("install", {unsigned: unsigned, sha256: shownSha}, null);
}

// fetch cannot report an upload's progress; XMLHttpRequest can.
function upload(file) {
	showError(null);
	if (!file.name.endsWith(".squashfs")) {
		showError("Pick a system image: a .squashfs file from a release.");
		return;
	}
	localHash = hashLocalFile(file);
	const xhr = new XMLHttpRequest();
	xhr.open("POST", `${UP}/upload`);
	xhr.setRequestHeader("Content-Type", "application/octet-stream");
	xhr.upload.addEventListener("progress", (ev) => {
		if (ev.lengthComputable) {
			const pct = Math.floor(ev.loaded * 100 / ev.total);
			renderUpdate({current: {}, job: {state: "uploading", pct: pct}, auto: $("up-auto").checked, token: false});
		}
	});
	xhr.addEventListener("load", () => {
		if (xhr.status === 401) {
			location.href = "../login";
			return;
		}
		let data = {};
		try {
			data = JSON.parse(xhr.responseText);
		} catch {
			// nginx error page
		}
		if (xhr.status >= 400) {
			showError(data.error || `The device answered ${xhr.status}`);
			call("GET", `${UP}/state`).then(renderUpdate).catch(() => null);
		} else {
			renderUpdate(data);
		}
	});
	xhr.addEventListener("error", () => showError("The upload stopped: the device could not be reached"));
	xhr.send(file);
}

async function refresh() {
	const state = await call("GET", "state");
	renderFirmware(state.firmware);
	renderTime(state.time);
}

// Use the same authenticated API as the rest of the System page.
function moonlightPanel() {
	const reasons = {
		busy: "Close web KVM, wait 15 seconds, then recheck.",
		proof: "The hardware check failed. Full-frame capture is available.",
		late: "The encoder missed a frame. Full-frame capture took over.",
		stream: "DVBM stopped during capture. Recheck before using it again.",
		fullframe: "3440 × 1440 uses full-frame HEVC at 40 Hz without DVBM.",
		timing: "Check the selected HDMI size and refresh rate.",
	};
	let updating = false;
	let supported = false;
	let pending = false;
	let generation = 0;
	let current;
	const buttons = ["ml-normal", "ml-dvbm", "ml-power", "ml-retry"];
	const options = ["resolution", "adaptive", "cap", "boost", "aux", "idle", "repeat", "wait"];
	let dirty = false;
	function showVideo(s, locked) {
		if (!s.video) return;
		$("ml-options").hidden = false;
		$("ml-fields").disabled = locked;
		if (!dirty) {
			for (const k of options) $("ml-" + k).value = String(s.video[k]);
		}
		const res = $("ml-resolution").value;
		const profiles = Array.isArray(s.dvbmModes) ? s.dvbmModes : ["2304x1440"];
		$("ml-resolution").querySelector('[value="3440x1440"]').disabled = !Array.isArray(s.hdmiModes) || !s.hdmiModes.includes("3440x1440");
		const dvbm = s.requested === "dvbm" && profiles.includes(res);
		const adaptive = $("ml-adaptive");
		if (!dvbm && dirty) adaptive.value = "0";
		adaptive.disabled = !dvbm;
		$("ml-tuning").hidden = !dvbm;
		$("ml-extra").hidden = !dvbm || adaptive.value === "0";
		// Show saved server preferences separately from the editable draft.
		// A requested color layer does not prove a client has applied it.
		const ready = s.ready === "dvbm" && s.signal === s.video.resolution && profiles.includes(s.signal);
		const rgb = s.ready === "rgb444";
		const configured = s.video.adaptive === 1;
		const color = rgb ? "Adaptive 4:4:4 selected" : !configured ? "4:2:0" : ready ? "Adaptive 4:2:2 selected" : "4:2:0 · adaptive unavailable";
		$("ml-summary").textContent = (s.signal ? s.signal.replace("x", " × ") : "No signal") + " · " + color;
		$("ml-main-rate").textContent = (ready || rgb) && s.video.cap ?
			"Limit " + s.video.cap + " Mbps" : "Client · up to 60 Mbps";
		$("ml-color-rate").textContent = rgb ? "On demand · part of total" : !configured ? "Off" : !ready ? "Unavailable" :
			"Quality " + s.video.aux + " · on demand";
		const warning = rgb ? "Temporary RGB888 session. The saved DVBM profile returns after disconnect." :
			res === "3440x1440" ? reasons.fullframe :
			!dvbm ? "Adaptive color needs a supported DVBM profile. Full frame uses 4:2:0." :
			adaptive.value === "1" ? "Choose Adaptive 4:2:2 in Prizma for finer color on still areas. Standard clients show the 4:2:0 base." :
			"Standard Moonlight uses H.265 at 4:2:0. Choose Adaptive for finer color on still text in Prizma.";
		const recovery = s.videoFallback ? "The saved profile could not be read. Defaults are in use. Edit and apply to save a new profile. " : "";
		$("ml-warning").textContent = recovery + warning + (res === s.video.resolution ? "" :
			" Changing resolution interrupts HDMI. Your remote desktop may need to reconnect.");
		$("ml-save").disabled = $("ml-revert").disabled = locked || !dirty;
	}
	$("ml-fields").oninput = () => {
		dirty = true;
		$("ml-saved").textContent = "Unsaved changes";
		showVideo(current, false);
	};
	$("ml-revert").onclick = () => {
		dirty = false;
		$("ml-saved").textContent = "";
		showVideo(current, false);
	};
	$("ml-save").onclick = () => {
		if (!dirty || updating || current.busy || current.session) return;
		const video = {};
		for (const key of options) {
			const node = $("ml-" + key);
			if (!node.reportValidity()) return;
			video[key] = key === "resolution" ? node.value : Number(node.value);
		}
		if (video.resolution !== current.video.resolution &&
			!window.confirm("Switch HDMI to " + video.resolution.replace("x", " × ") + "? This interrupts the signal. The previous setting will be restored if the new timing is unavailable.")) return;
		load("video", video);
	};
	function render(s) {
		current = s;
		const waiting = s.busy || updating;
		const fallback = s.ready === "normal" && s.requested === "dvbm" && s.reason !== "fullframe";
		const locked = waiting || s.session || s.ready === "rgb444";
		showVideo(s, locked);
		const label = waiting ? "Checking…" : s.session ? "Connected" : s.running ? "Ready" : s.enabled ? "Unavailable" : "Off";
		$("ml-state").textContent = label;
		$("ml-state").className = "sy-badge" + (waiting || fallback || (!s.running && s.enabled) ? " warn" : s.running ? " ok" : "");
		const colors = {srgb: "sRGB", bt709: "BT.709", bt601: "BT.601", bt2020: "BT.2020"};
		$("ml-color").textContent = "HDMI input · " + (colors[s.hdmi] || "Unknown color space") + " · Base video · 8-bit 4:2:0";
		const path = s.ready === "rgb444" ? "RGB888" : s.ready === "dvbm" ? "DVBM" : "Full frame";
		const mode = s.running ? path + (fallback ? " (fallback)" : "") + " · " : "";
		$("ml-detail").textContent = updating ? "Applying settings…" : mode + (s.enabled ? "Starts at boot" : "Autostart off");
		$("ml-power").textContent = s.running ? "Turn off" : s.enabled ? "Restart" : "Turn on";
		$("ml-power").disabled = locked || (!s.configured && !s.running);
		$("ml-lock").hidden = !s.session;
		for (const key of ["normal", "dvbm"]) {
			const active = key === s.requested;
			const button = $("ml-" + key);
			button.setAttribute("aria-pressed", String(active));
			button.disabled = locked || active || !s.configured;
		}
		$("ml-alert").hidden = waiting || (s.configured && !fallback);
		$("ml-note").textContent = !s.configured ? "Set up the Moonlight client over SSH first." :
			reasons[s.reason] || "DVBM is unavailable. Full-frame capture is ready.";
		$("ml-retry").hidden = !s.configured || !fallback;
		$("ml-retry").disabled = locked;
	}
	async function load(action, video) {
		if (updating || (!action && (pending || document.hidden))) return;
		const token = ++generation;
		pending = true;
		updating = !!action;
		if (action) {
			render(current);
			$("ml-error").hidden = true;
		}
		try {
			const result = await call(action ? "POST" : "GET", "moonlight", action ? {action, video} : undefined);
			if (token !== generation) return;
			if (action === "video") {
				dirty = false;
				$("ml-saved").textContent = "Saved on RM10";
			}
			const followLink = !supported && location.hash === "#moonlight";
			supported = true;
			$("moonlight").hidden = false;
			updating = false;
			render(result);
			if (followLink) {
				$("ml-options").open = true;
				$("moonlight").scrollIntoView({block: "start"});
			}
			if ($("ml-error").dataset.offline) $("ml-error").hidden = true;
		} catch (ex) {
			if (token !== generation || !supported) return;
			updating = false;
			if (action) {
				render(current);
				delete $("ml-error").dataset.offline;
			} else {
				$("ml-error").dataset.offline = "1";
				$("ml-state").textContent = "Offline";
				for (const id of buttons) $(id).disabled = true;
				$("ml-fields").disabled = true;
			}
			$("ml-error").textContent = ex.message;
			$("ml-error").hidden = false;
		} finally {
			if (token === generation) pending = false;
		}
	}
	$("ml-power").onclick = () => load(current.running ? "disable" : "enable");
	for (const key of ["normal", "dvbm", "retry"]) $("ml-" + key).onclick = () => load(key);
	document.addEventListener("visibilitychange", () => load());
	load();
	setInterval(() => load(), 5000);
}

document.addEventListener("DOMContentLoaded", () => {
	moonlightPanel();
	for (const cancel of document.querySelectorAll("[data-cancel]")) {
		cancel.addEventListener("click", () => ask(null));
	}
	$("restart").addEventListener("click", () => ask("restart-ask"));
	$("reset").addEventListener("click", () => ask("reset-ask"));
	$("restart-go").addEventListener("click", (ev) => act("restart", ev.currentTarget,
		"Restarting. This page works again in about a minute; reload it then."));
	$("rollback-go").addEventListener("click", (ev) => act("rollback", ev.currentTarget,
		"Restarting into the older version. This page works again in about a minute; reload it then."));
	$("reset-go").addEventListener("click", (ev) => act("factory-reset", ev.currentTarget,
		"Erasing and restarting. In about a minute the web asks for a new password, with a code from the front screen."));
	$("ntp").addEventListener("input", () => editing = true);
	$("ntp-form").addEventListener("submit", async (ev) => {
		ev.preventDefault();
		$("ntp-save").disabled = true;
		try {
			showError(null);
			const servers = $("ntp").value.split(/\s+/).filter(Boolean);
			const state = await call("POST", "ntp", {servers: servers});
			editing = false;
			renderTime(state.time);
		} catch (ex) {
			showError(ex.message);
		} finally {
			$("ntp-save").disabled = false;
		}
	});
	$("up-check").addEventListener("click", (ev) => upAct("check", {}, ev.currentTarget));
	$("up-download").addEventListener("click", (ev) => {
		autoInstall = true;
		upAct("download", {}, ev.currentTarget);
	});
	$("up-install").addEventListener("click", () => install(false));
	$("up-trust").addEventListener("change", () => $("up-install-anyway").disabled = !$("up-trust").checked);
	$("up-install-anyway").addEventListener("click", (ev) => upAct("install", {unsigned: true, sha256: shownSha}, ev.currentTarget));
	$("ia-form").addEventListener("submit", (ev) => {
		ev.preventDefault();
		sendInstallCode();
	});
	for (const id of ["ia-cancel", "ia-close"]) {
		$(id).addEventListener("click", (ev) => upAct("discard", {}, ev.currentTarget));
	}
	for (const b of document.querySelectorAll(".up-discard")) {
		b.addEventListener("click", (ev) => upAct("discard", {}, ev.currentTarget));
	}
	$("up-restart").addEventListener("click", (ev) => act("restart", ev.currentTarget,
		"Restarting into the new version. This page works again in about a minute; reload it then."));
	$("up-file-pick").addEventListener("click", () => $("up-file").click());
	$("up-file").addEventListener("change", () => {
		if ($("up-file").files.length) {
			upload($("up-file").files[0]);
			$("up-file").value = "";
		}
	});
	$("up-auto").addEventListener("change", () => upAct("settings", {auto: $("up-auto").checked}, null));
	$("up-token-form").addEventListener("submit", (ev) => {
		ev.preventDefault();
		upAct("settings", {token: $("up-token").value}, $("up-token-save")).then(() => $("up-token").value = "");
	});
	call("GET", `${UP}/state`).then(renderUpdate).catch((ex) => showError(ex.message));
	refresh().catch((ex) => showError(ex.message));
	setInterval(tickClock, 1000);
	// The sync state changes slowly. The firmware is drawn again too: Restart and Factory reset wait while an
	// update is on trial and come back once it is confirmed. Its dialogs and fields are not rebuilt.
	setInterval(() => call("GET", "state").then((s) => {
		renderTime(s.time);
		renderFirmware(s.firmware);
	}).catch(() => null), 30000);
});
