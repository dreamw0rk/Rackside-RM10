// Direct Hybrid 2.1.2. The authenticated media WebSocket carries one ordered stream.
// An exact key resets the HEVC generation, including delayed VideoDecoder output.
const N = 78, H = 72;
let modulePromise;

async function decoderModule() {
	if (!modulePromise) {
		modulePromise = (async () => {
			const response = await fetch(new URL("./hybrid.wasm?v=211", import.meta.url));
			if (!response.ok) throw Error("NV12 module missing");
			return WebAssembly.compile(await response.arrayBuffer());
		})().catch(e => { modulePromise = null; throw e; });
	}
	return modulePromise;
}

// At most one extra HEVC picture can cross a display tick. Never postpone
// a lone frame. Discard an old pair on a stall, key, resize or codec switch.
export function framePresenter(render, panel, host=window) {
	const queue = [];
	let ticket = null;
	function discard() {
		queue.shift().frame.close();
		panel.replaced();
	}
	function schedule() {
		if (ticket === null && queue.length) ticket = host.requestAnimationFrame(draw);
	}
	function draw() {
		ticket = null;
		if (queue.length > 1 && (!panel.smooth || host.performance.now()-queue[0].sample.decoded > 21))
			discard();
		if (!queue.length) return;
		const {frame, sample} = queue.shift();
		try { render(frame, sample); }
		finally { schedule(); }
	}
	return {
		push(frame, sample) {
			const limit = sample.mode === H && panel.smooth ? 2 : 1;
			while (queue.length >= limit) discard();
			queue.push({frame, sample});
			schedule();
		},
		reset() {
			if (ticket !== null) host.cancelAnimationFrame(ticket);
			ticket = null;
			while (queue.length) discard();
		},
	};
}

export async function openHybrid(meta, render, fail, resync) {
	if (![1,2].includes(meta?.version) || meta.tile !== 32 || !window.VideoDecoder || !window.VideoFrame)
		throw Error("Hybrid requires WebCodecs and the RM10 hybrid server");
	const config = {codec: meta.hevc, optimizeForLatency: true};
	const result = await VideoDecoder.isConfigSupported(config);
	if (!result.supported) throw Error("HEVC unavailable");
	const module = await decoderModule();
	const wasm = (await WebAssembly.instantiate(module, {
		wasi_snapshot_preview1: {
			random_get(ptr, length) {
				crypto.getRandomValues(new Uint8Array(wasm.memory.buffer, ptr, length));
				return 0;
			},
		},
	})).exports;
	wasm._initialize();
	let decoder = null, format = 0, generation = 0, closed = false, waiting = false, timer = 0;

	const panel = controls();
	const presenter = framePresenter(render, panel);
	const inflight = new Map();
	let serial = 0;
	function decoded(frame, sample) {
		sample.decoded = performance.now();
		presenter.push(frame, sample);
	}

	function retire() {
		presenter.reset();
		inflight.clear();
		generation++;
		if (decoder && decoder.state !== "closed") decoder.close();
		decoder = null;
	}

	function exact(data, key, sample) {
		if (data.length < 43 || (!key && format !== N)) throw Error("Missing NV12 key");
		const dv = new DataView(data.buffer, data.byteOffset, data.length);
		const w = dv.getUint16(6,true), h = dv.getUint16(8,true);
		if (!w || w > 2560 || !h || h > 1440 || (w|h)&1) throw Error("Invalid geometry");
		const ptr = wasm.prepare(w,h);
		if (!ptr || data.length > wasm.capacity()) throw Error("Invalid NV12 size");
		new Uint8Array(wasm.memory.buffer,ptr,data.length).set(data);
		const addr = wasm.reconstruct(data.length, Number(key));
		if (!addr) throw Error("NV12 reference or CRC mismatch");
		if (format !== N || key) retire();
		format = N;
		// VideoFrame copies the samples before the next delta mutates WASM memory.
		decoded(new VideoFrame(new Uint8Array(wasm.memory.buffer,addr,w*h*3/2), {
			format: "NV12", codedWidth: w, codedHeight: h, timestamp: Number(dv.getBigUint64(26,true)),
			colorSpace: {primaries:"bt709", transfer:"bt709", matrix:"bt709", fullRange:false},
		}), sample);
	}

	function hevc(data, key, sample) {
		if (key) {
			retire();
			const gen = generation;
			decoder = new VideoDecoder({
				output(frame) {
					if (closed || gen !== generation) frame.close();
					else {
						const mark = inflight.get(frame.timestamp);
						inflight.delete(frame.timestamp);
						if (mark) decoded(frame, mark);
						else frame.close();
					}
				},
				error(e) { if (!closed && gen === generation) fail(e); },
			});
			decoder.configure(config);
		}
		if (!decoder || decoder.state !== "configured" || decoder.decodeQueueSize > 2 || inflight.size >= 5)
			throw Error("HEVC needs a fresh IDR");
		format = H;
		inflight.set(++serial, sample);
		decoder.decode(new EncodedVideoChunk({type: key ? "key" : "delta", data,
			timestamp: serial}));
	}

	return {
		get name() { return format === N ? "NV12 lossless" : format === H ? "H.265" : "Starting"; },
		drawn: panel.drawn, pong: panel.pong,
		packet(key, bytes, timing) {
			panel.received();
			const sample = {arrival: performance.now(), timing, mode: bytes[0], length: bytes.length};
			if (closed || (waiting && !key)) return;
			try {
				if (bytes[0] === N) exact(bytes.subarray(1), key, sample);
				else if (bytes[0] === H) hevc(bytes.subarray(1), key, sample);
				else return fail(Error("RM10 hybrid encoder unavailable"));
				waiting = false;
				clearTimeout(timer);
			} catch (e) {
				retire();
				if (waiting || key) return fail(e);
				waiting = true;
				resync();
				timer = setTimeout(() => { if (!closed && waiting) fail(e); }, 2500);
			}
		},
		close() {
			panel.close();
			closed = true;
			clearTimeout(timer);
			retire();
		},
	};
}

// The local pointer is the OS cursor. It requires no HID round trip or repaint.
// A small crosshair remains distinguishable from the arrow embedded in HDMI.
function controls() {
	const box = document.getElementById("stream-box");
	const row = document.createElement("tr");
	row.id = "hybrid-controls";
	row.insertCell().textContent = "Direct Hybrid 2.1.2";
	const cell = row.insertCell();
	const pointer = document.createElement("select");
	pointer.id = "hybrid-pointer";
	pointer.className = "small";
	pointer.setAttribute("aria-label", "Local pointer");
	pointer.title = "Local pointer in absolute mouse mode. HDMI may also show a cursor.";
	for (const [value, text] of [["crosshair","Crosshair"],["default","Local arrow"],["auto","Mouse settings"]]) {
		pointer.add(new Option(text, value));
	}
	pointer.value = localStorage.getItem("hybrid.cursor") || "crosshair";
	const pacing = document.createElement("select");
	pacing.id = "hybrid-pacing";
	pacing.className = "small";
	pacing.style.marginLeft = "6px";
	pacing.setAttribute("aria-label", "Motion display");
	pacing.title = "Smooth keeps one extra HEVC frame during bursts. Latest minimises delay.";
	pacing.add(new Option("Smooth", "smooth"));
	pacing.add(new Option("Latest", "latest"));
	pacing.value = localStorage.getItem("hybrid.pacing") === "latest" ? "latest" : "smooth";
	pacing.onchange = () => localStorage.setItem("hybrid.pacing", pacing.value);
	const button = document.createElement("button");
	button.type = "button";
	button.id = "hybrid-stats";
	button.className = "small";
	button.textContent = "Live stats";
	button.style.marginLeft = "6px";
	button.setAttribute("aria-controls", "hybrid-hud");
	cell.append(pointer, pacing, button);
	document.getElementById("stream-mode").after(row);
	const hud = document.createElement("div");
	hud.id = "hybrid-hud";
	hud.style.cssText = "position:absolute;top:12px;left:12px;z-index:2;pointer-events:none;white-space:pre;" +
		"font:12px/1.55 ui-monospace,monospace;color:#e7fbff;background:#0b1721df;padding:10px 14px;" +
		"border-radius:7px;text-align:left;user-select:none;max-width:90%;overflow:hidden";
	box.append(hud);
	const prior = box.style.cursor;
	const updatePointer = () => {
		const absolute = box.classList.contains("stream-box-mouse-dot") || box.classList.contains("stream-box-mouse-none");
		box.style.cursor = absolute && ["crosshair","default"].includes(pointer.value) ? pointer.value : prior;
	};
	const observer = new MutationObserver(updatePointer);
	observer.observe(box, {attributes:true, attributeFilter:["class"]});
	pointer.onchange = () => {
		localStorage.setItem("hybrid.cursor", pointer.value);
		updatePointer();
	};
	updatePointer();

	let count = 0, received = 0, replaced = 0, rtt = null, last = null, start = performance.now();
	const ms = n => n == null ? "—" : n.toFixed(1) + " ms";
	function refresh() {
		const now = performance.now();
		if (!hud.hidden) {
			const t = last?.timing;
			const phase = n => {
				if (!t) return "—";
				const value = t.getUint16(1 + n * 2, true);
				return value === 65535 ? "≥65.5 ms" : ms(value/1000);
			};
			const mode = !last ? "Starting" : last.mode === N ? "NV12" : t?.getUint8(0) ? "H.265 DMA" : "H.265";
			const idle = last && now - last.arrival > 1000;
			hud.textContent = [
				mode + "  ·  " + Math.round(1000*count/Math.max(1, now-start)) + " fps" + (idle ? "  ·  idle" : ""),
				"Received         " + Math.round(1000*received/Math.max(1, now-start)) + " fps",
				"Last frame       " + (last ? (last.length/1024).toFixed(1)+" KiB" : "—"),
				"Capture          " + phase(0),
				"Capture queue    " + phase(1),
				"Encode           " + phase(2),
				"Media queue      " + phase(3),
				"Decode           " + ms(last && last.decoded-last.arrival),
				"Wait + draw      " + ms(last && last.draw-last.decoded),
				"WebSocket RTT    " + ms(rtt),
				"Replaced in 1 s  " + replaced,
			].join("\n");
		}
		start = now;
		count = received = replaced = 0;
	}
	function visible(on) {
		hud.hidden = !on;
		button.setAttribute("aria-pressed", String(on));
		refresh();
	}
	visible(localStorage.getItem("hybrid.stats") === "1");
	button.onclick = () => {
		localStorage.setItem("hybrid.stats", hud.hidden ? "1" : "0");
		visible(hud.hidden);
	};
	const timer = setInterval(refresh, 1000);
	return {
		get smooth() { return pacing.value === "smooth"; },
		received() { received++; },
		drawn(sample) {
			if (sample) {
				sample.draw = performance.now();
				// Do not retain an entire WebSocket packet via a DataView.
				if (sample.timing) sample.timing = new DataView(sample.timing.buffer.slice(2,11));
				last = sample;
			}
			count++;
		},
		replaced() { replaced++; },
		pong(value) { rtt = value; },
		close() {
			clearInterval(timer);
			observer.disconnect();
			box.style.cursor = prior;
			hud.remove();
			row.remove();
		},
	};
}
