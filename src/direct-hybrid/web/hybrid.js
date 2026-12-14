// Direct Hybrid 2. The authenticated media WebSocket carries one ordered stream.
// An exact key resets the HEVC generation, including delayed VideoDecoder output.
const N = 78, H = 72;
let modulePromise;

async function decoderModule() {
	if (!modulePromise) {
		modulePromise = (async () => {
			const response = await fetch(new URL("./hybrid.wasm", import.meta.url));
			if (!response.ok) throw Error("NV12 module missing");
			return WebAssembly.compile(await response.arrayBuffer());
		})().catch(e => { modulePromise = null; throw e; });
	}
	return modulePromise;
}

export async function openHybrid(meta, render, fail, resync) {
	if (meta?.version !== 1 || meta.tile !== 32 || !window.VideoDecoder || !window.VideoFrame)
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
	const inflight = new Map();
	let serial = 0;
	function decoded(frame, sample) {
		sample.decoded = performance.now();
		render(frame, sample);
	}

	function retire() {
		inflight.clear();
		generation++;
		if (decoder && decoder.state !== "closed") decoder.close();
		decoder = null;
	}

	function exact(data, key, sample) {
		if (data.length < 43 || (!key && format !== N)) throw Error("Missing NV12 key");
		const dv = new DataView(data.buffer, data.byteOffset, data.length);
		const w = dv.getUint16(6,true), h = dv.getUint16(8,true);
		if (!w || w > 1920 || !h || h > 1080 || (w|h)&1) throw Error("Invalid geometry");
		const ptr = wasm.prepare(w,h);
		if (!ptr || data.length > wasm.capacity()) throw Error("Invalid NV12 size");
		new Uint8Array(wasm.memory.buffer,ptr,data.length).set(data);
		const addr = wasm.reconstruct(data.length, Number(key));
		if (!addr) throw Error("NV12 reference or CRC mismatch");
		if (format !== N) retire();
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
		drawn: panel.drawn, replaced: panel.replaced, pong: panel.pong,
		packet(key, bytes, timing) {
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
	row.insertCell().textContent = "Direct Hybrid 2";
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
	const button = document.createElement("button");
	button.type = "button";
	button.id = "hybrid-stats";
	button.className = "small";
	button.textContent = "Live stats";
	button.style.marginLeft = "6px";
	button.setAttribute("aria-controls", "hybrid-hud");
	cell.append(pointer, button);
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

	let count = 0, replaced = 0, rtt = null, last = null, start = performance.now();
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
		count = replaced = 0;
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
