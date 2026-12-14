// Direct Hybrid v1. The authenticated media WebSocket carries one ordered stream.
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

	function retire() {
		generation++;
		if (decoder && decoder.state !== "closed") decoder.close();
		decoder = null;
	}

	function exact(data, key) {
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
		render(new VideoFrame(new Uint8Array(wasm.memory.buffer,addr,w*h*3/2), {
			format: "NV12", codedWidth: w, codedHeight: h, timestamp: Number(dv.getBigUint64(26,true)),
			colorSpace: {primaries:"bt709", transfer:"bt709", matrix:"bt709", fullRange:false},
		}));
	}

	function hevc(data, key) {
		if (key) {
			retire();
			const gen = generation;
			decoder = new VideoDecoder({
				output(frame) {
					if (closed || gen !== generation) frame.close();
					else render(frame);
				},
				error(e) { if (!closed && gen === generation) fail(e); },
			});
			decoder.configure(config);
		}
		if (!decoder || decoder.state !== "configured" || decoder.decodeQueueSize > 8)
			throw Error("HEVC needs a fresh IDR");
		format = H;
		decoder.decode(new EncodedVideoChunk({type: key ? "key" : "delta", data,
			timestamp: Math.round(performance.now()*1000)}));
	}

	return {
		get name() { return format === N ? "NV12 lossless" : format === H ? "H.265" : "Starting"; },
		packet(key, bytes) {
			if (closed || (waiting && !key)) return;
			try {
				if (bytes[0] === N) exact(bytes.subarray(1), key);
				else if (bytes[0] === H) hevc(bytes.subarray(1), key);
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
			closed = true;
			clearTimeout(timer);
			retire();
		},
	};
}
